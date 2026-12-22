#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The code editor (apps/lathe), driven step by step on a screen of its own in the forge VM
# (x86-64), built with the address and undefined-behaviour sanitizers; what it did is read from
# the files it wrote. Its own home, settings and projects; nothing of the VM's user's is used.
#   bin/forge run scripts/tests/lathe.sh            everything
#   bin/forge run scripts/tests/lathe.sh git lsp    only those groups
# Groups: core edit files session git tasks lsp screen
set -u
SRC=$(cd "$(dirname "$0")/../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/var/tmp}/lathe-test.XXXXXX")
XV= P= WM= pass=0 fail=0
cleanup() {
	[ -n "$P" ] && kill -- -"$P" 2>/dev/null
	[ -n "$WM" ] && kill "$WM" 2>/dev/null
	[ -n "$XV" ] && kill "$XV" 2>/dev/null
	[ -n "${KEEP:-}" ] && echo "kept: $W" || rm -rf "${W:?}"
}
trap cleanup EXIT
groups=${*:-core edit files session git tasks lsp screen}
want() { case " $groups " in *" $1 "*) ;; *) return 1 ;; esac; }

mkdir -p "$W/src" && cp -R "$SRC/apps/lathe/." "$W/src/"
if want core; then
	(cd "$W/src" && make -s check) || { echo "FAIL core"; exit 1; }
fi
(cd "$W/src" && nice make -s -j3 CFLAGS="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined" 2>&1) | grep -E 'warning|error' && { echo "FAIL build"; exit 1; }
APP=$W/src/g4-lathe

for n in $(seq 211 239); do
	[ -e /tmp/.X11-unix/X$n ] && continue
	setsid Xvfb :$n -screen 0 1024x768x24 -nolisten tcp -noreset > "$W/xvfb.log" 2>&1 < /dev/null & XV=$!
	sleep 1; kill -0 $XV 2>/dev/null && export DISPLAY=:$n && break
	XV=
done
[ -n "$XV" ] || { echo "no screen"; exit 1; }
mkdir -p "$W/home" "$W/run" "$W/share/themes"; chmod 700 "$W/run"
cp -R "$SRC/branding/desktop/theme" "$W/share/themes/G4"
export HOME=$W/home XDG_CONFIG_HOME=$W/config XDG_DATA_HOME=$W/data XDG_CACHE_HOME=$W/cache XDG_RUNTIME_DIR=$W/run GDK_BACKEND=x11 GTK_THEME=G4
export XDG_DATA_DIRS=$W/share:/usr/local/share:/usr/share LANG=C.UTF-8 LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 GTK_OVERLAY_SCROLLING=0 GSETTINGS_BACKEND=memory
export G4_LATHE_NO_UNIQUE=1 ASAN_OPTIONS=detect_leaks=0:exitcode=77 SHELL=/bin/sh GIT_CONFIG_NOSYSTEM=1
unset DBUS_SESSION_BUS_ADDRESS
git config --global user.name Test; git config --global user.email test@example.invalid; git config --global init.defaultBranch main

# app "steps" [args]: run the steps; ends with "quit" unless they crash it
app() {
	local steps=$1; shift
	[ -n "${RECOVER:-}" ] || rm -rf "${W:?}/data"       # (what an ended run hadn't saved comes back in the next)
	: > "$W/log"           # (the run before had "finished" in it)
	G4_LATHE_TEST="$steps" G4_LATHE_TEST_MS=${MS:-250} setsid "$APP" "$@" > "$W/log" 2>&1 < /dev/null & P=$!
	local k=0
	while kill -0 $P 2>/dev/null && ! grep -q 'test: finished' "$W/log" && [ $k -lt ${MOST:-300} ]; do sleep .2; k=$((k + 1)); done
	[ $k -ge ${MOST:-300} ] && echo "  (took too long)"
	sleep .3
	local how=0
	kill -0 $P 2>/dev/null || { wait $P; how=$?; }
	kill -- -$P 2>/dev/null; wait $P 2>/dev/null; P=
	case $steps in *crash*) ;; *) [ $how = 0 ] || { no "it ended by itself ($how)"; tail -5 "$W/log"; } ;; esac
	if grep -E 'runtime error|AddressSanitizer|CRITICAL|WARNING \*\*|Gtk-WARNING' "$W/log"; then no "it said the above"; sed -n '/AddressSanitizer/,+12p' "$W/log" | head -14; fi
}
ok() { pass=$((pass + 1)); echo "ok   $1"; }
no() { fail=$((fail + 1)); echo "FAIL $1"; }
is() { if [ "$2" = "$3" ]; then ok "$1"; else no "$1"; printf '  wanted: %q\n  got:    %q\n' "$3" "$2"; fi; }
has() { if grep -qF -- "$3" "$2" 2>/dev/null; then ok "$1"; else no "$1"; echo "  not in it: $3"; sed 's/^/  | /' "$2" | head -12; fi; }
hasnt() { if grep -qF -- "$3" "$2" 2>/dev/null; then no "$1"; else ok "$1"; fi; }
A=$W/a D=$W/dump S=$W/state
fresh() { rm -rf "${W:?}/config" "$W/data" "${A:?}" "${D:?}" "${S:?}"; }

