#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Every app for the launch page, at 2x, in Light and then Dark, on the screen shots.sh
# makes (run "shots.sh screen" and "shots.sh shell" first), with the sample home
# (sample-home.py). Each app is opened with its sample content, sized as it would be on a
# 12-inch PowerBook (logical pixels), shot in Light, switched to Dark in place (as System
# Settings does it: the app restyles without restarting), shot again, and closed.
#   bin/forge run site/tasman/tools/shoot-apps.sh [APP...]
set -u
. "$(dirname "$0")/repo.sh"; R=$REPO
SRC=${G4SITE_SRC:-$R}      # (the tree the programs come from: shots.sh)
TOOLS=$(cd "$(dirname "$0")" && pwd)
S=$TOOLS/shots.sh
T=${G4SITE_TMP:-$HOME/work/site27/s1}
B=$T/build
H=${G4SITE_HOME:-$T/home/aroha}
BR=${G4SITE_ROOT:-$HOME/work/site27/root}
export DISPLAY=${G4SITE_DISPLAY:-:281}

s() { "$S" "$@"; }
wait_win() {
	for _ in $(seq 1 60); do
		xdotool search --onlyvisible --name "$1" > /dev/null 2>&1 && { sleep $(( ${2:-2} + 3 )); return 0; }
		sleep .5
	done
	echo "no window '$1'"; return 1
}
# The pointer out of the way (no hover, no tooltips): the screen's right edge, halfway down.
park() { xdotool mousemove 2044 760; sleep .8; }
# The apps with frosted glass (g4glass.h): their sidebar is glass only while the compositor draws it, so
# they're shot with it running (comp2x: the 2x copy, the wallpaper at the screen's own size on the root
# for it to frost), as people with the effects on see them.
GLASS=" $(cd $SRC/apps && ls -d */g4glass.h | sed 's|/.*||' | tr '\n' ' ')"
glass_on() { s glass > /dev/null || echo "no glass"; }
glass_off() { s noglass; }
# NAME TITLE W H X Y WAIT CMD...: the app opened fresh in Light, shot, closed; then the
# same in Dark (as someone who uses Dark sees it), and back to Light for the next.
app() {
	local name=$1 title=$2 w=$3 h=$4 x=$5 y=$6 wait=$7 bin a glass=no; shift 7
	for a in "$@"; do case $a in $B/*) bin=$a; break ;; esac; done   # the app's own program
	case "$GLASS" in *" ${name#app-} "*) glass=yes; glass_on ;; esac
	for mode in light dark; do
		# (After a switch, g4-settingsd starts again: an app opened before it says the menu bar
		# shows the menus would draw its own menu row. So wait for it.)
		[ $mode = dark ] && { s mode dark > /dev/null; sleep 6; }
		type -t before_open > /dev/null && before_open
		# (one that never showed is stopped, or it might yet, in front of the next)
		s run "$@" > /dev/null; wait_win "$title" $wait || { s stop "$bin" > /dev/null; continue; }
		s place "$title" $w $h $x $y > /dev/null; sleep 1
		type -t after_open > /dev/null && after_open
		park; s win "$title" "$name-$mode"
		s close "$title" > /dev/null; sleep 1.5; s stop "$bin" > /dev/null; sleep 1
	done
	[ $glass = yes ] && glass_off
	s mode light > /dev/null; sleep 6
	unset -f after_open before_open
}

shoot() {
	case $1 in
	files) app app-files '^Pictures$' 940 600 40 60 3 $B/files/g4-files --view gallery $H/Pictures ;;
	notes) app app-notes '^Notes$' 880 560 60 70 2 $B/notes/g4-notes ;;
	voicememos) app app-voicememos 'Voice Memos' 860 520 60 80 2 $B/voicememos/g4-voicememos ;;
	text) app app-text 'Tasman Itinerary' 820 540 80 70 2 $B/text/g4-text "$H/Documents/Tasman Itinerary.txt" ;;
	pictures) app app-pictures 'IMG_4120' 900 640 50 32 3 $B/pictures/g4-pictures --markup $H/Pictures/IMG_4120.jpg ;;
	photos)
		s x $B/photos/g4-photos --index > /dev/null 2>&1
		app app-photos '^Photos$' 960 620 30 60 4 $B/photos/g4-photos ;;
	# Covers from the middle of the shelf, with albums standing on both sides.
	music) app app-music '^Music$' 960 640 30 50 5 env G4_MUSIC_COVERS_START=4 $B/music/g4-music --library $H/Music --view covers ;;
	videos)
		# Its thumbnails made first (a library's first look makes them in the background).
		s run $B/videos/g4-videos > /dev/null; wait_win '^Videos$' 25; s close '^Videos$' > /dev/null; sleep 2; s stop $B/videos/g4-videos > /dev/null
		app app-videos '^Videos$' 960 600 30 60 5 $B/videos/g4-videos ;;
	books) app app-books '^Books$' 920 600 40 60 3 $B/books/g4-books ;;
	# (The words are an App Store download in Tasman: a copy of them, from the dictionary-data package's files.)
	dictionary) app app-dictionary 'Dictionary' 820 540 80 70 2 env G4_DICTIONARY_DIR=$T/dictdata $B/dictionary/g4-dictionary mineral ;;
	fontbook)
		# Inter, the desktop's own type (searched for: the VM has fonts G4 Linux doesn't).
		after_open() { xdotool key ctrl+f; sleep .5; xdotool type --delay 60 'Inter'; sleep 1.5; xdotool key Tab Down; sleep 2; }
		app app-fontbook 'Fonts)$' 920 580 40 60 3 $B/fontbook/g4-fontbook ;;
	console) app app-console '^Console' 920 560 40 60 3 $B/console/g4-console ;;
	# Activity Monitor on figures recorded on a PowerBook (out/site27/kit-powerbook), four minutes of them, so that its
	# graphs are full. (aroha.c: it sees that PowerBook's processes, and can signal none of this computer's.)
	activity)
		local f=${G4SITE_FIGURES:-$R/out/site27/kit-powerbook/figures.json.gz} mode
		[ -f "$f" ] || { echo "activity: no figures from a PowerBook yet ($f)"; return; }
		printf '#!/bin/sh\nwhile read -r _; do cat "$G4SITE_G4/altivec"; done\n' > $T/altivec-answer; chmod 755 $T/altivec-answer
		glass_on
		for mode in light dark; do
			[ $mode = dark ] && { s mode dark > /dev/null; sleep 6; }
			printf '[Activity]\nview=0\ninterval=2\n' > $H/.config/g4linux/activity.conf
			rm -rf "${T:?}/g4"; mkdir -p $T/g4
			s run python3 -B $TOOLS/replay.py "$f" $T/g4 > /dev/null; sleep 1.5
			s run env G4SITE_G4=$T/g4 G4_ACTIVITY_ALTIVEC_HELPER=$T/altivec-answer G4_ACTIVITY_NO_UNIQUE=1 $B/activity/g4-activity > /dev/null
			wait_win 'Activity Monitor' 1 || { s stop-runs > /dev/null; continue; }
			s place 'Activity Monitor' 920 600 40 50 > /dev/null; park; sleep ${ACTIVITY_WAIT:-235}
			s win 'Activity Monitor' app-activity-$mode
			s close 'Activity Monitor' > /dev/null; sleep 1.5; s stop $B/activity/g4-activity > /dev/null; s stop $TOOLS/replay.py > /dev/null
		done
		glass_off; s mode light > /dev/null; sleep 6
		[ -n "${G4SITE_FIGURES:-}" ] || touch ${G4SITE_OUT:-$R/out/site27/shots/raw}/app-activity.powerbook ;;
	diskutil) app app-diskutil 'Disk Utility' 900 560 50 60 3 $B/diskutil/g4-diskutil ;;
	calculator) app app-calculator '^Calculator$' 237 347 420 200 2 $B/calculator/g4-calculator ;;
	contacts) app app-contacts '^Contacts$' 880 560 60 70 3 $B/contacts/g4-contacts ;;
	calendar) app app-calendar '^Calendar$' 980 640 20 50 4 $B/calendar/g4-calendar ;;
	reminders) app app-reminders '^Reminders$' 860 540 70 70 3 env G4_REMINDERS_TEST=go=all $B/reminders/g4-reminders ;;
	passwords)
		# (one of the websites chosen, so the details above the list are filled in)
		# (the list's second row, the choir's website, in the window's own coordinates: under its title bar)
		after_open() { xdotool mousemove --window "$(xdotool search --onlyvisible --name '^Passwords$' | head -1)" 440 392 click 1; sleep 1.5; }
		app app-passwords '^Passwords$' 880 540 60 70 3 $B/passwords/g4-passwords ;;
	settings)
		# (Its pretend root, shots.sh shell: Tasman's wallpapers. The wallpaper setting is the system's own Aoraki
		# Dusk for these, as on a Mac that kept the default, so that's the one selected; the screen's own back after.)
		wf=$H/.config/g4linux/wallpaper; cp $wf $T/wallpaper.keep 2>/dev/null
		echo $T/sysroot/usr/share/g4linux/wallpapers/aoraki-dusk.jpg > $wf
		app app-settings '^Desktop & Dock$' 780 600 120 60 4 env G4_SETTINGS_ROOT=$T/sysroot $B/settings/g4-settings desktop
		[ -f $T/wallpaper.keep ] && mv $T/wallpaper.keep $wf ;;
	# Software Update, with nothing newer to get (sample-update.sh's stand-ins: nobody is asked).
	update)
		$TOOLS/sample-update.sh $T/update-bin; rm -f $H/.cache/g4linux/software-update
		app app-update '^Software Update$' 780 600 120 60 4 env G4_SETTINGS_ROOT=$T/sysroot PATH=$T/update-bin:$PATH $B/settings/g4-settings update ;;
	terminal)
		after_open() { xdotool type --delay 30 'ls'; xdotool key Return; sleep .5; xdotool type --delay 30 'head -7 Documents/Tasman*'; xdotool key Return; sleep 1.5; }
		app app-terminal 'aroha@g4' 760 470 120 90 2 $B/terminal/g4-terminal ;;
	help) echo "help: shoot-extra.sh help" ;;
	# Podcasts on its made-up shows (podcast-sample.sh start), an episode playing, two more in Up Next.
	podcasts)
		$TOOLS/podcast-sample.sh start
		if [ ! -d $H/.local/share/g4linux/podcasts ]; then
			G4_PODCASTS_SINK="fakesink sync=true" s run $B/podcasts/g4-podcasts $($TOOLS/podcast-sample.sh where)/shows.opml > /dev/null
			wait_win 'Podcasts' 6; xdotool key Return; sleep 14
			xdotool key super+1; sleep 1; xdotool key Down Down Down super+u Down Down super+u; sleep 1
			s close 'Podcasts' > /dev/null; sleep 2; s stop $B/podcasts/g4-podcasts > /dev/null; sleep 1
			rm -rf $T/pod-keep; cp -a $H/.local/share/g4linux/podcasts $T/pod-keep
		fi
		# (alike for both: else the second opens with the first's episode in its bar already, and the space pauses it)
		before_open() { [ ! -d $T/pod-keep ] || { rm -rf "${H:?}/.local/share/g4linux/podcasts"; cp -a $T/pod-keep $H/.local/share/g4linux/podcasts; }; }
		after_open() { xdotool key super+1; sleep 1; xdotool key Down; sleep .5; xdotool key space; sleep 5; xdotool key super+2; sleep 1.5; }      # (the shows, over what's playing)
		app app-podcasts '^Podcasts$' 960 620 30 60 4 env G4_PODCASTS_SINK="fakesink sync=true" $B/podcasts/g4-podcasts ;;
	# Lathe on a small program of Aroha's: two of its files side by side, and what it printed when it ran.
	# (once without a picture: it opens as it was left, so both then begin alike; and nothing built before, or make says
	# that its files are from the future, which by this screen's clock they are)
	lathe)
		local tide="$H/Documents/Tide Clock" kept=$H/.config/g4linux/lathe-sessions.ini
		local steps="open=$tide/tide.c|goto=20:1|do=win.split|open=$tide/tide.h|goto=8:1|do=win.task::run|wait|wait"
		rm -f "$kept" "$tide/main.o" "$tide/tide.o" "$tide/tide"
		s run env G4_LATHE_TEST_MS=700 G4_LATHE_TEST="$steps" $B/lathe/g4-lathe "$tide" > /dev/null; wait_win 'Tide Clock' 9
		s close 'Tide Clock' > /dev/null; sleep 1.5; s stop $B/lathe/g4-lathe > /dev/null; sleep 1; cp "$kept" $T/lathe.kept
		before_open() { cp $T/lathe.kept "$kept"; rm -f "$tide/main.o" "$tide/tide.o" "$tide/tide"; }
		app app-lathe 'Tide Clock' 980 640 20 50 9 env G4_LATHE_TEST_MS=700 G4_LATHE_TEST="$steps" $B/lathe/g4-lathe "$tide" ;;
	# The Guide at its page of shortcuts, its pages as `make install` puts them (the English ones: the others are drafts).
	guide)
		mkdir -p $T/guide && cp $B/guide/pages/*.md $T/guide/ && sed '/^[A-Za-z][A-Za-z]*\[/d' $B/guide/pages/topics > $T/guide/topics
		app app-guide '^Keyboard shortcuts' 940 620 40 60 4 env G4_GUIDE_DIR=$T/guide $B/guide/g4-guide keyboard-shortcuts ;;
	# Backups, on a week of them (sample-backups.py): the itinerary as it was two days ago, and what's in it.
	backups)
		python3 $TOOLS/sample-backups.py $T/backups $H > /dev/null
		app app-backups '^Backups$' 980 600 20 60 8 env G4_BACKUP_ENGINE=$T/backups/engine G4_BACKUP_AS_ROOT=/usr/bin/env G4_BACKUP_STATE_DIR=$T/backups \
			G4_BACKUP_RUN_DIR=$T/backups G4_BACKUPS_NO_UNIQUE=1 "G4_BACKUPS_TEST=date=4,go=Documents,find=Documents/Tasman Itinerary.txt" $B/backups/g4-backups ;;
	# Camera, counting down from ten; what it sees is a photograph (build-apps.sh's own copy of it reads one).
	camera)
		mkdir -p $H/.config/g4linux; printf '[Camera]\nmirror=false\ntimer=10\n' > $H/.config/g4linux/camera.ini
		convert $SRC/branding/art/wallpapers/g4/large/tonga-island.jpg -resize '640x480^' -gravity center -extent 640x480 -depth 8 rgb:$T/camera.rgb
		# (a click on the shutter, once the window's in its place: ten seconds to go, of which the picture shows the eighth or so)
		# (taken at once, G4SITE_MOVING: waited for till it's still, the countdown would be over)
		after_open() { sleep 1; xdotool mousemove 1020 1230; sleep .3; xdotool click 1; sleep 1.4; }
		export G4SITE_MOVING=1
		app app-camera '^Camera$' 640 586 190 60 2 env G4SITE_CAMERA=$T/camera.rgb G4_CAMERA_TEST=pattern:yuyv:640x480@5 $B/camera/g4-camera
		unset G4SITE_MOVING ;;
	# Scan, on a made-up scanner (sample-scan.py: the stand-in from its own tests, on this screen's own bus): a page of an
	# album on the glass, its photograph chosen.
	scan)
		python3 -B $TOOLS/sample-scan.py $T/scan $SRC > /dev/null || { echo "scan: no picture of it"; return; }
		s run python3 -I $T/scan/scanner.py 0 $T/scan/log --avahi > /dev/null
		# (Scan asks who's there once, as it starts: its stand-in has to be on the bus by then)
		s x gdbus wait --session --timeout 60 org.freedesktop.Avahi || echo "scan: no picture of it: its scanner didn't start"
		app app-scan '^Scan$' 860 620 80 60 9 env G4_SCAN_BUS=session \
			G4_SCAN_STEPS=wait,wait,wait,overview,wait,mark$(cat $T/scan/photo),format1 $B/scan/g4-scan
		s stop $T/scan/scanner.py > /dev/null ;;
	mail) app app-mail '^Inbox' 1000 640 10 50 12 env SSL_CERT_FILE=$T/mailsrv/ca.pem $B/mail/g4-mail ;;
	browser)
		after_open() { sleep 4; xdotool key ctrl+shift+r; sleep 4; }
		# The page from a made-up site in the VM (web-sample.sh: www.tramping.example), then Reader.
		app app-browser 'Coast Track' 960 640 30 50 5 $B/browser/g4-browser "http://www.tramping.example/coast-track.html" ;;
	*) echo "shoot-apps: no app $1" ;;
	esac
}

# (Light to begin with, whatever a run that was stopped half way left)
grep -q '^mode=dark' $H/.config/g4linux/appearance 2> /dev/null && { s mode light > /dev/null; sleep 6; }
for a in "$@"; do shoot $a; done
