#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The disk G4 Linux is on has errors noted on it (shell/diskcheck.h): a notification asks for a restart, once from each start on; if the start didn't
# clear them, it says that instead; and nothing with a kernel that wouldn't start from such a disk. On a screen of its own, with a
# made-up count of errors, natively in the VM.
#   scripts/tests/shell-disk-check.sh [PICTURE.png]
set -u; HOME0=$HOME
S=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"; T=$(mktemp -d "$HOME/work/disk-check.XXXXXX") || exit 1; f=0; X= G=
trap 'kill $G $X 2> /dev/null; rm -rf "${T:?}"' EXIT
ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
mkdir -p "$T/b" "$T/data" "$T/bin" "$T/home/.config/g4linux"; mkdir -m 700 "$T/run"; touch "$T/home/.config/g4linux/welcomed"
cp -as "$HOME/work/buildroot-ppc/usr/share/g4linux/." "$T/data/" 2> /dev/null; cp -a "$S/shell/." "$T/b/"
sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" "$T/b/g4-shell.c"
make -C "$T/b" g4-shell CFLAGS="-O1 -g" > "$T/make" 2>&1; ok "g4-shell builds, without a warning" '[ -x "$T/b/g4-shell" ] && ! grep -qE "warning|error" "$T/make"'
[ -x "$T/b/g4-shell" ] || { tail -5 "$T/make"; exit 1; }
printf 'words in a kernel: %s\n' "$(sed -n '/^+.*orphan file not empty/,/^+.*e2fsck/p' "$S"/kernel/patches/linux/0132-*.patch | grep -o '"[^"]*"' | tr -d '"\n')" > "$T/new"; echo "another kernel" > "$T/old"
exec 3<> <(:); Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & X=$!
read -r -t 20 n <&3; export DISPLAY=:$n HOME="$T/home" XDG_RUNTIME_DIR="$T/run" XDG_CONFIG_HOME="$T/home/.config" XDG_CACHE_HOME="$T/home/.cache" NO_AT_BRIDGE=1 GTK_A11Y=none
export GTK_THEME=G4 XDG_DATA_DIRS="$HOME0/work/buildroot-ppc/usr/share:/usr/local/share:/usr/share"
K="$HOME/.config/g4linux/disk-errors"; J="$HOME/.cache/g4linux/notifications.jsonl"
session() { # ERRORS KERNEL: g4-shell for a while, and what it has said since then
	local was; was=$(cat "$J" 2> /dev/null | wc -l); echo "$1" > "$T/errors"
	env G4_SHELL_TEST=1 G4_DISK_ERRORS="$T/errors" G4_DISK_KERNEL="$T/$2" setsid dbus-run-session -- "$T/b/g4-shell" >> "$T/log" 2>&1 & G=$!
	sleep 9; [ -z "${3:-}" ] || import -window root "$3"; kill -- -$G 2> /dev/null; wait $G 2> /dev/null; G=; new=$(tail -n +$((was + 1)) "$J" 2> /dev/null)
}
session 0 new; ok "no errors: nothing is said" '[ -z "$new" ] && [ ! -e "$K" ]'
session 2 old; ok "errors, but a kernel that wouldn't start from it: nothing is said" '[ -z "$new" ] && [ ! -e "$K" ]'
session 2 new "${1:-}"; ok "errors: a restart is asked for" 'echo "$new" | grep -q "Your disk needs a check" && [ "$(echo "$new" | wc -l)" = 1 ]'
session 3 new; ok "not twice from one start on" '[ -z "$new" ]'
echo another-start > "$K"; session 3 new "${1:+${1%.png}-again.png}"; ok "they're still there after a restart: it says that" 'echo "$new" | grep -q "still isn" && ! echo "$new" | grep -q "needs a check"'
echo another-start > "$K"; session 0 new; ok "the start has cleared them: nothing is said, and it's forgotten" '[ -z "$new" ] && [ ! -e "$K" ]'
session 1 new; ok "a new error later: a restart is asked for again" 'echo "$new" | grep -q "Your disk needs a check"'
ok "without a complaint" '! grep -E "CRITICAL" "$T/log"'
[ $f = 0 ] && echo "all passed" || { echo "$f failed"; exit 1; }
