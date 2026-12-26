#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Do our programs pass numbers of the right size to functions with "..." (g_object_set, g_object_get, g_variant_new, gst_structure_new, gtk_list_store_set...)?
# The compiler doesn't look. On a G4 a 64-bit number takes two registers, and a double one of another kind: a plain 0 or 20 where one of those is due makes
# everything after it be read from the wrong place, the end mark too, and the program goes on through whatever lies there. On a 64-bit computer nothing of it shows.
# In the forge VM, about ten minutes, in memory:
#   scripts/tests/varargs.sh [COMMIT]     (default HEAD; "-": the files as they are here)
# A plugin for the cross compiler writes down what each call passes, a program asks the libraries of the system image what their properties and signals take
# (under emulation), and compare.py holds one against the other. First planted faults, which have to be found. Ends with 1 if something is passed wrongly, or a source can't be read.
# MAYBE: right or wrong by which object it is: somebody has to look. ALL=1: also what can't be told. KEEP=FOLDER: calls.json and types.txt, for compare.py.
# HEADERS=, SYSTEM=: other folders than the build root and the system image, both only read.
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
if [ "${1:-}" != --in ]; then
	rev=${1:-HEAD}; T=$(mktemp -d "$WORK/varargs.XXXXXX") || exit 2; [ -z "${KEEP:-}" ] || KEEP=$(realpath -m "$KEEP")
	tree() { if [ "$rev" = - ]; then git -C "$ROOT" ls-files -z --cached --others --exclude-standard | tar c -C "$ROOT" --null --ignore-failed-read -T - 2>/dev/null; else git -C "$ROOT" archive "$rev"; fi; }
	tree | sudo -n ALL="${ALL:-}" KEEP="${KEEP:-}" JOBS="${JOBS:-3}" nice -n 19 unshare --mount --pid --fork --kill-child --propagation private bash "$0" --in "$T" "${HEADERS:-$BR}" "${SYSTEM:-$WORK/image-root}" "$(id -u):$(id -g)" "$WORK"; r=$?; rmdir "$T"; exit $r
fi
T=$2 headers=$3 system=$4 me=$5 WORK=$6 H=$ROOT/scripts/tests/varargs
stop() { echo "$*"; exit 2; }
over() { mkdir -p "$T/$1"{,-up,-wk} && mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/$1-up,workdir=$T/$1-wk" "$T/$1" && mount -t proc proc "$T/$1/proc" && mount --rbind /dev "$T/$1/dev"; }
mount -t tmpfs -o size=1500m tmpfs "$T" && mkdir -p "$T"/w/{src,link,types} && tar x -C "$T/w/src" || exit 2
for l in gstreamer-1.0 gobject-2.0 glib-2.0; do cp -L "$system/usr/lib/lib$l.so.0" "$T/w/link/lib$l.so" || stop "No system with GStreamer in $system"; done

echo "== the sources"
over cross "$WORK/crossroot-amd64" && mkdir -p "$T"/cross/{sysroot,w,k} && mount --bind "$headers" "$T/cross/sysroot" && mount -o remount,bind,ro "$T/cross/sysroot" && mount --bind "$T/w" "$T/cross/w" && mount --bind "$H" "$T/cross/k" || exit 2
chroot "$T/cross" /usr/bin/env -i JOBS="$JOBS" HOME=/root PATH=/usr/bin:/bin PKG_CONFIG_LIBDIR=/sysroot/usr/lib/pkgconfig:/sysroot/usr/share/pkgconfig PKG_CONFIG_SYSROOT_DIR=/sysroot bash /k/read.sh || stop "The plugin or its companions can't be built"

echo "== what the libraries' properties and signals take"
# each library by itself, and all of GStreamer's together: one that hangs or falls over when it's asked costs only its own
over sys "$system" && mkdir -p "$T/sys/x" && chmod 1777 "$T/sys/x" && cp "$T/w/props" "$T/sys/x/" || exit 2
( cd "$T/sys/usr/lib" && for l in lib*.so.[0-9]*; do
	case $l in *.so.*.*|*girepository*) continue ;; esac; readelf -dW "$l" 2>/dev/null | grep -qE 'NEEDED.*libgobject|SONAME.*libgobject' || continue
	nm -D --defined-only "$l" 2>/dev/null | awk -v l="$l" '$2 == "T" { sub(/@.*/, "", $3); if ($3 ~ /_get_type$/ && $3 !~ /^(cairo|hb|FT|FC|_|poppler_|gdk_event_get_event|gst_vulkan)/) print l, $3 }'
done ) > "$T/names"
ask() { local n=$1 t=$2; shift 2; chroot --userspec=250:250 "$T/sys" /usr/bin/env -i HOME=/x PATH=/usr/bin QEMU_CPU=$QEMU_CPU GST_REGISTRY=/x/registry GIO_USE_VFS=local ${ELEMENTS:+ELEMENTS=1} timeout -s KILL "$t" /x/props "$@" > "$T/w/types/$n" 2> "$T/said" || echo "   $n wasn't asked to its end: $(tail -1 "$T/said" | cut -c1-150)"; }
grep '^libgst' "$T/names" | ELEMENTS=1 ask gstreamer 900 $(grep -o '^libgst[^ ]*' "$T/names" | sort -u)
for l in $(cut -d' ' -f1 "$T/names" | grep -v '^libgst' | sort -u); do grep "^$l " "$T/names" | ELEMENTS='' ask "$l" 60 "$l"; done
LC_ALL=C sort -u "$T"/w/types/* > "$T/w/types.txt"; n=$(grep -c ^P "$T/w/types.txt"); echo "   $n properties, $(grep -c ^S "$T/w/types.txt") signals"; [ "$n" -gt 5000 ] || stop "FAILED: that's too few to say anything"
[ -z "$KEEP" ] || { mkdir -p "$KEEP" && cp "$T"/w/{calls.json,types.txt,said} "$KEEP/" && chown -R "$me" "$KEEP"; }

echo "== the planted faults"
python3 -I "$H/compare.py" --base / "$T/w/types.txt" "$T/w/faults.json" > "$T/found"
for f in k/faults.c w/faults.cc; do diff <(grep -n '/\* fault' "$H/faults.c" | cut -d: -f1) <(grep -oE "^(WRONG|SIZE)  $f:[0-9]+" "$T/found" | sed 's/.*://' | sort -nu) > "$T/differ" || { cat "$T/differ" "$T/found"; stop "FAILED: the check doesn't find what it should (< missed, > where nothing is wrong)"; }; done; echo "   all found, in C and in C++"

echo "== our programs"
python3 -I "$H/compare.py" ${ALL:+--all} --base /w/src/ "$T/w/types.txt" "$T/w/calls.json"; r=$?
[ ! -s "$T/w/unread" ] || { echo "FAILED: not every source was read to its end (above: $(wc -l < "$T/w/unread"))"; grep -E "^($(sed 's|.*/||' "$T/w/unread" | paste -sd'|')):.*error:" "$T/w/said" | head -5; r=1; }
exit $r
