#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Celsius or Fahrenheit for the whole Mac (languages/g4temp.h), in the forge VM: the copies beside the programs are the
# same file; the region decides until somebody chooses; a choice is seen by a program that's open; and nothing that
# shows a temperature writes "°C" by itself.
#   scripts/tests/temperature-unit.sh
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"; T=$(mktemp -d "$HOME/work/temperature-unit.XXXXXX") || exit 1
trap 'rm -rf --one-file-system "$T"' EXIT; fail=0
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
n=0; for f in $(cd "$S" && git ls-files '*/g4temp.h' 2>/dev/null || ls "$S"/{languages,shell,apps/*}/g4temp.h | sed "s|$S/||"); do n=$((n + 1)); cmp -s "$S/languages/g4temp.h" "$S/$f" || { echo "   FAILED: $f isn't languages/g4temp.h"; fail=1; }; done
[ $n -ge 1 ] && echo "   ok: $n copies looked at"
ok "no program writes the unit itself" "$(grep -nE '%[-+.0-9]*[a-z]+ °[CF]' "$S"/shell/*.[ch] "$S"/apps/{today,diskutil,settings}/*.[ch])" ""
. "$S/languages/tests/regions.sh"; regions "$T/regions" en_NZ en_US de_DE || exit
cat > $T/t.c <<'C'
#include "g4temp.h"
#include <unistd.h>
static void say(void) { printf("%.0f%s %+.0f%s\n", g4_temp(21), g4_temp_unit(), g4_temp_step(5), g4_temp_unit()); fflush(stdout); }
int main(void) { setlocale(LC_ALL, ""); say(); char c; while (read(0, &c, 1) == 1) if (c == '\n') say(); return 0; }
C
cc -O1 -Wall -Wextra -Werror -std=gnu11 -I"$S/languages" -o $T/t $T/t.c -lm || exit 1
mkdir -p $T/home/.config/g4linux; F=$T/home/.config/g4linux/temperature
run() { env -u LC_ALL -u LC_TIME -u XDG_CONFIG_HOME HOME=$T/home LANG=$1.UTF-8 $T/t; }
ok "New Zealand" "$(run en_NZ < /dev/null)" "21°C +5°C"; ok "Germany" "$(run de_DE < /dev/null)" "21°C +5°C"; ok "the United States" "$(run en_US < /dev/null)" "70°F +9°F"
ok "American words, New Zealand's region" "$(env -u LC_ALL -u XDG_CONFIG_HOME HOME=$T/home LANG=en_US.UTF-8 LC_TIME=en_NZ.UTF-8 $T/t < /dev/null)" "21°C +5°C"
echo unit=celsius > $F; ok "the United States, Celsius chosen" "$(run en_US < /dev/null)" "21°C +5°C"
printf '# a comment\nunit=fahrenheit\n' > $F; ok "New Zealand, Fahrenheit chosen" "$(run en_NZ < /dev/null)" "70°F +9°F"
rm $F; ok "chosen and changed while it's open" "$( (sleep .3; echo unit=fahrenheit > $F; echo; sleep .3; echo unit=celsius > $F; echo; sleep .3; rm $F; echo) | run en_NZ | cut -d' ' -f1 | tr '\n' ' ')" "21°C 70°F 21°C 21°C "
echo nonsense > $F; ok "a file with nothing of use" "$(run en_US < /dev/null)" "70°F +9°F"; rm $F
[ $fail = 0 ] && echo "TEMPERATURE UNIT: passed" || echo "TEMPERATURE UNIT: FAILED"
exit $fail
