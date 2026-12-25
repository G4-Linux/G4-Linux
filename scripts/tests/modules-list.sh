#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# GLib's list of its modules: where it's older than one of them, every program loads them all at its start, and an update
# makes it again. Where it isn't, it's left alone. The real g4-setup --update, on a folder with this computer's own
# modules, and what the command gio really loads. In the VM: bin/forge run scripts/tests/modules-list.sh. A few seconds.
set -u
HERE=$(cd "$(dirname "$0")/../.." && pwd); cd "$HERE" || exit 2
M=$(pkg-config --variable=giomoduledir gio-2.0) Q=$(pkg-config --variable=gio_querymodules gio-2.0); [ -x "$Q" ] && ls "$M"/*.so > /dev/null 2>&1 || { echo "no modules here"; exit 2; }
T=$(mktemp -d /var/tmp/modules-list.XXXXXX); fail=0; trap 'rm -r "${T:?}"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1 (got '$2', wanted '$3')"; fail=1; fi; }
grep -v 'run as root' branding/system/g4-setup > "$T/g4-setup"          # (it writes only under $T here)
D=$T/mac d=$T/mac/usr/lib/gio/modules; mkdir -p "$D"/{etc/conf.d,var/tmp,usr/share/g4linux} "$d"; cp -r branding/system "$D/usr/share/g4linux/"
mkdir "$T/bin"; cat > "$T/bin/chroot" <<-X          # (gio-querymodules is this computer's: the folder has no system to run it in)
	#!/bin/sh
	r=\$1; shift; [ "\$1" = gio-querymodules ] && exec "$Q" "\$r\$2"; exit 0
X
chmod +x "$T/bin/chroot"
update() { PATH=$T/bin:$PATH bash "$T/g4-setup" --root "$D" --update > "$T/said" 2>&1; }
loaded() { GIO_MODULE_DIR=$d LD_DEBUG=files gio info /etc/passwd 2>&1 > /dev/null | grep -c "calling init: $d/"; }
time_of() { stat -c '%z %i' "$d/giomodule.cache"; }
all=$(ls "$M"/*.so | wc -l)
update; ok "no modules: nothing's made" "$(ls "$d" | wc -l)" 0
cp "$M"/*.so "$d/"; "$Q" "$d"; few=$(loaded); was=$(time_of); update
ok "a list made after its modules: left alone" "$(time_of)" "$was"
ok "...a program loads fewer than all" "$([ "$few" -lt "$all" ] && echo yes)" yes
sleep 1.1; for f in "$d"/*.so; do chmod u+w "$f"; done; ok "a list older than its modules: a program loads them all" "$(loaded)" "$all"
update; ok "...after an update, as few as before" "$(loaded)" "$few"
was=$(time_of); update; ok "...and the next update leaves it alone" "$(time_of)" "$was"
sleep 1.1; for f in "$d"/*.so; do chmod u+w "$f"; done; ok "older again" "$(loaded)" "$all"
eval "$(sed -n 's/^\ttouch -c "$T\(.*giomodule.cache\)"$/line=\1/p' installer/g4-install)"; touch -c "$D${line:-/none}"; ok "what the installer does after its copy: as few as before" "$(loaded)" "$few"
echo "== $([ $fail = 0 ] && echo passed || echo failed)"; exit $fail
