#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The ebuilds' stored metadata (forge/lib.sh, repo_cache), with two small repositories made here: every ebuild gets its
# entry; Portage goes by it (an entry that says something else than its ebuild proves that); when the ebuild or an
# eclass changes afterwards, Portage doesn't, and says what the ebuild says now; and an ebuild that can't be read stops it.
#   scripts/tests/repo-cache.sh      (in the VM, with the cross root; its files go in a new folder in ~/work)
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd); XR_GIVEN=${XR:-}; . "$ROOT/forge/lib.sh"; XR=${XR_GIVEN:-$XR}
T=$(mktemp -d "$WORK/repo-cache.XXXXXX") || exit 1; chmod 755 "$T"; trap 'sudo rm -rf --one-file-system "$T"' EXIT
f=0; ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
mkdir -p "$T"/{gentoo,g4linux}/{metadata,profiles,app-x/one} "$T"/gentoo/eclass "$T"/g4linux/app-x/two
echo gentoo > "$T/gentoo/profiles/repo_name"; echo g4linux > "$T/g4linux/profiles/repo_name"; echo app-x | tee "$T/gentoo/profiles/categories" > "$T/g4linux/profiles/categories"
printf 'masters =\nthin-manifests = true\ncache-formats = md5-dict\n' > "$T/gentoo/metadata/layout.conf"; cp "$ROOT/overlay/metadata/layout.conf" "$T/g4linux/metadata/"
echo 'RDEPEND+=" app-x/from-eclass-1"' > "$T/gentoo/eclass/some.eclass"
eb() { printf 'EAPI=8\n%s\nDESCRIPTION="a test"\nSLOT=0\nKEYWORDS="ppc"\nRDEPEND="%s"\n' "$2" "$1"; }
eb app-x/a "" > "$T/gentoo/app-x/one/one-1.ebuild"; eb app-x/b "inherit some" > "$T/g4linux/app-x/two/two-1.ebuild"
# what Portage says an ebuild needs, with a store of its own so that only metadata/md5-cache can help it
says() { sudo mkdir -p "$XR/mnt/g4says"; sudo mount --bind "$T" "$XR/mnt/g4says"
	in_chroot "$XR" "export PORTAGE_DEPCACHEDIR=\$(mktemp -d /var/tmp/says.XXXXXX) PORTAGE_REPOSITORIES='[DEFAULT]
main-repo = gentoo
[gentoo]
location = /mnt/g4says/gentoo
[g4linux]
location = /mnt/g4says/g4linux'; python3 -c \"
import portage
print(portage.portdb.aux_get('$1', ['RDEPEND'], myrepo='$2')[0])\"; n=\$(find \$PORTAGE_DEPCACHEDIR -type f | wc -l); echo \"worked out: \$n\"; rm -r \$PORTAGE_DEPCACHEDIR" 2>&1 | grep -v '^!!!' | tail -2 | paste -sd'|'; sudo umount "$XR/mnt/g4says"; }
C="$T/g4linux/metadata/md5-cache/app-x/two-1"
ok "none stored yet: the check says so" '! python3 -I "$ROOT/forge/repo-cache.py" "$T" > /dev/null'
ok "without them Portage works it out" '[ "$(says app-x/two-1 g4linux)" = "app-x/b app-x/from-eclass-1|worked out: 1" ]'
repo_cache "$T" > "$T.log" 2>&1; ok "stored, for both repositories" '[ '$?' = 0 ] && [ -f "$C" ] && [ -f "$T/gentoo/metadata/md5-cache/app-x/one-1" ]'; cat "$T.log"; rm "$T.log"
ok "nothing left mounted" '! findmnt -rn -o TARGET | grep -q "g4repos"'
ok "root's, and only root may write" '[ "$(stat -c "%u:%g %a" "$C")" = "0:0 644" ]'
ok "Portage goes by them" '[ "$(says app-x/two-1 g4linux)" = "app-x/b app-x/from-eclass-1|worked out: 0" ]'
sudo sed -i 's#^RDEPEND=.*#RDEPEND=app-x/only-in-the-entry#' "$C"; ok "(it is the entry that it reads)" '[ "$(says app-x/two-1 g4linux)" = "app-x/only-in-the-entry|worked out: 0" ]'
eb app-x/new "inherit some" > "$T/g4linux/app-x/two/two-1.ebuild"
ok "the ebuild changed afterwards: what it says now" '[ "$(says app-x/two-1 g4linux)" = "app-x/new app-x/from-eclass-1|worked out: 1" ]'
ok "and the check says it doesn't fit" 'python3 -I "$ROOT/forge/repo-cache.py" "$T" --stale | grep -q "two-1.*another ebuild"'
repo_cache "$T" > /dev/null 2>&1; ok "made again: Portage goes by it" '[ "$(says app-x/two-1 g4linux)" = "app-x/new app-x/from-eclass-1|worked out: 0" ]'
echo 'RDEPEND+=" app-x/from-eclass-2"' > "$T/gentoo/eclass/some.eclass"
ok "an eclass changed afterwards: what it says now" '[ "$(says app-x/two-1 g4linux)" = "app-x/new app-x/from-eclass-2|worked out: 1" ]'
eb app-x/c "die" > "$T/g4linux/app-x/two/two-2.ebuild"
m=$(repo_cache "$T" 2>&1 > /dev/null); r=$?; ok "one that can't be read stops it, with a sentence" '[ $r != 0 ] && grep -q "could not be stored for all of them" <<<"$m"'; echo "      $m"
rm "$T/g4linux/app-x/two/two-2.ebuild"; m=$(XR=$T/no-such repo_cache "$T" 2>&1 > /dev/null); r=$?; ok "no cross root: the same" '[ $r != 0 ] && grep -q "no cross root" <<<"$m"'
[ $f = 0 ] && echo "all passed" || { echo "$f failed"; exit 1; }
