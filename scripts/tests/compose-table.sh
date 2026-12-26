#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Xlib's ready-made table of composed characters (branding/system/compose): it's the one that the G4's own Xlib makes today from the text that's
# installed; Xlib takes it from the folder for everybody without reading the text, and composes the same characters; and where it may not be used
# (older than the text, open to others, cut short, the person's own .XCompose) the text is read as before.
#   scripts/tests/compose-table.sh           in the forge VM, about a minute; its screen and its folders are its own
#   scripts/tests/compose-table.sh --make    puts a new table and the text's sum into branding/system/compose
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; C="$ROOT/branding/system/compose"
if [ "${1:-}" = --in ]; then     # (inside a view of its own: /var/cache is an empty disk in memory. qemu passes statx to this machine, but opens files in the build root first)
	T=$2 BR=$3 U=$4 DISPLAY=:$(cat "$T/display"); L=$(cat "$T/name"); export DISPLAY; G=/var/cache/libx11/compose; fail=0
	mount -t tmpfs tmpfs /var/cache && mount --bind "$BR/usr/share/X11/locale" /usr/share/X11/locale && mkdir -p "$G" && chmod 755 /var/cache/libx11 "$G" || exit 9
	[ ! -e "$BR$G" ] || mount -t tmpfs tmpfs "$BR$G" || exit 9
	table() { install -m "$1" -o 0 -g 0 "$T/table" "$G/$L"; }
	run() { # NAME used|read [WORDS]: what it composes, and whether it read the text
		setpriv --reuid "$U" --regid "$U" --clear-groups env -i PATH=/usr/bin:/bin HOME="$T/none" LANG="${LG:-en_AU.UTF-8}" DISPLAY="$DISPLAY" qemu-ppc -cpu 7447a -L "$BR" -strace "$T/openim" > "$T/said" 2> "$T/trace"
		if grep -q 'open.*"/usr/share/X11/locale/[^"]*/Compose".* = [0-9]' "$T/trace"; then how=read; else how=used; fi
		if [ "$how" = "$2" ] && [ "$(cat "$T/said")" = "${3:-é ü ñ Ô à a ´ .}" ]; then echo "ok    $1: the $([ $how = read ] && echo "text is read" || echo "table is used"), and it says $(cat "$T/said")"
		else echo "FAIL  $1: $how, not $2, and it says $(cat "$T/said")"; fail=1; fi; }
	run "no table" read; table 644; run "the table" used; LG=de_DE.UTF-8 run "the table, in German" used; LG=pt_BR.UTF-8 run "Brazil, with a text of its own" read
	table 600; run "a table only root may read" read; table 644; touch -r /usr/share/X11/locale/en_US.UTF-8/Compose "$G/$L"; run "a table as old as the text" read
	table 644; chmod 777 "$G"; run "a folder that others may write to" read; chmod 755 "$G"; head -c 1000 "$T/table" > "$G/$L"; run "a table cut short" read; table 644
	printf 'include "%%L"\n<dead_acute> <e> : "OWN"\n' > "$T/none/.XCompose"; run "the person's own .XCompose" read "OWN ü ñ Ô à a ´ ."; rm "$T/none/.XCompose"; run "the table once more" used
	exit $fail
fi
. "$ROOT/forge/lib.sh"; T=$(mktemp -d "$WORK/compose-table.XXXXXX"); XV=; trap '[ -z "$XV" ] || kill "$XV" 2>/dev/null; sudo rm -rf "${T:?}"' EXIT; fail=0
chmod 755 "$T"; cp "$ROOT/scripts/tests/compose/openim.c" "$T/"; mkdir -p "$T/up" "$T/wk" "$T/x" "$T/home/.compose-cache" "$T/none"; chmod 755 "$T/home" "$T/home/.compose-cache"     # (Xlib leaves a folder alone that others may write to)
echo '$TARGET-gcc --sysroot=/mnt/br -O2 -mcpu=7450 -Wall -o /mnt/t/openim /mnt/t/openim.c -lX11' > "$T/build.sh"
sudo unshare -m --propagation private bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up,workdir=$T/wk" "$T/x" && mkdir -p "$T/x/mnt/t" "$T/x/mnt/br" && mount --bind "$T" "$T/x/mnt/t" && mount --bind "$3" "$T/x/mnt/br" && mount -o remount,bind,ro "$T/x/mnt/br" &&
	mount --rbind /dev "$T/x/dev" && mount -t proc proc "$T/x/proc" && exec chroot "$T/x" /usr/bin/env -i PATH=/usr/bin:/bin TARGET="$4" nice -n 19 bash /mnt/t/build.sh' bash "$T" "$XR" "$BR" "$TARGET" > "$T/build.log" 2>&1 || { cat "$T/build.log"; echo "FAILED: it doesn't build"; exit 1; }
exec 8> "$T/display"; Xvfb -displayfd 8 -screen 0 640x480x24 -noreset -nolisten tcp > "$T/xvfb.log" 2>&1 < /dev/null & XV=$!; for i in $(seq 100); do [ -s "$T/display" ] && break; sleep .1; done
export DISPLAY=:$(cat "$T/display"); setxkbmap -layout us -variant intl || exit 1
env -i PATH=/usr/bin:/bin HOME="$T/home" LANG=en_AU.UTF-8 DISPLAY="$DISPLAY" qemu-ppc -cpu 7447a -L "$BR" "$T/openim" > "$T/said" || { echo "FAILED: no input method"; exit 1; }
L=$(ls "$T/home/.compose-cache"); [ -n "$L" ] || { echo "FAILED: Xlib made no table"; exit 1; }; echo "$L" > "$T/name"; cp "$T/home/.compose-cache/$L" "$T/table"
if [ "${1:-}" = --make ]; then rm -f "$C"/B4_*; cp "$T/table" "$C/$L"; chmod 644 "$C/$L"; (cd "$BR/usr/share/X11/locale" && sha256sum en_US.UTF-8/Compose) > "$C/made-from"; echo "made $L, $(stat -c %s "$C/$L") bytes"; exit; fi
if [ "$(cd "$C" && ls B4_*)" = "$L" ] && cmp -s "$T/table" "$C/$L"; then echo "ok    the table is the one Xlib makes today ($L)"; else echo "FAIL  Xlib makes another table today: $L"; fail=1; fi
if (cd "$BR/usr/share/X11/locale" && sha256sum --status -c "$C/made-from"); then echo "ok    ...from the text that's installed"; else echo "FAIL  another text is installed than the one it was made from"; fail=1; fi
sudo unshare -m --propagation private bash "$0" --in "$T" "$BR" "$(id -u)" || fail=1
[ $fail = 0 ] && echo "== passed"; exit $fail
