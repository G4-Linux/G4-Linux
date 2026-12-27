#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# How much an update is, said before it begins: "14 programs, 60 MB to download."
#   1. installer/g4-update-needs counts what emerge would install, and leaves out what's fetched already;
#   2. System Settings says it as soon as it's known, asks once for each update, and says nothing it doesn't know.
# (g4-update --needs itself, with a server and signatures: checked-index.sh.) In the build VM, on a screen of its own:
#   scripts/tests/update-size.sh [FOLDER]                 (its pictures go there)
#   LIST=Packages MAC=ROOT LOG=g4-update.log scripts/tests/update-size.sh     and a real update, against what emerge did
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; N="$ROOT/installer/g4-update-needs"
T=$(mktemp -d /var/tmp/update-size.XXXXXX) || exit 2; D=${1:-$T}; X=; A=; bad=0
cleanup() { for p in $A $X; do kill $p 2>/dev/null; done; wait 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
is() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; bad=1; fi; }

# 1. What an update brings.
V=$T/mac/var/db/pkg; F=$T/mac/var/cache/binhost/g4linux
have() { mkdir -p "$V/$1"; echo "${2:-0}" > "$V/$1/SLOT"; echo "${3:-100}" > "$V/$1/BUILD_TIME"; [ -z "${4:-}" ] || echo "$4" > "$V/$1/IDEPEND"; }
offer() { printf 'CPV: %s\nSLOT: %s\nBUILD_TIME: %s\nSIZE: %s\nPATH: p/%s.gpkg.tar\nRDEPEND: %s\n\n' "$1" "${2:-0}" "${3:-100}" "${4:-1000}" "${1//\//--}" "${5:-}" >> "$T/Packages"; }
fresh() { rm -rf "$T/mac"; mkdir -p "$V" "$F/p" "$T/mac/var/lib/portage"; printf 'g4linux/desktop\nsys-kernel/g4linux-kernel\n' > "$T/mac/var/lib/portage/world"; printf 'ARCH: ppc\nURI: http://x\n\n' > "$T/Packages"; }
brings() { G4_ROOT="$T/mac" python3 "$N" "$T/Packages" --list | tr '\n' ' ' | sed 's/ $//'; }
fresh; have g4linux/files-1-r4; have dev-libs/same-2; offer g4linux/files-1-r5; offer dev-libs/same-2; offer app-misc/other-1
is "a newer version, and nothing that isn't installed" "$(brings)" "programs=1 bytes=1000 g4linux/files-1-r5"
fresh; have dev-libs/a-1 0 100; have dev-libs/b-1 0 300; offer dev-libs/a-1 0 200; offer dev-libs/b-1 0 200
is "the same version built anew, whichever is older" "$(brings)" "programs=2 bytes=2000 dev-libs/a-1 dev-libs/b-1"
fresh; have dev-libs/a-1.10; have dev-libs/b-2_p3; offer dev-libs/a-1.9; offer dev-libs/a-1.2; offer dev-libs/b-2_rc4; offer dev-libs/b-2
is "nothing older" "$(brings)" "programs=0 bytes=0 "
fresh; have x11-libs/gtk-3.1 3; offer x11-libs/gtk-3.2 3/24; offer x11-libs/gtk-4.9 4
is "only the slot that's installed" "$(brings)" "programs=1 bytes=1000 x11-libs/gtk-3.2"
fresh; have sys-kernel/g4linux-kernel-7.3.9-r6 7.3.9-r6; offer sys-kernel/g4linux-kernel-7.3.9-r6 7.3.9-r6; offer sys-kernel/g4linux-kernel-7.3.9-r7 7.3.9-r7; offer sys-kernel/g4linux-kernel-smp-7.3.9-r7 7.3.9-r7
is "the newest kernel, of this Mac's kind" "$(brings)" "programs=1 bytes=1000 sys-kernel/g4linux-kernel-7.3.9-r7"
fresh; have g4linux/desktop-1; have a/here-1
offer g4linux/desktop-2 0 1 10 "a/here || ( b/gone a/here ) || ( c/first c/second ) !d/not >=e/new-2:0= f? ( f/on[g] )"
offer c/first-1 0 1 20; offer c/second-1 0 1 40; offer d/not-1 0 1 80; offer e/new-1 0 1 160; offer e/new-3 0 1 320 h/deep; offer f/on-1 0 1 640; offer h/deep-1 0 1 1280
is "what a new version asks for, and what that asks for" "$(brings)" "programs=5 bytes=2270 c/first-1 e/new-3 f/on-1 g4linux/desktop-2 h/deep-1"
fresh; have a/old-1; have a/lib-1; offer a/old-2 0 1 10 ">=a/lib-2"; offer a/lib-2 0 1 20
is "each once" "$(brings)" "programs=2 bytes=30 a/lib-2 a/old-2"
fresh; have sys-libs/glibc-2 0 100 sys-apps/locale-gen; offer sys-libs/glibc-2; offer sys-apps/locale-gen-3 0 1 10 dev-lang/perl; offer dev-lang/perl-5 0 1 20
is "what an installed one asks for to be installed" "$(brings)" "programs=2 bytes=30 dev-lang/perl-5 sys-apps/locale-gen-3"
fresh; have g4linux/personal-1; have sys-firmware/b43-firmware-1; have a/x-1; mkdir "$V/a/-MERGING-y-1"; offer g4linux/personal-2; offer sys-firmware/b43-firmware-2; offer a/y-1
is "not what g4-update leaves alone, nor half an installation" "$(brings)" "programs=0 bytes=0 "
fresh; have a/x-1; have a/y-1; offer a/x-2 0 1 1000; offer a/y-2 0 1 500; head -c 1000 /dev/zero > "$F/p/a--x-2.gpkg.tar"; head -c 499 /dev/zero > "$F/p/a--y-2.gpkg.tar"
is "what's here already isn't fetched again; half of one is" "$(brings)" "programs=2 bytes=500 a/x-2 a/y-2"
if [ -n "${LIST:-}" ]; then
  G4_ROOT="$MAC" python3 "$N" "$LIST" --list | sed 1,2d | sort > "$T/mine"
  grep -aE '^>>> Emerging binary \([0-9]+ of' "$LOG" | sed -E 's/.*\) ([^:]*)::.*/\1/' | sort -u > "$T/emerge"
  is "a real update: the same $(wc -l < "$T/emerge") packages as emerge" "$(diff "$T/mine" "$T/emerge")" ""
