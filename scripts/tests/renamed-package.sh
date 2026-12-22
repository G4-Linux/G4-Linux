#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Portage, as the image has it, with forge/portage/patches/sys-apps/portage: a signed package
# offered under a newer version's name is refused; the same one under its own name installs,
# from a checked list (sync-uri = file://..., its URI line naming the web server). A throwaway
# key, repository, root and server, in private mounts: nothing outside its folder is touched.
#   bin/forge run scripts/tests/renamed-package.sh
set -u
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
I="${G4_IMAGE:-$WORK/image-root}"; W=$(mktemp -d /var/tmp/renamed-package.XXXX)
PORT=$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])'); server=""; fails=0
check() { if eval "$2"; then echo "PASS $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi; }
trap '[ -n "$server" ] && kill "$server" 2>/dev/null; GNUPGHOME=$W/gpg gpgconf --kill all 2>/dev/null; chmod -R u+rwx "$W"; rm -rf "$W"' EXIT
mkdir -p "$W"/{conf/etc/portage/{repos.conf,binrepos.conf},repo/profiles/p,repo/metadata,repo/app-misc/foo,root,pk,host,index,gpg,tmp,var,eu,ew,site}
chmod 700 "$W/gpg"
# The image's Portage, copied, with its paths pointed at the copy.
py=$(ls -d "$I"/usr/lib/python3.*/site-packages/portage | head -n 1); py=${py%/portage}; v=$(basename "${py%/site-packages}")
cp -a "$py"/{portage,_emerge} "$W/site/"; cp -a "$I/usr/lib/portage/$v" "$W/bin"; cp "$I/usr/lib/python-exec/$v"/{emerge,emaint} "$W/bin/"; cp -a "$I/usr/share/portage" "$W/share"
sed -i '1s|.*|#!/usr/bin/python3|' "$W"/bin/{emerge,emaint}
grep -rlI "/usr/lib/portage/$v" "$W/site" "$W/bin" | xargs sed -i "s,/usr/lib/portage/$v,$W/bin,g"
grep -rlI "^#!.*$v" "$W/bin" | xargs sed -i "1s,^#!.*,#!/usr/bin/python3,"
sed -i "s,/usr/share/portage,$W/share,g" "$W/site/portage/const.py"
cp -a "$W/site" "$W/site-as-gentoo"
P="$ROOT/forge/portage/patches/sys-apps/portage"
if grep -q "it was offered as" "$W/site/_emerge/Binpkg.py"; then
  echo "(the image's Portage has the patch already)"; (cd "$W/site-as-gentoo" && cat "$P"/*.patch | patch -R -p2 -s)
else (cd "$W/site" && cat "$P"/*.patch | patch -p2 -s) || { echo "FAIL the patch doesn't apply to this Portage"; exit 1; }; fi

export GNUPGHOME=$W/gpg
gpg --batch --quiet --passphrase '' --quick-generate-key test@example.invalid ed25519 sign never 2>/dev/null
fpr=$(gpg --with-colons --fingerprint 2>/dev/null | awk -F: '/^fpr/ { print $10; exit }'); echo "$fpr:6:" | gpg --import-ownertrust 2>/dev/null
R=$W/repo; echo t > "$R/profiles/repo_name"; echo app-misc > "$R/profiles/categories"; echo amd64 > "$R/profiles/arch.list"
printf 'masters =\nthin-manifests = true\n' > "$R/metadata/layout.conf"
printf 'ARCH="amd64"\nACCEPT_KEYWORDS="amd64"\nCHOST="x86_64-pc-linux-gnu"\nUSERLAND="GNU"\nKERNEL="linux"\nELIBC="glibc"\nIUSE_IMPLICIT=""\n' > "$R/profiles/p/make.defaults"; echo 8 > "$R/profiles/p/eapi"
for n in 1 2; do printf 'EAPI=8\nDESCRIPTION="t"\nSLOT="0"\nKEYWORDS="amd64"\nS="${WORKDIR}"\nsrc_install() { insinto /; echo "contents of version %s" > foo.txt; doins foo.txt; }\n' $n > "$R/app-misc/foo/foo-$n.ebuild"; done
printf '[DEFAULT]\nmain-repo = t\n[t]\nlocation = %s\nauto-sync = no\n' "$R" > "$W/conf/etc/portage/repos.conf/t.conf"; ln -s "$R/profiles/p" "$W/conf/etc/portage/make.profile"
printf '[DEFAULT]\nmain-repo = t\n' > "$W/share/config/repos.conf"
cat > "$W/conf/etc/portage/make.conf" <<X
PORTAGE_TMPDIR="$W/tmp"
PKGDIR="$W/pk"
DISTDIR="$W/tmp"
PORTAGE_USERNAME="root"
PORTAGE_GRPNAME="root"
BINPKG_FORMAT="gpkg"
PORTAGE_TRUST_HELPER=""
GPG_VERIFY_USER_DROP=""
GPG_VERIFY_GROUP_DROP=""
FEATURES="-sandbox -usersandbox -userpriv -userfetch -usersync -ipc-sandbox -network-sandbox -pid-sandbox -mount-sandbox -news -merge-wait"
X
export PORTAGE_CONFIGROOT=$W/conf ROOT=$W/root PORTAGE_BIN_PATH=$W/bin PORTAGE_PYTHON=/usr/bin/python3 PATH=$W/bin:$PATH
export BINPKG_GPG_SIGNING_GPG_HOME=$W/gpg BINPKG_GPG_SIGNING_KEY=$fpr BINPKG_GPG_VERIFY_GPG_HOME=$W/gpg
ns() { unshare -rm sh -c "mount -t overlay o -o lowerdir=/etc,upperdir=$W/eu,workdir=$W/ew /etc && mkdir -p /etc/portage && mount --bind $W/conf/etc/portage /etc/portage && exec \"\$@\"" sh "$@"; }
cd "$W"
FEATURES="binpkg-signing buildpkg" PYTHONPATH=$W/site ns python3 "$W/bin/emerge" --buildpkgonly --color=n =app-misc/foo-1 > build.log 2>&1 || { tail -30 build.log; exit 1; }
cp "$(find pk -name '*.gpkg.tar')" host/foo-1.gpkg.tar
python3 - "http://127.0.0.1:$PORT" <<'PY'
import re, sys
head, body = open("pk/Packages").read().split("\n\n", 1)
head += "\nURI: " + sys.argv[1]
body = re.sub(r"^PATH: .*", "PATH: foo-1.gpkg.tar", body, flags=re.M)
open("index/as-made", "w").write(head + "\n\n" + body)
open("index/renamed", "w").write(head + "\n\n" + re.sub(r"^CPV: .*", "CPV: app-misc/foo-2", body, flags=re.M))
PY
python3 -c 'import http.server as h, os, socketserver as s, sys
s.TCPServer.allow_reuse_address = True
os.chdir(sys.argv[2]); s.ThreadingTCPServer(("127.0.0.1", int(sys.argv[1])), h.SimpleHTTPRequestHandler).serve_forever()' "$PORT" "$W/host" >/dev/null 2>&1 & server=$!
for _ in $(seq 100); do curl -s -o /dev/null "http://127.0.0.1:$PORT/" && break; sleep 0.3; done
printf '[h]\nsync-uri = file://%s/checked\nverify-signature = true\nlocation = %s/cache\n' "$W" "$W" > conf/etc/portage/binrepos.conf/h.conf
try() {   # try SITE INDEX ATOM: install ATOM on an empty root
  rm -rf pk/* cache root checked eu ew; mkdir -p root checked eu ew; cp "index/$2" checked/Packages
  FEATURES="binpkg-request-signature" PYTHONPATH=$W/$1 ns python3 "$W/bin/emerge" --getbinpkgonly --color=n --ask=n "$3" > inst.log 2>&1
}
try site as-made =app-misc/foo-1; rc=$?
check "a package under its own name installs, by a checked list on the disk" '[ $rc = 0 ] && grep -q "version 1" root/foo.txt && [ -d root/var/db/pkg/app-misc/foo-1 ]'
[ $rc = 0 ] || tail -20 inst.log
try site renamed =app-misc/foo-2; rc=$?
check "version 1 offered as version 2 is refused, and nothing is installed" '[ $rc != 0 ] && [ ! -e root/foo.txt ] && [ ! -d root/var/db/pkg/app-misc/foo-2 ]'
check "...saying why" 'grep -q "offered as app-misc/foo-2, but its own PF is foo-1" inst.log'
try site-as-gentoo renamed =app-misc/foo-2; rc=$?
check "(without the patch it does install: the test sees the fault)" '[ $rc = 0 ] && [ -d root/var/db/pkg/app-misc/foo-2 ] && grep -q "version 1" root/foo.txt'
echo "renamed-package: $fails failed"; [ $fails = 0 ]
