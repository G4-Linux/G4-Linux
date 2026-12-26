#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Fuzz one target: run.sh TARGET SECONDS [engine options]
# Starts again after each crash, keeps one input for each different place it happens in
# $FUZZ_WORK/TARGET/crashes (named by the first frame of ours), and says what it found.
# Exit status 1 if there's anything in there, from this run or one before; 2 if the target didn't run.
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
bin="${FUZZ_OUT:-$HOME/work/fuzz/bin}"; work="${FUZZ_WORK:-$HOME/work/fuzz/work}/$1"
t="$1"; secs="$2"; shift 2
[ -x "$bin/$t" ] || { echo "$t isn't built: scripts/tests/fuzz/build.sh $t" >&2; exit 2; }
mkdir -p "$work/crashes" "$work/corpus" "$work/tmp"
export TMPDIR="$work/tmp" HOME="$work/tmp" XDG_CONFIG_HOME="$work/tmp/c" XDG_DATA_HOME="$work/tmp/d" XDG_CACHE_HOME="$work/tmp/k"
export ASAN_OPTIONS="detect_leaks=0:quarantine_size_mb=16:hard_rss_limit_mb=${FUZZ_RSS:-1200}:allocator_may_return_null=0:handle_abort=1:detect_stack_use_after_return=1"
export UBSAN_OPTIONS="print_stacktrace=1" G_DEBUG="${G_DEBUG:-}" G_MESSAGES_DEBUG= LC_ALL=C.UTF-8
end=$((SECONDS + secs)); ran=
# (seeds that aren't text are made, not kept)
[ -d "$work/../seeds" ] || { python3 "$here/binary-seeds.py" "$work/../seeds.$$" && mv -T "$work/../seeds.$$" "$work/../seeds"; } ||
  { echo "the seeds that aren't text couldn't be made" >&2; exit 2; }
while [ $SECONDS -lt $end ]; do
  dict=(); [ -f "$here/dict/${t%%_*}.dict" ] && dict=(-d "$here/dict/${t%%_*}.dict")
  [ -f "$here/dict/$t.dict" ] && dict=(-d "$here/dict/$t.dict")
  nice -n 19 "$bin/$t" -s $((end - SECONDS)) -o "$work" "${dict[@]}" "$@" "$here/seeds/$t" "$work/../seeds/$t" "$work/corpus" > "$work/log" 2>&1
  rc=$?
  if [ $rc -eq 0 ]; then ran=1; grep -a '^engine:' "$work/log"; break; fi
  # where: the kind, and the first frames in our own sources
  kind=$(grep -aoE 'AddressSanitizer: [a-zA-Z-]+|runtime error: [a-z ]+|engine: hang|hard rss limit|assertion failed|CRITICAL' "$work/log" | head -1 | tr -c 'a-zA-Z\n' '-')
  at=$(grep -aE '^ +#[0-9]+ ' "$work/log" | grep -aE '/(apps|shell|radio|targets)/' | sed -nE 's/.* in ([^ ]+) .*\/([^/ ]+:[0-9]+).*/\1-\2/p' | head -1 | tr ':/' '--')
  name="${kind:-exit$rc}_${at:-unknown}"
  if [ ! -e "$work/crashes/$name" ]; then
    python3 -I - "$work/current" "$work/crashes/$name" <<'PY'
import struct, sys
d = open(sys.argv[1], 'rb').read()
open(sys.argv[2], 'wb').write(d[8:8 + struct.unpack('<I', d[:4])[0]])
PY
    cp "$work/log" "$work/crashes/$name.log"
    echo "NEW $t: $name"
  fi
done
found=$(ls "$work/crashes" | grep -v '\.log$')
[ -z "$found" ] || { sed "s/^/$t: /" <<<"$found"; exit 1; }
[ -n "$ran" ] || { echo "$t didn't run to its end, and left nothing to look at:" >&2; tail -n 5 "$work/log" >&2; exit 2; }
echo "$t: nothing found"
