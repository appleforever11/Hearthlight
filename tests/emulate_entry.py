#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Hearthlight is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU
# General Public License for more details.
#
"""Runs the .nro's own entry point, main(), through the ARM64 emulator, with the
console answered from here.

tests/test_platform.cpp runs main() on a desktop against a stand-in for libounce.
With HL_TRACE naming a folder it also records each scenario as a trace: what the
console was set to on every poll, and what the app then did. This replays those
traces through the real machine code: main() and all it calls that is not a
service of the console. The console's own parts are answered here by the rules
of that stand-in (sim/mock/switch.h). It then checks that the entry point did
the same things it did on the desktop: the same files on the card, the same
questions to the service manager, the same frames, the same way of ending.

    make -f Makefile.host traces                        # the desktop's traces of its scenarios
    make                                               # the .nro, if not built
    make -C tests -f Makefile.aarch64                   # the .nro's objects + the test bench
    make -C tests -f Makefile.aarch64 emulate-entry     # or emulate-entry CONTROL=--untinted, to see it fail

What this reaches and what it does not: main()'s own code runs as compiled for
the console, including the calls it makes to the console's libraries, as far as
those libraries' entry points. What the libraries and the console's services
would do behind those entry points is the stand-in's model, not the console.
"""

import argparse
import os
import re
import struct
import sys
import time

import numpy as np
from unicorn import UC_HOOK_CODE, UC_HOOK_INTR

import emulate_aarch64 as em
from emulate_aarch64 import arm

LIBNX, HID = 345, 202                      # result modules
OUT_OF_SERVICE, NOT_FOUND, BAD_GFX_INIT, INCOMPAT_SYS_VER, BAD_QUEUE, BAD_DEQUEUE = 2, 9, 18, 37, 20, 21
WAIT_LIMIT_NS, FRAME_NS = 2_000_000_000, 16_666_667
AWAY_NS = 1_000_000_000                    # a clock step this large is the scenario's, not the app's: no sleep in the loop is longer than 16 ms
WIDTH, HEIGHT = 1280, 720
STRIDE = WIDTH * 4
SFCI, SFCO = 0x49434653, 0x4F434653        # "SFCI", "SFCO": a request's and a reply's mark
HID_ACTIVATE_TOUCH, HEN_STATUS = 11, 0
KAIHEN_HOMEBREW_SESSION = 65004
kLog = "sdmc:/switch/Hearthlight/last-run.txt"
REMOTE = object()                                         # the connection back to the computer that sent the app
SENDER = 0x5C00A8C0                                       # 192.168.50.92: the computer, as the menu hands its address over
HID_SESSION, RO_SESSION, HEN_SESSION = 0x20, 0x40, 0x41   # what the stand-in's service manager hands out
FILE_SIZE = 0x20                           # room for a handle of the stand-in's card
SERVICE = "<IIIH2x"                        # libnx's Service: session, own_handle, object_id, pointer_buffer_size
TRAMPOLINE = em.RETURN + 0x100             # where a formatted line comes back to
TICK_NS = 32                               # the console's system tick, 31.25 MHz
# mrs xN, <register>: the two registers a program reads its clock from.
COUNTER, FREQUENCY = 0xD53BE020, 0xD53BE000   # cntpct_el0, cntfrq_el0


def result(module, description):
    return (module & 0x1FF) | ((description & 0x1FFF) << 9)


class Aborted(Exception):
    """What diagAbortWithResult does on the console: ends the process."""

    def __init__(self, code):
        super().__init__("the app aborted with %u-%04u" % (code & 0x1FF, code >> 9 & 0x1FFF))
        self.code = code


# ---------------------------------------------------------------- the console

