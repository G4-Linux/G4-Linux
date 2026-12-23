#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The system files the screenshots' programs look for (icons, fonts, G4 Linux's own data), as a public
# G4 Linux 27 has them, in a folder of their own: G4 Linux's icon set from the finished archive that
# forge/icons.sh makes (the one the disc gets), the fonts and hicolor from the build root (read only, by
# links), and /usr/share/g4linux without anything only a personal build has. In the forge VM, once:
#   bin/forge run site/tasman/tools/setup-root.sh          -> ~/work/site27/root (G4SITE_ROOT)
set -euo pipefail
R=${G4SITE_ROOT:-$HOME/work/site27/root}
BR=$HOME/work/buildroot-ppc
. "$(dirname "$0")/repo.sh"      # (REPO)
A=${G4SITE_ICONS:-$HOME/work/distfiles/$(basename "$(ls $REPO/overlay/g4linux/icons/icons-*.ebuild | sort -V | tail -n 1)" .ebuild | sed 's/^/g4-/').tar.xz}
[ -s "$A" ] || { echo "no icons: $A (forge/icons.sh makes them)"; exit 1; }
[ ! -e "$R" ] || { echo "$R is there already"; exit 1; }
mkdir -p "$R/unpack" "$R/usr/share/icons" "$R/usr/share/g4linux"
tar -xJf "$A" -C "$R/unpack"
mv "$R"/unpack/g4-icons/usr/share/icons/* "$R/usr/share/icons/"
for d in hicolor Adwaita; do ln -s "$BR/usr/share/icons/$d" "$R/usr/share/icons/$d"; done
ln -s "$BR/usr/share/fonts" "$R/usr/share/fonts"
# (its icons here are the archive's alone, and no wallpapers: the shots put this tree's there)
for d in "$BR"/usr/share/g4linux/*; do
	case ${d##*/} in icons|wallpapers|shell|store) continue ;; esac
	ln -s "$d" "$R/usr/share/g4linux/"
done
mv "$R/unpack/g4-icons/usr/share/g4linux/icons" "$R/usr/share/g4linux/icons"
for t in "$R"/usr/share/icons/{WhiteSur,WhiteSur-dark,G4-Set,G4-Accent-*,G4-Tint-*}; do
	[ -d "$t" ] && [ ! -L "$t" ] && gtk-update-icon-cache -q -f -t "$t"
done
ls "$R/usr/share/icons" "$R/usr/share/g4linux" "$R/usr/share/g4linux/icons"; du -sh "$R"
