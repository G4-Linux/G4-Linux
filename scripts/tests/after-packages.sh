#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What each package has done after it (branding/system/portage-bashrc: the programs' settings, the theme, /Applications) is done once for a whole
# update: the same files as when each does it, also if the update fails, is stopped or is cut off at any moment and the Mac starts again;
# and an emerge by hand does it after each as ever. And before an older kernel goes, the newest is in GRUB's menu, or those that the menu names stay. The real g4-update, g4-after-packages, bashrc, g4-applications-sync and
# g4-update-boot, with a release of its own and an emerge that puts four small packages in, in private mounts (nothing of this machine's is touched).
#   bin/forge run scripts/tests/after-packages.sh          (needs glib-compile-schemas)
# (Read whole before it runs, so that it can be edited meanwhile.)
{
set -u
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
W=$(mktemp -d "${G4_WORK:-$HOME/work}/after-packages.XXXX") || exit 2; fails=0; n=0
trap 'GNUPGHOME=$W/gpg gpgconf --kill all 2>/dev/null; rm -rf "${W:?}"' EXIT
check() { n=$((n + 1)); if eval "$2"; then echo "PASS $1"; else echo "FAIL $1"; printf '%s\n' "${out:-}" | sed 's/^/     /' | tail -n 15; fails=$((fails + 1)); fi; }
command -v glib-compile-schemas > /dev/null || { echo "no glib-compile-schemas here"; exit 2; }

# ---- A release (update 5), and a Mac (M: its files; the rest of the system is this one's) ----
R=$W/releases; D=$R/download/packages-2027-u5; M=$W/m; mkdir -p "$D" "$R/latest/download" "$W"/{gpg,keys,libexec,bin,stubs,portage/binrepos.conf,portage/g4linux-gnupg,g4linux,cache,repos,made/gentoo/profiles,made/g4linux/profiles}; chmod 700 "$W/gpg"
export GNUPGHOME=$W/gpg
gpg --batch --quiet --passphrase '' --quick-generate-key test@example.invalid ed25519 sign never 2> /dev/null; gpg --batch --export > "$W/keys/g4linux-release.gpg"
sign() { gpg --batch --yes --quiet --detach-sign --output "$1.sig" "$1"; }
echo gentoo > "$W/made/gentoo/profiles/repo_name"; echo g4linux > "$W/made/g4linux/profiles/repo_name"
tar -C "$W/made" --owner=0 --group=0 --numeric-owner -cJf "$D/repos.tar.xz" gentoo g4linux; sign "$D/repos.tar.xz"
printf 'ARCH: ppc\nURI: file://%s\n\nCPV: app-misc/hello-1\nBUILD_TIME: 5\nSIZE: 1000\nPATH: packages-2027-u5/hello.gpkg.tar\n\n' "$R/download" > "$D/Packages"
python3 - "$R/latest/download/update.json" "file://$D" "$D/Packages" "$(stat -c %s "$D/repos.tar.xz")" <<'PY'
import hashlib, json, sys
out, at, index, whole = sys.argv[1:]
e = {"version": "2027", "revision": 5, "from": "2027", "shown": "27", "name": "G4 Linux 27 Tasman", "binhost": at, "repos": at + "/repos.tar.xz", "notes": "",
     "size": {"download": 1, "installed": 1, "repos": int(whole)}}
json.dump({"format": 2, "made": 1000, "releases": [e], "indexes": {at: hashlib.sha512(open(index, "rb").read()).hexdigest()}}, open(out, "w"))
PY
sign "$R/latest/download/update.json"
cp "$ROOT"/installer/{g4-index,g4-update-pick,g4-update-needs,g4-after-packages} "$W/libexec/"; cp "$ROOT/installer/g4-update" "$W/bin/"
printf '#!/bin/bash\nexit 0\n' | tee "$W/libexec/g4-kernel-flavour" "$W/libexec/g4-setup" "$W/libexec/g4-major" > /dev/null
command -v gpgv > /dev/null || printf '#!/bin/bash\nexec gpg --batch --no-default-keyring --keyring "$2" --verify "$3" "$4"\n' > "$W/bin/gpgv"
cp "$ROOT/branding/system/portage-bashrc" "$W/portage/bashrc"
echo "BASE=file://$R" > "$W/g4linux/update.conf"; printf 'VERSION_ID="2027"\nVERSION="27"\n' > "$W/os-release"
# (GTK's tool that makes the theme ready, as far as this goes; and it's noted when a pass over /Applications begins.)
cat > "$W/stubs/gtk-ready-theme" <<'X'
#!/bin/bash
moment theme; cat "$(dirname "$1")"/*.css | md5sum > "$1.ready"
X
mkdir -p "$W/sync"; cp "$ROOT/branding/system/g4-applications-sync" "$W/sync/real"
cat > "$W/sync/g4-applications-sync" <<X
#!/bin/bash
echo pass >> $W/passes; moment applications; sh $W/sync/real "\$@"
[ -z "\${LATE:-}" ] || sleep 0.6           # (g4-update's own, so that Portage puts something in beside it)
X
# moment WHERE: the places where it can be cut off, in turn. CUT=N: there everything is killed; TERM=N, DIE=N: g4-update alone, asked to end or killed.
cat > "$W/stubs/moment" <<X
#!/bin/bash
i=\$((\$(cat $W/step) + 1)); echo \$i > $W/step
[ "\${CUT:-}" != \$i ] || { echo "\$1" > $W/cut; kill -9 -1; kill -9 \$\$; }
[ "\${STOP:-}" != \$i ] && [ "\${DIE:-}" != \$i ] || { echo "\$1" > $W/cut; kill \$([ -z "\${DIE:-}" ] || echo -9) \$(cat $W/updater); sleep 0.3; }
X
# The packages. (Portage starts each one's last step in a shell of its own, without g4-update's variables.)
cat > "$W/stubs/emerge" <<'X'
#!/bin/bash
r=$G4_ROOT; a=$r/usr/share/applications; s=$r/usr/share/glib-2.0/schemas; t=$r/usr/share/themes/G4/gtk-3.0
step() { moment "$1: before"; env -i PATH="$PATH" G4_ROOT="$G4_ROOT" CUT="${CUT:-}" STOP="${STOP:-}" DIE="${DIE:-}" ROOT="${OTHER:-/}" bash -c ". /etc/portage/bashrc; post_pkg_$2"; moment "$1: after"; }
launcher() { printf '[Desktop Entry]\nType=Application\nName=%s\nExec=%s\nCategories=Game;\n' "$1" "$2" > "$a/.new"; mv "$a/.new" "$a/$2.desktop"; }
schema() { printf '<schemalist><schema id="%s" path="/%s/"><key name="k" type="i"><default>1</default></key></schema></schemalist>\n' "$1" "$1" > "$s/$1.gschema.xml"; }
has() { [ -e "$r/done/$1" ]; }; done_() { touch "$r/done/$1"; [ "${FAIL:-}" != "$1" ] || { echo "!!! it failed"; exit 1; }; }
echo $PPID > "$UPDATER"
case " $* " in
*" @world "*)
	has one || { launcher "Game One" one; schema one; glib-compile-schemas "$s"; step one postinst; step one postrm; done_ one; }
	has two || { echo "/* new */" > "$t/widgets.css"; step two postinst; step two postrm; done_ two; }
	has three || { launcher "Game Three" three; schema three; step three postinst; strings "$s/gschemas.compiled" | grep -q three || echo "three's settings aren't known"
		rm -f "$a/old.desktop" "$s/old.gschema.xml"; step three postrm; done_ three; }
	has four || { { grep -v ^Icon= "$a/one.desktop"; echo Icon=another; } > "$a/.new"; mv "$a/.new" "$a/one.desktop"; step four postinst; step four postrm; done_ four; } ;;
*" --depclean "*) has gone || { rm -f "$a/gone.desktop"; step gone postrm; done_ gone; } ;;
esac
exit 0
X
chmod 755 "$W"/{libexec,stubs,bin,sync}/* 2> /dev/null
fresh() { # a Mac with update 4, and two programs that this update takes away
  rm -rf "${M:?}" "${W:?}/cache" "${W:?}/repos"; mkdir -p "$M"/{Applications/Utilities,done,var/lib/g4linux,usr/share/{applications,glib-2.0/schemas,themes/G4/gtk-3.0},usr/libexec/g4linux} "$W/cache" "$W/repos"
  cp -a "$W/made/gentoo" "$W/made/g4linux" "$W/repos/"; cp "$W/sync/g4-applications-sync" "$M/usr/libexec/g4linux/"; ln -s "$W/portage" "$M/portage"; mkdir "$M/etc"; ln -s "$W/portage" "$M/etc/portage"; echo 4 > "$W/g4linux/revision"
  echo "/* the theme */" > "$M/usr/share/themes/G4/gtk-3.0/base.css"
  for g in old gone; do printf '[Desktop Entry]\nType=Application\nName=Game %s\nExec=%s\nCategories=Game;\n' $g $g > "$M/usr/share/applications/$g.desktop"; done
  echo '<schemalist><schema id="old" path="/old/"/></schemalist>' > "$M/usr/share/glib-2.0/schemas/old.gschema.xml"
  mac hand > /dev/null; : > "$W/passes"; echo 0 > "$W/step"; rm -f "$W/cut" "$W/updater"; }
