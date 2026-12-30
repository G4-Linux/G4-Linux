#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""road-roots.py FOLDER: Macs that are made up, each a folder with the /proc, /sys, /run and /var/log that g4road.h reads.
The names, numbers and places are as a PowerBook6,2 and the reports of other Macs have them; the clocks of the others are made up."""
import os, struct, sys

TOP = sys.argv[1]
APPLE = 0x106b


def put(path, what):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f: f.write(what if isinstance(what, bytes) else struct.pack(">I", what) if isinstance(what, int) else what.encode())


def mac(name, cpu=1000, now=None, bus=133333333, types=(b"", b"DDR SDRAM"), speeds=(b"", b"PC2700U-25330"), bridge=0x34, chip=(0x10de, 0x0329), driver="nouveau", slot="0000:00:10.0", node="pci@f0000000/NVDA,Parent@10",
        pci_hz=None, status=0x0230, modules=None, power=None, clocks=None, log=None, cpufreq=True):
    r = os.path.join(TOP, name); dt = r + "/sys/firmware/devicetree/base"; pci = r + "/sys/bus/pci/devices"
    os.makedirs(dt, exist_ok=True); os.makedirs(r + "/proc", exist_ok=True); os.symlink("../sys/firmware/devicetree/base", r + "/proc/device-tree")
    c = dt + "/cpus/PowerPC,G4@0"
    put(c + "/clock-frequency", cpu * 10**6); put(dt + "/cpus/#address-cells", 1)
    if bus: put(c + "/bus-frequency", bus)
    if cpufreq:
        put(r + "/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", f"{(now or cpu) * 1000}\n"); put(r + "/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", f"{cpu * 1000}\n")
    if types: put(dt + "/memory@0/dimm-types", b"".join(t + b"\0" for t in types)); put(dt + "/memory@0/dimm-speeds", b"".join(t + b"\0" for t in speeds))
    dom = slot.split(":")[0]

    def device(where, vendor, dev, cls, of=None):
        d = f"{pci}/{where}"
        for k, v in (("vendor", vendor), ("device", dev)): put(f"{d}/{k}", f"0x{v:04x}\n")
        put(d + "/class", f"0x{cls:06x}\n"); put(d + "/config", struct.pack("<HHHH", vendor, dev, 7, status) + bytes(56))
        if of: os.makedirs(f"{dt}/{of}", exist_ok=True); os.symlink("../" * 4 + "firmware/devicetree/base/" + of, d + "/of_node")
        return d

    # each host bridge is in a domain of its own, and the network chip has one too
    device("0002:00:0e.0", APPLE, 0x36, 0x060000)
    if bridge: device(f"{dom}:00:0b.0", APPLE, bridge, 0x060000)
    if chip:
        d = device(slot, *chip, 0x030000, node)
        if driver: os.makedirs(f"{r}/sys/bus/pci/drivers/{driver}", exist_ok=True); os.symlink(f"../../drivers/{driver}", d + "/driver")
        if pci_hz: put(f"{dt}/{os.path.dirname(node)}/clock-frequency", pci_hz)
        for k, v in (clocks or {}).items(): put(f"{dt}/{node}/{k}", v)
    for k, v in (modules or {}).items(): put(f"{r}/sys/module/{k}", f"{v}\n")
    if power: put(r + "/run/g4linux/power", power)
    if log is not None: put(r + "/var/log/Xorg.0.log", log)


def lines(name, *more): return "".join(f"[    42.{i:03d}] {l}\n" for i, l in enumerate(["(==) Using config directory: \"/etc/X11/xorg.conf.d\"", "(II) Loading /usr/lib/xorg/modules/drivers/%s_drv.so" % name.lower(),
    f"(II) {name}(0): Creating default Display subsection", *more, f"(II) {name}(0): Setting screen physical size to 270 x 203", "(II) GLX(0): Initialized DRI2 GL provider"]))


NV = "source=adapter\nmode=automatic\ncpu_mhz=749\ncpu_max_mhz=999\ngpu_core_mhz=150.0\ngpu_memory_mhz=202.5\ngpu_low_mhz=100\ngpu_high_mhz=150\n"
UP = "(II) NOUVEAU(0): Pictures go to the card over AGP, at 4x"
ATI = dict(chip=(0x1002, 0x4e50), driver="radeon", node="pci@f0000000/ATY,JasperParent@10", cpu=1500, now=749, bus=166666666, clocks={"ATY,SCLK": 391800, "ATY,MCLK": 202900})

mac("agp4x", now=749, power=NV, log=lines("NOUVEAU", UP), modules={"nouveau/parameters/agp_up": -1, "nouveau/parameters/agp_up_changes": 8})
mac("agp4x-no-log", power=NV, modules={"nouveau/parameters/agp_up": -1, "nouveau/parameters/agp_up_changes": 8})
mac("agp2x-told", power=NV, modules={"nouveau/parameters/agp_up": 2, "nouveau/parameters/agp_up_changes": 8})
# the driver says so, and the kernel gave it no buffer: it isn't used
mac("agp-refused", log=lines("NOUVEAU", UP), modules={"nouveau/parameters/agp_up": -1, "nouveau/parameters/agp_up_changes": 0})
mac("agp-as-pci", log=lines("NOUVEAU"), modules={"nouveau/parameters/agp_up": -1, "nouveau/parameters/agp_up_changes": 0})
mac("agp-old-kernel", log=lines("NOUVEAU"))
mac("radeon", **ATI, log=lines("RADEON", "(II) RADEON(0): Acceleration enabled"), modules={"radeon/parameters/agpmode": -1})
mac("radeon-agp", **ATI, log=lines("RADEON", "(II) RADEON(0): Acceleration enabled"), modules={"radeon/parameters/agpmode": 4})
mac("radeon-by-hand", **ATI, log=lines("RADEON", "(EE) RADEON(0): GPU accel disabled or not working, using shadowfb for KMS"), modules={"radeon/parameters/agpmode": -1})
mac("safe", chip=(0x10de, 0x0189), driver=None, log=lines("FBDEV"), power="source=adapter\ncpu_mhz=999\n")
mac("safe-no-log", chip=(0x10de, 0x0189), driver=None)
# a Power Mac's card in a PCI slot; its bus says its clock, or it doesn't
SLOT = dict(chip=(0x1002, 0x5159), driver="radeon", slot="0001:10:12.0", node="pci@f2000000/ATY,RV100Parent@12", cpu=400, bus=100000000, cpufreq=False, types=(b"SDRAM",), speeds=(b"PC100-322S",), log=lines("RADEON"), modules={"radeon/parameters/agpmode": -1})
mac("pci33", **SLOT, pci_hz=33333333)
mac("pci66", **SLOT, pci_hz=66666666)
mac("pci-no-66", **SLOT, status=0x0210)
mac("pci-not-said", **SLOT)
mac("rage", chip=(0x1002, 0x5046), driver="aty128fb", node="pci@f0000000/ATY,Rage128Pro@10", bridge=0x20, types=None, log=lines("R128"))
mac("no-chip", chip=None, bridge=None, types=None, bus=None)
# nonsense: a short cell, a clock no Mac has, text where a number should be, a log with half a line
mac("nonsense", bus=5, chip=(0x1002, 0x4e50), driver="radeon", node="pci@f0000000/ATY,X@10", clocks={"ATY,SCLK": b"\0\1", "ATY,MCLK": 4000000000}, types=(b"",), speeds=(b"PC",), power="gpu_core_mhz=\ngpu_memory_mhz=fast\n=\n\ngpu_core", log="RADEON(0): over AGP, at x\n(0): \n(II) RADEON(0)")
os.makedirs(os.path.join(TOP, "empty"))
