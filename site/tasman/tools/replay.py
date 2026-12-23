#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Activity Monitor's figures, as they were recorded on a PowerBook G4 (out/site27/kit-powerbook/record.py), played back
into a folder every 2 seconds for its picture: with G4SITE_G4 that folder, aroha.c shows it to Activity Monitor as
/proc and /sys. Nothing is made up, but the programs of whoever was recording are left out (KEEP).

    replay.py FIGURES.json.gz DIR [--from SAMPLE]         plays from SAMPLE to the last, then waits to be stopped
    replay.py FIGURES.json.gz --names                     the programs in it: which are kept, which are left out
"""
import gzip
import json
import os
import re
import sys
import time

# G4 Linux's own programs, and the services a G4 Linux computer runs.
KEEP = re.compile(r"^(g4-(?!help).*|Xorg|X|init|openrc.*|agetty|dbus-daemon|dbus-launch|polkitd|udevd|udisksd|dhcpcd|iwd|chronyd|crond|syslogd|"
                  r"sysklogd|klogd|pbbuttonsd|cupsd|avahi-daemon|nftables|bluetoothd|bluealsa|gvfsd.*|dconf-service|at-spi.*|"
                  r"mpv|aurora|dovecot|WebKitWebProcess|WebKitNetworkProcess|elogind.*|upowerd|rtkit-daemon)$")
rec = json.load(gzip.open(sys.argv[1], "rt"))


def name(key):
    words = rec["names"].get(key) or []
    return words[-1] if words else None


def kept(key, p):
    comm = p[0][p[0].index("(") + 1:p[0].rindex(")")]
    return len(p) == 2 or bool(KEEP.match(name(key) or comm) or KEEP.match(comm))


if "--names" in sys.argv:
    seen = {}
    for at in rec["at"]:
        for key, p in at["procs"].items():
            if len(p) > 2:
                seen.setdefault((kept(key, p), name(key) or p[0][p[0].index("(") + 1:p[0].rindex(")")]), set()).add(key)
    for keep in (True, False):
        print("kept:" if keep else "left out:", ", ".join(sorted("%s x%d" % (n, len(k)) for (y, n), k in seen.items() if y == keep)))
    sys.exit()

D = sys.argv[2]
first = int(sys.argv[sys.argv.index("--from") + 1]) if "--from" in sys.argv else 0


def write(path, text, owner=None):
    """In place: Activity Monitor keeps the files open."""
    path = D + path
    os.makedirs(os.path.dirname(path), exist_ok=True)
    data = text.encode()
    fd = os.open(path, os.O_WRONLY | os.O_CREAT, 0o644)
    os.pwrite(fd, data, 0)
    os.ftruncate(fd, len(data))
    os.close(fd)
    if owner is not None:
        os.utime(path, (1000000 + owner, 1000000 + owner))


write("/users", "".join("%s %s\n" % kv for kv in rec["users"].items()))
write("/proc/cpuinfo", rec["cpuinfo"] + "\n")
for line in (rec["at"][0]["sys"].get("/proc/diskstats") or "").split("\n"):
    disk = line.split()[2:3]
    if disk and re.match(r"^(hd|sd|sr|vd)[a-z0-9]+$", disk[0]) and not re.match(r"^(hd|sd|vd)[a-z]+[0-9]+$", disk[0]):
        os.makedirs("%s/sys/block/%s" % (D, disk[0]), exist_ok=True)
shown = {}
n = first
while True:
    at = rec["at"][n]
    begun = time.monotonic()
    for path, text in at["sys"].items():
        if text is not None:
            write(path, text)
    write("/altivec", at["altivec"] or "no Linux's counters for its processor aren't there\n")
    here = set()
    for key, p in at["procs"].items():
        if not kept(key, p):
            continue
        pid = key.split(":")[0]
        here.add(pid)
        if shown.get(pid) != key:
            write("/proc/%s/cmdline" % pid, "\0".join(rec["names"].get(key) or []) + "\0")
            write("/proc/%s/status" % pid, "Name:\tx\nUid:\t%d\n" % p[1])
            shown[pid] = key
        write("/proc/%s/stat" % pid, p[0], p[1])
        if len(p) > 2 and p[2]:
            write("/proc/%s/statm" % pid, p[2])
    for pid in [x for x in shown if x not in here and n % 16 == 0]:         # (one that has gone)
        for f in os.listdir("%s/proc/%s" % (D, pid)):
            os.remove("%s/proc/%s/%s" % (D, pid, f))
        os.rmdir("%s/proc/%s" % (D, pid))
        del shown[pid]
    open(D + "/.sample", "w").write(str(n))
    n = n + 1
    if n == len(rec["at"]):
        break
    time.sleep(max(0, 2 - (time.monotonic() - begun)))
time.sleep(3600)