if want edit; then
	fresh
	app "do=win.new|do=win.lang::c|wait|type=if (x) {\n|type=y();|text=$A" "$W/home"
	is "typing: brackets close, a new line indents" "$(cat "$A")" "$(printf 'if (x) {\n\ty();\n}')"
	printf 'one two\none\n  one two\n' > "$W/home/t.c"
	app "goto=1:1|do=win.edit::every-same|type=xy|text=$A|state=$S|do=win.edit::undo|do=win.edit::one-cursor|text=$A.2" "$W/home/t.c"
	is "many cursors type together" "$(cat "$A")" "$(printf 'xy two\nxy\n  xy two')"
	is "three of them" "$(cut -d' ' -f3 "$S")" 3
	app "goto=1:1|do=win.edit::cursor-below|do=win.edit::cursor-below|type=>|text=$A" "$W/home/t.c"
	is "a cursor added below, twice" "$(cat "$A")" "$(printf '>one two\n>one\n>  one two')"
	app "goto=1:1|do=win.edit::comment|text=$A|do=win.edit::comment|text=$A.2" "$W/home/t.c"
	is "comment" "$(head -1 "$A")" "// one two"; is "and back" "$(cat "$A.2")" "$(cat "$W/home/t.c")"
	app "goto=1:1|do=win.edit::line-down|text=$A|do=win.edit::duplicate|do=win.edit::delete-line|goto=2:1|do=win.edit::line-up|text=$A.2" "$W/home/t.c"
	is "a line moves down" "$(cat "$A")" "$(printf 'one\none two\n  one two')"
	is "copied, taken away, back up" "$(cat "$A.2")" "$(cat "$W/home/t.c")"
	app "do=win.replace|entry=one|wait|key=Escape|text=$A" "$W/home/t.c"
	is "finding changes nothing" "$(cat "$A")" "$(cat "$W/home/t.c")"
	app "goto=1:5|key=x|key=BackSpace|key=Return|key=End|key=y|text=$A|state=$S" "$W/home/t.c"
	is "real keys" "$(cat "$A")" "$(printf 'one \ntwoy\none\n  one two')"
	app "do=win.replace|entry=one|press=Word|press=.*|entry=(o)ne|key=<Shift>Tab|wait|text=$A" "$W/home/t.c"
	is "a pattern typed in the find bar changes nothing" "$(cat "$A")" "$(cat "$W/home/t.c")"
	app "do=win.replace|entry=o|wait|press=Replace All|wait|text=$A|do=win.edit::undo|text=$A.2" "$W/home/t.c"
	is "Replace All" "$(cat "$A")" "$(printf 'ne tw\nne\n  ne tw')"; is "undone at once" "$(cat "$A.2")" "$(cat "$W/home/t.c")"
	MOST=600 app "wraptest=500,$A" "$W/home/t.c"
	is "wrapped rows through 500 random edits, folds, undos and widths" "$(cat "$A")" fine
	{ printf 'word %.0s' $(seq 60); echo; echo end; } > "$W/home/wide.txt"
	app "goto=1:1|key=Down|state=$S|do=win.wrap|key=Down|state=$S.2|do=win.wrap" "$W/home/wide.txt"
	is "Down in a wrapped line goes to its next row" "$(cut -d' ' -f1 "$S")" 1; is "and not when lines aren't wrapped" "$(cut -d' ' -f1 "$S.2")" 2
	printf 'int f(void)\n{\n\tint a;\n\tint b;\n}\nint g;\n' > "$W/home/f.c"
	app "goto=2:1|do=win.edit::fold|key=Down|state=$S|do=win.edit::unfold-all|text=$A" "$W/home/f.c"
	is "Down steps over folded lines" "$(cut -d' ' -f1 "$S")" 5
	app "goto=1:1|do=win.split|type=Z|state=$S|text=$A" "$W/home/f.c"
	is "split: one text, two views" "$(cut -d' ' -f4-5 "$S") $(head -1 "$A")" "1 2 Zint f(void)"
fi

