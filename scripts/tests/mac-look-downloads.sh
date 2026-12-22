#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Mac Look runs and unpacks nothing it hasn't checked as root: mac-look/g4-mac-look, with
# stand-ins for the downloads and 7zz (nothing is fetched), in private mounts.
#   bin/forge run sudo scripts/tests/mac-look-downloads.sh     (root, in the VM: it has to become nobody)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd)
[ "$(id -u)" = 0 ] || { echo "needs root (bin/forge run sudo ...)" >&2; exit 2; }
T=$(mktemp -d /var/tmp/mac-look.XXXX); trap 'rm -rf "$T"' EXIT; fails=0; chmod 755 "$T"
check() { if eval "$2"; then echo "PASS $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi; }
mkdir -p "$T"/{bin,fonts,icons,walls,ran,WhiteSur-icon-theme-x}; chmod 1777 "$T/ran"
cp "$S/mac-look/g4-mac-look" "$T/look"; chmod 755 "$T/look"
printf '#!/bin/bash\necho "install.sh $(id -u)" >> %s/ran/log\nwhile [ $# -gt 0 ]; do case $1 in -d) d=$2;; -n) n=$2;; esac; shift; done; mkdir -p "$d/$n"\n' "$T" > "$T/WhiteSur-icon-theme-x/install.sh"
tar -czf "$T/ws.tar.gz" -C "$T" WhiteSur-icon-theme-x; chmod 644 "$T/ws.tar.gz"
fake() { cat > "$T/bin/$1"; chmod 755 "$T/bin/$1"; }
fake curl <<X
#!/bin/bash
while [ \$# -gt 1 ]; do [ "\$1" = -o ] && o=\$2; shift; done
echo "curl \$(id -u) \$1" >> $T/ran/log
case \$1 in *.tar.gz) cat $T/ws.tar.gz ;; *) echo picture ;; esac > "\$o"
X
fake 7zz <<X
#!/bin/bash
echo "7zz \$(id -u)" >> $T/ran/log
for a; do case \$a in -o*) o=\${a#-o};; esac; done; mkdir -p "\$o"
case \$o in dmg) echo > dmg/a.pkg;; pkg) echo > pkg/Payload;; payload) echo > payload/p;; fonts) echo font > fonts/SF-Pro-Text-Bold.otf; ln -s /etc/shadow fonts/SF-Pro.ttf;; esac
X
fake g4-fit-wallpaper <<X
#!/bin/bash
echo "fit \$(id -u)" >> $T/ran/log
if [ -e $T/ran/evil ]; then ln -s /etc/shadow "\$2"; else cat "\$1" > "\$2"; fi
X
for p in fc-cache gtk-update-icon-cache; do echo '#!/bin/sh' | fake $p; done
echo '26-Tahoe|https://example.invalid/t.jpg' > "$T/walls/mac-wallpapers.list"
# The functions alone, their places in the temporary folder.
sed -e "s|^FONTS=.*|FONTS=$T/fonts|; s|^WALLS=.*|WALLS=$T/walls|; s|^LIST=.*|LIST=$T/list/mac-look.files|; s|^CONF=.*|CONF=$T/conf|; s|^ICONS=.*|ICONS=$T/icons/G4-MacLook|; s|^DOCK=.*|DOCK=$T/dock|; s|/usr/share/icons|$T/icons|g" \
  -e '/^case /,$d' "$T/look" > "$T/functions"
part() { : > "$T/ran/log"; chmod 666 "$T/ran/log"; PATH=$T/bin:$PATH bash -c ". $T/functions; $2 $1" look > "$T/said" 2>&1; }
part icons ""; rc=$?
check "icons that aren't the known ones aren't unpacked or run" '[ $rc != 0 ] && ! grep -q install.sh $T/ran/log && [ ! -e $T/icons/G4-MacLook ] && grep -q "not used" $T/said'
part icons "WHITESUR_SHA512=$(sha512sum < "$T/ws.tar.gz" | cut -d' ' -f1);"
check "the known ones are put in place" 'grep -q install.sh $T/ran/log && [ -d $T/icons/G4-MacLook ]'
part fonts ""
check "fonts are downloaded and unpacked as nobody, and arrive" '! grep -E "^(curl|7zz) 0" $T/ran/log && grep -q "^7zz 65534" $T/ran/log && [ "$(cat $T/fonts/SF-Pro-Text-Bold.otf)" = font ]'
check "a link among them isn't followed" '[ ! -e $T/fonts/SF-Pro.ttf ]'
touch "$T/ran/evil"; part wallpapers ""
check "a picture that comes out as a link isn't copied" 'grep -q "^fit 65534" $T/ran/log && [ ! -e $T/walls/26-Tahoe.jpg ]'
rm "$T/ran/evil"; part wallpapers ""
check "wallpapers are read and cut as nobody, and arrive" '! grep -E "^(curl|fit) 0" $T/ran/log && [ "$(cat $T/walls/thumbs/26-Tahoe.jpg)" = picture ] && [ "$(stat -c "%U %a" $T/walls/26-Tahoe.jpg)" = "root 644" ]'
echo "mac-look-downloads: $fails failed"; [ $fails = 0 ]
