/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Archive: the classic Mac's formats, read whole from a file. */
#include "macarc.c"
#include "outside.h"

/* Most of what changes is thrown out by a checksum before it is read: put the headers'
 * right, in three of four. */
static void put_right(uint8_t *p, size_t n)
{
	if (is_sit(p, n) || (n > 22 && !memcmp(p, "SIT!", 4))) {
		for (size_t at = 22; at + 112 <= n;) {
			uint8_t *h = p + at;
			put16(h + 110, crc16_arc(0, h, 110));
			at += 112;
			if (!((h[0] | h[1]) & 0x20)) {
				uint64_t go = (uint64_t)be32(h + 92) + be32(h + 96);
				if (go > n)
					break;
				at += go;
			}
		}
	} else if (n > 8 && p[0] == 1) {
		uint32_t off = be32(p + 4);
		if (off < 8 || (uint64_t)off + 7 > n)
			return;
		size_t at = off + 7 + p[off + 6];
		for (int i = be16(p + off + 4); i > 0 && at < n; i--)
			at += 1 + (p[at] & 0x7f) + ((p[at] & 0x80) ? 2 : 45);
		if (at <= n)
			put32(p + off, ~crc32_ieee(0, p + off + 4, at - off - 4));
	}
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	outside_begin("mac");
	g_autofree char *f = g_build_filename(sandbox, "in.cpt", NULL);
	g_autofree uint8_t *d = g_memdup2(data, size);
	if (size && (data[size - 1] & 3))
		put_right(d, size);
	if (!g_file_set_contents(f, (const char *)d, size, NULL))
		return 0;
	(void)macarc_recognise(f);
	(void)macarc_is_stuffit_x(f);
	g_autofree char *reason = NULL, *warning = NULL;
	macarc_expand(f, inside, NULL, &reason, &warning);
	unlink(f);
	outside_check();
	return 0;
}
