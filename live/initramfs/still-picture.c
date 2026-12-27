/* SPDX-License-Identifier: GPL-2.0-or-later */
/* still-picture WIDTH HEIGHT > FILE.ppm: the G4 in grey as g4-splash --still draws it on a screen of that size, by the
 * same code, as a picture. For the live CD's first program (forge/initramfs.sh): its BusyBox puts the picture on the
 * screen, and the disc needs no program of its own for that. Runs where the disc is made. */
#define SPLASH_TEST
#define NO_WORDS
#include "../../splash/g4-splash.c"

int main(int argc, char **argv)
{
	W = argc == 3 ? atoi(argv[1]) : 0;
	H = argc == 3 ? atoi(argv[2]) : 0;
	if (W < 320 || H < 240) {
		fprintf(stderr, "usage: still-picture WIDTH HEIGHT > FILE.ppm\n");
		return 2;
	}
	bpp = 32;
	var.red.offset = 16, var.green.offset = 8, var.blue.offset = 0;
	var.red.length = var.green.length = var.blue.length = 8;
	fix.line_length = W * 4;
	if (!(fb = calloc(H, fix.line_length)))
		return 1;
	choose_colours("/dev/null");    /* (the disc's own: nobody has chosen a colour yet) */
	draw_afresh(0);
	printf("P6\n%d %d\n255\n", W, H);
	for (int i = 0; i < W * H; i++) {
		uint32_t v = ((uint32_t *)fb)[i];
		putchar(v >> 16 & 255), putchar(v >> 8 & 255), putchar(v & 255);
	}
	return fflush(stdout) ? 1 : 0;
}
