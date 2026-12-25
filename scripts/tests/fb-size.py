#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""g4-fb-size: which size a Rage 128's screen gets, from what the monitor says of itself.   python3 -I scripts/tests/fb-size.py
Every timing it gives goes through the driver's own sums (aty128_var_to_crtc and back, transcribed below) and X's comparison: X takes
a size only if the driver gives it back unchanged.   fb-size.py --edid 1920x1080: such a monitor's EDID, for graphics-qemu-ati.sh"""
import os, re, subprocess, sys, tempfile

TOOL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../branding/system/g4-fb-size")
FIRST = {"1920x1080": (14850, 1920, 280, 88, 44, 1080, 45, 4, 5, 0x1E), "1680x1050": (14625, 1680, 560, 104, 176, 1050, 39, 3, 6, 0x1C),
         "1366x768": (8550, 1366, 426, 70, 143, 768, 30, 3, 3, 0x1E), "1280x1024": (10800, 1280, 408, 48, 112, 1024, 42, 1, 3, 0x1E),
         "1440x900": (10650, 1440, 464, 80, 152, 900, 34, 3, 6, 0x1C), "1600x1200": (16200, 1600, 560, 64, 192, 1200, 50, 1, 3, 0x1E),
         "2560x1440": (24150, 2560, 160, 48, 32, 1440, 41, 3, 5, 0x1A), "1024x768": (6500, 1024, 320, 24, 136, 768, 38, 3, 6, 0x18)}