class Console:
    """The console a scenario describes, and what the app did with it: the
    same knobs and the same record as hlmock::Console in sim/mock/switch.h."""

    def __init__(self, trace):
        self.trace = trace
        self.polls = trace["polls"]
        self.knobs = dict(buttons=0, finger=0, x=0.0, y=0.0, focus=1, docked=0, exit=0, takes=1, clock=1, hour=22, minute=41,
                         second=0, native_w=1920, native_h=1080, ranges=1, refuse_activation=0, refuse_second=0,
                         refuse_display=0, hen=1, max=20000, version=23 << 16 | 1, aruid=0x2f1,
                         reachable={"apm", "bpc", "omm", "psm", "set:sys", "spsm"}, now_ns=0)
        self.knobs.update(trace["start"])     # the console, and its clock, as the app finds them
        self.files = {path: bytearray(content) for path, content in trace["pre"].items()}
        self.folders = []
        self.reset_record()

    def reset_record(self):
        self.iterations = self.sleeps = 0
        self.ran_away = False
        self.aborted = 0
        self.ranges_asked = self.range_w = self.range_h = 0
        self.ranges_after_activation = self.linear_made = False
        self.activation_asks = self.touch_reads = 0
        self.activated = self.in_begin = self.begin_twice = self.end_without_begin = False
        self.touches_reported = self.last_touch_x = self.last_touch_y = 0
        self.create_calls, self.requests, self.frames = [], [], []
        self.closes = self.begins = self.ends = 0
        self.clock_off = None     # (poll, the desktop's clock, this one's) where the two first part
        self.jumps = 0            # the scenario's steps of the clock that this one followed
        self.next_release_ns = 0
        self.images = {}          # a Framebuffer's address -> [pending per slot]
        self.cursor = 0           # which image is on screen, as a framebuffer's cur_slot

    def set_knobs(self, poll):
        # What the console is set to. Its clock is not among that: here that
        # comes of what the app asked for, and is checked against the trace's.
        self.knobs.update({key: value for key, value in poll.items() if key != "now_ns"})

    def check_clock(self, poll):
        """The trace's clock against this one, at a poll. A scenario moves the console's clock itself (minutes pass
        while the app is away), so where the trace's clock is that far ahead, this one follows it. Any other
        difference is kept: it would mean the app asked for other sleeps than it did on the desktop."""
        ahead = poll["now_ns"] - self.knobs["now_ns"]
        if ahead >= AWAY_NS:
            self.knobs["now_ns"] = poll["now_ns"]
            self.jumps += 1
        elif self.clock_off is None and abs(ahead) > TICK_NS:
            self.clock_off = self.iterations + 1, poll["now_ns"], self.knobs["now_ns"]

    # ---- knobs, named as in the stand-in

    @property
    def now_ns(self):
        return self.knobs["now_ns"]

    @property
    def reachable(self):
        return self.knobs["reachable"]

    def ticks(self):
        """The system tick for the time now: the clock counts in 32 ns steps."""
        return self.knobs["now_ns"] // TICK_NS

    def pass_time(self, ns):
        if ns > 0:
            self.knobs["now_ns"] += ns
            self.sleeps += 1

    # ---- the main loop

    def main_loop(self):
        """appletMainLoop(): the scenario's step for this poll runs first."""
        if self.knobs["exit"]:
            return 0
        if self.iterations >= self.knobs["max"]:
            self.ran_away = True
            return 0
        if self.iterations < len(self.polls):
            self.check_clock(self.polls[self.iterations])
            self.set_knobs(self.polls[self.iterations])
        self.iterations += 1
        return 1


# ---------------------------------------------------------------- a trace

def read_trace(path):
    text = open(path, encoding="utf-8", newline="").read()
    trace = {"name": os.path.basename(path)[:-len(".trace")], "pre": {}, "start": {}, "polls": [], "lines": [], "files": {},
             "card": [], "crash": {}}
    pos = 0
    while pos < len(text):
        end = text.find("\n", pos)
        if end < 0:
            break
        line, pos = text[pos:end], end + 1
        if line.startswith("pre ") or line.startswith("file "):
            kind, name, length = line.split(" ", 2)
            content, pos = text[pos:pos + int(length)], pos + int(length)
            (trace["pre"] if kind == "pre" else trace["files"])[name] = content.encode("utf-8")
            continue
        if line.startswith("poll ") or line.startswith("start "):
            poll = {}
            for word in line.split(" ")[1:]:
                key, _, value = word.partition("=")
                if not key:
                    continue
                if key == "time":
                    poll["hour"], poll["minute"], poll["second"] = (int(v) for v in value.split(":"))
                elif key == "native":
                    poll["native_w"], poll["native_h"] = (int(v) for v in value.lower().split("x"))
                elif key == "reachable":
                    poll[key] = set(value.split(",")) - {""}
                elif key in ("x", "y"):
                    poll[key] = np.float32(float(value))
                elif key == "now_ns":
                    poll[key] = int(value)
                else:
                    poll[key] = int(value, 16 if key in ("buttons", "version", "aruid") else 10)
            if line.startswith("start"):
                trace["start"] = poll
            else:
                trace["polls"].append(poll)
            continue
        if line.startswith("card "):
            trace["card"] = line[5:].split(" ")
            continue
        if line.startswith("crash "):
            trace["crash"] = {key: int(value, 16) for key, _, value in (word.partition("=") for word in line.split(" ")[1:])}
            continue
        if line.strip():
            trace["lines"].append(line)
    return trace


# ---------------------------------------------------------------- the entry point, run

