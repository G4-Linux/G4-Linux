#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""grub-memory.py IMAGE KERNEL.exec LOG TOUCHED: for grub-memory.sh: which of the memory GRUB touched was never its own.
Its own: the parts of its core, what it claimed from the firmware, and the stack the firmware gave it. Ends
with 1 if there was any other."""
import bisect
import mmap
import struct
import sys


def segments(path):
    d = open(path, "rb").read()
    off, n = struct.unpack(">I", d[28:32])[0], struct.unpack(">H", d[44:46])[0]
    head = [struct.unpack(">8I", d[off + i * 32:off + i * 32 + 32]) for i in range(n)]
    return [(h[2], h[2] + h[5]) for h in head if h[0] == 1], d


def names(path):
    """The functions of GRUB's kernel: where each begins and ends."""
    d = segments(path)[1]
    off, size, n = struct.unpack(">I", d[32:36])[0], *struct.unpack(">HH", d[46:50])
    parts = [struct.unpack(">10I", d[off + i * size:off + i * size + 40]) for i in range(n)]
    found = []
    for p in parts:
        if p[1] == 2:
            text = parts[p[6]][4]
            for at in range(p[4], p[4] + p[5], 16):
                name, value, length, info = struct.unpack(">IIIB", d[at:at + 13])
                if info & 15 == 2:
                    found.append((value, value + max(length, 4), d[text + name:d.index(b"\0", text + name)].decode()))
    return sorted(found)


def core_on(image, kernel):
    """The parts of GRUB's core on this image, whatever file system has it: where the kernel's own bytes
    are, with a header before them that has the modules' part too. (The first on a disk is the firmware's.)"""
    d = segments(kernel)[1]
    first = struct.unpack(">8I", d[52:84])
    with open(image, "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as m:
        code = d[first[1]:first[1] + 4096]
        at = m.find(code)
        while at >= 0:
            head = m.rfind(b"\x7fELF\x01\x02", max(0, at - 1024), at)
            if head >= 0:
                n = struct.unpack(">H", m[head + 44:head + 46])[0]
                load = [struct.unpack(">8I", m[head + 52 + i * 32:head + 84 + i * 32]) for i in range(min(n, 16))]
                load = [h for h in load if h[0] == 1]
                if len(load) > 1 and head + load[0][1] == at:
                    return [(h[2], h[2] + h[5]) for h in load]
            at = m.find(code, at + 1)
    sys.exit("   there's no GRUB core with this kernel on " + image)


core, functions = core_on(*sys.argv[1:3]), names(sys.argv[2])
where = {name: begin for begin, _, name in functions}
own = [(a, b, "its core") for a, b in core]
regions, pc, regs, stack = [], None, {}, 0


def seen():
    global stack
    if pc is not None:
        stack = max(stack, regs[1])
    if pc == where["grub_ieee1275_claim"]:
        own.append((regs[3], regs[3] + regs[4], "claimed"))
    elif pc == where["grub_mm_init_region"]:
        regions.append((regs[3], regs[3] + regs[4]))


for line in open(sys.argv[3], errors="replace"):
    if line.startswith("NIP "):
        seen()
        pc, regs = int(line.split()[1], 16), {}
    elif line.startswith("GPR"):
        p = line.split()
        regs.update((int(p[0][3:]) + i, int(v, 16)) for i, v in enumerate(p[1:5]))
seen()


def who(at):
    i = bisect.bisect_right(functions, (at, 1 << 40, "")) - 1
    if i >= 0 and at < functions[i][1]:
        return f"{functions[i][2]}+{at - functions[i][0]:#x}"
    return f"a module, at {at:#x}" if any(a <= at < b for a, b in regions) else f"{at:#x}"


def left(a, b):
    """The parts of a..b that are none of GRUB's."""
    parts = [(a, b)]
    for x, y, _ in own:
        parts = [q for p, r in parts for q in ((p, min(r, x)), (max(p, y), r)) if q[0] < q[1]]
    return parts


own.append(((stack & ~4095) - 0x8000, (stack & ~4095) + 0x2000, "the stack"))
grub = core + regions           # (its programs are here: the kernel in its core, the modules in its heap)
bad, touched, high = [], 0, {}
for line in open(sys.argv[4]):
    kind, a, b, at = line.split()
    a, b, at = int(a, 16), int(b, 16), int(at, 16)
    if not any(x <= at < y for x, y in grub):
        continue
    if kind in "RW":            # (above 2 GB only its page is known)
        if left(a, b):
            high.setdefault(who(at), []).append((kind, a))
        continue
    touched += b - a
    bad += [(kind, p, r, at) for p, r in left(a, b)]
print("   its own: " + ", ".join(f"{a:#x}-{b:#x} ({what})" for a, b, what in sorted(own)))
print("   its heap: " + ", ".join(f"{a:#x}-{b:#x}" for a, b in regions))
print(f"   {touched >> 10} KB touched, {sum(r - p for _, p, r, _ in bad)} bytes of it not its own")
for kind, p, r, at in bad[:40]:
    print(f"   {'reads' if kind == 'r' else 'WRITES'} {p:#x}-{r:#x} ({r - p} bytes): {who(at)}")
for name, pages in sorted(high.items()):       # (the screen's memory, which the firmware has mapped)
    print(f"   draws on the screen, {len(pages)} pages from {min(p for _, p in pages):#x}: {name}")
low = min((a for a, _ in regions), default=0)
if low < 0x180000:              # (macrisc-no-low-claim.patch: some Macs' firmware keeps a page there for itself)
    print(f"   its heap begins below 1.5 MB, at {low:#x}")
    bad.append(low)
sys.exit(1 if bad or not regions or not touched else 0)
