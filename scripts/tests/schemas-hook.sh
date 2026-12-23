#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What runs after each package's install or removal (branding/system/portage-bashrc), for the programs' settings: compiled
# when a package brought or took away some, nothing done otherwise, and the old file whole if it can't be done.
#   scripts/tests/schemas-hook.sh      (needs glib-compile-schemas; its files go in a new folder in ~/work)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"; T=$(mktemp -d "$HOME/work/schemas-hook.XXXXXX") || exit 1; trap 'rm -rf "$T"' EXIT
f=0; ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
command -v glib-compile-schemas >/dev/null || { echo "FAIL  no glib-compile-schemas here"; exit 1; }
d=$T/usr/share/glib-2.0/schemas; mkdir -p "$d" "$T/bin"
schema() { printf '<schemalist><schema id="%s" path="/%s/"><key name="k" type="i"><default>%s</default></key></schema></schemalist>\n' "$1" "$1" "${2:-1}" > "$d/$1.gschema.xml"; }
hook() { ( ROOT=/ G4_ROOT=$T; export G4_ROOT; . "$S/branding/system/portage-bashrc"; "post_pkg_$1" ); }   # (Portage has read the file by then)
id() { stat -c '%i %Y %s' "$d/gschemas.compiled"; }; has() { grep -qa "$1" "$d/gschemas.compiled"; }; clean() { ! ls -d "$d"/.g4new.* >/dev/null 2>&1; }
schema a; glib-compile-schemas "$d"; schema left
hook postinst; ok "one that an earlier install left: compiled at the next package, whatever it is" '[ '$?' = 0 ] && has left && has a && clean'
b=$(id); hook postinst; hook postrm; ok "packages without settings: the file isn't touched" '[ "$(id)" = "$b" ]'
schema b; hook postinst; ok "a package that brings some: compiled" 'has b && [ "$(id)" != "$b" ] && clean'
ok "readable for everybody" '[ "$(stat -c %a "$d/gschemas.compiled")" = 644 ]'
b=$(id); rm "$d/b.gschema.xml"; hook postrm; ok "one that takes them away: compiled without them" '! has "^b$" && ! strings "$d/gschemas.compiled" | grep -qx b && has left && [ "$(id)" != "$b" ]'
cp "$d/gschemas.compiled" "$T/old"; schema c
printf '#!/bin/sh\nfor a; do case $a in --targetdir=*) printf half > "${a#*=}/gschemas.compiled";; esac; done; exit 1\n' > "$T/bin/glib-compile-schemas"; chmod +x "$T/bin/glib-compile-schemas"
( PATH=$T/bin:$PATH; hook postinst ); ok "it fails half-way: the install ends well, the old file is whole, nothing is left lying about" '[ '$?' = 0 ] && cmp -s "$T/old" "$d/gschemas.compiled" && clean'
hook postinst; ok "and the next package makes up for it" 'has c'
b=$(id); ( ROOT=/mnt/other; G4_ROOT=$T; schema d; . "$S/branding/system/portage-bashrc"; post_pkg_postinst ); ok "an install into another root (the image's build): nothing" '[ "$(id)" = "$b" ]'
time hook postinst
[ $f = 0 ] && echo "all passed" || { echo "$f failed"; exit 1; }
