#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What a report leaves out: the whole of installer/g4-report, run on a made-up Mac (stand-ins
# for dmesg, ip, loginctl and the logs, in private mounts), and sent to a stand-in website.
# None of the made-up names, addresses and numbers may be in what arrives; the hardware must be.
#   bin/forge run scripts/tests/report-private.sh
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); T=$(mktemp -d /var/tmp/report-private.XXXX); fails=0; server=""
trap '[ -n "$server" ] && kill "$server" 2>/dev/null; rm -rf "$T"' EXIT
check() { if eval "$2"; then echo "PASS $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi; }
mkdir -p "$T"/{bin,log,tmp}
fake() { printf '#!/bin/sh\ncat <<"X"\n%s\nX\n' "$(cat)" > "$T/bin/$1"; chmod +x "$T/bin/$1"; }
echo tui-mac | fake hostname
fake dmesg <<'X'
[    0.000000] Linux version 7.3.9-g4linux-r3
[    1.200000] usb 1-1: New USB device strings: Mfr=1, Product=2, SerialNumber=3
[    1.200100] usb 1-1: Product: Kiri's iPod
[    1.200200] usb 1-1: SerialNumber: 5B8207A1C3
[    1.300000] sungem 0002:20:0f.0 eth0: Sun GEM (PCI) 10/100/1000BaseT Ethernet 00:0d:93:ab:cd:ef
[    1.400000] firewire_core 0002:20:0e.0: created device fw0: GUID 000d93fffeabcdef, S400
[    1.500000] EXT4-fs (sda3): mounted filesystem 3f9b2a10-1c2d-4e5f-8a9b-0c1d2e3f4a5b r/w with ordered data mode
[    1.600000] b43-phy0: Broadcom 4306 WLAN found (core revision 5)
[    1.700000] IPv6: wlan0: address 2001:db8:1:2:20d:93ff:feab:cdef from 192.168.77.1
[    1.800000] radeon 0000:00:10.0: VRAM: 64M at 16:04:27, firmware 3.0.84-r1
X
fake ip <<'X'
lo               UNKNOWN        127.0.0.1/8 ::1/128
wlan0            UP             192.168.77.20/24 2001:db8:1:2:20d:93ff:feab:cdef/64 fe80::20d:93ff:feab:cdef/64
X
cat > "$T/bin/loginctl" <<'X'
#!/bin/sh
case "$1 $*" in *--no-legend*) echo "2 1000 janecitizen seat0" ;; list*) echo "2 1000 janecitizen seat0" ;;
*) case "$*" in *Name*) echo Name=janecitizen ;; esac; echo Seat=seat0; echo State=active ;; esac
X
chmod +x "$T/bin/loginctl"; echo 'boot-device hd:3' | fake nvsetenv; echo '00:10.0 VGA [0300]: Radeon RV350 [1002:4e56]' | fake lspci
cat > "$T/log/messages.1" <<'X'
Dec 18 10:00:00 old-name kernel: Linux version 7.3.9-g4linux-r3
Dec 18 10:00:01 old-name kernel: [    2.000000] nouveau 0000:00:10.0: the start two before
Dec 19 10:00:00 old-name kernel: Linux version 7.3.9-g4linux-r3
Dec 19 10:00:01 old-name kernel: [    0.000000] Kernel command line: root=/dev/sda3 ro g4linux.root=3f9b2a10-1c2d-4e5f-8a9b-0c1d2e3f4a5b quiet
Dec 19 10:00:01 old-name kernel: [    2.000000] nouveau 0000:00:10.0: NVIDIA NV17 (017200a5)
Dec 19 10:00:02 old-name kernel: [    2.100000] nouveau 0000:00:10.0: drm: No DCB data found in VBIOS
Dec 19 10:00:02 old-name kernel: [    2.200000] usb 1-1: SerialNumber: 5B8207A1C3
Dec 19 10:00:03 old-name kernel: [    2.300000] Console: switching to colour frame buffer device 128x48
Dec 19 10:00:04 old-name g4-graphics[700]: nouveau for janecitizen
X
cat > "$T/log/messages" <<'X'
Dec 20 10:00:00 old-name kernel: Linux version 7.3.9-g4linux-r3
Dec 20 10:00:01 old-name elogind-daemon[900]: New session 2 of user janecitizen.
Dec 20 10:00:02 old-name kernel: usb 1-1: SerialNumber: 5B8207A1C3
Dec 20 10:00:03 old-name kernel: the last words before a freeze
Dec 21 09:00:00 tui-mac kernel: Linux version 7.3.9-g4linux-r3
X
cat > "$T/log/g4-install.log" <<'X'
2026-12-20 10:00:01 disk /dev/sda layout erase user janecitizen host old-name keyboard nz-mac tz Pacific/Auckland wifi copy dvdcss no
2026-12-20 10:20:01 account: janecitizen (wheel,audio)
2026-12-20 10:21:01 chroot: useradd janecitizen, /home/janecitizen made, Citizen
X
printf 'root:x:0:0:root:/root:/bin/sh\njanecitizen:x:1000:1000:Jane Citizen:/home/janecitizen:/bin/bash\n' > "$T/passwd"
mkdir -p "$T/home/janecitizen/.local/share/g4-browser" "$T/home/other/.local/share/g4-browser"; ln -s "$T/roots" "$T/home/other/.local/share/g4-browser/page-ends.txt"
cat > "$T/home/janecitizen/.local/share/g4-browser/page-ends.txt" <<'X'
== 2026-12-31 18:48:36 a page's process ended by itself
engine: webkit-gtk-2.52.6-r446, compiler on
window: WebKit says crashed
kernel: ended by signal 6
signal: 6 ABRT, code -6, thread typefind:sink
nip: libc.so.6+afc2c
#1 libwebkit2gtk-4.1.so.0.19.9+1a2b3c4
#2 (the kernel's own code)
page: no last word, so it came from outside (somebody, the kernel, or WebKit over a message it couldn't read)
page: https://made-up.example/diary
nip: libc.so.6+1 /home/janecitizen/diary
My diary, a page that isn't one of its lines
X
printf 'wheel:x:10:root,janecitizen\naudio:x:18:janecitizen\nvideo:x:27:\n' > "$T/group"
printf 'sound=heard it\nother=The fan is loud\n' > "$T/answers"; echo secret > "$T/roots"
python3 - "$T/got" "$T/port" <<'PY' & server=$!
import http.server, socketserver, sys
class H(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        open(sys.argv[1], "wb").write(self.rfile.read(int(self.headers["Content-Length"])))
        self.send_response(200); self.end_headers(); self.wfile.write(b'{"id":"R-test"}')
    def log_message(self, *a): pass
s = socketserver.TCPServer(("127.0.0.1", 0), H); open(sys.argv[2], "w").write(str(s.server_address[1])); s.serve_forever()
PY
for _ in $(seq 100); do [ -s "$T/port" ] && break; sleep 0.1; done
# report WORDS...: g4-report on the made-up Mac, as root there. ENV: more of its environment.
report() {
  unshare -rm sh -c "mount -t tmpfs t /mnt && mkdir /mnt/etc /mnt/u /mnt/w /mnt/us /mnt/uu /mnt/uw &&
    mount -t overlay o -o lowerdir=/etc,upperdir=/mnt/u,workdir=/mnt/w /etc && mount --bind $T/log /var/log && mount --bind $T/tmp /tmp && mount --bind $T/home /home &&
    mkdir -p /mnt/us/share/g4linux && mount -t overlay o -o lowerdir=/mnt/us:/usr,upperdir=/mnt/uu,workdir=/mnt/uw /usr && : > /usr/share/g4linux/models.txt &&
    cat $T/passwd > /mnt/p && mount --bind /mnt/p /etc/passwd && cat $T/group > /mnt/g && mount --bind /mnt/g /etc/group &&
    exec env PATH=$T/bin:\$PATH G4_HELP_BASE=http://127.0.0.1:$(cat "$T/port") ${ENV:-A=1} bash $S/installer/g4-report \"\$@\"" sh "$@"
}
report --web "$T/answers" > "$T/said" 2>&1; rc=$?
check "the report is made and sent" '[ $rc = 0 ] && grep -q "Sent to G4 Linux: R-test" $T/said || { cat $T/said; false; }'
python3 -c 'import json, sys; d = json.load(open(sys.argv[1])); open(sys.argv[2], "w").write(d["report"]); print(d["answers"])' "$T/got" "$T/report" > "$T/answered"
check "the checks' answers are in it" 'grep -q "heard it" $T/answered'
while IFS='|' read -r what pattern; do check "left out: $what" '! grep -n -i -E "$pattern" $T/report'; done <<'X'
the account's login name|janecitizen
the person's name|\bjane\b|citizen
the computer's name|tui-mac
its earlier name|old-name
IPv4 addresses|192\.168\.77
IPv6 addresses|2001:db8|fe80::
the hardware address, and the two made from it|0d:?93:?(ff|ab)
a USB serial number|5B8207A1C3
a FireWire number|000d93fffeabcdef
a disk's ID|3f9b2a10
the name of someone's iPod|kiri
what isn't the Browser's own in its note of pages that ended|made-up|diary|secret
X
while IFS='|' read -r what pattern; do check "still there: $what" 'grep -q -E "$pattern" $T/report'; done <<'X'
the Wi-Fi chip|Broadcom 4306 WLAN found \(core revision 5\)
the graphics chip, its place and the time|radeon 0000:00:10\.0: VRAM: 64M at 16:04:27, firmware 3\.0\.84-r1
that Wi-Fi is up, with addresses|wlan0 UP, addresses: 1 IPv4, 2 IPv6
the iPod, as a kind|'s iPod
the words before a freeze|the last words before a freeze
NVIDIA's driver in the last start that had it|nouveau 0000:00:10\.0: drm: No DCB data found in VBIOS
...with the text screen's driver|Console: switching to colour frame buffer device 128x48
...and what the kernel was started with, without the disk's ID|command line: root=/dev/sda3 ro g4linux\.root=\(a disk's ID\) quiet
the installation's choices|layout erase user \(left out\) host \(left out\) keyboard nz-mac
the groups|^audio: 1$
when a page in the Browser ended by itself|^== 2026-12-31 18:48:36 a page's process ended by itself$
...how|^signal: 6 ABRT, code -6, thread typefind:sink$
...and where in the engine|^#1 libwebkit2gtk-4\.1\.so\.0\.19\.9\+1a2b3c4$
...with all of its longest line|WebKit over a message it couldn't read\)$
X
check "NVIDIA's driver: only its last start, and only its lines" '[ "$(grep -A8 "^===== NVIDIA.s driver" $T/report | grep -c " kernel: ")" = 5 ] && ! grep -q "the start two before" $T/report'
check "the report is for who asked for it alone, under a name no one can guess" '[ "$(stat -c %a $T/tmp/g4-report-*.txt)" = 600 ] && ls $T/tmp | grep -qE "^g4-report-[0-9]+-[0-9]+-[A-Za-z0-9]{6}\.txt$" && [ "$(ls $T/tmp | wc -l)" = 1 ]'
# From the password window (pkexec), asked by account 12345.
rm -f "$T/got"
ENV=PKEXEC_UID=12345 report --web "$T/roots" > "$T/said" 2>&1; rc=$?
check "answers in a file that isn't the person's own aren't read" '[ $rc != 0 ] && [ ! -e $T/got ] && grep -q "file of your own" $T/said'
ln -s "$T/answers" "$T/link"; ENV=PKEXEC_UID=0 report --web "$T/link" > "$T/said" 2>&1; rc=$?
check "...nor through a link" '[ $rc != 0 ] && [ ! -e $T/got ]'
ENV=PKEXEC_UID=0 report --send http://127.0.0.1:$(cat "$T/port") > "$T/said" 2>&1; rc=$?
check "a report asked for so goes to G4 Linux's website only" '[ $rc = 2 ] && [ ! -e $T/got ]'
ENV=PKEXEC_UID=0 report --web "$T/answers" > "$T/said" 2>&1; rc=$?
check "...and there it goes, with one's own answers" '[ $rc = 0 ] && grep -q "heard it" $T/got'
echo "report-private: $fails failed"; [ $fails = 0 ]
