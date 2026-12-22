#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the emulated G4 (emu-install.sh): --probe and its refusals, then the whole install.
GO_ON=1; . /emu/probe.sh
answers "$A" "erase $A $(id_of "$A")" | g4-install --answers 2>&1 | tee /tmp/o | sed -u 's/^/SHOW /'
tail -n 1 /tmp/o | grep -q '^DONE' && pass "installed" || { fail "it didn't finish: $(tail -n 1 /tmp/o)"; tail -n 30 /var/log/g4-install.log | sed 's/^/SHOW log: /'; }
parted -s "$A" unit MiB print | sed 's/^/SHOW /'
[ "$(blkid -o value -s LABEL "$B")" = somebodys ] && pass "the second disk still has its volume" || fail "the second disk's volume has gone"
echo "EMU END"
