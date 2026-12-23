#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build every G4 Linux app natively in the forge VM (x86-64) for the launch site's
# screenshots: each app copied from this tree into ~/work/site27/build/APP (G4SITE_BUILD) and made there
# (niced; nothing in the tree changes). Run in the VM:
#   bin/forge run site/tasman/tools/build-apps.sh [APP...]
#   ...build-apps.sh copy [APP...]    only the copying; with G4SITE_COPIED=1 a run then only builds, so that several can
#                                     build side by side, each its own programs (final.py)
set -u
. "$(dirname "$0")/repo.sh"      # (REPO)
SRC=${G4SITE_SRC:-$REPO}    # (or a private copy with patches not in this tree yet)
B=${G4SITE_BUILD:-${G4SITE_TMP:-$HOME/work/site27}/build}
HERE=$(cd "$(dirname "$0")" && pwd)
J=${G4SITE_JOBS:-3}
mkdir -p $B
COPY=; [ "${1:-}" = copy ] && { COPY=only; shift; }
ASKED="$*"
# (dav, words and play are only sources that others build with, beside them: first)
APPS="${ASKED:-dav words play activity archive books calculator calendar console contacts dictionary diskutil files fontbook guide keychain lathe mail music notes passwords photos pictures podcasts reminders savers settings setup stickies terminal text today videos voicememos wm lock backups camera scan}"
# (All of them copied before the first is built: Calendar takes in Reminders' lists and the keychain, and others the keychain,
# if they're beside it, and does without, saying nothing, if they aren't.)
[ -n "${G4SITE_COPIED:-}" ] || for a in $APPS; do
	case $a in browser|help|shell) continue ;; esac
	[ -d $SRC/apps/$a ] && rm -rf "${B:?}/$a" && mkdir -p $B/$a && cp -a $SRC/apps/$a/. $B/$a/
done
[ "$COPY" != only ] || { echo "copied"; exit 0; }
for a in $APPS; do
	case $a in browser|help|shell) continue ;; esac
	[ -d $SRC/apps/$a ] || { echo "$a: not in this source"; continue; }      # (one that isn't in the release)
	# (the locker finds its lock screen, g4-lock-ui, beside it, not installed in /usr/libexec/g4-lock: without it,
	# the plain screen of last resort is all there is to see)
	# (the spelling words, from the same English dictionaries as the disc's: G4SITE_DICT, their oxt)
	# (or, on a finished disc's files, the disc's own copy of them)
	if [ $a = words ] && [ -n "${G4SITE_DISC:-}" ] && [ -f $G4SITE_ROOT/usr/share/hunspell/en_GB.dic ]; then
		(cd $B/words && make words DICT=$G4SITE_ROOT/usr/share/hunspell > build.log 2>&1); [ -s $B/words/words ] || echo "words: not made"
	elif [ $a = words ]; then
		o=${G4SITE_DICT:-$(ls $HOME/work/distfiles/dict-en-*.oxt 2>/dev/null | tail -n 1)}
		[ -f "$o" ] && mkdir $B/words/oxt && (cd $B/words && python3 -c 'import sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
[z.extract(n, "oxt") for n in z.namelist() if n.startswith("en_")]' "$o" && make words DICT=$B/words/oxt > build.log 2>&1); rm -rf "${B:?}/words/oxt"
		[ -s $B/words/words ] || echo "words: not made ($o)"
	fi
	case $a in dav|words|play) continue ;; esac
	x=; [ $a = lock ] && x="LIBEXECDIR=$B/lock"
	# (Camera's test picture is a photograph, G4SITE_CAMERA's, for the picture of its window: no camera is looked for)
	if [ $a = camera ]; then
		python3 - $B/camera/source.c <<'PY' || echo "camera: its test picture changed: update build-apps.sh"