class Entry:
    """main() of the .nro, run on a console answered from here."""

    def __init__(self, machine, console):
        self.machine, self.uc, self.c = machine, machine.uc, console
        self.handlers, self.handles, self.pending_line, self.counter_sites = {}, {}, None, []
        self.exit_code = None
        self.scratch = em.SCRATCH + 0x800000
        self.hid = self.reserve(struct.calcsize(SERVICE))
        self.uc.mem_write(self.hid, struct.pack(SERVICE, HID_SESSION, 0, 0, 0))
        self.window = self.reserve(0x100)
        self.text = self.reserve(0x1000)     # where a formatted line is written
        for name in ("hosversionGet", "timeGetCurrentTime", "timeToCalendarTimeWithMyRule", "appletGetAppletResourceUserId",
                     "appletGetFocusState", "appletGetOperationMode", "appletMainLoop", "padConfigureInput",
                     "padInitializeWithMask", "padUpdate", "hidGetServiceSession", "smGetServiceOverride",
                     "smGetServiceWrapper", "svcCloseHandle", "svcSendSyncRequest", "svcSleepThread",
                     "framebufferCreate", "framebufferMakeLinear", "framebufferBegin", "framebufferEnd", "framebufferClose",
                     "nwindowGetDefault", "hidSetTouchScreenOutputRanges", "hidGetTouchScreenStates", "mkdir", "fopen",
                     "fread", "fwrite", "fputc", "fclose", "fflush", "vfprintf", "exit", "socketInitialize",
                     "nxlinkConnectToHost", "vprintf", "puts", "putchar"):
            self.intercept(name, getattr(self, "on_" + name))
        try:   # printf, if the build still calls it: the compiler turns one with no arguments into puts
            self.intercept("printf", self.on_printf)
        except KeyError:
            pass
        self.remote = []        # what went back to the computer that sent the app
        self.intercept_at(TRAMPOLINE, self.on_line_formatted)
        self.hook_system_counter()
        self.uc.hook_add(UC_HOOK_INTR, self.on_supervisor_call)

    def reserve(self, size):
        address, self.scratch = self.scratch, self.scratch + size
        return address

    def intercept(self, name, handler):
        self.intercept_at(em.BASE + self.machine.executable.address(name), handler)

    def intercept_at(self, address, handler):
        self.handlers[address] = handler
        self.uc.hook_add(UC_HOOK_CODE, self.dispatch, begin=address, end=address + 3)

    def dispatch(self, uc, address, size, user):
        if uc.reg_read(arm.UC_ARM64_REG_PC) != address:
            return
        answer = self.handlers[address](*[uc.reg_read(getattr(arm, "UC_ARM64_REG_X%d" % index)) for index in range(6)])
        if answer is not None:
            self.return_(answer)

    def abort(self, code):
        """What a library does when it gives up: it hands the Result to diagAbortWithResult. The
        entry point's own routine is linked in place of the library's, and runs here."""
        self.c.knobs["now_ns"] += WAIT_LIMIT_NS                # The wait ran out first
        self.uc.reg_write(arm.UC_ARM64_REG_X0, code)
        self.uc.reg_write(arm.UC_ARM64_REG_LR, em.RETURN)   # Read back as "called from", less the image's base
        self.uc.reg_write(arm.UC_ARM64_REG_PC, em.BASE + self.machine.executable.address("diagAbortWithResult"))
        return None

    def on_supervisor_call(self, uc, kind, user):
        """The one call to the kernel this reaches: the break that ends the process."""
        pc = uc.reg_read(arm.UC_ARM64_REG_PC)
        instruction = struct.unpack("<I", uc.mem_read(pc - 4, 4))[0]
        if kind == 2 and instruction == SVC_BREAK:          # an svc, and svc #0x63
            raise Aborted(struct.unpack("<I", uc.mem_read(uc.reg_read(arm.UC_ARM64_REG_X1), 4))[0])
        raise RuntimeError("svc %u at %s, which this emulator does not answer" % (
            instruction >> 5 & 0xFFFF, self.machine.executable.containing(pc - 4 - em.BASE)))

    def return_(self, value):
        self.uc.reg_write(arm.UC_ARM64_REG_X0, value & 0xFFFFFFFFFFFFFFFF)
        self.uc.reg_write(arm.UC_ARM64_REG_PC, self.uc.reg_read(arm.UC_ARM64_REG_LR))

    def hook_system_counter(self):
        """The entry point reads the time from the system counter register.
            Here that register is answered: one tick is 32 ns of the console's clock."""
        data = self.machine.executable.image[0][0]
        for offset in range(0, len(data) - 3, 4):
            if struct.unpack_from("<I", data, offset)[0] & 0xFFFFFFE0 in (COUNTER, FREQUENCY):   # cntpct_el0, cntfrq_el0
                self.counter_sites.append(offset)
                self.intercept_at(em.BASE + offset, self.on_counter)

    def on_counter(self, *_):
        pc = self.uc.reg_read(arm.UC_ARM64_REG_PC)
        instruction = struct.unpack("<I", self.uc.mem_read(pc, 4))[0]
        value = self.c.ticks() if instruction & 0xFFFFFFE0 == COUNTER else 1_000_000_000 // TICK_NS
        self.uc.reg_write(getattr(arm, "UC_ARM64_REG_X%d" % (instruction & 31)), value)
        self.uc.reg_write(arm.UC_ARM64_REG_PC, pc + 4)     # the register's own answer is not wanted

    def text_at(self, address):
        out = bytearray()
        while True:
            byte = self.uc.mem_read(address + len(out), 1)[0]
            if not byte:
                return bytes(out)
            out.append(byte)

    # ---- the loop's clock and input

    def on_appletMainLoop(self, *_):
        return self.c.main_loop()

    def on_hosversionGet(self, *_):
        return self.c.knobs["version"]

    def on_timeGetCurrentTime(self, _type, out, *_):
        if not self.c.knobs["clock"]:
            return result(LIBNX, INCOMPAT_SYS_VER)
        self.uc.mem_write(out, struct.pack("<Q", 0))
        return 0

    def on_timeToCalendarTimeWithMyRule(self, _now, calendar, info, *_):
        if not self.c.knobs["clock"]:
            return result(LIBNX, INCOMPAT_SYS_VER)
        # TimeCalendarTime: year, month, day, hour, minute, second, and a byte of padding.
        self.uc.mem_write(calendar, struct.pack("<HBBBBBB", 2026, 12, 11, self.c.knobs["hour"], self.c.knobs["minute"],
                                                self.c.knobs["second"], 0))
        self.uc.mem_write(info, b"\0" * 0x20)
        return 0

    def on_appletGetAppletResourceUserId(self, *_):
        return self.c.knobs["aruid"]

    def on_appletGetFocusState(self, *_):
        return self.c.knobs["focus"]

    def on_appletGetOperationMode(self, *_):
        return self.c.knobs["docked"]

    def on_padConfigureInput(self, *_):
        return 0

    def on_padInitializeWithMask(self, pad, *_):
        self.uc.mem_write(pad, b"\0" * 0x40)
        return 0

    def on_padUpdate(self, pad, *_):
        self.uc.mem_write(pad + 16, struct.pack("<Q", self.c.knobs["buttons"]))   # PadState::buttons_cur
        return 0

    def on_svcSleepThread(self, ns, *_):
        self.c.pass_time(ns - (1 << 64) if ns >= 1 << 63 else ns)
        return 0

    # ---- the service manager and the services

    def service_name(self, encoded):
        return bytes((encoded >> (8 * index)) & 0xFF for index in range(8)).split(b"\0")[0].decode()

    def on_hidGetServiceSession(self, *_):
        return self.hid     # hid's Service: its session, and nothing of its own

    def on_smGetServiceOverride(self, encoded, *_):
        name = self.service_name(encoded)
        if name == "ldr:ro":
            return RO_SESSION if self.c.knobs["hen"] else 0     # INVALID_HANDLE: not started by hbloader
        return HID_SESSION if name == "hid" else 0

    def on_smGetServiceWrapper(self, out, encoded, *_):
        name = self.service_name(encoded)
        self.c.requests.append(name)
        session = 0x100 + len(self.c.requests) if name in self.c.reachable else 0
        self.uc.mem_write(out, struct.pack("<IIIH", session, 1, 0, 0))   # Service: a session of its own
        return 0 if session else result(LIBNX, NOT_FOUND)

    def on_svcCloseHandle(self, *_):
        return 0

    def on_svcSendSyncRequest(self, session, *_):
        """One request, answered here. It is laid out at the thread pointer,
        as the console's libraries lay it out (switch/sf/hipc.h, cmif.h)."""
        tls = self.uc.reg_read(arm.UC_ARM64_REG_TPIDRRO_EL0)
        words = struct.unpack("<64I", self.uc.mem_read(tls, 0x100))
        if words[0] & 0xFFFF == 2:          # a close, with no reply to give
            return 0
        marks = [base for base in range(4, 64, 4) if words[base] == SFCI]
        if not marks:
            return 0
        command = words[marks[0] + 2]
        code, handles, data = 0, [], b""
        if session == HID_SESSION and command == HID_ACTIVATE_TOUCH:
            self.c.activation_asks += 1
            if self.c.knobs["refuse_activation"]:
                code = result(HID, 6)
            else:
                self.c.activated = True
        elif session == RO_SESSION and command == KAIHEN_HOMEBREW_SESSION:
            handles = [HEN_SESSION]
        elif session == HEN_SESSION and command == HEN_STATUS:
            data = struct.pack("<QII", self.c.knobs["aruid"], 14, 0)
        self.reply(tls, code, handles, data)
        return 0

    def reply(self, tls, code, handles, data):
        body = [(len(handles) << 1)] + handles if handles else []      # the special header, then the handles
        header = 8 + 4 * len(body)                                      # where the data starts
        padding = -header % 16
        message = struct.pack("<IIII", SFCO, 0, code, 0) + data
        counted = (padding + len(message) + 3) // 4                     # in words, from where the data starts
        self.uc.mem_write(tls, struct.pack("<II", 0, counted | (1 << 31 if body else 0)) +
                          struct.pack("%dI" % len(body), *body) + b"\0" * padding + message)

    # ---- the touch screen

    def on_hidSetTouchScreenOutputRanges(self, width, height, *_):
        self.c.ranges_asked += 1
        if self.c.activated:
            self.c.ranges_after_activation = True
        if not self.c.knobs["ranges"]:
            return result(LIBNX, INCOMPAT_SYS_VER)
        self.c.range_w, self.c.range_h = width, height
        return 0

    def on_hidGetTouchScreenStates(self, states, count, *_):
        c = self.c
        c.touch_reads += 1
        if count == 0:
            return 0
        self.uc.mem_write(states, struct.pack("<QiI", c.touch_reads, 0, 0) + b"\0" * (16 * 0x30))
        if not c.activated:
            return 0
        if c.knobs["finger"]:
            # Coordinates come in the range that was set, else in the screen's own.
            f32 = np.float32
            width, height = f32(c.range_w or c.knobs["native_w"]), f32(c.range_h or c.knobs["native_h"])
            x, y = int(f32(f32(c.knobs["x"]) * width) / f32(1920.0)), int(f32(f32(c.knobs["y"]) * height) / f32(1080.0))
            # HidTouchState: delta_time, attributes, finger_id, x, y, then what is not looked at here.
            self.uc.mem_write(states, struct.pack("<QiI", c.touch_reads, 1, 0) + struct.pack("<QIIII", 0, 0, 1, x, y))
            c.touches_reported, c.last_touch_x, c.last_touch_y = c.touches_reported + 1, x, y
        return 1

    # ---- the display

    def on_nwindowGetDefault(self, *_):
        return self.window

    def on_framebufferCreate(self, framebuffer, window, width, height, format, images, *_):
        c = self.c
        c.create_calls.append(images)
        if not framebuffer or not window or not width or not height or format != 1 or not 1 <= images <= 3:
            return result(LIBNX, 11)   # BadInput
        if c.knobs["refuse_display"] or (c.knobs["refuse_second"] and images > 1):
            c.images.pop(framebuffer, None)
            return result(LIBNX, BAD_GFX_INIT)
        c.images[framebuffer] = {"pending": [False] * images, "slot": images - 1}
        return 0

    def on_framebufferMakeLinear(self, framebuffer, *_):
        if framebuffer not in self.c.images:
            return result(LIBNX, 8)    # NotInitialized
        self.c.linear_made = True
        return 0

    def on_framebufferBegin(self, framebuffer, out_stride, *_):
        image = self.c.images.get(framebuffer)
        if image is None:
            return 0
        c = self.c
        if c.in_begin:
            c.begin_twice = True
        c.in_begin = True
        image["slot"] = (image["slot"] + 1) % len(image["pending"])
        if image["pending"][image["slot"]]:
            if not c.knobs["takes"]:
                return self.abort(result(LIBNX, BAD_DEQUEUE))
            c.knobs["now_ns"] = max(c.knobs["now_ns"], c.next_release_ns)
            c.next_release_ns = c.knobs["now_ns"] + FRAME_NS
            image["pending"][image["slot"]] = False
        c.begins += 1
        if out_stride:
            self.uc.mem_write(out_stride, struct.pack("<I", STRIDE))
        return em.FRAMEBUFFER

    def on_framebufferEnd(self, framebuffer, *_):
        image = self.c.images.get(framebuffer)
        if image is None:
            return 0
        c = self.c
        if not c.in_begin:
            c.end_without_begin = True
            return 0
        c.in_begin, c.ends = False, c.ends + 1
        if not c.knobs["takes"]:
            return self.abort(result(LIBNX, BAD_QUEUE))
        image["pending"][image["slot"]] = True
        self.capture()
        return 0

    def capture(self):
        """A hash of the frame, as the stand-in takes it: every 97th pixel."""
        pixels = np.frombuffer(self.uc.mem_read(em.FRAMEBUFFER, STRIDE * HEIGHT), dtype="<u4")[::97].astype(np.uint32)
        digest = 2166136261
        for pixel in pixels:
            digest = ((digest ^ int(pixel)) * 16777619) & 0xFFFFFFFF
        self.c.frames.append(digest)

    def on_framebufferClose(self, framebuffer, *_):
        if self.c.images.pop(framebuffer, None) is not None:
            self.c.closes += 1
        return 0

    # ---- the card

    def on_mkdir(self, path, *_):
        self.c.folders.append(self.text_at(path).decode())
        return 0

    def on_fopen(self, path, mode, *_):
        name, mode = self.text_at(path).decode(), self.text_at(mode).decode()
        c = self.c
        if "r" in mode and name not in c.files:
            return 0
        if "w" in mode:
            c.files[name] = bytearray()
        handle = self.reserve(FILE_SIZE)
        self.handles[handle] = {"name": name, "position": 0}
        return handle

    def on_fread(self, buffer, size, count, handle, *_):
        data = self.c.files[self.handles[handle]["name"]]
        position = self.handles[handle]["position"]
        wanted, got = size * count, min(size * count, max(len(data) - position, 0))
        self.uc.mem_write(buffer, bytes(data[position:position + got]))
        self.handles[handle]["position"] = position + got
        return got // size if size else 0

    def on_fwrite(self, buffer, size, count, handle, *_):
        data = self.c.files[self.handles[handle]["name"]]
        data += bytes(self.uc.mem_read(buffer, size * count))
        return count

    def on_fputc(self, character, handle, *_):
        self.c.files[self.handles[handle]["name"]].append(character & 0xFF)
        return character & 0xFF

    def on_fclose(self, handle, *_):
        self.handles.pop(handle, None)
        return 0

    def on_fflush(self, *_):
        return 0

    def formatted(self, sink, format_, arguments):
        """A line of the log, to the card's file (sink: its handle) or back to the
        computer that sent the app. It is formatted by the .nro's own vsnprintf, into
        memory of ours; when that returns, the line goes where it belongs."""
        self.pending_line = (sink, self.uc.reg_read(arm.UC_ARM64_REG_LR))
        # vsnprintf(text, room, format, arguments)
        self.uc.reg_write(arm.UC_ARM64_REG_X0, self.text)
        self.uc.reg_write(arm.UC_ARM64_REG_X1, 0x1000)
        self.uc.reg_write(arm.UC_ARM64_REG_X2, format_)
        self.uc.reg_write(arm.UC_ARM64_REG_X3, arguments)
        self.uc.reg_write(arm.UC_ARM64_REG_LR, TRAMPOLINE)
        self.uc.reg_write(arm.UC_ARM64_REG_PC, em.BASE + self.machine.executable.address("vsnprintf"))
        return None

    def on_vfprintf(self, handle, format_, arguments, *_):
        return self.formatted(handle, format_, arguments)

    def on_vprintf(self, format_, arguments, *_):
        return self.formatted(REMOTE, format_, arguments)

    def on_printf(self, format_, *_):
        if b"%" in self.text_at(format_):
            raise RuntimeError("a printf with arguments, which this emulator does not format")
        self.remote.append(self.text_at(format_))
        return len(self.remote[-1])

    def on_puts(self, text, *_):
        self.remote.append(self.text_at(text) + b"\n")
        return len(self.remote[-1])

    def on_putchar(self, character, *_):
        self.remote.append(bytes([character & 0xFF]))
        return character & 0xFF

    def on_line_formatted(self, *_):
        sink, caller = self.pending_line
        self.pending_line = None
        text = self.text_at(self.text)
        if sink is REMOTE:
            self.remote.append(text)
        else:
            self.c.files[self.handles[sink]["name"]] += text
        self.uc.reg_write(arm.UC_ARM64_REG_PC, caller)
        return None

    # ---- the connection back to the computer that sent the app

    def arrived_over_network(self):
        """What the menu hands an app it loaded over the network: the sender's address."""
        self.uc.mem_write(em.BASE + self.machine.executable.address("__nxlink_host"), struct.pack("<I", SENDER))

    def on_socketInitialize(self, *_):
        return 0

    def on_nxlinkConnectToHost(self, *_):
        return 3    # a socket of the stand-in's

    def on_exit(self, code, *_):
        self.exit_code = code & 0xFF
        self.uc.reg_write(arm.UC_ARM64_REG_PC, em.RETURN)
        return None


