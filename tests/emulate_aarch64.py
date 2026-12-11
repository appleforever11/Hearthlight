#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Hearthlight is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU
# General Public License for more details.
#
"""Runs the Switch 2 build's own code in an ARM64 emulator and compares what it
draws with the desktop build running the same script (tests/frames.txt).

    make -f Makefile.host frames                 # the desktop's frames
    make                                         # the .nro, if not built
    make -C tests -f Makefile.aarch64            # the .nro's objects + the test bench
    make -C tests -f Makefile.aarch64 emulate

What it does:

 1. Checks the test executable against the released .nro: every byte of the
    .nro must be in the executable at the same address, apart from the .nro's
    own header and the build id. So the code run here is the code that ships.
 2. Loads the executable into the emulator the way the console loads an .nro,
    at a nonzero address, and starts it at _start. Its own start-up code
    relocates it for that address; the result is checked against an independent
    reading of its relocation table. Where the start-up needs the console's
    services, the emulator stops: memory is the emulator's (a heap, a stack, a
    framebuffer), and the test bench (tests/frames_shim.cpp) stands in for the
    entry point, making the calls to the application the entry point makes.
 3. Runs the script's polls and records what the application draws and hands back.
 4. Compares that with the desktop build's, record by record and pixel by pixel.

Needs the Python packages unicorn, pyelftools and numpy.
"""

import argparse
import os
import struct
import sys
import time
import zlib

import numpy as np
from elftools.elf.elffile import ELFFile
from elftools.elf.relocation import RelocationSection
import unicorn
from unicorn import Uc, UcError, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_INVALID, UC_PROT_ALL
from unicorn import arm64_const as arm

BASE = 0x40000000          # where the console would load the .nro
STACK_SIZE = 8 << 20
STACK_PROBE = 1 << 20       # the top of the stack, filled with a pattern to measure its use
STACK = 0x7100000000
HEAP = 0x7200000000
HEAP_SIZE = 64 << 20
FRAMEBUFFER = 0x7300000000
SCRATCH = 0x7400000000
RETURN = 0x7500000000      # where a call ends

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))   # the project, wherever it is run from

WIDTH, HEIGHT = 1280, 720
STATE = "<4I2i"                      # HlTestState
INPUT = "<5I2f6B2x"                 # HlFrameInput, as the C compiler lays it out
TINT_HEADER = "<2I9f"               # HlTestTint before `chan`
TINT_TABLE_AT = struct.calcsize(TINT_HEADER)
TINT_SIZE = TINT_TABLE_AT + 3 * 256
R_AARCH64_GLOB_DAT, R_AARCH64_RELATIVE = 1025, 1027
ERRORS = {value: name.replace("UC_ERR_", "").replace("_", " ").lower()
          for name, value in vars(unicorn).items() if name.startswith("UC_ERR_") and isinstance(value, int)}


# ---------------------------------------------------------------- script

def read_script(path):
    """The script: its sections of lines, and its polls packed as HlFrameInput."""
    sections, section = {}, None
    with open(path, encoding="utf-8") as script:
        for line in script:
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            if line.startswith("[") and line.endswith("]"):
                section = line
                sections[section] = []
            elif section is None:
                raise ValueError("%s: text before any [section]" % path)
            else:
                sections[section].append(line)
    polls = []
    for line in sections.get("[input]", []):
        values = line.split()
        if len(values) != 13:
            raise ValueError("%s: a poll needs 13 values, not %d: %s" % (path, len(values), line))
        # The script lists the touch flags before the position; the structure keeps the position first.
        polls.append(struct.pack(INPUT, *(int(v) for v in values[:5]), float(values[9]), float(values[10]),
                                 *(int(v) for v in values[5:9]), *(int(v) for v in values[11:])))
    return sections, polls


# ---------------------------------------------------------------- executable

