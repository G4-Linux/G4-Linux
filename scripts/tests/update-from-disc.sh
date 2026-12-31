#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# An update, as it will be published, on a Mac made from the disc people have.
#
# update-e2e.sh tests Software Update itself: its signatures, and what it refuses. This tests one
# update: the stand-in is the system on the published disc (with a layer over it for what changes), a
# web server here has the files of out/release/VERSION-uN as GitHub will have them, and g4-update runs
# as people run it. It passes when:
#   1. g4-update says the update is there, installs it, and says the version as people know it;
#   2. every package is then the one in the new system (~/work/image-root), and no other changed;
#   3. every file of those packages is the new system's, byte for byte;
#   4. no settings file is left for the owner to look at (._cfg), beyond those of the owner's own;
#   5. what the Mac's owner had changed (a port opened in the firewall) is as it was;
#   6. asked again, it says there's nothing to do;
#   7. the same update once more, as the next one will come: the Mac has the Gentoo part that goes with it, so it fetches only
#      G4 Linux's part of the package settings (settings-....tar.xz), and has the same settings then as from the whole.
# In the forge VM, after forge/image.sh --public and forge/release.sh VERSION --update N:
#   scripts/tests/update-from-disc.sh VERSION N [ISO]      (out/release/VERSION/g4linux-VERSION.iso)
#   PROCESSORS=2: as a Mac with two, which keeps the other kernel (its own port too, to run both at once)
#   KEEP=NAME: a Mac that passed is kept as it is then, as NAME; STATE=NAME: the Mac is that one, not the
#   disc's: as most Macs are that get the next update, and only what changed is installed (under an hour, not
#   several). Before an update goes out, one run from the disc with its final files is still due.
#   A kept Mac is only what's different from its disc, so it needs that very disc: states/NAME.from says which, and it's taken by itself. It can't be kept
#   once more under another name (KEEP and STATE together): what lies between the two would be missing.
#   NAME=NAME: its folder is last-NAME, not last-up or last-smp: so that several of the same kind run at once, each with its PORT
#   ALSO=FILE: more to look at on that Mac at the end, for this one update (read into this script: run, ok, bad, $T, $W)
#   FOLDER=DIR AT=http://ADDRESS:PORT: only makes the server's folder, for a real Mac on the same
#   network. Serve DIR there (python3 -m http.server --bind ADDRESS --directory DIR PORT), and on
#   the Mac: G4_UPDATE_BASE=http://ADDRESS:PORT/releases g4-update
set -uo pipefail
# What it mounts is seen by the test alone, and goes when it ends: the VM's services would keep a copy each.
if [ -z "${FOLDER:-}" ] && [ -z "${OWN_VIEW:-}" ]; then
  exec sudo unshare --mount --propagation slave sudo -u "$(id -un)" env HOME="$HOME" PATH="$PATH" OWN_VIEW=1 \
    G4_RELEASES="${G4_RELEASES:-}" PORT="${PORT:-}" LOG="${LOG:-}" PROCESSORS="${PROCESSORS:-1}" WORK="${WORK:-}" KEEP="${KEEP:-}" STATE="${STATE:-}" NAME="${NAME:-}" ALSO="${ALSO:-}" bash "${BASH_SOURCE[0]}" "$@"