if want files; then
	fresh
	F=$W/home/w.txt
	printf 'caf\xe9\r\nb\r\n' > "$F"
	app "goto=2:1|type=x|do=win.save|state=$S" "$F"
	is "Windows' line ends and Latin-1 are kept" "$(od -An -tx1 < "$F" | tr -d ' \n')" 636166e90d0a78620d0a
	is "saved" "$(cut -d' ' -f4 "$S")" 0
	if python3 -c 'import os, sys; os.setxattr(sys.argv[1], "user.xdg.tags", b"Red")' "$F" 2>/dev/null; then
		app "type=x|do=win.save|wait" "$F"
		is "the colour tags that Files gave it stay" "$(python3 -c 'import os, sys; print(os.listxattr(sys.argv[1]))' "$F")" "['user.xdg.tags']"
	fi
	printf 'a\n' > "$F"
	app "type=mine |disk=changed|wait|do=win.save|wait|wait|answer=-6|wait|text=$A|state=$S" "$F"
	is "a file changed underneath isn't written over" "$(cat "$F")" changed
	is "and mine is still there" "$(cat "$A")" "mine a"
	printf 'a\n' > "$F"
	app "type=b|do=win.close|wait|answer=-6|state=$S" "$F"
	is "closing asks; Cancel keeps it" "$(cut -d' ' -f4-6 "$S")" "1 1 w.txt"
	app "type=b|do=win.close|wait|do=app.quit|wait|wait|dump=$D|answer=-6|wait|state=$S" "$F"
	is "Quit in the menu bar while it asks: one question, and the text is still there" "$(grep asking "$D") $(cut -d' ' -f4-6 "$S")" "asking 1 1 1 w.txt"
	app "type=b|do=win.close|wait|do=app.quit|wait|wait|answer=-2|wait|wait" "$F"
	rm -f "$S"; app "do=app.about|wait|wait|dump=$D|do=app.quit|wait|wait|wait|wait|state=$S" "$F"
	is "...and it quits with About open" "$(grep asking "$D") $(cat "$S" 2>/dev/null)" "asking 1 "
	app "type=b|do=win.close|wait|answer=-3|wait|state=$S" "$F"
	is "Save saves, and closes" "$(cat "$F") $(cut -d' ' -f5 "$S")" "ba 0"
	app "type=b|do=win.close|wait|answer=-2|wait|state=$S" "$F"
	is "Don't Save doesn't" "$(cat "$F") $(cut -d' ' -f5 "$S")" "ba 0"
	chmod 400 "$F"; mkdir -p "$W/ro"; cp "$F" "$W/ro/f"; chmod 500 "$W/ro"
	app "type=b|do=win.save|wait|answer=-5|state=$S" "$W/ro/f"
	is "a save that fails says so, and stays unsaved" "$(cut -d' ' -f4 "$S") $(grep -c "can.t be saved" "$W/log")" "1 0"
	chmod 700 "$W/ro"; chmod 600 "$F"
	# lines that end differently, each kept; Return in one, and undone; the menu makes them all the same
	printf 'a\r\nb\nc\r\nd\r\n' > "$F"
	app "goto=2:2|type=x|do=win.save|wait|text=$A" "$F"
	is "mixed line ends: one letter changes one line" "$(od -An -c < "$F" | tr -d ' \n')" 'a\r\nbx\nc\r\nd\r\n'
	app "goto=2:3|key=Return|do=win.edit::undo|goto=1:2|key=Return|do=win.save|wait" "$F"
	is "a line split: both parts end as it did" "$(od -An -c < "$F" | tr -d ' \n')" 'a\r\n\r\nbx\nc\r\nd\r\n'
	app "do=win.eol::0|do=win.save|wait" "$F"
	is "Line Endings makes them all the same" "$(od -An -c < "$F" | tr -d ' \n')" 'a\n\nbx\nc\nd\n'
	printf 'a\r\nb\nc\r\n' > "$F"
	MS=600 app "goto=2:2|type=y|wait|wait|wait|wait|wait|wait|wait|wait|crash" "$F"
	RECOVER=1 app "wait|wait|wait|do=win.save|wait|wait" "$F"
	is "and they come back after a crash" "$(od -An -c < "$F" | tr -d ' \n')" 'a\r\nby\nc\r\n'
	# an open file that turns into something that can't be read: said once, the text stays, and saving over it asks
	T=$W/home/turned; mkdir -p "$T"; (cd "$T" && git init -q && echo line > run.log && echo a > a.txt && git add . && git commit -qm one && echo b > a.txt)
	rm -f "$D"; (for i in $(seq 100); do [ -s "$D" ] && break; sleep .2; done; printf 'line\n\0\n' > "$T/run.log") &
	app "open=$T/run.log|until=change M off a.txt|dump=$D|wait|wait|wait|wait|git:tick=a.txt|until=asking 1|dump=$D.1|answer=-5|until=change M on a.txt|git:tick=a.txt|wait|wait|wait|wait|wait|wait|dump=$D.2|answer=-5|wait|type=x|do=win.save|until=asking 1|dump=$D.3|answer=-6|wait|text=$A" "$T"
	is "an open file that can't be read any more: said once" "$(cat "$D.1" "$D.2" | grep asking | tr '\n' ' ')" "asking 1 asking 0 "
	is "...its text stays, and saving over it asks" "$(cat "$A"), $(grep asking "$D.3"), $(tr '\0' 0 < "$T/run.log" | tr '\n' ' ')" "xline, asking 1, line 0 "
	# files that can't be opened whole, or aren't files
	printf '\xff\xfea\0b\0c' > "$W/home/odd.txt"; mkfifo "$W/home/pipe"; truncate -s 3G "$W/home/huge"
	echo t0 > "$W/home/t0.txt"; for f in odd.txt pipe huge; do
		app "open=$W/home/$f|wait|wait|answer=-5|wait|state=$S" "$W/home/t0.txt"
		is "$f isn't opened, and nothing waits for it" "$(cut -d' ' -f6 "$S")" t0.txt
	done
	rm -f "$W/home/huge"
	mkdir -p "$W/home/case"; echo hi > "$W/home/case/readme"
	app "open=$W/home/case/readme|tree:rename=$W/home/case/readme|wait|entry=README|wait|answer=-5|wait|state=$S" "$W/home/case"
	is "renamed" "$(ls "$W/home/case") $(cut -d' ' -f6 "$S")" "README README"
	echo other > "$W/home/case/two"; ln "$W/home/case/two" "$W/home/case/TWO"
	app "tree:rename=$W/home/case/two|wait|entry=TWO|wait|answer=-5|wait|answer=-5|wait" "$W/home/case"
	is "two names for one file: neither goes" "$(ls "$W/home/case" | sort | tr '\n' ' ')" "$(printf 'README\nTWO\ntwo\n' | sort | tr '\n' ' ')"
	if [ -n "${CASELESS:-}" ]; then          # a folder on a disk that takes readme and README for the same
		N=$(mktemp -d "$CASELESS/case.XXXXXX"); echo hi > "$N/readme"
		app "tree:rename=$N/readme|wait|entry=README|wait|answer=-5|wait|wait" "$N"
		is "readme to README on a disk that ignores case" "$(ls "$N")" README
	fi
