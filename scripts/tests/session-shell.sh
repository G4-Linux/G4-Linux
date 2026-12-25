#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# g4-session's own loop around g4-shell (the menu bar and the Dock), with a stand-in that stops at once: it's started
# again however often that happens, each stop is noted, and one that ends by itself (0: logging out) isn't started again.
#   scripts/tests/session-shell.sh [TREE]        (default: this one; an older one, to see it fail). About 5 seconds.
set -u
cd "${1:-$(dirname "$0")/../..}" || exit 2
T=$(mktemp -d /var/tmp/session-shell.XXXXXX); fail=0; trap 'rm -r "${T:?}"' EXIT; mkdir "$T/bin" "$T/home"
ok() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1 (got '$2', wanted '$3')"; fail=1; fi; }
# The loop as it is in the file: from its comment to the "&" that sends it to the background.
sed -n '/^# The menu bar, the Dock and the wallpaper; started again/,/^) &$/p' branding/desktop/g4-session | sed 's/^) &$/)/' > "$T/loop"
grep -q g4-shell "$T/loop" || { echo "the loop isn't there any more"; exit 2; }
printf '#!/bin/sh\necho x >> "%s/starts"; n=$(wc -l < "%s/starts"); [ "$n" -ge "$(cat "%s/ends")" ] && exit 0; exit 139\n' "$T" "$T" "$T" > "$T/bin/g4-shell"
printf '#!/bin/sh\necho "$1" >> "%s/sleeps"\n' "$T" > "$T/bin/sleep"          # (no waiting: only how long it would)
chmod 755 "$T/bin"/*
run() { rm -f "$T/starts" "$T/sleeps"; echo "$1" > "$T/ends"; env -i PATH="$T/bin:$PATH" HOME="$T/home" bash "$T/loop"; }
run 30
ok "stopped 29 times at once, it's still started again" "$(wc -l < "$T/starts" | tr -d ' ')" 30
ok "quickly at first, then every 20 seconds" "$(head -5 "$T/sleeps" | xargs)" "1 1 1 1 20"
f=$T/home/.cache/g4linux/shell-stops
ok "the last twenty stops are noted" "$(grep -cE '^[0-9: -]+ stopped with 139 after [0-9]+ s$' "$f" 2>/dev/null)" 20
ok "and nothing else is left there" "$(ls "$T/home/.cache/g4linux" 2>/dev/null | xargs)" shell-stops
run 1
ok "ended by itself, it isn't started again" "$(wc -l < "$T/starts" | tr -d ' ')" 1
exit $fail
