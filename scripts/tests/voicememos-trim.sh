#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Trimming a recording in Voice Memos never loses the whole one: it goes to the Trash, or stays beside the trimmed one, or
# nothing is trimmed. No screen or sound card needed.
#   scripts/tests/voicememos-trim.sh            (built with AddressSanitizer and UBSan)
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/../../apps/voicememos"
# (under the home folder: there's no Trash for files under /var/tmp)
mkdir -p "$HOME/work"; T="$(mktemp -d "$HOME/work/voicememos-trim.XXXXXX")" || exit 1; trap 'chmod -R u+rwX "${T:?}"; rm -rf "${T:?}"' EXIT
gcc -std=gnu11 -g -O1 -Wall -Wextra -fsanitize=address,undefined -I"$SRC" -o "$T/t" "$HERE/voicememos-trim.c" \
	$(pkg-config --cflags --libs gtk+-3.0 gstreamer-1.0 x11) -lm || exit 1
export HOME="$T/home" XDG_DATA_HOME="$T/home/.local/share" XDG_CONFIG_HOME="$T/home/.config" XDG_CACHE_HOME="$T/home/.cache"
export DBUS_SESSION_BUS_ADDRESS=disabled: ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 LC_ALL=C.UTF-8
M="$HOME/Memos"; mkdir -p "$M" "$XDG_DATA_HOME"
bad=0
check() { if [ "$2" = "$3" ]; then echo "PASS  $1"; else echo "FAIL  $1"; echo "      it is:     $2"; echo "      should be: $3"; bad=1; fi; }
# trim: a new trimmed one, "short N", is put in the recording's place; then what's said, the recording, and what's kept
trim() {
	echo "short $1" > "$M/.new.opus"; local said; said=$("$T/t" "$M/Song.opus" "$M/.new.opus" 2> "$T/err"); [ -n "$said" ] || cat "$T/err" >&2
	echo "$said: $(cat "$M/Song.opus"); kept: $(find "$M" "$XDG_DATA_HOME/Trash/files" -name '*before trimming*' -exec cat {} + 2> /dev/null | sort | tr '\n' ',')"
}
echo "the whole song" > "$M/Song.opus"
check "trimmed; the whole recording is kept" "$(trim 1)" "trimmed: short 1; kept: the whole song,"
rm -rf "$XDG_DATA_HOME/Trash"; echo "in its place" > "$XDG_DATA_HOME/Trash"        # (no Trash can be made)
echo "the whole song" > "$M/Song.opus"
check "no Trash: it's kept beside the trimmed one" "$(trim 2)" "trimmed: short 2; kept: the whole song,"
echo "sung again" > "$M/Song.opus"
check "and one of that name is kept already: nothing is trimmed" "$(trim 3)" "not trimmed: sung again; kept: the whole song,"
check "nothing else is left behind" "$(ls -A "$M" | tr '\n' ',')" "Song (before trimming).opus,Song.opus,"
[ $bad = 0 ] && echo "voicememos-trim: all passed" || echo "voicememos-trim: FAILED"
exit $bad
