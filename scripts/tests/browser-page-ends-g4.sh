#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The last words of a page's process (browser/lastwords.h), as a G4's own code: registers, the chain of callers and the names. A small program with a
# library is built for the G4, ends in every way under emulation, and what it wrote is looked up with the G4's nm, as somebody would who has got a
# report. (browser-page-ends.py has the Browser around it, on this machine's processor.) In the forge VM, less than a minute:
#   scripts/tests/browser-page-ends-g4.sh
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
command -v qemu-ppc > /dev/null && [ -d "$XR/usr" ] && [ -d "$BR/usr" ] || { echo "needs qemu-ppc, the cross compiler's root and the build root" >&2; exit 2; }
T=$(mktemp -d "$WORK/page-ends.XXXXXX"); trap 'sudo rm -rf "${T:?}"' EXIT; fail=0; cp "$ROOT/browser/lastwords.h" "$ROOT/scripts/tests/browser-page-ends.c" "$T/"
cat > "$T/build.sh" <<'B'
cd /mnt/t && C="$TARGET-gcc --sysroot=/mnt/br -mcpu=7450 -maltivec -mabi=altivec -D_FILE_OFFSET_BITS=64 -D_TIME_BITS=64 -Wall -Wextra"
$C -O2 -shared -fPIC -o libends.so browser-page-ends.c && $C -O2 -DALONE -o alone browser-page-ends.c -L. -lends -Wl,-rpath,/mnt/t && $TARGET-nm -n libends.so > names && $TARGET-readelf -lW libends.so > parts
B
mkdir "$T/up" "$T/wk" "$T/x"
sudo unshare -m --propagation private bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up,workdir=$T/wk" "$T/x" && mkdir -p "$T/x/mnt/t" "$T/x/mnt/br" && mount --bind "$T" "$T/x/mnt/t" && mount --bind "$3" "$T/x/mnt/br" && mount -o remount,bind,ro "$T/x/mnt/br" &&
	mount --rbind /dev "$T/x/dev" && mount -t proc proc "$T/x/proc" && exec chroot "$T/x" /usr/bin/env -i PATH=/usr/bin:/bin:/usr/x86_64-pc-linux-gnu/$4/gcc-bin/16 TARGET="$4" nice -n 19 bash /mnt/t/build.sh' bash "$T" "$XR" "$BR" "$TARGET" > "$T/build.log" 2>&1 || { tail "$T/build.log"; exit 1; }
grep -A6 "warning" "$T/build.log" && { echo "FAILED: warnings"; fail=1; }
cat > "$T/look.py" <<'P'
import bisect, os, re, subprocess, sys
T, B = sys.argv[1:]; bad = 0; os.chdir(T)
names = sorted((int(w[0], 16), w[2]) for w in (l.split() for l in open("names")) if len(w) == 3 and w[1] in "tT")
parts = [(int(p[1], 16), int(p[2], 16), int(p[4], 16)) for p in (l.split() for l in open("parts")) if p and p[0] == "LOAD"]
def name(place):
    m = re.fullmatch(r"libends\.so\+([0-9a-f]+)", place)
    if not m: return place.split("+")[0]
    at = next(int(m[1], 16) - o + v for o, v, n in parts if o <= int(m[1], 16) < o + n); return names[bisect.bisect_right(names, (at, "~")) - 1][1].split(".")[0]
def run(kind):
    if os.path.exists("said"): os.unlink("said")
    r = subprocess.run(["qemu-ppc", "-cpu", "7447a", f"{B}/lib/ld.so.1", "--library-path", f"{T}:{B}/lib:{B}/usr/lib", "./alone", kind, "said"], capture_output=True, text=True)
    said = open("said").read(); w = dict(l.split(": ", 1) for l in said.splitlines() if ": " in l); return r, w, [name(l.split(" ", 1)[1]) for l in said.splitlines() if l[0] == "#"], said
def ok(good, what, said=""):
    global bad
    print(("   ok: " if good else "   BAD: ") + what); bad += not good
    if not good: print(said)
TAIL = ["ends_middle", "ends_outer", "alone", "libc.so.6", "libc.so.6"]
# KIND, signals, nip, lr, ctr (None: whatever), the callers before TAIL, more
for kind, sigs, nip, lr, ctr, first, more in [("null", (11,), "(near nothing)", "ends_null", "(near nothing)", [], "(near nothing) 0"), ("text", (11,), "(nowhere)", "ends_text", "(nowhere)", [], None), ("read", (11,), "ends_read", None, None, [], "(nowhere)"),
                                              ("abort", (6,), "libc.so.6", "libc.so.6", None, ["libc.so.6", "libc.so.6", "ends_abort"], None), ("ill", (4, 5), "ends_ill", "ends_middle", None, None, None),
                                              ("made", (4,), "(compiled code)", "ends_made", "(compiled code)", [], None), ("full", (11,), "(near nothing)", "ends_null", "(near nothing)", [], "(near nothing) 0")]:
    r, w, f, said = run(kind); right = -r.returncode in sigs and int(w["signal"].split()[0]) == -r.returncode and name(w["nip"]) == nip and lr in (None, name(w["lr"])) and ctr in (None, name(w["ctr"])) and more in (None, w.get("wanted"))
    right &= f[-4:] == TAIL[-4:] if first is None else f == first + TAIL      # (ill: a function that keeps no place to go back to, since it never does)
    ok(right and "secr" not in said and "73656372" not in said, f"{kind}: ended by {-r.returncode}; {w['signal']}; nip {name(w['nip'])}, lr {name(w['lr'])}, ctr {name(w['ctr'])}; {' < '.join(f)}", said + r.stderr[-300:])
r, w, f, said = run("thread"); ok(w["signal"].endswith("thread a helper") and name(w["lr"]) == "ends_null" and f[0] == "ends_other", f"another thread: {w['signal']}; lr {name(w['lr'])}; {' < '.join(f)}", said)
r, w, f, said = run("deep"); ok(r.returncode == -11 and len(f) == 32 and set(f) == {"ends_deep"}, f"a stack that has run out: {w.get('signal')}, r1 {w.get('r1')}, {len(f)} times {set(f)}", said)
r, w, f, said = run("exit"); ok(r.returncode == 3 and w.get("exit") == "3" and f == ["libc.so.6", "libc.so.6", "ends_exit"] + TAIL, f"exit(), called in a library: {' < '.join(f)}", said)
r, w, f, said = run("none"); ok(r.returncode == 0 and not said, "the end of main(): nothing", said)
r, w, f, said = run("exit-now"); ok(r.returncode == 4 and not said, "_exit(): nothing", said)
for sig in (4, 5, 6, 7, 8, 11): r, w, f, said = run(str(sig)); ok(r.returncode == -sig and w.get("signal", "").startswith(f"{sig} "), f"sent from outside: {w.get('signal')}", said)
print("%d bad" % bad); sys.exit(bad > 0)
P
python3 -B "$T/look.py" "$T" "$BR" || fail=1
[ $fail = 0 ] && echo "== passed"; exit $fail
