#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Photos' checks, on the tests' headless screen (scripts/tests/photos-app.sh) with a fresh
# library of made-up photos: the self-test; indexing; the thumbnail cache shared with
# Files (named as it names them, and one Files made used, not made again); the viewer,
# Info, favourites; turning without loss; deleting to the Trash and recovering; Import
# from a camera's card, duplicates skipped; Share in Mail and Edit in Pictures; the
# slideshow; and that it's asleep when idle.
# In a folder of its own (deleted after; G4_KEEP=1 keeps it), so that several can run at once.
#   scripts/tests/photos-checks.sh [COUNT]        (G4_TEST_WORDS=xx: in a made-up language; app-checks.sh)
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
cd "$REPO" || exit 1
export G4PHOTOS_DIR=$(mktemp -d "${G4_TEST_ROOT:-$HOME/work}/photos-checks.XXXXXX")
S=$REPO/scripts/tests/photos-app.sh
T=$G4PHOTOS_DIR
H=$T/home
. scripts/tests/app-checks.sh
trap '$S stop > /dev/null; [ -n "${G4_KEEP:-}" ] || $S wipe > /dev/null' EXIT
sql() { python3 -c "import sqlite3,sys; c=sqlite3.connect('$H/.local/share/g4linux/photos/library.db'); print('\n'.join('|'.join(str(v) for v in r) for r in c.execute(sys.argv[1])))" "$1"; }
chosen() { grep -a "chosen" $T/run.log | tail -1 | sed 's/.* at \([0-9]*\),\([0-9]*\).*/\1 \2/'; }
chosen_name() { grep -a "chosen" $T/run.log | tail -1 | sed 's/.*chosen \(.*\) at .*/\1/'; }
count() { grep -ac "$1" $T/run.log; }
# KEY: pressed, and a photo chosen by it
pick() { local n=$(count chosen); key "$1"; until_true "[ \$(count chosen) -gt $n ]" 30; }
magenta() { $S x $T/build/vmshot $T/probe.png; read -r MX MY < <(python3 $REPO/scripts/tests/photos-find.py $T/probe.png magenta); [ "$MX" != 0 ]; }