def report(machine, fault):
    """Calls the entry point's crash handler by hand with the fault a trace describes, as the
    desktop test does: twice, the second time around a fault inside the first would cause."""
    dump = bytearray(DUMP)
    struct.pack_into("<I", dump, 0, fault["desc"])
    for index in range(29):
        struct.pack_into("<Q", dump, 16 + 8 * index, fault["r%d" % index])
    for name, offset in (("fp", 248), ("lr", 256), ("sp", 264), ("pc", 272)):
        # The two addresses inside the code are given from where the image sits in the emulator.
        struct.pack_into("<Q", dump, offset, fault[name] + (em.BASE if name in ("lr", "pc") else 0))
    struct.pack_into("<I", dump, 812, fault["esr"])
    struct.pack_into("<Q", dump, 816, fault["far"])
    machine.uc.mem_write(em.RETURN + 0x400, bytes(dump))
    for _ in range(2):
        machine.call_at(machine.executable.address("__libnx_exception_handler"), "__libnx_exception_handler", em.RETURN + 0x400, 0)


def run(machine, trace):
    """Replays one trace; returns (what the entry point did, how it ended)."""
    console = Console(trace)
    entry = Entry(machine, console)
    console.remote = entry.remote
    if console.knobs.get("nxlink"):
        entry.arrived_over_network()
    try:
        if trace["crash"]:
            report(machine, trace["crash"])
            ended = "returned 0"     # Nothing of main() ran: the desktop's test only called the handler
        else:
            code, _ = machine.call("main", 0, 0)
            ended = "exit %d" % entry.exit_code if entry.exit_code is not None else "returned %d" % (code & 0xFFFFFFFF)
    except Aborted as aborted:
        console.aborted = aborted.code
        ended = "aborted"
    return console, ended


