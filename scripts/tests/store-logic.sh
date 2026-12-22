#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The App Store's searching, sizes and reasons, and how `g4 install --watched` stops: between packages,
# never half-way through one, and it goes on to its end if the App Store goes. Nothing is installed.
#   scripts/tests/store-logic.sh     (in the VM; its files go in a new folder in ~/work)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"
T=$(mktemp -d "$HOME/work/store-logic.XXXXXX") || exit 1
f=0; ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
mkdir -p "$T"/db/{lib-x/lib-1.0,lib-x/lib-2go-3.0,lib-x/two-1,app-x/-MERGING-half-1.0} "$T/data/shell" "$T/cache"
cp "$S/shell/store.conf" "$T/data/shell/"
cat > "$T/Packages" <<'P'
VERSION: 0

CPV: app-x/app-1.9
SIZE: 9999

CPV: app-x/app-1.10-r2
RDEPEND: >=lib-x/lib-0.5:0/3= new-x/new[flag] || ( lib-x/one lib-x/two ) || ( ( lib-x/no lib-x/nay ) lib-x/can ) !!old-x/old
SIZE: 1000

CPV: new-x/new-2
RDEPEND: ~deep-x/deep-1.2 lib-x/lib
SIZE: 200

CPV: deep-x/deep-1.2
RDEPEND: new-x/new
SIZE: 30

CPV: lib-x/one-1
SIZE: 70000

CPV: lib-x/can-1
SIZE: 4
P
gcc -g -O1 -Wall -Wextra -fsanitize=address,undefined -I"$S/shell" -o "$T/logic" "$S/scripts/tests/store-logic.c" $(pkg-config --cflags --libs gtk+-3.0) -lm || exit 1
env ASAN_OPTIONS=detect_leaks=0 XDG_CACHE_HOME="$T/cache" G4_STORE_OFFLINE=1 G4_STORE_UNTESTED=1 G4_STORE_DATA="$T/data" G4_STORE_PKGDB="$T/db" G4_STORE_INDEX="$T/Packages" "$T/logic" || f=$((f + 1))

cd "$T" || exit 1
cat > emerge <<'E'
#!/bin/bash
trap 'exit 130' INT
for i in 1 2 3; do echo ">>> Emerging binary ($i of 3) a/b-$i"; sleep .6 & wait $!; echo ">>> Installing ($i of 3) a/b-$i"; echo $i >> began; sleep .8 & wait $!; echo $i >> ended; echo ">>> Completed ($i of 3) a/b-$i"; done
E
chmod +x emerge
W=$(sed -n "/^WATCH='/,/^'/p" "$S/installer/g4" | sed "1s/^WATCH='//; \$d")
t() { : > began; : > ended; }; n() { wc -l < "$1"; }
t; sleep 6 | python3 -c "$W" ./emerge > o; ok "Left alone: all three, exit 0" '[ ${PIPESTATUS[1]:-0} = 0 ] && [ $(n ended) = 3 ]'
t; (sleep .2; echo stop; sleep 1) | python3 -c "$W" ./emerge > o; c=${PIPESTATUS[1]}; ok "Stopped while downloading: none, exit 130" '[ $c = 130 ] && [ $(n began) = 0 ]'
# (when it has begun, however long that took: on a busy machine a second wasn't enough)
t; (until [ -s began ]; do sleep .05; done; echo stop; sleep 2) | python3 -c "$W" ./emerge > o; c=${PIPESTATUS[1]}; ok "Stopped while the first goes in: that one whole, no more" '[ $c = 130 ] && [ $(n began) = 1 ] && [ $(n ended) = 1 ]'
t; python3 -c "$W" ./emerge < /dev/null | head -n 1 > /dev/null; c=${PIPESTATUS[0]}; ok "The App Store gone: it goes on to its end" '[ $c = 0 ] && [ $(n ended) = 3 ]'
echo "$([ $f = 0 ] && echo all passed || echo "$f failed")   ($T)"; [ $f = 0 ]