fi
[ -n "${WORK:-}" ] || unset WORK
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
V="${1:?the version, such as 2027}"; N="${2:?the number of the update}"
RELEASES="${G4_RELEASES:-$ROOT/out/release}"
ISO="${3:-}"
SEP="-u"; case "$V" in 2026.*) SEP="." ;; esac
U="$V$SEP$N"; REL="$RELEASES/$U"
case "${PROCESSORS:-1}" in 2) FLAVOUR=smp OTHER=sys-kernel/g4linux-kernel ;; *) FLAVOUR=up OTHER=sys-kernel/g4linux-kernel-smp ;; esac
NAME="${NAME:-$FLAVOUR}"; D="$WORK/update-from-disc"; W="$D/last-$NAME"; SRV="${FOLDER:-$W/server}"
PORT="${PORT:-809$((9 - ${PROCESSORS:-1}))}"; BASE="${AT:-http://127.0.0.1:$PORT}/releases"
KEYHOME="$WORK/release-gnupg"; IMG="$WORK/image-root"
LOG="${LOG:-$W/log.txt}"
KEEP="${KEEP:-}"; STATE="${STATE:-}"; case "$KEEP$STATE$NAME" in *[!A-Za-z0-9.-]*) echo "KEEP, STATE and NAME: letters, digits, dots and dashes" >&2; exit 2 ;; esac
[ -z "${ALSO:-}" ] || [ -f "$ALSO" ] || { echo "no $ALSO" >&2; exit 2; }
[ -z "$STATE" ] || [ -d "$D/states/$STATE/var/db/pkg" ] || { echo "no Mac is kept as $STATE: $(ls "$D/states" 2>/dev/null | grep -v '\.from$' | paste -sd' ' -)" >&2; exit 2; }
[ -z "$KEEP" ] || [ -z "$STATE" ] || { echo "a Mac that was kept can't be kept again, only one from a disc: KEEP or STATE, not both" >&2; exit 2; }
[ -z "$KEEP" ] || [ ! -e "$D/states/$KEEP" ] || { echo "a Mac is kept as $KEEP already: $D/states/$KEEP" >&2; exit 2; }
pass=0; fail=0
ok()  { echo "PASS $*"; pass=$((pass + 1)); }
bad() { echo "FAIL $*"; fail=$((fail + 1)); }
since() { echo $(($(cut -d. -f1 /proc/uptime) - ${1:-0})); }      # seconds, by the clock that nobody sets
[ -f "$REL/update.json.sig" ] || { echo "no $REL: bin/forge run forge/release.sh $V --update $N" >&2; exit 2; }

# ---- Which disc's system: ON, its folder's name, and WHICH, the disc's size and time as ON.from has them ----
# (Another disc of the same version, 27.1, has a folder of its own: kept Macs lie over either.)
if [ -z "${FOLDER:-}" ]; then
  if [ -z "$STATE" ] || [ -n "$ISO" ]; then
    ISO="${ISO:-$RELEASES/$V/g4linux-$V.iso}"; [ -f "$ISO" ] || { echo "no $ISO" >&2; exit 2; }
    ON=system; [ "$(basename "$ISO")" = "g4linux-$V.iso" ] || ON="system-$(basename "$ISO" .iso)"
    WHICH=$(stat -c '%s %Y' "$ISO")
  fi
  if [ -n "$STATE" ]; then
    from="$D/states/$STATE.from"; on='' its=''; [ ! -f "$from" ] || read -r on its < "$from"
    [ -n "$its" ] || { echo "$from doesn't say which disc $STATE was made from. If it was the one in $D/system: echo \"system \$(cat $D/system.from)\" > $from" >&2; exit 2; }
    [ -z "$ISO" ] || [ "$ON $WHICH" = "$on $its" ] || { echo "$STATE was made from another disc than $ISO, the one in $D/$on: leave the disc out, and that one is taken" >&2; exit 2; }
    [ -n "$ISO" ] || { [ -d "$D/$on/etc" ] && [ "$(cat "$D/$on.from" 2>/dev/null)" = "$its" ]; } || { echo "the disc that $STATE was made from isn't in $D/$on any more: name the disc, and it's unpacked again" >&2; exit 2; }
    ON=$on WHICH=$its
  fi
fi

# ---- The server: this update and every release before it, laid out as GitHub's are ----
mkdir -p "$W"
if [ -n "${FOLDER:-}" ]; then [ ! -e "$FOLDER" ] || { echo "$FOLDER is there already" >&2; exit 2; }
else rm -rf "$WORK/update-from-disc/last-$NAME/server"; fi
mkdir -p "$SRV/releases/latest/download" "$SRV/releases/download"
python3 - "$RELEASES" "$REL" "$SRV/releases" "$BASE" <<'PY' || exit 2
import hashlib, json, os, sys
releases, rel, srv, base = sys.argv[1:]
text = open(os.path.join(rel, "update.json")).read()
j = json.loads(text)
github = {b.rsplit("/", 1)[0] for b in j["indexes"]}          # .../releases/download, of each home
def here(u):
    for g in github:
        if u.startswith(g + "/"):
            return base + "/download/" + u[len(g) + 1:]
    return u
