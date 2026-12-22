#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# g4-get on a public G4 Linux: from G4 Linux's releases, never from a server on the network.
#   scripts/tests/get-public.sh      (Linux with user namespaces: bin/forge run ...)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); T=$(mktemp -d /var/tmp/get-public.XXXX); trap 'rm -rf "$T"' EXIT; fails=0
check() { if eval "$2"; then echo "PASS $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi; }
mkdir "$T/bin"; for p in g4 g4-update curl emerge sudo ip; do printf '#!/bin/sh\necho "%s $*" >> %s/ran\n' $p "$T" > "$T/bin/$p"; done; chmod +x "$T"/bin/*
get() { : > "$T/ran"; unshare -rm sh -c "mount -t tmpfs t /mnt && mkdir /mnt/u /mnt/w && mount -t overlay o -o lowerdir=/etc,upperdir=/mnt/u,workdir=/mnt/w /etc && echo $1 > /etc/g4linux-edition && shift && PATH=$T/bin:\$PATH bash $S/installer/g4-get \"\$@\"" sh "$@" > "$T/said" 2>&1; }
get public web; check "a set comes from the releases" '[ "$(cat $T/ran)" = "g4 install g4linux/web" ]'
get public; check "with none named, only sets there are" '[ "$(cat $T/ran)" = "g4 install g4linux/apps g4linux/web" ] && [ -d $S/overlay/g4linux/apps ] && [ -d $S/overlay/g4linux/web ]'
get public --update; check "updates are Software Update's" '[ "$(cat $T/ran)" = "g4-update " ]'
get public --from 192.0.2.1; check "another server isn't asked" '[ $? != 0 ] || [ ! -s $T/ran ]'
get personal web; check "a personal Mac still looks for its iMac" 'grep -q "^ip " $T/ran'
echo "get-public: $fails failed"; [ $fails = 0 ]
