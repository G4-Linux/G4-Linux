#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: lock-words.sh [APPS/LOCK]. The lock screen's words, as the disc smooths them (branding/desktop/fonts): the name and
# "Enter Password" are white on what's behind them, with no colours of their own, the first time and once they're kept in
# files. A screen, a bus and a home of its own (own-screen.sh). SHOT=FOLDER keeps the pictures.
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); . "$ROOT/scripts/tests/own-screen.sh"
own_folder lockwords; trap own_end EXIT
sed -i "s#</fontconfig>#<include>$ROOT/branding/desktop/fonts/11-g4-rendering.conf</include></fontconfig>#" "$T/fonts.conf"
cp -r "${1:-$ROOT/apps/lock}" "$T/lock"
make -s -C "$T/lock" LIBEXECDIR="$T/lock" SAVERDIR="$T/lock/savers" CFLAGS=-O1 g4-lock g4-lock-ui > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }
printf '#!/bin/sh\npw=$(cat)\n[ "$pw" = g4test ] && { echo ok; exit 0; }\necho fail; exit 1\n' > "$T/lock/g4-lock-auth"; chmod +x "$T/lock/g4-lock-auth"   # (the real one asks PAM)
own_screen
mkdir -p "$XDG_CONFIG_HOME/g4linux"; convert -size 64x48 xc:'#506070' "$T/wall.png"; echo "$T/wall.png" > "$XDG_CONFIG_HOME/g4linux/wallpaper"
"$T/lock/g4-lock" --session > "$T/lock.log" 2>&1 < /dev/null & own_started $!; sleep 1
for time in first kept; do
	"$T/lock/g4-lock" --now > /dev/null 2>&1 < /dev/null
	for i in $(seq 40); do sleep .1; "$T/lock/g4-lock" --status 2>&1 | grep -qw locked && break; done; sleep 1.5
	own_shot "$T/$time.png"; [ -z "${SHOT:-}" ] || cp "$T/$time.png" "$SHOT/lock-$time.png"
	convert "$T/$time.png" -crop 220x70+402+356 -depth 8 rgb:"$T/words.rgb"
	read -r words coloured < <(python3 - "$T/words.rgb" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read(); px = [d[i:i + 3] for i in range(0, len(d), 3)]
print(sum(min(p) > 150 for p in px), sum(max(p) - min(p) > 60 for p in px))
PY
)
	ok "the $time time: the words are there" "$([ "$words" -gt 100 ] && echo yes)" yes
	ok "the $time time: no colours in them ($coloured points)" "$([ "$coloured" -lt 5 ] && echo yes)" yes
	xdotool type --delay 40 g4test; xdotool key Return
	for i in $(seq 40); do sleep .1; "$T/lock/g4-lock" --status 2>&1 | grep -qw unlocked && break; done
done
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
