#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What a Mac's owner has changed in the settings files G4 Linux provides stays after an update; a file nobody
# has changed (any version there has ever been, or a package's plain one) gets the new default.
# The real g4-setup --update, on a folder.
#   scripts/tests/owners-settings.sh [TREE]      (default: this one; an older copy, to see it fail)
HERE=$(cd "$(dirname "$0")/../.." && pwd); cd "${1:-$HERE}" || exit 2
T=$(mktemp -d /var/tmp/owners-settings.XXXXXX); fail=0; trap 'rm -r "${T:?}"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
grep -v 'run as root' branding/system/g4-setup > "$T/g4-setup"          # (it writes only under $T here)
FILES="60-g4-disk.rules:/etc/udev/rules.d/60-g4-disk.rules nftables.rules:/var/lib/nftables/rules-save iwd.conf:/etc/iwd/main.conf iwd.confd:/etc/conf.d/iwd
	pbbuttonsd.confd:/etc/conf.d/pbbuttonsd bluetooth-main.conf:/etc/bluetooth/main.conf bluealsa.confd:/etc/conf.d/bluealsa
	70-g4-bluetooth.rules:/etc/udev/rules.d/70-g4-bluetooth.rules zram-init.conf:/etc/conf.d/zram-init seedrng.confd:/etc/conf.d/seedrng sudoers:/etc/sudoers.d/10-g4-wheel resolv.conf.tail:/etc/resolv.conf.tail"
ok "these are all the files it puts in place" "$(sed -n 's|^\tput system/\([^ ]*\) \([^ ]*\).*|\1:\2|p' branding/system/g4-setup | sort | xargs)" "$(printf '%s\n' $FILES | sort | xargs)"
new() { # NAME: a Mac with nothing in it but the defaults to be put there
	D=$T/$1; mkdir -p "$D"/{etc/conf.d,usr/share/g4linux,var/db/pkg/net-wireless/iwd-3}; cp -r branding/system "$D/usr/share/g4linux/"; }
update() { bash "$T/g4-setup" --root "$D" --update > "$D/said" 2>&1; }
same() { local f n=0; for f in $FILES; do cmp -s "$D${f#*:}" "branding/system/${f%%:*}" && n=$((n + 1)); done; echo $n; }

new empty; update; ok "a Mac without them gets all twelve" "$(same)" 12
echo old > "$D/etc/hostname"; update; ok "again, with a name: only Bluetooth's file has it" "$(same) $(grep -c '^Name = old$' "$D/etc/bluetooth/main.conf")" "11 1"
# A new default (as an update brings it) arrives where nobody has changed the file, the computer's name in it or not.
for f in $FILES; do echo "# new in this release" >> "$D/usr/share/g4linux/system/${f%%:*}"; done
update; n=0; for f in $FILES; do grep -q '^# new in this release$' "$D${f#*:}" && n=$((n + 1)); done; ok "a new default reaches every unchanged file" "$n" 12

new owner; update
chmod u+w "$D/etc/sudoers.d/10-g4-wheel"; for f in $FILES; do echo "# the owner's own line" >> "$D${f#*:}"; echo "# new in this release" >> "$D/usr/share/g4linux/system/${f%%:*}"; done
chmod 0440 "$D/etc/sudoers.d/10-g4-wheel"; chmod 0600 "$D/etc/iwd/main.conf"; sums() { for f in $FILES; do echo "$(stat -c %a "$D${f#*:}") $(grep -v '^Name = ' "$D${f#*:}" | md5sum)"; done; }
before=$(sums); update; ok "what the owner changed is as it was, all twelve, their modes too" "$(sums)" "$before"
ok "and it says so" "$(grep -c 'kept as it is on this Mac' "$D/said")" 12

# Services: each is given to a Mac once. One its owner took out stays out, one the release brings new comes.
new services; mkdir -p "$D/etc/init.d" "$D/etc/cups"; touch "$D"/etc/init.d/{cupsd,avahi-daemon,nftables}; update
ok "a Mac gets its services" "$(cd "$D/etc/runlevels/default" && echo *)" "avahi-daemon cupsd nftables"
rm "$D/etc/runlevels/default/cupsd"; touch "$D/etc/init.d/cronie"; update
ok "one the owner took out stays out, a new one comes" "$(cd "$D/etc/runlevels/default" && echo *)" "avahi-daemon cronie nftables"

# The firewall comes before Wi-Fi, by one line in nftables' settings; an order of the owner's own stays.
new order; printf 'SAVE_ON_STOP="yes"\n' > "$D/etc/conf.d/nftables"; update; update
ok "the firewall's settings, after two updates" "$(cat "$D/etc/conf.d/nftables")" "$(printf 'SAVE_ON_STOP="no"\nrc_before="iwd"   # G4 Linux')"
printf 'SAVE_ON_STOP="no"\nrc_before="net iwd"\n' > "$D/etc/conf.d/nftables"; update
ok "an order of the owner's own stays" "$(grep -c rc_before "$D/etc/conf.d/nftables") $(tail -n 1 "$D/etc/conf.d/nftables")" '1 rc_before="net iwd"'

new plain; echo 'iwd_args=""' > "$D/etc/conf.d/iwd"; echo "obj /etc/conf.d/iwd $(md5sum < "$D/etc/conf.d/iwd" | cut -d' ' -f1) 1" > "$D/var/db/pkg/net-wireless/iwd-3/CONTENTS"
update; ok "a package's plain file is replaced by ours" "$(same)" 12
new older; mkdir -p "$D/var/lib/nftables"
if git -C "$HERE" rev-parse -q --verify HEAD > /dev/null 2>&1; then
	lost=""; for f in $FILES; do n=${f%%:*}; for c in $(git -C "$HERE" log --format=%h -- "branding/system/$n"); do
		git -C "$HERE" cat-file -e "$c:branding/system/$n" 2> /dev/null || continue
		s=$(git -C "$HERE" show "$c:branding/system/$n" | sed 's/^Name = .*/Name =/' | sha256sum | cut -d' ' -f1)
		grep -qsxF "$s  $n" branding/system/known-defaults || lost="$lost $n($s)"; done; done
	ok "every version there has been is in known-defaults" "$lost" ""
	c=$(git -C "$HERE" log --format=%h -- branding/system/nftables.rules | tail -1); git -C "$HERE" show "$c:branding/system/nftables.rules" > "$D/var/lib/nftables/rules-save"
	update; ok "the first release's firewall gets today's" "$(same)" 12
else echo "      (no history here: the older versions weren't looked at)"; fi
exit $fail
