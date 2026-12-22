#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What a migration writes keeps the rest of the file as it was (migrate-lib.sh), and half of a
# previous system, its deletion cut short, is never brought back, nor called deleted when it isn't (g4-major forget and restore).
# In a throwaway folder, on copies; as root, a file's owner is checked too.
#   bin/forge run scripts/tests/migrate-keeps.sh [INSTALLER-FOLDER]
set -u; bad=0; SRC=${1:-$(cd "$(dirname "$0")/../../installer" && pwd)}; SRC=$(readlink -f "$SRC")
 T=$(mktemp -d /var/tmp/revmig.XXXXXX) || exit 1; cd "$T" || exit 1; . $SRC/migrate-lib.sh
printf '[Mail]\nsignature=Line one\\nLine two\\\\end\\t.\npass=x\n' > old.conf; chmod 600 old.conf; umask 022
move_setting old.conf Mail signature new.conf Mail sig
echo "was:  $(kf_get old.conf Mail signature)"; echo "now:  $(kf_get new.conf Mail sig)"
[ "$(kf_get old.conf Mail signature)" = "$(kf_get new.conf Mail sig)" ] && echo "PASS value whole" || { bad=1; echo "FAIL value changed"; }
kf_set old.conf Mail size 3; m=$(stat -c %a old.conf); [ "$m" = 600 ] && echo "PASS mode 600 kept" || { bad=1; echo "FAIL a private file is $m now"; }
[ "$(id -u)" = 0 ] && { chown 1000:1000 old.conf; kf_set old.conf Mail size 4; o=$(stat -c %u old.conf); [ "$o" = 1000 ] && echo "PASS owner kept" || { bad=1; echo "FAIL owner is $o now"; }; }
mkdir dot; printf 'k=1\n' > dot/real; ln -s dot/real link; kf_set link "" k 2; [ -L link ] && [ "$(cat dot/real)" = k=2 ] && echo "PASS a link to a settings file stays one" || { bad=1; echo "FAIL the link was replaced by a file"; }
printf 'a=1\n[G]\nk=1\n' > g; kf_set g G k 2; kf_set g G n 3; kf_set g H z 'a\b'; printf 'a=1\n[G]\nk=2\nn=3\n[H]\nz=a\\b\n' | cmp - g && echo "PASS the rest as it was" || { bad=1; echo "FAIL the rest of the file changed"; }
echo "-- a deletion of the previous system cut short, then asked back"
sed -e "s#^STATE=.*#STATE=$T/state#; s#^SNAP=.*#SNAP=$T/snap#; s#^FAILED=.*#FAILED=$T/failed#; s#^LOG=.*#LOG=$T/log#; s#^PROGRESS=.*#PROGRESS=$T/run/p#; s#/var/db/repos/#$T/repos/#g" $SRC/g4-major > major; chmod +x major
sed -i 's/^need_root() .*/need_root() { :; }/' major
mkdir -p state snap/usr repos run bin; printf 'name=G4 Linux 27\n' > snap/info; for i in $(seq 300); do mkdir snap/usr/$i; : > snap/usr/$i/f; done
printf 'state=confirmed\nconfirmed=1\nname=x\n' > state/state
# rm that is stopped after the first folders, as by a power cut
printf '#!/bin/bash\nfor a; do case $a in *snap*) d=$a;; esac; done\n[ -e "${d:-}" ] && { find "$d/usr" -mindepth 1 -maxdepth 1 | head -150 | xargs /bin/rm -r; exit 1; }\nexec /bin/rm "$@"\n' > bin/rm; chmod +x bin/rm
sed -i "s#^export LC_ALL=C.UTF-8 PATH=#export LC_ALL=C.UTF-8 PATH=$T/bin:#" major
./major forget > /dev/null 2>&1; ./major restore > out 2>&1; r=$?
if [ $r = 0 ]; then bad=1; echo "FAIL half a system ($(ls snap/usr | wc -l) of 300 folders) would come back at the next restart: $(head -c 90 out)"; else echo "PASS refused: $(cat out)"; fi
echo "-- a copy that can't be deleted, or not all of it"
fresh() { [ ! -e snap ] || /bin/rm -r snap; [ ! -e snap.partial ] || /bin/rm -r snap.partial; mkdir -p snap/usr/a; printf 'name=G4 Linux 27\n' > snap/info; printf 'state=confirmed\nconfirmed=1\nname=x\n' > state/state; }
fresh; /bin/rm bin/rm; printf '#!/bin/sh\nexit 1\n' > bin/mv; chmod +x bin/mv
./major forget > out 2>&1; r=$?; [ $r != 0 ] && [ -f snap/info ] && ! grep -q 'is deleted' out && echo "PASS said, and an error: $(cat out)" || { bad=1; echo "FAIL exit $r: $(cat out)"; }
fresh; /bin/rm bin/mv; printf '#!/bin/sh\n[ -e "$2" ] || exit 0\nexit 1\n' > bin/rm; chmod +x bin/rm
./major forget > out 2>&1; r=$?; [ $r != 0 ] && [ ! -e snap ] && ! grep -q 'is deleted' out && echo "PASS half deleted: $(cat out)" || { bad=1; echo "FAIL exit $r: $(cat out)"; }
/bin/rm bin/rm; fresh; ./major forget > out 2>&1; r=$?; [ $r = 0 ] && [ ! -e snap ] && [ ! -e snap.partial ] && grep -q 'is deleted' out && echo "PASS deleted, and said" || { bad=1; echo "FAIL exit $r: $(cat out)"; }
cd /; rm -r "${T:?}"
exit $bad
