#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A name lookup whose questions get lost on the way asks again after a second, not five (branding/system/resolv.conf.tail),
and a slow name server is still waited for. With glibc's own resolver, a pretend name server that loses the first questions
or answers late, and /etc/resolv.conf as dhcpcd's own hook writes it. In the forge VM, in a network of its own (isolate.sh).
name-lookups.py"""
import glob, os, socket, struct, subprocess, sys, threading, time
HERE = os.path.dirname(os.path.realpath(__file__)); R = os.path.dirname(os.path.dirname(HERE)); bad = 0
if not os.environ.get("G4_ISOLATED"): os.execv(HERE + "/isolate.sh", [HERE + "/isolate.sh", sys.executable, os.path.realpath(__file__)])
if os.geteuid(): os.execvp("sudo", ["sudo", "-n", "env", "G4_ISOLATED=1", sys.executable, os.path.realpath(__file__)])


def ok(what, right, said=""):
    global bad
    bad += not right
    print(("ok: " if right else "FAIL: ") + what + ("" if right else f" ({said})"), flush=True)


lose, late, seen = 0, 0.0, {}


def serve(s):
    while True:
        q, who = s.recvfrom(2048)
        seen[q] = seen.get(q, 0) + 1
        if seen[q] <= lose: continue
        a = struct.unpack(">H", q[-4:-2])[0] == 1            # (an address of the old kind: there's one; the new kind: none)
        r = q[:2] + b"\x81\x80" + q[4:6] + struct.pack(">HHH", a, 0, 0) + q[12:]
        if a: r += b"\xc0\x0c" + struct.pack(">HHIH", 1, 1, 60, 4) + bytes((10, 1, 2, 3))
        threading.Timer(late, s.sendto, (r, who)).start()


subprocess.run(["ip", "link", "set", "lo", "up"], check=True)
hooks = [h for d in ("/lib", "/usr/lib", "/usr/libexec") for h in glob.glob(d + "/dhcpcd/dhcpcd-run-hooks") + glob.glob(d + "/dhcpcd-run-hooks")]
if not hooks: print("dhcpcd isn't installed here"); sys.exit(77)
for f in ("/etc/resolv.conf", "/etc/resolv.conf.head", "/etc/resolv.conf.tail"):
    if os.path.lexists(f): os.unlink(f)
open("/etc/nsswitch.conf", "w").write("hosts: files dns\n")
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 53)); threading.Thread(target=serve, args=(s,), daemon=True).start()


def hook():
    """/etc/resolv.conf, as dhcpcd makes it when an address has come (no resolvconf on G4 Linux)"""
    subprocess.run([hooks[0]], env={"PATH": "/usr/sbin:/usr/bin:/sbin:/bin", "interface": "eth0", "ifname": "eth0.dhcp", "reason": "BOUND", "pid": "1", "protocol": "dhcp",
                   "if_configured": "true", "if_up": "true", "if_down": "false", "resolvconf": "/none", "new_domain_name_servers": "127.0.0.1",
                   "skip_hooks": "50-ntp.conf 50-timesyncd.conf 30-hostname 01-test"}, stdout=subprocess.DEVNULL)
    return open("/etc/resolv.conf").read()


count = 0


def lookup(lost, slow):
    global lose, late, count
    lose, late, count = lost, slow, count + 1
    t = time.time()
    p = subprocess.run([sys.executable, "-c", f"import socket; print(socket.getaddrinfo('n{count}.example.test', 80, 0, socket.SOCK_STREAM)[0][4][0])"],
                       capture_output=True, text=True)
    return time.time() - t, p.stdout.strip()


text = hook()
ok("without our file, dhcpcd's /etc/resolv.conf has the name server only", "nameserver 127.0.0.1" in text and "\noptions" not in text, text)
t, a = lookup(1, 0)
ok(f"...and a lost question costs five seconds ({t:.1f} s)", 4.5 < t < 7 and a == "10.1.2.3", (t, a))
subprocess.run(["install", "-m", "0644", R + "/branding/system/resolv.conf.tail", "/etc/resolv.conf.tail"], check=True)
text = hook()
ok("with it, the name server and the options", "\nnameserver 127.0.0.1\n" in text and text.endswith("\noptions timeout:1 attempts:3\n"), text)
for what, lost, slow, least, most in (("nothing lost", 0, 0, 0, .9), ("the first question lost", 1, 0, .9, 1.9), ("the first two lost", 2, 0, 1.9, 2.9),
                                      ("a server that takes 0.8 s", 0, .8, .7, 1.7), ("one that takes 2.5 s", 0, 2.5, 2.4, 3.4)):
    t, a = lookup(lost, slow)
    ok(f"{what}: answered after {t:.1f} s", least <= t < most and a == "10.1.2.3", (t, a))
setup = open(R + "/branding/system/g4-setup", encoding="utf-8").read()
ok("g4-setup puts it in place, unless this Mac's owner has one", "put system/resolv.conf.tail /etc/resolv.conf.tail" in setup)
print(f"{bad} faults"); os._exit(bool(bad))
