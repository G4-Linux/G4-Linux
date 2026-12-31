#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Runs the tests of scripts/tests, those that list.txt says can run by themselves, one after another or a few at a time:
#   bin/forge run scripts/tests/run.sh                    all of them, the quick ones first
#   bin/forge run scripts/tests/run.sh --quick            only those that take a minute or less
#   bin/forge run scripts/tests/run.sh --since COMMIT     only those of what has changed since then (an update's tag, say)
#   bin/forge run scripts/tests/run.sh --for PATH...      only those of these programs (apps/photos shell/g4-dock.c ...)
#   bin/forge run scripts/tests/run.sh TEST...            these, whatever list.txt says of when
# --jobs N: so many at once (1). --list: which those would be, and run none. --check: only whether list.txt is complete.
#
# Each has one of four results:
#   passed        it ended with 0
#   failed        it ended with something else, or said FAIL on a line and ended with 0 all the same
#   left out      nothing failed, but it says that it couldn't try something here (or ended with 77)
#   couldn't run  not finished in its time, or it says so itself (it ended with 2, 126 or 127 and no line says FAIL)
# It ends with 0 if all passed or left something out, 1 if any failed, 2 if any couldn't run, or if list.txt isn't complete.
#
# Each test has a system of its own (isolate.sh) and a session bus, and a ~/work of its own, in which there are the
# VM's build root, image, compilers, sources and downloads, to be read only: nothing it does reaches those, or another builder. All of it is
# deleted once it's done.
# Each has a share of the processors of its own, too: the quick ones as much as one builder, the longer ones 30 % of that (G4_WEIGHT=N for another).
# What it said stays in out/tests/NAME.log. Its time is list.txt's, for a machine with something to spare; G4_SLOW=3 for three times it.
set -u
HERE=$(cd "$(dirname "$0")" && pwd); REPO=$(cd "$HERE/../.." && pwd); LIST=${G4_TEST_LIST:-$HERE/list.txt}
GIVEN="buildroot-ppc image-root crossroot-amd64 toolchains downloads distfiles binpkgs src build"
if [ "${1:-}" = --inside ]; then      # FOLDER COMMAND...: in the test's own system, its session bus running
	# A ~/work of its own, with the roots, sources and downloads of the VM's in it, which can only be read.
	D=$2; shift 2
	for d in $GIVEN; do [ -d "$HOME/work/$d" ] && mkdir -p "$D/work/$d" && sudo mount --bind "$HOME/work/$d" "$D/work/$d" && sudo mount -o remount,bind,ro "$D/work/$d"; done
	# (The sources lie in the build root only while somebody builds in it: forge/buildroot.sh puts them there, and so does this.)
	d=buildroot-ppc/var/cache/distfiles; [ ! -d "$HOME/work/distfiles" ] || [ ! -d "$D/work/$d" ] || { sudo mount --bind "$HOME/work/distfiles" "$D/work/$d" && sudo mount -o remount,bind,ro "$D/work/$d"; }
	sudo mount --rbind "$D/work" "$HOME/work" || { echo "run.sh: no ~/work of its own"; exit 2; }
	# (/var is a layer in there, and a layer can't be put on a layer: a plain /var/tmp for the tests that make some.)
	mkdir -p "$D/vartmp" && chmod 1777 "$D/vartmp" && sudo mount --bind "$D/vartmp" /var/tmp || { echo "run.sh: no /var/tmp of its own"; exit 2; }
	# (For a moment after root has written in the shared folder it seems to be root's, and git then refuses it. For this tree, for the test only.)
	export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=safe.directory GIT_CONFIG_VALUE_0="$REPO"
	exec "$@"
fi

jobs=1 what=all since="" only=() names=() show=""
while [ $# -gt 0 ]; do
	case $1 in
	--jobs) jobs=${2:?a number}; shift ;;
	--quick) what=quick ;;
	--since) since=${2:?a commit}; shift ;;
	--for) while [ $# -gt 1 ] && [[ $2 != --* ]]; do only+=("${2%/}"); shift; done ;;
	--list) show=1 ;;
	--check) what=check ;;
	-*) sed -n '3,10p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
	*) names+=("${1#scripts/tests/}") ;;
	esac
	shift
