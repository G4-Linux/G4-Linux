#!/bin/bash
# The launch page's feature pictures: one full-screen 2x capture per feature, in the same
# made-up home and 2x desktop as the app shots (shots.sh), for crops.json to cut down to just
# the part that matters. Each goes to out/site27/detail/NAME-MODE.png, with NAME.geo: the
# window that matters (x y w h, screen pixels), for the crop's box.
#
#   bin/forge run site/tasman/tools/shoot-details.sh light|dark NAME...
#   (NAME=VALUE before the names: a place to click that moved, CD_AT="90 305" say)
#
# Nothing here is real: Aroha Tane's home is sample-home.py's, the mail server is
# mail-sample.sh's own, the web pages web-sample.sh's.
set -u
. "$(dirname "$0")/repo.sh"; R=$REPO
SRC=${G4SITE_SRC:-$R}      # (the tree the programs come from: shots.sh)
TOOLS=$(cd "$(dirname "$0")" && pwd)
S=$TOOLS/shots.sh
D=${G4SITE_DETAIL:-$R/out/site27/shots/detail}
T=${G4SITE_TMP:-$HOME/work/site27/s1}
B=$T/build
H=${G4SITE_HOME:-$T/home/aroha}
BR=${G4SITE_ROOT:-$HOME/work/site27/root}
export DISPLAY=${G4SITE_DISPLAY:-:281}
mkdir -p $D
MODE=${1:-light}; shift
while case ${1:-} in *=*) true ;; *) false ;; esac; do export "$1"; shift; done

