/* SPDX-License-Identifier: GPL-2.0-or-later */
/* pictures FROM TO: makes a picture for each number, encodes it with settings that follow from the number, and decodes it
 * in many ways: all modes, whole and in pieces, cropped, scaled, upside down, dithered, with threads, damaged and cut off.
 * Prints sums of all that was written, so that two builds of libwebp can be compared: see ../webp-altivec.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <webp/decode.h>
#include <webp/encode.h>
static uint32_t seed; static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static int pick(int n) { return rnd() % n; }
static uint32_t sum(uint32_t x, const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) x = (x ^ p[i]) * 16777619u; return x; }
static uint32_t all = 2166136261u; static int n_ok, n_err;
static void decode(const uint8_t *p, size_t n, int w, int h, int m)
{
	WebPDecoderConfig k; WebPInitDecoderConfig(&k); int ow = w, oh = h, how = pick(8);
	if (how == 1 && w > 2 && h > 2) { k.options.use_cropping = 1; k.options.crop_left = pick(w / 2); k.options.crop_top = pick(h / 2); ow = k.options.crop_width = 1 + pick(w / 2); oh = k.options.crop_height = 1 + pick(h / 2); }
	if (how == 2) { k.options.use_scaling = 1; ow = k.options.scaled_width = 1 + pick(w * 2); oh = k.options.scaled_height = 1 + pick(h * 2); }
	if (how == 3) k.options.flip = 1; if (how == 4) k.options.no_fancy_upsampling = 1; if (how == 5) { k.options.dithering_strength = pick(101); k.options.alpha_dithering_strength = pick(101); } if (how == 6) k.options.bypass_filtering = 1; k.options.use_threads = pick(3) == 0;
	int b = m == MODE_RGB || m == MODE_BGR ? 3 : m == MODE_RGBA_4444 || m == MODE_RGB_565 || m == MODE_rgbA_4444 ? 2 : 4, st = ow * b + (b == 4 ? 4 * pick(5) : pick(9)), off = b == 4 ? 4 * pick(4) : b == 2 ? 2 * pick(8) : pick(16); size_t sz = (size_t)st * oh + 32; uint8_t *base = aligned_alloc(16, (sz + 15) & ~15), *o = base + off; memset(base, 0x5a, sz);
	k.output.colorspace = m; int yuv = m >= MODE_YUV;
	if (!yuv) { k.output.is_external_memory = 1; k.output.u.RGBA.rgba = o; k.output.u.RGBA.stride = st; k.output.u.RGBA.size = (size_t)st * oh; }
	int r, step = pick(2) ? 0 : 1 + pick(3000);
	if (!step) r = WebPDecode(p, n, &k); else { WebPIDecoder *d = WebPIDecode(NULL, 0, &k); r = VP8_STATUS_OUT_OF_MEMORY; if (d) { size_t a = 0; do { a = a + step < n ? a + step : n; r = WebPIUpdate(d, p, a); } while (r == VP8_STATUS_SUSPENDED && a < n); WebPIDelete(d); } }
	if (r) n_err++; else n_ok++; uint32_t s = sum(r + 1, base, sz); free(base);
	if (yuv && !r && k.output.u.YUVA.y) for (int y = 0; y < k.output.height; y++) s = sum(s, k.output.u.YUVA.y + y * k.output.u.YUVA.y_stride, k.output.width);
	WebPFreeDecBuffer(&k.output); all = (all ^ s) * 16777619u;
}
int main(int c, char **v)
{
	(void)c; for (int q = atoi(v[1]); q < atoi(v[2]); q++) {
		seed = q * 2654435761u + 77; for (int i = 0; i < 5; i++) rnd(); int w = 1 + pick(q % 7 == 0 ? 700 : 90), h = 1 + pick(q % 7 == 0 ? 300 : 90), kind = pick(5); uint32_t *px = malloc(4 * w * h); int cx = pick(w), cy = pick(h), f = 1 + pick(9), al = pick(3);
		for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { int d = (x - cx) * (x - cx) + (y - cy) * (y - cy); uint32_t r = kind == 0 ? rnd() : kind == 1 ? x * 255 / w : kind == 2 ? (d >> 4) : kind == 3 ? ((x / f + y / f) & 1 ? 240 : 16) + pick(8) : x * f + y * 3 + pick(20), g = kind == 0 ? rnd() : kind == 3 ? r ^ 0x30 : r / 2 + y * 255 / h, b = kind == 0 ? rnd() : 255 - r / 3 - g / 5, a = al == 0 ? 255 : al == 1 ? (d < w * h / 8 ? 255 : d < w * h / 5 ? 128 + pick(9) : 0) : (x * 255 / w) & 255; px[y * w + x] = a << 24 | (r & 255) << 16 | (g & 255) << 8 | (b & 255); }
		WebPConfig e; WebPConfigInit(&e); e.lossless = pick(3) == 0; e.quality = pick(101); e.method = pick(5); e.filter_strength = pick(101); e.filter_type = pick(2); e.filter_sharpness = pick(8); e.segments = 1 + pick(4); e.partitions = pick(4); e.alpha_filtering = pick(3); e.alpha_compression = pick(4) != 0; e.alpha_quality = pick(2) ? 100 : pick(101); e.near_lossless = pick(2) ? 100 : pick(101); e.autofilter = pick(4) == 0; if (e.lossless && pick(2)) e.exact = 1;
		WebPPicture p; WebPPictureInit(&p); p.width = w; p.height = h; p.use_argb = 1;
		WebPPictureAlloc(&p); for (int y = 0; y < h; y++) memcpy(p.argb + y * p.argb_stride, px + y * w, 4 * w);
		WebPMemoryWriter m; WebPMemoryWriterInit(&m); p.writer = WebPMemoryWrite; p.custom_ptr = &m; if (!WebPEncode(&e, &p)) { printf("%d: not encoded, %d\n", q, p.error_code); return 1; } WebPPictureFree(&p); free(px);
		all = 2166136261u; n_ok = n_err = 0; uint32_t enc = sum(1, m.mem, m.size); for (int i = 0; i < 13; i++) decode(m.mem, m.size, w, h, i); int good = n_ok; uint32_t a = all;
		uint8_t *bad = malloc(m.size); for (int i = 0; i < 6; i++) { size_t n = m.size; memcpy(bad, m.mem, n); if (i < 2) n = 30 + pick(n - 29 > 0 ? (int)n - 29 : 1); else for (int j = 0; j < 1 + i; j++) if (n > 40) bad[34 + pick(n - 34)] = rnd(); if (n > m.size) n = m.size; int gw, gh; if (WebPGetInfo(bad, n, &gw, &gh) && gw == w && gh == h) decode(bad, n, w, h, i == 0 ? MODE_rgbA : pick(11)); }
		printf("%d %dx%d lossless=%d file %u %08x decoded %d %08x damaged %d+%d %08x\n", q, w, h, e.lossless, (unsigned)m.size, enc, good, a, n_ok - good, n_err, all); free(bad); WebPMemoryWriterClear(&m);
	}
	return 0;
}
