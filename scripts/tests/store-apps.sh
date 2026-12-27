#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Does each app of the App Store install, open, and do something when it's asked to? One after another, each on a Mac of its own: a throwaway
# layer over one with the last update on it, so none can hide what another lacks. Installed as the App Store does it (g4 install, signatures
# checked, from the packages in out/release), opened with the App Store's own command, on a screen that isn't there.
#   bin/forge run scripts/tests/store-apps.sh [--jobs N] [--again] APP...     these, by their names in store.conf
#   bin/forge run scripts/tests/store-apps.sh [--jobs N] [--again] --shown    those the App Store shows, but not G4 Linux's own (--untested: those it doesn't)
# G4_MAC: the Mac's disk, as folders for overlayfs with the newest first (~/work/update-from-disc/states/u12-up:~/work/update-from-disc/system).
# G4_REMOVE=1: at the end each app is removed again, and what stays behind is in its line.
# G4_RESULTS: another folder than out/tests/store-apps. G4_SCREEN: the G4's Xvfb (g4-screen.sh makes it). G4_SLOW=2: twice the time for everything. G4_WEIGHT: each app's share of the processors (100: as much as one builder). What to do in each app is in store-apps.txt.
#
# out/tests/store-apps/results.txt gets a line as soon as an app is done; what has one there isn't done again without --again. pictures/ has a
# small one from after each step: somebody should look at them, at the colours too. In said/ is what the installation and the app said. The results:
#   works          installed, opened, still ran, and its picture changed when it was given a key or a click (or its command said the right thing)
#   launcher fails it works from the App Store, but not from a launcher that it put into Applications
#   opens          all of that, but nothing changed when it was given a key: look at the picture
#   doesn't open, doesn't install     and why
# It says nothing about speed, sound or a real graphics chip: that takes a Mac.
set -u
HERE=$(cd "$(dirname "$0")" && pwd); REPO=$(cd "$HERE/../.." && pwd); CONF=${G4_STORE_CONF:-$REPO/shell/store.conf}
W=${G4_APPS_DIR:-$HOME/work/store-apps} U=$HOME/work/update-from-disc
if [ "${1:-}" != --inside ]; then
	MAIN=$(git -C "$REPO" rev-parse --path-format=absolute --git-common-dir 2>/dev/null); MAIN=${MAIN%/.git}
	R=${G4_RELEASES:-${MAIN:-$REPO}/out/release} MAC=${G4_MAC:-$U/states/u12-up:$U/system} O=${G4_RESULTS:-$REPO/out/tests/store-apps} jobs=1 again="" names=()
	conf() { python3 -I - "$CONF" "$@" <<'P'
import configparser, sys
c = configparser.RawConfigParser(strict=False, interpolation=None); c.optionxform = str; c.read(sys.argv[1], "utf-8"); what = sys.argv[2]
if what == "of":
    s = c[sys.argv[3]]; print(s.get("package", "")); print(s.get("open", ""))
else:
    for n in c.sections():
        p = c[n].get("package", "")
        if p and not p.startswith("g4linux/") and (c[n].get("untested") == "true") == (what == "--untested"): print(n)
P
	}
	while [ $# -gt 0 ]; do case $1 in --jobs) jobs=$2; shift ;; --again) again=1 ;; --shown | --untested) mapfile -t -O ${#names[@]} names < <(conf "$1") ;; -*) sed -n '3,20p' "$0" | cut -c3-; exit 2 ;; *) names+=("$1") ;; esac; shift; done
	[ ${#names[@]} -gt 0 ] || { sed -n '6,7p' "$0" | cut -c3-; exit 2; }
	for d in ${MAC//:/ }; do [ -d "$d" ] || { echo "no Mac's disk at $d"; exit 2; }; done; [ -d "$R" ] || { echo "no packages at $R"; exit 2; }
	mkdir -p "$O"/{pictures,said} "$W"; bad=0
	. "$HERE/own-group.sh"; SCREEN=${G4_SCREEN:-$(bash "$HERE/g4-screen.sh")} && [ -x "$SCREEN" ] || { echo "no screen for the G4: g4-screen.sh"; exit 2; }
	one() {      # APP
		local a=$1 n p o t r D why; n=$(tr -cs 'A-Za-z0-9\n' - <<<"$a" | sed 's/^-//; s/-$//'); { read -r p; read -r o; } < <(conf of "$a")
		own_group "app-$n" "${G4_WEIGHT:-100}"; D=$W/$n.$$; mkdir -p "$D"/{up,wk,m,out}; t=$(date +%s)
		awk -F ' *[|] *' -v a="$a" '$1 == a { print; exit }' "$HERE/store-apps.txt" > "$D/steps"; cp "$HERE/store-apps.sh" "$D/run"; cp "$SCREEN" "$D/Xvfb"; python3 -I "$HERE/store-apps-files.py" "$D"      # (its own copy: this file may be changed during the night)
		sudo -n nice -n 19 timeout -k 20 $((7200 * ${G4_SLOW:-1})) unshare --mount --pid --net --ipc --fork --kill-child --mount-proc --propagation private \
			bash "$D/run" --inside "$D" "$MAC" "$R" "$p" "${o:--}" "${G4_SLOW:-1}" "$(id -u)" "${G4_REMOVE:-}" > "$D/out/log" 2>&1
		r=$(cat "$D/out/result" 2>/dev/null); [ -n "$r" ] || r="couldn't be tried|$(grep . "$D/out/log" | tail -n 1 | cut -c1-200)"
		rm -f "$O/pictures/$n"-*.jpg; for f in "$D"/out/*.png; do [ -f "$f" ] && convert "$f" -resize 640x480 -quality 85 "$O/pictures/$n-$(basename "$f" .png).jpg"; done
		for f in log install app server remove; do [ -f "$D/out/$f" ] && cp "$D/out/$f" "$O/said/$n.$f"; done
		( flock 9; [ ! -f "$O/results.txt" ] || awk -F ' [|] ' -v a="$a" '$1 != a' "$O/results.txt" > "$O/results.new"; touch "$O/results.new"
			printf '%s | %s | %s | %s | %s min | %s\n' "$a" "${r%%|*}" "$(date '+%Y-%m-%d %H:%M')" "$(cat "$D/out/added" 2>/dev/null || echo 0) packages$(sed 's/.*/, & MB/' "$D/out/size" 2>/dev/null)" $((($(date +%s) - t + 59) / 60)) "${r#*|}" | tee -a "$O/results.new"; mv "$O/results.new" "$O/results.txt" ) 9> "$O/lock"
		sudo -n rm -rf --one-file-system "$D"
	}
	for a in "${names[@]}"; do
		conf of "$a" > /dev/null 2>&1 || { echo "$a isn't in store.conf"; bad=2; continue; }
		grep -qF "$a |" "$HERE/store-apps.txt" || { echo "$a has no line in store-apps.txt: what should be done in it?"; bad=2; continue; }
		w=$(grep -F "$a |" "$HERE/store-apps.txt" | head -n 1 | sed 's/^[^|]*|//; s/ *; */\n/g' | awk 'NF && $1 !~ /^(window|wait|key|type|click|drag|run|open|look|says)$/ { print $1; exit }')
		[ -z "$w" ] || { echo "$a: store-apps.txt: what is “$w”? (A step ends at each \";\".)"; bad=2; continue; }
		[ -n "$again" ] || ! grep -F "$a | " "$O/results.txt" 2>/dev/null | grep -vq "| couldn't be tried |" || { echo "$a: done already ($(grep -F "$a | " "$O/results.txt" | cut -d'|' -f2,3))"; continue; }
		while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n; done
		[ "$(df --output=avail -BG "$W" | tail -n 1 | tr -dc 0-9)" -ge "${G4_FREE:-8}" ] || { echo "stopped: less than ${G4_FREE:-8} GB free"; bad=2; break; }
		one "$a" &
	done
	wait; rmdir "$W" 2>/dev/null
	echo "== $(cut -d'|' -f2 "$O/results.txt" 2>/dev/null | sort | uniq -c | awk '{ n = $1; $1 = ""; printf "%s%d%s", s, n, $0; s = ", " }')"
	for a in "${names[@]}"; do grep -F "$a | " "$O/results.txt" 2>/dev/null | grep -q '| works |' || [ $bad = 2 ] || bad=1; done
	exit $bad
fi

# From here on as root, in a system of its own, for one app
D=$2 MAC=$3 R=$4 PKG=$5 OPEN=$6 SLOW=$7 ME=$8 REMOVE=${9:-}; O=$D/out M=$D/m; SECONDS=0
done_() { echo "$1|${2:-}${look:+ (look: $look)}" > "$O/result"; chown -R "$ME" "$O"; exit 0; }
ip link set lo up; mount -t tmpfs tmpfs /tmp; mkdir -p /tmp/.X11-unix /tmp/srv/download; chmod 1777 /tmp/.X11-unix
mount -t overlay overlay -o "lowerdir=$MAC,upperdir=$D/up,workdir=$D/wk" "$M" || exit 1
mount -t proc proc "$M/proc"; mount --rbind /dev "$M/dev"; mount --make-rslave "$M/dev"; mount --rbind /sys "$M/sys"; mount --make-rslave "$M/sys"
mount -t tmpfs tmpfs "$M/run"; mount -t tmpfs tmpfs "$M/tmp"; chmod 1777 "$M/tmp"; mkdir -p "$M/tmp/.X11-unix"; mount --bind /tmp/.X11-unix "$M/tmp/.X11-unix"
GAMES=""
root() { chroot "$M" /usr/bin/env -i HOME=/root QEMU_CPU=7447a TERM=dumb PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin /bin/bash -lc "$1"; }
user() { chroot --userspec=live:live --groups="live,audio,video,users$GAMES" "$M" /usr/bin/env -i HOME=/home/live USER=live LOGNAME=live SHELL=/bin/bash QEMU_CPU=7447a DISPLAY=:91 LANG=en_NZ.UTF-8 \
	XDG_RUNTIME_DIR=/run/user/1000 NO_AT_BRIDGE=1 LIBGL_ALWAYS_SOFTWARE=1 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin:/usr/games/bin /bin/bash -c "cd; $1"; }

# The packages, served here; the Mac's own signed list says where they are, and only that address in it is another's.
for d in "$R"/2027*; do [ ! -d "$d/packages" ] || ln -s "$d/packages" "/tmp/srv/download/packages-$(basename "$d")"; done
python3 -m http.server --bind 127.0.0.1 --directory /tmp/srv 18913 > "$O/server" 2>&1 &
L=$(ls -d "$M"/var/lib/g4linux/packages/packages-* 2>/dev/null | sort -V | tail -n 1); [ -f "$L/Packages" ] || { echo "the Mac has no list of packages"; exit 1; }
# (A new time stamp with it: Portage keeps a copy of a list, and goes by that for as long as the time stamp is the same.)
sed -i "s|^URI: .*|URI: http://127.0.0.1:18913/download|; s|^TIMESTAMP: .*|TIMESTAMP: $(date +%s)|" "$L/Packages"
echo "$PKG, from $(basename "$L")"
have() { (cd "$M/var/db/pkg" && ls -d */* | sort); }
icons() { (cd "$M/Applications" 2>/dev/null && find . -name '*.desktop' | sed 's|^\./||' | sort); }
have > /tmp/before; icons > /tmp/icons; root "g4 install --watched $PKG" < /dev/null > "$O/install" 2>&1; r=$?; have > /tmp/after; comm -13 /tmp/before /tmp/after > /tmp/new; wc -l < /tmp/new > "$O/added"
sed -n 's|.*"GET /download/\([^ ]*\.tar\) .*" 200 .*|/tmp/srv/download/\1|p' "$O/server" | sort -u | xargs -r stat -L -c %s | awk '{ n += $1 } END { printf "%d\n", n / 1e6 + .5 }' > "$O/size"; cat /tmp/new; comm -13 /tmp/icons <(icons) > /tmp/launchers; sed 's/^/in Applications: /' /tmp/launchers
[ $r = 0 ] && grep -q "^$PKG-[0-9]" /tmp/after || done_ "doesn't install" "$(grep -E '!!!|\*\*\*|rror|ailed|There are no|No package' "$O/install" | head -n 1 | cut -c1-200) (ended with $r)"
echo "installed after $SECONDS s"
# (A game that keeps the scores of everybody runs with the group of that file. The emulator doesn't do that, so the person gets the group.)
GAMES=$(find "$D/up" -xdev -type f -perm -2000 -printf ',%G\n' | sort -u | tr -d '\n')

# A person's session on a screen that isn't there
grep -q '^live:' "$M/etc/passwd" || { echo 'live:x:1000:1000:Live:/home/live:/bin/bash' >> "$M/etc/passwd"; echo 'live:x:1000:' >> "$M/etc/group"; }
mkdir -p "$M/home/live" "$M/run/user/1000"; printf 'pcm.!default { type null }\nctl.!default { type null }\n' > "$M/home/live/.asoundrc"; cp "$D"/colours.* "$M/home/live/"; chown -R 1000:1000 "$M/home/live" "$M/run/user/1000"; chmod 700 "$M/run/user/1000"
# (The G4's own, with a G4's order of bytes: so the colours in the pictures can be judged. A Mac's program too, so it takes a while.)
cp "$D/Xvfb" "$M/run/Xvfb"; root "exec /run/Xvfb :91 -screen 0 1024x768x24 -nolisten tcp" > /tmp/xvfb 2>&1 & export DISPLAY=:91; e=$((SECONDS + 300 * SLOW))
until xdpyinfo > /dev/null 2>&1; do sleep .5; [ $SECONDS -lt $e ] || { echo "no screen: $(tail -n 1 /tmp/xvfb)"; exit 1; }; done
user 'exec dbus-daemon --session --address=unix:path=/run/user/1000/bus --nofork --nopidfile' > /tmp/bus 2>&1 & until [ -S "$M/run/user/1000/bus" ]; do sleep .5; done
user 'exec /usr/libexec/g4-settingsd' > /tmp/settingsd 2>&1 & user 'exec g4-wm' > /tmp/wm 2>&1 & sleep $((15 * SLOW))
# Every window on the screen: the window manager's list, and those with a name or a class. (By name alone xdotool finds none of SDL 2's.)
wins() { { for x in $(xprop -root _NET_CLIENT_LIST 2>/dev/null | grep -o '0x[0-9a-f]*'); do echo $((x)); done; for by in name class; do xdotool search --onlyvisible --$by . 2>/dev/null; done; } | sort -u; }
STEPS=$(sed 's/^[^|]*| *//' "$D/steps"); n=0 look="" last="" moved="" own="" W0="" c=0 first=""
shot() { n=$((n + 1)); import -window root "$O/$n.png"; }
differ() { compare -metric AE -fuzz 3% "$O/$1.png" "$O/$2.png" null: 2>&1 | awk '{ printf "%d", $1 }'; }      # points of the screen
trouble() { grep -a -i -E 'segmentation|illegal instruction|uncaught target signal|aborted|cannot open shared|error while loading|symbol lookup|traceback|terminate called' "$O/app" | tail -n 1 | cut -c1-160; }
# Something in it: six colours, or fewer if none of them has nine tenths of the points (three bands of one colour each are a picture, too)
drawn() { [ "${2:-0}" -ge 6 ] || { [ "${2:-0}" -ge 2 ] && convert "$1" -format %c histogram:info:- | awk '{ sub(/:.*/, ""); n += $1; if ($1 > m) m = $1 } END { exit !(m < n * .9) }'; }; }
# Until there's a new window (with NAME in its title) and something in it: W0, and its number of colours, c
await() {      # SECONDS [NAME]
	local e=$((SECONDS + $1 * SLOW))
	while :; do
		W0=$(comm -13 /tmp/w0 <(wins) | while read -r x; do t=$(xdotool getwindowname "$x" 2>/dev/null); eval "$(xdotool getwindowgeometry --shell "$x" 2>/dev/null | grep -E '^(WIDTH|HEIGHT)=')"; [ "${WIDTH:-0}" -ge 100 ] && [ "${HEIGHT:-0}" -ge 60 ] && grep -qiE "${2:-.}" <<<"$t" && echo "$x"; done | tail -n 1)
		if [ -n "$W0" ]; then import -window "$W0" /tmp/w.png 2>/dev/null && c=$(identify -format %k /tmp/w.png 2>/dev/null) && drawn /tmp/w.png "$c" && return 0; fi
		[ $SECONDS -lt $e ] || return 1; sleep 2
	done
}
wins > /tmp/w0; : > "$O/app"
[ "$OPEN" = - ] || case $STEPS in *run\ *) ;; *) user "$OPEN" >> "$O/app" 2>&1 & ;; esac
while read -r w a; do
	[ -n "$w" ] || continue; echo "step: $w $a"
	case $w in
	window)      # SECONDS [NAME]: until it has a new window (of that name), with something in it
		s=${a%% *}; name=${a#"$s"}; first=${first:-$s}; await "$s" "${name# }" || { shot; done_ "doesn't open" "$([ -n "$W0" ] && echo "its window stays empty" || echo "no window") after $((s * SLOW)) s; $(trouble)$(grep -a . "$O/app" | tail -n 1 | cut -c1-120)"; }
		echo "window: $(xdotool getwindowname "$W0"), $c colours"; sleep $((4 * SLOW)); shot ;;
	open)       # COMMAND: what was open is ended, and this is opened: the same app with something particular
		[ -z "$W0" ] || xdotool windowkill "$W0" 2>/dev/null; sleep 5; wins > /tmp/w0; W0="" last="" own=""; user "$a" >> "$O/app" 2>&1 & ;;
	look) look="${look:+$look; }$a" ;;
	wait) sleep $((a * SLOW)) ;;
	key | type | click | drag)      # what happens by itself in as long first, then with it
		[ -n "$last" ] || { sleep $((5 * SLOW)); shot; own=$(differ $((n - 1)) $n); echo "by itself: $own points"; last=1; }
		case $w in key) for k in $a; do xdotool key --delay 150 "$k"; sleep .3; done ;; type) xdotool type --delay 150 "$a" ;; click) read -r x y b <<<"$a"; xdotool mousemove --window "$W0" "$x" "$y"; sleep .5; xdotool click "${b:-1}" ;;
		drag) read -r x y b c <<<"$a"; xdotool mousemove --window "$W0" "$x" "$y"; sleep .5; xdotool mousedown 1; sleep 2; xdotool mousemove --window "$W0" "$b" "$c"; sleep 1; xdotool mouseup 1 ;; esac
		sleep $((5 * SLOW)); shot; d=$(differ $((n - 1)) $n); echo "after it: $d points"; [ "$d" -lt 60 ] || [ "$d" -le $((own * 3 / 2)) ] || moved=1 ;;
	run) printf '%s\n' "$a" > "$M/tmp/run"; user "timeout $((180 * SLOW)) bash /tmp/run" > /tmp/said 2>&1 < /dev/null; r=$?; cat /tmp/said >> "$O/app"; echo "ended with $r" ;;
	says) grep -a -qE "$a" /tmp/said && moved=1 || done_ "doesn't open" "it should have said “$a”: $(tail -n 1 /tmp/said | cut -c1-160)" ;;
	*) echo "store-apps.txt: what is “$w”?"; exit 1 ;;
	esac