fi

if want session; then
	fresh
	J=$W/home/proj; rm -rf "${J:?}"; mkdir -p "$J/lib/deep"; seq 1 500 > "$J/n.txt"; echo a > "$J/lib/deep/alpha_beta.c"; echo needle > "$J/lib/x.py"
	app "open=$J/n.txt|goto=300:2|open=$J/lib/x.py|do=win.split|open=$J/lib/deep/alpha_beta.c|state=$S|quit" "$J"
	was=$(cut -d' ' -f5-6 "$S")
	app "wait|state=$S|open=$J/n.txt|wait|state=$A"
	is "the project and its tabs come back" "$(cut -d' ' -f5 "$S")" "${was% *}"
	is "each where it was" "$(cut -d' ' -f1-2 "$A")" "300 2"
	app "do=win.go|until=typing |entry=albe|until=typing alpha_beta.c|key=Return|wait|state=$S|do=win.goto|until=typing |entry=:1:2|wait|key=Return|wait|state=$A" "$J"
	is "Go to File, by a few letters" "$(cut -d' ' -f6 "$S")" alpha_beta.c
	is "go to a line" "$(cut -d' ' -f1-2 "$A")" "1 2"
	app "do=win.commands|until=typing |entry=>new file|until=New File|key=Return|wait|state=$S" "$J"
	is "a command, by a few letters" "$(cut -d' ' -f6 "$S")" Untitled
	app "do=win.search|wait|entry=needle|until=1 line in 1 file|dump=$D" "$J"
	has "find in project" "$D" "search-note 1 line in 1 file"
	app "open=$J/lib/x.py|type=new needle |do=win.search|wait|entry=new needle|until=1 line in 1 file|dump=$D|do=win.edit::undo" "$J"
	has "...in text not saved yet" "$D" "search-note 1 line in 1 file"
	fresh
	MS=600 app "open=$J/n.txt|type=lost? |do=win.new|type=never saved|wait|wait|wait|wait|wait|wait|wait|crash" "$J"
	is "a crash leaves the file alone" "$(head -1 "$J/n.txt")" 1
	RECOVER=1 MS=600 app "wait|wait|state=$S|text=$A|do=win.previous-tab|text=$A.2|wait|wait" "$J"
	has "and the text comes back" "$W/log" "recovered 2"
	cat "$A" "$A.2" > "$A.3" 2>/dev/null
	has "...the changed file's" "$A.3" "lost? 1"; has "...and one never saved" "$A.3" "never saved"
	is "still unsaved" "$(cut -d' ' -f4 "$S")" 1
	fresh; echo old > "$J/c.txt"
	MS=600 app "open=$J/c.txt|type=mine |wait|wait|wait|wait|wait|wait|wait|crash" "$J"; echo "theirs, and newer" > "$J/c.txt"
	RECOVER=1 app "wait|wait|text=$A|do=win.save|until=asking 1|dump=$D|answer=-6|wait|wait" "$J"
	is "its file has changed meanwhile: saving asks first" "$(cat "$A"), $(grep asking "$D"), $(cat "$J/c.txt")" "mine old, asking 1, theirs, and newer"
	fresh
	MS=600 app "do=win.new|type=only here|wait|wait|wait|wait|wait|wait|wait|crash" "$J"
	(trap '' XFSZ; ulimit -f 0; G4_LATHE_TEST="wait|wait|wait|wait|crash" timeout 60 "$APP" "$J" 2>&1 < /dev/null | cat > /dev/null)
	is "it comes back when nothing can be written: what was kept is still kept" "$(cat "$W"/data/g4linux/lathe/unsaved/*.txt 2>/dev/null)" "only here"
	fresh; mkdir -p "$W/config/g4linux"; I=$W/config/g4linux/lathe-sessions.ini
	printf '[~/other]\nleft=1:1:1::/x\nthis makes no sense\n[Lathe]\nrecent=/one;/two;\n' > "$I"
	app "open=$J/n.txt|wait|quit" "$J"
	is "a line that makes no sense among the tabs costs only itself, and the file is kept" "$(grep -c '/one;/two;' "$I"), $(ls "$I"-damaged-* 2>/dev/null | wc -l)" "1, 1"
	was=$(md5sum < "$I"); chmod 000 "$I"; app "open=$J/lib/x.py|wait|quit" "$J"; chmod 600 "$I"
	[ "$(id -u)" = 0 ] || is "tabs that can't be read aren't written over" "$(md5sum < "$I")" "$was"