# ---------------------------------------------------------------- comparison

ENDING = {0: "returned 0", -1: "aborted", -2: "exit 1"}   # how the desktop's run ended, as this one tells it
RET = 0xD65F03C0                                           # the instruction that returns at once
SVC_BREAK = 0xD4000001 | (0x26 << 5)                       # svc #0x26: svcBreak, which ends the process
DUMP = 832                                                 # a ThreadExceptionDump, as the console's libraries lay it out


def neutralise(machine, name):
    """Makes one routine of the image return at once: a control, in the emulator's memory only."""
    machine.uc.mem_write(em.BASE + machine.executable.address(name), struct.pack("<I", RET))


def fields(line):
    return dict(word.split("=", 1) for word in line.split(" ") if "=" in word)


def record(console, ended):
    """What the entry point did, in the trace's own format."""
    c = console
    return [
        "end aborted=%u ran_away=%d iterations=%d now_ns=%d sleeps=%d ending=%s" % (
            c.aborted, c.ran_away, c.iterations, c.knobs["now_ns"], c.sleeps, ended),
        "display create=%s ranges_asked=%d range=%dx%d ranges_after_activation=%d activation_asks=%d activated=%d "
        "touch_reads=%d touches_reported=%d last_touch=%ux%u linear=%d begin_twice=%d end_without_begin=%d in_begin=%d "
        "begins=%d ends=%d closes=%d" % (
            ",".join(str(n) for n in c.create_calls), c.ranges_asked, c.range_w, c.range_h, c.ranges_after_activation,
            c.activation_asks, c.activated, c.touch_reads, c.touches_reported, c.last_touch_x, c.last_touch_y,
            c.linear_made, c.begin_twice, c.end_without_begin, c.in_begin, c.begins, c.ends, c.closes),
        "clock jumps=%d" % c.jumps,
        "requests " + " ".join(c.requests),
        "frames" + "".join(" %08x" % frame for frame in c.frames),
        "card " + " ".join(sorted({"sdmc:/", "sdmc:/switch/"} | {folder + "/" for folder in c.folders} | set(c.files))),
    ]


