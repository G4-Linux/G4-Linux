#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Every seed once, each in its own process: the regression test for what fuzzing has found.
#
#   bin/forge run bash scripts/tests/fuzz/seeds.sh [TARGET...]      (all of them with none named)
#
# A seed fails on a sanitizer report, a failed check, 20 seconds of processor time or 1.2 GB.
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
export FUZZ_OUT="${FUZZ_OUT:-$HOME/work/fuzz/bin}"
[ $# -gt 0 ] || set -- $(cd "$here/targets" && ls ./*.c | sed 's,^\./,,;s,\.c$,,')
tmp=$(mktemp -d /var/tmp/g4-seeds.XXXXXX); trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/home"
python3 -B "$here/binary-seeds.py" "$tmp/seeds" || exit 1
fails=0
for t in "$@"; do
  if ! nice -n 19 bash "$here/build.sh" "$t" > "$tmp/build" 2>&1; then
    echo "$t: not built: $(grep -m1 -E 'error|undefined|not found' "$tmp/build")"
    fails=$((fails + 1)); continue
  fi
  n=0; ok=0
  for f in "$here/seeds/$t"/* "$tmp/seeds/$t"/*; do
    [ -f "$f" ] || continue
    n=$((n + 1))
    if HOME="$tmp/home" TMPDIR="$tmp/home" XDG_DATA_HOME="$tmp/home/d" XDG_CONFIG_HOME="$tmp/home/c" XDG_CACHE_HOME="$tmp/home/k" \
       ASAN_OPTIONS=detect_leaks=0:hard_rss_limit_mb=1200:handle_abort=1 UBSAN_OPTIONS=print_stacktrace=1 \
       nice -n 19 "$FUZZ_OUT/$t" -t "${MS:-2000}" "$f" > "$tmp/log" 2>&1; then
      ok=$((ok + 1))
    else
      echo "  FAIL $t $(basename "$f"): $(grep -m1 -aE 'ESCAPED|SUMMARY|runtime error|engine: |hard rss' "$tmp/log" | cut -c1-160)"
      fails=$((fails + 1))
    fi
  done
  echo "$t: $ok of $n"
done
echo "== $([ $fails = 0 ] && echo PASS || echo "FAIL ($fails)")"
[ $fails = 0 ]