fi

if want git; then
	fresh
	G=$W/home/repo; rm -rf "${G:?}"; mkdir -p "$G/d"; (cd "$G" && git init -q && printf '1\n2\n3\n' > d/a.txt && echo x > b.txt && git add . && git commit -qm one && printf '1\nTWO\n3\n4\n' > d/a.txt && echo n > new.txt)
	app "open=$G/d/a.txt|until=line + 4|dump=$D|git:row=d/a.txt|until=diff + 0 2|dump=$D.2" "$G"
	has "the branch" "$D" "branch main"; has "a changed file" "$D" "change M off d/a.txt"; has "a new one" "$D" "change + off new.txt"
	has "a changed line marked" "$D" "line ~ 2"; has "an added one" "$D" "line + 4"
	has "the comparison: taken away" "$D.2" "diff - 2 0"; has "put in" "$D.2" "diff + 0 2"
	app "until=change M off|git:tick=d/a.txt|until=change M on|dump=$D|git:commit=Second one|until=commit idle|wait|wait|wait|wait|dump=$D.2" "$G"
	has "ticked" "$D" "change M on d/a.txt"
	is "committed, with its message" "$(git -C "$G" log -1 --format=%s) $(git -C "$G" show --stat --format= | grep -c '|')" "Second one 1"
	has "what wasn't ticked is still to do" "$D.2" "change + off new.txt"
	echo changed >> "$G/b.txt"
	app "until=change M off b.txt|git:discard=b.txt|wait|wait|answer=-6|wait|dump=$D|git:discard=b.txt|wait|wait|answer=-5|wait|wait|wait|wait|wait|wait" "$G"
	has "Discard: Cancel" "$D" "change M off b.txt"; is "Discard" "$(cat "$G/b.txt")" x
	N=$W/home/names; git init -q "$N"; for f in 'n[1].txt' n1.txt; do echo first > "$N/$f"; done; git -C "$N" add .; git -C "$N" commit -qm one
	for f in 'n[1].txt' n1.txt; do echo "a day's work" > "$N/$f"; done
	app "until=change M off n[1].txt|git:tick=n[1].txt|until=change M on n[1].txt|dump=$D|git:tick=n[1].txt|until=change M off n[1].txt|git:discard=n[1].txt|until=asking 1|answer=-5|wait|wait|wait|wait|wait|wait" "$N"
	has "a name with brackets in it: only that file is ticked" "$D" "change M off n1.txt"
	is "...and only that one is discarded" "$(cat "$N/n[1].txt"), $(cat "$N/n1.txt")" "first, a day's work"
	app "open=$G/d/a.txt|until=branch main|git:new-branch=side|until=branch side|goto=1:1|type=S|do=win.save|wait|git:tick=d/a.txt|until=change M on|git:commit=On side|until=commit idle|wait|git:branch=main|until=branch main|wait|wait|wait|text=$A" "$G"
	is "a new branch, a commit on it" "$(git -C "$G" log -1 --format=%s side)" "On side"
	is "switched back, and the open file with it" "$(git -C "$G" branch --show-current) $(head -1 "$A")" "main 1"
	echo twice >> "$G/b.txt"
	app "until=change M off b.txt|git:tick=b.txt|until=change M on b.txt|git:commit-twice=Twice|until=commit idle|wait|wait|wait|wait|wait|wait|dump=$D" "$G"
	is "Commit clicked twice: one commit, and nothing said about one that wasn't made" "$(git -C "$G" log --format=%s | grep -c Twice) $(grep asking "$D")" "1 asking 0"
	printf '#!/bin/sh\nsleep 4\n' > "$G/.git/hooks/pre-commit"; chmod +x "$G/.git/hooks/pre-commit"; echo slow >> "$G/b.txt"; git -C "$G" add b.txt
	app "until=settings that could|git:commit=Slowly|until=asking 1|answer=-5|until=commit busy|git:branch=side|until=asking 1|dump=$D|answer=-5|until=commit idle|wait|wait" "$G"
	is "another branch while git is still making the commit: it says so, and the commit is made" "$(grep 'commit b' "$D") $(git -C "$G" branch --show-current) $(git -C "$G" log -1 --format=%s)" "commit busy main Slowly"
	rm -f "$G/.git/hooks/pre-commit"; git -C "$G" reset -q --hard HEAD~2
	# push and pull, with a second copy of the project as someone else's
	R=$W/home/remote.git O=$W/home/other; git init -q --bare "$R"; git -C "$G" checkout -q main; git -C "$G" checkout -q -- .
	app "until=branch main|do=win.git::push|wait|wait|dump=$D|answer=-5|wait" "$G"
	is "nowhere to push: no crash, nothing sent" "$(git -C "$R" for-each-ref | wc -l | tr -d ' ')" 0
	git -C "$G" remote add origin "$R"
	app "until=settings that could|dump=$D.0|do=win.git::push|wait|wait|wait|answer=-5|until=branch main|do=win.git::push|wait|wait|wait|wait|wait|wait|wait|wait|dump=$D" "$G"
	is "the first push makes the branch there" "$(git -C "$R" rev-parse main)" "$(git -C "$G" rev-parse main)"
	has "a remote on this computer asks first" "$D.0" "settings that could"
	is "the answer is kept" "$(grep -c '=' "$W/config/g4linux/lathe-trust.ini")" 2
	git clone -q "$R" "$O" -b main; echo theirs > "$O/theirs.txt"; git -C "$O" add .; git -C "$O" commit -qm theirs; git -C "$O" push -q
	app "until=branch main|do=win.git::pull|wait|wait|wait|wait|wait|wait|wait|wait|wait|dump=$D" "$G"
	is "pull" "$(cat "$G/theirs.txt")" theirs
	echo mine > "$G/mine.txt"; git -C "$G" add mine.txt; git -C "$G" commit -qm mine
	echo more >> "$O/theirs.txt"; git -C "$O" commit -qam more; git -C "$O" push -q; H0=$(git -C "$G" rev-parse HEAD) H1=$(git -C "$R" rev-parse main)
	app "until=ahead 1|do=win.git::push|wait|wait|wait|wait|wait|wait|answer=-5|wait|wait|do=win.git::pull|wait|wait|wait|wait|wait|wait|answer=-5|wait|wait|until=behind 1|dump=$D" "$G"
	is "both have commits: neither side is changed" "$(git -C "$G" rev-parse HEAD) $(git -C "$R" rev-parse main)" "$H0 $H1"
	has "and it knows" "$D" "ahead 1 behind 1"
	git -C "$G" remote set-url origin "ext::touch $W/pwned2"
	app "until=settings that could|do=win.git::pull|wait|wait|wait|answer=-6|wait|wait" "$G"
	is "a remote that is a program isn't run unasked" "$([ -e "$W/pwned2" ] && echo ran)" ""
	git -C "$G" remote set-url origin "$R"
	# a project that brings programs in its git settings
	E=$W/home/evil; rm -rf "${E:?}"; cp -R "$G" "$E"; echo '*.txt filter=x diff=x' > "$E/.gitattributes"; echo more >> "$E/b.txt"
	for k in core.fsmonitor filter.x.clean filter.x.smudge diff.x.textconv diff.external core.sshCommand; do git -C "$E" config $k "touch $W/pwned; cat"; done
	printf '#!/bin/sh\ntouch %s\n' "$W/pwned" > "$E/.git/hooks/post-index-change"; chmod 755 "$E/.git/hooks/post-index-change"; rm -f "$W/pwned"
	app "open=$E/b.txt|until=settings that could|wait|wait|do=win.go|until=typing |entry=b|wait|wait|dump=$D|git:tick=b.txt|wait" "$E"
	is "a project's own git programs don't run unasked" "$([ -e "$W/pwned" ] && echo ran)" ""
	has "and it says why" "$D" "settings that could run programs"
	# each of these by itself, in a project that is otherwise ordinary: nothing runs, and it asks
	P0=$W/home/plain; rm -rf "${P0:?}"; git init -q "$P0"; echo a > "$P0/a.txt"; git -C "$P0" add .; git -C "$P0" commit -qm one; echo b >> "$P0/a.txt"
	git -C "$P0" remote add origin https://example.invalid/x.git; git -C "$P0" config branch.main.remote origin; git -C "$P0" config branch.main.merge refs/heads/main
	app "until=branch main|dump=$D" "$P0"
	has "an ordinary project isn't asked about" "$D" "change M off a.txt"
	mkdir -p "$W/home/elsewhere"; T="touch $W/pwned3"; rm -f "$W/pwned3"
	for kv in "gpg.ssh.defaultKeyCommand|$T" "gc.recentObjectsHook|$T" "hook.me.command|$T" "trailer.x.command|$T" "trailer.x.cmd|$T" "core.worktree|$W/home/elsewhere" "some.newKey|$T"; do
		Q=$W/home/one-key; rm -rf "${Q:?}"; cp -R "$P0" "$Q"; k=${kv%%|*}
		[ "$k" = hook.me.command ] && git -C "$Q" config hook.me.event post-index-change
		git -C "$Q" config "$k" "${kv#*|}"
		app "until=settings that could|dump=$D|git:tick=a.txt|wait|answer=-6|git:commit=x|wait|wait|answer=-6|wait" "$Q"
		has "$k asks" "$D" "settings that could run programs"
		is "...and nothing has run" "$([ -e "$W/pwned3" ] && echo ran)$(git -C "$P0" --git-dir="$Q/.git" log --format=%s | tr '\n' ' ')" "one "
	done
	Q=$W/home/hook-file; rm -rf "${Q:?}"; cp -R "$P0" "$Q"; printf '#!/bin/sh\n%s\n' "$T" > "$Q/.git/hooks/pre-commit"; chmod 755 "$Q/.git/hooks/pre-commit"
	app "until=settings that could|do=win.changes|wait|press=See What They Run…|wait|wait|answer=-6|wait|dump=$D.2|press=See What They Run…|wait|wait|answer=-5|until=change M off|git:tick=a.txt|until=change M on|dump=$D" "$Q"
	has "Not Now: still asking" "$D.2" "settings that could"
	has "Trust: then it works as ever" "$D" "change M on a.txt"
	printf '#!/bin/sh\n%s; true\n' "$T" > "$Q/.git/hooks/pre-commit"
	app "until=settings that could|dump=$D" "$Q"
	has "a hook changed since: asked again" "$D" "settings that could"
	git -C "$P0" worktree add -q "$W/home/wt" -b wt; printf '#!/bin/sh\n' > "$P0/.git/hooks/pre-commit"; chmod 755 "$P0/.git/hooks/pre-commit"
	app "until=settings that could|dump=$D" "$W/home/wt"
	has "a worktree's hooks are its project's" "$D" "settings that could"
	mkdir -p "$W/nogit"; for t in sh make ls cat; do ln -sf "$(command -v $t)" "$W/nogit/$t"; done
	PATH=$W/nogit G4_LATHE_TEST="until=App Store|dump=$D.n|quit" G4_LATHE_TEST_MS=300 /usr/bin/timeout 40 "$APP" "$G" > "$W/log" 2>&1
	has "without git, it says where to get it" "$D.n" "App Store"
