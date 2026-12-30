#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""An address by hand (System Settings > Network): its helper with dhcpcd, built here from the source G4 Linux has it from, on a made-up
network with a router that gives addresses, for a socket and for a Wi-Fi network (which one is joined, dhcpcd asks the kernel in the
old way here, by ioctl, and a stand-in answers: how it asks on a Mac, over nl80211, isn't tried). It's set, stays, goes back to automatic;
what can't work is put back as it was; what's typed wrong is refused and nothing written.
In the forge VM, in a system of its own (isolate.sh); needs dhcpcd's source in ~/work/distfiles. network-address.py"""
import glob, os, signal, socket, subprocess, sys, tempfile, time
ME = os.path.realpath(__file__); HERE = os.path.dirname(ME); R = os.path.dirname(os.path.dirname(HERE)); bad = 0
if not os.environ.get("G4_ISOLATED"): os.execv(HERE + "/isolate.sh", [HERE + "/isolate.sh", sys.executable, ME])
if os.geteuid(): os.execvp("sudo", ["sudo", "-n", "env", "G4_ISOLATED=1", sys.executable, ME])


def dhcp_server(dev, net):
    """the router's part: whoever asks gets NET.100, the router and name server NET.1, for an hour"""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, 25, dev.encode()); s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1); s.setsockopt(socket.SOL_SOCKET, 11, 1)
    s.bind(("", 67)); ip = lambda n: socket.inet_aton(f"{net}.{n}")
    while True:
        q = s.recv(2048); kind = q[q.index(b"\x35\x01", 240) + 2]
        if kind not in (1, 3): continue
        o = b"\x35\x01" + bytes([2 if kind == 1 else 5]) + b"\x36\x04" + ip(1) + b"\x33\x04\x00\x00\x0e\x10\x01\x04\xff\xff\xff\x00\x03\x04" + ip(1) + b"\x06\x04" + ip(1) + b"\xff"
        s.sendto(b"\x02\x01\x06\x00" + q[4:12] + bytes(4) + ip(100) + ip(1) + bytes(4) + q[28:236] + b"\x63\x82\x53\x63" + o, ("255.255.255.255", 68))


if sys.argv[1:2] == ["--serve"]: dhcp_server(*sys.argv[2:])
SOURCE = sorted(glob.glob((os.environ.get("G4_WORK") or "/home/*/work") + "/distfiles/dhcpcd-[0-9]*.tar.xz"))
if not SOURCE: print("no source of dhcpcd in ~/work/distfiles"); sys.exit(77)


def ok(what, right, said=""):
    global bad
    bad += not right
    print(("ok: " if right else "FAIL: ") + what + ("" if right else f" ({said})"), flush=True)


def sh(cmd): return subprocess.run(cmd, shell=True, capture_output=True, text=True).stdout


T = tempfile.mkdtemp(); ROOT = T + "/root"; CONF = ROOT + "/etc/dhcpcd.conf"
os.chmod(T, 0o755)
for d in ("/etc", "/bin", "/run"): os.makedirs(ROOT + d)
subprocess.run(["cp", "-r", R + "/apps/settings", T + "/src"], check=True)
subprocess.run(["make", "-s", "-C", T + "/src", "test-helper", "TEST_ROOT=" + ROOT, "CFLAGS=-O1"], check=True)
os.mkdir(T + "/dhcpcd")
if subprocess.run(f"""cd {T}/dhcpcd && tar -xf {SOURCE[-1]} --strip-components=1 && sed -i s/nl80211.h/none.h/ configure && ./configure --disable-privsep --sbindir=/sbin --libexecdir={T}/lib --dbdir={T}/db --rundir=/run/dhcpcd &&
        make -j3 && make -C hooks install && mkdir {T}/db""", shell=True, stdout=open(T + "/build", "w"), stderr=subprocess.STDOUT).returncode:
    print("dhcpcd couldn't be built:", open(T + "/build").read()[-600:]); sys.exit(2)
