#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The launch page's other shots, at 2x on shots.sh's screen: Stickies on the desktop,
# Archive Utility at work, the App Store, Mail (on this site's own test mail server,
# mail-sample.sh) and Help (a session under way, made up).
#   bin/forge run site/tasman/tools/shoot-extra.sh [light|dark] SHOT...
set -u
. "$(dirname "$0")/repo.sh"; R=$REPO
SRC=${G4SITE_SRC:-$R}      # (the tree the programs come from: shots.sh)
TOOLS=$(cd "$(dirname "$0")" && pwd)
S=$TOOLS/shots.sh
T=${G4SITE_TMP:-$HOME/work/site27/s1}
B=$T/build
H=${G4SITE_HOME:-$T/home/aroha}
OUT=${G4SITE_OUT:-$R/out/site27/shots/raw}
export DISPLAY=${G4SITE_DISPLAY:-:281}
MODE=${1:-light}; shift
s() { "$S" "$@"; }
wait_win() {
	for _ in $(seq 1 80); do
		xdotool search --onlyvisible --name "$1" > /dev/null 2>&1 && { sleep "${2:-4}"; return 0; }
		sleep .5
	done
	echo "no window '$1'"; return 1
}
park() { xdotool mousemove 2044 760; sleep .8; }
shot() { s still "$OUT/$1-$MODE.png" ${2:-} ${3:-} ${4:-} ${5:-} && echo "$1-$MODE"; }
done_with() { s close "$1" > /dev/null; sleep 1.5; s stop "$2" > /dev/null; sleep 1; }

# (Light too: a run that stopped half way may have left the screen Dark)
s mode $MODE > /dev/null; sleep 2
for what in "$@"; do
	case $what in
	stickies)
		s run $B/stickies/g4-stickies > /dev/null; sleep 5; park
		# The three notes over the wallpaper (logical 540,70 to 1010,450).
		shot app-stickies 1080 140 940 760
		s stop $B/stickies/g4-stickies > /dev/null; sleep 1 ;;
	archive)
		# Archive Utility at work: compressing the Pictures folder into a zip, slowly enough
		# (G4_ARCHIVE_TEST_SLOW, 0.2 s a block) for its progress window to be seen.
		rm -f "$H/Pictures.zip"
		G4_ARCHIVE_TEST_SLOW=200000 s run $B/archive/g4-archive --compress "$H/Pictures" > /dev/null
		wait_win 'Archive Utility' 2; park; s win 'Archive Utility' app-archive-$MODE
		done_with 'Archive Utility' $B/archive/g4-archive; rm -f "$H/Pictures.zip" ;;
	store)
		# Tasman's own shelves (this tree's store.conf), not the live site's (2026.12.5's), and
		# no fetching it afresh: a proxy that isn't there.
		# On the computer: what the disc puts there, so those say Open.
		mkdir -p $H/.cache/g4linux && cp $SRC/shell/store.conf $H/.cache/g4linux/store.conf
		python3 -B $TOOLS/sample-store.py $T/store-disc disc > /dev/null
		https_proxy=http://127.0.0.1:9 http_proxy=http://127.0.0.1:9 G4_STORE_PKGDB=$T/store-disc/pkg G4_STORE_INDEX=$T/store-disc/Packages \
			s run $B/shell2/g4-store > /dev/null; wait_win 'App Store' 8
		s place 'App Store' 960 620 30 60 > /dev/null; sleep 3
		park; s win 'App Store' app-store-$MODE
		done_with 'App Store' $B/shell2/g4-store ;;
	mail)
		# The made-up mailbox on this site's own test server (mail-sample.sh); its sidebar glass, with the
		# compositor running (shoot-apps.sh's GLASS).
		"${S%/*}/mail-sample.sh" start > /dev/null 2>&1; "${S%/*}/mail-sample.sh" home > /dev/null
		s glass > /dev/null || echo "no glass"
		SSL_CERT_FILE=$T/mailsrv/ca.pem s run $B/mail/g4-mail > /dev/null; wait_win '^Inbox' 10
		s place '^Inbox' 1000 640 10 50 > /dev/null; sleep 3
		# The first conversation, open (its row in the list, from the window's own corner).
		xdotool mousemove --window "$(xdotool search --onlyvisible --name '^Inbox' | tail -n 1)" 682 282 click 1; sleep 4; park; s win '^Inbox' app-mail-$MODE
		done_with '^Inbox' $B/mail/g4-mail; s noglass ;;
	help)
		# A session under way, in a folder this copy of Help reads instead of /var/lib/g4-help (build-apps.sh). It has
		# no code of anybody's to show: dots where one would be. Its agent is running, as Help checks: a stand-in that only waits, started here
		# and stopped after, by its pid.
		d=$B/help/state; mkdir -p $d; n=$(($(date +%s) + $(cat $T/clock)))
		s run sleep 900 > /dev/null; sleep .5
		awk -F'\t' '$2 == "sleep 900" {p = $1} END {print p}' $T/runs > $d/agent.pid
		printf 'status=working\nid=••••\nstarted=%d\nexpires=%d\nteam_ago=4\nchecked=%d\nerror=\nrunning=dmesg --level=err,warn | tail -40\n' $((n - 600)) $((n + 13800)) $n > $d/state
		cp $H/.help-state/notes $H/.help-state/log $d/
		G4_HELP_MODEL=PowerBook6,2 G4_HELP_NO_UNIQUE=1 s run $B/help/g4-help > /dev/null; wait_win '^Help Improve G4 Linux' 4
		s place '^Help Improve G4 Linux' 760 560 130 70 > /dev/null; sleep 2; park; s win '^Help Improve G4 Linux' app-help-$MODE
		done_with '^Help Improve G4 Linux' $B/help/g4-help
		s stop sleep > /dev/null; rm -f $d/agent.pid $d/state $d/notes $d/log ;;
	*) echo "shoot-extra: no shot $what" ;;
	esac
done
[ $MODE = dark ] && { s mode light > /dev/null; sleep 2; }
true
