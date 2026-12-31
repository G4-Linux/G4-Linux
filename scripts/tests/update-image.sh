#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# An update as one image (forge/update-image.py, installer/g4-update-image), against the same update by Portage.
#
# The stand-ins are Macs that update-from-disc.sh kept (KEEP=): nothing of theirs is changed. One is updated by Portage, once
# (it stays, for the next run); the image is made from the two; and then others are updated by it. The parts, and when they pass:
#   portage  the update by Portage, unless it's there from before (an hour or more)
#   make     the image is made
#   same     every file, link, folder, owner, mode, time and database entry is then as Portage leaves it, but for what
#            update-image-compare.py names
#   owned    a Mac with things of its owner's (a package that the release doesn't have, settings changed or taken away, masks for Portage) is
#            refused, with nothing changed; and a file that has another name leaves that one as it was
#   left-out a Mac without all that forge/image.sh leaves out of the discs (manuals, languages...): it ends as by Portage, which brings what these packages have
#   apps     a Mac with programs from the App Store (APPS): the image is for it only if it's sure that nothing of theirs is touched, and then all is
#            as Portage leaves it (which apps-portage does first, cut off half-way), they're in the menus and start
#   others   a Mac that isn't in that state is refused, with nothing changed: a package more that the release has too, one less, another build,
#            a changed program, an update behind, Portage at work, a damaged image
#   kills    killed at KILLS (20) random moments and started again: it's the old system to the last file, or the new one
#   steps    the same at 4 random files as they're written, and at STEPS (20) random steps while the files change places, or halfway through
#            one, and once more while it finishes
#   power    the power goes at POWER (10) random moments or steps, with what wasn't on the disk yet lost: the same
#   full     a full disk before it, during the unpacking, and while files change places
#   update   g4-update itself, from a web server here, with G4_UPDATE_IMAGE=1, and where update.json names the image; and where the image can't be used, Portage without a word
#   killed   g4-update-image is killed while g4-update waits for it: it says so, says the same when it's asked again, and the next start finishes it
#   stuck    one that was cut off and can't be finished (what is left to do can't be read, a step fails, no room) is in nobody's way after the next start
#   stuck-again  ... one of its packages can't be installed once more: the update ends as any
#   store    a program from the App Store comes and goes (g4 install, g4 remove)
#   restart  a whole Mac, emulated, with its own kernel, grub-mkconfig and g4-setup (asked for by name only): the power goes at a random step, as GRUB's new menu
#            has just taken its place, as an older kernel is half gone, and as the lists are made. Each time it's started with the kernel that GRUB finds
#            on that disk, g4-update-boot finishes the update with nobody asking, and it's as by Portage. Then it starts with the new kernel, and there's a
#            picture of its screen
#   other-disc  two Macs with the same update that began with different discs: this one, and OTHER (u24-smp). Packages that OTHER lacks
#            something of are put over themselves there by an image that was made on this one (FROM is REVISION then, as there's no update between them)
# And of the update by Portage itself, asked for by name only (with the tries on the file system that "portage" was made on, not on one in memory: Portage
# keeps some lists of a package's files in the order in which its file system names them, and that's compared too):
#   stuck-portage  what "stuck" leaves to Portage, by Portage: it ends as any update of its
#   stuck-middle   ... with half of the files in place, and what's still to be done written in a way that the program doesn't know (JOURNAL): every
#            file is the new one then, and nothing of the image is left
#   once     what each package has done after it, once at the end (g4-after-packages): the same files as "portage" has, and how long both took
#   once-cut the same cut off at CUTS (1) random moments: at the next start all of it is done, and the next g4-update ends with the same files
# In the forge VM: [FLAVOUR=smp] [STATE=u21-smp] scripts/tests/update-image.sh RELEASE REVISION FROM [PART...]
#   STATES=DIR: where the kept Macs are, if not with update-from-disc.sh's, each with its NAME.from, which says what disc's system it was kept over. AFTER=LAYER:LAYER...: another Mac that Portage updated. SEED=N: the same random moments. ASIDE=NAME: beside another run for the same Mac. DISKS=DIR: where "restart" has its disk (5 GB). WHERE="step menu kernels lists": only at some of these.
set -uo pipefail
if [ -z "${OWN_VIEW:-}" ]; then
  exec sudo unshare --mount --propagation slave sudo -u "$(id -un)" env HOME="$HOME" PATH="$PATH" OWN_VIEW=1 STATES="${STATES:-}" STATE="${STATE:-}" FLAVOUR="${FLAVOUR:-}" \
    AFTER="${AFTER:-}" APPS="${APPS:-}" KILLS="${KILLS:-}" STEPS="${STEPS:-}" POWER="${POWER:-}" CUTS="${CUTS:-}" SEED="${SEED:-}" PORT="${PORT:-}" ASIDE="${ASIDE:-}" DISKS="${DISKS:-}" WHERE="${WHERE:-}" OTHER="${OTHER:-}" LEVEL="${LEVEL:-}" G4_RELEASES="${G4_RELEASES:-}" nice -n "${NICE:-15}" bash "${BASH_SOURCE[0]}" "$@"
fi
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
V="${1:?the release, such as 2027}" N="${2:?the number of the update}" FROM="${3:?the update before}"; shift 3
FLAVOUR="${FLAVOUR:-up}" PORT="${PORT:-$((18199 + N))}"; STATE="${STATE:-u$FROM-$FLAVOUR}"
RELEASES="${G4_RELEASES:-$ROOT/out/release}"
D="$WORK/update-from-disc"; STATES="${STATES:-$D/states}"; I="$WORK/u24-image"; NAME="image-$V-u$N-from-u$FROM-$FLAVOUR"
WHICH="u$N-$FLAVOUR"
# A kept Mac's folders for overlayfs: what's different on it, over the very disc's system that it was made from.
layers() {
  [ -d "$STATES/$1/var/db/pkg" ] || { echo "no Mac is kept as $1" >&2; return 1; }
  local on='' its=''; [ ! -f "$STATES/$1.from" ] || read -r on its < "$STATES/$1.from"
  [ -n "$its" ] && [ "$(cat "$D/$on.from" 2>/dev/null)" = "$its" ] || { echo "$STATES/$1.from doesn't say which disc $1 was made from, or that one isn't here any more (see update-from-disc.sh)" >&2; return 1; }
  echo "$STATES/$1:$D/$on"
}
LOWER=$(layers "$STATE") || exit 2
BY_PORTAGE="$I/macs/portage-$WHICH/changes"; AFTER="${AFTER:-$BY_PORTAGE:$LOWER}"
INDEX="$RELEASES/$V-u$N/packages/Packages"; [ -f "$INDEX" ] || { echo "no $INDEX" >&2; exit 2; }
O="$I/images"; TRIES="$I/tries-$WHICH${ASIDE:+-$ASIDE}"; SERVED="$I/server-u$N"; mkdir -p "$O" "$TRIES" "$I/macs"
APPS="${APPS:-games-fps/doom app-office/gnumeric}"
RANDOM=${SEED:=$RANDOM}; echo "(SEED=$SEED)"
pass=0 fail=0 SERVER="" BASE="http://127.0.0.1:$PORT/releases"
ok()  { echo "PASS $*"; pass=$((pass + 1)); }
bad() { echo "FAIL $*"; fail=$((fail + 1)); }

# ---- Stand-ins ----
# One is a folder, $M: mac (where it's mounted, $T) and changes (over $LOWER), which may be on a small disk of its own ($M/disk).
at() { M="$1/$2" T="$1/$2/mac"; }
layer() { if [ -d "$TRIES/$1/disk/changes" ]; then echo "$TRIES/$1/disk/changes"; else echo "$TRIES/$1/changes"; fi; }
mounted() {
  local u="$M"; [ ! -d "$M/disk" ] || u="$M/disk"
  mkdir -p "$T"; sudo mkdir -p "$u/changes" "$u/scratch"
  sudo mount -t overlay overlay -o "lowerdir=$LOWER,upperdir=$u/changes,workdir=$u/scratch" "$T" && chroot_mount "$T" || { echo "$T can't be mounted" >&2; exit 2; }
}
# All that runs on it ends at the same moment, as when the power goes: stopped first, so that nobody sees another one end and still does something about it.
those() { local d; for d in /proc/[0-9]*; do [ "$(sudo readlink "$d/root" 2>/dev/null)" != "$T" ] || echo "${d#/proc/}"; done; }
nobody_left() {
  local now="" was=none
  while [ "$now" != "$was" ]; do was=$now; now=$(those); [ -z "$now" ] || sudo kill -STOP $now 2>/dev/null; done
  while now=$(those); [ -n "$now" ]; do sudo kill -9 $now 2>/dev/null; sleep 0.2; done
  # (The sudo that waits for them outside has stopped itself with them.)
  now=$(pgrep -f "^sudo chroot $T ") && sudo kill -CONT $now
}
# (What was killed on it may take a moment to be gone.)
shut() { local i; chroot_umount "$T"; for i in 1 2 3 4 5 6 7 8 9; do mountpoint -q "$T" || return 0; ! sudo umount "$T" 2>/dev/null || return 0; sleep 1; done; sudo umount "$T"; }
away() {
  at "$TRIES" "${1:?}"; [ -d "$M" ] || return 0
  shut; ! mountpoint -q "$M/disk" || sudo umount "$M/disk"
  ! grep -q " $M/" /proc/self/mounts || { echo "$M is still in use" >&2; exit 2; }
  sudo rm -rf --one-file-system "${TRIES:?}/${1:?}"
}
# mac NAME: a new one. (It has this tree's g4-update, and has named its kernel, as g4-update does first.)
mac() { away "$1"; mounted; tools; }
tools() {
  sudo cp "$ROOT"/installer/g4-update-{image,needs,pick} "$T/usr/libexec/g4linux/"; sudo chmod 755 "$T"/usr/libexec/g4linux/g4-update-{image,needs,pick}
  sudo cp "$ROOT/installer/g4-update" "$T/usr/bin/g4-update"; sudo chmod 755 "$T/usr/bin/g4-update"
  # (A Mac that is offered an image has the start-up that knows of them, from an update before.)
  sudo cp "$ROOT/installer/g4-update-boot.initd" "$T/etc/init.d/g4-update-boot"; sudo chmod 755 "$T/etc/init.d/g4-update-boot"
  sudo mkdir -p "$T/root/image"; sudo cp "$ROOT/scripts/tests/update-image-break.py" "$INDEX" "$T/root/image/"
  [ ! -f "$O/$NAME.list" ] || sudo cp "$O/$NAME.list" "$O/$NAME.data" "$T/root/image/"
  run /usr/libexec/g4linux/g4-kernel-flavour --keep
}
# another NAME OF [MB]: one as OF is, on a disk of MB if said.
another() {
  local u
  away "$1"; mkdir -p "$M"; u="$M"
  if [ -n "${3:-}" ]; then
    u="$M/disk"; mkdir "$u"; truncate -s "$3M" "$M/disk.img"; mkfs.ext4 -q -m 0 "$M/disk.img" && sudo mount -o loop "$M/disk.img" "$u" || exit 2
  fi
  sudo cp -a "$(layer "$2")" "$u/changes" && sudo sync -f "$u" && mounted
  # (A note of what's still to be done is good only in the very place where it was written, so that one from a backup is no danger: here it's this one's.)
  ! sudo test -f "$T/var/lib/g4linux/image/journal" || note 's = os.stat(home + "/packages"); j["place"] = [s.st_ino, int(s.st_ctime)]'
}
RUNNING=$(ls -d "$STATES/$STATE"/boot/vmlinux-* "${LOWER#*:}"/boot/vmlinux-* 2>/dev/null | sed 's|.*/vmlinux-||' | sort -V | if [ "$FLAVOUR" = smp ]; then grep smp; else grep -v smp; fi | tail -n 1)
run() { in_chroot "$T" "export G4_KERNEL_FLAVOUR=$FLAVOUR G4_RUNNING=$RUNNING; $*" < /dev/null; }
TOOL=/usr/libexec/g4linux/g4-update-image; BREAK="python3 -B /root/image/update-image-break.py $TOOL"
# The system's lists take most of the time here, so of the tries that are stopped and started again only some are made with them (every fourth), and
# the others are "bare": BARE=1 (update-image-break.py).
way() {
  LIKE=same WHOLE="$TOOL" FINISH="$TOOL finish"
  [ "$1" != bare ] || { LIKE=bare BREAK="BARE=1 ${BREAK#BARE=1 }"; WHOLE="$BREAK steps"; FINISH="$BREAK steps finish"; }
}
way whole
LIST="/root/image/$NAME.list"; DATA="/root/image/$NAME.data"; PACKAGES=/root/image/Packages
FITS="$TOOL fits $LIST $PACKAGES"; APPLY="apply $LIST $DATA $PACKAGES"
# compare LAYERS LAYERS LAYER...: 0 if they're the same but for what's named, and says what differs. as NAME NAME: two tries.
view() { sudo bash "$ROOT/scripts/tests/update-image-view.sh" "$@"; }
compare() { local a="$1" b="$2"; shift 2; view "a=$a" "b=$b" -- python3 -B "$ROOT/scripts/tests/update-image-compare.py" $ANOTHER a b "$@"; }
ANOTHER=""          # --another-run: update-image-compare.py says what for
as() { compare "$(layer "$1"):$LOWER" "$(layer "$2"):$LOWER" "$(layer "$1")" "$(layer "$2")"; }
listed() { zstd -dc "$O/$NAME.list" | python3 -c "import json, sys; d = json.load(sys.stdin); print($1)"; }

