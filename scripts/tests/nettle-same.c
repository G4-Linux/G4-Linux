/* SPDX-License-Identifier: GPL-2.0-or-later */
/* nettle-same OLD.so NEW.so [HOW MANY]: does nettle with our patch give what it gives without it? For every length and place that matters, ChaCha20 with a counter that overflows, Poly1305 with the numbers that carry furthest, memxor3, CBC in place, and AES-GCM.
 * On the Mac, or with the disc's compiler and QEMU_CPU=7447a: gcc -O2 -o nettle-same scripts/tests/nettle-same.c -ldl */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { uint8_t b[8192] __attribute__((aligned(16))); } ctx;
struct lib { void (*key)(void *, const uint8_t *), (*nonce)(void *, const uint8_t *), (*counter)(void *, const uint8_t *), (*crypt)(void *, size_t, uint8_t *, const uint8_t *), (*crypt32)(void *, size_t, uint8_t *, const uint8_t *);
	void (*pkey)(void *, const uint8_t *), (*pnonce)(void *, const uint8_t *), (*pup)(void *, size_t, const uint8_t *), (*pdig)(void *, size_t, uint8_t *); void *(*xor3)(void *, const void *, const void *, size_t);
	void (*akey)(void *, const uint8_t *), (*adec)(const void *, size_t, uint8_t *, const uint8_t *); void (*cbc)(const void *, void *, size_t, uint8_t *, size_t, uint8_t *, const uint8_t *);
	void (*gkey)(void *, const uint8_t *), (*giv)(void *, size_t, const uint8_t *), (*gad)(void *, size_t, const uint8_t *), (*genc)(void *, size_t, uint8_t *, const uint8_t *), (*gdec)(void *, size_t, uint8_t *, const uint8_t *), (*gdig)(void *, size_t, uint8_t *); } L[2];
