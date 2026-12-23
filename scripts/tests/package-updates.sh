#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What a package does before it's taken away (pkg_prerm) is for a removal. An update takes the old
# version away too, so there it must do nothing: Help's once ended the help session that was
# installing the update, and the update with it.
# Runs each G4 Linux package's own pkg_prerm, with stand-ins for the programs it calls:
#   scripts/tests/package-updates.sh [EBUILD...]
set -uo pipefail
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"; cd "$ROOT_DIR"
[ $# -gt 0 ] || set -- $(grep -lE '^pkg_prerm' overlay/g4linux/*/*.ebuild)
# (Mac Look's is known: it fetches its files again at an update, and ends right.)
KNOWN=" mac-look "
pass=0; fail=0
calls() { # EBUILD VERSION-THAT-REPLACES-IT: the programs its pkg_prerm would have run
	bash -c '
		eval "$(awk "/^pkg_prerm\(\)/{p=1} p{print} /^}/{p=0}" "$1" | sed "s|/usr/bin/|called_|g; s|rc-update|called_rc-update|g")"
		command_not_found_handle() { echo "${1#called_} ${*:2}" >&3; }
		ROOT="" REPLACED_BY_VERSION="$2" pkg_prerm 3>&1 >/dev/null 2>&1' - "$1" "$2"
}
for e; do
	n=$(basename "$(dirname "$e")")
	gone=$(calls "$e" ""); update=$(calls "$e" 99)
	if [ -z "$gone" ]; then echo "FAIL $n: its pkg_prerm does nothing even at a removal, or this test can't run it"; fail=$((fail + 1))
	elif [ -z "$update" ]; then echo "PASS $n: at a removal: $(echo $gone); at an update: nothing"; pass=$((pass + 1))
	elif [[ $KNOWN == *" $n "* ]]; then echo "     $n: known, at an update: $(echo $update)"
	else echo "FAIL $n: at an update: $(echo $update)"; fail=$((fail + 1)); fi
done
echo "package-updates: $pass passed, $fail failed"
[ "$fail" = 0 ]
