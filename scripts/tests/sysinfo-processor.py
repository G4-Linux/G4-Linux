#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""System Information's processor page, on Macs that are made up here: what it says of the caches and of how many processors there are and are in use. Builds shell/g4-sysinfo.c with its folders elsewhere; needs a C compiler and GTK 3, no screen.
sysinfo-processor.py [SOURCE]: another g4-sysinfo.c in its place"""
import os, struct, subprocess, sys, tempfile
SHELL = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__)))), "shell"); SRC = sys.argv[1] if len(sys.argv) > 1 else SHELL + "/g4-sysinfo.c"; bad = 0
MAIN = r"""
int main(void)
{
	read_cpu();
	for (int i = 0; i < ncaches; i++) {
		g_autofree char *v = cache_text(&caches[i], TRUE);
		printf("L%d%c %s\n", caches[i].level, caches[i].kind, v);
	}
	printf("%s; %d of %d\n", cpu.name, cpu.count, cpu.there);
	return 0;
}
"""


def mac(T, pvr, l2, nodes=1, inuse=1, mhz=1800, l3=0):     # l2, l3: KB as the firmware says them; None: no such node
    os.system(f"rm -rf '{T}/dt' '{T}/cpu0'"); w = lambda p, v: (os.makedirs(os.path.dirname(p), exist_ok=True), open(p, "wb").write(v if isinstance(v, bytes) else struct.pack(">I", v)))
    for n in range(nodes):
        d = f"{T}/dt/cpus/PowerPC,G4@{n}"; w(d + "/device_type", b"cpu\0"); w(d + "/clock-frequency", mhz * 10**6)
        for k, name, kb in ((d + "/l2-cache#1", b"l2-cache\0", l2), (d + "/l2-cache#1/l3-cache", b"l3-cache\0", l3 or None)):
            if kb is not None:
                w(k + "/device_type", b"cache\0"); w(k + "/name", name); w(k + "/d-cache-size", kb << 10); w(k + "/d-cache-sets", (kb << 10) // 512); w(k + "/d-cache-line-size", 64 if kb else 96); w(k + "/clock-frequency", 900 * 10**6)
    os.makedirs(f"{T}/dt/cpus/l2-cache-of-nobody", exist_ok=True)
    for i, (lev, typ, kb) in enumerate([(1, "Data", 32), (1, "Instruction", 32)] + ([(2, "Unified", l2)] if l2 is not None else []) + ([(3, "Unified", l3)] if l3 else [])):
        for k, v in (("level", lev), ("type", typ), ("size", f"{kb}K"), ("ways_of_associativity", 8 if kb else 0), ("coherency_line_size", (32 if lev == 1 else 64) if kb else 96)): w(f"{T}/cpu0/cache/index{i}/{k}", f"{v}\n".encode())
    open(T + "/cpuinfo", "w").write("".join(f"processor\t: {i}\ncpu\t\t: 74xx, altivec supported\nclock\t\t: {mhz}.000000MHz\nrevision\t: 2.2 (pvr {pvr} 0202)\nbogomips\t: 49.81\n\n" for i in range(inuse)) + "timebase\t: 24907667\nplatform\t: PowerMac\n")
    return subprocess.run([T + "/t"], capture_output=True, text=True, check=True).stdout.splitlines()


def check(what, right, got):
    global bad
    bad += not right; print("ok:" if right else "BAD:", what, "" if right else got)


with tempfile.TemporaryDirectory(prefix="sysinfo-") as T:
    s = open(SRC).read()
    for a, b in (('#define DT "/proc/device-tree"', f'#define DT "{T}/dt"'), ('#define CPU0 "/sys/devices/system/cpu/cpu0"', f'#define CPU0 "{T}/cpu0"'), ('"/proc/cpuinfo"', f'"{T}/cpuinfo"'), ("int main(", "int its_own_main(")): assert a in s, a; s = s.replace(a, b)
    open(T + "/t.c", "w").write(s + MAIN); flags = subprocess.run("make -s -n -C '%s' g4-sysinfo -W g4-sysinfo.c | grep -oE -- '-(D|l|I|std=)[^ ]*'; pkg-config --cflags --libs gtk+-3.0" % SHELL, shell=True, capture_output=True, text=True).stdout.split()
    subprocess.run(["cc", "-w", "-I", SHELL, "-o", T + "/t", T + "/t.c", *flags, "-lm"], check=True)
    o = mac(T, "8004", 0, nodes=2); check("a card with two 7448, whose firmware says 0: 1 MB, as fast as the chip", "L2U 1 MB unified, 8-way, at 1.8 GHz" in o, o); check("and one of its two processors is in use", o[-1] == "PowerPC G4 (7448); 1 of 2", o)
    o = mac(T, "8004", 1024, nodes=2, inuse=2); check("firmware that says it, and both in use: as it says", "L2U 1 MB unified, 2-way, 64-byte lines, at 900 MHz" in o or any(l.startswith("L2U 1 MB unified") and "900 MHz" in l for l in o), o); check("two of two", o[-1].endswith("2 of 2"), o)
    for pvr, kb in (("8003", "512 KB"), ("8002", "512 KB"), ("8001", "256 KB"), ("8000", "256 KB")): o = mac(T, pvr, 0, mhz=1000); check(f"pvr {pvr} and 0: {kb}", f"L2U {kb} unified, 8-way, at 1 GHz" in o, o)
    o = mac(T, "800c", 0); check("a 7410 and 0: no L2 is shown, nor '0 bytes'", not any(l.startswith("L2") or "0 bytes" in l for l in o) and sum(l.startswith("L1") for l in o) == 2, o)
    o = mac(T, "8001", 0, l3=2048); check("a 7455 with an L3: both, in their order", [l[:3] for l in o[:-1]] == ["L1I", "L1D", "L2U", "L3U"] and "L2U 256 KB" in o[2] and "L3U 2 MB" in o[3], o)
    o = mac(T, "8002", 512); check("a PowerBook's: unchanged, one of one", any(l.startswith("L2U 512 KB") for l in o) and o[-1].endswith("1 of 1"), o)
    o = mac(T, "8003", None); check("no L2 in the firmware at all: none is claimed", not any(l.startswith("L2") for l in o), o)
print(f"{bad} faults"); sys.exit(bad > 0)