sums = {}
for d in sorted(os.listdir(releases)):
    p = os.path.join(releases, d, "packages")
    if not os.path.isdir(p):
        continue
    out = os.path.join(srv, "download", "packages-" + d)
    os.makedirs(out)
    for f in os.listdir(p):
        if f != "Packages":
            os.symlink(os.path.join(p, f), os.path.join(out, f))
    lines = open(os.path.join(p, "Packages")).read().split("\n")
    lines = ["URI: " + base + "/download" if l.startswith("URI: ") else l for l in lines]
    open(os.path.join(out, "Packages"), "w").write("\n".join(lines))
    sums[base + "/download/packages-" + d] = hashlib.sha512(open(os.path.join(out, "Packages"), "rb").read()).hexdigest()
    for where in ("packages-" + d, "v" + d):
        os.makedirs(os.path.join(srv, "download", where), exist_ok=True)
        for f in os.listdir(os.path.join(releases, d)):
            if f.startswith(("repos-", "settings-")):
                os.symlink(os.path.join(releases, d, f), os.path.join(srv, "download", where, f))
def walk(x):
    if isinstance(x, dict):
        return {k: walk(v) for k, v in x.items()}
    if isinstance(x, list):
        return [walk(v) for v in x]
    return here(x) if isinstance(x, str) else x
j = {k: walk(v) for k, v in j.items() if k != "indexes"} | {"indexes": {here(b): sums[here(b)] for b in j["indexes"] if here(b) in sums}}
json.dump(j, open(os.path.join(srv, "latest/download/update.json"), "w"), indent=1)
print("the server has", len(sums), "releases; update.json names", len(j["indexes"]))
PY
GNUPGHOME="$KEYHOME" gpg --batch --yes --detach-sign --output "$SRV/releases/latest/download/update.json.sig" "$SRV/releases/latest/download/update.json"
[ -z "${FOLDER:-}" ] || { echo "$U is ready in $FOLDER, for $BASE"; exit 0; }
python3 -m http.server --bind 127.0.0.1 --directory "$SRV" "$PORT" > "$W/server.log" 2>&1 &
server=$!

# ---- The Mac: the disc's own system, with a layer for what changes ----
R=$(mktemp -d "$D/run.XXXXXX") || exit 2
T="$R/mac"; mkdir "$R"/{mac,disc,changes,scratch}
down() {
  kill $server 2>/dev/null; chroot_umount "$T" 2>/dev/null; mountpoint -q "$T" && sudo umount "$T"; mountpoint -q "$R/disc" && sudo umount "$R/disc"
  # (Kept only if it passed, and once nothing is mounted over it any more.)
  if [ -n "$KEEP" ] && [ "$fail" = 0 ] && [ "$pass" -gt 0 ] && [ ! -e "$D/states/$KEEP" ] && ! grep -q " $T" /proc/self/mounts; then
    mkdir -p "$D/states" && echo "$ON $WHICH" > "$D/states/$KEEP.from" && sudo mv -T "$R/changes" "$D/states/$KEEP" && echo "kept as $KEEP"; fi
  if grep -q " $R/" /proc/self/mounts; then echo "still mounted, left as it is: $R"
  else case "$R" in "$WORK"/update-from-disc/run.??????) sudo rm -rf --one-file-system "$R" ;; esac; fi
}
trap down EXIT
# (Unpacked once for each disc: 2.7 GB. The VM's kernel can't read it where it is: xz with PowerPC's filter.)
SYS="$D/$ON"
# (One at a time: two of these side by side use the same unpacked disc, and the first unpacks it.)
exec 7> "$SYS.lock"; flock 7
if [ ! -d "$SYS/etc" ] || [ "$(cat "$SYS.from" 2>/dev/null)" != "$WHICH" ]; then
  sudo rm -rf --one-file-system "$SYS" "$SYS.from"
  sudo mount -o loop,ro "$ISO" "$R/disc" || exit 2
  sfs=$(find "$R/disc" -name '*.sfs' -o -name '*.squashfs' | head -1); [ -n "$sfs" ] || { echo "no system on $ISO" >&2; exit 2; }
  sudo unsquashfs -no-progress -d "$SYS" "$sfs" > "$W/unpack.txt" 2>&1 || { tail -3 "$W/unpack.txt"; exit 2; }
  echo "$WHICH" > "$SYS.from"; sudo umount "$R/disc"
