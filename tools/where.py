#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Hearthlight is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU
# General Public License for more details.
#
"""Says which function of the build an address in last-run.txt belongs to.

When the app dies before the end, it writes addresses to its log: where it was
told an abort was called from, and where the processor faulted. They are
counted from the start of the image, as they are in Hearthlight.elf, the build's
own file: pass them with the ELF of the very build that wrote the log.

    python3 tools/where.py Hearthlight.elf 0x1230c 0x126b8

The name comes from the ELF's table of functions; the source line comes with
devkitPro's tools (DEVKITPRO, /opt/devkitpro by default), when the ELF has it.
"""

import bisect
import os
import subprocess
import sys


def functions(elf):
    """(sorted addresses, names): every function in the ELF."""
    listing = subprocess.run([os.path.join(os.environ.get("DEVKITPRO", "/opt/devkitpro"), "devkitA64", "bin",
                                           "aarch64-none-elf-nm"), "-n", "--defined-only", elf],
                             capture_output=True, text=True, check=True).stdout
    starts, names = [], []
    for line in listing.splitlines():
        fields = line.split(maxsplit=2)
        if len(fields) == 3 and fields[1] in "TtWw":
            starts.append(int(fields[0], 16)), names.append(fields[2])
    return starts, names


def main():
    if len(sys.argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    elf, starts, names = sys.argv[1], *functions(sys.argv[1])
    tool = os.path.join(os.environ.get("DEVKITPRO", "/opt/devkitpro"), "devkitA64", "bin", "aarch64-none-elf-addr2line")
    for text in sys.argv[2:]:
        address = int(text, 16)
        if not starts or address < starts[0]:
            print("%s: before the first function of the build" % text)
            continue
        index = bisect.bisect_right(starts, address) - 1
        # An abort is told where to come back to: the word after its call.
        line = subprocess.run([tool, "-e", elf, "-f", hex(address - 4)], capture_output=True, text=True).stdout.splitlines()
        print("%s: %s + %#x%s" % (text, names[index], address - starts[index],
                                  "" if len(line) < 2 or line[1].endswith(":0") or line[1].startswith("?") else "  (%s)" % line[1]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