# FILE: is it the photo on the screen (in the viewer)?
shown() { $S x $T/build/vmshot $T/probe.png; python3 $REPO/scripts/tests/photos-find.py $T/probe.png photo "$1" > /dev/null; }
pixels() { python3 -c "
import hashlib, io, sys
from PIL import Image
print(hashlib.md5(Image.open(io.BytesIO(sys.stdin.buffer.read())).tobytes()).hexdigest())"; }

COUNT=${1:-1500}
$S build | head -1
in_language photos
$S data "$COUNT" 20 | tail -1
$S start > /dev/null
export G4_PHOTOS_TEST=1 G4_PHOTOS_TIMING=1 G4_PHOTOS_CARDS=$H/card/EOS_DIGITAL

out=$($S photos --self-test)
check "the self-test: $(echo "$out" | tail -1)" 'echo "$out" | grep -q " 0 failed"'
echo "$out" | grep FAIL

idx=$($S photos --index 2>&1)
n=$(echo "$idx" | grep -o "^[0-9]* photos" | cut -d' ' -f1)
check "--index: every picture in Pictures is in the library ($n)" '[ "$n" -eq $(( COUNT + 20 + 30 )) ]'
check "...with the camera, lens and place from their EXIF" '[ "$(sql "SELECT COUNT(*) FROM photos WHERE model = '"'"'NIKON D7500'"'"' AND lens IS NOT NULL")" -gt 0 ] && [ "$(sql "SELECT COUNT(*) FROM photos WHERE gps = 1 AND lat < -34")" -gt 0 ]'
check "...portrait ones sized as shown" '[ "$(sql "SELECT COUNT(*) FROM photos WHERE orient = 6 AND width > height")" -gt 0 ]'

# Files' thumbnail, made up (pure magenta), for the newest photo: Photos must show it,
# not make its own.
newest=$(sql "SELECT path || '|' || mtime FROM photos WHERE deleted = 0 ORDER BY taken DESC, id DESC LIMIT 1")
np=${newest%|*}
nm=${newest#*|}
python3 - "$np" "$nm" "$H/.cache/thumbnails" <<'PY'
import hashlib, os, sys, urllib.parse
from PIL import Image, PngImagePlugin
path, mtime, root = sys.argv[1:4]
uri = "file://" + urllib.parse.quote(path, safe="/!$&'()*+,;=:@")
name = hashlib.md5(uri.encode()).hexdigest() + ".png"
for size, d in ((128, "normal"), (256, "large")):
    os.makedirs(os.path.join(root, d), exist_ok=True)
    info = PngImagePlugin.PngInfo()
    info.add_text("Thumb::URI", uri)
    info.add_text("Thumb::MTime", mtime)
    info.add_text("Software", "G4 Linux Files")
    Image.new("RGB", (size, size * 3 // 4), (255, 0, 255)).save(os.path.join(root, d, name), pnginfo=info)
PY
python3 -c "import sqlite3; c=sqlite3.connect('$H/.local/share/g4linux/photos/library.db'); c.execute(\"INSERT INTO albums(name, created) VALUES('Beach', 1)\"); c.commit()"
setsid $S photos > $T/run.log 2>&1 < /dev/null &
check "the window opens" 'visible Photos'
check "...on All Photos at the newest, shown with Files' thumbnail (from the shared cache)" magenta
check "...and the one it made is left as Files made it" 'python3 -c "
import hashlib,urllib.parse,sys
from PIL import Image
u=\"file://\"+urllib.parse.quote(\"$np\",safe=\"/!\$&'"'"'()*+,;=:@\")
im=Image.open(\"$H/.cache/thumbnails/normal/\"+hashlib.md5(u.encode()).hexdigest()+\".png\")
sys.exit(0 if im.text.get(\"Software\")==\"G4 Linux Files\" else 1)"'
until_true '[ "$(ls $H/.cache/thumbnails/normal | wc -l)" -gt 20 ]'
check "thumbnails it makes carry Thumb::URI and Thumb::MTime, as Files' do" 'python3 -c "
import sys,os,hashlib
from PIL import Image
d=\"$H/.cache/thumbnails/normal\"
bad=0
for f in [f for f in os.listdir(d) if f.endswith(\".png\")][:50]:
    im=Image.open(os.path.join(d,f))
    u=im.text.get(\"Thumb::URI\",\"\")
    bad+= hashlib.md5(u.encode()).hexdigest()+\".png\"!=f or not im.text.get(\"Thumb::MTime\")
sys.exit(bad)"'

# The viewer, Info, favourite.
$S settled
pick Right
name=$(chosen_name)
key Return
check "Return opens the chosen photo, the newest ($name)" 'shown "$np"'
now "...and not the slideshow" '! visible Slideshow'
$S shot photos-viewer > /dev/null
key ctrl+i
$S shot photos-info > /dev/null
key Escape
key period
check "a heart (.) makes it a favourite" '[ "$(sql "SELECT fav FROM photos WHERE path LIKE '"'"'%/$name'"'"'")" = 1 ]'
key Left
now "Left: the one before it" '! shown "$np"'
key Escape
check "Escape goes back to the grid" magenta
pick Right
now "...with the photo that was shown chosen: the next is $name again" '[ "$(chosen_name)" = "$name" ]'

# Rotate Left (jpegtran): the newest photo, 1024 x 768, turned upright.
pick Right
rname=$(chosen_name)
rpath=$(sql "SELECT path FROM photos WHERE path LIKE '%/$rname' LIMIT 1")
cp "$rpath" "$T/before.jpg"
before=$(python3 -c "from PIL import Image; print(Image.open('$rpath').size)")
key ctrl+r
until_true '[ "$(python3 -c "from PIL import Image; print(Image.open('"'"'$rpath'"'"').size)" 2> /dev/null)" != "$before" ]'
after=$(python3 -c "from PIL import Image; im=Image.open('$rpath'); print(im.size, im.getexif().get(274, 1))")
now "Rotate Left turns it ($before -> $after)" '[ "$before" != "${after% *}" ]'
now "...without loss: turned back, every pixel is as it was" '[ "$(jpegtran -rotate 90 "$rpath" | pixels)" = "$(pixels < "$T/before.jpg")" ]'
check "...and the index has its new size" '[ "$(sql "SELECT '"'"'('"'"' || width || '"'"', '"'"' || height || '"'"')'"'"' FROM photos WHERE path = '"'"'$rpath'"'"'")" = "${after% *}" ]'

# Delete: to the Trash; Recently Deleted; Recover.
pick Right
dname=$(chosen_name)
dpath=$(sql "SELECT path FROM photos WHERE path LIKE '%/$dname' AND deleted = 0 LIMIT 1")
key Delete
key $([ "${G4_TEST_WORDS:-}" = xx ] && echo alt+bracketleft || echo alt+d)     # (its button's first letter: "Delete", "[Delete]")
check "Delete moves it to the Trash ($dname)" '[ ! -e "$dpath" ] && ls "$H/.local/share/Trash/files/" | grep -q "${dname%.*}"'
check "...and it's in Recently Deleted" '[ "$(sql "SELECT COUNT(*) FROM photos WHERE deleted != 0")" = 1 ]'
click 125 222
$S shot photos-deleted > /dev/null
$S x xdotool mousemove 290 240 click 3
$S settled
key Down
key Return
check "Recover puts it back where it was" '[ -e "$dpath" ] && [ "$(sql "SELECT COUNT(*) FROM photos WHERE deleted != 0")" = 0 ]'

# An album: Rename from its menu (which once went by the words on it, so that in another language
# Rename was Delete Album).
click 90 338 3
$S shot photos-album-menu > /dev/null
key Down Return ctrl+a
$S x xdotool type --delay 40 "Coast"
key Return
check "an album renamed from its menu, and still there" '[ "$(sql "SELECT name FROM albums")" = Coast ]'

# Import from a camera's card: 40 there, 10 already in the library.
before_n=$(sql "SELECT COUNT(*) FROM photos")
n=$(count "import button")
$S photos --import $H/card/EOS_DIGITAL
until_true "[ \$(count 'import button') -gt $n ]"
$S settled
$S shot photos-import > /dev/null
read -r BX BY < <(grep -a "import button" $T/run.log | tail -1 | sed 's/.* at \([0-9]*\),\([0-9]*\).*/\1 \2/')
newc=$(grep -a "import button" $T/run.log | tail -1 | sed 's/.*(\([0-9]*\) new).*/\1/')
check "Import: the card's 40, 30 of them new (duplicates by their contents: $newc new)" '[ "$newc" = 30 ]'
click "$BX" "$BY"
check "Import All New Items copies 30 into Pictures/Photos/YYYY/MM" '[ $(( $(sql "SELECT COUNT(*) FROM photos") - before_n )) -eq 30 ] && [ "$(sql "SELECT count FROM imports")" = 30 ]'
check "...keeping their times, and their contents (MD5 as they were)" 'python3 -c "
import os,hashlib,sqlite3,sys
c=sqlite3.connect(\"$H/.local/share/g4linux/photos/library.db\")
bad=0
for p,h,m in c.execute(\"SELECT path,hash,mtime FROM photos WHERE import_id != 0\"):
    bad+= hashlib.md5(open(p,\"rb\").read()).hexdigest()!=h or int(os.stat(p).st_mtime)!=m or \"/Photos/20\" not in p
sys.exit(bad)"'
$S shot photos-imports > /dev/null
n=$(count "import button")
$S photos --import $H/card/EOS_DIGITAL
until_true "[ \$(count 'import button') -gt $n ]"
$S settled
newc=$(grep -a "import button" $T/run.log | tail -1 | sed 's/.*(\([0-9]*\) new).*/\1/')
check "the card again: nothing new" '[ "$newc" = 0 ]'

# Share in Mail; Edit in Pictures (the menu: Open, Slideshow, | Favourite, Rotate Left, Edit, Share...).
click 94 147
rm -f $T/opened
pick Right
read -r CX CY < <(chosen)
click "$CX" "$CY" 3
key Down Down Down Down Down Down Return
check "Share in Mail: g4-mail --attach the photo" 'grep -q "^g4-mail --attach .*$(chosen_name)" $T/opened'
click "$CX" "$CY" 3
key Down Down Down Down Down Return
check "Edit in Pictures: g4-pictures --markup the photo" 'grep -q "^g4-pictures --markup .*$(chosen_name)" $T/opened'

# The slideshow.
click "$CX" "$CY" 3
key Down Down Return
check "the slideshow: a window of its own, the whole screen" 'visible Slideshow && $S x xdotool search --onlyvisible --name "^\[*Slideshow\]*$" getwindowgeometry | grep -q "Geometry: 1024x768"'
$S shot photos-slideshow > /dev/null
key Escape
check "...and Escape ends it" '! visible Slideshow'

# Asleep when there's nothing to do (once the cache's thumbnails are all made).
P=$($S pid)
now "the cache's thumbnails are all made before long" 'until_true "grep -aq thumbnails.done $T/run.log" 900'
$S settled
sleep 20   # (GLib's spare worker threads end after 15 s idle)
read -r u1 c1 < <(used $P)
sleep 30
read -r u2 c2 < <(used $P)
now "idle for 30 s: no processor ($((u2 - u1)) ticks), no wake-ups ($((c2 - c1)), all threads)" '[ $((u2 - u1)) -eq 0 ] && [ $((c2 - c1)) -eq 0 ]'
echo "      memory: PSS $(awk '/^Pss:/ {print $2}' /proc/$P/smaps_rollup) kB, private $(awk '/^Private/ {n += $2} END {print n}' /proc/$P/smaps_rollup) kB"
key ctrl+q
until_true "! running" 30
grep -a "frames drawn\|drawn .* after" $T/run.log | sed 's/^/      /'
echo "$pass passed, $fail failed"
[ $fail = 0 ]
