#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""For store-apps.sh: two very small programs that show three bands of known colours, red over green over blue, so that an emulator's
own picture can be judged: colours.com for a PC (DOSBox), colours.gba for a Game Boy Advance (mGBA).
  store-apps-files.py FOLDER"""
import struct, sys
to = sys.argv[1]
# 320 by 200 in 256 colours; 20,480 points each of colour 4, 2 and 1; then nothing more
band = lambda colour: bytes([0xB0, colour, 0xB9, 0x00, 0x50, 0xF3, 0xAA])
open(to + "/colours.com", "wb").write(bytes.fromhex("fc b81300 cd10 b800a0 8ec0 31ff") + band(4) + band(2) + band(1) + b"\xEB\xFE")
# Mode 3, 240 by 160, each point a number: 12,800 points each of 0x001F, 0x03E0 and 0x7C00
code = [0xE3A00301, 0xE3A01B01, 0xE2811003, 0xE1C010B0,     # r0 = 0x04000000, r1 = 0x403: mode 3 with its one layer
        0xE3A02406,                                         # r2 = 0x06000000, the picture
        0xE3A0301F, 0xEB000004, 0xE3A03E3E, 0xEB000002, 0xE3A03B1F, 0xEB000000, 0xEAFFFFFE,     # three bands, then stop here
        0xE3A04C32, 0xE0C230B2, 0xE2544001, 0x1AFFFFFC, 0xE1A0F00E]     # a band: r4 = 12800; put r3, step on; until r4 is 0
rom = bytearray(0x200); rom[0:4] = struct.pack("<I", 0xEA00002E); rom[0xA0:0xA7] = b"COLOURS"; rom[0xB2] = 0x96
rom[0xBD] = (-sum(rom[0xA0:0xBD]) - 0x19) & 0xFF; rom[0xC0:0xC0 + 4 * len(code)] = struct.pack(f"<{len(code)}I", *code)
open(to + "/colours.gba", "wb").write(rom)