# ---- The same update by Portage, and the image ----
server() {
  curl -fsI "$BASE/latest/download/update.json" > /dev/null 2>&1 && return
  [ -d "$SERVED" ] || FOLDER="$SERVED" AT="http://127.0.0.1:$PORT" bash "$ROOT/scripts/tests/update-from-disc.sh" "$V" "$N" || exit 2
  python3 -m http.server --bind 127.0.0.1 --directory "$SERVED" "$PORT" > "$SERVED.log" 2>&1 & SERVER=$!
  trap 'kill "$SERVER"' EXIT; sleep 2
}
portage() {
  set -- "portage-$WHICH"; at "$I/macs" "$1"
  [ ! -f "$M/done" ] || { echo "($1 is there from before)"; return 0; }
  [ ! -d "$M" ] || { echo "$M was begun and isn't done" >&2; exit 2; }
  server; mounted
  if run "export G4_UPDATE_BASE=$BASE; time g4-update --yes" > "$M/log.txt" 2>&1; then ok "$1: the update by Portage, in $(sed -n 's/^real[[:space:]]*//p' "$M/log.txt") here"; touch "$M/done"
  else bad "$1: the update by Portage"; tail -n 5 "$M/log.txt"; fi
  shut
}
# A Mac with programs from the App Store ($APPS), from the release it had: as it was, and updated by Portage.
with-apps() {
  local port p=""
  at "$I/macs" "apps-$WHICH"; [ ! -f "$M/done" ] || return 0
  [ ! -d "$M" ] || { echo "$M was begun and isn't done" >&2; exit 2; }
  server; mounted; port=$(run "sed -n '/^\$/q; s|^URI: http://127.0.0.1:\([0-9]*\)/.*|\1|p' /var/lib/g4linux/packages/packages-$V-u$FROM/Packages")
  [ "$port" = "$PORT" ] || { python3 -m http.server --bind 127.0.0.1 --directory "$SERVED" "${port:?}" > "$M/server.log" 2>&1 & p=$!; sleep 2; }
  if run "g4 install $APPS" > "$M/log.txt" 2>&1; then ok "$APPS from the App Store: $(grep -c '^>>> Completed' "$M/log.txt") packages"; touch "$M/done"; else bad "$APPS can't be installed"; tail -n 12 "$M/log.txt"; fi
  [ -z "${p:-}" ] || kill "$p"; shut; [ -f "$M/done" ] || exit 1
}
apps-portage() {
  local k; with-apps; at "$I/macs" "apps-portage-$WHICH"; [ ! -f "$M/done" ] || { echo "(apps-portage-$WHICH is there from before)"; return 0; }
  [ ! -d "$M" ] || { echo "$M was begun and isn't done" >&2; exit 2; }
  # (As g4-update does it from here on: what comes after each package once at the end. And cut off on the way, as "once-cut": it has to come to the same.)
  mkdir "$M"; sudo cp -a "$I/macs/apps-$WHICH/changes" "$M/changes"; mounted; tools; once_tools
  k=$fail; cut_off; [ "$fail" != "$k" ] || touch "$M/done"
  shut
}
make() {
  [ -d "${AFTER%%:*}/var/db/pkg" ] || { echo "no Mac that Portage updated: ${AFTER%%:*}" >&2; exit 2; }
  if view "before=$LOWER" "after=$AFTER" -- python3 -B "$ROOT/forge/update-image.py" before after "$O" --release "$V" --revision "$N" --from "$FROM" --flavour "$FLAVOUR" \
      --level "${LEVEL:-19}" --packages "$RELEASES/$V-u$N/packages" && sudo chown "$(id -u):$(id -g)" "$O/$NAME.list" "$O/$NAME.data" &&
      GNUPGHOME="$WORK/release-gnupg" gpg --batch --yes --detach-sign --output "$O/$NAME.list.sig" "$O/$NAME.list"; then ok "the image is made"
  else bad "no image"; echo "$pass passed, $fail failed"; exit 1; fi
}

same() {
  local t
  mac same; t=$(date +%s)
  if run "$BREAK steps $APPLY" > "$M/said" 2>&1; then ok "the image is in place, in $(($(date +%s) - t)) s here"; else bad "the image didn't go in: $(cat "$M/said")"; fi
  echo "$(($(date +%s) - t)) $(sed -n 's/^steps=//p' "$M/said")" > "$TRIES/took"; grep -v '^steps=' "$M/said"
  if run "$FITS" > /dev/null 2>&1; then bad "it would go in again"; else ok "it isn't for a Mac that has it"; fi
  shut
  if compare "$(layer same):$LOWER" "$AFTER" "$(layer same)" "${AFTER%%:*}"; then ok "every file and entry is as Portage leaves it"; else bad "something isn't as Portage leaves it"; fi
}

# ---- Macs that began with another disc ----
# as_a_disc PACKAGE...: takes away what the discs leave out, but for what these packages have.
as_a_disc() {
  sudo python3 -B - "$ROOT/forge/update-image.py" "$T" "$@" <<'PY'
import importlib.machinery as im, importlib.util as iu, os, sys
sys.dont_write_bytecode = True
l = im.SourceFileLoader("make", sys.argv[1]); U = iu.module_from_spec(iu.spec_from_loader("make", l)); l.exec_module(U)
root, n = sys.argv[2], 0
db = U.database(root)
kept = {U.real(root, p) for c in sys.argv[3:] for p in db[c].contents}
# (The C library's own .a are on the discs.)
kept |= {U.real(root, p) for q in db.values() if q.cp == "sys-libs/glibc" for p in q.contents if p.endswith(".a")}
for d, ds, fs in os.walk(root + "/usr", topdown=False):
    at = d[len(root):]
    for f in fs:
        if U.NOT_ON_DISCS.match(f"{at}/{f}") and f"{at}/{f}" not in kept:
            os.unlink(f"{d}/{f}")
            n += 1
    if U.NOT_ON_DISCS.match(at + "/x") and at not in kept and at not in ("/usr/share/doc", "/usr/share/info", "/usr/share/gtk-doc") and not os.listdir(d):
        os.rmdir(d)
print(f"({n} files taken away)")
PY
}
left-out() {
  local news lacks; news=$(listed '" ".join(p["new"] for p in d["packages"])')
  mac left; as_a_disc; lacks=$(listed '"\n".join(f["path"] for f in d["files"] if f["there"])' | while read -r f; do sudo test -e "$T$f" || echo "$f"; done | grep -c .)
  if run "$TOOL $APPLY" > "$M/said" 2>&1; then ok "a Mac without what the discs leave out, $lacks files of these packages too: the image is in place"; else bad "it isn't for a Mac without what the discs leave out: $(cat "$M/said")"; fi; shut
  LOWER="$AFTER" mac wanted; as_a_disc $news; shut
  if compare "$(layer left):$LOWER" "$(layer wanted):$AFTER" "$(layer left)" "$(layer wanted)" "${AFTER%%:*}"; then ok "... and it's as by Portage, with all that these packages have, and still without the others'"; else bad "... and it isn't as by Portage"; fi
  away left; away wanted
}
other-disc() {
  local other these said; other=$(layers "${OTHER:-u24-smp}") || { bad "other-disc: no such Mac"; return; }
  [ "$FROM" = "$N" ] || { echo "other-disc: FROM has to be $N" >&2; exit 2; }
  # (Not those that no image may bring, nor big ones: 12 MB at most.)
  these=$(view "a=$LOWER" "b=$other" -- python3 -B - "$ROOT/forge/update-image.py" <<'PY'
import importlib.machinery as im, importlib.util as iu, os, sys
sys.dont_write_bytecode = True
l = im.SourceFileLoader("make", sys.argv[1]); U = iu.module_from_spec(iu.spec_from_loader("make", l)); l.exec_module(U)
a, b = U.database("a"), U.database("b")
for c, p in a.items():
    if c in b and p.cp not in U.CORE and p.cp not in U.KERNELS:
        lacks = [f for f, (k, _, _) in p.contents.items() if os.path.lexists("a" + f) and not os.path.lexists("b" + f)]
        unknown = []
        U.known_steps(p, U.PHASES, unknown)
        if lacks and not unknown and sum(os.path.getsize("a" + f) for f, (k, _, _) in p.contents.items() if k == "obj" and os.path.isfile("a" + f)) < 12 << 20:
            print(p.cp)
PY
  ) || exit 2
  [ -n "$these" ] || { bad "other-disc: OTHER lacks nothing"; return; }
  if view "a=$LOWER" -- python3 -B "$ROOT/forge/update-image.py" a a "$TRIES" --release "$V" --revision "$N" --from "$N" --flavour "$FLAVOUR" --level 3 --again $these > "$TRIES/made" 2>&1; then ok "an image of $(wc -w <<< "$these") packages: $(cat "$TRIES/made")"; else bad "no image: $(tail -n 3 "$TRIES/made")"; return; fi
  LOWER="$other" mac there; sudo cp "$TRIES/$NAME.list" "$TRIES/$NAME.data" "$T/root/image/"
  if said=$(run "$TOOL $APPLY" 2>&1); then ok "a Mac from another disc: it's in place"; else bad "a Mac from another disc: $said"; fi; shut
  if view "a=$LOWER" "was=$other" "b=$(layer there):$other" -- python3 -B - "$ROOT" $these <<'PY'
import importlib.machinery as im, importlib.util as iu, os, sys, collections
sys.dont_write_bytecode = True
def load(n, f):
    l = im.SourceFileLoader(n, f); m = iu.module_from_spec(iu.spec_from_loader(n, l)); l.exec_module(m); return m
U, C = load("make", sys.argv[1] + "/forge/update-image.py"), load("compare", sys.argv[1] + "/scripts/tests/update-image-compare.py")
n, wrong = collections.Counter(), []
for c, p in U.database("a").items():
    if p.cp in sys.argv[2:]:
        for f in p.contents:
            r = U.real("a", f)
            if U.MADE.search(r):
                continue
            a, was, b = (C.what(x + r) for x in ("a", "was", "b"))
            like = was if a is None or was and os.path.isdir("a" + r) else a      # (a folder that's there stays as it is)
            d = C.difference(b, like) - {"names"}
            n["came" if b and not was else "there"] += 1
            if d:
                wrong.append(f"{c}: {r} ({' '.join(sorted(d))})")
print(f"{dict(n)}", *wrong[:12], sep="\n   ")
sys.exit(bool(wrong))
PY
  then ok "... all that these packages have is as on the Mac where the image was made"; else bad "... something isn't as on the Mac where the image was made"; fi
  away there; rm -f "$TRIES/$NAME".*
}

