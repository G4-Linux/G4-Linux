#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# An update brings the new order of ciphers (/etc/gnutls/config, /etc/ssl/openssl.cnf) to a Mac whose owner hasn't
# touched those files; where they have, theirs stay as they are, and no ._cfg copy is left to be asked about.
# Real packages, installed as Software Update does (emerge, then g4-setup --update), on views of the disc's system:
# the newest branding and OpenSSL packages there are, with this tree's settings put in. Inside the forge VM:
#   scripts/tests/tls-settings-update.sh [IMAGE_ROOT]      (default: $WORK/image-root, whose files stay as they are)
# A disc being built meanwhile would spoil the test: it says so then.
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
IMG="${1:-$WORK/image-root}"; T=$(mktemp -d "$WORK/tls-settings-update.XXXXXX"); fail=0
trap 'sudo rm -rf "${T:?}"' EXIT
packages() { find "$IMG/var/db/pkg" -mindepth 2 -maxdepth 2 -printf '%p %T@\n' | sort | md5sum; }; base=$(packages)
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
mkdir "$T/x" "$T/pkg" "$T/from"
plain() { sed '/^ssl_conf = g4linux_ssl$/d; /^# G4 Linux: programs that/,/^CipherString = /d' "$1" | cat -s; }      # OpenSSL's own settings file
mkdir "$T/from/apps"; plain "$IMG/etc/ssl/openssl.cnf" > "$T/from/apps/openssl.cnf"
patch -s -p1 -d "$T/from" < "$(ls "$ROOT"/forge/portage/patches/dev-libs/openssl/*chacha*.patch)" || { echo "   FAILED: the patch doesn't fit"; exit 1; }
cp "$ROOT/branding/system/gnutls.config" "$ROOT/branding/system/g4-setup" "$T/from/"
for p in dev-libs/openssl g4linux/branding; do cp "$(ls -t "$WORK/binpkgs/$p"/*.gpkg.tar "$BR/var/cache/binpkgs/$p"/*.gpkg.tar 2>/dev/null | head -1)" "$T/from/" || { echo "no package of $p here"; exit 2; }; done
cat > "$T/from/make.py" <<'P'
# Each package again, with the new files in the place of the old.
import glob, os, shutil, portage
from portage import gpkg
for f in glob.glob("/t/from/*.gpkg.tar"):
    n = os.path.basename(f); d = "/t/x/" + n; g = gpkg.gpkg(portage.settings, None, f); m = g.unpack_metadata(); g.decompress(d)
    new = {"/etc/gnutls/config": "gnutls.config", "/usr/libexec/g4linux/g4-setup": "g4-setup"} if n.startswith("branding") else {"/etc/ssl/openssl.cnf": "apps/openssl.cnf", "/etc/ssl/openssl.cnf.dist": "apps/openssl.cnf"}
    for a, b in new.items(): shutil.copyfile("/t/from/" + b, (d if os.path.isdir(d + "/etc") else d + "/image") + a)
    for a in ("man", "doc"): shutil.rmtree((d if os.path.isdir(d + "/etc") else d + "/image") + "/usr/share/" + a, ignore_errors=True)      # thousands of files, slow and of no use here
    c = "g4linux/branding" if n.startswith("branding") else "dev-libs/openssl"; o = "/t/pkg/" + c; os.makedirs(o, exist_ok=True)
    gpkg.gpkg(portage.settings, n[:-len("-1.gpkg.tar")], o + "/" + n).compress(d if os.path.isdir(d + "/etc") else d + "/image", m)
P
view() {   # view NAME COMMAND...: in the image as NAME has it
	local n="$1"; shift; mkdir -p "$T/$n.up" "$T/$n.wk" "$T/$n"
	sudo unshare -m --propagation private bash -c 'T=$1 I=$2 n=$3; shift 3; mount -t overlay overlay -o "lowerdir=$I,upperdir=$T/$n.up,workdir=$T/$n.wk" "$T/$n" || exit 99
		mount -t proc proc "$T/$n/proc"; mount --rbind /dev "$T/$n/dev"; mkdir -p "$T/$n/t"; mount --bind "$T" "$T/$n/t"
		exec chroot "$T/$n" /usr/bin/env -i HOME=/root QEMU_CPU=7447a PATH=/usr/bin:/bin:/usr/sbin:/sbin PKGDIR=/t/pkg nice -n 19 bash -c "$*"' bash "$T" "$IMG" "$n" "$@"
}
log="$T/log"
view made 'python3 /t/from/make.py && emaint binhost --fix' >> "$log" 2>&1 || { echo "   FAILED: the packages weren't made"; tail -5 "$log"; exit 1; }
sudo rm -rf "$T/x" "$T/made.up"
update() { view "$1" 'FEATURES="-binpkg-request-signature" emerge --usepkgonly --oneshot --nodeps --ask=n --quiet --color=n dev-libs/openssl g4linux/branding && /usr/libexec/g4linux/g4-setup --update' >> "$log" 2>&1; echo $?; }
sums() { view "$1" 'cat /etc/gnutls/config /etc/ssl/openssl.cnf | md5sum' 2>/dev/null; }
asked() { view "$1" 'ls -A /etc/gnutls /etc/ssl | grep -c "^\._cfg"' 2>/dev/null; }
first() { view "$1" 'openssl ciphers | cut -d: -f1; grep -c "^ssl_conf = g4linux_ssl" /etc/ssl/openssl.cnf; grep -c "NORMAL:-CIPHER-ALL:+CHACHA20-POLY1305:" /etc/gnutls/config' 2>/dev/null | xargs; }

view nobody 'test -x /usr/bin/emerge' || exit 1
ok "nobody has changed them: the update ends well" "$(update nobody)" 0
ok "  the new order is there" "$(first nobody)" "TLS_CHACHA20_POLY1305_SHA256 1 1"
ok "  nothing is left to be asked about" "$(asked nobody)" 0
ok "  the package's record is that of the files" "$(view nobody 'for f in /etc/gnutls/config /etc/ssl/openssl.cnf; do grep -hc "^obj $f $(md5sum < $f | cut -d" " -f1) " /var/db/pkg/dev-libs/openssl-*/CONTENTS /var/db/pkg/g4linux/branding-*/CONTENTS; done | grep -c 1' 2>/dev/null)" 2
sudo rm -rf "$T/nobody.up"

view owner 'echo "# the owner'"'"'s own line" >> /etc/gnutls/config; sed -i "s/^default_days.*/default_days = 30/" /etc/ssl/openssl.cnf'; before=$(sums owner)
ok "the owner has changed them: the update ends well" "$(update owner)" 0
ok "  theirs are as they were" "$(sums owner)" "$before"
ok "  nothing is left to be asked about" "$(asked owner)" 0
ok "  OpenSSL still reads its file" "$(view owner 'openssl version > /dev/null && openssl req -help 2>&1 | grep -c "^ -days"' 2>/dev/null)" 1
sudo rm -rf "$T/owner.up"
[ "$base" = "$(packages)" ] || { echo "   SPOILED: $IMG was changed by something else meanwhile: once more, please"; fail=1; }
[ $fail = 0 ] && echo "all right" || { cp "$log" "$WORK/tls-settings-update.log"; echo "(the log: $WORK/tls-settings-update.log)"; }; exit $fail
