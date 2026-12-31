#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What libsoup does with its connections and cookies, with our patches (forge/portage/patches/net-libs/libsoup/0004-* to 0007-*): POSTs share the host's
# HTTP/2 connection, none is ever taken twice, whatever the server does with it, after sleep a new connection is made, and they all go
# over one kind of address, IPv4 or IPv6. The library is built from the package's own source for the machine this runs on, in a folder of
# its own. In the forge VM, about three minutes; the kinds need sudo without a password, for a network of their own (isolate.sh):
#   scripts/tests/web-connections.sh            with our patches
#   scripts/tests/web-connections.sh plain      without 0004 to 0007: has to fail
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
command -v meson > /dev/null && pkg-config --exists libnghttp2 gio-2.0 sqlite3 libpsl || { echo "needs meson and the headers of nghttp2, GLib, SQLite and libpsl" >&2; exit 2; }
src=$(ls "$BR"/var/cache/distfiles/libsoup-3.*.tar.xz | sort -V | tail -1); [ -f "$src" ] || { echo "no source of libsoup in the build root" >&2; exit 2; }
T=$(mktemp -d "$WORK/web-connections.XXXXXX"); trap 'rm -rf "${T:?}"' EXIT; fail=0; mkdir "$T/src"; tar -xJf "$src" --strip-components=1 -C "$T/src"
for p in "$ROOT"/forge/portage/patches/net-libs/libsoup/*.patch; do
	case ${1:-}:${p##*/} in plain:000[4567]*) continue ;; esac
	patch -s -p1 --fuzz=0 -d "$T/src" < "$p" || { echo "FAILED: ${p##*/} doesn't fit $(basename "$src")"; exit 1; }
done
off=(); for o in docs introspection vapi sysprof gssapi ntlm pkcs11_tests autobahn; do off+=("-D$o=disabled"); done
{ meson setup "$T/b" "$T/src" --buildtype=release -Dtests=false "${off[@]}" -Dtls_check=false && ninja -j3 -C "$T/b"; } > "$T/build.log" 2>&1 || { tail -20 "$T/build.log"; echo "FAILED: it doesn't build"; exit 1; }
inc=(-I"$T/src"); while IFS= read -r d; do inc+=("-I$d"); done < <(find "$T/src/libsoup" -type d); inc+=(-I"$T/b/libsoup")
for c in count refused idle kinds cookies; do
	gcc -O1 -Wall -Wextra -rdynamic -o "$T/$c" "$ROOT/scripts/tests/web-connections/$c.c" "${inc[@]}" $(pkg-config --cflags gio-2.0 libnghttp2) -L"$T/b/libsoup" -lsoup-3.0 $(pkg-config --libs gio-2.0 libnghttp2) -ldl || exit 1
done
k=("$T/src/tests/test-cert.pem" "$T/src/tests/test-key.pem"); export LD_LIBRARY_PATH="$T/b/libsoup"
for v in h2 h1; do echo "-- count $v"; timeout 60 "$T/count" $v "${k[@]}" | grep -v "  one POST"; [ "${PIPESTATUS[0]}" = 0 ] || { echo "BAD"; fail=1; }; done
echo "-- refused"; for c in take refuse goaway earlier polite polite2 fatal cut reset; do timeout 20 "$T/refused" $c "${k[@]}" || fail=1; done
echo "-- idle"; timeout 90 "$T/idle" "${k[@]}" || fail=1
echo "-- cookies"
"$T/cookies" "$T/cookies.sqlite" || fail=1
echo "-- kinds"
if sudo -n true 2> /dev/null && command -v tc openssl > /dev/null; then "$ROOT/scripts/tests/isolate.sh" env LD_LIBRARY_PATH="$LD_LIBRARY_PATH" python3 "$ROOT/scripts/tests/web-connections/kinds.py" "$T/kinds" || fail=1
elif [ $fail = 0 ]; then echo "== passed, but for the kinds of address: needs sudo without a password, tc and openssl"; exit 77; fi
[ $fail = 0 ] && echo "== passed" || echo "== FAILED"; exit $fail
