#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The USB trackpads of the 2005 PowerBooks and iBook G4 in the libinput that's in the build root, its own PowerPC program, with this
# tree's quirks (branding/desktop) beside libinput's: pad.c is the trackpad. Half a minute.
#   bin/forge run scripts/tests/trackpads-2005/run.sh [show] [PRODUCT...]     show: the figures only, as it is and with libinput's quirk for one button
set -u
cd "$(dirname "$0")/../../.." || exit 2
BR=${BR:-$HOME/work/buildroot-ppc} CC=${CC:-$HOME/work/toolchains/gcc-15.3.0-nolibc/powerpc-linux/bin/powerpc-linux-gcc}
command -v qemu-ppc > /dev/null && [ -x "$CC" ] && [ -e "$BR/usr/lib/libinput.so.10" ] || { echo "needs qemu-ppc, the compiler for the kernel, and libinput in the build root"; exit 2; }
W=$(mktemp -d "$HOME/work/trackpads-2005.XXXXXX") || exit 1; trap 'rm -rf --one-file-system "${W:?}"' EXIT
show=; [ "${1:-}" != show ] || { show=1; shift; }
[ $# -gt 0 ] || set -- 020e 020f 030a 030b 0214 0215 0216
"$CC" -Wall -Wextra -O1 -mcpu=7450 -mlong-double-128 -rdynamic -isystem "$BR/usr/include" --sysroot="$BR" -B"$BR/usr/lib/" -L"$BR/usr/lib" -L"$BR/lib" -Wl,--allow-shlib-undefined \
	-o "$W/pad" scripts/tests/trackpads-2005/pad.c -linput -levdev -lm || exit 1
mkdir "$W/ours" "$W/one"; cp "$BR"/usr/share/libinput/*.quirks "$W/ours/"; cp branding/desktop/*.quirks "$W/ours/"; cp "$W"/ours/*.quirks "$W/one/"
printf '[one button]\nMatchUdevType=touchpad\nMatchName=appletouch\nModelAppleTouchpadOneButton=1\n' > "$W/one/99-one.quirks"
pad() { LIBINPUT_QUIRKS_DIR=$W/$1 XDG_RUNTIME_DIR=$W/none QEMU_CPU=7447a timeout 120 qemu-ppc -L "$BR" "$W/pad" "$2" > "$W/$2-$1" 2>&1; echo "end $?" >> "$W/$2-$1"; }
for p; do pad ours "$p" & [ -z "$show" ] || pad one "$p" & done; wait
if [ -n "$show" ]; then for p; do echo "== $p: as it is, with one button"; grep -v ^libinput "$W/$p-ours" | paste -d'|' - <(grep -v ^libinput "$W/$p-one") | column -t -s'|'; done; exit 0; fi

bad=0
# is PRODUCT NAME WHAT TEST: the figures of that name are $1, $2... in TEST
is() { local p=$1 name=$2 what=$3 t=$4; set -- $(sed -n "s/^$name //p" "$W/$p-ours"); if eval "$t"; then echo "ok   $p $what"; else echo "FAIL $p $what: $*"; bad=$((bad + 1)); fi; }
for p; do
	is $p end "ran to its end" '[ "$*" = 0 ]'
	is $p tapping "taps can be switched on" '[ "$*" = 1 ]'
	is $p stroke "a finger moves the pointer" '[ "${1:-0}" -gt 200 ]'
	is $p click-0 "the button, no finger: a click" '[ "$*" = left ]'; is $p click-1 "... one finger: a click" '[ "$*" = left ]'; is $p click-2 "... two: a right click" '[ "$*" = right ]'
	is $p tap-1 "a tap: a click" '[ "$*" = left ]'; is $p tap-2 "... with two: a right click" '[ "$*" = right ]'
	is $p tap-drag "a tap, and a finger that stays: a drag" '[ "${2:-}" = left ] && [ "$1" -gt 40 ]'
	is $p scroll "two fingers scroll" '[ "${1:-0}" -gt 80 ]'
	is $p drag "the button held: a drag" '[ "${2:-}" = left ] && [ "$1" -gt 40 ]'
	is $p quick-click "a finger comes down, the button clicks, both go at once: one click" '[ "$*" = left ]'
	is $p low-rest "a thumb that rests at the lower edge moves nothing" '[ "${1:-9}" = 0 ]'
done
echo "$bad failed"; [ $bad = 0 ]
