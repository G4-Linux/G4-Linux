#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The files and folders that branding has made at each start (g4linux.tmpfiles), by the real systemd-tmpfiles in a folder:
# there afterwards, with the right owner and mode, and what's in them already stays.
#   scripts/tests/tmpfiles.sh        (in the VM; sudo, for the owners)
set -u
cd "$(dirname "$0")/../.." || exit 2
command -v systemd-tmpfiles > /dev/null || { echo "no systemd-tmpfiles here"; exit 2; }
T=$(mktemp -d /var/tmp/tmpfiles.XXXXXX); fail=0; trap 'sudo rm -r "${T:?}"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
mkdir -p "$T"/{etc,run,usr/local,usr/lib/tmpfiles.d,var/log}; chmod 755 "$T"
echo 'root:x:0:0:root:/root:/bin/sh' > "$T/etc/passwd"; printf 'root:x:0:\nutmp:x:406:\npolkitd:x:102:\n' > "$T/etc/group"
cp branding/system/g4linux.tmpfiles "$T/usr/lib/tmpfiles.d/g4linux.conf"; sudo chown -R 0:0 "$T"
make() { sudo systemd-tmpfiles --root="$T" --create ${1:-} g4linux.conf; }
is() { (cd "$T" && sudo stat -c '%F %a %u:%g' "$1"); }
make --boot; ok "it ends well" $? 0
ok "btmp" "$(is var/log/btmp)" "regular empty file 600 0:406"
for d in run usr/local/share; do ok "/$d/polkit-1/rules.d" "$(is $d/polkit-1/rules.d)" "directory 750 0:102"; ok "the folder it's in" "$(is $d/polkit-1)" "directory 755 0:0"; done
echo failed | sudo tee "$T/var/log/btmp" > /dev/null; echo '//' | sudo tee "$T/usr/local/share/polkit-1/rules.d/10-mine.rules" > /dev/null
make; ok "again, as with the package's next update" $? 0
ok "what was in btmp stays" "$(sudo cat "$T/var/log/btmp")" failed; ok "somebody's own rule too" "$(sudo cat "$T/usr/local/share/polkit-1/rules.d/10-mine.rules")" //
exit $fail