# ---- What an owner may have done to their Mac ----
# extra CATEGORY/NAME VERSION: a package the image doesn't know of, with a program in /usr/bin.
extra() {
  local d="$T/var/db/pkg/$1-$2" p="/usr/bin/${1#*/}-by-owner" k
  sudo mkdir -p "$d"; printf '#!/bin/sh\necho mine\n' | sudo tee "$T$p" > /dev/null; sudo chmod 755 "$T$p"
  for k in "CATEGORY=${1%/*}" "PF=${1#*/}-$2" SLOT=0 EAPI=8 KEYWORDS=ppc BUILD_TIME=1700000000 COUNTER=9000 repository=g4linux DEFINED_PHASES=-; do echo "${k#*=}" | sudo tee "$d/${k%%=*}" > /dev/null; done
  printf 'dir /usr\ndir /usr/bin\nobj %s %s %s\n' "$p" "$(sudo md5sum "$T$p" | cut -d' ' -f1)" "$(sudo stat -c %Y "$T$p")" | sudo tee "$d/CONTENTS" > /dev/null
  echo "$1" | sudo tee -a "$T/var/lib/portage/world" > /dev/null
}
owner() {
  printf '# mine\nvolume=70\n' | sudo tee -a "$T/etc/mpv/mpv.conf" > /dev/null        # settings the update has too, changed
  echo "# mine" | sudo tee -a "$T/etc/g4linux/login.conf" > /dev/null
  sudo rm "${T:?}/etc/xdg/fastfetch/config.jsonc"                                         # taken away
  echo "# mine" | sudo tee "$T/etc/sysctl.d/99-mine.conf" > /dev/null                 # one of their own
  extra app-misc/mine 1
}
# Settings the update has too, as this kind of Mac has them: one that is there, and one that isn't its own package's any more.
owned() {
  local set
  set=$(listed 'next(f["path"] for f in d["files"] if f["path"].startswith("/etc/") and f["kind"] == "f" and f["there"])')
  one_owned() { mac asked; "$2"; shut; another owned asked; not "$1" 3 "$TOOL $APPLY"; shut; if as owned asked > "$M/compare" 2>&1; then ok "... and it left no trace"; else bad "... but it left something: $(cat "$M/compare")"; fi; away owned; away asked; }
  a_package() { extra app-misc/mine 1; }; changed_settings() { echo "# mine" | sudo tee -a "$T$set" > /dev/null; }; no_settings() { sudo rm "${T:?}$set"; }
  masks() { echo "app-misc/mine" | sudo tee "$T/etc/portage/package.mask/mine" > /dev/null; }
  one_owned "a package more, and Portage isn't asked" a_package
  one_owned "settings changed ($set)" changed_settings
  one_owned "settings taken away ($set)" no_settings
  one_owned "something of one's own for Portage" masks
  one_owned "all of them" owner
  mac asked; echo "# mine" | sudo tee "$T/etc/sysctl.d/99-mine.conf" > /dev/null; sudo mkdir -p "$T/home/me"; echo mine | sudo tee "$T/home/me/a file" > /dev/null
  if run "$FITS"; then ok "files of one's own that no package has: it fits"; else bad "a file of one's own that no package has"; fi; away asked
  # Another name of a file: it has what it had. (Replaced, given a new time only, or gone.)
  mac linked; sudo mkdir "$T/root/names"; local was now apart
  for set in $(listed '" ".join([f["path"] for f in d["files"] if f["kind"] == "f" and "same" not in f and "linked" not in f and f["there"]][::12] + [g["path"] for g in d["going"] if g["kind"] == "f"][:5])'); do sudo test ! -f "$T$set" || sudo ln "$T$set" "$T/root/names/$(tr / + <<< "$set")"; done
  was=$(sudo find "$T/root/names" -type f -printf '%f %m %U %G %s %T@\n' -exec md5sum {} + | sort)
  run "$BREAK steps $APPLY" > /dev/null
  now=$(sudo find "$T/root/names" -type f -printf '%f %m %U %G %s %T@\n' -exec md5sum {} + | sort); apart=$(sudo find "$T/root/names" -type f -links 1 | wc -l)
  if [ -n "$was" ] && [ "$now" = "$was" ] && [ "$apart" -gt 9 ]; then ok "$(sudo ls "$T/root/names" | wc -l) files that had another name: that one has all it had ($apart stand by themselves now, the others had nothing to change)"
  else bad "another name of a file was changed too ($apart stand by themselves)"; diff <(echo "$was") <(echo "$now") | head; fi; away linked
}

