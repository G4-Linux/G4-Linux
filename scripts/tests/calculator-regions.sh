#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Calculator's own test in New Zealand, Germany, France, Switzerland and Portugal, with the regions made here and each
# language's words in use. Exit 77 if a region can't be made. Needs cc, GTK 3 and localedef; no screen.
#   scripts/tests/calculator-regions.sh
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"
T=$(mktemp -d "$HOME/work/calculator-regions.XXXXXX") || exit 1
. "$S/languages/tests/regions.sh"
regions "$T/regions" en_NZ de_DE fr_FR de_CH pt_PT || exit
cp -R "$S/apps/calculator" "$T/build" && make -C "$T/build" > "$T/log" 2>&1 || { tail "$T/log"; exit 1; }
for p in "$S"/languages/po/*.po; do
	l=${p##*/}; python3 -B "$S/languages/g4tr.py" compile "$p" "$T/mo/${l%.po}/LC_MESSAGES/g4linux.mo" > /dev/null || exit 1
done
fail=0
for l in en_NZ de_DE fr_FR de_CH pt_PT; do
	out=$(env -u LC_ALL -u LC_NUMERIC -u LC_TIME LANG=$l.UTF-8 LANGUAGE= G4_LOCALEDIR="$T/mo" "$T/build/g4-calculator" --self-test) || fail=1
	echo "$l: $(tail -n 1 <<< "$out")"; grep '^FAIL' <<< "$out"
	# (1/0: the answer is in the language, or this ran in English after all)
	case $l in de_*) w=Fehler ;; fr_*) w=Erreur ;; pt_*) w=Erro ;; *) w=Error ;; esac
	grep -qE "^ok +1/0= +$w *\$" <<< "$out" || { echo "FAIL  $l: 1/0 isn't \"$w\""; fail=1; }
done
exit $fail