fi

# 2. The words in System Settings: every text it puts in a label, written down by a gtk_label_set_text of the test's own.
mkdir -p "$T"/{bin,root/etc/g4linux,home,config/gtk-3.0,run} "$D"; chmod 700 "$T/run"; cp -a "$ROOT/apps/settings" "$T/src"
(cd "$T/src" && make -s g4-settings CFLAGS="-O1" > "$T/build" 2>&1) || { cat "$T/build"; exit 2; }
sed 's/^VERSION_ID=.*/VERSION_ID="2027"/' "$ROOT/branding/system/os-release" > "$T/root/etc/os-release"
cat > "$T/said.c" <<'C'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
void gtk_label_set_text(void *l, const char *t)
{
	static void (*real)(void *, const char *);
	if (!real)
		real = (void (*)(void *, const char *))dlsym(RTLD_NEXT, "gtk_label_set_text");
	FILE *f = fopen(getenv("SAID"), "a");
	for (const char *c = t; f && *c; c++)               /* (a space that doesn't break is a space here) */
		if (*c != '\302' || c[1] != '\240')
			fputc(*c == '\n' ? '|' : *c == '\240' && c[-1] == '\302' ? ' ' : *c, f);
	if (f) { fputc('\n', f); fclose(f); }
	real(l, t);
}
C
gcc -shared -fPIC -o "$T/said.so" "$T/said.c" -ldl || exit 2
cat > "$T/bin/g4-update" <<'U'
#!/bin/bash
echo "$*" >> "$FAKE/asked"
case "$1" in
--status) [ "${2:-}" = --local ] && { printf '[Status]\nthis=27\n'; exit 0; }
	printf '[Status]\nstate=available\nkind=packages\nversion=2027\nshown=27\nrevision=13\nrestart=0\nname=G4 Linux 27 Tasman\nnotes=Notes of the update.\nthis=27\n' ;;