def desktop_record(trace):
    """The desktop's record of its run, told the way this file tells a run."""
    times = [poll["now_ns"] for poll in trace["polls"]]
    lines = ["card " + " ".join(trace["card"]), "clock jumps=%d" % sum(b - a >= AWAY_NS for a, b in zip(times, times[1:]))]
    for line in trace["lines"]:
        if line.startswith("end "):
            state = fields(line)
            rc = int(state.pop("rc"))
            state["ending"] = ENDING.get(rc, "returned %d" % rc)
            line = "end " + " ".join("%s=%s" % (key, value) for key, value in state.items())
        lines.append(line)
    return lines


def same_text(mine, theirs):
    """The same text, allowing how long things took to differ by one: the two
    tell ms and s from clocks that differ by well under a millisecond."""
    # Where an abort was called from is an address of the build that ran: the desktop's and the .nro's differ.
    mine, theirs = (re.sub(r"called from 0x[0-9a-f]+", "called from 0x*", text) for text in (mine, theirs))
    if mine == theirs:
        return True
    times = lambda text: re.findall(r"after (\d+) ", text)
    rounded = lambda text: re.sub(r"after \d+ ", "after ", text)
    a, b = times(mine), times(theirs)
    return bool(a) and a == b or (bool(a) and len(a) == len(b) and all(abs(int(x) - int(y)) <= 1 for x, y in zip(a, b))
                                  and rounded(mine) == rounded(theirs))