done < <(sed 's/ *; */\n/g; s/^ *//; s/ *$//' <<<"$STEPS")
[ -z "$W0" ] || xdotool getwindowgeometry "$W0" > /dev/null 2>&1 || W0=$(comm -13 /tmp/w0 <(wins) | tail -n 1); t=$(trouble)
if [ -n "$W0" ]; then
	if [ -n "$moved" ]; then word=works text="$n pictures${t:+; but it said: $t}"; else word=opens text="nothing changed with a key or a click${own:+ ($own points by itself)}${t:+; $t}"; fi
else case $STEPS in *run\ *) word=works text=$(tail -n 1 /tmp/said | cut -c1-120) ;; *) done_ "doesn't open" "it opened and ended by itself; $t" ;; esac; fi

# The other way: its launchers in Applications, as Launchpad and the Files window start them, from the person's own folder
[ -s /tmp/launchers ] || text="$text; no launcher in Applications"
while read -r l <&3; do
	echo "launcher: $l"; for x in $(comm -13 /tmp/w0 <(wins)); do xdotool windowkill "$x" 2>/dev/null; done; sleep $((4 * SLOW)); wins > /tmp/w0; W0=""; echo "== from Applications: $l" >> "$O/app"
	printf '%s' "$l" > "$M/tmp/launcher"; user 'exec gio launch "/Applications/$(cat /tmp/launcher)"' >> "$O/app" 2>&1 &
	if await "${first:-120}" && sleep $((6 * SLOW)) && xdotool getwindowgeometry "$W0" > /dev/null 2>&1; then text="$text; $(basename "$l" .desktop) opens from Applications too"
	else why=$(tac "$O/app" | sed '/^== from Applications/,$d' | grep -a -m 1 . | cut -c1-120); word="launcher fails" text="$text; from Applications $(basename "$l" .desktop) doesn't open: ${why:-no window, and it said nothing}"; fi; shot