def edid(first, digital=False, standard=((1280, 2),), established=(0x21, 0x08), ranges=(50, 76, 30, 83), broken=False):
    b = bytearray(128)
    b[0:8], b[8:10], b[18:21], b[35:37] = bytes.fromhex("00ffffffffffff00"), b"\x1c\x8c", bytes((1, 3, 0x80 if digital else 0x0E)), bytes(established)
    b[38:54] = b"\1\1" * 8
    for i, (x, ratio) in enumerate(standard):
        b[38 + 2 * i:40 + 2 * i] = bytes((x // 8 - 31, ratio << 6))
    if first:
        c, ha, hb, hf, hs, va, vb, vf, vs, flags = FIRST[first]
        b[54:72] = bytes((c & 255, c >> 8, ha & 255, hb & 255, ha >> 8 << 4 | hb >> 8, va & 255, vb & 255, va >> 8 << 4 | vb >> 8, hf & 255, hs & 255,
                          (vf & 15) << 4 | vs & 15, hf >> 8 << 6 | hs >> 8 << 4 | vf >> 4 << 2 | vs >> 4, 0, 0, 0, 0, 0, flags))
    if ranges:
        b[72:90] = b"\0\0\0\xfd\0" + bytes(ranges) + b"\x11\0\x0a      "
    b[127] = -sum(b[:127]) % 256 ^ (1 if broken else 0)
    return bytes(b)


def driver_keeps(line, sync):
    """The timing of a Modeline through aty128fb and back; True if X finds it unchanged."""
    ha, h1, h2, ht, va, v1, v2, vt = line
    right, hs, left, lower, vs, upper = h1 - ha, h2 - h1, ht - h2, v1 - va, v2 - v1, vt - v2
    xres = ha + 7 & ~7
    disp, total, wid, start = (xres >> 3) - 1, (xres + right + hs + left >> 3) - 1, min(max(hs + 7 >> 3, 1), 0x3F), (xres >> 3) - 1 << 3
    start += right
    vwid, vstart, vtotal = min(max(vs, 1), 0x1F), va - 1 + lower, va + upper + vs + lower - 1
    total, st, dly = total & 0x1FF, start >> 3 & 0x1FF, start & 7
    back = (disp + 1 << 3, (st - disp << 3) + dly, wid << 3, (total - st - wid << 3) - dly, vstart - (va - 1), vwid, vtotal - vstart - vwid)
    return back == (ha, right, hs, left, lower, vs, upper) and vtotal <= 0x7FF and disp <= 0xFF


def main():
    if sys.argv[1:2] == ["--edid"]:
        sys.stdout.buffer.write(edid(sys.argv[2]))
        return 0
    bad = 0
    with tempfile.TemporaryDirectory() as root:
        os.makedirs(root + "/sys/class/graphics/fb0"), os.makedirs(root + "/etc/g4linux"), os.makedirs(root + "/proc/device-tree/pci@f0000000/ATY,Rage128Ps@10")

        def is_(what, want, edids=(), now="640,480", mem=16, name="ATY Rage128", cmdline="quiet splash", conf=None, model="PowerMac3,3"):
            nonlocal bad
            for d in os.listdir(root + "/proc/device-tree/pci@f0000000"):
                for f in os.listdir(root + "/proc/device-tree/pci@f0000000/" + d):
                    os.unlink(root + "/proc/device-tree/pci@f0000000/%s/%s" % (d, f))
            for i, e in enumerate(edids):
                d = root + "/proc/device-tree/pci@f0000000/ATY,Rage128Ps@1%d" % i
                os.makedirs(d, exist_ok=True)
                open(d + "/EDID", "wb").write(e)
            open(root + "/sys/class/graphics/fb0/name", "w").write(name + "\n"), open(root + "/proc/cmdline", "w").write(cmdline + "\n")
            open(root + "/proc/device-tree/model", "w").write(model + "\0")
            open(root + "/size", "w").write("%s,%d\n" % (now, mem << 20)), open(root + "/etc/g4linux/screen.conf", "w").write(conf or "")
            r = subprocess.run([sys.executable, "-I", TOOL], env={"G4_FB_ROOT": root}, capture_output=True, text=True)
            m = re.search(r'Modeline "(\d+x\d+)" ([\d.]+) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) ([+-])hsync ([+-])vsync', r.stdout)
            got = m[1] if m else ("nothing" if r.returncode == 0 and not r.stdout and not r.stderr else "exit %d: %s" % (r.returncode, r.stdout + r.stderr))
            why = "" if got == want else "'%s', not '%s'" % (got, want)
            if m and not why:
                line = tuple(int(n) for n in m.groups()[2:10])
                h = re.search(r"HorizSync ([\d.]+) - ([\d.]+)\n\tVertRefresh ([\d.]+) - ([\d.]+)", r.stdout)
                khz, hz = float(m[2]) * 1000 / line[3], float(m[2]) * 1e6 / line[3] / line[7]
                why = "" if driver_keeps(line, m[11] + m[12]) else "the driver would change it"
                why = why or ("" if float(h[1]) <= khz <= float(h[2]) and float(h[3]) <= hz <= float(h[4]) else "outside its own ranges")
                why = why or ("" if 55 <= hz <= 80 and 'Modes "%s"' % want in r.stdout else "%.1f Hz" % hz)
            print("ok   %s: %s" % (what, want) if not why else "FAIL %s: %s" % (what, why))
            bad += bool(why)

        for size in ("1920x1080", "1680x1050", "1280x1024", "1440x900", "1600x1200", "1024x768"):
            is_("a monitor on VGA that asks for it", size, [edid(size)])
        is_("no eights across (1366): the largest besides that isn't taller than it", "1024x768", [edid("1366x768")])
        is_("more than the chip's memory holds", "1280x1024", [edid("1920x1080")], mem=6)
        is_("8 MB are enough for 1920x1080", "1920x1080", [edid("1920x1080")], mem=8)
        is_("wider than the driver can", "1280x1024", [edid("2560x1440")])
        is_("no first timing: the largest it names", "1280x1024", [edid(None)])
        is_("already there", "nothing", [edid("1024x768")], now="1024,768")
        is_("the Mac starts with 1024x768, the monitor asks for more", "1920x1080", [edid("1920x1080")], now="1024,768")
        is_("a digital plug", "nothing", [edid("1920x1080", digital=True)])
        is_("an EDID that isn't sound", "nothing", [edid("1920x1080", broken=True)])
        is_("cut off", "nothing", [edid("1920x1080")[:100]])
        is_("none at all", "nothing")
        is_("two monitors", "nothing", [edid("1920x1080"), edid("1280x1024")])
        is_("without ranges", "1920x1080", [edid("1920x1080", ranges=None)])
        is_("ranges that don't hold its own first timing", "1920x1080", [edid("1920x1080", ranges=(56, 61, 30, 60))])
        is_("another chip", "nothing", [edid("1920x1080")], name="nouveaudrmfb")
        is_("a Titanium PowerBook with such a monitor", "nothing", [edid("1920x1080")], now="1024,768", model="PowerBook3,2")
        is_("a Cube", "1920x1080", [edid("1920x1080")], model="PowerMac5,1")
        is_("Safe graphics", "nothing", [edid("1920x1080")], cmdline="quiet g4linux.graphics=safe")
        is_("a size among the start-up options", "nothing", [edid("1920x1080")], cmdline="video=aty128fb:1024x768@75")
        is_("the owner's own size", "1280x1024", [edid("1920x1080")], conf="# mine\nSIZE=1280x1024\n")
        is_("a smaller one than the Mac starts with", "800x600", [edid("1920x1080")], now="1024,768", conf="SIZE=800x600\n")
        is_("the Mac's own, by the owner's wish", "nothing", [edid("1920x1080")], conf="SIZE=firmware\n")
        is_("one that the monitor can't show", "nothing", [edid("1920x1080")], conf="SIZE=1600x1200\n")
        is_("nonsense in the file", "1920x1080", [edid("1920x1080")], conf="SIZE=\"; reboot\"\n")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
