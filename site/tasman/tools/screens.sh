#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Runs one of these tools for screen N, so that several screens can take their pictures at once: each has its
# own folder (~/work/site27/sN), display (:28N), and copy of the sample home; the built programs, the shell's data
# and the 2x wallpaper are shared. In the forge VM:
#   site/tasman/tools/screens.sh N new              make screen N: its copy of the sample home, shots.sh setup, screen
#   site/tasman/tools/screens.sh N shots.sh mode dark
#   site/tasman/tools/screens.sh N shoot-apps.sh files mail
#   site/tasman/tools/screens.sh N batch 'shoot-apps.sh files mail' 'shoot-desktop.sh dark hero'...   all of it, then quit
#   site/tasman/tools/screens.sh N quit             stop everything on screen N
set -u
TOOLS=$(cd "$(dirname "$0")" && pwd)
N=${1:?which screen: a number}; shift
case $N in [1-9]) ;; *) echo "a screen from 1 to 9"; exit 1 ;; esac
W=${G4SITE_WORK:-$HOME/work/site27}; export G4SITE_WORK=$W
export G4SITE_BUILD=$W/build G4SITE_ROOT=${G4SITE_ROOT:-$W/root} G4SITE_TMP=$W/s$N G4SITE_DISPLAY=:28$N G4SITE_HOME=$W/s$N/home/aroha
. "$TOOLS/repo.sh"
export G4SITE_SRC=${G4SITE_SRC:-$REPO}
case ${1:-} in
new)
	[ -d $W/home/aroha ] || { mkdir -p $W/home && python3 $TOOLS/sample-home.py $W/home/aroha; }
	# (its own copy of the home, but the songs, which nothing changes, are the same files)
	[ -f $G4SITE_HOME/.day ] || { mkdir -p $G4SITE_HOME && cp -al $W/home/aroha/Music $G4SITE_HOME/ && cp -an $W/home/aroha/. $G4SITE_HOME/; }
	[ -d ${G4SITE_MAILSRV:-/var/tmp/site27-mailsrv} ] || $TOOLS/mail-sample.sh setup
	mkdir -p $G4SITE_TMP; $TOOLS/mail-sample.sh home
	$TOOLS/shots.sh setup && $TOOLS/shots.sh screen ;;
batch)
	# (one job from start to finish: the screen up with the desktop on it, each picture-taking command, the screen
	# down again, so that it can wait its turn where the VM is shared and leave nothing running)
	shift; "$0" $N new && $TOOLS/shots.sh shell | grep -v '^add ' && $TOOLS/shots.sh wall
	for task in "$@"; do echo "-- $task"; (eval "set -- $task"; c=$1; shift; $TOOLS/$c "$@"); done
	$TOOLS/shots.sh quit; echo "batch $N: done" ;;
quit) exec $TOOLS/shots.sh quit ;;
*) c=$1; shift; exec nice -n 10 $TOOLS/$c "$@" ;;
esac
