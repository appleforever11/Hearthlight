#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Hearthlight is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU
# General Public License for more details.
#
"""Checks an .nro's header against the rules kaiHEN's loader applies to it.

The rules are those of roGetImageLayout, in kaiHEN's ro/source/image.cpp: an
.nro that breaks any of them is not loaded. Nothing here runs the build; this
is the loader's first look at the file, repeated.

    python3 tools/check_nro.py Hearthlight.nro
"""

import struct
import sys

PAGE = 0x1000
# Where each field of the 0x80-byte header is, as image.cpp names them.
FIELD = dict(magic=0x10, version=0x14, image_size=0x18, flags=0x1C, text_offset=0x20, text_size=0x24, ro_offset=0x28,
             ro_size=0x2C, data_offset=0x30, data_size=0x34, bss_size=0x38, reserved=0x3C)


def check(data):
    """(the rules as (text, kept), the header's fields)."""
    word = lambda name: struct.unpack_from("<I", data, FIELD[name])[0]
    h = {name: word(name) for name in FIELD}
    aligned = lambda size: size != 0 and size % PAGE == 0
    rules = [
        ("carries the homebrew mark", data[8:16] == b"HOMEBREW"),
        ("the magic is NRO0", h["magic"] == 0x304F524E),
        ("the format version is 0", h["version"] == 0),
        ("the flags are none, or the read-only header", h["flags"] <= 1),
        ("the reserved word is 0", h["reserved"] == 0),
        ("the image size is a whole number of pages", aligned(h["image_size"])),
        ("the bss is a whole number of pages, or empty", h["bss_size"] % PAGE == 0),
        ("the code starts at the beginning of the image", h["text_offset"] == 0),
        ("all three segments are there", h["text_size"] != 0 and h["ro_size"] != 0 and h["data_size"] != 0),
        ("each segment is a whole number of pages", all(h[name] % PAGE == 0 for name in ("text_size", "ro_size", "data_size"))),
        ("the read-only segment follows the code", h["ro_offset"] == h["text_size"]),
        ("the data segment follows that", h["data_offset"] == h["ro_offset"] + h["ro_size"]),
        ("the data segment ends the image", h["image_size"] == h["data_offset"] + h["data_size"]),
        ("the file holds the whole image", len(data) >= h["image_size"]),
    ]
    return rules, h


def main():
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    data = open(sys.argv[1], "rb").read()
    rules, h = check(data)
    if len(data) < 0x80:
        print("%s is too short to hold a header." % sys.argv[1])
        return 1
    for text, kept in rules:
        print("  %s  %s" % ("kept" if kept else "BROKEN", text))
    print("image %#x = code %#x + read-only %#x + data %#x; bss %#x; %d bytes in the file after that (icon and title data)" % (
        h["image_size"], h["text_size"], h["ro_size"], h["data_size"], h["bss_size"], len(data) - h["image_size"]))
    if not all(kept for _, kept in rules):
        print("RESULT: kaiHEN's loader would not load this file.")
        return 1
    print("RESULT: every rule of kaiHEN's loader is kept.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
