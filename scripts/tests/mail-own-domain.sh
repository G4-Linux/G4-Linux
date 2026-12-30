#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# An address at one's own domain, whose mail a hosting company keeps: Mail finds the company's servers by where the domain's mail
# goes. Its own code (cut out of apps/mail/account.c) with make-believe names, in the build VM.
#   scripts/tests/mail-own-domain.sh [ACCOUNT.C]      (another account.c, an older one, to see it fail)
. "$(dirname "$0")/own-screen.sh"; own_folder mail-own-domain; trap own_end EXIT
A=${1:-$OWN_ROOT/apps/mail/account.c}
sed -n '/^static char \*base_domain(/,/^}/p' "$A" > "$T/find.inc"
awk '/^\/\* A host that may be the one/ || /^static void guess_servers\(/ { on = 1 } on { print } /^gboolean autoconfig_find\(/ { last = 1 } last && /^}/ { exit }' "$A" >> "$T/find.inc"
grep -q autoconfig_find "$T/find.inc" || { echo "the code isn't there any more"; exit 2; }
gcc -std=gnu11 -Wall -I"$T" -o "$T/t" "$OWN_ROOT/scripts/tests/mail-own-domain.c" $(pkg-config --cflags --libs gio-2.0) || exit 2
"$T/t" 2> "$T/log"; r=$?; grep -m3 CRITICAL "$T/log" && r=1; exit $r