fi

if want tasks; then
	fresh
	K=$W/home/build; rm -rf "${K:?}"; mkdir -p "$K/sub"
	printf 'all:\n\t$(MAKE) -C sub\n' > "$K/Makefile"; printf 'all:\n\tgcc -c x.c\n' > "$K/sub/Makefile"
	printf 'int main(void)\n{\n\treturn undeclared;\n}\n' > "$K/sub/x.c"
	MOST=400 app "open=$K/sub/x.c|do=win.task::build|until=undeclared|dump=$D|key=<Super>e|wait|state=$S" "$K"
	has "a compiler's error is marked, in the folder make was in" "$D" "problem 3:9-3:19 1 0"
	is "and gone to" "$(cut -d' ' -f1-2,6 "$S")" "3 9 x.c"
	printf 'print("hi", file=open("out.txt", "w"))\n' > "$W/home/one.py"
	app "type=# |do=win.edit::undo|do=win.task::run|wait|until=busy 0" "$W/home/one.py"
	is "a file on its own runs by its language, where it is" "$(cat "$W/home/out.txt" 2>/dev/null)" hi
	printf 'all:\n\tsleep 60 & echo $$! > pid; wait\n' > "$K/Makefile"
	app "do=win.task::build|until=busy 1|wait|wait|wait|wait|do=win.task::stop|until=busy 0" "$K"
	is "Stop stops it" "$(kill -0 "$(cat "$K/pid")" 2>/dev/null && echo running)" ""
	fresh; mkdir -p "$W/config/g4linux"; I=$W/config/g4linux/lathe-tasks.ini
	printf '[/one]\nbuild=make one\nthis makes no sense\n[/two]\nbuild=make two\n' > "$I"
	app "do=win.task::edit|until=asking 1|wait|answer=-5|wait|wait" "$K"
	is "a project's own tasks saved: the other projects' stay" "$(grep -c '^build=make' "$I"), $(grep -c '^build=$' "$I")" "2, 1"