def card_text(console, path):
    return bytes(console.files[path]).decode("utf-8", "replace") if path in console.files else None


def compare(trace, console, ended):
    """Where the two runs part company."""
    problems = []
    kinds = lambda lines: {line.partition(" ")[0]: line.partition(" ")[2] for line in lines}
    theirs, ours = kinds(desktop_record(trace)), kinds(record(console, ended))
    for kind in ("end", "display", "clock", "requests", "frames", "card"):
        if kind not in theirs:
            problems.append("%s: the desktop's trace has none" % kind)
        elif kind == "end" and console.clock_off:
            problems.append("clock: at poll %d the desktop's clock read %d ns and the emulator's %d" % console.clock_off)
        elif theirs[kind] != ours[kind]:
            if kind == "end":
                # How it ended, whether it aborted or ran away, how many polls: the same.
                # Time: to within the tick of the counter, which the desktop's clock has not.
                a, b = fields(theirs[kind]), fields(ours[kind])
                if (all(a[key] == b[key] for key in a if key != "now_ns") and
                        abs(int(a["now_ns"]) - int(b["now_ns"])) <= 64 * int(a["iterations"]) + 1_000_000):
                    continue
            problems.append("%s: desktop '%s', emulator '%s'" % (kind, theirs[kind], ours[kind]))
    for path, content in trace["files"].items():
        theirs, mine = content.decode("utf-8", "replace"), card_text(console, path)
        if mine is None:
            problems.append("no %s on the card" % path)
        elif not same_text(mine, theirs):
            # A difference is told from where the two texts part, not from their first line.
            at = next((i for i, (a, b) in enumerate(zip(mine, theirs)) if a != b), min(len(mine), len(theirs)))
            where = "\n".join("  " + line for line in mine[:at].split("\n")[-2:] + ["  desktop: " + theirs[at:].split("\n")[0], "emulator: " + mine[at:].split("\n")[0]])
            problems.append("%s differs:\n%s" % (path, where))
    for path in console.files:
        if path not in trace["files"]:
            problems.append("%s on the card on the emulator's side only" % path)
    if console.knobs.get("nxlink") and b"".join(console.remote) != (card_text(console, kLog) or "").encode("utf-8"):
        problems.append("what the network log sent differs from what the card keeps:\n        sent: %s\n        card: %s" % (
            b"".join(console.remote)[:200], (card_text(console, kLog) or "")[:200]))
    if console.aborted:
        # The address is where the abort routine was told it was called from, less where the image sits.
        code = console.aborted
        line = "Aborted with %u-%04u, called from 0x%x" % (code & 0x1FF, code >> 9 & 0x1FFF, em.RETURN - em.BASE)
        if line not in (card_text(console, kLog) or ""):
            problems.append("the abort's line on the card is not '%s' but …%s" % (line, (card_text(console, kLog) or "")[-80:]))
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--traces", default=os.path.join(em.ROOT, "tests", "out-host", "traces"))
    parser.add_argument("--elf", default=os.path.join(em.ROOT, "tests", "build", "Hearthlight.elf"))
    parser.add_argument("--nro", default=os.path.join(em.ROOT, "Hearthlight.nro"))
    parser.add_argument("scenarios", nargs="*", help="a few scenarios by name; none: all")
    parser.add_argument("--untinted", action="store_true",
                        help="a control: the tint routine returns at once in the emulator's memory, as a broken build's would. "
                             "Every scenario that drew a frame must then differ")
    args = parser.parse_args()
    if not os.path.isdir(args.traces):
        print("No traces in %s: make -f Makefile.host traces" % args.traces, file=sys.stderr)
        return 1

    executable = em.Executable(args.elf)
    differences, compared = executable.compare_with_nro(args.nro)
    note = executable.sections[".note.gnu.build-id"]
    allowed = [(0, 0x80), (note[0] + 16, note[0] + note[1])]
    for offset, length in differences:
        if not any(start <= offset and offset + length <= end for start, end in allowed):
            print("%#08x: %d bytes of the .nro are not in the executable: it is not the .nro's code." % (offset, length))
            return 1
    print("1. Every byte of %s is in the executable at the address it has there, apart from its own header and build id." % os.path.basename(args.nro))

    print("2. Replaying the desktop's scenarios through the .nro's entry point")
    failed = run_ = drew = differing = 0
    started = time.time()
    for name in sorted(trace[:-len(".trace")] for trace in os.listdir(args.traces) if trace.endswith(".trace")):
        if args.scenarios and name not in args.scenarios:
            continue
        run_ += 1
        trace = read_trace(os.path.join(args.traces, name + ".trace"))
        try:
            machine = em.Machine(executable)
            if args.untinted:
                neutralise(machine, "_ZN2hl10apply_tintEPjmRKNS_10TintTablesE")
            machine.run_constructors()
            console, ended = run(machine, trace)
        except (RuntimeError, MemoryError, ValueError, KeyError) as error:
            print("   %-21s could not run: %s" % (name, error))
            failed += 1
            continue
        problems = compare(trace, console, ended)
        drew += bool(console.frames)
        differing += bool(problems) and bool(console.frames)
        print("   %-21s %s: %d polls, %d frames, %d service requests, %d files" % (
            name, "the same as on the desktop" if not problems else "DIFFERS", len(console.polls), len(console.frames),
            len(console.requests), len(console.files)))
        for problem in problems[:6]:
            print("        " + problem.replace("\n", "\n        "))
        failed += bool(problems)
    print("   %d scenarios, %d differ; %.1f s" % (run_, failed, time.time() - started))
    if args.untinted:
        # The control: a build whose tint did nothing must not pass the replay.
        print("CONTROL: with the tint routine neutralised, %d of the %d scenarios that drew a frame differ%s." % (
            differing, drew, ", as they must" if differing == drew and drew else " -- THE REPLAY WOULD NOT NOTICE"))
        return 0 if differing == drew and drew else 1
    print("RESULT: %s" % ("the .nro's entry point did what the desktop's did, in every scenario." if not failed else
                          "the entry point parts company with the desktop build; see above."))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
