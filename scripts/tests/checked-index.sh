#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The list of packages (Portage's index), checked against the signed update.json before it is
# used: g4-index, g4-update --index and g4, with a stand-in for GitHub's releases and a test
# key, in private mounts (nothing of this machine's is touched).
#   bin/forge run scripts/tests/checked-index.sh
set -u
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
W=$(mktemp -d /var/tmp/checked-index.XXXX); PORT=$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])'); fails=0; server=""
check() { if eval "$2"; then echo "PASS $1"; else echo "FAIL $1"; printf "%s\n" "${out:-}" | sed "s/^/     /" | tail -n 8; fails=$((fails + 1)); fi; }
trap '[ -n "$server" ] && kill "$server" 2>/dev/null; GNUPGHOME=$W/gpg gpgconf --kill all 2>/dev/null; chmod -R u+rwx "$W"; rm -rf "$W"' EXIT
S=$W/srv/releases; U=http://127.0.0.1:$PORT/releases
mkdir -p "$S"/{latest/download,download/packages-2027.1,download/v2027.1} "$W"/{gpg,etc/portage/binrepos.conf,etc/g4linux,usr/libexec/g4linux,usr/bin,keys,cache,lib,home}
chmod 700 "$W/gpg"; export GNUPGHOME=$W/gpg
gpg --batch --quiet --passphrase '' --quick-generate-key test@example.invalid ed25519 sign never 2>/dev/null
gpg --batch --export > "$W/keys/g4linux-release.gpg"
printf 'ARCH: ppc\nURI: %s/download\n\nCPV: app-misc/hello-1\nPATH: packages-2027.1/hello.gpkg.tar\n\n' "$U" > "$S/download/packages-2027.1/Packages"
publish() {   # publish FILE [SUM-OF]: an update.json, signed, with the sum of that index
  echo "${MADE:-2000}" > "$1.made"
  python3 - "$1" "$U" ${2:+"$2"} <<'PY'
import hashlib, json, sys
out, u = sys.argv[1:3]
at = u + "/download/packages-2027.1"
d = {"version": "2027.1", "revision": 0, "binhost": at, "repos": u + "/none", "notes": "", "format": 2, "releases": []}
d["made"] = int(open(sys.argv[1] + ".made").read())
if len(sys.argv) > 3:
    d["indexes"] = {at: hashlib.sha512(open(sys.argv[3], "rb").read()).hexdigest()}
json.dump(d, open(out, "w"))
PY
  gpg --batch --yes --quiet --detach-sign --output "$1.sig" "$1"
}
cp "$ROOT"/installer/{g4-index,g4-update-pick,g4-update-needs} "$W/usr/libexec/g4linux/"; cp "$ROOT"/installer/{g4,g4-update} "$W/usr/bin/"
echo 'VERSION_ID="2027.1"' > "$W/etc/os-release"; echo "BASE=$U" > "$W/etc/g4linux/update.conf"
# (The VM may have no gpgv: gpg with that keyring alone, asked in the same words.)
command -v gpgv >/dev/null || { printf '#!/bin/bash\nexec gpg --batch --no-default-keyring --keyring "$2" --verify "$3" "$4"\n' > "$W/usr/bin/gpgv"; chmod +x "$W/usr/bin/gpgv"; }
conf=$W/etc/portage/binrepos.conf/g4linux.conf
disc() { printf '[g4linux]\npriority = 10\nsync-uri = %s/download/packages-2027.1\nverify-signature = true\n' "$U" > "$conf"; rm -rf "$W"/lib/* "$W"/cache/* "$W"/home/.cache; }
# A Mac of its own: /etc's G4 Linux files, /usr/share, libexec, /var/lib and /var/cache.
cat > "$W/mac" <<X
set -e
mount -t tmpfs t /mnt; mkdir -p /mnt/{eu,ew,uu,uw}
mount -t overlay o -o lowerdir=/etc,upperdir=/mnt/eu,workdir=/mnt/ew /etc
mkdir -p /mnt/usr/{share/g4linux/keys,libexec/g4linux}
mount -t overlay o -o lowerdir=/mnt/usr:/usr,upperdir=/mnt/uu,workdir=/mnt/uw /usr
rm -f /etc/os-release; cp $W/etc/os-release /etc/os-release; mkdir -p /etc/portage /etc/g4linux
mount --bind $W/etc/portage /etc/portage; mount --bind $W/etc/g4linux /etc/g4linux
mount --bind $W/keys /usr/share/g4linux/keys; mount --bind $W/usr/libexec/g4linux /usr/libexec/g4linux
mount --bind $W/lib /var/lib; mount --bind $W/cache /var/cache; export PATH=$W/usr/bin:\$PATH HOME=$W/home
set +e
X
mac() { unshare -rm bash -c ". $W/mac; $*"; }
person() { unshare -rm bash -c ". $W/mac; exec unshare -U --map-user=1000 bash -c '$*'"; }
python3 -c 'import http.server as h, os, socketserver as s, sys
s.TCPServer.allow_reuse_address = True
os.chdir(sys.argv[2]); s.ThreadingTCPServer(("127.0.0.1", int(sys.argv[1])), h.SimpleHTTPRequestHandler).serve_forever()' "$PORT" "$W/srv" >/dev/null 2>&1 & server=$!
for _ in $(seq 100); do curl -s -o /dev/null "http://127.0.0.1:$PORT/" && break; sleep 0.3; done
P=$S/download/packages-2027.1/Packages; J=$S/latest/download/update.json; kept=/var/lib/g4linux/packages/packages-2027.1

publish "$J" "$P"; disc
out=$(mac g4-update --index 2>&1)
check "as root: the list is checked and kept" '[ "$out" = "$kept/Packages" ] && cmp -s "$P" "$W/lib/g4linux/packages/packages-2027.1/Packages"'
check "...and Portage reads that copy, signatures still needed" 'grep -qx "sync-uri = file://$kept" "$conf" && grep -qx "verify-signature = true" "$conf"'
out=$(mac g4 search hello 2>&1); check "g4 finds a program in it" '[[ "$out" == *app-misc/hello* ]]'

disc; cp "$P" "$W/good"; sed -i 's/hello-1/hello-2/' "$P"; before=$(cat "$conf")
out=$(mac g4-update --index 2>&1); rc=$?
check "a list changed on its way is refused" '[ $rc != 0 ] && [[ "$out" == *"isn'"'"'t the one"* ]]'
check "...and nothing changed" '[ "$(cat "$conf")" = "$before" ] && [ -z "$(find "$W/lib" -name "*Packages*")" ]'
out=$(mac g4 install hello 2>&1); rc=$?; check "...and g4 installs nothing by it" '[ $rc != 0 ] && [[ "$out" != *Installing* ]]'
out=$(person g4 search hello 2>&1); rc=$?; check "...nor lists it for an ordinary user" '[[ "$out" == *"the one this release"* && "$out" != *app-misc/hello* ]] && [ ! -e "$W/home/.cache/g4linux/Packages" ]'
cp "$W/good" "$P"

out=$(person g4 search hello 2>&1)
check "an ordinary user, before any update: their own checked copy" '[[ "$out" == *app-misc/hello* ]] && cmp -s "$P" "$W/home/.cache/g4linux/Packages"'
publish "$J"; disc
out=$(mac g4-update --index 2>&1); rc=$?
check "a release that doesn't give its list's sum isn't used" '[ $rc != 0 ] && [[ "$out" == *"doesn'"'"'t say"* ]]'
publish "$S/download/v2027.1/update.json" "$P"
out=$(mac g4-update --index 2>&1)
check "a release not offered yet (held): by its own signed update.json" '[ "$out" = "$kept/Packages" ]'
disc; echo '{}' >> "$S/download/v2027.1/update.json"
out=$(mac g4-update --index 2>&1); rc=$?; check "...which must be signed too" '[ $rc != 0 ]'
{ printf 'ARCH: ppc\nURI: %s/download\nUSE: ' "$U"; head -c 200000 /dev/zero | tr '\0' x; printf '\n\n'; tail -n +4 "$W/good"; } > "$P"; publish "$J" "$P"; disc
out=$(mac g4-update --index 2>&1); rc=$?; check "a list with much after its address is taken" '[ $rc = 0 ]'; disc
grep -v '^URI' "$W/good" > "$P"; publish "$J" "$P"
out=$(mac g4-update --index 2>&1); rc=$?; check "a list that doesn't say where the packages are is refused" '[ $rc != 0 ]'

printf '%s\n' "$(cat "$W/good")" "" > "$P"; publish "$J" "$P"; disc
mac g4-update --index >/dev/null 2>&1; MADE=1000 publish "$J" "$P"
out=$(mac g4-update --check 2>&1); rc=$?
check "an older update.json than this Mac has seen is refused, though signed" '[ $rc = 5 ] && [[ "$out" == *"older than one"* ]]'
out=$(person g4-update --check 2>&1); rc=$?; check "...for an ordinary user's look too" '[ $rc = 5 ]'
MADE=3000 publish "$J" "$P"; out=$(mac g4-update --check 2>&1); rc=$?
check "a newer one is taken" '[ $rc = 1 ] && [[ "$out" == *"up to date"* ]]'

# How much an update is, before it begins (g4-update --needs; which packages: update-size.sh). A Mac with hello-1 of three.
export G4_ROOT=$W/root; mkdir -p "$W/root/var/db/pkg/app-misc/"{hello-1,same-1}; echo 5 | tee "$W"/root/var/db/pkg/app-misc/{hello-1,same-1}/BUILD_TIME > /dev/null
{ printf 'ARCH: ppc\nURI: %s/download\n\n' "$U"; for p in "hello-2 1900000" "same-1 4000000" "other-1 8000000"; do
  printf 'CPV: app-misc/%s\nBUILD_TIME: 5\nSIZE: %s\nPATH: packages-2027.1/%s.gpkg.tar\n\n' "${p% *}" "${p#* }" "${p% *}"; done; } > "$P"
offered() { # [SIZE]: an update of 27.1, whose package settings are that large
  publish "$J" "$P"; python3 - "$J" "${1:-0}" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
d["releases"] = [{k: d[k] for k in ("version", "binhost", "repos", "notes")} | {"revision": 1, "from": "2027", "size": {"repos": int(sys.argv[2])}}]
json.dump(d, open(sys.argv[1], "w"))
PY
  gpg --batch --yes --quiet --detach-sign --output "$J.sig" "$J"; }
MADE=4000 offered 500000; disc
out=$(person g4-update --needs 2>/dev/null); rc=$?
check "an ordinary user is told how much an update is, its settings too" '[ $rc = 0 ] && [ "$out" = "programs=1
bytes=2400000" ]'
check "...from a list of their own" 'cmp -s "$P" "$W/home/.cache/g4linux/update/Packages" && [ -z "$(find "$W/lib" -name "*Packages*")" ]'
out=$(mac "mount -t tmpfs t /run; mount -t tmpfs t /var/log; g4-update <<< n" 2>&1); check "a terminal says it before it asks" '[[ "$out" == *"1 program, 2 MB to download."*"Not updating."* ]]'
MADE=4000 offered; out=$(person g4-update --needs 2>/dev/null)
check "the settings' size isn't known: no size that's too small" '[ "$out" = "programs=1" ]'
sed -i 's/1900000/1900001/' "$P"; rm -rf "$W/home/.cache"; out=$(person g4-update --needs 2>/dev/null); rc=$?
check "a list changed on its way: nothing is said by it" '[ $rc != 0 ] && [ -z "$out" ]'
MADE=5000 publish "$J" "$P"; out=$(person g4-update --needs 2>/dev/null); rc=$?
check "up to date: nothing either" '[ $rc = 1 ] && [ -z "$out" ]'
echo "checked-index: $fails failed"; [ $fails = 0 ]
