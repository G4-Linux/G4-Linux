#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Software Update fetches G4 Linux's part of the package settings by itself (settings-....tar.xz) if this Mac has the Gentoo part
# that goes with it, and all of them (repos-....tar.xz) in any doubt; and whenever it's cut off, a whole set is there and the next
# one goes through. The real g4-update, g4-update-pick, g4-index and repos-id.py, with a stand-in for GitHub's releases, a small
# Gentoo repository, a test key and an emerge that does nothing, in private mounts (nothing of this machine's is touched).
#   bin/forge run scripts/tests/small-settings.sh          (some minutes)
# (Read whole before it runs, so that it can be edited meanwhile.)
{
set -u
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; ID="$ROOT/forge/repos-id.py"
W=$(mktemp -d "${G4_WORK:-$HOME/work}/small-settings.XXXX") || exit 2; fails=0; n=0; server=""
PORT=$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
trap '[ -n "$server" ] && kill "$server" 2>/dev/null; for g in gpg other; do GNUPGHOME=$W/$g gpgconf --kill all 2>/dev/null; done; rm -rf "${W:?}"' EXIT
check() { n=$((n + 1)); if eval "$2"; then echo "PASS $1"; else echo "FAIL $1"; printf '%s\n' "${out:-}" | sed 's/^/     /' | tail -n 12; fails=$((fails + 1)); fi; }
U=http://127.0.0.1:$PORT/releases; S=$W/srv/releases; D=$S/download/packages-2027-u5; REPOS=$W/repos
mkdir -p "$D" "$S/latest/download" "$W"/{gpg,other,etc/portage/binrepos.conf,etc/portage/g4linux-gnupg,etc/g4linux,libexec,bin,stubs,keys,cache,lib,log,repos,made}
chmod 700 "$W"/{gpg,other}
for g in gpg other; do GNUPGHOME=$W/$g gpg --batch --quiet --passphrase '' --quick-generate-key $g@example.invalid ed25519 sign never 2>/dev/null; done
GNUPGHOME=$W/gpg gpg --batch --export > "$W/keys/g4linux-release.gpg"
sign() { GNUPGHOME=$W/${2:-gpg} gpg --batch --yes --quiet --detach-sign --output "$1.sig" "$1"; }

# The releases' settings: update 5's; 4's (another G4 Linux part, the same Gentoo part); and 3's (both are others).
gentoo() { # FOLDER WORD
  local c p; mkdir -p "$1"/{metadata/md5-cache,profiles}; echo gentoo > "$1/profiles/repo_name"; echo "$2" > "$1/profiles/package.mask"; echo now > "$1/metadata/timestamp.chk"
  for c in app-misc dev-libs x11-libs; do for p in a b c; do mkdir -p "$1/$c/$p/files"; echo "$c/$p $2" > "$1/$c/$p/$p-1.ebuild"; ln -s "$p-1.ebuild" "$1/$c/$p/files/link"; echo "$c/$p" > "$1/metadata/md5-cache/$c-$p"; done; done; }
g4linux() { mkdir -p "$1"/{profiles,metadata,g4linux/shell}; echo g4linux > "$1/profiles/repo_name"; echo "masters = gentoo" > "$1/metadata/layout.conf"; echo "$2" > "$1/g4linux/shell/shell-$2.ebuild"; }
release() { # UPDATE GENTOO'S WORD: made/uN, with its archives as release.sh packs them
  local d=$W/made/u$1; mkdir -p "$d"; gentoo "$d/gentoo" "$2"; g4linux "$d/g4linux" "$1"
  id=$(python3 -I "$ID" "$d/gentoo" --write); id=${id%% *}; echo "$id" > "$d/id"; echo "release=2027 revision=$1 gentoo=$id" > "$d/about"
  tar -C "$d" --owner=0 --group=0 --numeric-owner -cf - gentoo g4linux | xz > "$d/repos.tar.xz"
  tar -C "$d" --owner=0 --group=0 --numeric-owner -cf - about g4linux | xz > "$d/settings.tar.xz"; }
release 3 two; release 4 one; release 5 one
printf 'ARCH: ppc\nURI: %s/download\n\nCPV: app-misc/hello-1\nBUILD_TIME: 5\nSIZE: 1000\nPATH: packages-2027-u5/hello.gpkg.tar\n\n' "$U" > "$D/Packages"
# publish [ENTRY]: update.json offers update 5. ENTRY: what it says of the settings by themselves (nothing: nothing).
publish() {
  python3 - "$S/latest/download/update.json" "$U" "$D/Packages" "$(stat -c %s "$D/repos.tar.xz" 2>/dev/null || echo 0)" "${1:-}" <<'PY'
import hashlib, json, sys
out, u, index, whole, own = sys.argv[1:]
at = u + "/download/packages-2027-u5"
e = {"version": "2027", "revision": 5, "from": "2027", "shown": "27", "name": "G4 Linux 27 Tasman", "binhost": at, "repos": at + "/repos.tar.xz", "notes": "",
     "size": {"download": 1, "installed": 1, "repos": int(whole)}}
if own:
    e["settings"] = json.loads(own)
json.dump({"format": 2, "made": 1000, "releases": [e], "indexes": {at: hashlib.sha512(open(index, "rb").read()).hexdigest()}}, open(out, "w"))
PY
  sign "$S/latest/download/update.json"; }
offer() { # both archives, right
  for f in repos settings; do rm -f "${D:?}/$f.tar.xz" "${D:?}/$f.tar.xz.sig"; cp "$W/made/u5/$f.tar.xz" "$D/"; sign "$D/$f.tar.xz"; done
  publish "{\"url\": \"$U/download/packages-2027-u5/settings.tar.xz\", \"size\": $(stat -c %s "$D/settings.tar.xz"), \"gentoo\": \"${1:-$(cat "$W/made/u5/id")}\"}"; }

# A Mac: with update N's settings, as tar unpacks them.
cp "$ROOT"/installer/{g4-index,g4-update-pick,g4-update-needs} "$W/libexec/"; cp "$ROOT/installer/g4-update" "$W/bin/"
printf '#!/bin/bash\nexit 0\n' | tee "$W/libexec/g4-kernel-flavour" "$W/libexec/g4-setup" "$W/stubs/emerge" > /dev/null; chmod 755 "$W"/libexec/* "$W"/stubs/*
command -v gpgv > /dev/null || { printf '#!/bin/bash\nexec gpg --batch --no-default-keyring --keyring "$2" --verify "$3" "$4"\n' > "$W/bin/gpgv"; chmod +x "$W/bin/gpgv"; }
echo "BASE=$U" > "$W/etc/g4linux/update.conf"; printf 'VERSION_ID="2027"\nVERSION="27"\n' > "$W/os-release"
has() {
  rm -rf "${REPOS:?}" "${W:?}/cache" "${W:?}/lib"; mkdir -p "$REPOS" "$W/cache" "$W/lib"
  tar -xJf "$W/made/u$1/repos.tar.xz" -C "$REPOS"; echo "$1" > "$W/etc/g4linux/revision"; }
cat > "$W/mac" <<X
set -e
mount -t tmpfs t /mnt; mkdir -p /mnt/{eu,ew,uu,uw} /mnt/usr/{share/g4linux/keys,libexec/g4linux}
mount -t overlay o -o lowerdir=/etc,upperdir=/mnt/eu,workdir=/mnt/ew /etc; mount -t overlay o -o lowerdir=/mnt/usr:/usr,upperdir=/mnt/uu,workdir=/mnt/uw /usr
rm -f /etc/os-release; cp $W/os-release /etc/os-release; mkdir -p /etc/portage /etc/g4linux
mount --bind $W/etc/portage /etc/portage; mount --bind $W/etc/g4linux /etc/g4linux
mount --bind $W/keys /usr/share/g4linux/keys; mount --bind $W/libexec /usr/libexec/g4linux
mount -t tmpfs t /var; mkdir -p /var/{db/repos,db/pkg,lib,cache,log,tmp}; mount --bind $REPOS /var/db/repos
mount --bind $W/lib /var/lib; mount --bind $W/cache /var/cache; mount -t tmpfs t /run; mount --bind $W/log /var/log
export PATH=$W/stubs:$W/bin:\$PATH HOME=$W GNUPGHOME=$W/gpg LC_ALL=C.UTF-8
set +e
X
mac() { setsid -w unshare -rm bash -c ". $W/mac; $*" 2>&1; }
python3 -c 'import http.server as h, os, socketserver as s, sys
s.TCPServer.allow_reuse_address = True
os.chdir(sys.argv[2]); s.ThreadingTCPServer(("127.0.0.1", int(sys.argv[1])), h.SimpleHTTPRequestHandler).serve_forever()' "$PORT" "$W/srv" 2>> "$W/asked" > /dev/null & server=$!
for _ in $(seq 100); do curl -s -o /dev/null "http://127.0.0.1:$PORT/" && break; sleep .2; done

# What it did: which archives it asked for, and what the Mac has now.
update() { : > "$W/asked"; out=$(mac "g4-update --yes"); rc=$?; }
way() { grep -q 'GET [^ ]*/repos.tar.xz ' "$W/asked" && echo -n whole; grep -q 'GET [^ ]*/settings.tar.xz ' "$W/asked" && echo -n small; }
same() { diff -r --no-dereference "$1" "$2" > /dev/null 2>&1; }
is5() { same "$REPOS/gentoo" "$W/made/u5/gentoo" && same "$REPOS/g4linux" "$W/made/u5/g4linux"; }
tidy() { [ "$(ls -A "$REPOS" | tr '\n' ' ')" = "g4linux gentoo " ] && [ -z "$(find "$W/cache" -name '*.tar.xz*')" ]; }
done5() { [ $rc = 0 ] && [ "$(cat "$W/etc/g4linux/revision")" = 5 ] && is5 && tidy; }

offer; has 4; at=$(stat -c %i "$REPOS/gentoo"); size=$(stat -c %s "$D/settings.tar.xz"); out=$(mac "g4-update --needs")
check "the size that's said is the small archive's" '[ "$out" = "programs=0
bytes=$size" ]'
update
check "a Mac with the same Gentoo part fetches G4 Linux's by itself" '[ "$(way)" = small ] && done5'
check "...and its Gentoo part isn't touched" '[ "$(stat -c %i "$REPOS/gentoo")" = "$at" ]'
has 4; echo 1 > "$W/etc/g4linux/revision"; update
check "...from an older update too" '[ "$(way)" = small ] && done5'
has 3; size=$(stat -c %s "$D/repos.tar.xz"); out=$(mac "g4-update --needs")
check "another Gentoo part: the whole archive's size is said" '[ "$out" = "programs=0
bytes=$size" ]'
update; check "...and that's fetched" '[ "$(way)" = whole ] && done5'
has 4; rm "${REPOS:?}/gentoo/metadata/g4linux-snapshot"; update
check "a Gentoo part that doesn't say which it is (every Mac before update 14): all of it" '[ "$(way)" = whole ] && done5'
has 4; sleep 1.1; echo new > "$REPOS/gentoo/dev-libs/b/b-2.ebuild"; update
check "one that somebody's sync, cut off, has begun to change: all of it" '[ "$(way)" = whole ] && done5'
has 4; rm -r "${REPOS:?}/gentoo/dev-libs/b"; touch -d @1000000000 "$REPOS/gentoo/dev-libs"; update
check "one with a package missing, whatever the dates: all of it" '[ "$(way)" = whole ] && done5'
has 4; mkdir "$REPOS/gentoo/dev-libs/d"; touch -d @1000000000 "$REPOS/gentoo/dev-libs"{/d,}; update
check "one with a package more: all of it" '[ "$(way)" = whole ] && done5'
has 4; rm -r "${REPOS:?}/gentoo"; update; check "no Gentoo part at all: all of it" '[ "$(way)" = whole ] && done5'
publish; has 4; update; check "an update.json that doesn't name the small one: all of it" '[ "$(way)" = whole ] && done5'
offer no-id; has 4; update; check "...or without a proper ID" '[ "$(way)" = whole ] && done5'
offer; printf x | dd of="$D/settings.tar.xz" bs=1 seek=100 conv=notrunc status=none; has 4; update
check "a damaged small archive isn't used: all of it" '[[ "$(way)" = whole* ]] && done5 && [[ "$out" == *"signed with"* ]]'
offer; sign "$D/settings.tar.xz" other; has 4; update
check "one signed with another key: all of it" '[[ "$(way)" = whole* ]] && done5 && [[ "$out" == *"signed with"* ]]'
offer; cp "$W/made/u4/settings.tar.xz" "$D/"; sign "$D/settings.tar.xz"; has 4; update
check "another release's, though signed: all of it" '[[ "$(way)" = whole* ]] && done5 && [[ "$out" == *"this release"* ]]'
offer; head -c 300 "$W/made/u5/settings.tar.xz" > "$D/settings.tar.xz"; sign "$D/settings.tar.xz"; has 4; update
check "one that can't be unpacked, though signed: all of it" '[[ "$(way)" = whole* ]] && done5 && [[ "$out" == *"unpacked"* ]]'
offer; rm "${D:?}/settings.tar.xz"; has 4; update; check "one that isn't there: all of it" '[[ "$(way)" = whole* ]] && done5'
offer; rm "${D:?}/settings.tar.xz.sig"; has 4; update; check "...or its signature isn't" '[[ "$(way)" = whole* ]] && done5'
offer; rm "${D:?}/settings.tar.xz" "${D:?}/repos.tar.xz"; has 4; update
check "neither to be had: it says so, and the Mac's own stay" '[ $rc != 0 ] && [[ "$out" == *"could not fetch"* ]] && same "$REPOS/gentoo" "$W/made/u4/gentoo" && same "$REPOS/g4linux" "$W/made/u4/g4linux" && [ "$(ls -A "$REPOS" | wc -l)" = 2 ] && [ "$(cat "$W/etc/g4linux/revision")" = 4 ]'
offer; rm "${D:?}/settings.tar.xz"; sign "$D/repos.tar.xz" other; has 4; update
check "nor is the whole one used, signed with another key" '[ $rc != 0 ] && same "$REPOS/g4linux" "$W/made/u4/g4linux" && [ "$(ls -A "$REPOS" | wc -l)" = 2 ]'

# A full disk: the settings on one of their own, with room for them and little more.
offer; has 3
out=$(mac "mount -t tmpfs -o nr_inodes=$(($(tar -tf "$W/made/u3/repos.tar.xz" | wc -l) + 9)) t /var/db/repos; tar -xJf $W/made/u3/repos.tar.xz -C /var/db/repos; g4-update --yes; echo rc=\$?; diff -r --no-dereference /var/db/repos/gentoo $W/made/u3/gentoo && diff -r /var/db/repos/g4linux $W/made/u3/g4linux && ls -A /var/db/repos | tr '\n' ' '")
check "a full disk: it says so, and the old ones are whole, with nothing left beside them" '[[ "$out" == *"could not unpack"*"rc=1"*"g4linux gentoo "* ]]'

# Cut off (killed, with everything it started) before each command that does anything and halfway through unpacking.
for c in curl tar sync mv rm mkdir emerge; do
  real=$(command -v $c); [ $c != emerge ] || real=/bin/true
  cat > "$W/stubs/$c" <<X
#!/bin/bash
[ -n "\${CUT:-}" ] || [ -n "\${NO_EXCHANGE:-}" ] || exec $real "\$@"
[ -z "\${NO_EXCHANGE:-}" ] || [ $c != mv ] || [[ " \$* " != *" --exchange "* ]] || exit 1
[ -n "\${CUT:-}" ] || exec $real "\$@"
i=\$(( \$(cat $W/step) + 1 )); echo \$i > $W/step
end() { echo "$c \$*" >> $W/cut; kill -9 0; sleep 9; }
[ "\$CUT" != "\$i-" ] || end "\$@"
[ "\$CUT" != "\$i/" ] || [ $c != tar ] || { $real "\$@" --exclude='x11-libs*' --exclude='g4linux/g4linux*'; end "\$@"; }
exec $real "\$@"
X
  chmod 755 "$W/stubs/$c"
done
whole() { for r in gentoo g4linux; do same "$REPOS/$r" "$W/made/u$1/$r" || same "$REPOS/$r" "$W/made/u5/$r" || return 1; done; }
cuts() { # NAME FROM WAY [NO_EXCHANGE]
  local i=0 part cut=0 torn=0 lost=0 stuck=0 slow=0 end=0 l more; : > "$W/cut"; out=""
  while [ $end = 0 ] && [ $i -lt 80 ]; do i=$((i + 1))
    for part in - /; do
      has "$2"; echo 0 > "$W/step"; l=$(wc -l < "$W/cut")
      mac "export CUT=$i$part NO_EXCHANGE=${4:-}; g4-update --yes" > "$W/run" 2>&1
      if [ "$(wc -l < "$W/cut")" = "$l" ]; then [ $part = / ] || end=1; continue; fi
      end=0; cut=$((cut + 1))
      whole "$2" || { [ -n "${4:-}" ] && torn=$((torn + 1)) || { lost=$((lost + 1)); out+="no whole set after: $i$part $(tail -n 1 "$W/cut")"$'\n'; }; }
      : > "$W/asked"; more=$(mac "export NO_EXCHANGE=${4:-}; g4-update --yes"); rc=$?
      done5 || { [ $rc = 0 ] && [[ "$more" == *"up to date"* ]] && is5; } ||
        { stuck=$((stuck + 1)); out+="the next update didn't mend: $i$part $(tail -n 1 "$W/cut")"$'\n'"$(printf '%s\n' "$more" | tail -n 3)"$'\n'; }
      [ "$3" != small ] || [[ "$(way)" != *whole* ]] || slow=$((slow + 1))
    done
  done
  check "$1: cut off at $cut places, a whole set each time${4:+ (but for $torn between two renames)}, and the next update goes through" "[ $cut -gt 20 ] && [ $lost = 0 ] && [ $stuck = 0 ] && [ $slow = 0 ]"
}
offer
cuts "the small archive" 4 small
cuts "the whole one" 3 whole
cuts "the whole one, where folders can't be exchanged" 3 whole 1
echo "small-settings: $n checks, $fails failed"; [ $fails = 0 ]
exit
}
