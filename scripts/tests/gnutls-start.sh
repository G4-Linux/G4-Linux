#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# GnuTLS asks a program whether it may start by itself, and GLib's encryption module says no (GNUTLS_SKIP_GLOBAL_INIT). That
# only works while GnuTLS looks the function up by name, also when it's bound to its own functions otherwise
# (forge/portage/env/gnutls-replaceable.conf). A program that opens GLib's encryption, in the build root under emulation, with the
# linker telling whose function GnuTLS gets. In the forge VM, a few seconds:
#   scripts/tests/gnutls-start.sh [FOLDER]      (FOLDER: libraries to take instead of the build root's, to try them before)
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
T=$(mktemp -d "$WORK/gnutls-start.XXXXXX"); trap 'sudo rm -rf "${T:?}"' EXIT; mkdir "$T/x" "$T/t" "$T/t/lib"; chmod 777 "$T/t"
[ $# = 0 ] || cp -L "$1"/*.so* "$T/t/lib/" || exit 2
cat > "$T/t/open.py" <<'P'
import gi
from gi.repository import Gio
backend = Gio.TlsBackend.get_default()
print(type(backend).__name__, backend.supports_tls(), len(backend.get_default_database().lookup_certificates_issued_by(b"nobody", None, 0, None)))
P
sudo unshare -m --propagation private bash -c 'mount --rbind "$2" "$1/x" && mount -o remount,bind,ro "$1/x" && mount --bind "$1/t" "$1/x/mnt" && exec chroot "$1/x" /usr/bin/env -i PATH=/usr/bin:/bin QEMU_CPU=7447a GIO_USE_VFS=local LD_LIBRARY_PATH=/mnt/lib LD_DEBUG=bindings LD_DEBUG_OUTPUT=/mnt/ld nice -n 19 python3 /mnt/open.py' bash "$T" "$BR" > "$T/out" 2>&1
cat "$T/out"; grep -q 'Gnutls True 0' "$T/out" || { echo "FAILED: GLib's encryption doesn't open"; exit 1; }
said=$(cat "$T"/t/ld* | grep 'binding file [^ ]*libgnutls\.so.*_gnutls_global_init_skip' | sed 's/.*binding file/GnuTLS:/'); echo "${said:-GnuTLS asks nobody}"
grep -q ' to [^ ]*libgiognutls\.so ' <<<"$said" || { echo "FAILED: GnuTLS doesn't get GLib's answer, and starts by itself"; exit 1; }
[ $# = 0 ] || grep -q 'calling init: /mnt/lib/\|binding file /mnt/lib/libgnutls' <(cat "$T"/t/ld*) || { echo "FAILED: the library in $1 wasn't used"; exit 1; }
echo "== passed"
