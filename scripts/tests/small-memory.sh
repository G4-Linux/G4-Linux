#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# A Mac with 256 or 384 MB: the session doesn't keep the Today panel in memory or start the effects by
# itself, and has more compressed swap; from 512 MB up nothing changes. On pretend memory sizes: the
# lines are g4-session's and zram-init.conf's own. And that swap at the shutdown.
cd "$(dirname "$0")/../.." || exit 2
T=$(mktemp -d); trap 'rm -r "${T:?}"' EXIT; no=0
is() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got '$2', not '$3'"; no=1; fi; }
S=branding/desktop/g4-session
{ sed -n '/^small_mac=$/,/^\[ "\$memory"/p' $S; grep '^	\[ -z "$small_mac" \] && command -v g4-today' $S | sed 's/start //; s/ > .dev.null.*//'
  echo 'graphics= effects_off='; sed -n '/^if \[ -z "\$effects_off" \]/,/^fi$/p' $S | sed 's/g4-compositor --after-wallpaper &$/g4-compositor/'; } > "$T/part"
for p in g4-today g4-compositor; do printf '#!/bin/sh\necho %s >> "$T/ran"\n' $p > "$T/$p"; chmod 755 "$T/$p"; done
session() {   # session KB [FILE]: what the session starts, on a chip proven for the effects
	echo "MemTotal: $1 kB" > "$T/mem"; rm -rf "${T:?}/home" "$T/ran"; mkdir -p "$T/home/.config/g4linux"; : > "$T/ran"
	[ -z "$2" ] || : > "$T/home/.config/g4linux/$2"
	T=$T G4_MEMINFO=$T/mem HOME=$T/home PATH=$T:$PATH bash -c 'gpu_proven() { return 0; }; . "$T/part"'
	tr '\n' ' ' < "$T/ran"
}
zram() { echo "MemTotal: $1 kB" > "$T/mem"; G4_MEMINFO=$T/mem sh -c '. branding/system/zram-init.conf; echo "$size0"'; }
is "256 MB: neither" "$(session 236912)" ""
is "384 MB: neither" "$(session 368000)" ""
is "256 MB, effects turned on by hand: they start" "$(session 236912 effects-on)" "g4-compositor "
is "512 MB: both, as before" "$(session 499000)" "g4-today g4-compositor "
is "1.25 GB: both, as before" "$(session 1290000)" "g4-today g4-compositor "
is "1.25 GB, effects turned off by hand" "$(session 1290000 no-effects)" "g4-today "
is "compressed swap: 256 MB, three quarters" "$(zram 236912)" 173
is "compressed swap: 512 MB, half as before" "$(zram 499000)" 243
is "compressed swap: 1.25 GB, half as before" "$(zram 1290000)" 629
# OpenRC runs the service's stop with the runlevel's name: no devices, nothing to put away.
devices() { RC_RUNLEVEL=$1 G4_MEMINFO=$T/mem sh -c '. branding/system/zram-init.conf; echo "$num_devices"'; }
is "compressed swap: as the Mac turns off or restarts it's left alone" "$(devices shutdown)" 0
is "compressed swap: at the start it's there" "$(devices boot)" 1
is "compressed swap: for single-user mode it's put away" "$(devices single)" 1
exit $no