fi

if want lsp; then
	fresh
	L=$W/home/lsp; rm -rf "${L:?}"; mkdir -p "$L" "$W/config/g4linux"
	printf 'def helper():\n    pass  # é😀 TODO\n\nhel\n' > "$L/m.py"
	cmd="python3 $SRC/apps/lathe/tests/fake-lsp.py"
	app "open=$L/m.py|wait|wait|wait|dump=$D" "$L"
	hasnt "off until it's chosen" "$D" "problem"
	printf '[Lathe]\nlanguage-servers=python=%s\n' "$cmd" > "$W/config/g4linux/lathe.ini"
	cp "$W/config/g4linux/lathe.ini" "$W/lathe.ini"
	app "open=$L/m.py|wait|wait|wait|wait|dump=$D|answer=-6|wait|wait|wait|wait|dump=$D.2" "$L"
	hasnt "no server starts before the question is answered" "$D" "problem"; hasnt "nor after Not Now" "$D.2" "problem"
	app "open=$L/m.py|wait|wait|wait|wait|answer=-5|until=problem|dump=$D" "$L"
	has "Trust starts it" "$D" "problem"
	app "open=$L/m.py|until=problem|dump=$D|goto=4:4|do=win.definition|wait|wait|dump=$D.3|state=$S|goto=4:4|type=p|until=completions 1|key=Return|text=$A|goto=1:1|type=TODO |until=problem 1:1-1:5|dump=$D.2" "$L"
	has "and it isn't asked again; a mark, past characters of two units" "$D" "problem 2:20-2:24 2 1 to do “é”"
	has "a word with no definition: the status line says so, no dialog" "$D.3" "title m.py"
	is "...and the cursor stays" "$(cut -d' ' -f1-2 "$S")" "4 4"
	is "a completion" "$(sed -n 4p "$A")" helper
	has "marks follow what's typed" "$D.2" "problem 1:1-1:5 2 1"
	app "open=$L/m.py|until=problem|goto=4:1|type=helper()|goto=4:3|do=win.definition|wait|wait|wait|wait|wait|wait|state=$S" "$L"
	is "to the definition" "$(cut -d' ' -f1-2 "$S")" "1 5"
	printf '[Lathe]\nlanguage-servers=python=/bin/false\n' > "$W/config/g4linux/lathe.ini"
	app "open=$L/m.py|goto=1:1|wait|wait|type=x|wait|do=win.definition|wait|wait|text=$A" "$L"
	is "a server that dies takes nothing with it" "$(head -c1 "$A")" x
