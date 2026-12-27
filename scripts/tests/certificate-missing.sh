#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Websites that leave out the certificate between their own and a root (certificates/, and glib-networking's second patch): they open, and
# nothing else does that didn't before. A test authority of the owner's, others below it, and a server for each fault a chain can have, once with
# everything sent and once with a gap: both must get the same answer. glib-networking is built with our patches for the G4 and runs under
# emulation. In the forge VM, some minutes:
#   scripts/tests/certificate-missing.sh                  builds glib-networking from the source in the build root
#   scripts/tests/certificate-missing.sh FOLDER           a build of it: the folder with libgiognutls.so
#   scripts/tests/certificate-missing.sh FOLDER HOST...   and these servers of the real world too, with the real list (port 443; "" builds)
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
# all of it in memory and in a view of its own, so that nothing is left when it ends
if [ "${1:-}" != --in ]; then T=$(mktemp -d "$WORK/certificate-missing.XXXXXX"); sudo -n nice -n 19 unshare --mount --pid --fork --kill-child --propagation private bash "$0" --in "$T" "$WORK" "$@"; r=$?; rmdir "$T"; exit $r; fi
T=$2 WORK=$3 BR=$3/buildroot-ppc XR=$3/crossroot-amd64 M=${4:-}; shift 3; [ $# = 0 ] || shift
mount -t tmpfs tmpfs "$T" && mount -t proc proc /proc && mkdir "$T"/{up,wk,x,up2,wk2,x2,c,m,n,lists} || exit 2; fail=0; bad() { echo "FAILED: $*"; fail=1; }
if [ -n "$M" ]; then { [ -f "$M/libgiognutls.so" ] && cp "$M"/*.so* "$T/m/"; } || exit 2; else
	src=$(ls "$BR"/var/cache/distfiles/glib-networking-[0-9]*.tar.* "$WORK"/distfiles/glib-networking-[0-9]*.tar.* 2>/dev/null | sort -V | tail -1); [ -f "$src" ] || { echo "no source of glib-networking" >&2; exit 2; }
	tar -xf "$src" --strip-components=1 -C "$T/n"; for p in "$ROOT"/overlay/net-libs/glib-networking/files/*.patch "$ROOT"/forge/portage/patches/net-libs/glib-networking/*.patch; do patch -s -p1 -d "$T/n" < "$p" || { echo "$(basename "$p") doesn't fit"; exit 1; }; done; fi
cp "$ROOT"/scripts/tests/tls/{connect,gap}.c "$T/"; f="'--sysroot=/mnt/br','-O2','-mcpu=7450','-maltivec','-mabi=altivec','-D_TIME_BITS=64','-D_FILE_OFFSET_BITS=64'"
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
cd /mnt/t; if [ -e n/meson.build ]; then meson setup --cross-file cross -Dbuildtype=plain -Dgnutls=enabled -Dopenssl=disabled -Dlibproxy=disabled -Dgnome_proxy=disabled -Denvironment_proxy=disabled -Dinstalled_tests=false -Ddebug_logs=false b n && ninja -j 2 -C b tls/gnutls/libgiognutls.so && cp b/tls/gnutls/libgiognutls.so m/ || exit 1; fi
export PKG_CONFIG_LIBDIR=/mnt/br/usr/lib/pkgconfig:/mnt/br/usr/share/pkgconfig PKG_CONFIG_SYSROOT_DIR=/mnt/br; cc="$TARGET-gcc --sysroot=/mnt/br -O2 -mcpu=7450 -mabi=altivec -D_TIME_BITS=64 -D_FILE_OFFSET_BITS=64 -Wall"
$cc -o connect connect.c $(pkg-config --cflags --libs gio-2.0) && $cc -o gap gap.c $(pkg-config --cflags --libs gio-2.0 gnutls)
B
unshare -m bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up2,workdir=$T/wk2" "$T/x2" && mkdir -p "$T/x2/mnt/t" "$T/x2/mnt/br" && mount --bind "$T" "$T/x2/mnt/t" && mount -o bind,ro "$3" "$T/x2/mnt/br" &&
	mount --rbind /dev "$T/x2/dev" && mount -t proc proc "$T/x2/proc" && exec chroot "$T/x2" /usr/bin/env -i HOME=/root PATH=/usr/bin:/bin TARGET="$4" bash /mnt/t/build.sh' bash "$T" "$XR" "$BR" "$TARGET" > "$T/build.log" 2>&1 || { tail -20 "$T/build.log"; echo "it doesn't build"; exit 2; }
grep -E '(gtlsdatabase-gnutls|connect|gap)\.c.*warning' "$T/build.log" && bad "warnings"
cd "$T/c" || exit 2
key() { openssl genpkey -algorithm EC -pkeyopt "ec_paramgen_curve:$2" -out "$1.key"; }
root() { openssl req -x509 -newkey rsa:2048 -nodes -keyout $1-ca.key -out $1-ca.pem -days 3650 -subj "/O=G4 test/CN=$2" -addext keyUsage=critical,keyCertSign,cRLSign; }
sign() { openssl x509 -req -CA $1-ca.pem -CAkey $1-ca.key -CAcreateserial -${HASH:-sha256} -extfile e "${@:2}"; }
past=(-not_before 20250101000000Z -not_after 20250401000000Z)
# between NAME AUTHORITY "more lines" [openssl's words for the days]: an authority below another one
# (KEY=NAME: with that one's key; CN=TEXT: with that name; HASH=sha1: signed so)
between() { if [ -n "${KEY:-}" ]; then cp $KEY-ca.key $1-ca.key; else key $1-ca P-384; fi; { grep -q CA: <<< "$3" || echo basicConstraints=critical,CA:TRUE; echo keyUsage=critical,digitalSignature,keyCertSign,cRLSign; grep -q subjectKeyId <<< "$3" || echo subjectKeyIdentifier=hash; grep -q authorityKeyId <<< "$3" || echo authorityKeyIdentifier=keyid:always; printf '%b\n' "$3"; } > e
  local d=("${@:4}"); [ ${#d[@]} != 0 ] || d=(-days 2000); openssl req -new -key $1-ca.key -subj "/O=G4 test/CN=${CN:-$1}" | sign $2 "${d[@]}" -out $1-ca.pem; }
# leaf NAME AUTHORITY PURPOSE "certificates that are sent when nothing is left out" [NAME-IN-IT [openssl's words for the days]]: NAME-full, and NAME-gap with only its own
leaf() { key $1 P-256; { echo basicConstraints=CA:FALSE; echo keyUsage=critical,digitalSignature; echo subjectKeyIdentifier=hash; echo authorityKeyIdentifier=keyid:always; echo "subjectAltName=DNS:${5:-server.example.com}"; [ "$3" = none ] || echo "extendedKeyUsage=$3"; } > e
  local d=("${@:6}") c; [ ${#d[@]} != 0 ] || d=(-days 90); openssl req -new -key $1.key -subj "${SUBJECT-/CN=${5:-server.example.com}}" | sign $2 "${d[@]}" -out $1-gap.pem; cat $1-gap.pem > $1-full.pem; for c in $4; do cat $c-ca.pem >> $1-full.pem; done; cp $1.key $1-gap.key; cp $1.key $1-full.key; }
# answer NAME LEAF AUTHORITY RESPONDER-OF: NAME.der, "not withdrawn" about LEAF's certificate, which AUTHORITY issued, signed by a responder below another one (or by the authority itself: "")
answer() { local s=$3-ca; [ -z "$4" ] || { s=$4-responder; key $s P-256; printf 'basicConstraints=CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=OCSPSigning\nsubjectKeyIdentifier=hash\nauthorityKeyIdentifier=keyid:always\n' > e; openssl req -new -key $s.key -subj "/O=G4 test/CN=$4 answers" | sign $4 -days 90 -out $s.pem; }
  printf 'V\t400101000000Z\t\t%s\tunknown\t/CN=server.example.com\n' $(openssl x509 -in $2-gap.pem -noout -serial | cut -d= -f2) > index; echo unique_subject=no > index.attr
  openssl ocsp -index index -CA $3-ca.pem -issuer $3-ca.pem -cert $2-gap.pem -rsigner $s.pem -rkey $s.key -ndays 5 -respout $1.der; }
{ root root "The owner's own authority"; root foreign "Nobody's authority here"
  between web root "extendedKeyUsage=serverAuth\nbasicConstraints=critical,CA:TRUE,pathlen:0"; between any root ""; between mail root "extendedKeyUsage=clientAuth"; between deep1 root ""; between deep2 deep1 ""
  between gone root ""; between abroad foreign ""; between late root "" "${past[@]}"; between short root "basicConstraints=critical,CA:TRUE,pathlen:0"; between under short ""; between limited root "nameConstraints=critical,permitted;DNS:example.org"
  between nobody root "basicConstraints=critical,CA:FALSE"
  id=$(openssl x509 -in web-ca.pem -noout -ext subjectKeyIdentifier | tail -1 | tr -d ' '); CN=web between twin foreign "subjectKeyIdentifier=$id"
  leaf good web serverAuth web; leaf plain any none any; leaf deep deep2 serverAuth "deep2 deep1"
  leaf name web serverAuth web other.example.com; leaf past web serverAuth web "" "${past[@]}"; leaf early web serverAuth web "" -not_before 20400101000000Z -not_after 20410101000000Z
  leaf client web clientAuth web; leaf post any emailProtection any; leaf mail mail serverAuth mail; leaf twin twin serverAuth twin; leaf abroad abroad serverAuth abroad; leaf late late serverAuth late
  leaf short under serverAuth "under short"; leaf limited limited serverAuth limited; leaf nobody nobody serverAuth nobody; leaf gone gone serverAuth gone
  cat deep-gap.pem deep2-ca.pem > half-gap.pem; cp deep.key half-gap.key; cat good-gap.pem any-ca.pem mail-ca.pem > others-gap.pem; cp good.key others-gap.key; cat good-gap.pem web-ca.pem root-ca.pem > withroot-full.pem; cp good.key withroot-full.key
  cat twin-gap.pem web-ca.pem > forged-full.pem; cp twin.key forged-full.key
  # the root's other certificates, by older authorities: one with a root that isn't trusted, one that has expired, and one with another key identifier in it
  between old foreign ""; between older foreign "" "${past[@]}"; export CN="The owner's own authority" KEY=root; between cross1 old ""; between cross2 older ""; between cross3 old "subjectKeyIdentifier=00112233"; unset CN KEY
  # (and the older authority's own root certificate after it, which some servers send too)
  openssl req -new -key old-ca.key -subj "/O=G4 test/CN=old" -out r; printf 'basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\nsubjectKeyIdentifier=hash\nauthorityKeyIdentifier=keyid:always\n' > e; openssl x509 -req -in r -signkey old-ca.key -extfile e -days 2000 -out itself-ca.pem; leaf cross4 web serverAuth "web cross1 itself"
  # as many purposes as are looked through, and one more
  more=$(seq -f ,1.3.6.1.4.1.1.%g 14 | tr -d '\n'); leaf fifteen web "serverAuth$more" web; leaf sixteen web "serverAuth$more,1.3.6.1.4.1.1.15" web
  between unnamed root "authorityKeyIdentifier=none"; for n in 1 2; do leaf cross$n web serverAuth "web cross$n"; done; leaf cross3 unnamed serverAuth "unnamed cross3"
  HASH=sha1 between weak root ""; leaf weak weak serverAuth weak; SUBJECT=/ leaf bare web serverAuth web
  # two that sign each other
  root ring1 ring1; root ring2 ring2; KEY=ring2 CN=ring2 between ring3 ring1 ""; KEY=ring1 CN=ring1 between ring4 ring2 ""; leaf ring ring1 serverAuth "ring4 ring3"
  answer itself good web ""; answer own good web web; answer another good web any
} > keys.log 2>&1 || { tail -5 keys.log; exit 2; }
[ -s nobody-full.pem ] && [ -s gone-full.pem ] && [ -s ring-full.pem ] && [ -s bare-full.pem ] && [ -s cross4-full.pem ] && [ -s sixteen-full.pem ] && [ -s itself.der ] && [ -s own.der ] && [ -s another.der ] && openssl verify -CAfile root-ca.pem -untrusted web-ca.pem good-gap.pem > /dev/null && ! openssl verify -CAfile root-ca.pem -untrusted web-ca.pem twin-gap.pem > /dev/null 2>&1 || { cat keys.log; echo "the test's certificates aren't as they should be"; exit 2; }
# lists: made as the package makes the real one. "test" has all but the withdrawn authority (and, for the twin, the real one); others are damaged in some way
make_list() { python3 -I "$ROOT/certificates/between.py" resource "$T/lists/$1.d" "$2" > /dev/null && glib-compile-resources --sourcedir="$T/lists/$1.d" --target="$T/lists/$1" "$T/lists/$1.d/between.gresource.xml"; }
cat web-ca.pem any-ca.pem mail-ca.pem deep1-ca.pem deep2-ca.pem abroad-ca.pem late-ca.pem short-ca.pem under-ca.pem limited-ca.pem nobody-ca.pem old-ca.pem older-ca.pem weak-ca.pem ring3-ca.pem ring4-ca.pem > test.pem
make_list test test.pem && make_list real "$ROOT/certificates/between.pem" || { bad "the lists aren't made"; exit 1; }
size=$(stat -c %s "$T/lists/test"); : > "$T/lists/empty"; head -c $((size / 2)) "$T/lists/test" > "$T/lists/half"; head -c "$size" /dev/urandom > "$T/lists/noise"
web=$(python3 -I - "$ROOT/certificates" "$T/c/web-ca.pem" <<'P'
import sys; sys.path.insert(0, sys.argv[1]); sys.dont_write_bytecode = True; import between; print(between.all_in(sys.argv[2])[0].place())
P
); for k in junk other; do cp -r "$T/lists/test.d" "$T/lists/$k.d"; done; head -c 700 /dev/urandom > "$T/lists/junk.d/$web"; openssl x509 -in any-ca.pem -outform DER -out "$T/lists/other.d/$web"
for k in junk other; do glib-compile-resources --sourcedir="$T/lists/$k.d" --target="$T/lists/$k" "$T/lists/$k.d/between.gresource.xml"; done
faults="name past early client post mail abroad short limited nobody weak"; right="good plain deep bare fifteen"
{ for n in $right $faults late twin gone; do for k in full gap; do echo "$n-$k $n-$k tls"; echo "$n-$k-1.2 $n-$k tls1.2"; done; done; for n in half-gap others-gap withroot-full forged-full cross1-full cross2-full cross3-full cross4-full sixteen-full sixteen-gap ring-full ring-gap; do echo "$n $n tls"; done; echo; } > list
mkfifo hold; (cat list; exec cat hold) | python3 "$ROOT/scripts/tests/tls/servers.py" "$T/c" 2> servers.log & exec 7> hold
for _ in $(seq 100); do [ -e ports ] && break; sleep .2; done; [ -e ports ] || { cat servers.log; exit 2; }
# servers that staple an answer: Python can't
for a in itself own another; do for k in full gap; do s=(); [ $k = gap ] || s=(-cert_chain web-ca.pem); openssl s_server -accept 127.0.0.1:0 -cert good-gap.pem -key good.key "${s[@]}" -status_file $a.der -www > staple-$a-$k.log 2>&1 &
  for _ in $(seq 50); do p=$(sed -n 's/^ACCEPT .*:\([0-9]*\)$/\1/p' staple-$a-$k.log); [ -n "$p" ] && break; sleep .2; done; [ -n "$p" ] || { cat staple-$a-$k.log; exit 2; }; echo "staple-$a-$k $p" >> ports; done; done
port() { awk -v n="$1" '$1 == n { print $2 }' ports; }
L=/usr/share/g4linux/certificates; echo './connect 127.0.0.1 $3 server.example.com 2>&1 | sed "s/^/$1:$2 /"' > "$T/ask.sh"
{ echo "cd /mnt/t; export HOME=/mnt/t GIO_MODULE_DIR=/mnt/t/m; mkdir -p $L; cat c/root-ca.pem >> /etc/ssl/certs/ca-certificates.crt; use() { rm -f $L/between.gresource; [ \$1 = none ] || cp lists/\$1 $L/between.gresource; }"
for l in none test; do echo "use $l; xargs -P 6 -n 2 bash ask.sh $l < c/ports"; done
for n in good-full withroot-full cross1-full cross4-full staple-itself-full staple-another-full good-gap; do echo "./connect -m between.gresource 127.0.0.1 $(port $n) server.example.com | tail -1 | sed 's/^/opened:$n /'"; done
echo "./connect -n 6 127.0.0.1 $(port good-gap) server.example.com | sed 's/^/again /'; for k in full gap; do ./connect -a /mnt/t/c/root-ca.pem 127.0.0.1 \$(awk -v n=good-\$k '\$1 == n { print \$2 }' c/ports) server.example.com | sed \"s/^/own-file-\$k /\"; done"
for n in good-gap name-gap gone-gap; do echo "./gap ask c/$n.pem server.example.com 2>&1 | sed 's/^/database:$n /'"; done
for l in empty half noise junk other; do echo "use $l; ./connect 127.0.0.1 $(port good-gap) server.example.com 2>&1 | sed 's/^/$l /'"; done
echo "use real; ./gap list /mnt/t/between.pem $L/between.gresource | sed 's/^/real-list /'; ./connect 127.0.0.1 $(port good-gap) server.example.com | sed 's/^/not-in-the-real-list /'"
for h in "$@"; do echo "for l in none real; do use \$l; ./connect -m between.gresource $h 443 $h 2>&1 | tr '\n' ' ' | sed \"s/^/\$l:$h /; s/\$/\n/\"; done"; done; } > "$T/in.sh"; cp "$ROOT/certificates/between.pem" "$T/"
bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up,workdir=$T/wk" "$T/x" && mkdir -p "$T/x/mnt/t" && mount --bind "$T" "$T/x/mnt/t" && mount --rbind /dev "$T/x/dev" && mount -t proc proc "$T/x/proc" &&
	{ rm -f "$T/x/etc/resolv.conf"; cp -L /etc/resolv.conf "$T/x/etc/resolv.conf" 2>/dev/null || : > "$T/x/etc/resolv.conf"; } && exec chroot "$T/x" /usr/bin/env -i PATH=/usr/bin:/usr/sbin:/bin:/sbin LC_ALL=C.UTF-8 QEMU_CPU=7447a GIO_USE_VFS=local MALLOC_CHECK_=3 MALLOC_PERTURB_=165 bash /mnt/t/in.sh' bash "$T" "$BR" < /dev/null > "$T/said" 2> "$T/err" || { tail "$T/err"; bad "the test itself didn't run"; }
of() { grep "^$1 " "$T/said" | cut -d' ' -f2-; }
want() { local a; a=$(of "$1"); case $a in "$2"*) printf '  %-22s %s\n' "$1" "$a" ;; *) bad "$1: \"$a\" instead of \"$2\"" ;; esac; }
echo "a gap, without the list, as before:"; for n in $right half others; do want none:$n-gap "refused: unknown authority"; done
echo "and with it:"; for n in $right; do for v in "" -1.2; do want test:$n-full$v accepted; want test:$n-gap$v accepted; done; done; want test:half-gap accepted; want test:others-gap accepted; want again "accepted"; grep -q '^again .* 5 of 5 resumed' "$T/said" || bad "sessions aren't resumed"
echo "every other fault, with a gap as without one:"; for n in $faults; do for v in "" -1.2; do a=$(of test:$n-full$v); case $a in refused:*) want test:$n-gap$v "$a" ;; *) bad "$n-full$v: \"$a\"" ;; esac; [ "$a" = "$(of none:$n-full$v)" ] || bad "$n-full$v: another answer without the list: $(of none:$n-full$v)"; done; done
want test:name-gap "refused: other name"; want test:past-gap "refused: expired"; want test:early-gap "refused: not yet valid"; want test:client-gap "refused: not good for this"; want test:abroad-gap "refused: unknown authority"; want test:weak-gap "refused: insecure"
echo "an authority in the list that has expired counts as not there; two that sign each other come to an end:"
want test:late-full "refused: expired"; for v in "" -1.2; do want test:late-gap$v "refused: unknown authority"; done; want test:ring-full "refused: unknown authority"; want test:ring-gap "refused: unknown authority"
echo "a certificate with too many purposes is left alone:"; want none:sixteen-full accepted; want test:sixteen-full accepted; want test:sixteen-gap "refused: unknown authority"
echo "a root's other certificate, signed by an older authority that's in the list, ends at the root as before (and with the older one's own root after it):"; for n in 1 2 3 4; do want none:cross$n-full accepted; want test:cross$n-full accepted; done
echo "a stapled answer counts as before, and not because its signer's authority is in the list:"
want none:staple-itself-full accepted; want none:staple-own-full accepted; want none:staple-another-full refused; for a in itself own another; do want test:staple-$a-full "$(of none:staple-$a-full)"; want test:staple-$a-gap refused; done
echo "a stranger whose authority has the name and the key identifier of one in the list (the same answer as when a server sends the real authority with it):"
want none:twin-full "refused: unknown authority"; want none:twin-gap "refused: unknown authority"; for v in "" -1.2; do want test:twin-full$v "refused: unknown authority"; want test:twin-gap$v "$(of none:forged-full)"; done; want none:forged-full refused; want test:forged-full "$(of none:forged-full)"
echo "an authority that isn't in the list:"; want test:gone-gap "refused: unknown authority"; want not-in-the-real-list "refused: unknown authority"
echo "the file is opened only for a gap:"; want opened:good-full "between.gresource not opened"; for n in withroot cross1 cross4 staple-itself staple-another; do want opened:$n-full "between.gresource not opened"; done; want opened:good-gap "between.gresource in use"
echo "GIO's database by itself, and one of a file of its own:"; want database:good-gap "0x0, 0 other"; want database:name-gap "0x2, 0 other"; want database:gone-gap "0x1, 0 other"; want own-file-full accepted; want own-file-gap "refused: unknown authority"
echo "a list that's damaged:"; for l in empty half noise junk other; do want $l "refused: unknown authority"; done
echo "the real list:"; n=$(grep -c BEGIN "$ROOT/certificates/between.pem"); want real-list "$n of $n found"; ls -l "$T/lists/real" | awk '{print "  " $5 " bytes"}'
[ $# = 0 ] || { echo "real servers, without the list and with it:"; for h in "$@"; do echo "  $h: $(of "none:$h") / $(of "real:$h")"; done; }
grep -v "^$" "$T/err" | sort | uniq -c | head -5; [ $fail = 0 ] && echo "== passed"; exit $fail
