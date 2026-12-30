#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# An update as one image (forge/update-image.py, installer/g4-update-image), against the same update by Portage.
#
# The stand-ins are Macs that update-from-disc.sh kept (KEEP=): nothing of theirs is changed. One is updated by Portage, once
# (it stays, for the next run); the image is made from the two; and then others are updated by it. The parts, and when they pass:
#   portage, portage-owner   the update by Portage, unless it's there from before: on a Mac as it was, and on one as its owner may have
#            changed it (an hour or more each; they may run beside the others)
#   make     the image is made
#   same     every file, link, folder, owner, mode, time and database entry is then as Portage leaves it, but for what
#            update-image-compare.py names
#   owned    the same for a Mac with a package more that the release doesn't have, and settings its owner changed or took away
#   others   a Mac that isn't in that state is refused, with nothing changed: a package more that the release has too, one less, another build,
#            a changed program, an update behind, Portage at work, a damaged image
#   kills    killed at KILLS (20) random moments and started again: it's the old system to the last file, or the new one
#   steps    the same at 4 random files as they're written, and at STEPS (20) random steps while the files change places, or halfway through
#            one, and once more while it finishes
#   power    the power goes at POWER (10) random moments or steps, with what wasn't on the disk yet lost: the same
#   full     a full disk before it, during the unpacking, and while files change places
#   update   g4-update itself, from a web server here, with G4_UPDATE_IMAGE=1; and where the image can't be used, Portage without a word
# In the forge VM: [FLAVOUR=smp] [STATE=u21-smp] [SYS=system] scripts/tests/update-image.sh RELEASE REVISION FROM [PART...]
#   STATES=DIR: where the kept Macs are, if not with update-from-disc.sh's. SYS: the disc's system that STATE was kept over. AFTER=LAYER:LAYER...: another Mac that Portage updated. SEED=N: the same random moments.
set -uo pipefail
if [ -z "${OWN_VIEW:-}" ]; then
  exec sudo unshare --mount --propagation slave sudo -u "$(id -un)" env HOME="$HOME" PATH="$PATH" OWN_VIEW=1 STATES="${STATES:-}" STATE="${STATE:-}" SYS="${SYS:-}" FLAVOUR="${FLAVOUR:-}" \
    AFTER="${AFTER:-}" KILLS="${KILLS:-}" STEPS="${STEPS:-}" POWER="${POWER:-}" SEED="${SEED:-}" PORT="${PORT:-}" LEVEL="${LEVEL:-}" G4_RELEASES="${G4_RELEASES:-}" nice -n 15 bash "${BASH_SOURCE[0]}" "$@"
