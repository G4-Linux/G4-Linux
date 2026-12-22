#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The passwords that were kept can still be opened after the keychain's file couldn't be read once, or with a page of it
# damaged: a new keychain is made only where there's surely none.
#   scripts/tests/keychain-kept.sh        in the forge VM (gcc, OpenSSL, SQLite, GLib, python3); needs no root and no screen
set -u
here=$(cd "$(dirname "$0")" && pwd); S=$(cd "$here/../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/var/tmp}/keychain-kept.XXXXXX"); mkdir -p "$W/run" "$W/src" "$W/home"; chmod 700 "$W/run"
pass=0 fail=0 P=
trap '[ -n "$P" ] && kill "$P" 2>/dev/null; rm -rf "${W:?}"' EXIT
is() { if [ "$2" = "$3" ]; then pass=$((pass + 1)); echo "ok    $1"; else fail=$((fail + 1)); echo "FAIL  $1: '$2', not '$3'"; fi; }
export HOME=$W/home XDG_DATA_HOME=$W/home/share XDG_CONFIG_HOME=$W/home/config XDG_RUNTIME_DIR=$W/run LC_ALL=C.UTF-8
cp -R "$S"/apps/keychain/. "$W/src/"; rm -f "$W"/src/*.o "$W/src/g4-keychaind" "$W/src/g4-keychain"
make -s -C "$W/src" CFLAGS="-O2 -g ${CFLAGS_EXTRA:-}" || exit 1
K=$W/src/g4-keychain D=$XDG_DATA_HOME/g4linux/keychain.db PW='correct horse' SECRET='only here'

# A disk that fails to read one page of the file, the first time it's asked for it.
cat > "$W/once.c" <<'C'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static int fails(int fd, off64_t at)
{
	static int done;
	char link[64], path[4096];
	const char *page = getenv("BAD_PAGE");
	snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
	ssize_t n = readlink(link, path, sizeof path - 1);
	if (done || !page || n < 11 || strncmp(path + n - 11, "keychain.db", 11) || at != atoll(page))
		return 0;
	fprintf(stderr, "(a page that couldn't be read, once)\n");
	return done = 1;
}
ssize_t pread64(int fd, void *b, size_t n, off64_t at)
{
	ssize_t (*real)(int, void *, size_t, off64_t) = (ssize_t (*)(int, void *, size_t, off64_t))dlsym(RTLD_NEXT, "pread64");
	return fails(fd, at) ? (errno = EIO, -1) : real(fd, b, n, at);
}
ssize_t pread(int fd, void *b, size_t n, off_t at) { return pread64(fd, b, n, at); }
C
gcc -shared -fPIC -o "$W/once.so" "$W/once.c" -ldl || exit 1

start() {       # start [PASSWORD]: as at login with a password, or without one (somebody who logs in by themselves)
	if [ -n "${1:-}" ]; then printf '%s' "$1" | "$W/src/g4-keychaind" --login >> "$W/log" 2>&1 & P=$!
	else LD_PRELOAD=${SHIM:-} "$W/src/g4-keychaind" < /dev/null >> "$W/log" 2>&1 & P=$!; fi
	for _ in $(seq 100); do "$K" status > /dev/null 2>&1 && break; sleep .1; done
}
stop() { kill "$P"; wait "$P" 2>/dev/null; P=; }
kept() { "$K" get web https://example.com me 2>/dev/null; }
# The page whose kind (its first byte: 10, an index's leaf) and words are these: its place in the file. With a word given
# instead: that one is damaged there.
page() { python3 - "$D" "$@" <<'PY'
import sys
path, word = sys.argv[1], sys.argv[2].encode()
b = bytearray(open(path, "rb").read())
size = int.from_bytes(b[16:18], "big")
at = next(i for i in range(size, len(b), size) if b[i] == 10 and word in b[i:i + size])
if len(sys.argv) > 3:
    w = b.index(word, at)
    b[w:w + len(word)] = sys.argv[3].encode()
    open(path, "wb").write(b)
print(at)
PY
}

start "$PW"; is "a new home: a keychain is made at login" "$("$K" status)" unlocked
printf '%s\n' "$SECRET" | "$K" set web https://example.com me "Example"; is "a password is kept" "$(kept)" "$SECRET"; stop
cp "$D" "$W/good.db"

BAD_PAGE=$(page wrapped); export BAD_PAGE
SHIM=$W/once.so start; is "one page couldn't be read, once: there is a keychain" "$("$K" status)" locked
echo "$PW" | "$K" unlock 2>/dev/null; is "...its password opens it, and what was kept is there" "$(kept)" "$SECRET"; stop
is "(the page was asked for)" "$(grep -c "couldn't be read, once" "$W/log")" 1

cp "$W/good.db" "$D"; page wrapped wrappee > /dev/null; cp "$D" "$W/damaged.db"
start "$PW"; is "a damaged page: no new keychain in its place" "$("$K" status)" mismatch
is "...and the file is as it was" "$(cmp -s "$D" "$W/damaged.db" && echo same)" same
"$K" reset; is "a new one when it's asked for" "$("$K" status) $(kept)" "unlocked "; stop
is "...with the old one kept aside" "$(cmp -s "$(ls "$XDG_DATA_HOME"/g4linux/keychain-renamed-*.db)" "$W/damaged.db" && echo same)" same
cp "$W/damaged.db" "$D"; python3 -c 'import sqlite3, sys; d = sqlite3.connect(sys.argv[1]); d.execute("REINDEX"); d.commit()' "$D"
start "$PW"; is "the file mended: every password opens again" "$(kept)" "$SECRET"; stop

echo "$pass passed, $fail failed"; [ "$fail" = 0 ]