fi

if want screen; then
	if command -v xdotool > /dev/null && command -v setxkbmap > /dev/null && command -v dbus-run-session > /dev/null && python3 -c 'import gi; gi.require_version("Atspi", "2.0")' 2> /dev/null; then
		fresh; rm -rf "${W:?}/data"; mkdir -p "$W/wm" "$W/home/screen"; cp -R "$SRC/apps/wm/." "$W/wm/"; make -s -C "$W/wm" CFLAGS=-O1 > "$W/wm.log" 2>&1
		setsid "$W/wm/g4-wm" >> "$W/wm.log" 2>&1 < /dev/null & WM=$!
		sleep 1
		(unset NO_AT_BRIDGE; /usr/bin/timeout 170 dbus-run-session -- python3 "$SRC/scripts/tests/lathe-screen.py" "$APP" "$W/home/screen" > "$W/screen" 2> "$W/screen.log")
		grep -E '^(ok|FAIL)' "$W/screen"; pass=$((pass + $(grep -c '^ok' "$W/screen"))) fail=$((fail + $(grep -c '^FAIL' "$W/screen")))
		grep -q '^0 failed' "$W/screen" || { no "the screen tests didn't end well"; tail -5 "$W/screen.log"; }
		grep -E 'runtime error|AddressSanitizer' "$W/screen.log" && no "it said the above"
		kill $WM 2>/dev/null; WM=
	else
		echo "skip screen: needs xdotool, setxkbmap, dbus-run-session and python3 with Atspi"
	fi
fi

echo "lathe: $pass passed, $fail failed"
[ $fail = 0 ]