done

# The list: a line for each script, and a script for each line.
declare -A when limit progs args why
bad=0; order=()
while IFS= read -r line; do
	note=""; [[ $line = *"#"* ]] && note=${line#*#} && note=${note# }
	read -r t w s f a <<<"${line%%#*}"
	[ -n "$t" ] || continue
	[ -z "${when[$t]:-}" ] || { echo "list.txt: $t is there twice"; bad=1; }
	case $w in quick | test) [[ $s =~ ^[0-9]+$ ]] || { echo "list.txt: $t: no time"; bad=1; } ;; hand | look | part) ;; *) echo "list.txt: $t: what is “$w”?"; bad=1 ;; esac
	[ "$w" != hand ] || [ -n "$note" ] || { echo "list.txt: $t is to be started by hand, and it doesn't say why"; bad=1; }
	[ -f "$HERE/$t" ] || { echo "list.txt: $t isn't there any more"; bad=1; }
	for p in ${f//,/ }; do [ "$p" = - ] || [ -e "$REPO/$p" ] || { [ "$w" = part ] && [ -e "$HERE/$p" ]; } || { echo "list.txt: $t is for $p, which isn't there"; bad=1; }; done
	when[$t]=$w limit[$t]=$s progs[$t]=$f args[$t]=$a why[$t]=$note; order+=("$t")
done < "$LIST"
while IFS= read -r f; do
	[ -n "${when[$f]:-}" ] || { echo "$f isn't in list.txt: how is it run, and what is it for? (or it's a part of another: part)"; bad=1; }
done < <(cd "$HERE" && find . \( -name '*.sh' -o -name '*.py' \) ! -path '*/__pycache__/*' | sed 's|^\./||' | sort)
[ $bad = 0 ] || { echo "list.txt has to be right first."; exit 2; }
[ $what != check ] || { echo "list.txt is complete: ${#order[@]} scripts"; exit 0; }

# Which are asked for. A test counts as changed with a program it's for, with itself, and with a part it uses.
changed=()
if [ -n "$since" ]; then
	# (Whatever git can't say is an error, not "nothing has changed".)
	g() { git -c safe.directory="$REPO" -C "$REPO" "$@"; }
	was=$(g diff --name-only "$since" --) && new=$(g ls-files --others --exclude-standard) || { echo "git can't say what has changed since $since"; exit 2; }
	mapfile -t changed < <(printf '%s\n' "$was" "$new" | grep . | sort -u)
	[ ${#changed[@]} -gt 0 ] || { echo "nothing has changed since $since"; exit 0; }
fi
for p in "${changed[@]}"; do      # a part: those it's a part of
	t=${p#scripts/tests/}; [ "${when[$t]:-}" = part ] && for u in ${progs[$t]//,/ }; do changed+=("scripts/tests/$u"); done
done
of() {      # TEST: is it for one of those asked for?
	local p q
	[ -n "$since" ] || [ ${#only[@]} -gt 0 ] || return 0
	for q in "${changed[@]}" "${only[@]}"; do
		[ "$q" != "scripts/tests/$1" ] || return 0
		for p in ${progs[$1]//,/ }; do [[ $q = "$p" || $q = "$p"/* || $p = "$q"/* ]] && return 0; done
	done
	return 1
}
run=() hand=()
if [ ${#names[@]} -gt 0 ]; then
	for t in "${names[@]}"; do [ -n "${when[$t]:-}" ] || t=$t.sh; [ -n "${when[$t]:-}" ] || { echo "no test $t"; exit 2; }
		[ "${when[$t]}" != part ] || { echo "$t is a part of ${progs[$t]}, not a test"; exit 2; }; run+=("$t"); done
else
	for w in quick test; do [ $w = test ] && [ $what = quick ] && continue
		for t in "${order[@]}"; do [ "${when[$t]}" = $w ] && of "$t" && run+=("$t"); done; done
	for t in "${order[@]}"; do [ "${when[$t]}" = hand ] && of "$t" && hand+=("$t"); done
fi
by_hand() { [ ${#hand[@]} = 0 ] || { echo "couldn't run here, only by hand:"; for t in "${hand[@]}"; do printf '   %-34s %s\n' "$t" "${why[$t]}"; done; }; }
if [ -n "$show" ]; then
	for t in "${run[@]}"; do printf '%-34s %-6s %5s s  %s\n' "$t" "${when[$t]}" "${limit[$t]}" "${progs[$t]}"; done
	by_hand
	exit 0
fi

L=$REPO/out/tests; mkdir -p "$L"; R=$(mktemp -d "$HOME/.g4-tests.XXXXXX") || exit 2
trap 'sudo rm -rf --one-file-system "${R:?}"' EXIT
. "$HERE/own-group.sh"
one() {      # TEST: run it, and write its result
	local t=$1 n s rc d most said r; local w=100; [ "${when[$t]}" = quick ] || w=30
	own_group "test-$t" "${G4_WEIGHT:-$w}"
	n=${t//\//_}; n=${n%.*}; d=$R/$n; mkdir -p "$d/work"; s=$(date +%s)
	most=$((${limit[$t]/-/600} * ${G4_SLOW:-1})); local how=(bash "$HERE/$t"); [[ $t != *.py ]] || how=(python3 "$HERE/$t")
	# (--disks before a test's own words in list.txt: it puts disks of its own in and out, and sees them come and go)
	local disks=() own=${args[$t]}; [[ $own != --disks* ]] || { disks=(--disks); own=${own#--disks}; }
	# (-k: a test that doesn't end when it's asked to; with it goes its whole system)
	timeout -k 20 $most nice -n 19 env G4_ISOLATE_DIR="$d/own" bash "$HERE/isolate.sh" ${disks[@]+"${disks[@]}"} dbus-run-session -- \
		bash "$HERE/run.sh" --inside "$d" "${how[@]}" $own > "$L/$n.log" 2>&1 < /dev/null; rc=$?
	said=$(grep -aE '^[[:space:]]*(FAIL|FAILED|WRONG|MISSED|NOT OK|not ok)([^A-Za-z]|$)' "$L/$n.log" | head -n 3)
	case $rc in
	124 | 137) r="couldn't run|not finished in $most s" ;;
	0) if [ -n "$said" ]; then r="failed|it ended with 0, but said: $said"
		elif s0=$(grep -aE "^[[:space:]]*(SKIP|skip  |NOT TESTED|\(.*(skipped|not tried|not tested|isn't tried|no history))" "$L/$n.log" | head -n 1) && [ -n "$s0" ]; then r="left out|$s0"
		else r="passed|"; fi ;;
	77) r="left out|$(grep -a . "$L/$n.log" | tail -n 1)" ;;
	2 | 126 | 127) if [ -n "$said" ]; then r="failed|$said"; else r="couldn't run|$(grep -a . "$L/$n.log" | tail -n 1)"; fi ;;
	*) r="failed|${said:-ended with $rc: $(grep -a . "$L/$n.log" | tail -n 1)}" ;;
	esac
	printf '%s\n' "$r" > "$R/$n.result"
	printf '%-13s %-34s %5s s  %s\n' "${r%%|*}" "$t" $(($(date +%s) - s)) "$(head -n 1 <<<"${r#*|}" | sed 's/^[[:space:]]*//' | cut -c1-170)"
	sudo rm -rf --one-file-system "$d"
}
[ ${#run[@]} -gt 0 ] || echo "no test that runs by itself is for that"
for t in "${run[@]}"; do
	while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n; done
	one "$t" &
done
wait
count() { cat "$R"/*.result 2>/dev/null | grep -c "^$1|"; }
f=$(count failed) c=$(count "couldn't run")
by_hand
h=""; [ ${#hand[@]} = 0 ] || h=" and ${#hand[@]} more only by hand"
echo "== $(count passed) passed, $f failed, $(count "left out") left something out, $c couldn't run$h; what each said is in out/tests"
[ "$f" = 0 ] || exit 1
[ "$c" = 0 ] || exit 2