cat > "$W/mac" <<X
set -e
mount -t tmpfs t /mnt; mkdir -p /mnt/{eu,ew,uu,uw} /mnt/usr/{share/g4linux/keys,libexec/g4linux}
mount -t overlay o -o lowerdir=/etc,upperdir=/mnt/eu,workdir=/mnt/ew /etc; mount -t overlay o -o lowerdir=/mnt/usr:/usr,upperdir=/mnt/uu,workdir=/mnt/uw /usr
rm -f /etc/os-release; cp $W/os-release /etc/os-release; mkdir -p /etc/portage /etc/g4linux
mount --bind $W/portage /etc/portage; mount --bind $W/g4linux /etc/g4linux
mount --bind $W/keys /usr/share/g4linux/keys; mount --bind $W/libexec /usr/libexec/g4linux
mkdir -p $M/boot; mount --bind $M/boot /boot; mount -t tmpfs t /var; mkdir -p /var/{db/repos,db/pkg,lib,cache,log,tmp}; mount --bind $W/repos /var/db/repos
mount --bind $M/var/lib /var/lib; mount --bind $W/cache /var/cache; mount -t tmpfs t /run
export PATH=$W/stubs:$W/bin:\$PATH HOME=$W GNUPGHOME=$W/gpg LC_ALL=C.UTF-8 G4_ROOT=$M UPDATER=$W/updater
set +e
# hand: a package that an emerge by hand puts in, with nothing in it. boot: the Mac starts.
hand() { bash -c '. /etc/portage/bashrc; ROOT=/; post_pkg_postinst'; }
boot() { ( . $ROOT/installer/g4-update-boot.initd; start ); }
X
# (With processes of its own, so that nothing of it is left once it's over. The first of them can't be killed: that's this shell, no other.)
mac() { setsid -w unshare -rmpf --mount-proc bash -c ". $W/mac; $*; exit" 2>&1; }
passes() { wc -l < "$W/passes"; }; owed() { [ -e "$M/var/lib/g4linux/after-packages" ]; }
files() { (cd "$1" && find . -type f ! -name '*.same' ! -path './var/lib/g4linux/after-packages' ! -path './var/lib/g4linux/update-made' ! -path './var/lib/g4linux/packages/*' ! -path './done/*' -printf '%m ' -exec md5sum {} \; | sort -k 3); }
# Is all of it done? The Mac's files are the same after one more pass that knows of none before it.
all_done() { local a b; owed && return 1; a=$(files "$M"); rm -f "$M"/var/lib/g4linux/*.same; mac hand > /dev/null; b=$(files "$M"); [ "$a" = "$b" ] || { out+=$(diff <(echo "$a") <(echo "$b")); return 1; }; }

# ---- The same as after each ----
fresh; mv "$W/libexec/g4-after-packages" "$W/"; out=$(mac "g4-update --yes"); rc=$?; mv "$W/g4-after-packages" "$W/libexec/"; each=$(passes); want=$(files "$M"); steps=$(cat "$W/step")
check "after each package, as before: $each times" '[ $rc = 0 ] && [ "$each" = 9 ] && [ -e "$M/Applications/Game Three.desktop" ] && grep -q another "$M/Applications/Game One.desktop" && [ ! -e "$M/Applications/Game old.desktop" ] && [ ! -e "$M/Applications/Game gone.desktop" ]'
fresh; out=$(mac "g4-update --yes"); rc=$?; once=$(passes); have=$(files "$M")
check "once for the update" '[ $rc = 0 ] && [ "$once" = 1 ] && ! owed && [[ "$out" == *"G4 Linux is now 27"* ]]'
check "...and every file is the same" '[ "$have" = "$want" ]'
check "a package that doesn't compile its programs' settings: they're known at once all the same" '[[ "$out" != *"known"* ]]'
steps=$(cat "$W/step")

# ---- By hand ----
fresh; out=$(mac 'emerge @world; emerge --depclean'); check "emerge by hand: after each, as ever" '[ "$(passes)" = 9 ] && ! owed && [ "$(files "$M")" = "$want" ]'
fresh; out=$(mac 'OTHER=/mnt/other emerge @world'); check "into another root (the image's build): nothing" '[ "$(passes)" = 0 ]'
fresh; out=$(mac 'sleep 60 & /usr/libexec/g4linux/g4-after-packages put-off $!; hand; hand; a=$(wc -l < '"$W/passes"'); kill $!; wait $! 2> /dev/null; hand; echo "$a $(wc -l < '"$W/passes"')"')
check "put off while the process lives, and not a moment longer" '[ "$out" = "0 1" ]'
fresh; out=$(mac '/usr/libexec/g4linux/g4-after-packages put-off $$; hand; a=$(wc -l < '"$W/passes"'); echo "$$ 1" > $G4_ROOT/var/lib/g4linux/after-packages; hand; echo "$a $(wc -l < '"$W/passes"')"')
check "another process has that number now: after each" '[ "$out" = "0 1" ]'
fresh; out=$(mac '/usr/libexec/g4linux/g4-after-packages put-off 99999; echo $?; hand'); check "a process that isn't there: it isn't put off" '[ "${out##*$'"'\n'"'}" = 1 ] && [ "$(passes)" = 1 ] && ! owed'
fresh; out=$(mac '/usr/libexec/g4linux/g4-after-packages'); check "nothing was put off: nothing is done" '[ "$(passes)" = 0 ]'
fresh; cp "$W/portage/bashrc" "$W/bashrc"; sed -i -e '/^g4_after_one/,$d' -e 's/g4_after_packages/old_way/' "$W/portage/bashrc"; echo 'post_pkg_postinst() { old_way; }; post_pkg_postrm() { old_way; }' >> "$W/portage/bashrc"
out=$(mac "g4-update --yes"); check "a bashrc from before, that its owner has kept: after each, and the same files" '[ "$(passes)" -ge 9 ] && ! owed && [ "$(files "$M")" = "$want" ]'; cp "$W/bashrc" "$W/portage/bashrc"

# ---- It goes wrong ----
fresh; out=$(mac "FAIL=two g4-update --yes"); rc=$?; check "a package fails: it says so, and it's done for those that are in" '[ $rc = 1 ] && [[ "$out" == *"did not finish"* ]] && [ "$(passes)" = 1 ] && [ -e "$M/Applications/Game One.desktop" ] && all_done'
out=$(mac "g4-update --yes"); rc=$?; check "...and the next one makes it whole" '[ $rc = 0 ] && ! owed && [ "$(files "$M")" = "$want" ]'
for way in CUT DIE STOP; do
  left=0; bad=0; late=0; at=""; out=""
  for i in $(seq "$steps"); do
    fresh; mac "$way=$i LATE=${way#[CD]*} g4-update --yes; sleep 0.1; while pgrep -x emerge > /dev/null; do sleep 0.1; done" > "$W/said" 2>&1
    [ -e "$W/cut" ] || { out+="not at $i"$'\n'; bad=$((bad + 1)); continue; }
    ! owed || left=$((left + 1))
    mac boot > /dev/null
    all_done || { bad=$((bad + 1)); out+="$i, $(cat "$W/cut"): something wasn't done"$'\n'; }
    echo 99 > "$W/step"; mac "g4-update --yes" > "$W/said" 2>&1
    ! owed && [ "$(files "$M")" = "$want" ] || { late=$((late + 1)); out+="$i, $(cat "$W/cut"): the next update leaves other files"$'\n'; }
  done
  case $way in CUT) what="cut off, with all it started" ;; DIE) what="g4-update killed, Portage goes on" ;; STOP) what="g4-update asked to end, Portage goes on" ;; esac
  check "$what, at each of $steps places: after the next start all is done ($left times it had been left), and the next update ends with the same files" '[ $bad = 0 ] && [ $late = 0 ] && { [ $way = STOP ] || [ $left -gt 5 ]; }'
done
fresh; mac "CUT=3 g4-update --yes" > /dev/null; : > "$W/passes"; mac "echo 5 > /etc/g4linux/revision; g4-update --yes" > "$W/said"; out=$(cat "$W/said")
check "cut off, and the next g4-update has nothing to install: it does it all the same" '[[ "$out" == *"up to date"* ]] && [ "$(passes)" = 1 ] && all_done'

# ---- GRUB's menu, before an older kernel goes ----
cp "$W/stubs/emerge" "$W/emerge"; sed -i '2i echo "$*" >> "$G4_ROOT/asked"; [ ! -e "$G4_ROOT/never" ] || { echo "it fails"; exit 1; }' "$W/stubs/emerge"
cp "$W/libexec/g4-kernel-flavour" "$W/flavour"; cp "$ROOT/installer/g4-kernel-flavour" "$W/libexec/"
printf '#!/bin/bash\n[ ! -e "$G4_ROOT/broken" ] || { echo "no room"; exit 1; }\nmenu $(cd /boot; ls vmlinux-* | sort -rV) > "$2"\n' > "$W/stubs/grub-mkconfig"
printf '#!/bin/bash\necho "# DO NOT EDIT THIS FILE"; for k in "$@"; do printf "\\tlinux\\t/boot/%%s root=/dev/sda3 ro\\n" "$k"; done; echo "### END /etc/grub.d/45 ###"\n' > "$W/stubs/menu"; chmod 755 "$W"/{stubs,libexec}/*
v=vmlinux-7.3.9-g4linux; old="sys-kernel/g4linux-kernel:7.3.9 sys-kernel/g4linux-kernel:7.3.9-r2 "
kernels() { fresh; mkdir -p "$M/boot/grub"; touch "$M/boot/$v" "$M/boot/$v-r2" "$M/boot/$v-r3"; PATH=$W/stubs:$PATH menu "$@" > "$M/boot/grub/grub.cfg"; cp "$M/boot/grub/grub.cfg" "$W/menu"; rm -f "$M/asked"; }
goes() { grep -e '--depclean' "$M/asked"; }; same() { cmp -s "$M/boot/grub/grub.cfg" "$W/menu"; }; at() { cat "$W/g4linux/revision"; }
kernels $v-r3 $v-r2 $v; out=$(mac "g4-update --yes"); rc=$?; check "the newest kernel is in GRUB's menu: older ones may go, and the menu isn't touched" '[ $rc = 0 ] && [ "$(goes)" = "--depclean --with-bdeps=n --ask=n --quiet --color=n" ] && same'
kernels $v-r2 $v; out=$(mac "g4-update --yes"); rc=$?; check "it isn't: the menu is made, and older ones may go" '[ $rc = 0 ] && ! goes | grep -q exclude && grep -q "$v-r3 " "$M/boot/grub/grub.cfg" && [ "$(at)" = 5 ]'
kernels $v-r3 $v-r2 $v; sed -i '$d' "$M/boot/grub/grub.cfg"; out=$(mac "g4-update --yes"); rc=$?; check "it is, but the menu has no end: it's made" '[ $rc = 0 ] && ! goes | grep -q exclude && same'
kernels $v-r2 $v; touch "$M/broken"; out=$(mac "g4-update --yes"); rc=$?; check "it can't be made: the kernels it names stay, and it says that the update isn't done" '[ $rc = 1 ] && goes | grep -qF -e "--exclude $old--ask=n" && same && [ "$(at)" = 4 ] && [[ "$out" == *"no room"*"GRUB'"'"'s menu could not be made"*"disk full?" ]]'
rm "$M/broken" "$M/asked"; out=$(mac "g4-update --yes"); rc=$?; check "...and with room again the next one makes it" '[ $rc = 0 ] && ! goes | grep -q exclude && grep -q "$v-r3 " "$M/boot/grub/grub.cfg" && [ "$(at)" = 5 ]'
kernels; : > "$M/boot/grub/grub.cfg"; touch "$M/broken"; out=$(mac "g4-update --yes"); rc=$?; check "the menu is empty, and can't be made: every kernel stays" '[ $rc = 1 ] && goes | grep -qF -e "--exclude sys-kernel/g4linux-kernel sys-kernel/g4linux-kernel-smp --ask=n"'
kernels $v-r2 $v; sed -i /DO.NOT/d "$M/boot/grub/grub.cfg"; cp "$M/boot/grub/grub.cfg" "$W/menu"; out=$(mac "g4-update --yes"); rc=$?; check "somebody's own menu: it isn't touched, the kernels it names stay, and the update is done" '[ $rc = 0 ] && goes | grep -qF -e "--exclude $old--ask=n" && same && [ "$(at)" = 5 ]'
kernels $v-r2 $v; mkdir "$M/boot/g4-trial"; out=$(mac "g4-update --yes"); rc=$?; check "a kernel is on trial: the menu isn't touched" '[ $rc = 0 ] && ! goes | grep -q exclude && same'
kernels; rm "$M/boot/grub/grub.cfg"; out=$(mac "g4-update --yes"); rc=$?; check "a Mac without GRUB: no menu is made" '[ $rc = 0 ] && ! goes | grep -q exclude && [ ! -e "$M/boot/grub/grub.cfg" ]'
kernels $v-r2 $v; touch "$M/broken"; out=$(mac "FAIL=two g4-update --yes"); rc=$?; check "Portage stops at the kernel's package, as the menu can't be made: the others come in all the same, and the kernels stay" '[ $rc = 1 ] && [ -e "$M/done/four" ] && goes | grep -qF -e "--exclude $old--ask=n" && [ "$(at)" = 4 ] && [[ "$out" != *"did not finish"* ]]'
kernels $v-r2 $v; touch "$M/never"; out=$(mac "g4-update --yes"); rc=$?; check "Portage fails for another reason as well: it says both, and nothing goes" '[ $rc = 1 ] && [[ "$out" == *"did not finish"*"GRUB'"'"'s menu could not be made"* ]] && ! goes'
kernels $v-r3 $v-r2 $v; touch "$M/never"; out=$(mac "g4-update --yes"); rc=$?; check "it fails, and the menu is as it should be: it's asked once, and nothing is said of the menu" '[ $rc = 1 ] && [ "$(grep -c . "$M/asked")" = 1 ] && [[ "$out" == *"did not finish"* ]] && [[ "$out" != *GRUB* ]]'
cp "$W/emerge" "$W/stubs/emerge"; cp "$W/flavour" "$W/libexec/g4-kernel-flavour"
echo "after-packages: $n checks, $fails failed"; [ $fails = 0 ]
exit
}