DHCPCD = T + "/dhcpcd/src/dhcpcd"
open(T + "/ssid.c", "w").write('''#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <linux/wireless.h>
static char *now;       /* (mapped, not opened when asked: dhcpcd may be in a chroot by then) */
__attribute__((constructor)) static void start(void) { now = mmap(NULL, 33, PROT_READ, MAP_SHARED, open("SSIDFILE", O_RDONLY), 0); }
int ioctl(int fd, unsigned long what, ...)
{
	static int (*real)(int, unsigned long, ...);
	va_list ap; va_start(ap, what); void *p = va_arg(ap, void *); va_end(ap);
	if (!real) real = dlsym(RTLD_NEXT, "ioctl");
	struct iwreq *r = p;
	if (what != SIOCGIWESSID) return real(fd, what, p);
	if (strcmp(r->ifr_name, "wlan0")) { errno = EOPNOTSUPP; return -1; }
	r->u.essid.length = strnlen(now, 32); memcpy(r->u.essid.pointer, now, strnlen(now, 32)); return 0;
}
'''.replace("SSIDFILE", ROOT + "/sys/class/net/wlan0/test-ssid"))
subprocess.run(["gcc", "-shared", "-fPIC", "-o", T + "/ssid.so", T + "/ssid.c"], check=True)
for name in ("eth0", "wlan0"):
    d = f"{ROOT}/sys/class/net/{name}"; os.makedirs(d)
    open(d + "/type", "w").write("1\n"); open(d + "/carrier", "w").write("1\n")
os.mkdir(ROOT + "/sys/class/net/wlan0/phy80211")


def ssid(s):
    with open(ROOT + "/sys/class/net/wlan0/test-ssid", "r+b") as f: f.write(s.encode().ljust(32, b"\0"))


open(ROOT + "/sys/class/net/wlan0/test-ssid", "w").close(); ssid("Kowhai St")
OWN = "# the owner's own\noption domain_name_servers, domain_name\npersistent\n# ---- G4 Linux ----\nnoarp\nslaac private\n"
open(CONF, "w").write(OWN)
open(ROOT + "/bin/dhcpcd", "w").write(f'#!/bin/sh\necho "$*" >> {T}/asked\nLD_PRELOAD={T}/ssid.so exec {DHCPCD} -f {CONF} -e resolvconf=/none "$@"\n'); os.chmod(ROOT + "/bin/dhcpcd", 0o755)
if os.path.lexists("/etc/resolv.conf"): os.unlink("/etc/resolv.conf")
sh("""ip link set lo up; ip netns add far
for n in eth0:10.9.0 wlan0:10.8.0; do d=${n%:*}
ip link add $d type veth peer name far-$d; ip link set far-$d netns far; ip -n far addr add ${n#*:}.1/24 dev far-$d; ip -n far addr add ${n#*:}.50/24 dev far-$d; ip -n far link set far-$d up; ip link set $d up; done""")
servers = [subprocess.Popen(["ip", "netns", "exec", "far", sys.executable, ME, "--serve", "far-" + d, net]) for d, net in (("eth0", "10.9.0"), ("wlan0", "10.8.0"))]
daemon = subprocess.Popen([ROOT + "/bin/dhcpcd", "-B", "-q", "--nodev", "eth0", "wlan0"], stdout=open(T + "/log", "w"), stderr=subprocess.STDOUT)
open(ROOT + "/run/dhcpcd-pid", "w").write(f"{daemon.pid}\n")


def address(dev): return " ".join(l.split()[3] for l in sh(f"ip -4 -o addr show dev {dev}").splitlines())
def router(dev): return (sh(f"ip -4 route show default dev {dev}").split() + [""] * 3)[2]
def conf(): return open(CONF).read()


def comes(dev, want, seconds=25):
    end = time.time() + seconds
    while time.time() < end and address(dev) != want: time.sleep(.2)
    return address(dev) == want


def helper(*args):
    t = time.time()
    p = subprocess.run([T + "/src/g4-settings-helper-test", "network-address", *args], capture_output=True, text=True, env={"PKEXEC_UID": "0"})
    said = " ".join(l for l in p.stderr.splitlines() if l.startswith("g4-settings-helper: "))[20:]
    return p.returncode, said, time.time() - t


