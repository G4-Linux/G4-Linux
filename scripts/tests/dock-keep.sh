#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Programs kept in the Dock, and taken out of it: "Keep in Dock" and "Remove from Dock" in an icon's menu, a launcher dropped from the
# Applications folder or a program from Launchpad, what's written of them in dock.conf, and the Dock after the next login: one icon for a
# program and its windows, the folders and the Trash still there, no icon for a program that's been removed. In the build VM, on a screen,
# a bus and a home of its own:
#   scripts/tests/dock-keep.sh [FOLDER]      (its pictures go there; SHELL_SRC=FOLDER: another tree's shell; G4_BUILDROOT: the build root; DARK=1: in Dark)
[ -n "${DOCK_KEEP_BUS:-}" ] || DOCK_KEEP_BUS=1 exec dbus-run-session -- bash "$0" "$@"
cd "$(dirname "$0")/../.." || exit 2
T=$(mktemp -d /var/tmp/dock-keep.XXXXXX) || exit 2; BR=${G4_BUILDROOT:-$HOME/work/buildroot-ppc}; D=${1:-$T}; X=; S=; W=; pass=0 fail=0
cleanup() { for p in $W $S $X; do kill $p 2>/dev/null; done; wait 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
C=$T/home/.config/g4linux; A=$T/Applications
mkdir -p $T/data "$D" $C $T/home/.config/gtk-3.0 $T/home/{Documents,Downloads} $T/share/applications $T/bin $A/Utilities $T/elsewhere; mkdir -m 700 $T/runtime
cp -as $BR/usr/share/g4linux/. $T/data/ 2>/dev/null; cp -a "${SHELL_SRC:-shell}" $T/shell; rm -f $T/data/shell/dock.conf $T/shell/g4-shell; cp $T/shell/dock.conf $T/data/shell/
printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > $T/home/.config/gtk-3.0/settings.ini
printf 'XDG_DOCUMENTS_DIR="$HOME/Documents"\nXDG_DOWNLOAD_DIR="$HOME/Downloads"\n' > $T/home/.config/user-dirs.dirs
touch $C/welcomed; printf '[Dock]\nSize=40\nMagnify=0\n' > $C/dock-size
# The launchers, and programs that only say that they were started
launcher() { printf '[Desktop Entry]\nType=Application\nName=%s\nExec=%s\nIcon=%s\n%s\n' "$2" "$3" "$4" "${5:-}" > "$1"; }
cp "branding/desktop/applications/Utilities/Activity Monitor.desktop" $A/Utilities/; cp branding/desktop/applications/{Files,Calculator}.desktop $A/
launcher "$A/Wizards.desktop" "Wizards" 'sh -c "g4-try-wizards >/dev/null 2>&1"' g4-genre-strategy; cp "$A/Wizards.desktop" $T/share/applications/org.example.TryWizards.desktop
launcher "$A/Brackets.desktop" "Files" "g4-try-files --all %F" text; launcher "$A/List.desktop" "Top [list]" "g4-try-top -d 5" terminal "Terminal=true"
launcher "$T/elsewhere/Stranger.desktop" "Stranger" "g4-try-stranger" text
for p in g4-files g4-activity g4-calculator g4-mail g4-terminal g4-try-files; do printf '#!/bin/sh\necho "%s $*" >> %s/ran\n' $p $T > $T/bin/$p; chmod 755 $T/bin/$p; done
sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" $T/shell/g4-shell.c
make -s -C $T/shell g4-shell CFLAGS="-O1 -g -fsanitize=address -fno-omit-frame-pointer" 2>&1 | grep -E 'warning|error' && exit 2
# Windows, by their program's name: "open NAME CLASS", "shut NAME"; and "along PID LOG": the pointer along the Dock, a step whenever the shell
# (PID) has done with the last, and what its log says the pointer's over ("X NAME", as it changes, then "end")
cat > $T/windows.c <<'C'
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static Display *d; static Window win[20]; static char name[20][40]; static int n;
static int busy(int pid)
{
	char f[40], c = 'S';
	sprintf(f, "/proc/%d/stat", pid);
	FILE *p = fopen(f, "r");
	if (p) { fscanf(p, "%*d %*s %c", &c); fclose(p); }
	return c != 'S' && c != 'Z';
}
int main(void)
{
	d = XOpenDisplay(0);
	for (char line[90], who[40], class[40]; fgets(line, 90, stdin);) {
		int i = 0, pid;
		if (sscanf(line, "along %d %89s", &pid, line) == 2) {
			FILE *log = fopen(line, "r");
			fseek(log, 0, SEEK_END);
			for (int x = 100; x < 940; x += 12) {
				XWarpPointer(d, 0, DefaultRootWindow(d), 0, 0, 0, 0, x, 745); XSync(d, 0);
				do usleep(20000); while (busy(pid));
				for (clearerr(log); fgets(line, 90, log);) if (!strncmp(line, "dock: over ", 11)) printf("%d %s", x, line + 11);
			}
			fclose(log); puts("end"); fflush(stdout);
			continue;
		}
		if (sscanf(line, "open %39s %39[^\n]", who, class) == 2) {
			XClassHint h = {who, class};
			win[n] = XCreateSimpleWindow(d, DefaultRootWindow(d), 300 + 40 * n, 100, 200, 100, 0, 0, 0xffffff);
			strcpy(name[n], who); XSetClassHint(d, win[n], &h); XStoreName(d, win[n], class); XMapWindow(d, win[n++]);
		} else if (sscanf(line, "shut %39s", who) == 1) {
			while (i < n && strcmp(name[i], who)) i++;
			if (i == n) continue;
			XDestroyWindow(d, win[i]); n--;
			memmove(win + i, win + i + 1, (n - i) * sizeof *win); memmove(name + i, name + i + 1, (n - i) * sizeof *name);
		}
		XChangeProperty(d, DefaultRootWindow(d), XInternAtom(d, "_NET_CLIENT_LIST", 0), XA_WINDOW, 32, PropModeReplace, (unsigned char *)win, n); XSync(d, 0);
	}
}
C
# Something to drag from, as a window of Files is: drag FILE... (a square at 20, 60)
cat > $T/drag.c <<'C'
#include <gtk/gtk.h>
static void get(GtkWidget *w, GdkDragContext *c, GtkSelectionData *s, guint i, guint t, gpointer uris) { (void)w; (void)c; (void)i; (void)t; gtk_selection_data_set_uris(s, uris); }
int main(int n, char **v)
{
	gtk_init(&n, &v);
	char **uris = g_new0(char *, n);
	for (int i = 1; i < n; i++) uris[i - 1] = g_filename_to_uri(v[i], NULL, NULL);
	GtkTargetEntry t = {"text/uri-list", 0, 0};
	GtkWidget *w = gtk_window_new(GTK_WINDOW_POPUP);
	gtk_window_set_default_size(GTK_WINDOW(w), 100, 100); gtk_window_move(GTK_WINDOW(w), 20, 60);
	gtk_drag_source_set(w, GDK_BUTTON1_MASK, &t, 1, GDK_ACTION_COPY | GDK_ACTION_MOVE);
	g_signal_connect(w, "drag-data-get", G_CALLBACK(get), uris); g_signal_connect(w, "drag-end", gtk_main_quit, NULL);
	gtk_widget_show(w); gtk_main();
}
C
gcc -O1 -o $T/windows $T/windows.c -lX11 && gcc -O1 -o $T/drag $T/drag.c $(pkg-config --cflags --libs gtk+-3.0) || exit 2
Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp -noreset 3> $T/display > /dev/null 2>&1 & X=$!
for i in $(seq 100); do [ -s $T/display ] && break; sleep .2; done; [ -s $T/display ] || { echo "Xvfb didn't start"; exit 2; }
export DISPLAY=:$(cat $T/display) HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_CACHE_HOME=$T/home/.cache XDG_DATA_HOME=$T/home/.local/share XDG_RUNTIME_DIR=$T/runtime
export XDG_DATA_DIRS=$T/share:$BR/usr/share:/usr/share LANG=C.UTF-8 NO_AT_BRIDGE=1 GTK_MODULES= G4_SHELL_TEST=1 G4_APPLICATIONS=$A PATH=$T/bin:$PATH ASAN_OPTIONS=detect_leaks=0
[ -z "${DARK:-}" ] || { export GTK_THEME=G4:dark; xprop -root -f _G4_APPEARANCE 8u -set _G4_APPEARANCE "dark accent=#0a84ff mode=dark"; }
mkfifo $T/line $T/said; $T/windows < $T/line > $T/said & W=$!; exec 4> $T/line 5< $T/said
is() { if [ "$2" = "$3" ]; then pass=$((pass + 1)); echo "ok   $1"; else fail=$((fail + 1)); echo "FAIL $1: \"$2\", not \"$3\""; fi; }
start() { [ -z "$S" ] || { kill $S; wait $S 2>/dev/null; }; : > $T/ran; $T/shell/g4-shell 2> $T/log > /dev/null & S=$!; for i in $(seq 200); do xdotool search --name '^menubar$' > /dev/null 2>&1 && break; sleep .2; done; xdotool mousemove 500 300; sleep 1.5; }
tell() { echo "$*" >&4; sleep .8; }
# The Dock from left to right, by the names of its icons (as it says them under the pointer), and where each is
declare -A at
dock() { local x n; at=(); names=; echo "along $S $T/log" >&4; while read -r x n <&5 && [ "$x" != end ]; do [ "$n" = nothing ] || { names="$names$n;"; at[$n]=$((x + 12)); }; done; xdotool mousemove 500 300; sleep .3; }
menu() { xdotool mousemove "${at[$1]:-10}" 745; sleep .3; xdotool click 3; sleep .8; [ -z "${2:-}" ] || import -window root "$D/keep-$2${DARK:+-dark}.png"; }        # NAME [PICTURE]
choose() { local i; for i in $(seq $1); do xdotool key Up; sleep .1; done; xdotool key Return; sleep .8; xdotool mousemove 500 300; sleep .2; }      # the Nth from the end
lines() { menu "$1"; xwininfo -root -children | sed -n 's/.*("g4-shell" "G4 Linux") *\([0-9]*\)x\([0-9]*\)+.*/\1 \2/p' | awk '$1 > 60 && $1 < 400 && $2 > 20 {print int(($2 - 10) / 23); exit}'; xdotool key Escape; sleep .3; }
conf() { python3 - "$C/dock.conf" "$@" <<'P'
import configparser, sys
c = configparser.ConfigParser(interpolation=None, strict=True, comment_prefixes=('#',)); c.optionxform = str
c.read(sys.argv[1])
print(';'.join(c.sections()) if len(sys.argv) < 3 else c.get(sys.argv[2], sys.argv[3], fallback='-'))
P
}
drag() { local x=$1 p; shift; $T/drag "$@" & p=$!; sleep 1; xdotool mousemove 70 110 mousedown 1; for i in 80 100 140; do xdotool mousemove $i 200; sleep .1; done; xdotool mousemove $((x - 30)) 742; sleep .3; xdotool mousemove $x 744; sleep .5; [ -z "${SHOT:-}" ] || import -window root "$D/keep-$SHOT${DARK:+-dark}.png"; xdotool mouseup 1; sleep .8; kill $p 2>/dev/null; wait $p 2>/dev/null; xdotool mousemove 500 300; sleep .2; }

start; dock; first=$names; ours=$(sed -n 's/^\[\(.*\)\]$/\1;/p' shell/dock.conf | tr -d '\n')
is "at first, the Dock's own list" "$first" "$ours"
left=${ours%Documents;*}
tell open g4-activity Activity Monitor; dock
is "a program that runs has an icon" "$names" "${left}Activity Monitor;Documents;Downloads;Trash;"
menu "Activity Monitor" running; choose 2
is "Keep in Dock: it's in the list, and everything else as it was" "$(conf)" "$(echo "${left}Activity Monitor;Documents;Downloads;Trash")"
is "  its command" "$(conf "Activity Monitor" Exec)" g4-activity
is "  its picture" "$(conf "Activity Monitor" Icon)" g4-activity
is "  what its windows are called" "$(conf "Activity Monitor" Match)" "Activity Monitor;g4-activity;"
is "  and Documents as it was" "$(conf Documents Folder)$(conf Documents Display)" "xdg:DOCUMENTSauto"
tell shut g4-activity; dock; is "its window closed, it's still there" "$names" "${left}Activity Monitor;Documents;Downloads;Trash;"
start; dock; is "after the next login too" "$names" "${left}Activity Monitor;Documents;Downloads;Trash;"
xdotool mousemove "${at[Activity Monitor]:-10}" 745; sleep .2; xdotool click 1; sleep .8; is "a click opens it" "$(cat $T/ran)" "g4-activity "
tell open g4-activity Activity Monitor; dock; is "and its window finds it: one icon" "$names" "${left}Activity Monitor;Documents;Downloads;Trash;"
menu "Activity Monitor" kept; choose 2
is "Remove from Dock, while it runs: it's not in the list" "$(conf)" "${ours%;}"
dock; is "  its icon stays" "$names" "${left}Activity Monitor;Documents;Downloads;Trash;"
tell shut g4-activity; dock; is "  until it quits" "$names" "$ours"
tell open g4-activity Activity Monitor; dock; menu "Activity Monitor"; tell shut g4-activity; choose 2
is "Keep in Dock, chosen when it has just quit: nothing" "$(conf)" "${ours%;}"
dock; menu Mail; choose 1; dock; is "Remove from Dock, one that isn't running: gone at once" "$names" "${ours/Mail;/}"
is "  from the list as well" "$(conf)" "$(o=${ours/Mail;/}; echo "${o%;}")"
is "menus: Calendar's has two lines, Files', Launchpad's one, the Trash's two of its own" "$(lines Calendar) $(lines Files) $(lines Launchpad) $(lines Trash)" "2 1 1 2"

mkdir "$HOME/Trip [2026]"; drag $((${at[Documents]:-28} - 18)) "$HOME/Trip [2026]"
is "a folder dropped beside Documents, with brackets in its name: in the list" "$(conf "Trip (2026)" Folder)" "~/Trip [2026]"
dock; menu "Trip (2026)"; choose 1; is "  and out of it by its own Remove from Dock" "$(conf)" "$(o=${ours/Mail;/}; echo "${o%;}")"; dock
SHOT=drop drag $((${at[Browser]} + 24)) $A/Calculator.desktop; now=${ours/Mail;/}; now=${now/Browser;/Browser;Calculator;}
is "a launcher dropped after Browser: kept there" "$(conf)" "${now%;}"
tell open g4-calculator Calculator; dock; is "  one icon with its window open" "$names" "$now"; tell shut g4-calculator
dock; drag $((${at[Calendar]:-10} + 24)) $T/elsewhere/Stranger.desktop
is "one that isn't in Applications isn't kept" "$(conf)" "${now%;}"
drag $((${at[Calendar]} + 24)) $A/Calculator.desktop; now=${now/Calculator;/}; now=${now/Calendar;/Calendar;Calculator;}
is "dropped again somewhere else: it's there, once" "$(conf)" "${now%;}"
drag $((${at[Terminal]:-10} + 24)) $A/{Wizards,Brackets,List}.desktop; now=${now/Terminal;/Terminal;Wizards;Files 2;Top (list);}
is "three at once: in their order, each with a name of its own" "$(conf)" "${now%;}"
is "  a command without its %F" "$(conf "Files 2" Exec)" "g4-try-files --all"
is "  one that asks for a terminal has one, that it's known by" "$(conf "Top (list)" Exec), $(conf "Top (list)" Match)" "g4-terminal --title='Top [list]' --role='g4-try-top' -x g4-try-top -d 5, g4-try-top;"
start; dock; is "all of them after the next login" "$names" "$now"
tell open trywizards TryWizards; dock; is "a window whose launcher doesn't say what it's called: one icon all the same" "$names" "$now"; tell shut trywizards
import -window root "$D/keep-many${DARK:+-dark}.png"
# From Launchpad: out of the folder that's first in the grid, its first program, down to the Dock
grid='[Launchpad]\nOrder=folder:1;Wizards.desktop;\n[Folder 1]\nName=Tools\nItems=Activity Monitor.desktop;List.desktop;\n'; printf "$grid" > $C/launchpad
dock; xprop -root -f _G4_OPEN 8s -set _G4_OPEN launchpad; sleep 3; xdotool mousemove 100 96 click 1; sleep 1; xdotool mousemove 306 330 mousedown 1; x=$((${at[Browser]} + 24))
for y in 345 480 600 700 742; do xdotool mousemove $x $y; sleep .2; done; sleep .5; import -window root "$D/keep-launchpad${DARK:+-dark}.png"; xdotool mouseup 1; sleep .8; now=${now/Browser;/Browser;Activity Monitor;}
is "dragged from Launchpad to the Dock: kept there" "$(conf)" "${now%;}"; is "  and Launchpad is as it was" "$(cat $C/launchpad)" "$(printf "$grid")"
# The one beside that folder let go of over the Trash: back in the grid (its order's written), not left at the pointer
xdotool mousemove 237 96 mousedown 1; for y in 110 480 600 742; do xdotool mousemove 500 $y; sleep .2; done; xdotool mousemove "${at[Trash]:-10}" 742; sleep .3; xdotool mouseup 1; sleep .8; xdotool key Escape; sleep 1
is "  one let go of over the Trash isn't kept, and is back in Launchpad" "$(conf) $(grep -c '^Order=.*Wizards' $C/launchpad) $(cmp -s $C/launchpad <(printf "$grid") && echo untouched || echo written)" "${now%;} 1 written"

mv $A/Brackets.desktop $A/Renamed.desktop; rm $A/Calculator.desktop; start; dock; now=${now/Calculator;/}
is "a program removed from this Mac has no icon at the next login, one whose launcher is called something else has" "$names" "$now"
rm $A/Renamed.desktop; xdotool mousemove "${at[Files 2]:-10}" 745; sleep .2; xdotool click 1; sleep .8; dock; now=${now/Files 2;/}
is "removed since, and clicked: its icon goes" "$names" "$now"; is "  from the list as well, and nothing was started" "$(conf) $(cat $T/ran)" "${now%;} "
kill -0 $S 2>/dev/null && s=there || s=$(grep -a -m1 AddressSanitizer $T/log | sed 's/==[0-9]*==//' | cut -c1-90)
is "the menu bar and the Dock are still there" "${s:-it ended}" there; grep -a CRITICAL $T/log | head -3
echo "Kept in the Dock: $pass passed, $fail failed"
[ $fail = 0 ]
