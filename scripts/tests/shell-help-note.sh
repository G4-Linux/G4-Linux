#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A help session's notes in the menu bar's program (g4-shell): what the team writes comes as a notification with a sound, says
# that it's from the team and has its lines; not what the owner writes, not what was there before, and not while the Help window is
# in front. On a screen of its own, with a made-up session, natively in the VM.
#   scripts/tests/shell-help-note.sh [PICTURE.png]
set -u; HOME0=$HOME
S=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"; T=$(mktemp -d "$HOME/work/help-note.XXXXXX") || exit 1; f=0; P=()
trap 'kill "${P[@]}" 2> /dev/null; rm -rf "${T:?}"' EXIT
ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
mkdir -p "$T/b" "$T/data" "$T/bin" "$T/home/.config/g4linux" "$T/s"; mkdir -m 700 "$T/run"; touch "$T/home/.config/g4linux/welcomed"
cp -as "$HOME/work/buildroot-ppc/usr/share/g4linux/." "$T/data/" 2> /dev/null; cp -a "$S/shell/." "$T/b/"
sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" "$T/b/g4-shell.c"
make -C "$T/b" g4-shell CFLAGS="-O1 -g" > "$T/make" 2>&1; ok "g4-shell builds, without a warning" '[ -x "$T/b/g4-shell" ] && ! grep -qE "warning|error" "$T/make"'
[ -x "$T/b/g4-shell" ] || { tail -5 "$T/make"; exit 1; }
printf '#!/bin/sh\necho "$*" >> %s/played\n' "$T" > "$T/bin/aplay"; printf '#!/bin/sh\necho opened >> %s/opened\n' "$T" > "$T/bin/g4-help"; chmod +x "$T/bin/"*
printf '#!/bin/sh\necho "$*" >> %s/ended\n' "$T" > "$T/bin/pkexec"; chmod +x "$T/bin/pkexec"
exec 3<> <(:); Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & P+=($!)
read -r -t 20 n <&3; export DISPLAY=:$n HOME="$T/home" XDG_RUNTIME_DIR="$T/run" XDG_CONFIG_HOME="$T/home/.config" XDG_CACHE_HOME="$T/home/.cache" NO_AT_BRIDGE=1 GTK_A11Y=none
export GTK_THEME=G4 XDG_DATA_DIRS="$HOME0/work/buildroot-ppc/usr/share:/usr/local/share:/usr/share"
cat > "$T/w.c" <<'C'
#include <gtk/gtk.h>
int main(int c, char **v) { g_set_prgname(v[1]); gtk_init(&c, &v); GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL); gtk_window_set_title(GTK_WINDOW(w), v[1]); gtk_window_set_default_size(GTK_WINDOW(w), 300, 200); gtk_widget_show_all(w); gtk_main(); }
C
gcc -o "$T/w" "$T/w.c" $(pkg-config --cflags --libs gtk+-3.0)
front() { xprop -root -f _NET_ACTIVE_WINDOW 32x -set _NET_ACTIVE_WINDOW "$1"; }      # (what a window manager says)
"$T/w" other & P+=($!); "$T/w" g4-help & P+=($!)
echo $$ > "$T/s/agent.pid"; printf 'status=working\n' > "$T/s/state"; printf 'info\tWritten before.\n' > "$T/s/notes"
env PATH="$T/bin:$PATH" G4_SHELL_TEST=1 G4_HELP_STATE="$T/s" setsid dbus-run-session -- "$T/b/g4-shell" > "$T/log" 2>&1 & P+=($!)
for _ in $(seq 60); do W=$(xdotool search --onlyvisible --name '^other$' 2> /dev/null | head -1) H=$(xdotool search --onlyvisible --name '^g4-help$' 2> /dev/null | head -1); [ -n "$W" ] && [ -n "$H" ] && break; sleep .3; done
said() { cat "$HOME/.cache/g4linux/notifications.jsonl" 2> /dev/null; }; played() { cat "$T/played" 2> /dev/null | wc -l; }
front "$W"; sleep 9; ok "what was written before g4-shell started isn't told" '[ -z "$(said)" ] && [ $(played) = 0 ]'
printf 'you\tThe owner says this.\n' >> "$T/s/notes"; sleep 6.5; ok "nor what the owner writes" '[ -z "$(said)" ] && [ $(played) = 0 ]'
printf 'found\tThe <b>team</b> & a line: --x "y"\342\200\2502. Next\342\200\2503. Third\342\200\2504. Fourth\342\200\2505. Fifth\n' >> "$T/s/notes"; sleep 6.5
ok "what the team writes is, once, as it is" '[ "$(said | wc -l)" = 1 ] && said | grep -q "team" && said | grep -q "&lt;b&gt;"'; ok "...with the sound" '[ $(played) = 1 ] && grep -q "sounds/message.wav" "$T/played"'
ok "...it says that it's the G4 Linux team, and has its lines, the four there is room for" 'said | grep -q "The G4 Linux team wrote to you" && said | grep -q "$(printf "\342\200\2502. Next\342\200\2503. Third\342\200\2504. Fourth …")" && ! said | grep -q Fifth'
[ -z "${1:-}" ] || import -window root "$1"
printf 'info\t\n' >> "$T/s/notes"; sleep 6.5; ok "one without words isn't told" '[ "$(said | wc -l)" = 1 ] && [ $(played) = 1 ]'
front "$H"; printf 'info\tSeen in the window itself.\n' >> "$T/s/notes"; sleep 6.5; ok "nothing while the Help window is in front" '[ "$(said | wc -l)" = 1 ] && [ $(played) = 1 ]'
front "$W"; sleep 5.5; ok "...nor afterwards" '[ $(played) = 1 ]'
echo $(($(date +%s) + 600)) > "$HOME/.config/g4linux/do-not-disturb"; printf 'info\tQuiet, please.\n' >> "$T/s/notes"; sleep 6.5; ok "Do Not Disturb: in the list, without the sound" '[ $(played) = 1 ] && said | grep -q Quiet'
rm "$HOME/.config/g4linux/do-not-disturb"; : > "$T/s/notes"; sleep 5.5; printf 'info\tA new session.\342\200\2501. This is a step that needs more than one line of a notification\342\200\2502. Last\342\200\2503. Not here\n' >> "$T/s/notes"; sleep 6.5; ok "a new session's first note is told, too" '[ $(played) = 2 ]'
[ -z "${1:-}" ] || import -window root "${1%.png}-long.png"
ok "...a long line takes the room of two" 'said | tail -1 | grep -q "2. Last …"'
# The sign's menu: it's found by its green point (the team is working), and gone through with the keys. Stopping is asked first.
ended() { cat "$T/ended" 2> /dev/null | wc -l; }; asks() { xwininfo -root -children | sed -nE 's/^ +0x[0-9a-f]+ \(has no name\): \("g4-shell" "G4 Linux"\) +([0-9]+)x([0-9]+)\+[0-9]+\+([0-9]+) .*/\1 \2 \3/p' | awk '$1 > 350 && $1 < 700 && $2 > 90 && $3 > 150' | wc -l; }
menu() { read -r X Y < <(import -window root -crop 1024x26+0+0 +repage -depth 8 png:- | convert png:- txt:- | awk -F'[,:()]' '$4 > 40 && $4 < 62 && $5 > 180 && $5 < 202 && $6 > 66 && $6 < 88 {print $1, $2; exit}'); [ -n "${X:-}" ] || return 1; xdotool mousemove $((X - 6)) $((Y + 6)) click 1; sleep 1; }
ok "the sign in the menu bar is there" 'menu'; [ -z "${1:-}" ] || import -window root "${1%.png}-menu.png"
xdotool key Down Down Return; sleep 1.5; [ -z "${1:-}" ] || import -window root "${1%.png}-ask.png"; ok "Stop Session asks, and nothing has ended yet" '[ $(asks) = 1 ] && [ $(ended) = 0 ]'
xdotool key Escape; sleep 1; ok "...Escape: the session goes on" '[ $(asks) = 0 ] && [ $(ended) = 0 ]'
menu; xdotool key Down Down Return; sleep 1.5; xdotool key Return; sleep 1; ok "...and Stop Session ends it, once" '[ $(asks) = 0 ] && [ $(ended) = 1 ] && grep -qx "/usr/libexec/g4linux/g4-help-stop" "$T/ended"'
ok "g4-shell is still there, and complains of nothing" 'pgrep -f "^$T/b/g4-shell" > /dev/null && ! grep -E "CRITICAL" "$T/log"'
[ $f = 0 ] && echo "all passed" || { echo "$f failed"; exit 1; }