--needs) while [ -e "$FAKE/wait" ]; do sleep .1; done; cat "$FAKE/needs" 2>/dev/null; [ -s "$FAKE/needs" ] ;;
esac
U
chmod 755 "$T/bin/g4-update"; printf '#!/bin/bash\nexit $(cat "$FAKE/code")\n' > "$T/bin/pkexec"; chmod 755 "$T/bin/pkexec"
printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > "$T/config/gtk-3.0/settings.ini"
Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp -noreset 3> "$T/display" > /dev/null 2>&1 & X=$!
for i in $(seq 100); do [ -s "$T/display" ] && break; sleep .2; done; [ -s "$T/display" ] || { echo "Xvfb didn't start"; exit 2; }
BR=${G4_BUILDROOT:-$HOME/work/buildroot-ppc}; unset DBUS_SESSION_BUS_ADDRESS
export DISPLAY=:$(cat "$T/display") HOME=$T/home XDG_CONFIG_HOME=$T/config XDG_CACHE_HOME=$T/home/.cache XDG_RUNTIME_DIR=$T/run XDG_DATA_DIRS=$BR/usr/share:/usr/share LANG=C.UTF-8 \
  NO_AT_BRIDGE=1 GTK_MODULES= G4_SETTINGS_ROOT=$T/root G4_SETTINGS_NO_UNIQUE=1 FAKE=$T SAID=$T/said PATH=$T/bin:$PATH
start() { rm -rf "$T/home/.cache" "$T/asked" "$T/said"; LD_PRELOAD="$T/said.so" "$T/src/g4-settings" update > "$T/log" 2>&1 & A=$!; }
stop() { kill $A 2>/dev/null; wait $A 2>/dev/null; A=; }
said() { for i in $(seq 150); do grep -qF -- "$1" "$T/said" 2>/dev/null && { echo yes; return; }; sleep .2; done; echo no; }
asks() { grep -c -- --needs "$T/asked"; }
U13="G4 Linux 27 update 13 is available: updated packages."
printf 'programs=14\nbytes=60470796\n' > "$T/needs"; touch "$T/wait"; start
is "an update is shown at once, before its size is known" "$(said "$U13|")" yes; sleep 1; import -window root "$D/before.png"
is "...with nothing said about it yet" "$(grep -c "programs" "$T/said")" 0
rm "$T/wait"; is "then how much it is" "$(said "$U13|14 programs, 60.5 MB to download.")" yes; sleep 1; import -window root "$D/after.png"
is "...asked once" "$(asks)" 1
press() { echo "$1" > "$T/code"; : > "$T/said"; xdotool mousemove 485 409 click 1; }
press 126; is "no password given: it's offered as before, its size too" "$(said "$U13|14 programs, 60.5 MB to download.") $(asks)" "yes 1"
stop
one() { printf "$1" > "$T/needs"; start; is "$2" "$(said "$3")" yes; stop; }
one 'programs=1\nbytes=812345\n' "one program" "|1 program, 812.3 kB to download."
one 'programs=3\nbytes=0\n' "all here already" "|3 programs, downloaded already."
one 'programs=3\n' "the download's size isn't known" "|3 programs."
: > "$T/needs"; start; said "$U13|" > /dev/null; sleep 3
is "no answer: nothing about it, and the update is offered all the same" "$(grep -cE "program|download" "$T/said") $(tail -n 40 "$T/said" | grep -cF "Notes of the update." | sed 's/[1-9].*/some/')" "0 some"; stop
[ $bad = 0 ] && echo "update-size: passed" || echo "update-size: FAILED"
exit $bad
