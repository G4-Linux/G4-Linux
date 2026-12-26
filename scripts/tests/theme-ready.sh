#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The theme's rules ready-made (gtk-ready-theme, in GTK by our patch 0013): a program must get the very rules it gets when it reads
# the theme itself; also with another accent, more contrast, a damaged file or an old one. And the hook that writes the file after
# an install (branding/system/portage-bashrc).
#   scripts/tests/theme-ready.sh      in the forge VM (gcc, GTK 3 with the patch, Xvfb, python3); needs no root
#   TOOL=.../gtk-ready-theme GTK_LIBS=FOLDER      another GTK than the installed one
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); T=$(mktemp -d "${TMPDIR:-/var/tmp}/theme-ready.XXXXXX") || exit 1; X=; trap '[ -z "$X" ] || kill "$X"; rm -rf "${T:?}"' EXIT
f=0; ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
c=$T/usr/share/themes/G4/gtk-3.0; mkdir -p "${c%/*}" "$T/bin" "$T/home"; cp -r "$S/branding/desktop/theme/gtk-3.0" "$c"

# the hook, with a tool that only says that it ran
printf '#!/bin/sh\necho "$1" >> "%s/ran"\n[ ! -e "%s/fails" ] || exit 1\necho made > "$1.ready"\n' "$T" "$T" > "$T/bin/gtk-ready-theme"; chmod +x "$T/bin/gtk-ready-theme"
hook() { ( PATH=$T/bin:$PATH; ROOT=${1:-/}; G4_ROOT=$T; . "$S/branding/system/portage-bashrc"; post_pkg_postinst ); }; ran() { wc -l < "$T/ran" 2>/dev/null || echo 0; }
hook; ok "after an install: made, and readable for everybody" '[ "$(ran)" = 1 ] && [ "$(cat "$T/ran")" = "$c/base.css" ] && [ "$(stat -c %a "$c/base.css.ready")" = 644 ]'
hook; ok "after the next one: nothing done" '[ "$(ran)" = 1 ]'
echo "/* */" >> "$c/widgets.css"; hook; ok "the theme changed: made again" '[ "$(ran)" = 2 ]'
echo "# " >> "$T/bin/gtk-ready-theme"; hook; ok "GTK changed: made again" '[ "$(ran)" = 3 ]'
rm "$c/base.css.ready"; hook; ok "it's gone: made again" '[ "$(ran)" = 4 ]'
echo "/* */" >> "$c/widgets.css"; touch "$T/fails"; hook; ok "it can't be made: the install ends well, and no old one stays" '[ '$?' = 0 ] && [ ! -e "$c/base.css.ready" ]'; rm "$T/fails"
hook; ok "and the next package makes up for it" '[ -s "$c/base.css.ready" ]'; n=$(ran); echo "/* */" >> "$c/widgets.css"; hook /mnt/other; ok "an install into another root (the image's build): nothing" '[ "$(ran)" = "$n" ]'
hook; printf '#!/bin/sh\nkill -SEGV $$\n' > "$T/bin/gtk-ready-theme"; hook; ok "it crashes: the install ends well, no file" '[ '$?' = 0 ] && [ ! -e "$c/base.css.ready" ]'
printf '#!/bin/sh\nsleep 20\n' > "$T/bin/gtk-ready-theme"; printf '#!/bin/sh\n[ "$1 $3" = "-k 60" ] || exit 9\nshift 3; exec /usr/bin/timeout -k 1 1 "$@"\n' > "$T/bin/timeout"; chmod +x "$T/bin/timeout"; s=$SECONDS; hook; ok "it never ends: stopped (here after a second), the install ends well, no file" '[ '$?' = 0 ] && [ $((SECONDS - s)) -lt 10 ] && [ ! -e "$c/base.css.ready" ]'
chmod a-w "$c"; hook; ok "it can't write there: the install ends well" '[ '$?' = 0 ]'; chmod u+w "$c"; rm "$T/bin/timeout"
echo x > "$c/base.css.ready"; mv "$T/bin/gtk-ready-theme" "$T/tool"; hook; ok "a GTK without the tool: the file goes, the theme stays" '[ '$?' = 0 ] && [ ! -e "$c/base.css.ready" ] && [ -f "$c/base.css" ]'; mv "$T/tool" "$T/bin/gtk-ready-theme"
echo x > "$c/base.css.ready"; rm -r "$c"/*.css "$c/assets"; hook; ok "the theme is taken away: the file goes too, and the folders with it" '[ '$?' = 0 ] && [ ! -e "$T/usr/share/themes" ]'
rm -rf "${c:?}" "$T/bin"; mkdir -p "${c%/*}"; cp -r "$S/branding/desktop/theme/gtk-3.0" "$c"

# the rules, with the real one
TOOL=${TOOL:-$(command -v gtk-ready-theme)}; [ -x "$TOOL" ] || { echo "FAIL  no gtk-ready-theme here (TOOL=)"; exit 1; }
gcc -O1 -o "$T/rules" "$S/scripts/tests/theme-ready.c" $(pkg-config --cflags --libs gtk+-3.0) || exit 1
exec 8> "$T/display"; Xvfb -displayfd 8 -screen 0 320x240x24 -nolisten tcp > /dev/null 2>&1 < /dev/null & X=$!; for i in $(seq 100); do [ -s "$T/display" ] && break; sleep .1; done; DISPLAY=:$(cat "$T/display"); export DISPLAY
home() { mkdir -p "$T/usr/share/themes/$1/gtk-3.0"; { printf '@import url("%s/colors-%s.css");\n@import url("%s/base.css");\n@define-color g4_accent #ff8800;\n' "$c" "$2" "$c"; cat; } > "$T/usr/share/themes/$1/gtk-3.0/gtk.css"; }
home Accent dark < /dev/null; home Contrast light <<'C'
*:focus, .g4-sidebar row:focus, .g4-sidebar row:selected:focus, treeview.view:focus {
  outline-color: @g4_text; outline-style: solid; outline-width: 2px; outline-offset: -2px; }
button.titlebutton, #none > box:first-child label { color: @g4_text; }
C
# (which of two selectors that say the same comes first depends on the numbers a program gives the names: put in one order)
rules() { env HOME="$T/home" XDG_DATA_DIRS="$T/usr/share" NO_AT_BRIDGE=1 ${GTK_LIBS:+LD_LIBRARY_PATH=$GTK_LIBS} GSETTINGS_BACKEND=memory "$T/rules" "$@" 2>/dev/null | python3 -I -c '
import re, sys
part = lambda m: "".join(sorted(re.findall(r"[.:#]?[^.:#()]+(?:\([^)]*\))?|\*", m), key=lambda x: (x[0] in ".:#", x)))
for l in sys.stdin:
    if l[:1] not in " \t}@\n" and l.rstrip()[-1:] in ("{", ","):
        l = " ".join(x if x in (">", "+", "~") else part(x) for x in l.rstrip()[:-1].split()) + l.rstrip()[-1] + "\n"
    sys.stdout.write(l)'; }
all() { for t in G4 "G4 dark" Accent Contrast; do rules $t > "$T/$1.${t// /-}"; done; }; alike() { for t in G4 G4-dark Accent Contrast; do [ "$(wc -l < "$T/$1.$t")" -gt 10000 ] && cmp -s "$T/$1.$t" "$T/$2.$t" || return 1; done; }
all without; "$TOOL" "$c/base.css"; ok "the tool writes the file" '[ '$?' = 0 ] && [ -s "$c/base.css.ready" ]'; cp "$c/base.css.ready" "$T/good"
all with; ok "light, dark, another accent, more contrast: every rule the same" 'alike without with'
if command -v strace > /dev/null; then ok "and it's used" '[ "$(export ${GTK_LIBS:+LD_LIBRARY_PATH=$GTK_LIBS}; HOME=$T/home XDG_DATA_DIRS=$T/usr/share strace -f -e trace=openat "$T/rules" G4 2>&1 >/dev/null | grep -c "base.css.ready\".* = [0-9]")" -ge 1 ]'; fi
"$TOOL" "$c/base.css"; ok "written again: the same file" 'cmp -s "$c/base.css.ready" "$T/good"'
for k in 0 7 52 4096 100000; do head -c $k "$T/good" > "$c/base.css.ready"; rules G4 > "$T/x"; ok "only $k bytes of it: the theme is read as before" 'cmp -s "$T/x" "$T/without.G4"'; done
for k in 0 4 16 60 5000 90000; do cp "$T/good" "$c/base.css.ready"; printf '\377\377\377\177' | dd of="$c/base.css.ready" bs=1 seek=$k conv=notrunc 2>/dev/null; rules G4 > "$T/x"; ok "another number at $k: the same" 'cmp -s "$T/x" "$T/without.G4"'; done
cp "$T/good" "$c/base.css.ready"; sed -i 's/@g4_text;/@g4_accent;/' "$c/widgets.css" "$c/base.css"; rules G4 > "$T/x"; rm "$c/base.css.ready"; rules G4 > "$T/y"; ok "the theme changed since: read as it is now" 'cmp -s "$T/x" "$T/y" && ! cmp -s "$T/x" "$T/without.G4"'
printf 'button:nonsense { color: red; }\n' > "$T/wrong.css"; "$TOOL" "$T/wrong.css" 2>/dev/null; ok "a theme with a mistake: no file, and it says so" '[ '$?' = 1 ] && [ ! -e "$T/wrong.css.ready" ]'
[ $f = 0 ] && echo "all passed" || { echo "$f failed"; exit 1; }