static void *sym(void *h, const char *n) { void *p = dlsym(h, n); if (!p) { printf("no %s\n", n); exit(2); } return p; }
static void load(struct lib *l, const char *f)
{
	void *h = dlopen(f, RTLD_NOW | RTLD_LOCAL); if (!h) { puts(dlerror()); exit(2); }
	l->key = sym(h, "nettle_chacha_set_key"); l->nonce = sym(h, "nettle_chacha_set_nonce"); l->counter = sym(h, "nettle_chacha_set_counter"); l->crypt = sym(h, "nettle_chacha_crypt"); l->crypt32 = sym(h, "nettle_chacha_crypt32");
	l->pkey = sym(h, "nettle_poly1305_aes_set_key"); l->pnonce = sym(h, "nettle_poly1305_aes_set_nonce"); l->pup = sym(h, "nettle_poly1305_aes_update"); l->pdig = sym(h, "nettle_poly1305_aes_digest"); l->xor3 = sym(h, "nettle_memxor3");
	l->akey = sym(h, "nettle_aes128_set_decrypt_key"); l->adec = sym(h, "nettle_aes128_decrypt"); l->cbc = sym(h, "nettle_cbc_decrypt");
	l->gkey = sym(h, "nettle_gcm_aes256_set_key"); l->giv = sym(h, "nettle_gcm_aes256_set_iv"); l->gad = sym(h, "nettle_gcm_aes256_update"); l->genc = sym(h, "nettle_gcm_aes256_encrypt"); l->gdec = sym(h, "nettle_gcm_aes256_decrypt"); l->gdig = sym(h, "nettle_gcm_aes256_digest");
}
static uint32_t s = 1; static uint32_t rnd(void) { s ^= s << 13; s ^= s >> 17; return s ^= s << 5; }
static void fill(uint8_t *p, size_t n, int how) { for (size_t i = 0; i < n; i++) p[i] = how == 1 ? 255 : how == 2 ? 0 : how == 3 ? (rnd() & 1 ? 255 : rnd() & 1 ? 0 : 0xfb + rnd() % 5) : rnd() >> 11; }
static uint8_t in[5000] __attribute__((aligned(16))), in2[5000] __attribute__((aligned(16))), out[2][5000] __attribute__((aligned(16)));
int main(int c, char **v)
{
	long bad = 0, n = 0, many = c > 3 ? atol(v[3]) : 20000; load(&L[0], v[1]); load(&L[1], v[2]);
	for (long i = 0; i < many; i++) {       /* ChaCha20 */
		uint8_t key[32], non[8], cnt[8]; fill(key, 32, 0); fill(non, 8, 0); fill(cnt, 8, rnd() % 4); if (rnd() & 1) { memset(cnt, 255, 4); cnt[0] = 256 - rnd() % 10; }
		size_t len = rnd() % (rnd() & 3 ? 700 : 3000), a = rnd() & 15, d = rnd() & 1 ? rnd() & 15 : 0, cut = len ? rnd() % len & -64 : 0; int same = rnd() & 1, w = rnd() & 1; fill(in, sizeof in, 0); ctx x[2]; if (same) d = a;
		for (int k = 0; k < 2; k++) { memset(&x[k], 0, sizeof x[k]); L[k].key(&x[k], key); L[k].nonce(&x[k], non); L[k].counter(&x[k], cnt); memset(out[k], 0x5a, sizeof out[k]); if (same) memcpy(out[k] + a, in + a, len); void (*f)(void *, size_t, uint8_t *, const uint8_t *) = w ? L[k].crypt32 : L[k].crypt; const uint8_t *from = same ? out[k] + a : in + a;
			f(&x[k], cut, out[k] + d, from); f(&x[k], len - cut, out[k] + d + cut, from + cut); }
		n++; if (memcmp(out[0], out[1], sizeof out[0]) || memcmp(&x[0], &x[1], 64)) { if (bad++ < 5) printf("ChaCha20 differs: %zu bytes, cut at %zu, places %zu and %zu, in place %d, 32-bit counter %d\n", len, cut, a, d, same, w); }
	}
	for (long i = 0; i < many * 3; i++) {   /* Poly1305 */
		uint8_t key[32], non[16], dg[2][16]; int how = rnd() % 4; fill(key, 32, rnd() % 4); fill(non, 16, rnd() % 4); size_t len = rnd() % 200, a = rnd() & 15, cut = len ? rnd() % len : 0; fill(in, 300, how); ctx x[2];
		for (int k = 0; k < 2; k++) { L[k].pkey(&x[k], key); L[k].pnonce(&x[k], non); L[k].pup(&x[k], cut, in + a); L[k].pup(&x[k], len - cut, in + a + cut); L[k].pdig(&x[k], 16, dg[k]); }
		n++; if (memcmp(dg[0], dg[1], 16)) { if (bad++ < 10) printf("Poly1305 differs: %zu bytes, cut at %zu, kind %d\n", len, cut, how); }
	}
	for (long i = 0; i < many * 2; i++) {   /* memxor3, also with a source that overlaps the start of the destination, as CBC uses it */
		size_t len = rnd() % 400, a = rnd() & 31, b = rnd() & 31, d = rnd() & 31, by = 1 + rnd() % 40; int over = rnd() % 3; fill(in, 600, 0); fill(in2, 600, 0);
		for (int k = 0; k < 2; k++) { memcpy(out[k], in2, 600); L[k].xor3(out[k] + d + by, over == 0 ? out[k] + d : in + a, over == 1 ? out[k] + d + by : in + b, len); }
		n++; if (memcmp(out[0], out[1], 600)) { if (bad++ < 15) printf("memxor3 differs: %zu bytes, places %zu %zu %zu, overlap %d by %zu\n", len, a, b, d, over, by); }
	}
	for (long i = 0; i < many / 4; i++) {   /* CBC in place */
		uint8_t key[16], iv[2][16]; fill(key, 16, 0); fill(iv[0], 16, 0); memcpy(iv[1], iv[0], 16); size_t len = (rnd() % 100) * 16, a = rnd() & 15; fill(in, 2000, 0);
		for (int k = 0; k < 2; k++) { ctx x; memcpy(out[k], in, 2000); L[k].akey(&x, key); L[k].cbc(&x, (void *)L[k].adec, 16, iv[k], len, out[k] + a, out[k] + a); }
		n++; if (memcmp(out[0], out[1], 2000) || memcmp(iv[0], iv[1], 16)) { if (bad++ < 20) printf("CBC differs: %zu bytes at %zu\n", len, a); }
	}
	for (long i = 0; i < many / 2; i++) {   /* AES-GCM, with its state at any place that 8 divides, and moved to another halfway */
		uint8_t key[32], iv[20], dg[2][16]; fill(key, 32, rnd() % 4); fill(iv, 20, rnd() % 4); size_t len = rnd() % (rnd() & 3 ? 700 : 3000), ad = rnd() % (rnd() & 1 ? 20 : 600), a = rnd() & 15, d = rnd() & 1 ? rnd() & 15 : 0, cut = len ? rnd() % len & -16 : 0, il = rnd() & 3 ? 12 : 1 + rnd() % 20, p1 = rnd() & 8, p2 = rnd() & 8; int dec = rnd() & 1; fill(in, sizeof in, rnd() % 4); fill(in2, 600, 0); static ctx x, y;
		for (int k = 0; k < 2; k++) { memset(out[k], 0x5a, sizeof out[k]); uint8_t *g = x.b + p1, *h = y.b + p2; L[k].gkey(g, key); L[k].giv(g, il, iv); L[k].gad(g, ad, in2); (dec ? L[k].gdec : L[k].genc)(g, cut, out[k] + d, in + a); memcpy(h, g, 8000); memset(g, 1, 8000); (dec ? L[k].gdec : L[k].genc)(h, len - cut, out[k] + d + cut, in + a + cut); L[k].gdig(h, 16, dg[k]); }
		n++; if (memcmp(out[0], out[1], sizeof out[0]) || memcmp(dg[0], dg[1], 16)) { if (bad++ < 25) printf("AES-GCM differs: %zu bytes, %zu more, cut at %zu, places %zu and %zu: %s\n", len, ad, cut, a, d, memcmp(dg[0], dg[1], 16) ? "the sum" : "the text"); }
	}
	printf("%ld cases, %ld differ\n", n, bad); return bad != 0;
}
