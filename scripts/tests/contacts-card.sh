#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Birthdays and new addresses in Contacts' card, in the regions there are (contacts-card.c). The regions are made for the test (minutes, on a busy computer), in
# a folder of its own, or in REGIONS, which is kept for the next time. In the VM:
#   make -C apps/contacts && [REGIONS=FOLDER] scripts/tests/contacts-card.sh
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/contacts-card.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X; rm -rf "${W:?}"' EXIT
Xvfb -displayfd 3 -screen 0 800x600x24 -nolisten tcp 3> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
R=${REGIONS:-$W/regions}; mkdir -p $R
for l in en_NZ en_AU en_GB en_IE en_US en_CA en_ZA en_SG de_DE de_AT de_CH fr_FR fr_BE fr_CH es_ES it_IT it_CH nl_NL nl_BE pt_PT ja_JP; do
	[ -e $R/$l.UTF-8/LC_TIME ] || localedef -i $l -f UTF-8 $R/$l.UTF-8 2>/dev/null
done
P="gtk+-3.0 libsoup-3.0 libxml-2.0 x11"
cc -std=gnu11 -g -Wall -Wextra -I$S/apps/contacts $(pkg-config --cflags $P) -o $W/card $S/scripts/tests/contacts-card.c \
	$(ls $S/apps/contacts/*.o | grep -v '/\(main\|card\|test\|dav-sync-test\)\.o$') $(pkg-config --libs $P $(pkg-config --exists libsecret-1 && echo libsecret-1)) -lm || exit 1
export HOME=$W XDG_RUNTIME_DIR=$W LOCPATH=$R DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 DBUS_SESSION_BUS_ADDRESS=disabled:
unset LANGUAGE WAYLAND_DISPLAY
$W/card
