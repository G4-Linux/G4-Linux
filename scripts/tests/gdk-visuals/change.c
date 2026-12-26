/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For gdk-visuals.sh, by LD_PRELOAD: the X server's answer about visuals, changed on its way in, for GDK and for Mesa alike: by chance (CHANGE=seed and
 * the visual's number) some take several samples a point or are slow. Mesa's driver has none like that and leaves them out; GDK has to pass them over. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <X11/Xlibint.h>

int _XRead(Display *d, char *data, long size)
{
	static int (*real)(Display *, char *, long);
	const char *e = getenv("CHANGE");
	uint32_t *w = (uint32_t *)data; long n = size / 4, tag = -1, row;
	if (!real) *(void **)&real = dlsym(RTLD_NEXT, "_XRead");
	int r = real(d, data, size);
	for (long i = 18; e && i + 1 < n && tag < 0; i += 2) if (w[i] == 100000) tag = i;       /* GLX_SAMPLE_BUFFERS, in the first one */
	if (tag < 0 || w[1] > 5) return r;                        /* (w[1]: X's class of the visual) */
	for (row = tag + 2; row < n - 1 && w[row] != 100000; row++) ;
	row = row < n - 1 ? row - tag : n;                        /* from one visual to the next; Mesa reads one at a time */
	for (long at = 0; at + row <= n; at += row) {
		uint32_t *p = w + at, h = (p[0] * 2654435761u) ^ (atoi(e) * 40503u); h ^= h >> 13; h *= 1540483477u; h ^= h >> 15;
		if (h % 3 == 0) p[tag + 1] = 1;
		if (h / 3 % 3 == 0) for (long j = 18; j + 1 < row; j += 2) if (p[j] == 0x20) p[j + 1] = 0x8001;
	}
	return r;
}
