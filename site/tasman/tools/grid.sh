#!/bin/bash
# Half-size copies of 2x captures with a grid every 100 capture pixels (labelled every 200),
# to read crop boxes from: out/site27/shots/grid/NAME.png. (Working copies: never on the page.)
. "$(dirname "$0")/repo.sh"
cd "$REPO/out/site27/shots"
mkdir -p grid
for n in "$@"; do
	src=raw/$n.png; [ -f $src ] || src=detail/$n.png
	read w h < <(identify -format "%w %h" $src)
	d=""
	for ((x=100; x<w; x+=100)); do c=$([ $((x % 200)) = 0 ] && echo "rgba(255,0,0,0.55)" || echo "rgba(255,0,0,0.2)"); d="$d line $((x/2)),0 $((x/2)),$h"; done
	for ((y=100; y<h; y+=100)); do d="$d line 0,$((y/2)) $w,$((y/2))"; done
	t=""
	for ((x=200; x<w; x+=200)); do t="$t text $((x/2+2)),12 '$x'"; done
	for ((y=200; y<h; y+=200)); do t="$t text 2,$((y/2-2)) '$y'"; done
	convert $src -resize 50% -stroke 'rgba(255,0,0,0.35)' -strokewidth 1 -draw "$d" -stroke none -fill red -pointsize 11 -draw "$t" grid/$n.png
done
echo done
