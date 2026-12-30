#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Make message.wav: the soft sound g4-shell plays when the team writes in a help session.

Two notes, G and the D above it, each a sine with a little of its first two overtones, dying away.
Nothing recorded. 22050 Hz, mono, 16-bit, about six tenths of a second.

    python3 make-message.py [OUT.wav]
"""
import math
import struct
import sys
import wave

RATE = 22050
LONG = int(RATE * .62)
sound = [0.0] * LONG


def note(hertz, at, loud):
    first = int(at * RATE)
    for i in range(first, LONG):
        t = (i - first) / RATE
        turn = 2 * math.pi * hertz * t
        sound[i] += loud * min(t / .006, 1) * math.exp(-t * 7.5) * (
            math.sin(turn) + .28 * math.exp(-t * 9) * math.sin(2 * turn) + .10 * math.exp(-t * 16) * math.sin(3 * turn))


note(783.99, 0, .30)
note(1174.66, .11, .26)
with wave.open(sys.argv[1] if len(sys.argv) > 1 else "message.wav", "wb") as out:
    out.setnchannels(1)
    out.setsampwidth(2)
    out.setframerate(RATE)
    out.writeframes(b"".join(struct.pack("<h", int(32767 * v * min(1, (LONG - i) / (RATE * .05)))) for i, v in enumerate(sound)))
