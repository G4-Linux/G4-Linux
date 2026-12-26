#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# run.sh itself: each kind of result is what it should be, no script can be missing from the list, and what it's asked to leave out it leaves out.
# In a little tree of its own, with little tests that end in every way there is.
#   bin/forge run scripts/tests/run-test.sh
set -u
HERE=$(cd "$(dirname "$0")" && pwd); fail=0
T=$(mktemp -d "$HOME/.run-test.XXXXXX") || exit 2; trap 'rm -rf "${T:?}"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: wanted “$3”, got “$2”"; fail=1; fi; }
S=$T/scripts/tests; mkdir -p "$S/sub" "$T/apps/a" "$T/apps/ab" "$T/shell"; cp "$HERE/run.sh" "$HERE/isolate.sh" "$HERE/own-group.sh" "$S/"; printf 'out\nsaid\n' > "$T/.gitignore"
echo a > "$T/apps/a/a.c"; echo ab > "$T/apps/ab/ab.c"; echo b > "$T/shell/b.c"
t() { printf '#!/bin/bash\n%s\n' "$2" > "$S/$1"; }
t good.sh 'echo "PASS all"'
t bad.sh 'echo "PASS one"; echo "two went wrong"; exit 1'
t silent.sh 'echo "FAIL two"; echo "all done"'
t skips.sh 'echo "PASS one"; echo "SKIP two: no such thing here"'
t says77.sh 'echo "nothing to try it with"; exit 77'
t needs.sh 'echo "no build root" >&2; exit 2'
t missing.sh 'no-such-program-anywhere'
t slow.sh 'sleep 60'
t helper.sh 'exit 1'
t sub/own.sh 'echo "$1 $2"; [ "$1 $2" = "3 4" ] && ! pgrep -f G4-RUN-TEST-OUTSIDE && touch ~/work/mine /var/tmp/mine && sudo touch /etc/mine && [ "$G4_ISOLATED" = 1 ]'
t hand.sh 'exit 1'
cat > "$S/list.txt" <<'X'
# a list
run.sh      part 0 -
isolate.sh  part 0 run.sh
own-group.sh part 0 run.sh
slow.sh     test 3  shell/b.c
good.sh     quick 60 apps/a
bad.sh      quick 60 apps/ab
silent.sh   quick 60 shell/b.c
skips.sh    test 60 apps/a,shell
says77.sh   test 60 -
needs.sh    test 60 -
missing.sh  test 60 -
sub/own.sh  test 60 - 3 4
helper.sh   part -  sub/own.sh
hand.sh     hand -  apps/a        # a real Mac
X
cd "$T" && git init -q . && git add . && git -c user.name=t -c user.email=t@localhost commit -q -m one || exit 2
run() { bash "$S/run.sh" "$@" > "$T/said" 2>&1; r=$?; }
is() { awk -v t="$1" '$0 ~ " " t " " { sub(" *" t " .*", ""); print; exit }' "$T/said"; }

run --check; ok "a list with every script in it is complete" $r 0
( exec -a G4-RUN-TEST-OUTSIDE sleep 600 ) & o=$!
run --jobs 4; kill $o
ok "ended with 0: passed" "$(is good.sh)" passed
ok "ended with 1: failed" "$(is bad.sh)" failed
ok "said FAIL and ended with 0: failed" "$(is silent.sh)" failed
ok "said SKIP: left something out" "$(is skips.sh)" "left out"
ok "ended with 77: left out" "$(is says77.sh)" "left out"
ok "ended with 2: couldn't run" "$(is needs.sh)" "couldn't run"
ok "a program that isn't there: couldn't run" "$(is missing.sh)" "couldn't run"
ok "not finished in its time: couldn't run" "$(is slow.sh)" "couldn't run"
ok "its arguments, and a system and folders of its own" "$(is sub/own.sh)" passed
ok "one for a real Mac is named, with why" "$(grep -c 'hand.sh .*a real Mac' "$T/said")" 1
ok "a part isn't run" "$(grep -c helper.sh "$T/said")" 0
ok "the sums" "$(tail -n 1 "$T/said" | cut -d';' -f1)" "== 2 passed, 2 failed, 2 left something out, 3 couldn't run and 1 more only by hand"
ok "with a failure it ends with" $r 1
ok "nothing of it is left" "$(ls -d "$HOME"/work/mine /var/tmp/mine /etc/mine 2>/dev/null | wc -l)" 0
run good; ok "one by its name, and passed: ends with" "$r $(grep -c '^passed' "$T/said")" "0 1"
run needs; ok "one that couldn't run: ends with" $r 2
run no-such-test; ok "a name that isn't there" $r 2
run helper; ok "a part, by its name" $r 2

list() { run --list "$@"; awk '$2 ~ /^(quick|test)$/ { print $1 }' "$T/said" | sort | xargs; }
ok "--quick" "$(list --quick)" "bad.sh good.sh silent.sh"
ok "all of them: the quick ones come first" "$(run --list; head -n 3 "$T/said" | awk '{ print $1 }' | xargs)" "good.sh bad.sh silent.sh"
ok "--for a program: its own, not one whose name begins the same" "$(list --for apps/a)" "good.sh skips.sh"
ok "--for a file in a folder" "$(list --for shell/b.c)" "silent.sh skips.sh slow.sh"
ok "--since, nothing changed" "$(run --since HEAD; echo "$r $(cat "$T/said")")" "0 nothing has changed since HEAD"
echo more >> "$T/apps/ab/ab.c"; ok "--since, a program changed" "$(list --since HEAD)" bad.sh
echo '# more' >> "$S/needs.sh"; ok "...and a test itself" "$(list --since HEAD)" "bad.sh needs.sh"
echo '# more' >> "$S/helper.sh"; ok "...and a part of another" "$(list --since HEAD)" "bad.sh needs.sh sub/own.sh"
run --since no-such-commit; ok "a commit git doesn't know is an error, not “nothing has changed”" "$r $(grep -c "nothing has changed" "$T/said")" "2 0"
mv "$T/.git" "$T/.git-away"; run --since HEAD; ok "...nor is git refusing altogether" "$r $(grep -c "nothing has changed" "$T/said")" "2 0"; mv "$T/.git-away" "$T/.git"

t new.sh 'exit 0'; run good; ok "a script that isn't in the list stops it" "$r $(grep -c "new.sh isn't in list.txt" "$T/said") $(grep -c ^passed "$T/said")" "2 1 0"; rm "$S/new.sh"
mv "$S/bad.sh" "$S/away"; run --check; ok "so does a line for one that's gone" "$r $(grep -c "bad.sh isn't there any more" "$T/said")" "2 1"; mv "$S/away" "$S/bad.sh"
mv "$T/shell/b.c" "$T/shell/c.c"; run --check; ok "and a line for a program that's gone" "$r $(grep -c "shell/b.c" "$T/said" | sed 's/[1-9].*/some/')" "2 some"; mv "$T/shell/c.c" "$T/shell/b.c"
sed -i 's/ *# a real Mac//' "$S/list.txt"; run --check; ok "and one by hand that doesn't say why" "$r" 2
echo "== $([ $fail = 0 ] && echo passed || echo failed)"; exit $fail