import sys
p = sys.argv[1]; t = open(p).read(); at = "static void paint(Pic *p, guint n)\n{\n"
if t.count(at) != 1 or '_("Test Camera")' not in t: sys.exit(1)
t = t.replace(at, at + """\tconst char *name = g_getenv("G4SITE_CAMERA");
\tFILE *photo = name ? fopen(name, "rb") : NULL;
\tif (photo) {
\t\tfor (gsize i = 0; i < (gsize)p->w * p->h; i++) {
\t\t\tint r = getc(photo), g = getc(photo), b = getc(photo);
\t\t\tp->px[i] = (guint32)(r & 255) << 16 | (guint32)(g & 255) << 8 | (guint32)(b & 255);
\t\t}
\t\tfclose(photo);
\t\treturn;
\t}
""").replace('_("Test Camera")', '_("USB Camera")')
open(p, "w").write(("" if "<stdio.h>" in t else "#include <stdio.h>\n") + t)
PY
	fi
	# (Music at twice the size: its visualiser's OpenGL is given the window's real pixels, which are its own on a G4's screen;
	# and its CD's line says the folder that the picture's person has, G4SITE_MUSIC, not this one's here)
	if [ $a = music ]; then
		sed -i '/^static void present_gl/,/^}/s|^\tglViewport(0, 0, W, H);|\tglViewport(0, 0, W * gtk_widget_get_scale_factor(s->area), H * gtk_widget_get_scale_factor(s->area));|' $B/music/visual/view.c
		sed -i 's|"Imports into %s as %s.", folders\[0\],|"Imports into %s as %s.", g_getenv("G4SITE_MUSIC") ? g_getenv("G4SITE_MUSIC") : folders[0],|' $B/music/cd.c
		grep -q 'glViewport(0, 0, W \* gtk_widget_get_scale_factor' $B/music/visual/view.c && grep -q G4SITE_MUSIC $B/music/cd.c || echo "music: its visualiser or its CD's line changed: update build-apps.sh"
	fi
	# (the icons in each colour are the disc's, G4SITE_ROOT's, not this machine's)
	if [ $a = settings ] && [ -n "${G4SITE_ROOT:-}" ]; then
		sed -i "s|g_strdup_printf(\"/usr/share/icons/%s/index.theme\", name)|g_strdup_printf(\"$G4SITE_ROOT/usr/share/icons/%s/index.theme\", name)|" $B/settings/appearance.c
		grep -q "$G4SITE_ROOT/usr/share/icons/%s/index.theme" $B/settings/appearance.c || echo "settings: where it looks for icons changed: update build-apps.sh"
	fi
	# (the small pictures these make once and keep, sharp on the 2x screen too)
	case $a in files|photos|music) python3 -B $HERE/sharp2x.py $a $B/$a > /dev/null || echo "$a: sharpness changed: update sharp2x.py" ;; esac
	(cd $B/$a && make clean > /dev/null 2>&1; nice -n 10 make -j$J $x > build.log 2>&1); rc=$?
	printf '%-12s exit=%d warnings=%s\n' $a $rc "$(grep -c -E 'warning|error' $B/$a/build.log)"
	# (Disk Utility's own test build, for the picture of its Burn sheet: a drive that's only a file, of no maker)
	if [ $a = diskutil ]; then
		sed -i -e 's|g_strdup("MATSHITA")|NULL|' -e 's|g_strdup("CD-RW CW-8124")|NULL|' $B/diskutil/model.c
		(cd $B/diskutil && nice -n 10 make -j$J test > test-build.log 2>&1) || echo "diskutil: its test build failed"
	fi
done
# The browser, Help and the shell (menu bar, Dock, compositor, welcome, store, sysinfo).
for d in browser help shell; do
	[ -n "$ASKED" ] && ! echo " $ASKED " | grep -q " $d " && continue      # (only the ones asked for, if any were)
	rm -rf "${B:?}/$d" && mkdir -p $B/$d && cp -a $SRC/$d/. $B/$d/
	# (the blocker's compiled lists read from the build folder, not where the package installs them,
	# so the blocker is on in the screenshots as it is on a G4)
	if [ $d = browser ]; then
		sed -i "s|^#define FILTERS \"/usr/share/g4-browser/filters\"|#define FILTERS \"$B/browser/filters\"|" $B/browser/g4-browser.c
		grep -q "^#define FILTERS \"$B/browser/filters\"" $B/browser/g4-browser.c || echo "browser: FILTERS changed: update build-apps.sh"
	fi
	# (Help's session from a folder here, never the VM's own /var/lib/g4-help: shoot-extra.sh help writes one)
	if [ $d = help ]; then
		sed -i "s|^#define STATE_DIR \"/var/lib/g4-help\"|#define STATE_DIR \"$B/help/state\"|" $B/help/g4-help.c
		grep -q "^#define STATE_DIR \"$B/help/state\"" $B/help/g4-help.c || echo "help: STATE_DIR changed: update build-apps.sh"
	fi
	(cd $B/$d && nice -n 10 make -j$J > build.log 2>&1); rc=$?
	printf '%-12s exit=%d warnings=%s\n' $d $rc "$(grep -c -E 'warning|error' $B/$d/build.log)"
done
[ -n "$ASKED" ] && [ -x $B/vmshot ] || gcc -O1 -o $B/vmshot $SRC/scripts/tests/vmshot.c $(pkg-config --cflags --libs gtk+-3.0) && echo vmshot ok
# (and the compositor's own copy for the 2x screen)
[ -n "$ASKED" ] || { $HERE/comp2x.sh > /dev/null && echo comp2x ok || echo "comp2x: not made"; }