fi
exec 7>&-
sudo mount -t overlay overlay -o "lowerdir=${STATE:+$D/states/$STATE:}$SYS,upperdir=$R/changes,workdir=$R/scratch" "$T" || exit 2
chroot_mount "$T"
run() { in_chroot "$T" "G4_UPDATE_BASE=$BASE G4_KERNEL_FLAVOUR=$FLAVOUR $*"; }
packages() { (cd "$1/var/db/pkg" && ls -d */*-[0-9]* | while read -r p; do echo "$p $(cat "$p/BUILD_TIME" 2>/dev/null)"; done | sort); }
packages "$T" > "$W/before.txt"; packages "$IMG" > "$W/wanted.txt"
sudo find "$T/etc" -name '._cfg*' | sort > "$W/cfg-before.txt"
owners="$T/var/lib/nftables/rules-save"; echo "# the owner's own line" | sudo tee -a "$owners" > /dev/null; own=$(sudo md5sum "$owners")

# ---- 1. The update ----
run "g4-update --check" > "$W/check.txt" 2>&1; sed 's/^/   /' "$W/check.txt" | tail -5
s=$(since); run "g4-update --yes" > "$LOG" 2>&1; rc=$?
tail -3 "$LOG" | sed 's/^/   /'
shown=${V#20}; case "$V" in 2026.*) shown=$V ;; esac
# (The Mac's own g4-update does it, not the one in the update: 27's disc still says 2027 here.)
if [ $rc = 0 ] && grep -qE "G4 Linux is now ($shown(\.[0-9]+)?|$V)\." "$LOG"; then ok "g4-update did it in $(since "$s") s here, and says so"; else bad "g4-update ended with $rc (see $LOG)"; fi

# ---- 2. The packages ----
# (A disc leaves some packages off that an installed Mac gets with its first update: they're named, not wrong.
# And it has both kernels, for one processor and for two: a Mac keeps its own, the other one has to go.)
packages "$T" > "$W/after.txt"
python3 - "$W" "$OTHER" <<'PY' && ok "the packages are the new system's" || bad "the packages aren't the new system's"
import re, sys
def read(n):
    return dict(l.split(" ", 1) if " " in l.strip() else (l.strip(), "") for l in open(sys.argv[1] + "/" + n) if l.strip())
b, a, w = read("before.txt"), read("after.txt"), read("wanted.txt")
name = lambda p: re.sub(r"-[0-9][^-]*(-r[0-9]+)?$", "", p)
new = sorted(p for p in a if a[p] != b.get(p)); gone = sorted(p for p in b if p not in a)
print("   changed or new:", " ".join(new) or "nothing"); print("   gone:", " ".join(gone) or "nothing")
bn = {name(p) for p in b}
extra = [p for p in new if name(p) not in bn]; print("   that weren't on the disc:", len(extra))
other = sys.argv[2]
wrong = [p for p in w if p not in a and name(p) != other] + [p for p in new if p in w and a[p].strip() != w[p].strip()] + [p for p in a if name(p) == other]
kernel = [p for p in a if name(p) in ("sys-kernel/g4linux-kernel", "sys-kernel/g4linux-kernel-smp")]; print("   its kernel:", " ".join(kernel) or "NONE"); wrong += [] if kernel else ["a kernel"]
print("   not as in the new system:", " ".join(wrong) or "none")
sys.exit(bool(wrong) or not new)
PY

# ---- 3. Their files ----
sudo python3 - "$W" "$T" "$IMG" <<'PY' && ok "their files are the new system's, byte for byte" || bad "some files aren't the new system's"
import hashlib, os, sys
w, mac, img = sys.argv[1:]
b = dict(l.rstrip("\n").split(" ", 1) for l in open(w + "/before.txt")); a = dict(l.rstrip("\n").split(" ", 1) for l in open(w + "/after.txt"))
# (GDK's list of picture formats is written by its own tool on each Mac, not unpacked: with --update-cache, as the image
# has it, it ends in one empty line less than printed, as its package does it. Only that much may differ.)
def sha(p):
    t = open(p, "rb").read()
    return hashlib.sha256(t.rstrip(b"\n") if p.endswith("/gdk-pixbuf-2.0/2.10.0/loaders.cache") else t).hexdigest()
n = 0; wrong = []; blocks = []; forms = []; manuals = []
for p in sorted(a):
    if a[p] == b.get(p) or not os.path.isdir(f"{img}/var/db/pkg/{p}"):
        continue
    for l in open(f"{mac}/var/db/pkg/{p}/CONTENTS", encoding="utf-8", errors="surrogateescape"):
        if not l.startswith("obj "):
            continue
        f = l[4:].rsplit(" ", 2)[0]; x, y = mac + f, img + f; n += 1
        if not os.path.lexists(y) and (not os.path.lexists(x) or f.startswith(("/usr/share/locale/", "/usr/share/doc/"))):
            continue                        # (left out of both; or of the disc, which has English only, and no packages' documentation)
        if f.endswith(".a") and os.path.isfile(x) and not os.path.lexists(y):
            blocks.append(f); continue      # (a library to compile others with, which the image leaves out: no program reads it when it runs)
        if f.startswith("/var/log/") and os.path.basename(f).startswith(".keep") and os.path.isfile(x) and not os.path.getsize(x) and not os.path.lexists(y):
            continue                        # (an empty file that only keeps a folder for logs: the image has no logs)
        if f.startswith("/usr/share/cups/data/form_") and f.endswith(".pdf") and os.path.isfile(x) and not os.path.lexists(y):
            # (forge/image.sh leaves the forms in other languages off the disc. The package brings them: whole, by its own sum.)
            if hashlib.md5(open(x, "rb").read()).hexdigest() == l.split()[-2]: forms.append(f); continue
        if f.startswith(("/usr/share/info/", "/usr/share/gtk-doc/")) and os.path.isfile(x) and not os.path.lexists(y):
            # (the same with manuals for the info program and for programmers)
            if hashlib.md5(open(x, "rb").read()).hexdigest() == l.split()[-2]: manuals.append(f); continue
        if not os.path.lexists(x) or not os.path.lexists(y) or (os.path.isfile(x) and os.path.isfile(y) and sha(x) != sha(y)):
            wrong.append(f)
if blocks: print("   NOTE: only for compiling, and not in the image:", *blocks)
if forms: print("   NOTE: a form in another language, left off the disc:", *forms)
if manuals: print("   NOTE: manuals, left off the disc:", *manuals)
print(f"   {n} files looked at; different: {len(wrong)}", *wrong[:20], sep="\n     " if wrong else "")
sys.exit(bool(wrong) or not n)
PY

# ---- 4, 5 and 6 ----
sudo find "$T/etc" -name '._cfg*' | sort | comm -13 "$W/cfg-before.txt" - > "$W/cfg.txt"
[ -s "$W/cfg.txt" ] && bad "settings files left to look at: $(sed "s|$T||" "$W/cfg.txt" | paste -sd' ' -)" || ok "no settings file is left to look at"
[ "$(sudo md5sum "$owners")" = "$own" ] && ok "the owner's firewall is as it was" || bad "the owner's firewall was written over"
run "g4-update --check" > "$W/again.txt" 2>&1; rc=$?; sed 's/^/   /' "$W/again.txt" | tail -2
[ $rc = 1 ] && grep -qi "up to date" "$W/again.txt" && ok "asked again, there's nothing to do" || bad "asked again, it ended with $rc"      # (1: nothing newer)

# ---- 7. The next update's way to the package settings ----
if [ ! -f "$REL/settings-$U.tar.xz.sig" ]; then echo "   ($U has no settings by themselves: the short way isn't tried)"
else
  ids() { for r in gentoo g4linux; do sudo python3 -I "$ROOT/forge/repos-id.py" "$T/var/db/repos/$r"; done; }
  was=$(ids); echo $((N - 1)) | sudo tee "$T/etc/g4linux/revision" > /dev/null; seen=$(wc -l < "$W/server.log")
  sudo rm -rf --one-file-system "$T/var/db/repos/g4linux/g4linux"                     # (so it has to be brought)
  s=$(since); run "g4-update --yes" > "$W/short.txt" 2>&1; rc=$?
  asked=$(tail -n +$((seen + 1)) "$W/server.log" | grep -oE 'GET [^ ]*(repos|settings)-[^ ]*xz ' | sed 's|.*/||' | paste -sd' ' -)
  [ $rc = 0 ] && [ "$(echo $asked)" = "settings-$U.tar.xz" ] && ok "the next update fetches G4 Linux's settings alone, in $(since "$s") s here" || bad "the next update ended with $rc and fetched ${asked:-nothing} (see $W/short.txt)"
  [ "$(ids)" = "$was" ] && ok "...and the Mac has the settings it had from the whole" || bad "its settings aren't those of the whole archive"
fi

if [ -n "${ALSO:-}" ]; then . "$ALSO"; fi
echo "== $pass passed, $fail failed"
[ "$fail" = 0 ]
