#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The start-up screen's picture for the launch page: splash/'s own drawing, at 2x, part of the way through filling
# with colour, with its words -> out/site27/shots/detail/boot-light.png; and, if this source has the shut-down screen,
# that one, part of the way through emptying -> shutdown-light.png. In the forge VM:
#   bin/forge run site/tasman/tools/boot-still.sh [ACCENT]     (blue, purple...; none: the pāua it starts with)
set -eu
. "$(dirname "$0")/repo.sh"      # (REPO)
SRC=${G4SITE_SRC:-$REPO}
D=${G4SITE_WORK:-$HOME/work/site27}/splash
FONT=${G4SITE_ROOT:-$HOME/work/site27/root}/usr/share/fonts/inter/Inter-Regular.ttf
OUT=${G4SITE_DETAIL:-$REPO/out/site27/shots/detail}
rm -rf "${D:?}" && cp -a $SRC/splash $D && cd $D
make -s words.h OS_RELEASE=$SRC/branding/system/os-release FONT=$FONT
echo "${1:-none}" > colour
cat > still.c <<'C'
#define SPLASH_TEST
#include "g4-splash.c"
int main(void)
{
	W = 2048; H = 1536; bpp = 32;
	var.red = (struct fb_bitfield){16, 8, 0}; var.green = (struct fb_bitfield){8, 8, 0}; var.blue = (struct fb_bitfield){0, 8, 0};
	fix.line_length = W * 4;
	fb = calloc((size_t)W * H, 4);
	choose_colours("colour");
	rasterise(); make_words(); draw_all();
	draw_columns(0, LW, 0.66 * LW); draw_words(256);
	printf("P6\n%d %d\n255\n", W, H);
	for (int i = 0; i < W * H; i++) {
		uint32_t v = ((uint32_t *)fb)[i];
		putchar(v >> 16 & 255); putchar(v >> 8 & 255); putchar(v & 255);
	}
	return 0;
}
C
gcc -O2 -w -o still still.c -lm && ./still > still.ppm && mkdir -p $OUT && convert still.ppm $OUT/boot-light.png && echo "detail/boot-light.png"
echo "448 418 1152 720" > $OUT/boot.geo
if [ -f g4-splash-down.c ]; then
	make -s down.h OS_RELEASE=$SRC/branding/system/os-release FONT=$FONT
	cat > still-down.c <<'C'
#define DOWN_TEST
#include "g4-splash-down.c"
int main(void)
{
	W = 2048; H = 1536; bpp = 32;
	var.red = (struct fb_bitfield){16, 8, 0}; var.green = (struct fb_bitfield){8, 8, 0}; var.blue = (struct fb_bitfield){0, 8, 0};
	fix.line_length = W * 4;
	fb = calloc((size_t)W * H, 4);
	choose_colours("colour");
	rasterise(); make_lines(); draw_all();
	draw_columns(0, LW, 0.28 * LW); draw_foot(0.28);
	printf("P6\n%d %d\n255\n", W, H);
	for (int i = 0; i < W * H; i++) {
		uint32_t v = ((uint32_t *)fb)[i];
		putchar(v >> 16 & 255); putchar(v >> 8 & 255); putchar(v & 255);
	}
	return 0;
}
C
	gcc -O2 -w -o still-down still-down.c -lm && ./still-down > down.ppm && convert down.ppm $OUT/shutdown-light.png && echo "detail/shutdown-light.png"
	echo "448 418 1152 720" > $OUT/shutdown.geo
fi
cd / && rm -rf "${D:?}"
