#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# After an update no question is left over (Portage's ._cfg files) about the files in /etc that G4 Linux provides;
# the files in use stay as they are, an owner's own changes too; and what belongs to other packages keeps its question.
# The real g4-setup --update, on a folder.
#   scripts/tests/settled-files.sh [TREE]      (default: this one; an older copy, to see it fail)
cd "${1:-$(dirname "$0")/../..}" || exit 2
T=$(mktemp -d /var/tmp/settled-files.XXXXXX); fail=0; trap 'rm -r "${T:?}"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
grep -v 'run as root' branding/system/g4-setup > "$T/g4-setup"          # (it writes only under $T here)
E=$T/disc/etc; mkdir -p "$E"/{gtk-3.0,conf.d,ssh,ssl} "$T"/disc/{usr/share/g4linux,var/db/pkg/g4linux/branding-1}
cp -r branding/system "$T/disc/usr/share/g4linux/"
# 27 as it is after its first update: GTK's settings.ini and locale-gen's list beside ours; and iwd's, had it a new one.
cp branding/desktop/settings.ini "$E/gtk-3.0/"; echo 'gtk-theme-name = Adwaita' > "$E/gtk-3.0/._cfg0000_settings.ini"
printf 'dir /etc/gtk-3.0\nobj /etc/gtk-3.0/settings.ini 0123 1\n' > "$T/disc/var/db/pkg/g4linux/branding-1/CONTENTS"
printf 'en_NZ.UTF-8 UTF-8\nC.UTF-8 UTF-8\n' > "$E/locale.gen"; echo '# a list of examples' > "$E/._cfg0000_locale.gen"
echo 'iwd_args=""' > "$E/conf.d/._cfg0001_iwd"
# The owner's: a line of their own in two of those, and a file no one here provides.
echo 'gtk-font-name = Comic Neue 14' >> "$E/gtk-3.0/settings.ini"; echo 'mi_NZ.UTF-8 UTF-8' >> "$E/locale.gen"
echo '# mine' > "$E/ssl/openssl.cnf"; echo '# a new default' > "$E/ssl/._cfg0000_openssl.cnf"
printf 'TapTyping=true\nonBattery_DimTime=300\n' > "$E/pbbuttonsd.cnf"; echo 'onBattery_DimTime=600' > "$E/._cfg0000_pbbuttonsd.cnf"
echo 'Port 2222' > "$E/ssh/sshd_config"; echo '#Port 22' > "$E/ssh/._cfg0000_sshd_config"
sums() { (cd "$E" && md5sum gtk-3.0/settings.ini locale.gen ssl/openssl.cnf ssh/sshd_config ssh/._cfg0000_sshd_config); }
before=$(sums)
bash "$T/g4-setup" --root "$T/disc" --update > "$T/said" 2>&1; ok "g4-setup --update ends well" $? 0
ok "what is still asked about" "$(cd "$E" && find . -name '._cfg*')" ./ssh/._cfg0000_sshd_config
ok "the files in use are as they were" "$(sums)" "$before"
ok "an owner's own time in pbbuttonsd.cnf stays" "$(grep -c '^onBattery_DimTime=300$' "$E/pbbuttonsd.cnf")" 1
exit $fail
