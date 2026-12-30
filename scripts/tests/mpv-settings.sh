#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# mpv's settings of the system (branding/desktop/mpv.conf), with a real mpv that finds them where it does on a Mac, and a person's
# own beside them. mpv understands every line. H.264 leaves out the smoothing of the pictures nobody refers to, and only that; a
# person's own mpv.conf has it whole again; MPEG-2, VP9 and VP8 are the same picture for picture, whatever that setting says.
#   scripts/tests/mpv-settings.sh       (in the VM: it needs mpv, ffmpeg and unshare, no screen; a minute)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); M=${MPV:-mpv}
for p in "$M" ffmpeg unshare; do command -v "$p" > /dev/null || { echo "no $p here"; exit 2; }; done
[ -d /etc/mpv ] && unshare -rm true || { echo "needs /etc/mpv and mounts of its own"; exit 2; }
T=$(mktemp -d "${TMPDIR:-/var/tmp}/mpv-settings.XXXXXX") || exit 1; bad=0; trap 'rm -rf "${T:?}"' EXIT
check() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; bad=1; fi; }
mkdir -p "$T/etc" "$T/bare" "$T/home/.config/mpv" "$T/none" "$T/out"; cp "$S/branding/desktop/mpv.conf" "$T/etc/"
unset DISPLAY WAYLAND_DISPLAY XDG_CONFIG_HOME MPV_HOME; cd "$T" || exit 1
film() { ffmpeg -nostdin -v error -f lavfi -i "testsrc2=duration=2:size=320x240:rate=25,noise=alls=12:allf=t:all_seed=5" -pix_fmt yuv420p "$@" || exit 1; }
film -c:v libx264 -preset medium -crf 30 -bf 3 h264.mp4; film -c:v mpeg2video -bf 2 -b:v 700k mpeg2.mpg; film -c:v libvpx -b:v 300k vp8.webm
film -c:v libvpx-vp9 -cpu-used 5 -b:v 200k vp9.webm
# play NAME SYSTEM HOME FILM [OPTION...]: the film's pictures in a folder; their sum, and how many
play() {
	n=$1; sys=$2; home=$3; f=$4; shift 4; rm -rf "$T/out/$n"; mkdir "$T/out/$n"
	HOME="$home" timeout 120 unshare -rm sh -c 'mount --bind "$0" /etc/mpv && exec "$@"' "$sys" "$M" -v --vo=image --vo-image-format=png --vo-image-png-compression=1 \
		--vo-image-outdir="$T/out/$n" --untimed --no-audio "$@" "$T/$f" > "$T/$n.said" 2>&1 || { echo "FAIL  mpv ended with $? ($n)"; bad=1; }
	sum=$(cat "$T/out/$n"/*.png 2> /dev/null | sha256sum | cut -c1-16)-$(ls "$T/out/$n" | wc -l)
}
B="$T/bare"; Y="$T/etc"; H="$T/home"; N="$T/none"
play whole "$B" "$N" h264.mp4; whole=$sum; play nonref "$B" "$N" h264.mp4 --vd-lavc-skiploopfilter=nonref; nonref=$sum
check "without settings, H.264 whole and without the smoothing aren't the same (50 pictures each: $whole, $nonref)" '[ "$whole" != "$nonref" ] && [ "${whole#*-}" = 50 ] && [ "${nonref#*-}" = 50 ]'
play system "$Y" "$N" h264.mp4
want=$(grep -c '^[a-z]' "$S/branding/desktop/mpv.conf"); got=$(grep "Setting option" "$T/system.said" | grep -c "(flags = 4)")
check "mpv reads the system's settings, and understands each line ($got of $want)" '[ "$got" = "$want" ] && ! grep -E "^Error|Error parsing|/etc/mpv/mpv.conf:[0-9]" "$T/system.said"'
check "with the system's settings: H.264 without the smoothing of the pictures nobody refers to ($sum)" '[ "$sum" = "$nonref" ]'
d=0; for i in "$T/out/whole"/*.png; do cmp -s "$i" "$T/out/system/${i##*/}" || d=$((d + 1)); done
check "...which are some of them, not all ($d of 50)" '[ $d -gt 5 ] && [ $d -lt 45 ]'
for v in default none; do
	echo "vd-lavc-skiploopfilter=$v" > "$H/.config/mpv/mpv.conf"; play own "$Y" "$H" h264.mp4
	check "a person's own mpv.conf wins ($v): the whole picture" '[ "$sum" = "$whole" ]'
done
play line "$Y" "$N" h264.mp4 --vd-lavc-skiploopfilter=default; check "so does the command line" '[ "$sum" = "$whole" ]'
for f in mpeg2.mpg vp8.webm vp9.webm; do
	play a "$B" "$N" $f; a=$sum; play b "$Y" "$N" $f; check "$f: the same pictures with and without the system's settings ($a)" '[ "$a" = "$sum" ] && [ "${a#*-}" -ge 49 ]'
done
exit $bad