fi
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
V="${1:?the release, such as 2027}" N="${2:?the number of the update}" FROM="${3:?the update before}"; shift 3
FLAVOUR="${FLAVOUR:-up}" SYS="${SYS:-system}" PORT="${PORT:-$((18199 + N))}"; STATE="${STATE:-u$FROM-$FLAVOUR}"
RELEASES="${G4_RELEASES:-$ROOT/out/release}"
D="$WORK/update-from-disc"; STATES="${STATES:-$D/states}"; I="$WORK/u24-image"; LOWER="$STATES/$STATE:$D/$SYS"; NAME="image-$V-u$N-from-u$FROM-$FLAVOUR"
WHICH="u$N-$FLAVOUR"
BY_PORTAGE="$I/macs/portage-$WHICH/changes"; AFTER="${AFTER:-$BY_PORTAGE:$LOWER}"
[ -d "$STATES/$STATE/var/db/pkg" ] || { echo "no Mac is kept as $STATE" >&2; exit 2; }
INDEX="$RELEASES/$V-u$N/packages/Packages"; [ -f "$INDEX" ] || { echo "no $INDEX" >&2; exit 2; }
O="$I/images"; TRIES="$I/tries-$WHICH"; SERVED="$I/server-u$N"; mkdir -p "$O" "$TRIES" "$I/macs"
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
shut() { chroot_umount "$T"; ! mountpoint -q "$T" || sudo umount "$T"; }
away() {
  at "$TRIES" "${1:?}"; [ -d "$M" ] || return 0
  shut; ! mountpoint -q "$M/disk" || sudo umount "$M/disk"
  ! grep -q " $M/" /proc/self/mounts || { echo "$M is still in use" >&2; exit 2; }
  sudo rm -rf --one-file-system "${TRIES:?}/${1:?}"
}
# mac NAME: a new one. (It has this tree's g4-update, and has named its kernel, as g4-update does first.)
mac() {
  away "$1"; mounted
  sudo cp "$ROOT"/installer/{g4-update-image,g4-update-needs} "$T/usr/libexec/g4linux/"; sudo chmod 755 "$T"/usr/libexec/g4linux/g4-update-{image,needs}
  sudo cp "$ROOT/installer/g4-update" "$T/usr/bin/g4-update"; sudo chmod 755 "$T/usr/bin/g4-update"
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
}
RUNNING=$(ls -d "$STATES/$STATE"/boot/vmlinux-* "$D/$SYS"/boot/vmlinux-* 2>/dev/null | sed 's|.*/vmlinux-||' | sort -V | if [ "$FLAVOUR" = smp ]; then grep smp; else grep -v smp; fi | tail -n 1)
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
portage() { portage_on "portage-$WHICH" :; }
portage-owner() { portage_on "portage-owner-$WHICH" owner; }
portage_on() {   # NAME PREPARE
  at "$I/macs" "$1"
  [ ! -f "$M/done" ] || { echo "($1 is there from before)"; return 0; }
  [ ! -d "$M" ] || { echo "$M was begun and isn't done" >&2; exit 2; }
  server; mounted; "$2"
  if run "export G4_UPDATE_BASE=$BASE; time g4-update --yes" > "$M/log.txt" 2>&1; then ok "$1: the update by Portage, in $(sed -n 's/^real[[:space:]]*//p' "$M/log.txt") here"; touch "$M/done"
  else bad "$1: the update by Portage"; tail -n 5 "$M/log.txt"; fi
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
owned() {
  portage-owner
  mac owned; owner
  if run "$TOOL $APPLY"; then ok "a package more that the release doesn't have, and settings of one's own: the image is in place"; else bad "a package more, and settings of one's own: it isn't in place"; fi
  shut; ANOTHER=--another-run
  if compare "$(layer owned):$LOWER" "$I/macs/portage-owner-$WHICH/changes:$LOWER" "$(layer owned)" "$I/macs/portage-owner-$WHICH/changes"; then ok "it's all as Portage leaves it, with that"
  else bad "it isn't as Portage leaves it, with that"; fi; ANOTHER=""
  sudo find "$(layer owned)/etc" -name '._cfg*' -printf '   (/etc/%P)\n'
}

# ---- Macs it isn't for ----
not() {   # WHAT CODE COMMAND: it says no and why, and leaves no trace
  local what="$1" code="$2" said rc; shift 2
  said=$(run "$*" 2>&1); rc=$?
  if [ "$rc" = "$code" ] && ! sudo test -e "$M/changes/var/lib/g4linux/image"; then ok "$what: \"$said\""; else bad "$what: $rc, \"$said\""; fi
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
  sudo python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["state"])' "$h/journal"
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
  way bare; another "$1" fresh; run "$BREAK kill -$2 $APPLY" > /dev/null 2>&1; end "killed as it writes file $2 of $NEW"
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
  local at="$SERVED/releases/download/packages-$V-u$N" before said
  server; [ -d "$at" ] && [ ! -L "$at" ] || { echo "no $at" >&2; exit 2; }
  cp "$O/$NAME.list" "$O/$NAME.list.sig" "$O/$NAME.data" "$at/"
  software() { run "export G4_UPDATE_BASE=$BASE $1; g4-update --yes" > "$M/said" 2>&1; }
  log() { sudo grep -c "$1" "$M/changes/var/log/emerge.log" 2>/dev/null || true; }
  mac update; before=$(log 'Started emerge')
  if software G4_UPDATE_IMAGE=1 && [ "$(log 'Started emerge')" = "$before" ] && [ "$(sudo cat "$T/etc/g4linux/revision")" = "$N" ]; then ok "g4-update by the image: $(tail -n 2 "$M/said" | tr '\n' ' ')"; else bad "g4-update by the image"; cat "$M/said"; fi
  said=$(run "FEATURES=binpkg-request-signature emerge --pretend --verbose --update --deep --newuse --with-bdeps=n --getbinpkgonly --binpkg-respect-user-patches=n --color=n @world; emerge --pretend --depclean --with-bdeps=n --color=n" 2>&1)
  if grep -q 'Total: 0 packages' <<< "$said" && grep -q 'Number to remove: *0' <<< "$said"; then ok "... and Portage finds nothing left to install or remove"; else bad "... and Portage would do more"; tail -n 25 <<< "$said"; fi
  shut; if compare "$(layer update):$LOWER" "$AFTER" "$(layer update)" "${AFTER%%:*}"; then ok "... and it's as by Portage"; else bad "... and it isn't as by Portage"; fi
  # One that was cut off is finished by g4-update too, if it's asked before the Mac was started again.
  mac cut; run "$BREAK kill 100 $APPLY" > /dev/null 2>&1; software G4_UPDATE_IMAGE=1
  if grep -q 'The update that was cut off is finished' "$M/said" && grep -q 'is up to date' "$M/said"; then ok "one that was cut off: $(tr '\n' ' ' < "$M/said")"; else bad "one that was cut off"; cat "$M/said"; fi
  away cut
  # Where it can't be used, Portage is asked, and nothing is said. (Portage itself is one that only says so.)
  portage_instead() {   # WHAT SETTING
    printf '#!/bin/sh\necho "PORTAGE IS ASKED: $*"\n' | sudo tee "$T/usr/local/bin/emerge" > /dev/null; sudo chmod 755 "$T/usr/local/bin/emerge"
    software "$2"
    if grep -q 'PORTAGE IS ASKED: --update --deep' "$M/said" && ! grep -qiE 'image|sign|error|Downloading the update|Installing it' "$M/said"; then ok "$1: Portage, without a word; in the log: $(sudo grep -h "^($NAME" "$T/var/log/g4-update.log" | tail -n 1)"
    else bad "$1"; cat "$M/said"; fi
    away "$(basename "$M")"
  }
  mac plain; portage_instead "not asked for the image" G4_NOTHING=1
  mac changed; echo | sudo tee -a "$T$(listed 'next(f["path"] for f in d["files"] if f["path"].startswith("/usr/bin/") and "n" in f)')" > /dev/null; portage_instead "a changed program" G4_UPDATE_IMAGE=1
  mkdir -p "$SERVED/other"; cp "$O/$NAME.list" "$O/$NAME.data" "$SERVED/other/"; cp "$at/$(cd "$at" && ls ./*.sig 2>/dev/null | grep -v "$NAME" | head -n 1)" "$SERVED/other/$NAME.list.sig" 2>/dev/null || cp "$INDEX" "$SERVED/other/$NAME.list.sig"
  mac signature; portage_instead "another signature" "G4_UPDATE_IMAGE=http://127.0.0.1:$PORT/other"
  mac none; portage_instead "no image there" "G4_UPDATE_IMAGE=http://127.0.0.1:$PORT/nothing"
}

{ # (Read whole before it begins: this file may change while it runs.)
[ "$#" -gt 0 ] || set -- portage make same owned others kills steps power full update
for p in "$@"; do
  case "$p" in portage|portage-owner|make|same|owned|others|kills|steps|power|full|update) [[ $p = portage* ]] || [ -n "${LOCKED:-}" ] || { exec 8> "$TRIES/lock"; flock -n 8 || { echo "it's running already" >&2; exit 2; }; LOCKED=1; }; echo "---- $p"; "$p" ;; *) echo "no part is called $p" >&2; exit 2 ;; esac
done
echo "$pass passed, $fail failed"; [ "$fail" = 0 ]; exit $?
}