# ---- Macs it isn't for ----
not() {   # WHAT CODE COMMAND: it says no and why, and leaves no trace
  local what="$1" code="$2" said rc; shift 2
  said=$(run "$*" 2>&1); rc=$?
  if [ "$rc" = "$code" ] && ! sudo test -e "$M/changes/var/lib/g4linux/image"; then ok "$what: \"$said\""; else bad "$what: $rc, \"$said\""; fi
}
# Doom plays its first demo and Gnumeric opens its window, on a screen of the VM's own. (A program in there reaches it by its name, as they share the network.)
they_start() {   # WHOSE NAME: pictures of both are $I/NAME-*.png
  local x=$((90 + RANDOM % 900)) said p q
  window() { local i w; for i in $(seq 90); do w=$(DISPLAY=":$x" xwininfo -root -tree 2>/dev/null | grep -i "\"[^\"]*$1[^\"]*\":.* [0-9]\\{3,\\}x[0-9]\\{3,\\}" | head -n 1 | sed 's/^ *0x[0-9a-f]* //'); [ -z "$w" ] || break; sleep 1; done; echo "$w"; }
  Xvfb ":$x" -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & p=$!; sleep 2
  # (As the menu starts it, on a Mac whose graphics chip doesn't draw.)
  run "cd /tmp; DISPLAY=:$x SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy G4_DOOM_GL=0 timeout 300 g4-doom -- -timedemo demo1 -nogui" > "$M/doom.txt" 2>&1 & q=$!
  said=$(window doom); sleep 5; DISPLAY=":$x" import -window root "$I/$2-doom.png"; wait "$q"
  if [ -n "$said" ] && grep -q 'timed [0-9]* gametics' "$M/doom.txt"; then ok "$1: Doom plays: $(grep -o 'timed.*' "$M/doom.txt"), in a window: $said"; else bad "$1: Doom doesn't start ($said): $(tail -n 5 "$M/doom.txt")"; fi
  run "cd /tmp; DISPLAY=:$x timeout 90 gnumeric" > "$M/gnumeric.txt" 2>&1 &
  said=$(window gnumeric); sleep 5; DISPLAY=":$x" import -window root "$I/$2-gnumeric.png"
  if [ -n "$said" ]; then ok "$1: Gnumeric's window is there: $said"; else bad "$1: no window of Gnumeric's: $(tail -n 3 "$M/gnumeric.txt")"; fi
  nobody_left; kill "$p"; wait "$p" 2>/dev/null
}
# One with programs from the App Store, by the image: as by Portage; and they're still in the lists they share with others, and one starts.
apps() {
  local at="$SERVED/releases/download/packages-$V-u$N" asked set said
  apps-portage; with() { away apps; mkdir "$M"; sudo cp -a "$I/macs/apps-$WHICH/changes" "$M/changes"; mounted; tools; }
  server; cp "$O/$NAME.list" "$O/$NAME.list.sig" "$O/$NAME.data" "$at/"
  with; asked=$(sudo grep -c '=== Merging\|::: completed emerge' "$T/var/log/emerge.log")
  if run "export G4_UPDATE_BASE=$BASE G4_UPDATE_IMAGE=1; time g4-update --yes" > "$M/log.txt" 2>&1 && [ "$(sudo grep -c '=== Merging\|::: completed emerge' "$T/var/log/emerge.log")" = "$asked" ] && [ "$(sudo cat "$T/etc/g4linux/revision")" = "$N" ]; then ok "with $APPS: by the image, in $(sed -n 's/^real[[:space:]]*//p' "$M/log.txt") here"
  else bad "with $APPS: it isn't by the image: $(sudo grep -h "^($NAME" "$T/var/log/g4-update.log" | tail -n 1)"; tail -n 5 "$M/log.txt"; fi
  said=$(run 'for f in applications/mimeinfo.cache icons/hicolor/icon-theme.cache mime/mime.cache; do echo "$f: $(grep -aic doom /usr/share/$f) $(grep -aic gnumeric /usr/share/$f)"; done; echo "libraries: $(ldconfig -p | grep -c "libSDL3\|libgoffice")"; echo "Applications: $(find /Applications | grep -i "doom\|gnumeric" | tr "\n" " ")"' 2>&1)
  if ! grep -q ': 0\|: [0-9]* 0$\|Applications: $' <<< "$said"; then ok "they're in the lists they share: $(tr '\n' ';' <<< "$said")"; else bad "one is missing: $said"; fi
  they_start "by the image" image
  shut; ANOTHER=--another-run
  if compare "$(layer apps):$LOWER" "$I/macs/apps-portage-$WHICH/changes:$LOWER" "$(layer apps)" "$I/macs/apps-portage-$WHICH/changes"; then ok "it's all as Portage leaves it, with them"; else bad "it isn't as Portage leaves it, with them"; fi; ANOTHER=""
  at "$TRIES" by-portage; mkdir "$M"; sudo cp -a "$I/macs/apps-portage-$WHICH/changes" "$M/changes"; mounted; they_start "by Portage" portage; away by-portage
  # Anything that isn't sure: Portage.
  unsure() {   # WHAT COMMAND: a change to one of them
    with; set=$(run "ls -d /var/db/pkg/games-fps/crispy-doom-[0-9]*"); eval "$2"
    # (What Portage would say is the same as above, but for the last: so it's asked only there.)
    not "$1" 3 "export G4_EMERGE='${3:---bad}'; $TOOL $APPLY"; away apps
  }
  unsure "one that uses a library which goes" 'zstd -dcq "$O/$NAME.list" | python3 -c "import json, sys; d = json.load(sys.stdin); d[\"libraries_go\"].append(\"libm.so.6\"); json.dump(d, sys.stdout)" | zstd -q | sudo tee "$T$LIST" > /dev/null'
  unsure "one that doesn't say what it uses" 'sudo rm "$T$set/NEEDED.ELF.2"'
  unsure "one that has a file which the image has too" 'printf "obj %s 0 0\n" "$(listed "d[\"files\"][0][\"path\"]")" | sudo tee -a "$T$set/CONTENTS" > /dev/null'
  unsure "Portage can't say" :
}
others() {
  local one program kept app
  one=$(listed '[p["old"] for p in d["packages"] if p["old"]][-1]'); kept=$(listed 'next(f["path"] for f in d["files"] if f.get("keep"))')
  program=$(listed 'next(f["path"] for f in d["files"] if f["path"].startswith("/usr/bin/") and "n" in f)')
  app=$(sed -n 's/^CPV: //p' "$INDEX" | grep -E '^(net-im/pidgin|sys-block/gparted)-' | head -n 1 | sed -E 's/-[0-9][^-]*(-r[0-9]+)?$//')
  mac more; extra "$app" 0.1; not "a package more that the release has too ($app)" 3 "$FITS"; away more
  mac less; sudo rm -r "${T:?}/var/db/pkg/${one:?}"; not "one less ($one)" 3 "$FITS"; away less
  mac less; sudo rm -r "${T:?}"/var/db/pkg/g4linux/calculator-[0-9]*; not "one less that the update doesn't touch" 3 "$FITS"; away less
  mac built; echo 1 | sudo tee "$T/var/db/pkg/$one/BUILD_TIME" > /dev/null; not "another build of $one" 3 "$FITS"; away built
  mac changed; echo | sudo tee -a "$T$program" > /dev/null; not "a changed program ($program)" 3 "$FITS"; away changed
  mac changed; echo | sudo tee -a "$T$kept" > /dev/null; not "a changed file that the update leaves as it is ($kept)" 3 "$FITS"; away changed
  mac behind; echo $((FROM - 1)) | sudo tee "$T/etc/g4linux/revision" > /dev/null; not "a Mac one update behind" 3 "$FITS"; away behind
  mac start; sudo sed -i /g4-update-image/d "$T/etc/init.d/g4-update-boot"; not "a start-up that doesn't know of images" 3 "$FITS"; away start
  mac start; sudo rm "${T:?}/etc/runlevels/boot/g4-update-boot"; not "a start-up where that service is switched off" 3 "$FITS"; away start
  mac busy; not "Portage at work" 3 "python3 -c 'import fcntl, os, subprocess, sys; f = os.open(\"/var/db/.pkg.portage_lockfile\", os.O_CREAT | os.O_RDWR); fcntl.lockf(f, fcntl.LOCK_EX); sys.exit(subprocess.run(sys.argv[1:]).returncode)' $TOOL $APPLY"; away busy
  mac damaged; printf 'xxxx' | sudo dd of="$T$DATA" bs=1 seek=100000 conv=notrunc status=none; not "a damaged image" 4 "$TOOL $APPLY"
  sudo truncate -s -10 "$T$DATA"; not "one that isn't whole" 4 "$TOOL $APPLY"; away damaged
}

# ---- Killed ----
ready() {
  local t
  [ -d "$(layer same)" ] && [ -s "$TRIES/took" ] || same; read -r TOOK COUNT < "$TRIES/took"
  mac bare; t=$(date +%s); run "BARE=1 $BREAK steps $APPLY" > /dev/null || { bad "it doesn't go in"; exit 1; }; shut; TOOK_BARE=$(($(date +%s) - t))
  mac fresh; shut; : > "$TRIES/result"; NEW=$(listed 'sum("n" in f for f in d["files"]) + sum(len(e["files"]) for e in d["entries"])')
}
some() { [ $(($1 % 4)) = 1 ] && echo whole || echo bare; }
# In what state a stopped one is: nothing, unpacking, steps, lists.
stage() {
  local h; h="$(layer "$(basename "$M")")/var/lib/g4linux/image"
  sudo test -d "$h" || { echo nothing; return; }
  sudo test -f "$h/journal" || { echo unpacking; return; }
  sudo python3 -c 'import json, sys; print(json.loads(open(sys.argv[1]).readline())["state"])' "$h/journal"
}
# end WHAT: the next start; then it's the old system or the new one, nothing between.
end() {
  local was name like=fresh
  was=$(stage); name=$(basename "$M")
  run "$FINISH" > "$M/finish" 2>&1 || { echo "FAIL $1, in \"$was\": it couldn't be finished ($?): $(cat "$M/finish")"; return; }
  [ "$(stage)" = nothing ] || { echo "FAIL $1, in \"$was\": something is left"; return; }
  [ "$(sudo cat "$T/etc/g4linux/revision")" = "$FROM" ] || like=$LIKE
  shut
  if as "$name" "$like" > "$M/compare" 2>&1; then echo "PASS $1, in \"$was\": it's the $([ "$like" = fresh ] && echo old || echo new) system$([ "$LIKE" = same ] || echo " (bare)")"; away "$name"
  else echo "FAIL $1, in \"$was\": neither the old nor the new system (compared as $like)"; cat "$M/compare"; fi
}
# In twos, each in a shell of its own, which says what came of it.
two() { while [ "$(jobs -rp | grep -cvx "${SERVER:-none}")" -ge 2 ]; do sleep 1; done; "$@" >> "$TRIES/result" 2>&1 & }
results() {
  local j; for j in $(jobs -rp); do [ "$j" = "$SERVER" ] || wait "$j"; done
  cat "$TRIES/result"; pass=$((pass + $(grep -c ^PASS "$TRIES/result"))); fail=$((fail + $(grep -c ^FAIL "$TRIES/result")))
}
kill_after() {   # NAME TENTHS WAY
  way "$3"; mac "$1"
  run "setsid env $WHOLE $APPLY > /dev/null 2>&1 & p=\$!; sleep $(($2 / 10)).$(($2 % 10)); kill -9 -- -\$p; wait" > /dev/null 2>&1
  end "killed after $(($2 / 10)).$(($2 % 10)) s"
}
kills() {
  local k t; ready
  for k in $(seq "${KILLS:-20}"); do t=$TOOK; [ "$(some "$k")" = whole ] || t=$TOOK_BARE; two kill_after "kill$k" $((RANDOM % (t * 10))) "$(some "$k")"; done; results
}
kill_unpacking() {   # NAME FILE: as that file is written
  local what="killed as it writes file $2 of $NEW"
  way bare; another "$1" fresh; ! run "$BREAK kill -$2 $APPLY" > /dev/null 2>&1 || what="(not killed: it was through before a file $2)"; end "$what"
}
kill_at() {   # NAME STEP STEP WAY: the second time while it finishes
  way "$4"
  another "$1" begun
  run "$BREAK kill $2 finish; $BREAK kill $3 finish" > /dev/null 2>&1
  end "killed at step $2 of $COUNT, and at $3 as it finished"
}
begun() { mac begun; run "$BREAK kill 1 $APPLY" > /dev/null 2>&1; [ "$(stage)" = steps ] || { bad "it wasn't stopped at its first step"; exit 1; }; shut; }
steps() {
  local k; ready; begun
  for k in 1 2 3 4; do two kill_unpacking "file$k" $((1 + RANDOM % NEW)); done
  for k in $(seq "${STEPS:-20}"); do two kill_at "step$k" "$((1 + RANDOM % COUNT)).$((k % 2 * 5))" "$((1 + RANDOM % COUNT)).$((k / 2 % 2 * 5))" "$(some "$k")"; done; results
}

# ---- The power goes ----
# The stand-in's changes are on a disk of their own (ext4), which stops without another byte written (EXT4_IOC_SHUTDOWN, its log not flushed):
# what the system hadn't put on it yet is lost, as when a battery is taken out. Then it's mounted again, as at the next start.
power_off() { sudo python3 -c 'import fcntl, os, struct, sys; fcntl.ioctl(os.open(sys.argv[1], os.O_RDONLY), 0x8004587d, struct.pack("I", 2))' "$M/disk"; }
power_cut() {   # NAME TENTHS STEP WAY: after so long, or if STEP isn't 0 at that one (below 0: as that new file is written)
  local flag="/dev/shm/u24-$WHICH-$1" p what="after $(($2 / 10)).$(($2 % 10)) s"
  way "$4"; sudo rm -f "/dev/shm/u24-$WHICH-${1:?}"
  if [ "$3" = 0 ]; then another "$1" fresh "$SIZE"; run "exec setsid env $WHOLE $APPLY" > /dev/null 2>&1 & p=$!; sleep "$(($2 / 10)).$(($2 % 10))"
  else what="at step $3 of $COUNT"; [ "$3" -gt 0 ] || what="as file ${3#-} of $NEW is written"; another "$1" fresh "$SIZE"; run "exec setsid env $BREAK wait $3 $flag $APPLY" > /dev/null 2>&1 & p=$!; while [ ! -e "$flag" ] && kill -0 "$p" 2>/dev/null; do sleep 0.2; done; fi
  power_off
  # (What ran on that Mac is gone with it.)
  for d in /proc/[0-9]*; do [ "$(sudo readlink "$d/root" 2>/dev/null)" != "$T" ] || sudo kill -9 "${d#/proc/}" 2>/dev/null; done; wait "$p" 2>/dev/null; sudo rm -f "/dev/shm/u24-$WHICH-${1:?}"
  # (The comparing beside this has a view of its own of what's mounted. As long as that lasts the dead disk would be mounted again, not the one on file.)
  shut; sudo umount "$M/disk" && while [ -n "$(sudo losetup -j "$M/disk.img")" ]; do sleep 0.5; done && sudo mount -o loop "$M/disk.img" "$M/disk" || { echo "FAIL the power went $what: the disk can't be mounted"; return; }
  mounted; end "the power went $what"
}
power() {
  local k t step; ready; SIZE=$(($(listed 'd["data"]["unpacked"] // 1000000') * 2 + 250))
  for k in $(seq "${POWER:-10}"); do t=$TOOK; [ "$(some "$k")" = whole ] || t=$TOOK_BARE; 
    step=0; [ $((k % 5)) != 0 ] && [ $((k % 5)) != 2 ] || step=$((1 + RANDOM % COUNT)); [ $((k % 5)) != 3 ] || step=-$((1 + RANDOM % NEW))
    two power_cut "power$k" $((RANDOM % (t * 10))) "$step" "$(some "$k")"
  done; results
}

# ---- A full disk ----
full() {
  local mb said rc
  ready; way bare; begun; mb=$(listed 'd["data"]["unpacked"] // 1000000')
  another full fresh $((mb + 90)); said=$(run "$TOOL $APPLY" 2>&1); rc=$?
  end "no room before it begins ($rc, \"$said\")" >> "$TRIES/result"; [ "$rc" = 4 ] || bad "no room: it ended with $rc"
  another full fresh $((mb / 2 + 40)); said=$(run "$BREAK noroom 0 $APPLY" 2>&1); rc=$?
  end "the disk is full as it unpacks ($rc, \"$said\")" >> "$TRIES/result"; [ "$rc" = 4 ] || bad "full as it unpacks: it ended with $rc"
  another full begun; run "$BREAK full $((COUNT / 3)) finish" > /dev/null 2>&1; rc=$?
  end "the disk is full at step $((COUNT / 3)), until the spare room is given back ($rc)" >> "$TRIES/result"
  another full begun $((mb * 2 + 150)); sudo dd if=/dev/zero of="$T/root/filler" bs=64k status=none 2>/dev/null
  said=$(run "$FINISH" 2>&1); rc=$?; sudo rm -f "${T:?}/root/filler"
  end "the last byte is taken as files change places ($rc, \"$said\"), then there's room again" >> "$TRIES/result"
  results
}

# ---- g4-update ----
update() {
  local at="$SERVED/releases/download/packages-$V-u$N" before said was
  server; [ -d "$at" ] && [ ! -L "$at" ] || { echo "no $at" >&2; exit 2; }
  cp "$O/$NAME.list" "$O/$NAME.list.sig" "$O/$NAME.data" "$at/"
  software() { run "export G4_UPDATE_BASE=$BASE $1; g4-update --yes" > "$M/said" 2>&1; }
  log() { sudo grep -c "$1" "$M/changes/var/log/emerge.log" 2>/dev/null || true; }
  mac update; before=$(log 'Started emerge')
  if software G4_UPDATE_IMAGE=1 && [ "$(log 'Started emerge')" = "$before" ] && [ "$(sudo cat "$T/etc/g4linux/revision")" = "$N" ]; then ok "g4-update by the image: $(tail -n 2 "$M/said" | tr '\n' ' ')"; else bad "g4-update by the image"; cat "$M/said"; fi
  said=$(run "FEATURES=binpkg-request-signature emerge --pretend --verbose --update --deep --newuse --with-bdeps=n --getbinpkgonly --binpkg-respect-user-patches=n --color=n @world; emerge --pretend --depclean --with-bdeps=n --color=n" 2>&1)
  if grep -q 'Total: 0 packages' <<< "$said" && grep -q 'Number to remove: *0' <<< "$said"; then ok "... and Portage finds nothing left to install or remove"; else bad "... and Portage would do more"; tail -n 25 <<< "$said"; fi
  shut; if compare "$(layer update):$LOWER" "$AFTER" "$(layer update)" "${AFTER%%:*}"; then ok "... and it's as by Portage"; else bad "... and it isn't as by Portage"; fi
  # One that was cut off as it unpacked: taken back, and then as ever.
  mac cut; run "$BREAK kill -50 $APPLY" > /dev/null 2>&1; [ "$(stage)" = unpacking ] || bad "it wasn't stopped as it unpacked"; software G4_UPDATE_IMAGE=1
  shut; if as cut update > "$M/compare" 2>&1; then ok "one that was cut off as it unpacked: $(tr '\n' ' ' < "$M/said")"; else bad "one that was cut off as it unpacked"; cat "$M/said" "$M/compare"; fi
  away cut
  # Where it can't be used, Portage is asked, and nothing is said. (Portage itself is one that only says so.)
  portage_instead() {   # WHAT SETTING
    printf '#!/bin/sh\necho "PORTAGE IS ASKED: $*"\n' | sudo tee "$T/usr/local/bin/emerge" > /dev/null; sudo chmod 755 "$T/usr/local/bin/emerge"
    software "$2"
    if grep -q 'PORTAGE IS ASKED: --update --deep' "$M/said" && ! grep -qiE 'image|sign|error|Downloading the update|Installing it' "$M/said"; then ok "$1: Portage, without a word; in the log: $(sudo grep -h "^($NAME" "$T/var/log/g4-update.log" | tail -n 1)"
    else bad "$1"; cat "$M/said"; fi
    away "$(basename "$M")"
  }
  mac plain; portage_instead "not asked for the image, and none is named" G4_NOTHING=1
  # update.json names it: then without a word from anyone. (What it names is put back at the end.)
  local json="$SERVED/releases/latest/download/update.json"; cp "$json" "$TRIES/update.json"; cp "$json.sig" "$TRIES/update.json.sig"
  named() { cp "$TRIES/update.json" "$json"; python3 "$ROOT/forge/update-meta.py" --images "$json" "$O/$NAME.list" && "$@" && GNUPGHOME="$WORK/release-gnupg" gpg --batch --yes --detach-sign --output "$json.sig" "$json"; }
  named :
  mac named; before=$(log 'Started emerge')
  if software G4_NOTHING=1 && [ "$(log 'Started emerge')" = "$before" ] && [ "$(sudo cat "$T/etc/g4linux/revision")" = "$N" ]; then ok "update.json names it: by the image"; else bad "update.json names it"; cat "$M/said"; fi
  shut; if as named update > "$M/compare" 2>&1; then ok "... and it's the same"; else bad "... and it isn't the same: $(cat "$M/compare")"; fi; away named
  mac never; portage_instead "it's named, but never is asked for" G4_UPDATE_IMAGE=0
  mac mine; owner; portage_instead "it's named, for a Mac with things of its own" G4_NOTHING=1
  mac another; echo $((FROM - 1)) | sudo tee "$T/etc/g4linux/revision" > /dev/null; portage_instead "it's named, for a Mac with another update" G4_NOTHING=1
  named sed -i -E 's/("image-[^"]*": ")[0-9a-f]{8}/\100000000/' "$json"; mac sum; portage_instead "another list than the one that's named" G4_NOTHING=1
  cp "$TRIES/update.json" "$json"; cp "$TRIES/update.json.sig" "$json.sig"
  mac changed; echo | sudo tee -a "$T$(listed 'next(f["path"] for f in d["files"] if f["path"].startswith("/usr/bin/") and "n" in f)')" > /dev/null; portage_instead "a changed program" G4_UPDATE_IMAGE=1
  mkdir -p "$SERVED/other"; cp "$O/$NAME.list" "$O/$NAME.data" "$SERVED/other/"; cp "$at/$(cd "$at" && ls ./*.sig 2>/dev/null | grep -v "$NAME" | head -n 1)" "$SERVED/other/$NAME.list.sig" 2>/dev/null || cp "$INDEX" "$SERVED/other/$NAME.list.sig"
  mac signature; portage_instead "another signature" "G4_UPDATE_IMAGE=http://127.0.0.1:$PORT/other"
  mac none; portage_instead "no image there" "G4_UPDATE_IMAGE=http://127.0.0.1:$PORT/nothing"
}

# ---- Killed under g4-update ----
# One whose g4-update-image is killed while g4-update waits for it, as when memory runs out.
killed() {
  local at="$SERVED/releases/download/packages-$V-u$N" said was
  [ -d "$(layer same)" ] || same; server; cp "$O/$NAME.list" "$O/$NAME.list.sig" "$O/$NAME.data" "$at/"
  software() { run "export G4_UPDATE_BASE=$BASE $1; g4-update --yes" > "$M/said" 2>&1; }
  # Once files change places never by Portage, before that Portage as ever.
  dies() { sudo mv "$T$TOOL" "$T$TOOL-itself"; printf '#!/bin/sh\n[ "$1" = apply ] || exec python3 -B /usr/libexec/g4linux/g4-update-image-itself "$@"\nexec python3 -B /root/image/update-image-break.py /usr/libexec/g4linux/g4-update-image-itself kill %s "$@"\n' "$1" | sudo tee "$T$TOOL" > /dev/null; sudo chmod 755 "$T$TOOL"; }
  no_portage() { printf '#!/bin/sh\necho "PORTAGE IS ASKED: $*"\n' | sudo tee "$T/usr/local/bin/emerge" > /dev/null; sudo chmod 755 "$T/usr/local/bin/emerge"; }
  mac killed; dies 200; no_portage; software G4_UPDATE_IMAGE=1; said=$?
  if [ "$said" != 0 ] && grep -q '^Software Update: restart the Mac to finish the update.$' "$M/said" && ! grep -q 'PORTAGE IS ASKED' "$M/said" && [ "$(stage)" = steps ]; then ok "killed as files change places: $(tail -n 1 "$M/said")"; else bad "killed as files change places ($said, $(stage))"; cat "$M/said"; fi
  # (Asked again before a restart: the same words, and nothing is begun or finished. The App Store waits too.)
  was=$(sudo md5sum "$T/var/lib/g4linux/image/journal"; sudo ls "$T/var/lib/g4linux/image/new"); software G4_UPDATE_IMAGE=1; said=$?
  if [ "$said" != 0 ] && [ "$(cat "$M/said")" = "Software Update: restart the Mac to finish the update." ] && [ "$was" = "$(sudo md5sum "$T/var/lib/g4linux/image/journal"; sudo ls "$T/var/lib/g4linux/image/new")" ]; then ok "... asked again: the same, and nothing else"; else bad "... asked again ($said, $(stage))"; cat "$M/said"; fi
  sudo cp "$ROOT/installer/g4" "$T/root/image/g4"; run "bash /root/image/g4 install net-im/pidgin; bash /root/image/g4 remove net-im/pidgin" > "$M/said" 2>&1
  if [ "$(grep -c 'restart the Mac first' "$M/said")" = 2 ] && ! grep -q 'PORTAGE IS ASKED' "$M/said"; then ok "... the App Store: $(head -n 1 "$M/said")"; else bad "... the App Store"; cat "$M/said"; fi
  sudo mv "$T$TOOL-itself" "$T$TOOL"; sudo rm "$T/usr/local/bin/emerge"; sudo cp "$ROOT/installer/g4-update-boot.initd" "$T/root/image/boot"; run ". /root/image/boot; start" > "$M/finish" 2>&1
  shut; if as killed same > "$M/compare" 2>&1; then ok "... and the next start finishes it"; else bad "... and the next start doesn't finish it: $(cat "$M/finish" "$M/compare")"; fi; away killed
  mac killed; dies -50; no_portage; software G4_UPDATE_IMAGE=1
  if grep -q 'PORTAGE IS ASKED: --update --deep' "$M/said" && [ "$(stage)" = nothing ]; then ok "killed as it unpacks: Portage, and nothing is left of it"; else bad "killed as it unpacks ($(stage))"; cat "$M/said"; fi; away killed
}

# ---- One that can't be finished ----
new_g4() { sudo cp "$ROOT/installer/g4" "$T/usr/bin/g4"; sudo chmod 755 "$T/usr/bin/g4"; }
cut_at() { run "$BREAK kill $1 $APPLY" > /dev/null 2>&1; [ "$(stage)" = steps ] || bad "it wasn't stopped as files change places"; }
# note WHAT: the note of what's still to be done, j, changed and written as the tool writes it
note() { sudo python3 -c 'import hashlib, json, os, sys
f = sys.argv[1]; j = json.loads(open(f).readline()); home = os.path.dirname(f); top = sys.argv[2]
exec(sys.argv[3]); t = json.dumps(j); open(f, "w").write(t + "\n" + hashlib.sha256(t.encode()).hexdigest() + "\n")' "$T/var/lib/g4linux/image/journal" "$T" "$1"; }
stuck() {
  local j=/var/lib/g4linux/image/journal said mb left
  [ -s "$TRIES/took" ] || same; read -r TOOK COUNT < "$TRIES/took"; server
  software() { run "export G4_UPDATE_BASE=$BASE $1; g4-update --yes" > "$M/said" 2>&1; }
  no_portage() { printf '#!/bin/sh\necho "PORTAGE IS ASKED: $*"\n' | sudo tee "$T/usr/local/bin/emerge" > /dev/null; sudo chmod 755 "$T/usr/local/bin/emerge"; }
  one_stuck() {   # WHAT COMMAND
    mac stuck; new_g4; cut_at $((COUNT - 35)); eval "$2"; no_portage
    run ". /etc/init.d/g4-update-boot; start" > "$M/start" 2>&1; said=$(stage)
    software G4_UPDATE_IMAGE=1; run "g4 install net-im/pidgin; g4 remove net-im/pidgin" > "$M/store" 2>&1
    left=$(grep -c 'PORTAGE IS ASKED: --oneshot .*=g4linux/' "$M/said")
    if [ "$said" = nothing ] && grep -q "can't be finished this way" "$M/start" && grep -q 'PORTAGE IS ASKED: --update --deep' "$M/said" && [ "$left" = 1 ] && [ "$(grep -c 'PORTAGE IS ASKED' "$M/store")" -ge 2 ] && ! grep -q 'restart the Mac' "$M/said" "$M/store"; then
      ok "$1: after the next start the update is Portage's ($(sudo grep -h "couldn't be finished" "$T/var/log/g4-update.log" | tail -n 1)), $(grep -o 'PORTAGE IS ASKED: --oneshot.*' "$M/said" | tr ' ' '\n' | grep -c '^=') of its packages once more, and the App Store is open"
    else bad "$1 (left: $said)"; cat "$M/start" "$M/said" "$M/store"; fi
    away stuck
  }
  one_stuck "what's still to be done is cut short" 'sudo truncate -s -100 "$T$j"'
  one_stuck "... is empty" 'sudo truncate -s 0 "$T$j"'
  one_stuck "... is something else" 'echo "{}" | sudo tee "$T$j" > /dev/null'
  one_stuck "... is a folder" 'sudo rm "$T$j"; sudo mkdir "$T$j"'
  one_stuck "... names a step nobody knows" 'note "j[\"steps\"].append([\"dance\"])"'
  one_stuck "a step can't be taken" 'note "p = \"/usr/share/g4linux/in-the-way\"; os.makedirs(top + p + \"/a\"); open(home + \"/new/x\", \"w\").close(); j[\"steps\"].insert(0, [\"ren\", \"x\", p])"'
  # A start that didn't do it (the service was switched off since): then g4-update does.
  mac stuck; cut_at $((COUNT / 2)); note 'j["start"] = "another"'; software G4_UPDATE_IMAGE=1
  shut; if grep -q 'The update that was cut off is finished' "$M/said" && grep -q 'is up to date' "$M/said" && as stuck same > "$M/compare" 2>&1; then ok "a start that didn't finish it: g4-update does"; else bad "a start that didn't finish it"; cat "$M/said" "$M/compare"; fi; away stuck
  # No room, at the start either: it says so, the App Store is open (something may go), and with room it's finished.
  mb=$(listed 'd["data"]["unpacked"] // 1000000'); mac begun; cut_at 1; shut
  # (/run is in memory, as on a Mac.)
  another stuck begun $((mb * 2 + 150)); new_g4; sudo mount -t tmpfs none "$T/run"; note 'j["start"] = "another"'; no_portage; sudo rm -f "$T/var/lib/g4linux/image/spare"; sudo dd if=/dev/zero of="$T/root/filler" bs=64k status=none 2>/dev/null
  run ". /etc/init.d/g4-update-boot; start" > "$TRIES/stuck-start" 2>&1; said=$(stage); run "g4 remove net-im/pidgin" > "$TRIES/stuck-store" 2>&1; run "export G4_UPDATE_BASE=$BASE; g4-update --yes" > "$TRIES/stuck-said" 2>&1
  if [ "$said" = steps ] && grep -q "isn't enough room on the disk to finish the update. Make some room" "$TRIES/stuck-said" && grep -q 'PORTAGE IS ASKED' "$TRIES/stuck-store" && ! grep -q 'PORTAGE IS ASKED' "$TRIES/stuck-said"; then ok "no room at the start either: $(tail -n 1 "$TRIES/stuck-said")"; else bad "no room at the start either ($said)"; cat "$TRIES/stuck-start" "$TRIES/stuck-said" "$TRIES/stuck-store"; fi
  sudo rm -f "${T:?}/root/filler" "$T/usr/local/bin/emerge"; software G4_NOTHING=1
  shut; if grep -q 'The update that was cut off is finished' "$M/said" && as stuck same > "$M/compare" 2>&1; then ok "... and with room it's finished"; else bad "... and with room"; cat "$M/said" "$M/compare"; fi; away stuck; away begun
}
# ... and one of its packages can't be installed once more: that holds nothing up. (Portage itself is one that only says so.)
stuck-again() {
  [ -s "$TRIES/took" ] || same; read -r TOOK COUNT < "$TRIES/took"; server
  mac stuck; cut_at $((COUNT - 35)); sudo truncate -s 0 "$T/var/lib/g4linux/image/journal"; run ". /etc/init.d/g4-update-boot; start" > "$M/start" 2>&1
  printf '#!/bin/sh\necho "PORTAGE IS ASKED: $*"\ncase "$*" in *--oneshot*) echo "no such package"; exit 1;; esac\n' | sudo tee "$T/usr/local/bin/emerge" > /dev/null; sudo chmod 755 "$T/usr/local/bin/emerge"
  if run "export G4_UPDATE_BASE=$BASE G4_UPDATE_IMAGE=1; g4-update --yes" > "$M/said" 2>&1 && grep -q 'PORTAGE IS ASKED: --oneshot --keep-going .*=g4linux/' "$M/said" && grep -q '^(Not all that was looked at once more' "$M/said" && ! sudo test -e "$T/var/lib/g4linux/image-packages" && [ "$(sudo cat "$T/etc/g4linux/revision")" = "$N" ]; then ok "a package of one that couldn't be finished can't be installed once more: the update ends as any"
  else bad "a package of one that couldn't be finished can't be installed once more"; cat "$M/start" "$M/said"; fi
  run "export G4_UPDATE_BASE=$BASE G4_UPDATE_IMAGE=1; g4-update --yes" > "$M/said" 2>&1; if grep -q 'is up to date' "$M/said" && ! grep -q 'PORTAGE IS ASKED' "$M/said"; then ok "... and asked again there's nothing to do"; else bad "... and asked again"; cat "$M/said"; fi; away stuck
}
stuck-portage() {
  [ -s "$TRIES/took" ] || same; read -r TOOK COUNT < "$TRIES/took"; server
  mac stuck; new_g4; cut_at $((COUNT - 35)); sudo truncate -s -100 "$T/var/lib/g4linux/image/journal"; run ". /etc/init.d/g4-update-boot; start" > "$M/start" 2>&1
  if run "export G4_UPDATE_BASE=$BASE; time g4-update --yes" > "$M/log.txt" 2>&1 && ! sudo test -e "$T/var/lib/g4linux/image-packages" && [ "$(sudo cat "$T/etc/g4linux/revision")" = "$N" ]; then ok "stuck as it had nearly finished, then by Portage: $(grep -c '^>>> Completed' "$M/log.txt") packages, $(sed -n 's/^real[[:space:]]*//p' "$M/log.txt") here"; else bad "stuck, then by Portage"; tail -n 12 "$M/log.txt"; fi
  shut; as_each stuck
}
# How far a Mac is that was cut off: what's in its place already, what isn't, and which packages have files of both. halves where: at which step most have both.
halves() { sudo python3 -c 'import json, os, sys
top = sys.argv[1]; home = top + "/var/lib/g4linux/image"; steps = json.loads(open(home + "/journal").readline())["steps"]; at = {s[2]: n for n, s in enumerate(steps, 1) if s[0] == "ren"}
of = {}
for d in sorted(os.listdir(home + "/new")):
    if os.path.isfile(f := f"{home}/new/{d}/CONTENTS"):
        of[open(f"{home}/new/{d}/PF").read().strip()] = {l.split(" ", 1)[1].rsplit(" ", 2)[0] for l in open(f, errors="surrogateescape") if l.startswith("obj ")} & at.keys()
if sys.argv[2:]:
    turns = [sorted(at[p] for p in its) for its in of.values() if its]
    print(max(at.values(), key=lambda n: (sum(t[0] < n <= t[-1] for t in turns), -abs(n - sorted(at.values())[len(at) // 2]))))
else:
    waits = {p for p, n in at.items() if os.path.lexists(f"{home}/new/{steps[n - 1][1]}")}; both = [k for k, its in of.items() if its & waits and its - waits]
    print(len(at) - len(waits), len(waits), len(both), *both)' "$T" "$@"; }
# What an image and its journal are called, wherever that may be on this Mac.
of_image() { (cd "$(layer "$(basename "$M")")" && sudo find . ! -type c \( -name '*.g4-new*' -o -path './var/lib/g4linux/image*' -o -path './var/cache/g4linux/update/image*' -o -path './run/g4linux/update-progress*' -o -name '.pkg.portage_lockfile' \) -prune -print | sort | tr '\n' ' '); }
stuck-middle() {
  local d=/var/cache/g4linux/update/image there waits both names left after; server
  mac middle; new_g4; cut_at 1; run "$BREAK kill $(halves where) finish" > /dev/null 2>&1; read -r there waits both names <<< "$(halves)"
  if [ "${there:-0}" -gt 0 ] && [ "${waits:-0}" -gt 0 ] && [ "${both:-0}" -gt 0 ]; then ok "cut off with $there new files in their places and $waits not yet, $both package(s) with some of each: $names"; else bad "cut off, but not in the middle: ${there:-?} in, ${waits:-?} not, ${both:-?} packages with both"; fi
  # (g4-update had fetched it to there.)
  sudo mkdir -p "$T$d"; sudo cp "$O/$NAME.list" "$O/$NAME.data" "$T$d/"
  note 'j["format"] += 90; del j["state"]'; run ". /etc/init.d/g4-update-boot; start" > "$M/start" 2>&1; left=$(of_image)
  if grep -q "can't be finished this way" "$M/start" && sudo grep -q 'is written another way (9' "$T/var/log/g4-update.log" && [ "$left" = "./var/lib/g4linux/image-packages " ]; then ok "a number that isn't known: the start leaves it to Portage, and only the list of its packages is left"; else bad "a number that isn't known: $left"; cat "$M/start"; fi
  run "export G4_UPDATE_BASE=$BASE; time g4-update --yes" > "$M/log.txt" 2>&1; after=$?; left=$(of_image)
  if [ "$after" = 0 ] && [ "$(sudo cat "$T/etc/g4linux/revision")" = "$N" ]; then ok "... which does it: $(grep -c '^>>> Completed' "$M/log.txt") packages, $(sed -n 's/^real[[:space:]]*//p' "$M/log.txt") here"; else bad "... by Portage: $after"; tail -n 12 "$M/log.txt"; fi
  if [ -z "$left" ]; then ok "... and nothing of the image is left"; else bad "... left of the image: $left"; fi
  # (It ends with 1 if there's nothing to do.)
  left=$(run "export G4_UPDATE_BASE=$BASE; g4-update --check" 2>&1); if [[ $left == *"is up to date"* ]]; then ok "... and the Mac is up to date"; else bad "... and the Mac isn't up to date"; fi
  shut; as_each middle
}
# ---- The App Store ----
store() {
  local was
  server; away store; mkdir "$M"; sudo cp -a "$BY_PORTAGE" "$M/changes"; mounted; tools; new_g4
  was=$(run "ls -d /var/db/pkg/*/*; cat /var/lib/portage/world")
  if run "g4 install --watched net-im/pidgin < /dev/null" > "$M/install.txt" 2>&1 && run "ls -d /var/db/pkg/net-im/pidgin-*; test -x /usr/bin/pidgin; grep -x net-im/pidgin /var/lib/portage/world" > /dev/null 2>&1; then ok "g4 install: $(grep -c '^>>> Completed' "$M/install.txt") packages"; else bad "g4 install"; tail -n 8 "$M/install.txt"; fi
  if run "g4 remove --watched net-im/pidgin < /dev/null" > "$M/remove.txt" 2>&1 && ! run "test -e /usr/bin/pidgin" && ! run "ls -d /var/db/pkg/net-im/pidgin-*" > /dev/null 2>&1; then ok "g4 remove: $(run "ls -d /var/db/pkg/*/*; cat /var/lib/portage/world" | diff <(echo "$was") - | grep -c '^>') of what came with it stay for the next clean-up"; else bad "g4 remove"; tail -n 8 "$M/remove.txt"; fi
  away store
}

# ---- A whole Mac: the power goes, and it's started again ----
# emulated TURN KERNEL ARGUMENTS WORDS: until its serial line says WORDS (or it's off, or 40 minutes have passed). Its process is $Q, its disk $DISK, a qcow2.
emulated() {
  : > "$M/serial-$1"
  qemu-system-ppc -M mac99,via=pmu -cpu 7447a -m 1024 -g 1024x768x32 -nic none -display none -no-reboot -kernel "$2" -append "root=/dev/sda rootfstype=ext4 console=tty0 console=ttyS0 $3" \
    -drive "file=$DISK,format=qcow2,if=ide,index=0" -serial "file:$M/serial-$1" -monitor "unix:$M/monitor-$1,server,nowait" > "$M/qemu-$1" 2>&1 & Q=$!
  says "$1" "$4"
}
says() { local i; for i in $(seq 12000); do ! grep -aq "$2" "$M/serial-$1" || return 0; kill -0 "$Q" 2>/dev/null || return 1; sleep 0.2; done; return 1; }
tells() { local t="$1"; shift; printf '%s\n' "$@" | socat -t 5 - "unix-connect:$M/monitor-$t"; }   # TURN WORDS...
off() { local i; for i in $(seq 300); do kill -0 "$Q" 2>/dev/null || break; sleep 1; done; ! kill -9 "$Q" 2>/dev/null || echo "(it had to be switched off)"; wait "$Q" 2>/dev/null; }
# $DISK as a device, for a command: with_disk COMMAND...
with_disk() {
  local d="" rc; sudo modprobe nbd || return
  for d in /dev/nbd{0..9}; do [ "$(cat "/sys/block/${d#/dev/}/size")" = 0 ] && sudo qemu-nbd --read-only --connect="$d" --format=qcow2 "$DISK" 2>/dev/null && break; d=; done; [ -n "$d" ] || { echo "no /dev/nbd is free" >&2; return 1; }
  # (It's there a moment before it can be read.)
  for rc in {1..100}; do [ "$(cat "/sys/block/${d#/dev/}/size")" != 0 ] && sudo dd if="$d" of=/dev/null bs=4k count=1 iflag=direct status=none 2>/dev/null && break; sleep 0.1; done
  sudo udevadm settle; "$@" "$d"; rc=$?; sudo qemu-nbd --disconnect "$d" > /dev/null; return "$rc"
}
# What GRUB would start by itself, as it reads the disk (not looking into ext4's journal): "NAME", and the kernel itself in FILE.
by_grub() { with_disk reads_menu "$1"; }   # FILE
reads_menu() {
  local k; : > "$M/grub-said"; k=$(sudo grub-fstest "$2" cat /boot/grub/grub.cfg 2>> "$M/grub-said" | sed -n 's|^[[:blank:]]*linux[[:blank:]]*\(/boot/vmlinux-[^[:blank:]]*\).*|\1|p' | head -n 1)
  [ -n "$k" ] && sudo grub-fstest "$2" cat "$k" > "$1" 2>> "$M/grub-said" && [ -s "$1" ] && echo "${k#/boot/vmlinux-}"
}
as_portage() {   # DEVICE: its files are as by Portage, and the older kernel is gone
  local rc; mkdir -p "$M/none" "$M/mnt"; sudo mount -o ro "$1" "$M/mnt" || return 2
  compare "$M/mnt:$M/none" "$AFTER" "${AFTER%%:*}" && ! sudo test -e "$M/mnt/boot/vmlinux-$GOING"; rc=$?; sudo umount "$M/mnt"; return "$rc"
}
gone_at() {   # WHERE: restart's, for the copy it has just made. GRUB's kernel is in $M/kernel-grub afterwards.
  local k said
  DISK="$M/cut-$1.qcow2"; echo "the power goes at: $1$([ "$1" != step ] || echo " $step of $COUNT") ($(du -h "$DISK" | cut -f 1) written)"
  k=$(by_grub "$M/kernel-grub")
  if { [ "$k" = "$GOING" ] && cmp -s "$M/kernel-grub" <(cat "$old"; echo later); } || { [ "$k" = "$new" ] && cmp -s "$M/kernel-grub" "$M/kernel-new"; }; then ok "GRUB finds a menu that starts $k, which is whole"
  else bad "GRUB doesn't start $GOING or $new, but ${k:-nothing}, or it isn't whole"; cat "$M/grub-said"; cp "$DISK" "$M/../kept-$1-$SEED.qcow2"; return; fi
  emulated 2 "$M/kernel-grub" 2 "^TURN 2"; off; said=$(tr -d '\r' < "$M/serial-2" | grep -a 'cut off\|^TURN 2\|^('); echo "$said"
  if grep -q "^TURN 2: .*, update $N, nothing cut off, g4-update-boot has run," <<< "$said"; then ok "... with it the Mac starts, and finishes the update"; else bad "... with it the Mac starts, and then: $said"; tail -n 20 "$M/serial-2"; return; fi
  if with_disk as_portage; then ok "... all is as by Portage, and $GOING is gone"; else bad "... and it isn't as by Portage, or $GOING is still there"; fi
  k=$(by_grub "$M/kernel-grub"); if [ "$k" = "$new" ] && cmp -s "$M/kernel-grub" "$M/kernel-new"; then ok "... GRUB starts $k now"; else bad "... GRUB starts ${k:-nothing}, not $new"; fi
}
restart() {
  local step old cuts first said p new e
  GOING=7.3.9-g4linux-r20
  [ -s "$TRIES/took" ] || same; read -r TOOK COUNT < "$TRIES/took"; step=$((COUNT / 10 + RANDOM % (COUNT * 8 / 10)))
  # (Its disk takes 3 GB, and a copy of what's new on it 1 or 2 more: beside the kept Macs, if there's no better place.)
  at "${DISKS:-$I/macs}" "restart-$WHICH"; shut; sudo rm -rf --one-file-system "${M:?}"; mounted; tools; old="$M/kernel-old"; cp "$T/boot/vmlinux-$RUNNING" "$old"
  new=$(listed 'd["kernel"]["name"]'); cp "$I/macs/portage-$WHICH/changes/boot/vmlinux-$new" "$M/kernel-new"
  printf '/dev/sda\t/\text4\tnoatime\t0 1\n' | sudo tee "$T/etc/fstab" > /dev/null
  # A kernel that came with an update after the one that runs, and wasn't started yet: GRUB starts it by itself, and this update takes it away.
  e="$T/var/db/pkg/sys-kernel/g4linux-kernel"; [ "$FLAVOUR" = up ] || { e+=-smp; GOING=7.3.9-g4linux-smp-r20; }
  sudo mkdir -p "$T/boot/grub"                     # (g4-install makes it, for GRUB)
  for k in vmlinux System.map config; do sudo cp -p "$T/boot/$k-$RUNNING" "$T/boot/$k-$GOING"; done; echo later | sudo tee -a "$T/boot/vmlinux-$GOING" > /dev/null
  sudo cp -a "$e-${RUNNING%%-*}-r${RUNNING##*-r}" "$e-7.3.9-r20"; e="$e-7.3.9-r20"; echo 7.3.9-r20 | sudo tee "$e/SLOT" > /dev/null; sudo rm -f "$e/metadata"
  sudo sed -i -n "s|$RUNNING|$GOING|g; \\|/usr/lib/modules/|!p" "$e/CONTENTS"
  # What the Mac does by itself: the first time the update, the second time it only says how things are, the third time it stays on for the picture.
  sudo tee "$T/etc/local.d/image.start" > /dev/null <<EOF
#!/bin/bash
turn=\$(cat /root/image/turn 2>/dev/null || echo 1); echo \$((turn + 1)) > /root/image/turn; sync; exec > /dev/ttyS0 2>&1
echo "TURN \$turn: \$(uname -r), update \$(cat /etc/g4linux/revision), \$(ls -d /var/lib/g4linux/image* 2>/dev/null || echo nothing cut off), \$([ -e /run/openrc/started/g4-update-boot ] && echo g4-update-boot has run), \$(cut -d. -f1 /proc/uptime) s after the start"
case \$turn in
1) said=\$(grub-mkconfig -o /boot/grub/grub.cfg 2>&1); echo "TURN 1 MENU \$(grep -c vmlinux /boot/grub/grub.cfg)"; grep -q "vmlinux-$GOING " /boot/grub/grub.cfg || { echo "TURN 1 ENDED, no menu: \$said"; exit; }
   sync; fsfreeze -f / && fsfreeze -u /
   python3 -B /root/image/update-image-break.py $TOOL tell $step $APPLY; echo "TURN 1 ENDED WITH \$?" ;;
2) poweroff ;;
3) # (What the service costs where there's nothing to finish: its two lines about updates 1,000 times, and all of it once.)
   eval "ask() { \$(sed -n '/^\t\[ ! -[de] /p' /etc/init.d/g4-update-boot)
}"; . /etc/init.d/g4-update-boot; TIMEFORMAT="TURN 3 COST %R s: \$(declare -f ask | grep -c g4linux) lines 1,000 times"; time (for i in {1..1000}; do ask; done); TIMEFORMAT="TURN 3 COST %R s: all of g4-update-boot once"; time (start)
   # (What the image asks for so that GRUB sees all there is. Where it isn't known the tool goes on without a word, so here it's asked by itself.)
   python3 -c 'import fcntl, struct; print("TURN 3 CHECKPOINT", fcntl.ioctl(open("/etc/fstab"), 0x8004662B, struct.pack("I", 0)))'; echo "TURN 3 IS THROUGH" ;;
esac
EOF
  sudo chmod 755 "$T/etc/local.d/image.start"; chroot_umount "$T"
  # (Copied by cp: mke2fs -d would leave out the fractions of a second. What a start writes goes beside it.)
  mkdir -p "$M/mnt"; truncate -s 5G "$M/disk.img"
  mke2fs -q -F -t ext4 -m 0 -N 600000 "$M/disk.img" && sudo mount -o loop "$M/disk.img" "$M/mnt" && sudo cp -a "$T/." "$M/mnt/" && sudo umount "$M/mnt" || { bad "restart: no disk"; return; }
  shut; DISK="$M/turn-1.qcow2"; qemu-img create -q -f qcow2 -b "$M/disk.img" -F raw "$DISK"
  # The first start, which installs it. At four moments, and at once, the Mac stands still, and its disk is copied as it is: so the power went there. The
  # copy is started and looked at while the first one stands (one at a time, for the room they take), and then that one goes on to the next moment.
  emulated 1 "$old" 2 "^TURN 1 CUT\|^TURN 1 ENDED"; cuts=
  for p in ${WHERE:-step menu kernels lists}; do
    says 1 "^TURN 1 CUT $p\|^TURN 1 ENDED"; grep -aq "^TURN 1 CUT $p" "$M/serial-1" || { bad "restart: it didn't come to: $p"; tail -n 20 "$M/serial-1"; break; }
    # (QEMU writes all it has of the disk to that file as it stops.)
    tells 1 stop "info status" | grep "VM status: paused" > /dev/null && cp "$M/turn-1.qcow2" "$M/cut-$p.qcow2" || { bad "restart: the Mac doesn't stand still at: $p"; break; }
    first=$Q; rm -f ${cuts:+"$M/cut-${cuts##* }.qcow2"}; cuts+=" $p"; gone_at "$p"; Q=$first; tells 1 cont > /dev/null
  done
  says 1 "^TURN 1 ENDED"; kill -9 "$Q"; wait "$Q" 2>/dev/null; tr -d '\r' < "$M/serial-1" | grep -a '^TURN 1\|^('; rm -f "$M/turn-1.qcow2"
  [ -n "$cuts" ] || return
  emulated 3 "$M/kernel-grub" "" "^TURN 3 IS THROUGH"; grep -a '^TURN 3 C' "$M/serial-3" | tr -d '\r'
  if grep -aq "^TURN 3 CHECKPOINT b" "$M/serial-3"; then ok "... its kernel writes all there is to where GRUB sees it, when it's asked"; else bad "... its kernel doesn't know how to write all there is to where GRUB sees it"; fi; said=$(tr -d '\r' < "$M/serial-3" | grep -a '^TURN 3:'); sleep 90
  tells 3 "screendump $M/screen.ppm" > /dev/null; sleep 5; convert "$M/screen.ppm" "$I/restart-$WHICH.png"; tells 3 quit > /dev/null; off
  if grep -q "^TURN 3: .*, update $N, nothing cut off" <<< "$said" && ! grep -q " $RUNNING," <<< "$said"; then ok "... and starts with the new kernel: $said"; else bad "... and doesn't start with the new kernel: $said"; tail -n 20 "$M/serial-3"; fi
  rm -f "$DISK" "$M/disk.img"
}

# ---- By Portage, with what each package has done after it put off to the end ----
once_mac() { mac "$1"; once_tools; }   # NAME: with this tree's bashrc, which also notes each pass
once_tools() {
  server
  sudo cp "$ROOT/installer/g4-after-packages" "$T/usr/libexec/g4linux/"; sudo cp "$ROOT/installer/g4-update-boot.initd" "$T/root/image/boot"
  sed 's|^g4_after_packages() {|& echo "$(date +%s) begins" >> /var/log/passes;|; s|g4-applications-sync"; true; }$|g4-applications-sync"; echo "$(date +%s) ends" >> /var/log/passes; }|' "$ROOT/branding/system/portage-bashrc" | sudo tee "$T/etc/portage/bashrc" > /dev/null
  sudo rm -f "$T/var/log/passes"
}
passes() { sudo cat "$M/changes/var/log/passes" 2>/dev/null | grep -c begins; }
took() { awk '/^(real|user|sys)\t/ { split($2, a, /[ms]/); t[$1] = a[1] * 60 + a[2] } END { printf "%d s, %d s of them at work", t["real"], t["user"] + t["sys"] }' "$1"; }
as_each() {   # NAME: as Portage leaves it with a pass after each package
  ANOTHER=--another-run
  if compare "$(layer "$1"):$LOWER" "$BY_PORTAGE:$LOWER" "$(layer "$1")" "$BY_PORTAGE"; then ok "... and every file is as with a pass after each"; else bad "... and something is another way than with a pass after each"; fi; ANOTHER=""
}
once() {
  local rc n; portage; once_mac once
  run "export G4_UPDATE_BASE=$BASE; time g4-update --yes" > "$M/log.txt" 2>&1; rc=$?; n=$(passes)
  if [ "$rc" = 0 ] && [ "$n" = 1 ] && ! sudo test -e "$T/var/lib/g4linux/after-packages"; then ok "once: 1 pass, which took $(sudo awk '{ t[NR] = $1 } END { print t[2] - t[1] }' "$T/var/log/passes") s. The update: $(took "$M/log.txt") here. After each: $(took "$I/macs/portage-$WHICH/log.txt")"
  else bad "once: it ended with $rc, $n passes"; tail -n 5 "$M/log.txt"; fi
  shut; as_each once
}
# What the pass makes, by its contents.
made() { (cd "$T" && sudo find Applications usr/share/glib-2.0/schemas/gschemas.compiled usr/share/themes/G4/gtk-3.0/base.css.ready var/lib/g4linux/applications.list -type f -exec md5sum {} + | sort -k 2); }
# This Mac's update by Portage, cut off at a random moment, then a start, then g4-update once more.
cut_off() {
  local at n d a p
  at=$((2 + RANDOM % ($(grep -c '^>>> Completed' "$I/macs/portage-$WHICH/log.txt") - 3)))
  run "export G4_UPDATE_BASE=$BASE; exec setsid g4-update --yes" > "$M/log.txt" 2>&1 & p=$!
  while kill -0 "$p" 2>/dev/null && [ "$(grep -c '^>>> Completed' "$M/log.txt")" -lt "$at" ]; do sleep 1; done; sleep $((RANDOM % 25))
  nobody_left; wait "$p" 2>/dev/null
  n=$(grep -c '^>>> Completed' "$M/log.txt"); sudo test -e "$T/var/lib/g4linux/after-packages" && [ "$(passes)" = 0 ] || bad "cut off after $n packages: it isn't noted that something is left to do ($(passes) passes)"
  run ". /root/image/boot; start" > "$M/boot" 2>&1; a=$(made); d=$(passes)
  sudo rm -f "$T"/var/lib/g4linux/{applications,schemas,theme}.same; run ". /etc/portage/bashrc; ROOT=/; post_pkg_postinst"
  if [ "$d" = 1 ] && ! sudo test -e "$T/var/lib/g4linux/after-packages" && [ "$a" = "$(made)" ]; then ok "cut off after $n packages: the next start does it, and nothing is missing"; else bad "cut off after $n packages: $d passes at the next start"; diff <(echo "$a") <(made); fi
  if run "export G4_UPDATE_BASE=$BASE; g4-update --yes" > "$M/log2.txt" 2>&1; then ok "... the next g4-update goes through"; else bad "... the next g4-update"; tail -n 5 "$M/log2.txt"; fi
}
once-cut() {
  local k
  portage; for k in $(seq "${CUTS:-1}"); do once_mac cut; cut_off; shut; as_each cut; done
}

{ # (Read whole before it begins: this file may change while it runs.)
[ "$#" -gt 0 ] || set -- portage make same left-out owned others kills steps power full update killed stuck stuck-again store
for p in "$@"; do
  case "$p" in portage|apps-portage|apps|make|same|left-out|other-disc|owned|others|kills|steps|power|full|update|killed|stuck|stuck-again|stuck-portage|stuck-middle|store|restart|once|once-cut) [[ $p = *portage ]] || [ -n "${LOCKED:-}" ] || { exec 8> "$TRIES/lock"; flock -n 8 || { echo "it's running already" >&2; exit 2; }; LOCKED=1; }; echo "---- $p"; "$p" ;; *) echo "no part is called $p" >&2; exit 2 ;; esac
done
echo "$pass passed, $fail failed"; [ "$fail" = 0 ]; exit $?
}