class Executable:
    """The test executable: its memory image, its symbols, its relocations."""

    def __init__(self, path):
        self.path, self.image, self.symbols, self.sections = path, {}, {}, {}
        self.relocations, self.relr = [], []
        with open(path, "rb") as file:
            elf = ELFFile(file)
            for segment in elf.iter_segments():
                if segment["p_type"] == "PT_LOAD" and segment["p_filesz"]:
                    self.image[segment["p_vaddr"]] = (segment.data(), segment["p_memsz"])
            for section in elf.iter_sections():
                if section["sh_flags"] & 0x2 and section["sh_addr"]:   # SHF_ALLOC
                    self.sections[section.name] = (section["sh_addr"], section["sh_size"])
                if isinstance(section, RelocationSection):
                    if section.is_RELA():
                        table = elf.get_section(section["sh_link"])
                        for reloc in section.iter_relocations():
                            self.relocations.append((reloc["r_info_type"], reloc["r_offset"], reloc["r_addend"],
                                                     table.get_symbol(reloc["r_info_sym"])["st_value"]))
                    else:
                        raise ValueError("%s has REL relocations; only RELA and RELR are handled" % path)
            relr = elf.get_section_by_name(".relr.dyn")
            if relr is not None and relr["sh_size"]:
                self.relr = list(struct.unpack("%dQ" % (relr["sh_size"] // 8), relr.data()))
            for symbol in elf.get_section_by_name(".symtab").iter_symbols():
                placed = symbol["st_value"] or symbol["st_size"] or symbol["st_info"]["bind"] != "STB_LOCAL"
                if symbol.name and placed:      # the entry point sits at address 0, with no size
                    self.symbols.setdefault(symbol.name, (symbol["st_value"], symbol["st_size"]))
        self.order = sorted((address, size, name) for name, (address, size) in self.symbols.items())

    def __contains__(self, name):
        return name in self.symbols

    def address(self, name):
        return self.symbols[name][0]

    def containing(self, address):
        """The symbol an address is in, as "name+0xoffset"."""
        best = None
        for start, size, name in self.order:
            if start > address:
                break
            if size and start <= address < start + size:
                best = name
        return "%s+0x%x" % (best, address - self.symbols[best][0]) if best else "between symbols (near %#x)" % address

    def compare_with_nro(self, path):
        """Checks the .nro against the image: (differences as (offset, length), bytes compared)."""
        with open(path, "rb") as file:
            nro = file.read()
        if nro[8:16] != b"HOMEBREW" or nro[16:20] != b"NRO0":
            raise ValueError("%s is not a .nro" % path)
        differences, compared = [], 0
        for index in range(3):
            offset, size = struct.unpack_from("<II", nro, 0x20 + 8 * index)
            if offset not in self.image:
                raise ValueError("%s: segment %d is at %#x, which the executable does not have" % (path, index, offset))
            data = self.image[offset][0]
            # The .nro pads each segment to a page; the padding is checked apart.
            length = min(size, len(data))
            if np.frombuffer(nro, dtype=np.uint8, count=size - length, offset=offset + length).any():
                raise ValueError("%s: segment %d has data past the executable's end" % (path, index))
            compared += length
            mine = np.frombuffer(data, dtype=np.uint8, count=length)
            theirs = np.frombuffer(nro, dtype=np.uint8, count=length, offset=offset)
            differing = np.flatnonzero(mine != theirs)
            for run in np.split(differing, np.flatnonzero(np.diff(differing) > 1) + 1):
                if len(run):
                    differences.append((offset + int(run[0]), int(run[-1] - run[0]) + 1))
        return differences, compared


# ---------------------------------------------------------------- emulator

class Machine:
    """The executable loaded the way the console loads an .nro, with memory."""

    # The entry points the application's code can ask for memory through, and
    # which of their arguments are the old block, the alignment, the count and
    # the size (or none, for a release). The console's allocator is mimalloc,
    # reached through malloc() and through C++'s new.
    ALLOCATORS = {"malloc": (None, None, None, 0), "_malloc_r": (None, None, None, 1),
                  "calloc": (None, None, 0, 1), "_calloc_r": (None, None, 1, 2),
                  "realloc": (0, None, None, 1), "_realloc_r": (1, None, None, 2),
                  "free": (0, None, None, None), "_free_r": (1, None, None, None),
                  "aligned_alloc": (None, 0, None, 1), "memalign": (None, 0, None, 1),
                  "_memalign_r": (None, 1, None, 2),
                  "mi_malloc": (None, None, None, 0), "mi_calloc": (None, None, 0, 1), "mi_realloc": (0, None, None, 1),
                  "mi_free": (0, None, None, None), "mi_zalloc": (None, None, None, 0),
                  "mi_aligned_alloc": (None, 0, None, 1), "mi_malloc_aligned": (None, 0, None, 1),
                  "mi_realloc_aligned": (0, 2, None, 1), "mi_recalloc": (0, None, 2, 3),
                  "mi_heap_malloc": (None, None, None, 1), "mi_heap_calloc": (None, None, 1, 2),
                  "mi_heap_realloc": (1, None, None, 2), "mi_heap_free": (1, None, None, None),
                  "mi_heap_zalloc": (None, None, None, 1), "mi_heap_recalloc": (1, None, 2, 3),
                  "mi_heap_alloc_aligned": (None, 2, None, 1), "mi_heap_realloc_aligned": (1, 3, None, 2),
                  "_Znwm": (None, None, None, 0), "_Znam": (None, None, None, 0),
                  "_ZnwmRKSt9nothrow_t": (None, None, None, 0), "_ZnamRKSt9nothrow_t": (None, None, None, 0),
                  "_ZnwmSt11align_val_t": (None, 1, None, 0), "_ZnamSt11align_val_t": (None, 1, None, 0),
                  "_ZdlPv": (0, None, None, None), "_ZdaPv": (0, None, None, None),
                  "_ZdlPvm": (0, None, None, None), "_ZdaPvm": (0, None, None, None),
                  "_ZdlPvRKSt9nothrow_t": (0, None, None, None), "_ZdaPvRKSt9nothrow_t": (0, None, None, None)}
    # ... and the one that reports a block's size.
    SIZES = {"mi_usable_size": 0, "malloc_usable_size": 0}

    # Calls into the kernel that only the console has, and what they answer here.
    KERNEL = {"svcSetMemoryPermission": 0, "svcSetMemoryAttribute": 0}

    def __init__(self, executable):
        self.executable = executable
        uc = self.uc = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
        uc.ctl_set_cpu_model(arm.UC_CPU_ARM64_MAX)
        for address, (data, memory_size) in executable.image.items():
            start = address & ~0xFFF
            end = (address + max(len(data), memory_size) + 0xFFF) & ~0xFFF
            uc.mem_map(BASE + start, end - start, UC_PROT_ALL)
            uc.mem_write(BASE + address, data)

        uc.mem_map(STACK - STACK_SIZE, STACK_SIZE)
        uc.mem_write(STACK - STACK_PROBE, b"\x5a" * STACK_PROBE)   # to see how far down the stack gets used
        uc.mem_map(HEAP, HEAP_SIZE)
        uc.mem_map(FRAMEBUFFER, WIDTH * HEIGHT * 4)
        uc.mem_map(SCRATCH, 16 << 20)
        uc.mem_map(RETURN, 0x1000)
        self.heap, self.blocks, self.allocations, self.scratch = HEAP, {}, [], SCRATCH
        uc.hook_add(UC_HOOK_MEM_INVALID, self.on_invalid_memory)

        self.hooked = {}     # address -> what to do when the code calls there
        for name in list(self.ALLOCATORS) + list(self.SIZES) + list(self.KERNEL):
            if name in executable:
                self.hooked[BASE + executable.address(name)] = name
        for address in self.hooked:
            uc.hook_add(UC_HOOK_CODE, self.on_call, begin=address, end=address + 3)
        self.environment = self.keep(b"\0" * 0x100)   # the loader's context, which only the console's is real
        self.start()
        self.check_relocations()
        self.setup_thread()

    def start(self):
        """The executable's own entry, as the homebrew menu enters it, up to where
        it needs the console. _start checks how it was entered, then __nx_dynamic
        clears the .bss and relocates the program for the address it was loaded
        at. That is the .nro's own code relocating the .nro's own data."""
        stop = BASE + self.executable.address("__libnx_init")     # system services start here: not on this machine
        self.reached = False
        self.uc.hook_add(UC_HOOK_CODE, self.on_stop, begin=stop, end=stop + 3)
        self.call_at(self.executable.address("_start"), "_start", self.environment, 0xFFFFFFFFFFFFFFFF)
        if not self.reached:
            raise RuntimeError("_start did not get as far as __libnx_init")

    def check_relocations(self):
        """Compares what __nx_dynamic did with the relocation table decoded here,
        independently: the two must agree on every byte of the image."""
        expected, count = self.independent_relocations()
        # Everything with an initial value, i.e. before the .bss: the start-up
        # has written its own variables there by the time it is looked at.
        bss = self.executable.address("__bss_start__")
        compared = 0
        for address, (data, _) in self.executable.image.items():
            length = min(len(data), max(bss - address, 0))
            mine = bytes(self.uc.mem_read(BASE + address, length))
            theirs = bytes(expected[address][:length])
            compared += length
            if mine != theirs:
                first = next(index for index in range(length) if mine[index] != theirs[index])
                raise RuntimeError("after the .nro's own relocation, %#x differs from the table's decoding" % (address + first))
        self.relocations, self.relocated_bytes = count, compared

    def independent_relocations(self):
        """A copy of the image with its relocations applied by this file's own
        decoding of them, for the address the image was loaded at."""
        expected = {address: bytearray(data) for address, (data, _) in self.executable.image.items()}
        top = max(address + len(data) for address, (data, _) in self.executable.image.items())
        count = 0

        def place(offset, value):
            for address, data in expected.items():
                if address <= offset < address + len(data) - 7:
                    struct.pack_into("<Q", data, offset - address, value)
                    return
            raise ValueError("a relocation at %#x, which is outside the image" % offset)

        def fix(offset):
            nonlocal count
            for address, data in expected.items():
                if address <= offset < address + len(data) - 7:
                    value, = struct.unpack_from("<Q", data, offset - address)
                    if value >= top:
                        raise ValueError("a relocation at %#x of %#x, which is not an address in the image" % (offset, value))
                    struct.pack_into("<Q", data, offset - address, value + BASE)
                    count += 1
                    return
            raise ValueError("a relocation at %#x, which is outside the image" % offset)

        # RELR: an even entry is the address of a word to relocate; an odd one
        # is a bitmap of the 63 words that follow the previous entry's address
        # (bit 1 the next word, bit 2 the one after, ...), whether set or not.
        base = 0
        for entry in self.executable.relr:
            if entry & 1:
                for bit in range(1, 64):
                    if (entry >> bit) & 1:
                        fix(base + 8 * bit)
                base += 63 * 8
            else:
                base = entry
                fix(entry)
        for kind, offset, addend, value in self.executable.relocations:
            if kind == R_AARCH64_RELATIVE:
                place(offset, BASE + addend)
            elif kind == R_AARCH64_GLOB_DAT:
                place(offset, BASE + value + addend)
            else:
                raise ValueError("a relocation of type %d at %#x is not handled" % (kind, offset))
        return expected, count

    def setup_thread(self):
        """The main thread's state, as the console's runtime lays it out before
        main() (newlibSetup in libounce): a 512-byte control area the thread
        pointer is aimed at, whose last 32 bytes describe the thread, and the
        program's thread-local variables copied into the block kept for them."""
        executable, uc = self.executable, self.uc
        control = self.keep(b"\0" * 0x200)
        tls_align, = struct.unpack("<Q", uc.mem_read(BASE + executable.sections[".tls.align"][0], 8))
        reent, = struct.unpack("<Q", uc.mem_read(BASE + executable.address("_impure_ptr"), 8))
        first, length = executable.sections[".tdata"]
        tls = BASE + executable.address("__tls_start")
        uc.mem_write(tls, bytes(uc.mem_read(BASE + first, length)))
        # magic, thread handle, the thread's Thread*, its newlib state, its thread-local variables
        uc.mem_write(control + 0x1E0, struct.pack("<IIQQQ", 0x21545624, 0xD100, 0, reent, tls - max(tls_align, 16)))
        uc.reg_write(arm.UC_ARM64_REG_TPIDRRO_EL0, control)

    def alloc(self, length, alignment=16):
        """A block from the heap, never given back; returns its address."""
        self.heap = (self.heap + alignment - 1) & ~(alignment - 1)
        if self.heap + length > HEAP + HEAP_SIZE:
            raise MemoryError("the emulated heap is used up")
        block, self.heap = self.heap, self.heap + length
        self.blocks[block] = length
        return block

    def on_stop(self, uc, address, size, user):
        self.reached = True
        uc.reg_write(arm.UC_ARM64_REG_PC, RETURN)

    def on_call(self, uc, address, size, user):
        """Answers, from here, what only the console could answer: memory to
        allocate (the console's allocator asks the kernel for it) and the two
        kernel calls that lock the program's read-only part."""
        if uc.reg_read(arm.UC_ARM64_REG_PC) != address:
            return
        name = self.hooked[address]
        argument = lambda index: uc.reg_read(getattr(arm, "UC_ARM64_REG_X%d" % index)) if index is not None else 0
        uc.reg_write(arm.UC_ARM64_REG_PC, uc.reg_read(arm.UC_ARM64_REG_LR))
        if name in self.KERNEL:
            result = self.KERNEL[name]
        elif name in self.SIZES:   # the size a block was asked for with
            result = self.blocks.get(argument(self.SIZES[name]), 0)
        else:
            old_at, align_at, count_at, size_at = self.ALLOCATORS[name]
            result = 0
            if size_at is not None:
                length = argument(count_at) * argument(size_at) if count_at is not None else argument(size_at)
                result = self.alloc(length, max(argument(align_at), 16))
                if old_at is not None and argument(old_at) in self.blocks:   # realloc: the old contents come along
                    old = argument(old_at)
                    uc.mem_write(result, bytes(uc.mem_read(old, min(self.blocks[old], length))))
                self.allocations.append((name, length))
        uc.reg_write(arm.UC_ARM64_REG_X0, result)

    def on_invalid_memory(self, uc, access, address, size, value, user):
        pc = uc.reg_read(arm.UC_ARM64_REG_PC)
        print("   stopped: %s of %d bytes at %#x, from %s" % (
            {19: "a read", 20: "a write", 21: "a fetch"}.get(access, "an access"), size, address,
            self.executable.containing(pc - BASE) if BASE <= pc < BASE + 0x1000000 else hex(pc)), file=sys.stderr)
        return False

    def call(self, name, *arguments):
        """Calls a function of the executable by name; returns (its result, the seconds it took)."""
        return self.call_at(self.executable.address(name), name, *arguments)

    def call_at(self, address, name, *arguments):
        uc = self.uc
        for index in range(8):
            uc.reg_write(getattr(arm, "UC_ARM64_REG_X%d" % index), arguments[index] if index < len(arguments) else 0)
        uc.reg_write(arm.UC_ARM64_REG_LR, RETURN)
        uc.reg_write(arm.UC_ARM64_REG_SP, STACK)
        started = time.time()
        try:
            uc.emu_start(BASE + address, RETURN, timeout=900 * 1000000)
        except UcError as error:
            pc, lr = uc.reg_read(arm.UC_ARM64_REG_PC), uc.reg_read(arm.UC_ARM64_REG_LR)
            inside = lambda where: BASE <= where - 4 < BASE + 0x1000000 or BASE < where < BASE + 0x1000000
            code = bytes(uc.mem_read(pc, 4)).hex() if BASE <= pc < BASE + 0x1000000 else ""
            raise RuntimeError("%s: %s at %s, instruction 0x%s (called from %s)" % (
                name, ERRORS.get(error.errno, error.errno), self.executable.containing(pc - BASE) if inside(pc) else hex(pc),
                code, self.executable.containing(lr - BASE - 4) if inside(lr) else hex(lr))) from error
        return uc.reg_read(arm.UC_ARM64_REG_X0) & 0xFFFFFFFF, time.time() - started

    def run_constructors(self):
        """What the console's start-up runs before main(). The allocator's own
        start-up is left out: it asks the kernel for memory, and memory is
        answered here instead."""
        first, _ = self.executable.symbols["__init_array_start"]
        end, _ = self.executable.symbols["__init_array_end"]
        for slot in range(first, end, 8):
            address = struct.unpack("<Q", self.uc.mem_read(BASE + slot, 8))[0] - BASE
            name = self.executable.containing(address).split("+")[0]
            if name.startswith("mi_"):
                continue
            self.call_at(address, name, 0, 0, 0)

    def read(self, address, size):
        return bytes(self.uc.mem_read(address, size))

    def stack_used(self):
        """How far down the stack the code has got, in bytes."""
        probe = np.frombuffer(self.read(STACK - STACK_PROBE, STACK_PROBE), dtype=np.uint8)
        untouched = np.flatnonzero(probe != 0x5A)
        return STACK_PROBE - int(untouched[0]) if len(untouched) else 0

    def keep(self, data, alignment=16):
        """A copy of `data` in memory that lasts the run; returns its address."""
        self.scratch = (self.scratch + alignment - 1) & ~(alignment - 1)
        address, self.scratch = self.scratch, self.scratch + len(data)
        self.uc.mem_write(address, data)
        return address


# ---------------------------------------------------------------- the run

def emulate(machine, sections, polls, out):
    """Runs the polls; writes trace.bin and the frames; returns (frames, seconds, allocations)."""
    lists = []
    for name in ("[diagnostics]", "[display probe]", "[services probe]"):
        texts = [machine.keep(line.encode("utf-8") + b"\0") for line in sections.get(name, [])]
        table = machine.keep(struct.pack("<%dQ" % max(len(texts), 1), *(texts or [0])))
        lists.append(machine.keep(struct.pack("<Qi4x", table, len(texts))))     # HlTestLines
    context, app, canvas = (machine.keep(b"\0" * (1 << 16), 64) for _ in range(3))
    state = machine.keep(b"\0" * struct.calcsize(STATE))
    tint = machine.keep(b"\0" * TINT_SIZE)

    machine.run_constructors()
    machine.call("hl_test_init", context, app, canvas, *lists)

    trace, frames, seconds = [struct.pack("<4sI", b"HLTR", 1)], 0, 0.0
    for poll in polls:
        source = machine.keep(poll)
        result, took = machine.call("hl_test_frame", context, source, FRAMEBUFFER)
        seconds += took
        machine.call("hl_test_state", context, state)
        state_bytes = machine.read(state, struct.calcsize(STATE))
        trace.append(struct.pack("<i", result) + state_bytes)
        if result & 1:
            machine.call("hl_test_tint", context, tint)
            trace.append(machine.read(tint, TINT_SIZE))
            with open(os.path.join(out, "frame-%04d.raw" % (frames + 1)), "wb") as file:
                file.write(machine.read(FRAMEBUFFER, WIDTH * HEIGHT * 4))
            frames += 1
        if result & 2:
            break
    finish, _ = machine.call("hl_test_finish", context)
    machine.call("hl_test_state", context, state)
    trace.append(struct.pack("<i", finish) + machine.read(state, struct.calcsize(STATE)))
    with open(os.path.join(out, "trace.bin"), "wb") as file:
        file.write(b"".join(trace))
    return frames, seconds, machine.allocations


def read_trace(data):
    """The records of a run: (result, state, tint or None), the last one being the exit's."""
    magic, version = struct.unpack_from("<4sI", data, 0)
    if magic != b"HLTR" or version != 1:
        raise ValueError("not a trace")
    records, offset = [], 8
    while offset < len(data):
        result, = struct.unpack_from("<i", data, offset)
        state = struct.unpack_from(STATE, data, offset + 4)
        offset += 4 + struct.calcsize(STATE)
        tint = None
        if result & 1:
            tint = data[offset:offset + TINT_SIZE]
            offset += TINT_SIZE
        records.append((result, state, tint))
    return records


# ---------------------------------------------------------------- comparison

def write_png(path, rgba):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    rows = b"".join(b"\0" + rgba[y * WIDTH * 4:(y + 1) * WIDTH * 4] for y in range(HEIGHT))
    with open(path, "wb") as file:
        file.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", WIDTH, HEIGHT, 8, 6, 0, 0, 0))
                   + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


def compare_traces(desktop, emulated):
    """(Where the two runs part company, how far the colour maths differs at most)."""
    problems, matrix, table = [], 0.0, 0
    if len(desktop) != len(emulated):
        problems.append("%d records on the desktop, %d in the emulator" % (len(desktop), len(emulated)))
    for index, (mine, theirs) in enumerate(zip(desktop, emulated)):
        shown = lambda state: " ".join("%08x" % (v & 0xFFFFFFFF) for v in state)
        if mine[0] != theirs[0]:
            problems.append("poll %d: result %d on the desktop, %d in the emulator" % (index, mine[0], theirs[0]))
        if mine[1] != theirs[1]:
            problems.append("poll %d: state %s on the desktop, %s in the emulator" % (index, shown(mine[1]), shown(theirs[1])))
        if mine[2] is None or theirs[2] is None:
            if (mine[2] is None) != (theirs[2] is None):
                problems.append("poll %d: a frame on one side only" % index)
            continue
        a, b = struct.unpack_from(TINT_HEADER, mine[2]), struct.unpack_from(TINT_HEADER, theirs[2])
        if a[:2] != b[:2]:
            problems.append("poll %d: transform of kind %s on the desktop, %s in the emulator" % (index, a[:2], b[:2]))
        matrix = max(matrix, max(abs(x - y) for x, y in zip(a[2:], b[2:])))
        table = max(table, max(abs(x - y) for x, y in zip(mine[2][TINT_TABLE_AT:], theirs[2][TINT_TABLE_AT:])))
    return problems, matrix, table


def compare_frames(desktop, emulated, png):
    """Frame by frame: (frames compared, byte-identical ones, most differing pixels, largest level difference, notes)."""
    count, identical, worst_pixels, worst_level, notes = 0, 0, 0, 0, []
    for index in range(max(desktop[0], emulated[0])):
        paths = [os.path.join(folder, "frame-%04d.raw" % (index + 1)) for folder in (desktop[1], emulated[1])]
        if not all(os.path.exists(path) for path in paths):
            notes.append("frame %d exists on the %s side only" % (index + 1, "emulator's" if os.path.exists(paths[0]) else "desktop"))
            continue
        frames = []
        for path in paths:
            with open(path, "rb") as file:
                frames.append(np.frombuffer(file.read(), dtype=np.uint8))
        delta = np.abs(frames[0].astype(np.int16) - frames[1].astype(np.int16))
        level, pixels = int(delta.max()), int(np.count_nonzero(delta.reshape(-1, 4).max(axis=1)))
        count, worst_pixels, worst_level = count + 1, max(worst_pixels, pixels), max(worst_level, level)
        identical += level == 0
        if level and len(notes) < 12:
            notes.append("frame %d: %d of %d pixels differ, by up to %d" % (index + 1, pixels, WIDTH * HEIGHT, level))
        if index < png:
            write_png(os.path.join(emulated[1], "emulated-%04d.png" % (index + 1)), frames[1].tobytes())
    return count, identical, worst_pixels, worst_level, notes


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    here = lambda *parts: os.path.join(ROOT, *parts)
    parser.add_argument("--elf", default=here("tests", "build", "Hearthlight.elf"), help="the application linked with the test bench")
    parser.add_argument("--nro", default=here("Hearthlight.nro"), help="the .nro, to check the executable against")
    parser.add_argument("--script", default=here("tests", "frames.txt"))
    parser.add_argument("--host", default=here("tests", "out-host"), help="the desktop run's output")
    parser.add_argument("--out", default=here("tests", "out-aarch64"), help="where this run's frames go")
    parser.add_argument("--png", type=int, default=4, help="how many frames to also write as PNG")
    args = parser.parse_args()
    started = time.time()

    executable = Executable(args.elf)
    print("1. Checking the executable against %s" % args.nro)
    differences, compared = executable.compare_with_nro(args.nro)
    # What may differ: the .nro's first 128 bytes are its own header, with the
    # build id in it, where the executable has its header and padding; and the
    # build id itself, which is a digest of everything linked, the bench included.
    note = executable.sections[".note.gnu.build-id"]
    allowed = [(0, 0x80, "the .nro's header, which replaces the executable's own"),
               (note[0] + 16, note[0] + note[1], "the build id")]
    excused = {what: 0 for _, _, what in allowed}
    for offset, length in differences:
        known = next((what for start, end, what in allowed if start <= offset and offset + length <= end), None)
        if known is None:
            print("   %#08x: %d bytes of the .nro are not in the executable: it is not the .nro's code." % (offset, length))
            return 1
        excused[known] += length
    print("   %d bytes of the .nro at the addresses it has there; %d are identical to the executable's." % (
        compared, compared - sum(excused.values())))
    print("   The others are " + " and ".join("%s (%d bytes)" % (what, length) for what, length in excused.items() if length) + ".")
    print("   The test bench's code is at %#x, after the .nro's image." % executable.address("hl_test_init"))

    if not os.path.isdir(args.host):
        print("No desktop run in %s: make -f Makefile.host frames" % args.host, file=sys.stderr)
        return 1
    os.makedirs(args.out, exist_ok=True)
    for stale in os.listdir(args.out):
        os.remove(os.path.join(args.out, stale))
    sections, polls = read_script(args.script)
    print("2. Starting it in the emulator, then running %d polls" % len(polls))
    try:
        machine = Machine(executable)
    except (RuntimeError, MemoryError, ValueError) as error:
        print("   FAILED: %s" % error, file=sys.stderr)
        return 1
    print("   The .nro's own start-up code relocated %d pointers for where it was loaded, and the image" % machine.relocations)
    print("   then matches, in all %d bytes, an independent reading of its relocation table." % machine.relocated_bytes)
    try:
        frames, seconds, allocations = emulate(machine, sections, polls, args.out)
    except (RuntimeError, MemoryError, ValueError) as error:
        print("   FAILED: %s" % error, file=sys.stderr)
        return 1
    sizes = [length for _, length in allocations]
    print("   %d frames drawn; %.1f s of emulated time, %.2f s per frame" % (frames, seconds, seconds / max(frames, 1)))
    print("   %d memory blocks asked for, %.1f KB in all, %.1f KB at most in one; %.1f KB of stack at the deepest" % (
        len(sizes), sum(sizes) / 1024, max(sizes or [0]) / 1024, machine.stack_used() / 1024))

    print("3. Comparing with the desktop's run")
    with open(os.path.join(args.host, "trace.bin"), "rb") as file:
        desktop = read_trace(file.read())
    with open(os.path.join(args.out, "trace.bin"), "rb") as file:
        emulated = read_trace(file.read())
    problems, matrix, table = compare_traces(desktop, emulated)
    for problem in problems[:20]:
        print("   " + problem)
    print("   %d records (%d polls and the exit): results and state %s." % (
        len(desktop), len(desktop) - 1, "the same on both sides" if not problems else "DIFFER"))
    print("   Colour maths: the transform's matrix differs by at most %.3g, its table by at most %d." % (matrix, table))
    count, identical, worst_pixels, worst_level, notes = compare_frames(
        (sum(1 for r in desktop if r[0] & 1), args.host), (sum(1 for r in emulated if r[0] & 1), args.out), args.png)
    for note in notes:
        print("   " + note)
    print("   Frames: %d compared, %d byte-identical%s." % (
        count, identical, "" if count == identical else "; at most %d pixels differ in one, by up to %d level%s" % (
            worst_pixels, worst_level, "s" if worst_level != 1 else "")))
    print("   %.1f s in all." % (time.time() - started))
    passed = not problems and not notes
    print("RESULT: %s" % ("the Switch 2 build's own code drew the desktop build's frames, pixel for pixel."
                          if passed else "the two builds part company; see above."))
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
