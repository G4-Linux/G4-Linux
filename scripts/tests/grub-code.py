#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""grub-code.py FOLDER [CORE...]: are the corrections without which GRUB can stop a real Mac before the menu
("Invalid memory access") in the GRUB of this FOLDER (/usr/lib/grub/powerpc-ieee1275)? Read from its machine
code, whatever its package's record says: an emulated Mac starts with or without them. And is each CORE (what
the firmware starts, made by grub-mkimage) made of this folder's kernel and modules, byte for byte?

A line for each thing that is wrong; ends with 1 if there was any. The corrections are four patches in
forge/portage/patches/sys-boot/grub: macrisc-no-low-claim, realloc-own-bytes, heap-last-page and
hfsplus-folder-records."""
import os
import struct
import sys


class Elf:
    def __init__(self, path):
        self.d = d = open(path, "rb").read()
        if d[:6] != b"\x7fELF\x01\x02":
            raise ValueError(f"{path} is no program for a PowerPC")
        off, n = struct.unpack(">I", d[28:32])[0], struct.unpack(">H", d[44:46])[0]
        head = [struct.unpack(">8I", d[off + i * 32:off + i * 32 + 32]) for i in range(n)]
        self.load = [(h[2], d[h[1]:h[1] + h[4]]) for h in head if h[0] == 1]
        off, size, n = struct.unpack(">I", d[32:36])[0], *struct.unpack(">HH", d[46:50])
        parts = [struct.unpack(">10I", d[off + i * size:off + i * size + 40]) for i in range(n)] if off else []
        self.names = {}         # name: (address, length, the part it's in, 0 for one it needs from elsewhere)
        for p in parts:
            if p[1] == 2:
                for at in range(p[4], p[4] + p[5], 16):
                    name, value, length, _, _, part = struct.unpack(">IIIBBH", d[at:at + 16])
                    name = parts[p[6]][4] + name
                    self.names[d[name:d.index(b"\0", name)].decode()] = (value, length, part)

    def code(self, name):
        """A function's instructions, with their addresses. (A compiler may have added to its name.)"""
        for full, (address, length, part) in self.names.items():
            if part and length and full.split(".")[0] == name:
                for start, data in self.load:
                    if start <= address < start + len(data):
                        words = struct.unpack(f">{length // 4}I", data[address - start:address - start + length // 4 * 4])
                        return [(address + 4 * i, w) for i, w in enumerate(words)]
        raise ValueError(f"there's no {name} in it")

    def __contains__(self, name):
        return name in self.names


def signed(v, bits):
    return v - (1 << bits) if v >> (bits - 1) else v


def handed(kernel, function, callees, register, start):
    """What FUNCTION hands to the first of CALLEES that it calls in REGISTER: (START's value, times, plus), or None if that can't be told.
    START(instruction, register it loads) says whether an instruction loads the value that is counted from."""
    targets, known = {kernel.names[c][0] for c in callees if c in kernel}, {}
    for address, w in kernel.code(function):
        op, d, a, b = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31
        if op == 18:                                                    # b, bl
            if address + signed(w & 0x3fffffc, 26) in targets:
                return known.get(register)
            if w & 1:                                                   # (a call leaves r14 to r31 as they are)
                known = {r: v for r, v in known.items() if r >= 14}
        elif start(w):
            known[d] = (1, 0)
        elif op == 14 and a and known.get(a):                           # addi
            known[d] = (known[a][0], known[a][1] + signed(w & 0xffff, 16))
        elif op == 21 and not w >> 6 & 31 and w >> 1 & 31 == 31 - b and known.get(d):    # slwi
            known[a] = (known[d][0] << b, known[d][1] << b)
        elif op == 31 and w >> 1 & 1023 == 444 and d == b:              # mr
            known[a] = known.get(d)
        elif op not in (10, 11, 16, 36, 37, 38, 44):                    # (comparisons, branches and stores change none)
            known[d] = None
            if op in (20, 21, 23, 24, 25, 26, 27, 28, 29, 31):          # (the logical ones write the other register)
                known[a] = None
    raise ValueError(f"{function} doesn't call {callees[0]}")


def modules(core):
    """The modules in a core: its second part begins with "gmim", and has them one behind the other, each after its kind and length."""
    for _, data in core.load[1:]:
        if data[:4] == b"gmim":
            at, end = struct.unpack(">II", data[4:12])
            while at + 8 <= end:
                kind, length = struct.unpack(">II", data[at:at + 8])
                if length < 8:
                    break
                if kind == 0:
                    yield data[at + 8:at + length]
                at += length
            return
    raise ValueError("it has no modules")


def look(folder, cores):
    names, kernel = Elf(f"{folder}/kernel.exec"), Elf(f"{folder}/kernel.img")
    if names.load != kernel.load:
        yield "kernel.img isn't what kernel.exec has the names of"
        return
    size_of_block = lambda w: w >> 26 == 32 and w & 0xffff == 4         # lwz rD,4(rA): the header's second word
    n = handed(names, "grub_realloc", ["grub_memmove", "grub_memcpy"], 5, size_of_block)
    if n != (16, -16):
        yield "a block that moves takes more along than it held" if n == (16, 0) else f"grub_realloc copies what this can't tell ({n})"
    code = names.code("grub_regions_claim")
    heap = [i for i, (at, w) in enumerate(code) if w >> 26 == 18 and w & 1 and at + signed(w & 0x3fffffc, 26) == names.names["grub_mm_init_region"][0]]
    if not heap:
        yield "grub_regions_claim gives the heap nothing"
    for i in heap:                                                      # addi r4,rN,-4096 on the way to the call
        if not any(w & 0xffe0ffff == 0x3880f000 for _, w in code[max(0, i - 12):i]):
            yield "the heap has the last page of what was claimed in it too"
    # (What GRUB does differently on a Mac is a row of calls, each with the number of a flag: 10 and 12 are only a Mac's.)
    code, rows, end = names.code("grub_ieee1275_find_options"), [], 0
    for (_, li), (at, w) in zip(code, code[1:]):
        if li >> 16 == 0x3860 and w >> 26 == 18 and w & 1 and at + signed(w & 0x3fffffc, 26) == names.names["grub_ieee1275_set_flag"][0]:
            if at != end + 8:
                rows.append([])
            rows[-1].append(li & 0xffff)
            end = at
    if not any({5, 10, 12} <= set(r) for r in rows):
        yield "it claims memory below 1.5 MB on a Mac"
    if "grub_zalloc" not in Elf(f"{folder}/hfsplus.mod"):
        yield "hfsplus.mod takes a file's forks from a folder's record too"
    ours = {}
    for f in os.listdir(folder):
        if f.endswith(".mod"):
            ours[open(f"{folder}/{f}", "rb").read()] = f
    for path in cores:
        core = Elf(path)
        if core.load[0] != kernel.load[0]:
            yield f"{path} has another kernel"
        inside = [next((f for data, f in ours.items() if m[:len(data)] == data and not m[len(data):].strip(b"\0")), None) for m in modules(core)]
        if None in inside:
            yield f"{path} has {inside.count(None)} of its {len(inside)} modules from another build"
        if "hfsplus.mod" not in inside:
            yield f"{path} has no hfsplus.mod"


wrong = 0
try:
    for line in look(sys.argv[1], sys.argv[2:]):
        wrong += 1
        print(f"GRUB: {line}")
except (OSError, ValueError, KeyError, struct.error) as e:
    wrong += 1
    print(f"GRUB couldn't be looked at: {e!r}")
sys.exit(wrong > 0)
