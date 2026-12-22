#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The text installer asks for the password on the keyboard the installed system will have: the keys a person presses
# for it there must be the same password at the log-in window. g4-install's own questions, in its own order, and the real
# g4-setup, on folders; stand-ins for the questions' windows, for loadkeys and setxkbmap, and for the person's fingers.
#   scripts/tests/installer-keyboard.sh [TREE]      (default: this one; an older copy, to see it fail)
cd "${1:-$(dirname "$0")/../..}" || exit 2
T=$(mktemp -d /var/tmp/installer-keyboard.XXXXXX); fail=0; trap 'rm -r "${T:?}"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
mkdir -p $T/disc/etc/conf.d $T/installed/etc/conf.d
grep -v 'run as root' branding/system/g4-setup > $T/g4-setup          # (it writes only under $T here)
for f in ask_account ask_keyboard; do sed -n "/^$f() {/,/^}/p" installer/g4-install; done |
	sed "s|/usr/libexec/g4linux/g4-setup|bash $T/g4-setup --root $T/disc|; s|=/etc/X11|=$T/disc/etc/X11|; s|/etc/conf.d/keymaps|$T/disc&|" > $T/questions
grep '^choose_disk; .*; confirm$' installer/g4-install > $T/order
[ -s $T/questions ] && [ -s $T/order ] || { echo "the questions weren't found"; exit 2; }
# What the keys pressed for a password give: KEYBOARD's owner, and the console's keymap or X's layout in force.
pressed() {
	case "$1:$2" in
		fr-mac:fr-latin1*|fr-mac:"fr mac") echo azerty1 ;; fr-mac:*) echo 'qwerty!' ;;
		de-mac:de-latin1*|de-mac:"de mac") echo zug-yz ;; de-mac:*) echo yug/zy ;;
		*) echo 'nought 1' ;;
	esac
}
# install KEYBOARD: the questions answered, then the new system given its keyboard as g4-install does it.
install() {
	echo us > $T/console; echo "nz " > $T/x
	for s in disc installed; do printf 'keymap="us"\nextended_keymaps=""\n' > $T/$s/etc/conf.d/keymaps; done
	(
		want=$1 ui=dialog auto=0 MAC=iMac TITLE=test; exec 3> $T/log
		note() { echo "$*" >&3; }; quit_check() { exit 1; }; msg() { note "$2"; }
		for f in choose_disk choose_layout ask_timezone ask_wifi ask_dvd confirm; do eval "$f() { :; }"; done
		loadkeys() { shift; echo "$*" > $T/console; }; setxkbmap() { echo "$2 $4" > $T/x; }
		keys() { if [ -n "${DISPLAY:-}" ]; then pressed $want "$(cat $T/x)"; else pressed $want "$(cat $T/console)"; fi; }
		D() { case "$*" in (*"Your account"*) printf 'Zoe\nzoe\nmac\n' ;; (*passwordbox*) keys ;; (*"Which keyboard"*) echo $want ;; esac; }
		. $T/questions; . $T/order; echo "$PASSWORD" > $T/password; echo "$KEYBOARD" > $T/chosen )
	bash $T/g4-setup --root $T/installed --keyboard "$(cat $T/chosen)" > /dev/null
	x=$T/installed/etc/X11/xorg.conf.d/00-keyboard.conf
	login="$(sed -n 's/.*"XkbLayout" "\(.*\)"/\1/p' $x) $(sed -n 's/.*"XkbVariant" "\(.*\)"/\1/p' $x)"
	console=$(. $T/installed/etc/conf.d/keymaps; echo $keymap $extended_keymaps)
}
unset DISPLAY
have=$(sed -n 's/.*unknown keyboard: $1 (\(.*\))".*/\1/p' branding/system/g4-setup | tr ' ' '\n' | sort)
ok "g4-setup's keyboards are the installer's choices" "$(sed -n '/--menu "Which keyboard/,/KEYBOARD=nz-mac/p' installer/g4-install | grep -oE '(^|[[:space:]])[a-z][a-z-]* "[A-Z]' | awk '{print $1}' | sort | xargs)" "$(xargs <<< "$have")"
ok "and those it takes from the graphical installer" "$(sed -n 's/.*case "${KEYBOARD:=nz-mac}" in \([^)]*\)).*/\1/p' installer/g4-install | tr '|' '\n' | sort | xargs)" "$(xargs <<< "$have")"
for k in nz-mac gb-mac fr-mac de-mac it-mac; do
	install $k; ok "$k: the installer's console has the new system's keymaps" "$(cat $T/console)" "$console"
	ok "$k: the password is what the same keys give at the log-in window" "$(cat $T/password)" "$(pressed $k "$login")"
done
for k in fr-mac nz-mac; do
	DISPLAY=:9 install $k; ok "$k, in Terminal: so it is" "$(cat $T/password)" "$(pressed $k "$login")"
done
[ $fail = 0 ] && echo "INSTALLER KEYBOARD: passed" || echo "INSTALLER KEYBOARD: FAILED"
exit $fail