done 3< /tmp/launchers

# Removed again, as the App Store does it: what it brought should be gone, and what was there before should not.
if [ -n "$REMOVE" ]; then
	for x in $(comm -13 /tmp/w0 <(wins)) $W0; do xdotool windowkill "$x" 2>/dev/null; done; sleep 5
	root "g4 remove --watched $PKG" < /dev/null > "$O/remove" 2>&1; r=$?; have > /tmp/after; icons > /tmp/icons.after
	left=$(comm -13 /tmp/before /tmp/after | paste -sd' ' -); lost=$(comm -23 /tmp/before /tmp/after | paste -sd' ' -); icon=$(comm -13 /tmp/icons /tmp/icons.after | paste -sd, -)
	echo "removed (ended with $r); left: ${left:-nothing}; lost: ${lost:-nothing}; launchers left: ${icon:-none}"
	if grep -q "^$PKG-[0-9]" /tmp/after; then word="can't be removed" text="$text; $(tail -n 1 "$O/remove" | cut -c1-160)"
	else
		text="$text; removed"
		if [ -n "$left$icon" ]; then      # (the clean-up at the end of every update, by the same words: g4-update)
			root "emerge --depclean --with-bdeps=n --ask=n --quiet --color=n" < /dev/null >> "$O/remove" 2>&1; have > /tmp/after; icons > /tmp/icons.after
			text="$text; until the next update these stay: ${left:-no package}${icon:+ ($icon in Applications)}"
			left=$(comm -13 /tmp/before /tmp/after | paste -sd' ' -); icon=$(comm -13 /tmp/icons /tmp/icons.after | paste -sd, -); text="$text; after its clean-up: ${left:-nothing}${icon:+ ($icon in Applications)}"
			lost=$(comm -23 /tmp/before /tmp/after | paste -sd' ' -); echo "after the clean-up, left: ${left:-nothing}; lost: ${lost:-nothing}; launchers left: ${icon:-none}"
		fi
		text="$text${lost:+; GONE, though it was there before: $lost}"
	fi
fi
done_ "$word" "$text"