try:
    ok("automatic, as it comes: an address from the router, on both", comes("eth0", "10.9.0.100/24") and comes("wlan0", "10.8.0.100/24"), (address("eth0"), address("wlan0"), open(T + "/log").read()[-900:]))
    r = helper("wired", "eth0", "10.9.0.20", "24", "10.9.0.1", "10.9.0.1,1.1.1.1")
    ok(f"by hand for the socket: set ({r[2]:.1f} s)", r[0] == 0 and address("eth0") == "10.9.0.20/24" and router("eth0") == "10.9.0.1", (r, address("eth0"), router("eth0")))
    ok("...with its DNS servers", "nameserver 10.9.0.1\n" in open("/etc/resolv.conf").read() and "nameserver 1.1.1.1\n" in open("/etc/resolv.conf").read(), open("/etc/resolv.conf").read())
    ok("...the Wi-Fi's address as it was", address("wlan0") == "10.8.0.100/24", address("wlan0"))
    ok("...the owner's lines in dhcpcd.conf too, and ours last", conf().startswith(OWN) and conf().count("interface eth0\nstatic ip_address=10.9.0.20/24\nstatic routers=10.9.0.1\nstatic domain_name_servers=10.9.0.1 1.1.1.1\n") == 1, conf())
    was = conf()
    r = helper("wired", "eth0", "10.9.0.21", "24", "10.9.0.77", "10.9.0.1")
    ok(f"a router that isn't there: said so, and back ({r[2]:.1f} s)", r[0] == 1 and "doesn't answer" in r[1] and conf() == was and comes("eth0", "10.9.0.20/24") and router("eth0") == "10.9.0.1", (r, address("eth0")))
    r = helper("wired", "eth0", "10.9.0.50", "24", "10.9.0.1", "")
    ok("an address that another has: said so, nothing changed", r[0] == 1 and "already" in r[1] and conf() == was and address("eth0") == "10.9.0.20/24", (r, address("eth0")))
    r = helper("wired", "eth0", "10.9.0.22", "255.255.255.0", "", "")
    ok("another address, no router, no DNS: set", r[0] == 0 and address("eth0") == "10.9.0.22/24" and not router("eth0"), (r, address("eth0"), router("eth0")))
    r = helper("wifi", "Kowhai St", "10.8.0.30", "24", "10.8.0.1", "10.8.0.1")
    ok(f"by hand for the Wi-Fi network it's in: set ({r[2]:.1f} s), the socket's stays", r[0] == 0 and address("wlan0") == "10.8.0.30/24" and address("eth0") == "10.9.0.22/24", (r, address("wlan0"), address("eth0")))
    r = helper("wifi", "Rimu", "10.8.0.31", "24", "10.8.0.1", "10.8.0.1")
    ok(f"for one it isn't in: written, nothing else happens ({r[2]:.1f} s)", r[0] == 0 and "\nssid Rimu\nstatic ip_address=10.8.0.31/24\n" in conf() and address("wlan0") == "10.8.0.30/24" and r[2] < 1, (r, conf()))
    for name, want in (("Rimu", "10.8.0.31/24"), ("Elsewhere", "10.8.0.100/24"), ("Kowhai St", "10.8.0.30/24")):
        sh("ip -n far link set far-wlan0 down"); time.sleep(1); ssid(name); sh("ip -n far link set far-wlan0 up")
        ok(f"it joins \"{name}\": {want}", comes("wlan0", want), address("wlan0"))
    open(CONF, "a").write("# mine, too low down\n")
    r = helper("wired", "eth0", "automatic", "", "", "")
    ok("automatic again: the router's address", r[0] == 0 and comes("eth0", "10.9.0.100/24") and "interface eth0" not in conf(), (r, address("eth0"), conf()))
    ok("...the two Wi-Fi networks keep theirs, and a line below our part has come above it", conf().count("ssid ") == 2 and conf().index("too low") < conf().index("ssid ") and conf().rstrip().endswith("by hand ----"), conf())
    helper("wifi", "Rimu", "automatic", "", "", ""); r = helper("wifi", "Kowhai St", "automatic", "", "", "")
    ok("and those automatic: dhcpcd.conf is the owner's alone", r[0] == 0 and conf() == OWN + "# mine, too low down\n" and comes("wlan0", "10.8.0.100/24"), (conf(), address("wlan0")))
    was = conf(); wrong = 0
    for a in (("wired", "eth0", "10.9.0.256", "24", "", ""), ("wired", "eth0", "10.9.0.20;id", "24", "", ""), ("wired", "eth0", "10.9.0.020", "24", "", ""), ("wired", "eth0", "10.9.0", "24", "", ""),
              ("wired", "eth0", "10.9.0.20", "33", "", ""), ("wired", "eth0", "10.9.0.20", "31", "", ""), ("wired", "eth0", "10.9.0.20", "255.0.255.0", "", ""), ("wired", "eth0", "10.9.0.20", "", "", ""),
              ("wired", "eth0", "10.9.0.0", "24", "", ""), ("wired", "eth0", "10.9.0.255", "24", "", ""), ("wired", "eth0", "127.0.0.1", "24", "", ""), ("wired", "eth0", "224.0.0.5", "24", "", ""),
              ("wired", "eth0", "10.9.0.20", "24", "10.7.0.1", ""), ("wired", "eth0", "10.9.0.20", "24", "10.9.0.20", ""), ("wired", "eth0", "10.9.0.20", "24", "router", ""),
              ("wired", "eth0", "10.9.0.20", "24", "10.9.0.1", "1.1.1.1 8.8.8.8"), ("wired", "eth0", "10.9.0.20", "24", "10.9.0.1", "1.1.1.1\nnohook"), ("wired", "eth0", "10.9.0.20", "24", "10.9.0.1", "1.1.1.1,1.1.1.2,1.1.1.3,1.1.1.4"),
              ("wired", "wlan0", "10.9.0.20", "24", "", ""), ("wired", "../eth0", "10.9.0.20", "24", "", ""), ("wired", "eth9", "10.9.0.20", "24", "", ""), ("wired", "eth0\nscript /x", "10.9.0.20", "24", "", ""), ("wired", "", "10.9.0.20", "24", "", ""),
              ("wifi", "", "10.9.0.20", "24", "", ""), ("wifi", "a\nscript /tmp/x", "10.9.0.20", "24", "", ""), ("wifi", "x" * 33, "10.9.0.20", "24", "", ""), ("wifi", "a # b", "10.9.0.20", "24", "", ""), ("wifi", "a\\", "10.9.0.20", "24", "", ""), ("wifi", "a ", "10.9.0.20", "24", "", ""),
              ("wired", "eth0", "automatic", "24", "", ""), ("modem", "eth0", "10.9.0.20", "24", "", ""), ("wired", "eth0", "10.9.0.20", "24", "")):
        r = helper(*a); wrong += 1
        if r[0] not in (1, 2) or conf() != was: ok(f"refuses {a}", False, r)
    ok(f"{wrong} that are wrong or meant badly: refused, nothing written", conf() == was and address("eth0") == "10.9.0.100/24", conf())
    ok("dhcpcd was asked about one interface at a time, nothing else", set(open(T + "/asked").read().splitlines()) == {"-B -q --nodev eth0 wlan0", "-q -n eth0", "-q -n wlan0"}, open(T + "/asked").read())
    daemon.send_signal(signal.SIGTERM); daemon.wait(20)
    n = len(open(T + "/asked").read().splitlines())
    r = helper("wired", "eth0", "10.9.0.23", "24", "", "")
    ok("dhcpcd isn't running: written for when it is, and it isn't started", r[0] == 0 and "=10.9.0.23/24" in conf() and len(open(T + "/asked").read().splitlines()) == n, r)
finally:
    for p in (*servers, daemon):
        if p.poll() is None: p.kill()
print(f"{bad} faults")
sys.exit(bool(bad))