s() { "$S" "$@"; }
wait_win() {
	for _ in $(seq 1 60); do
		xdotool search --onlyvisible --name "$1" > /dev/null 2>&1 && { sleep $(( ${2:-2} + 2 )); return 0; }
		sleep .5
	done
	echo "no window '$1'"; return 1
}
wid() { xdotool search --onlyvisible --name "$1" 2>/dev/null | tail -n 1; }
park() { xdotool mousemove 2044 760; sleep .6; }
# geo NAME [TITLE]: the window that matters (by its title, or the active one), with its bar.
geo() {
	local id; id=${2:+$(wid "$2")}; [ -n "$id" ] || id=$(xdotool getactivewindow 2>/dev/null)
	[ -n "$id" ] || return
	eval "$(xdotool getwindowgeometry --shell "$id")"
	local top; top=$(s extents $id | awk '{print $3}')     # (the title bar, or the integrated frame's edge)
	echo "$X $((Y - top)) $WIDTH $((HEIGHT + top))" > $D/$1.geo
}
# (what moves, or goes again by itself, is taken at once; the rest once it has stopped changing: shots.sh still)
MOVES=" volume videos-play videos-dvd savers installer genie cube wobbly music-visualiser archive-sit update-all "
shot() {
	case $MOVES in *" $1 "*) GDK_SCALE=1 $B/vmshot $D/$1-$MODE.png ;; *) s still $D/$1-$MODE.png ;; esac && echo "detail/$1-$MODE.png"
}
# at TITLE X Y: a point in a window, in its own 1x coordinates.
at() { local id; id=$(wid "$1"); eval "$(xdotool getwindowgeometry --shell "$id")"; echo $((X + $2 * 2)) $((Y + $3 * 2)); }
click() { xdotool mousemove $(at "$1" $2 $3); sleep .3; xdotool click ${4:-1}; }
# press_blue X Y W H: the button in the accent's blue in that part of the screen (Update Now, say), wherever it is there
press_blue() {
	local p; GDK_SCALE=1 $B/vmshot $T/blue.png $1 $2 $3 $4 || return 1
	p=$(python3 $TOOLS/blue.py $T/blue.png) || { echo "no blue button"; return 1; }
	xdotool mousemove $(($1 + ${p% *})) $(($2 + ${p#* })); sleep .3; xdotool click 1
}
quit() { s close "$1" > /dev/null; sleep 1; [ -n "${2:-}" ] && s stop "$2" > /dev/null; sleep .8; }
open() {   # open TITLE W H X Y WAIT CMD...: an app fresh, placed
	local title=$1 w=$2 h=$3 x=$4 y=$5 wait=$6; shift 6
	s run "$@" > /dev/null; wait_win "$title" $wait || return 1
	s place "$title" $w $h $x $y > /dev/null; sleep .8
}
# act PATTERN ACTION: a GApplication's action, as its menu would (over its own D-Bus name).
act() {
	local name; name=$(s x gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
		--method org.freedesktop.DBus.ListNames | grep -o "'[^']*$1[^']*'" | head -1 | tr -d "'")
	[ -n "$name" ] || { echo "no app $1 on the bus"; return 1; }
	s x gdbus call --session --dest $name --object-path /${name//./\/} --method org.gtk.Actions.Activate "$2" '[]' '{}' > /dev/null
}

# access PREF...: Accessibility's settings, as its pane keeps them, applied by g4-settingsd; none: as they were
access() {
	if [ $# = 0 ]; then rm -f $H/.config/g4linux/access; else printf '%s\n' "$@" > $H/.config/g4linux/access; fi
	s mode $MODE > /dev/null; sleep 6
}
# keep / back: what the apps keep in the home, set aside before a picture that adds to it, and put back after
keep() { rm -rf "${T:?}/kept" && cp -a $H/.local/share $T/kept; }
back() { [ -d $T/kept ] && rm -rf "${H:?}/.local/share" && mv $T/kept $H/.local/share; }

# clean: every program this script started (shots.sh run: the apps, the compositor, the locker, the
# installer), stopped, so nothing is left behind the next picture. (A locker shrugs off a plain kill, by
# design: its group is killed outright after 5 s.) The screen's own (the shell, g4-settingsd) stay.
clean() {
	s stop-runs > /dev/null         # (the compositor too, after a picture with glass)
	xdotool key Escape; sleep 1.5
}

# A banner, at the top right: banner_wait before what brings it (the pointer goes to its place: resting on a banner keeps it, so
# it's still there once it has slid in and stopped), then banner_in, until something is there.
banner_wait() { xdotool mousemove 1900 130; sleep 1; GDK_SCALE=1 $B/vmshot $T/banner-before.png 1330 46 700 228 > /dev/null 2>&1; }
banner_in() {
	for _ in $(seq 1 ${1:-60}); do
		sleep .5; GDK_SCALE=1 $B/vmshot $T/banner-now.png 1330 46 700 228 > /dev/null 2>&1
		[ "$(compare -metric AE $T/banner-before.png $T/banner-now.png null: 2>&1 | cut -d' ' -f1)" -gt 3000 ] 2>/dev/null && { sleep 2; return 0; }
	done
	echo "no banner"; return 1
}

# (the pictures whose windows have a sidebar, and those of stacks, banners and the Dock's enlarged icons: with the compositor
# running, so that it's glass, and so that round corners are smooth, not cut out in steps)
GLASS=" stacks notify mail-banner reminders-alert access-keys tint files-quicklook files-server mail-invite music-cd music-visualiser photos-import spelling access-contrast archive-sit "
s mode $MODE > /dev/null; sleep 6
for name in "$@"; do
	echo "== $name ($MODE)"
	clean
	case $GLASS in *" $name "*) s glass > /dev/null || echo "no glass" ;; esac
	case $name in
	files-quicklook)
		open '^Pictures$' 900 560 40 60 3 $B/files/g4-files --view icons $H/Pictures || continue
		xdotool type --delay 60 'IMG_4122'; sleep 1; xdotool key ctrl+y; sleep 3
		geo $name; park; shot $name
		xdotool key Escape; sleep .6; quit '^Pictures$' $B/files/g4-files ;;
	files-tabs)
		open '^Documents$' 900 520 60 80 3 $B/files/g4-files --view list $H/Documents || continue
		xdotool key ctrl+t; sleep 1.5; xdotool key ctrl+l; xdotool type --delay 40 "$H/Pictures"; xdotool key Return; sleep 2
		geo $name '^Pictures$'; park; shot $name; quit '^Pictures$' $B/files/g4-files; quit '^Documents$' $B/files/g4-files ;;
	archive-compress)
		open '^Documents$' 860 500 80 80 3 $B/files/g4-files --view list $H/Documents || continue
		xdotool type --delay 60 'Tasman'; sleep 1
		eval "$(xdotool getwindowgeometry --shell "$(wid '^Documents$')")"
		xdotool mousemove $((X + 520)) $((Y + 140)); sleep .3; xdotool click 3; sleep 1.5
		geo $name '^Documents$'; shot $name; xdotool key Escape; quit '^Documents$' $B/files/g4-files ;;
	archive-sit)
		cp ${G4SITE_SIT:-$R/overlay/.shchk/archive-mac/files/big-lzw.sit} "$H/Downloads/Mum's Recipes.sit"
		open '^Downloads$' 760 460 80 90 3 $B/files/g4-files --view icons $H/Downloads || continue
		s run env G4_ARCHIVE_TEST_SLOW=4000000 $B/archive/g4-archive "$H/Downloads/Mum's Recipes.sit" > /dev/null; sleep 4
		geo $name; park; shot $name
		s stop $B/archive/g4-archive > /dev/null; sleep 1; quit '^Downloads$' $B/files/g4-files
		rm -rf "$H/Downloads/Mum's Recipes.sit" "$H/Downloads/Mum's Recipes" ;;
	contacts-edit)
		open '^Contacts$' 880 560 60 70 3 $B/contacts/g4-contacts || continue
		click '^Contacts$' 740 538; sleep 2
		geo $name '^Contacts$'; park; shot $name; xdotool key Escape; quit '^Contacts$' $B/contacts/g4-contacts ;;
	notes-picture)
		open '^Notes$' 880 560 60 70 2 $B/notes/g4-notes || continue
		click '^Notes$' 250 270; sleep 2
		geo $name '^Notes$'; park; shot $name; quit '^Notes$' $B/notes/g4-notes ;;
	stickies-fold)
		s run $B/stickies/g4-stickies > /dev/null; sleep 6
		id=$(xdotool search --onlyvisible --class stickies 2>/dev/null | tail -1)
		[ -n "$id" ] || id=$(xdotool search --onlyvisible --classname g4-stickies | tail -1)
		eval "$(xdotool getwindowgeometry --shell "$id")"
		xdotool mousemove $((X + WIDTH / 2)) $((Y + 10)); sleep .3; xdotool click --repeat 2 --delay 120 1; sleep 1.5
		echo "$((X - 400)) $((Y - 200)) 1200 750" > $D/$name.geo; park; shot $name
		xdotool mousemove $((X + WIDTH / 2)) $((Y + 10)); xdotool click --repeat 2 --delay 120 1; sleep 1
		s stop $B/stickies/g4-stickies > /dev/null; sleep 1 ;;
	text-macroman)
		printf 'Crème brûlée for Dad’s birthday\n\nCrème fraîche, 300 ml\nSugar for the top, brûléed till it cracks\nCafé on the side, and a piña colada for Uncle José\n' |
			sed 's/’/'"'"'/' | iconv -f UTF-8 -t MACINTOSH | tr '\n' '\r' > "$H/Documents/Crème Brûlée.txt"
		open 'Crème Brûlée' 600 300 140 120 2 $B/text/g4-text "$H/Documents/Crème Brûlée.txt" || continue
		geo $name 'Crème Brûlée'; park; shot $name; quit 'Crème Brûlée' $B/text/g4-text ;;
	text-find)
		open 'Tasman Itinerary' 820 420 80 90 2 $B/text/g4-text "$H/Documents/Tasman Itinerary.txt" || continue
		xdotool key ctrl+alt+f; sleep 1; xdotool type --delay 50 'Hut'; xdotool key Tab; xdotool type --delay 50 'hut'; sleep 1
		geo $name 'Tasman Itinerary'; park; shot $name; xdotool key Escape; quit 'Tasman Itinerary' $B/text/g4-text ;;
	calc-14)
		open '^Calculator$' 237 347 420 200 2 $B/calculator/g4-calculator || continue
		xdotool type --delay 250 '2+3*4='; sleep 1
		geo $name '^Calculator$'; park; shot $name; quit '^Calculator$' $B/calculator/g4-calculator ;;
	calc-programmer)
		s run $B/calculator/g4-calculator > /dev/null; wait_win '^Calculator$' 2 || continue
		xdotool key ctrl+3; sleep 1.5; s place '^Calculator$' 0 0 300 160 > /dev/null 2>&1
		xdotool type --delay 200 '2026'; sleep 1
		geo $name '^Calculator$'; park; shot $name; xdotool key ctrl+1; quit '^Calculator$' $B/calculator/g4-calculator ;;
	pictures-pdf)
		[ -f $H/Documents/Hut\ Tickets.pdf ] || s x python3 $TOOLS/sample-pdf.py "$H/Documents/Hut Tickets.pdf"
		open 'Hut Tickets' 900 600 50 60 3 $B/pictures/g4-pictures "$H/Documents/Hut Tickets.pdf" || continue
		geo $name 'Hut Tickets'; park; shot $name; quit 'Hut Tickets' $B/pictures/g4-pictures ;;
	photos-import)
		rm -rf $T/card && mkdir -p $T/card/DCIM/100CANON
		n=5101; for f in tonga-island anchorage wharariki totaranui kaiteriteri; do
			cp $SRC/branding/art/wallpapers/g4/large/$f.jpg $T/card/DCIM/100CANON/IMG_$n.JPG; n=$((n + 1)); done
		open '^Photos$' 960 620 30 60 4 $B/photos/g4-photos --import $T/card || continue
		geo $name '^Photos$'; park; shot $name; quit '^Photos$' $B/photos/g4-photos ;;
	videos-play)
		f=$(ls $H/Videos/*.m* 2>/dev/null | head -1)
		open '' 960 600 30 60 5 $B/videos/g4-videos "$f" || true
		sleep 6
		id=$(xdotool search --onlyvisible --classname g4-videos | tail -1); [ -n "$id" ] && xdotool windowactivate $id
		eval "$(xdotool getwindowgeometry --shell "$id")"; top=$(s extents $id | awk '{print $3}')
		echo "$X $((Y - top)) $WIDTH $((HEIGHT + top))" > $D/$name.geo
		xdotool mousemove $((X + WIDTH / 2)) $((Y + HEIGHT - 120)); sleep 1.2; shot $name
		s stop $B/videos/g4-videos > /dev/null; sleep 1 ;;
	books-page)
		f=$(ls $H/Books/*.epub | grep -i south | head -1)
		s run $B/books/g4-books "$f" > /dev/null; sleep 8
		id=$(xdotool getactivewindow); xdotool windowsize $id 1440 1000; xdotool windowmove $id 120 120; sleep 2
		geo $name; park; shot $name ;;
	books-themes)
		id=$(xdotool getactivewindow); eval "$(xdotool getwindowgeometry --shell "$id")"
		xdotool mousemove $((X + WIDTH - 150)) $((Y + 30)); sleep .3; xdotool click 1; sleep 1.5
		geo $name; shot $name; xdotool key Escape; s stop $B/books/g4-books > /dev/null; sleep 1 ;;
	dict-lookup)
		open 'Tasman Itinerary' 820 420 80 90 2 $B/text/g4-text "$H/Documents/Tasman Itinerary.txt" || continue
		xdotool mousemove $(at 'Tasman Itinerary' 300 98); sleep .3
		s run $B/dictionary/g4-dictionary --look-up tide > /dev/null; sleep 4
		geo $name 'Look Up'; shot $name; s stop $B/dictionary/g4-dictionary > /dev/null; sleep .5; quit 'Tasman Itinerary' $B/text/g4-text ;;
	fonts-install)
		open 'DejaVu Serif' 700 520 120 80 3 $B/fontbook/g4-fontbook /usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf || continue
		geo $name 'DejaVu Serif'; park; shot $name; quit 'DejaVu Serif' $B/fontbook/g4-fontbook ;;
	passwords-show)
		open '^Passwords$' 880 540 60 70 3 $B/passwords/g4-passwords || continue
		click '^Passwords$' 200 86; sleep 1.2; click '^Passwords$' 760 480; sleep 2.5
		geo $name '^Passwords$'; park; shot $name; xdotool key Escape; quit '^Passwords$' $B/passwords/g4-passwords ;;
	store-updates)
		# The App Store's Updates, with sample-store.py's apps on the computer: three have a newer version.
		python3 $TOOLS/sample-store.py $T/store > /dev/null
		mkdir -p $H/.cache/g4linux; printf '[Check]\nchecked=%d\nstate=available\nsays=\n' $(($(date +%s) + $(cat $T/clock) - 900)) > $H/.cache/g4linux/software-update
		open 'App Store' 960 620 30 60 8 env G4_STORE_OFFLINE=1 G4_STORE_PKGDB=$T/store/pkg G4_STORE_INDEX=$T/store/Packages $B/shell2/g4-store || continue
		xdotool key super+7; sleep 3
		geo $name 'App Store'; park; shot $name; quit 'App Store' $B/shell2/g4-store; rm -f $H/.cache/g4linux/software-update ;;
	update-inplace|update-all)
		# Software Update (sample-update.sh's stand-ins): next year's release, downloaded and ready to install in
		# place; and an update for everything, installing.
		$TOOLS/sample-update.sh $T/update-bin > /dev/null; rm -f $H/.cache/g4linux/software-update
		case $name in update-inplace) w=central ;; *) w=updating ;; esac
		open '^Software Update$' 780 600 120 60 4 env G4_SETTINGS_ROOT=$T/sysroot SAMPLE_UPDATE=$w PATH=$T/update-bin:$PATH $B/settings/g4-settings update || continue
		# (its window is at 240,120 on the screen; the button is on the right, under what it says)
		[ $w = updating ] && { press_blue 720 260 1060 640; sleep 4; }
		geo $name '^Software Update$'; park; shot $name
		quit '^Software Update$' $B/settings/g4-settings; rm -f $H/.cache/g4linux/software-update ;;
	console-search)
		# Console on a sample log (sample-logs.py, which stands in for /var/log), searching it for "usb".
		python3 $TOOLS/sample-logs.py $T/logs > /dev/null
		open '^Console' 920 560 40 60 3 env G4SITE_LOGS=$T/logs $B/console/g4-console /var/log/messages || continue
		sleep 1; xdotool key super+f; sleep .5; xdotool type --delay 60 'usb'; sleep 2
		geo $name '^Console'; park; shot $name; quit '^Console' $B/console/g4-console ;;
	disk-burn)
		# Disk Utility's Burn sheet: its own test build, whose drive is a file; the disc in it, as its helper would
		# describe one, from a stand-in; and a system bus of its own, so that none of the VM's disks is in the picture.
		mkdir -p $T/burn/bin $T/burn/sticks; truncate -s 412300000 "$T/burn/Kayaks 2026.iso"; : > $T/burn/drive
		printf '#!/bin/sh\nprintf "%%s\\n" "I present 1" "I media CD-R" "I status blank" "I rewritable 0" "I free 737280000" "I speed 4" "I speed 8" "I speed 16" "I speed 24"\n' > $T/burn/bin/pkexec
		chmod 755 $T/burn/bin/pkexec
		dbus-daemon --session --fork --print-address=1 --print-pid=3 > $T/burn/bus 3> $T/burn/bus.pid < /dev/null
		open 'Disk Utility' 900 560 50 60 4 env DBUS_SYSTEM_BUS_ADDRESS="$(cat $T/burn/bus)" G4_DISKUTIL_TEST_STICKS=$T/burn/sticks \
			G4_DISKUTIL_TEST_DISC=$T/burn/drive G4_DISKUTIL_TEST_IMAGE="$T/burn/Kayaks 2026.iso" PATH=$T/burn/bin:$PATH \
			$B/diskutil/g4-diskutil-test --select $T/burn/drive --sheet burn && { geo $name 'Disk Utility'; park; shot $name; quit 'Disk Utility' $B/diskutil/g4-diskutil-test; }
		runs_pid=$(cat $T/burn/bus.pid); [ -n "$runs_pid" ] && grep -qz dbus-daemon /proc/$runs_pid/cmdline 2>/dev/null && kill $runs_pid
		rm -f "$T/burn/Kayaks 2026.iso" ;;
	settings-energy|accents|corners|corners-nofx)
		case $name in settings-energy) p=energy t='^Energy Saver$' ;; accents) p=general t='^General$' ;; corners*) p=desktop t='^Desktop & Dock$' ;; esac
		hc=; case $name in corners*) hc=1 ;; esac
		# (Hot Corners: a choice at each corner, for the picture only: removed after it, and g4-shell told)
		[ -n "$hc" ] && printf '# Hot Corners, from System Settings > Desktop & Dock.\ntop-left=mission-control\ntop-right=notification-center\nbottom-left=desktop\nbottom-right=launchpad\n' > $H/.config/g4linux/hot-corners
		# (Hot Corners with Desktop Effects on, the compositor drawing the screen, as the page has it;
		# corners-nofx, for review only: without, its overview's two greyed and what they need said)
		[ $name = corners ] && s glass > /dev/null
		# (g4-compositor on Settings' PATH, as every G4 Linux 27 has it installed: its Desktop Effects
		# tab shows. Settings' own PATH: nothing here starts it.)
		mkdir -p $T/compbin && ln -sf $B/comp2x/g4-compositor $T/compbin/g4-compositor
		open "$t" 780 600 120 60 4 env G4_SETTINGS_ROOT=$T/sysroot PATH=$T/compbin:$PATH $B/settings/g4-settings $p || continue
		# (Desktop & Dock's last tab, then its Hot Corners… button: the dialog with the little screen)
		if [ -n "$hc" ]; then
			xdotool windowactivate --sync "$(wid "$t")" > /dev/null 2>&1; sleep .8
			# (the fourth of five tabs: Desktop Effects is the fifth, where g4-compositor is)
			click "$t" 506 43; sleep 1.5; click "$t" 295 85; sleep 2
			[ -n "$(wid '^Hot Corners$')" ] || echo "corners: no Hot Corners dialog"
		fi
		geo $name; park; shot $name
		[ -n "$hc" ] && { xdotool key Escape; sleep .5; }
		quit "$t" $B/settings/g4-settings
		[ $name = corners ] && s noglass
		[ -n "$hc" ] && { rm -f $H/.config/g4linux/hot-corners; xprop -root -f _G4_OPEN 8s -set _G4_OPEN hotcorners; } ;;
	browser-reader)
		$TOOLS/web-sample.sh start > /dev/null 2>&1
		open 'Coast Track' 960 1300 10 40 6 $B/browser/g4-browser "http://www.tramping.example/coast-track.html" || continue
		s run $B/browser/g4-browser "http://www.tramping.example/coast-track.html" > /dev/null; sleep 6
		xdotool key ctrl+shift+r; sleep 3; id=$(xdotool getactivewindow); xdotool windowsize $id 1000 1300; xdotool windowmove $id 1030 40; sleep 2
		echo "0 0 2048 1400" > $D/$name.geo; park; shot $name; s stop $B/browser/g4-browser > /dev/null; sleep 1 ;;
	browser-menu|browser-blocker)
		$TOOLS/web-sample.sh start > /dev/null 2>&1
		open 'Coast Track' 960 640 30 50 6 $B/browser/g4-browser "http://www.tramping.example/coast-track.html" || continue
		# (its menu button, at the toolbar's right end: above the window's content, as the toolbar is in its frame)
		click 'Coast Track' 937 -10; sleep 1.5
		# (a row chosen by its key, counted from the menu's foot: Request lighter version, or, above it, Turn off blocking)
		for _ in 1 2 3 4 5 $([ $name = browser-blocker ] && echo 6); do xdotool key Up; sleep .2; done; sleep .8
		geo $name 'Coast Track'; shot $name; xdotool key Escape; s stop $B/browser/g4-browser > /dev/null; sleep 1 ;;
	reminders-alert)
		# (Reminders' helper, which a session starts, gives the alert: here one of its own, which takes the sample's reminders, due at
		# nine o'clock on their days, as said. Its banner stays until it's closed: by its number, the last in the day's list)
		rm -rf $T/rem-keep $T/rem-state && cp -a $H/.local/share $T/rem-keep; mkdir -p $T/rem-state/g4linux
		printf '[%s]\nsaid=4102444800\n' r1 r2 r3 r4 m3 > $T/rem-state/g4linux/reminders.ini
		s run env XDG_STATE_HOME=$T/rem-state $B/reminders/g4-reminders --daemon > /dev/null; sleep 1
		# (the window is lower than where the banner comes, and the look at that place is taken first: on a busy machine the
		# reminder can be due before the window is in its place)
		banner_wait
		open '^Reminders$' 860 540 70 140 3 env G4_REMINDERS_TEST="go=0,add=Ring Mere about the kayaks,duein=25" $B/reminders/g4-reminders || continue
		banner_in; echo "1300 0 748 500" > $D/$name.geo; shot $name; park
		s x gdbus call --session --dest org.freedesktop.Notifications --object-path /org/freedesktop/Notifications \
			--method org.freedesktop.Notifications.CloseNotification "$(tail -n 1 $H/.cache/g4linux/notifications.jsonl | sed 's/^{"id": \([0-9]*\).*/\1/')" > /dev/null
		quit '^Reminders$' $B/reminders/g4-reminders       # (its helper too)
		rm -rf $H/.local/share && cp -a $T/rem-keep $H/.local/share ;;
	mail-account)
		open '^Inbox' 1000 640 10 50 12 env SSL_CERT_FILE=$T/mailsrv/ca.pem $B/mail/g4-mail || continue
		act Mail add-account; sleep 3
		geo $name; park; shot $name; xdotool key Escape; quit '^Inbox' $B/mail/g4-mail ;;
	mail-banner)
		$TOOLS/mail-sample.sh start > /dev/null 2>&1; $TOOLS/mail-sample.sh home > /dev/null; sleep 2
		open '^Inbox' 1000 640 10 50 12 env SSL_CERT_FILE=$T/mailsrv/ca.pem $B/mail/g4-mail || continue
		sleep 6; now=$(($(date +%s) + $(cat $T/clock))); m=$T/mailsrv/mail/aroha/Maildir/new/$now.g4site.eml
		banner_wait
		printf 'From: Coast Track Kayaks <bookings@kayaks.example.com>\r\nTo: Aroha Tane <aroha.tane@example.com>\r\nSubject: Your kayaks are confirmed\r\nDate: %s\r\nMessage-ID: <%s@kayaks.example.com>\r\nMIME-Version: 1.0\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: 8bit\r\n\r\nKia ora Aroha, two single kayaks for Saturday 9 January are confirmed. See you at Mārahau at 8:30.\r\n' \
			"$(date -R -d @$now)" "$now" > $T/banner.eml
		touch -d @$now $T/banner.eml; mv $T/banner.eml $m      # (Mail's list goes by when it came, which is the file's own time)
		banner_in; echo "1300 0 748 500" > $D/$name.geo; shot $name; park
		rm -f $m; quit '^Inbox' $B/mail/g4-mail ;;
	notify)
		banner_wait; s x notify-send -a Calendar -i g4-calendar "Choir" "7:00 pm at St Andrew's hall" > /dev/null
		banner_in; echo "1300 0 748 500" > $D/$name.geo; shot $name; park ;;
	today)
		# (a fine day in Nelson, by the pictures' clock; then the menu bar's last item, at its right end: Search is the one before it)
		$TOOLS/sample-weather.py $H $(($(date +%s) + $(cat $T/clock)))
		xdotool mousemove 1990 22; sleep .3; xdotool click 1; sleep 3
		# (closed by its icon again: Escape doesn't close the panel, and while it's open, Escape reaches nothing else)
		echo "1368 44 680 1390" > $D/$name.geo; shot $name; xdotool mousemove 1990 22; sleep .3; xdotool click 1; sleep 1; park ;;
	screenshot)
		s x $B/shell2/g4-shell --open screenshot; sleep 2.5
		# (closed by Escape, or else by its own close button, at its bar's left end: an Escape can be lost)
		echo "524 1250 1000 230" > $D/$name.geo; shot $name; xdotool key Escape; sleep 1
		xdotool mousemove 590 1345; sleep .3; xdotool click 1; sleep 1; park ;;
	search-convert)
		s x $B/shell2/g4-shell --open search; sleep 1.5; xdotool type --delay 80 '12.4 km in miles'; sleep 2.5
		echo "424 150 1200 700" > $D/$name.geo; shot $name; xdotool key Escape; sleep 1 ;;
	volume)
		xdotool key XF86AudioRaiseVolume; sleep .6
		echo "824 1000 400 400" > $D/$name.geo; shot $name; sleep 2 ;;
	switch)
		open '^Reminders$' 720 480 260 130 2 $B/reminders/g4-reminders || continue
		open '^Calendar$' 900 600 90 90 3 $B/calendar/g4-calendar || continue
		open '^Notes$' 880 560 60 70 2 $B/notes/g4-notes || continue
		open '^Contacts$' 880 560 100 110 3 $B/contacts/g4-contacts || continue
		xdotool keydown super; sleep .3; xdotool key Tab; sleep 2
		# (its panel, for four programs, in the middle of the screen)
		echo "512 596 1024 344" > $D/$name.geo; shot $name; xdotool keyup super; sleep 1
		quit '^Contacts$' $B/contacts/g4-contacts; quit '^Notes$' $B/notes/g4-notes
		quit '^Calendar$' $B/calendar/g4-calendar; quit '^Reminders$' $B/reminders/g4-reminders ;;
	snap)
		# (Text, by its title bar: its window can be as narrow as half this screen, and Notes' can't, so that where that
		# would go is wider)
		open 'Tasman Itinerary' 620 440 300 200 2 $B/text/g4-text "$H/Documents/Tasman Itinerary.txt" || continue
		# (with the compositor, as a G4 that has it draws the snap: its glass under the window's place)
		$T/setroot $T/wall2x/aoraki-dusk.jpg
		s glass > /dev/null || echo "no glass"
		xdotool mousemove $(at 'Tasman Itinerary' 110 -33); xdotool mousedown 1; sleep .3
		for x in 600 400 200 60 20 0; do xdotool mousemove $x 700; sleep .2; done; sleep 2
		echo "0 52 1100 1400" > $D/$name.geo; shot $name; xdotool mouseup 1; sleep 1
		s noglass
		quit 'Tasman Itinerary' $B/text/g4-text ;;
	lock)
		s run env G4_LOCK_SAMPLE=1 $B/lock/g4-lock --session > /dev/null; sleep 3
		# (the plain screen comes first, until the lock screen's own window is ready: given time for it)
		s run env G4_LOCK_SAMPLE=1 $B/lock/g4-lock --now > /dev/null; sleep 12
		echo "424 268 1200 1000" > $D/$name.geo; shot $name
		s stop $B/lock/g4-lock > /dev/null; sleep 2
		# (The locker's window stays after the locker is stopped, by design: a killed locker never unlocks. Its
		# X resources, on this screen only, cleared, or every picture after it would be the lock screen.)
		for w in $(xdotool search --name '^Lock Screen$' 2>/dev/null); do
			xprop -id $w WM_CLASS 2>/dev/null | grep -q '"g4-lock"' && xkill -id $w > /dev/null 2>&1
		done
		# (and the screen's lock state, which the stopped locker leaves at "locked": the menu bar holds back every
		# banner while it says so)
		xprop -root -f _G4_LOCK_STATE 8s -set _G4_LOCK_STATE unlocked; sleep 1 ;;
	savers)
		s run $B/savers/aurora --test > /dev/null; sleep 10
		geo $name; shot $name; s stop $B/savers/aurora > /dev/null; sleep 1 ;;
	welcome)
		[ -x $B/shell2/g4-welcome ] || (cd $B/shell2 && nice make g4-welcome CFLAGS="-O2 -g" > welcome-build.log 2>&1) || { echo "welcome build failed"; continue; }
		s x env GDK_SCALE=1 G4_WELCOME_SILENT=1 G4_WELCOME_GL=0 $B/shell2/g4-welcome --still 28.6 $D/welcome.png > $T/welcome.log 2>&1
		mv -f $D/welcome.png $D/$name-$MODE.png 2>/dev/null && echo "detail/$name-$MODE.png"; rm -f $D/welcome-gl.png
		echo "0 0 2048 1536" > $D/$name.geo ;;
	installer)
		# (its tests' stand-in for the installing itself, which touches no disk: here with a disk of nobody's make, and slow
		# enough to be caught part of the way through the copying)
		sed 's/FUJITSU MHV2060AH/Internal Disk/' $SRC/apps/setup/tests/fake-install > $T/fake-install; chmod 755 $T/fake-install
		s run env G4_INSTALL_BACKEND=$T/fake-install FAKE_LOG=$T/fake-install.log FAKE_SCENARIO=blank FAKE_POWER=yes FAKE_SPEED=2.5 \
			G4_SETUP_SAY_PAGE=1 $B/setup/g4-installer > /dev/null; sleep 8
		for _ in 1 2 3 4 5 6; do xdotool key Return; sleep 2.5; done; sleep 3
		# Its confirming sheet first (the wall's "Prompts as sheets"), then Erase and Install
		# (the sheet's second button) and the copy under way, with its percentage.
		geo installer-sheet; park; shot installer-sheet
		xdotool key Tab; sleep .3; xdotool key space; sleep 17
		geo $name; park; shot $name; s stop $B/setup/g4-installer > /dev/null; sleep 1 ;;
	stacks)
		# (Documents: the first of the two folders at the Dock's right end. It opens as a fan up to ten things, and the page's close-up
		# has room for six: the others are elsewhere meanwhile)
		touch -r $H/Documents $T/documents.when; rm -rf $T/documents.rest; mkdir $T/documents.rest
		for f in "Reading List.txt" Receipts "Speech for Nana's 80th.txt" "Tide Clock" Tramping; do mv "$H/Documents/$f" $T/documents.rest/; done
		touch -r $T/documents.when $H/Documents; sleep 1
		xdotool mousemove ${STACK_AT:-1412} 1486; sleep .6; xdotool click 1; sleep 2.5
		echo "1100 700 800 836" > $D/$name.geo; shot $name; xdotool key Escape; sleep 1
		# (back again, and everything in Documents changed at the same moment, as in a new home: the last to come in is on the Dock's icon)
		mv $T/documents.rest/* $H/Documents/; chmod u+rw $H/Documents/*; touch -r $T/documents.when $H/Documents ;;
	genie|cube|wobbly)
		# The compositor's (comp2x: 2x, software GL allowed), slowed so a still catches it mid-way.
		# (for the Genie high enough up to have somewhere to pour to)
		open '^Notes$' $([ $name = genie ] && echo 720 440 60 136 || echo 880 560 420 260) 2 $B/notes/g4-notes || continue
		[ $name = wobbly ] && { mkdir -p $H/.config/g4linux; echo "wobbly=1" > $H/.config/g4linux/effects; }
		$T/setroot $T/wall2x/aoraki-dusk.jpg
		s glass G4_EFFECTS_SLOW=10 > /dev/null || echo "no glass"
		case $name in
		genie) xdotool key super+m; sleep 2.4 ;;
		cube) s signal USR2 $B/comp2x/g4-compositor > /dev/null; sleep 2.6 ;;
		wobbly) xdotool mousemove $(at '^Notes$' 600 16); xdotool mousedown 1; sleep .3
			# (moving as the picture is taken: the sway shows only in motion)
			( for i in $(seq 1 40); do xdotool mousemove $((1000 + (i % 8) * 60)) $((560 + (i % 5) * 30)); sleep .04; done ) &
			sleep .5 ;;
		esac
		case $name in genie) g="0 256 2048 1280" ;; cube) g="0 0 2048 1536" ;; *) g="700 300 1300 1000" ;; esac
		echo "$g" > $D/$name.geo; shot $name
		[ $name = wobbly ] && { xdotool mouseup 1; rm -f $H/.config/g4linux/effects; }
		s noglass; s stop $B/notes/g4-notes > /dev/null; sleep 1 ;;
	mail-invite)
		# An invitation (mail-sample.sh's, to a book club), chosen in the list: Calendar reads it, and Mail asks.
		$TOOLS/mail-sample.sh start > /dev/null 2>&1; $TOOLS/mail-sample.sh home > /dev/null; sleep 2
		open '^Inbox' 1000 640 10 50 12 env SSL_CERT_FILE=$T/mailsrv/ca.pem PATH=$B/calendar:$PATH $B/mail/g4-mail || continue      # (it asks g4-calendar, by name)
		# (the second in the list; xdotool counts a title bar twice, so 199 is 251 down its picture)
		click '^Inbox' 340 ${INVITE_Y:-199}; sleep 5
		geo $name '^Inbox'; park; shot $name; quit '^Inbox' $B/mail/g4-mail ;;
	files-server)
		printf 'sftp://shed.local/home/aroha\ndavs://cloud.tramping.example/club\nftp://scanner.local/\n' > $H/.config/g4linux/servers
		open '^Documents$' 860 540 80 80 3 $B/files/g4-files --view icons $H/Documents || continue
		xdotool key super+k; sleep 2.5
		geo $name; park; shot $name; xdotool key Escape; sleep .6; quit '^Documents$' $B/files/g4-files; rm -f $H/.config/g4linux/servers ;;
	music-visualiser)
		# (its first question, how lively, answered already; OpenGL in software, for the picture alone)
		# (with --library, Music keeps its settings in a file of its own: music-test.conf)
		c=$H/.config/g4linux/music-test.conf; cp $c $T/music.keep 2> /dev/null; printf '[Visualiser]\ncalm=false\n' > $c
		open '^Music$' 960 640 30 50 6 env G4_MUSIC_SOFTWARE_GL=1 LP_NUM_THREADS=3 G4_VISUAL_EFFECT=${EFFECT:-aurora} G4_VISUAL_LEVEL=3 G4_VISUAL_HEAT=0 \
			$B/music/g4-music --library $H/Music --view albums --play || continue
		xdotool key super+t; sleep 14
		geo $name '^Music$'; park; shot $name; quit '^Music$' $B/music/g4-music
		rm -f $c; [ -f $T/music.keep ] && mv $T/music.keep $c ;;
	music-cd)
		HOME=$H python3 $TOOLS/sample-discs.py cd $T/cd > /dev/null
		open '^Music$' 960 640 30 50 6 env G4SITE_MUSIC=/home/${H##*/}/Music G4SITE_CD=$T/cd G4_MUSIC_CD=$T/cd $B/music/g4-music --library $H/Music --view albums || continue
		# (in the sidebar, under Devices, below Radio)
		sleep 4; click '^Music$' ${CD_AT:-90 305}; sleep 3
		geo $name '^Music$'; park; shot $name; quit '^Music$' $B/music/g4-music ;;
	videos-dvd|videos-disc)
		# (videos-disc: the library with the disc first in it; videos-dvd: playing it, the controls up)
		d=${T%/*}/tasman-summer.iso; [ -f $d ] || python3 $TOOLS/sample-discs.py dvd $d
		if [ $name = videos-disc ]; then
			open '^Videos$' 960 600 30 60 7 env G4_VIDEOS_DRIVES=$d $B/videos/g4-videos || continue
			geo $name '^Videos$'; park; shot $name; quit '^Videos$' $B/videos/g4-videos
		else
			open '' 960 600 30 60 9 env G4_VIDEOS_DRIVES=$d $B/videos/g4-videos $d || true
			id=$(xdotool search --onlyvisible --classname g4-videos | tail -1); [ -n "$id" ] && xdotool windowactivate $id
			eval "$(xdotool getwindowgeometry --shell "$id")"; top=$(s extents $id | awk '{print $3}')
			echo "$X $((Y - top)) $WIDTH $((HEIGHT + top))" > $D/$name.geo
			xdotool mousemove $((X + WIDTH / 2)) $((Y + HEIGHT - 120)); sleep 1.2; shot $name
			s stop $B/videos/g4-videos > /dev/null; sleep 1
		fi ;;
	access-text|access-pane|access-typing)
		case $name in
		access-text) access text-size=150 ;;
		*) access contrast=no reduce-motion=yes zoom=no sticky-keys=yes sticky-sound=yes slow-keys=no bounce-keys=yes bounce-keys-delay=300 mouse-keys=yes ;;
		esac
		open '^Accessibility$' 668 620 120 40 4 env G4_SETTINGS_ROOT=$T/sysroot $B/settings/g4-settings access || continue
		# (its tabs: Seeing, Keyboard, Pointer)
		[ $name = access-typing ] && { click '^Accessibility$' 334 43; sleep 1.5; }
		geo $name '^Accessibility$'; park; shot $name; quit '^Accessibility$' $B/settings/g4-settings; access ;;
	access-contrast)
		access contrast=yes
		open '^Reminders$' 860 540 70 70 3 env G4_REMINDERS_TEST=go=all $B/reminders/g4-reminders || continue
		geo $name '^Reminders$'; park; shot $name; quit '^Reminders$' $B/reminders/g4-reminders; access ;;
	access-keys)
		# The Dock by keyboard: the ring on the icon chosen, with its name.
		# (the pointer out of the way first: moved after, it takes the name away and the Dock moves to it)
		park; xdotool key ctrl+alt+d; sleep 1; xdotool key Home; sleep .3; for _ in 1 2 3 4 5; do xdotool key Right; sleep .3; done; sleep 1
		echo "400 1200 1248 336" > $D/$name.geo; shot $name; xdotool key Escape; sleep 1 ;;
	access-zoom)
		access zoom=yes
		open '^Notes$' 880 560 60 70 2 $B/notes/g4-notes || continue
		xdotool mousemove $(at '^Notes$' 560 130); sleep .5; xdotool keydown ctrl; for _ in 1 2 3 4 5 6 7 8; do xdotool click 4; sleep .3; done; xdotool keyup ctrl; sleep 2
		echo "0 0 2048 1536" > $D/$name.geo; shot $name
		xdotool keydown ctrl; for _ in 1 2 3 4 5 6 7 8 9; do xdotool click 5; sleep .3; done; xdotool keyup ctrl
		quit '^Notes$' $B/notes/g4-notes; access ;;
	spelling)
		keep
		open '^Notes$' 880 560 60 70 2 $B/notes/g4-notes || continue
		xdotool key super+n; sleep 1.5; xdotool type --delay 60 'Christmas at the bach'; xdotool key Return; sleep .3
		xdotool type --delay 60 'Tommorow: '; xdotool type --delay 60 "$(printf 'k\u016bmara, feijoas, a pavlova')"; sleep 4
		# (the menu of the word with a line under it: a right click on it)
		click '^Notes$' ${WORD_AT:-480 110} 3; sleep 2
		geo $name '^Notes$'; shot $name; xdotool key Escape; sleep .5; s stop $B/notes/g4-notes > /dev/null; sleep 1; back ;;
	tint)
		# Every icon in the accent, the Dock magnified under the pointer.
		f=$H/.config/g4linux/appearance; cp $f $T/appearance.keep
		printf 'accent=purple\ntint-apps=yes\n' >> $f; s mode $MODE > /dev/null; sleep 9
		xdotool mousemove 1024 1480; sleep 1; xdotool mousemove 1060 1484; sleep 2
		echo "560 1000 1000 536" > $D/$name.geo; shot $name; park
		cp $T/appearance.keep $f; s mode $MODE > /dev/null; sleep 7 ;;
	launchpad-folder)
		s x $B/shell2/g4-shell --open launchpad; sleep 4
		# (the Utilities folder: Launchpad's last, in its fourth row, seventh column on this screen; its search
		# finds programs, not folders)
		xdotool mousemove ${FOLDER_AT:-1846 930}; sleep .3; xdotool click 1; sleep 3
		echo "324 268 1400 1000" > $D/$name.geo; shot $name; xdotool key Escape; sleep 1; xdotool key Escape; sleep 1 ;;
	*) echo "no such picture: $name" ;;
	esac
done
s stop-runs > /dev/null; s mode light > /dev/null
