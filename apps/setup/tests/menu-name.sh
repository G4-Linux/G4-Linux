#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: menu-name.sh. The Setup Assistant's pages after the first login: the menu bar (it comes in front of them
# with the pointer at the top of the screen) calls it what it's called, which it has from the assistant's program file.
# That file is hidden: Applications, Launchpad and Search don't have it. The shell itself is asked (menu-name.c).
# A screen, a bus and a home of its own (scripts/tests/own-screen.sh); the assistant changes nothing (G4_SETUP_DRY).
set -u; SRC=$(cd "$(dirname "$0")/.." && pwd); ROOT=$(cd "$SRC/../.." && pwd); . "$ROOT/scripts/tests/own-screen.sh"
own_folder menuname; trap own_end EXIT
R=$T/root F=$T/root/usr/share/applications/g4-setup-assistant.desktop
cp -r "$SRC" "$T/setup"; cp -r "$ROOT/shell" "$T/shell"; cp "$SRC/tests/menu-name.c" "$T/shell/"
sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$OWN_BR/usr/share/g4linux\"|" "$T/shell/g4-shell.c"
{ make -s -C "$T/setup" DESTDIR="$R" CFLAGS=-O1 install &&
	gcc -O1 -std=gnu11 -w -o "$T/shell/try" "$T/shell/menu-name.c" $(pkg-config --cflags --libs gtk+-3.0 alsa x11 xcomposite xext xrandr xi) -lm
} > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }
own_screen
export XDG_DATA_DIRS=$R/usr/share:$XDG_DATA_DIRS G4_APPLICATIONS=$R/Applications G4_ROOT=$R
# (a program file whose program isn't there doesn't count, and here it's under $R)
[ ! -e "$F" ] || sed -i "s|^Exec=/|Exec=$R/|" "$F"

# The programs there are, with one of G4 Linux's own among them, after g4-applications-sync has been round.
programs() {
	mkdir -p "$R/Applications/Utilities"; cp "$ROOT/branding/desktop/applications/Calculator.desktop" "$R/Applications/"
	sh "$ROOT/branding/system/g4-applications-sync" > /dev/null; "$T/shell/try" --programs 2>> "$T/shell.log" | grep -x ".*: \($1\)" | sort | uniq | paste -sd, -
}
ok "in Applications, and in Search and Launchpad" "$(programs 'Calculator\|Setup Assistant')" "applications: Calculator,search: Calculator"
cp "$F" "$T/hidden" 2>/dev/null; sed -i '/^NoDisplay/d' "$F" 2>/dev/null
ok "...were it not hidden (these looks would see it)" "$(programs 'Setup Assistant')" "applications: Setup Assistant,search: Setup Assistant"
cp "$T/hidden" "$F" 2>/dev/null
ok "...hidden again" "$(programs 'Calculator\|Setup Assistant')" "applications: Calculator,search: Calculator"

"$T/shell/try" > "$T/bar" 2>> "$T/shell.log" < /dev/null & own_started $!
for i in $(seq 300); do [ -n "$(xdotool search --onlyvisible --name '^menubar$' 2>/dev/null)" ] && break; sleep .1; done; sleep 1
export G4_SETUP_DRY=1 G4_SETUP_ONLINE=1 G4_SETUP_ROOT=$R G4_SETUP_DATA=$OWN_BR/usr/share/g4linux G4_SETUP_SAY_PAGE=1
"$R/usr/libexec/g4linux/g4-setup-assistant" --user --page appearance > "$T/assistant.log" 2>&1 < /dev/null & own_started $!
own_shown g4-setup-assistant 3
ok "the assistant is at" "$(grep '^page: ' "$T/assistant.log" | tail -n 1)" "page: appearance"
ok "in front, by the menu bar" "$(tail -n 1 "$T/bar")" "bar: Setup Assistant"
xdotool mousemove 600 300; sleep .3; xdotool mousemove 600 0; sleep 2; [ -z "${SHOT:-}" ] || own_shot "$SHOT"
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
