#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The previous system that g4-major puts aside, and the programs that run as root whoever starts them (set-uid), or as another group (set-gid):
# Portage refuses to replace one that has a second name on the disk. So the copy has files of its own for them, and hard links for all else. On a Mac
# over a disc's system: g4-major's own snapshot, Portage's own opinion of each package that has such a program, and one that is really replaced.
#   bin/forge run scripts/tests/major-setuid.sh          in the forge VM. SYS: the disc's system, as update-from-disc.sh keeps it. PACKAGE: a release's, with such a program, newer than SYS has
{
set -uo pipefail
[ -n "${OWN_VIEW:-}" ] || exec sudo unshare --mount --propagation slave sudo -u "$(id -un)" env HOME="$HOME" PATH="$PATH" OWN_VIEW=1 SYS="${SYS:-}" PACKAGE="${PACKAGE:-}" G4_RELEASES="${G4_RELEASES:-}" bash "${BASH_SOURCE[0]}" "$@"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
LOWER=${SYS:-$WORK/update-from-disc/system} PACKAGE=${PACKAGE:-${G4_RELEASES:-$ROOT/out/release}/2027-u12/packages/sys-apps--dbus--dbus-1.16.6-r2-1.gpkg.tar}
[ -d "$LOWER/var/db/pkg" ] && [ -f "$PACKAGE" ] || { echo "couldn't run: $LOWER or $PACKAGE isn't here"; exit 2; }
new=$(sed -E 's/-[0-9]+\.gpkg\.tar$//; s/--.*--/\//' <<< "${PACKAGE##*/}"); name=$(sed -E 's/-[0-9][^-]*(-r[0-9]+)?$//' <<< "$new")
W=$(mktemp -d "$WORK/major-setuid.XXXXXX"); T=$W/mac; mkdir -p "$T"; n=0 fails=0
trap 'chroot_umount "$T"; sudo umount "$T"; sudo umount "$W/over"; sudo rm -rf --one-file-system "${W:?}"' EXIT
# (metacopy: else an overlay copies each file from below, contents and all, before it gives it a second name. The whole system gets one.)
mkdir "$W/over"; sudo mount -t tmpfs -o size=2g none "$W/over"; sudo mkdir "$W/over/changes" "$W/over/scratch"
sudo mount -t overlay overlay -o "metacopy=on,lowerdir=$LOWER,upperdir=$W/over/changes,workdir=$W/over/scratch" "$T" && chroot_mount "$T" || exit 2
check() { n=$((n + 1)); if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: wanted '$3', got '$2'"; fails=$((fails + 1)); fi; }
run() { in_chroot "$T" "$*" < /dev/null; }

# The packages here with such programs, and what Portage says of each (its own function, as it asks it before it replaces one).
cat <<'PY' | sudo tee "$T/root/ask.py" > /dev/null
import os, stat, sys, portage
from portage.dbapi.vartree import dblink
db, all_, no = portage.db[portage.root]["vartree"], 0, []
for cpv in db.dbapi.cpv_all():
    p = dblink(*portage.catsplit(cpv), settings=portage.settings, vartree=db, treetype="vartree")
    p._eerror = lambda *a: None
    has = [f for f, w in p.getcontents().items() if w[0] == "obj" and os.path.isfile(f) and os.stat(f).st_mode & (stat.S_ISUID | stat.S_ISGID)]
    all_ += bool(has)
    if has and p._security_check([p]):
        no.append(portage.cpv_getkey(cpv))
print(all_, "packages; refused:", *sorted(no) or ["none"])
PY
ask() { run "python3 -B /root/ask.py" 2>&1 | tail -n 1; }
these() { (cd "$1" && sudo find usr -xdev -type f -perm /6000 -printf '%p %m %U %G %s %T@ ' -exec md5sum {} \; | sort); }
was=$(these "$T"); many=$(ask)
check "before: Portage would replace any package with such programs ($many)" "${many#* }" "packages; refused: none"

# ---- g4-major puts the system aside ----
sudo sed '/^case "${1:-}" in$/,$d' "$ROOT/installer/g4-major" | sudo tee "$T/root/g4-major" > /dev/null; P=$T/.g4linux-previous
said=$(run '. /root/g4-major; load; snapshot' 2>&1); check "the snapshot is made" "$? $(sudo test -f "$P/info" && echo there)" "0 there"; [ "$fails" = 0 ] || echo "$said" | tail -n 5
check "none of these programs has a second name" "$(sudo find "$T/usr" "$P/usr" -xdev -type f -perm /6000 -links +1 | head -n 3)" ""
check "... the previous system's are what they were: contents, mode, owner, time ($(grep -c . <<< "$was") of them)" "$(these "$P")" "$was"
check "... and this one's too" "$(these "$T")" "$was"
check "all else is linked: a whole system that takes next to no room" "$(sudo find "$P/usr" -xdev -type f ! -perm /6000 -links 1 ! -name .g4linux-previous | head -n 3)" ""
check "nothing is left over of the copying" "$(sudo find "$P" -name '*.g4-own' | head -n 3)" ""
check "Portage would still replace any of these packages" "$(ask)" "$many"

# ---- And one is replaced ----
at=${PACKAGE##*/}; at=$T/root/packages/${at//--//}; sudo mkdir -p "${at%/*}"; sudo cp "$PACKAGE" "$at"      # (where Portage looks for it)
merge() { run "export PKGDIR=/root/packages FEATURES='-pkgdir-index-trusted binpkg-request-signature -news' BINPKG_GPG_VERIFY_GPG_HOME=/etc/portage/g4linux-gnupg PORTAGE_TRUST_HELPER=; emerge --usepkgonly --oneshot --nodeps --ask=n --color=n --binpkg-respect-user-patches=n '=$new'" > "$W/merge" 2>&1; echo $?; }
here() { (cd "$T/var/db/pkg" && ls -d "$name"-[0-9]*); }
old=$(here); program=$(sudo grep -h '^obj ' "$T/var/db/pkg/$old/CONTENTS" | cut -d' ' -f2 | while read -r f; do [ -z "$(sudo find "$T$f" -perm /6000 2>/dev/null)" ] || echo "$f"; done | head -n 1)
[ -n "$program" ] || { echo "couldn't run: $old has no such program"; exit 2; }
sudo ln "$T$program" "$T/root/second"; r=$(merge); check "with a second name for $program Portage refuses $new (so this test would see it)" "$([ "$r" != 0 ] && grep -o 'suspicious hardlink' "$W/merge" | head -n 1), $(here)" "suspicious hardlink, $old"
sudo rm "$T/root/second"; r=$(merge); check "as g4-major leaves it, $new takes the place of $old" "$r $(here)" "0 $new"; [ "$r" = 0 ] || tail -n 8 "$W/merge"
check "... and the previous system still has the old $program, as it was" "$(these "$P")" "$was"
echo "major-setuid: $n checks, $fails failed"; [ "$fails" = 0 ]
exit
}
