#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# glib-networking's patches (forge/portage/patches/net-libs/glib-networking): a program's first encrypted connection reads the
# system's certificates once instead of twice, and a certificate added or taken away counts exactly as without them (certificate-missing.sh
# is about the second patch; its list is there for these tests too). Built with and without them from the package's own source for the G4, and run under emulation on the build root's libraries: upstream's
# own tests, then a server and a client with a test authority in the list, or not, or changed meanwhile. In the forge VM, two minutes:
#   scripts/tests/certificates-once.sh
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
T=$(mktemp -d "$WORK/certificates-once.XXXXXX"); trap 'sudo rm -rf "${T:?}"' EXIT; fail=0; bad() { echo "FAILED: $*"; fail=1; }
src=$(ls "$BR"/var/cache/distfiles/glib-networking-[0-9]*.tar.* | sort -V | tail -1); [ -f "$src" ] || { echo "no source of glib-networking in the build root" >&2; exit 2; }
for l in plain once; do mkdir -p "$T/$l" && tar -xf "$src" --strip-components=1 -C "$T/$l"; done; cp "$ROOT/scripts/tests/tls/trust.c" "$T/"; mkdir "$T"/{up,wk,x,up2,wk2,x2,keys,home}
for l in plain once; do for p in "$ROOT"/overlay/net-libs/glib-networking/files/*.patch; do patch -s -p1 -d "$T/$l" < "$p" || { bad "$(basename "$p") doesn't fit $(basename "$src")"; exit 1; }; done; done
for p in "$ROOT"/forge/portage/patches/net-libs/glib-networking/*.patch; do patch -s -p1 -d "$T/once" < "$p" || { bad "$(basename "$p") doesn't fit $(basename "$src")"; exit 1; }; done
( cd "$T/keys"; for a in ca other; do openssl req -x509 -newkey rsa:2048 -nodes -keyout $a.key -out $a.pem -days 3650 -subj "/CN=Test authority $a"; done; openssl req -newkey rsa:2048 -nodes -keyout s.key -out s.csr -subj "/CN=server.example.com"
  printf 'subjectAltName=DNS:server.example.com\nbasicConstraints=CA:FALSE\nextendedKeyUsage=serverAuth\n' > s.ext; openssl x509 -req -in s.csr -CA ca.pem -CAkey ca.key -CAcreateserial -days 3000 -extfile s.ext -out s.pem ) > "$T/keys.log" 2>&1 || { cat "$T/keys.log"; exit 2; }
cat "$T/keys/s.pem" "$T/keys/s.key" > "$T/keys/server-and-key.pem"; cp "$BR/etc/ssl/certs/ca-certificates.crt" "$T/keys/base.pem"
f="'--sysroot=/mnt/br','-O2','-mcpu=7450','-maltivec','-mabi=altivec','-D_TIME_BITS=64','-D_FILE_OFFSET_BITS=64'"
cat > "$T/cross" <<C
[binaries]
c = '$TARGET-gcc'
ar = '$TARGET-ar'
strip = '$TARGET-strip'
pkg-config = '/usr/bin/pkg-config'
[properties]
needs_exe_wrapper = true
sys_root = '/mnt/br'
pkg_config_libdir = '/mnt/br/usr/lib/pkgconfig:/mnt/br/usr/share/pkgconfig'
[built-in options]
c_args = [$f]
c_link_args = ['--sysroot=/mnt/br','-Wl,-O1','-Wl,--as-needed']
[host_machine]
system = 'linux'
cpu_family = 'ppc'
cpu = 'ppc'
endian = 'big'
C
cat > "$T/build.sh" <<'B'
cd /mnt/t; for l in plain once; do meson setup --cross-file cross -Dbuildtype=plain -Dgnutls=enabled -Dopenssl=disabled -Dlibproxy=disabled -Dgnome_proxy=disabled -Denvironment_proxy=disabled -Dinstalled_tests=false -Ddebug_logs=false b.$l $l && ninja -j 2 -C b.$l || exit 1; done
export PKG_CONFIG_LIBDIR=/mnt/br/usr/lib/pkgconfig:/mnt/br/usr/share/pkgconfig PKG_CONFIG_SYSROOT_DIR=/mnt/br
$TARGET-gcc --sysroot=/mnt/br -O2 -mcpu=7450 -D_TIME_BITS=64 -D_FILE_OFFSET_BITS=64 -Wall -Wno-misleading-indentation -o trust trust.c $(pkg-config --cflags --libs gio-2.0 gio-unix-2.0) -ldl
B
sudo unshare -m --propagation private bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up,workdir=$T/wk" "$T/x" && mkdir -p "$T/x/mnt/t" "$T/x/mnt/br" && mount --bind "$T" "$T/x/mnt/t" && mount -o bind,ro "$3" "$T/x/mnt/br" &&
	mount --rbind /dev "$T/x/dev" && mount -t proc proc "$T/x/proc" && exec chroot "$T/x" /usr/bin/env -i HOME=/root PATH=/usr/bin:/bin TARGET="$4" nice -n 19 bash /mnt/t/build.sh' bash "$T" "$XR" "$BR" "$TARGET" > "$T/build.log" 2>&1 || { tail -20 "$T/build.log"; bad "it doesn't build"; exit 1; }
grep 'gtlsdatabase-gnutls.*warning' "$T/build.log" && bad "warnings"
# g4 COMMAND: in a view of the G4's system of its own, whose list of certificates may be changed
g4() { sudo unshare -m --propagation private bash -c 'T=$1; shift; mount -t overlay overlay -o "lowerdir=$1,upperdir=$T/up2,workdir=$T/wk2" "$T/x2" && shift && mkdir -p "$T/x2/mnt/t" && mount --bind "$T" "$T/x2/mnt/t" && mount --rbind /dev "$T/x2/dev" && mount -t proc proc "$T/x2/proc" &&
	exec chroot "$T/x2" /usr/bin/env -i HOME=/mnt/t/home PATH=/usr/bin:/bin QEMU_CPU=7447a GIO_USE_VFS=local MALLOC_CHECK_=3 MALLOC_PERTURB_=165 nice -n 19 bash -c "$1"' bash "$T" "$BR" "$1"; }
python3 -I "$ROOT/certificates/between.py" resource "$T/list" > /dev/null && glib-compile-resources --sourcedir="$T/list" --target="$T/between.gresource" "$T/list/between.gresource.xml" || bad "the list of certificates isn't made"
for l in plain once; do
	[ $l = plain ] || g4 "mkdir -p /usr/share/g4linux/certificates && cp /mnt/t/between.gresource /usr/share/g4linux/certificates/" || bad "no list"
	for t in certificate file-database connection; do g4 "cd /mnt/t/b.$l/tls/tests; GIO_MODULE_DIR=/mnt/t/b.$l/tls/gnutls G_TEST_SRCDIR=/mnt/t/$l/tls/tests G_TEST_BUILDDIR=\$PWD ./$t-gnutls --tap" > "$T/$l.$t" 2>&1 || bad "$l: upstream's $t tests end with $?"; done
	n=$(cat "$T/$l".{certificate,file-database,connection} | grep -c '^ok'); echo "$l: $n of upstream's tests pass"; [ "$n" -ge 80 ] && ! grep -h '^not ok' "$T/$l".* || bad "$l: upstream's tests"
	g4 "for s in now-with now-without opened-add opened-remove opened-add-inplace opened-remove-inplace later-add later-remove later-remove-inplace databases threads; do GIO_MODULE_DIR=/mnt/t/b.$l/tls/gnutls /mnt/t/trust /etc/ssl/certs/ca-certificates.crt /mnt/t/keys \$s 2>/dev/null || echo \"\$s: ended with \$?\"; done" > "$T/$l.txt" 2>&1
done
cat "$T/once.txt"; cmp -s "$T/plain.txt" "$T/once.txt" || { bad "changes of the certificates count differently:"; diff "$T/plain.txt" "$T/once.txt"; }
want() { grep -q "^$1 *$2" "$T/once.txt" || bad "$1 should give: $2"; }
want now-with 'first connection 1, database 1'; want now-without 'first connection 0, database 0'; want opened-add 'first connection 1'; want opened-remove 'first connection 0'; want opened-add-inplace 'first connection 1'; want opened-remove-inplace 'first connection 0'
want databases '60 opened and closed, 0 wrong, memory stays'; want threads '.* 0 wrong'
reads() { g4 "GIO_MODULE_DIR=/mnt/t/b.$1/tls/gnutls /mnt/t/trust /etc/ssl/certs/ca-certificates.crt /mnt/t/keys reads" 2>&1; }
before=$(reads plain) after=$(reads once); echo "for two connections the list is read $after time(s), $before without the patch"; [ "$before/$after" = 2/1 ] || bad "it isn't read once"
[ $fail = 0 ] && echo "== passed"; exit $fail
