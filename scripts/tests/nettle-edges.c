/* SPDX-License-Identifier: GPL-2.0-or-later */
/* nettle-edges OLD.so NEW.so [N]: the patched functions at every place in memory. Source, destination and key at every offset from 0 to 15,
 * the context at both places that its alignment allows, in place, memxor3 overlapping as CBC uses it; and each of them once more right
 * before an inaccessible page and right after one, so that reading or writing a byte beyond either end stops the program. Bytes around the
 * destination must stay as they were. N: only every Nth length, which is quicker. OLD, in ordinary memory, gives what is right.
 * Built with the disc's compiler: gcc -O2 -o nettle-edges scripts/tests/nettle-edges.c -ldl   (nettle's headers only for the sizes of its contexts) */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <nettle/aes.h>
#include <nettle/chacha.h>
#include <nettle/chacha-poly1305.h>
#include <nettle/gcm.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

typedef void crypt_f(void *, size_t, uint8_t *, const uint8_t *);
typedef void key_f(void *, const uint8_t *);
struct lib {
	key_f *ckey, *cnonce, *akey128, *akey256, *adkey128, *g128key, *g256key;
	crypt_f *cenc, *cdec, *ccrypt, *ccrypt32, *g128enc, *g128dec, *g256enc, *g256dec;
	void (*cup)(void *, size_t, const uint8_t *), (*cdig)(void *, size_t, uint8_t *), (*cset)(void *, const uint8_t *);
	void (*aenc128)(const void *, size_t, uint8_t *, const uint8_t *), (*aenc256)(const void *, size_t, uint8_t *, const uint8_t *), (*adec128)(const void *, size_t, uint8_t *, const uint8_t *);
	void (*g128iv)(void *, size_t, const uint8_t *), (*g256iv)(void *, size_t, const uint8_t *), (*g128ad)(void *, size_t, const uint8_t *), (*g256ad)(void *, size_t, const uint8_t *);
	void (*g128dig)(void *, size_t, uint8_t *), (*g256dig)(void *, size_t, uint8_t *);
	void *(*xor)(void *, const void *, size_t), *(*xor3)(void *, const void *, const void *, size_t);
	void (*cbc)(const void *, void *, size_t, uint8_t *, size_t, uint8_t *, const uint8_t *);
} L[2];
static void *sym(void *h, const char *n) { void *p = dlsym(h, n); if (!p) { printf("no %s\n", n); exit(2); } return p; }
static void load(struct lib *l, const char *f)
{
	void *h = dlopen(f, RTLD_NOW | RTLD_LOCAL); if (!h) { puts(dlerror()); exit(2); }
	l->ckey = sym(h, "nettle_chacha_poly1305_set_key"); l->cnonce = sym(h, "nettle_chacha_poly1305_set_nonce"); l->cup = sym(h, "nettle_chacha_poly1305_update");
	l->cenc = sym(h, "nettle_chacha_poly1305_encrypt"); l->cdec = sym(h, "nettle_chacha_poly1305_decrypt"); l->cdig = sym(h, "nettle_chacha_poly1305_digest");
	l->cset = sym(h, "nettle_chacha_set_key"); l->ccrypt = sym(h, "nettle_chacha_crypt"); l->ccrypt32 = sym(h, "nettle_chacha_crypt32");
	l->akey128 = sym(h, "nettle_aes128_set_encrypt_key"); l->akey256 = sym(h, "nettle_aes256_set_encrypt_key"); l->adkey128 = sym(h, "nettle_aes128_set_decrypt_key");
	l->aenc128 = sym(h, "nettle_aes128_encrypt"); l->aenc256 = sym(h, "nettle_aes256_encrypt"); l->adec128 = sym(h, "nettle_aes128_decrypt");
	l->g128key = sym(h, "nettle_gcm_aes128_set_key"); l->g128iv = sym(h, "nettle_gcm_aes128_set_iv"); l->g128ad = sym(h, "nettle_gcm_aes128_update");
	l->g128enc = sym(h, "nettle_gcm_aes128_encrypt"); l->g128dec = sym(h, "nettle_gcm_aes128_decrypt"); l->g128dig = sym(h, "nettle_gcm_aes128_digest");
	l->g256key = sym(h, "nettle_gcm_aes256_set_key"); l->g256iv = sym(h, "nettle_gcm_aes256_set_iv"); l->g256ad = sym(h, "nettle_gcm_aes256_update");
	l->g256enc = sym(h, "nettle_gcm_aes256_encrypt"); l->g256dec = sym(h, "nettle_gcm_aes256_decrypt"); l->g256dig = sym(h, "nettle_gcm_aes256_digest");
	l->xor = sym(h, "nettle_memxor"); l->xor3 = sym(h, "nettle_memxor3"); l->cbc = sym(h, "nettle_cbc_decrypt");
}
static uint32_t s = 1; static uint32_t rnd(void) { s ^= s << 13; s ^= s >> 17; return s ^= s << 5; }
static void fill(uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) p[i] = rnd() >> 11; }

/* Memory with an inaccessible page on both sides. at(n, 1): n bytes that end where the page after begins; at(n, 0): n bytes that begin
 * where the page before ends. Each area has its own pages. */
#define PG 4096
#define ROOM (8 * PG)
static uint8_t *area[4];
static void areas(void)
{
	for (int i = 0; i < 4; i++) {
		uint8_t *m = mmap(NULL, ROOM + 2 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (m == MAP_FAILED || mprotect(m, PG, PROT_NONE) || mprotect(m + PG + ROOM, PG, PROT_NONE)) { perror("mmap"); exit(2); }
		area[i] = m + PG;
	}
}
static uint8_t *at(int i, size_t n, int end) { return end ? area[i] + ROOM - n : area[i]; }
static const char *now = "";
static int lib_now;
static void stop(int sig, siginfo_t *si, void *u) { char b[600]; ucontext_t *uc = u; unsigned long pc = uc->uc_mcontext.uc_regs->gregs[32]; Dl_info d; const char *fn = "?", *fo = "?"; unsigned long off = 0; if (dladdr((void *)pc, &d)) { fn = d.dli_sname ? d.dli_sname : "?"; fo = d.dli_fname; off = pc - (unsigned long)d.dli_fbase; } uintptr_t x = (uintptr_t)si->si_addr; int w = -1; for (int i = 0; i < 4; i++) if (x + PG >= (uintptr_t)area[i] && x < (uintptr_t)area[i] + ROOM + PG) w = i;
	int n = snprintf(b, sizeof b, "STOPPED by signal %d at %p (area %d, %ld from its start) with %s, in %s: a byte beyond the area was read or written\n  by the instruction at %s+%#lx (%s)\n", sig, si->si_addr, w, w < 0 ? 0L : (long)(x - (uintptr_t)area[w < 0 ? 0 : w]), lib_now ? "NEW" : "OLD", now, fo, off, fn); write(1, b, n); _exit(3); }

static long cases, bad;
static void differs(const char *what) { if (bad++ < 40) printf("WRONG %s\n", what); }
static const size_t big[] = { 511, 512, 513, 1023, 1024, 1025, 4095, 4096, 4097, 16383, 16384, 16385, 6 * PG };
#define NLEN (301 + sizeof big / sizeof *big)
static size_t len_(int i) { return i < 301 ? (size_t)i : big[i - 301]; }

/* the AEADs and the ciphers through one door: which (0 ChaCha20-Poly1305, 1 GCM-AES128, 2 GCM-AES256, 3 ChaCha20, 4 ChaCha20 with a 32-bit
 * counter, 5 AES-128, 6 AES-256), dec, the context's place, key, nonce, aad and its length, text; the tag into tag */
static uint8_t ctxmem[2][2 * PG] __attribute__((aligned(16)));
static const size_t ctxsize[] = { sizeof(struct chacha_poly1305_ctx), sizeof(struct gcm_aes128_ctx), sizeof(struct gcm_aes256_ctx), sizeof(struct chacha_ctx), sizeof(struct chacha_ctx), sizeof(struct aes128_ctx), sizeof(struct aes256_ctx) };
/* all offsets for these lengths, a few for the others */
static int fully(size_t n) { return n <= 67 || n == 95 || n == 96 || n == 97 || n == 127 || n == 128 || n == 129 || n == 191 || n == 192 || n == 193 || n == 255 || n == 256 || n == 257 || n == 300; }
static void run(int k, int which, int dec, uint8_t *ctx, const uint8_t *key, const uint8_t *non, const uint8_t *aad, size_t al, size_t n, uint8_t *dst, const uint8_t *src, uint8_t *tag)
{
	struct lib *l = &L[k];
	switch (which) {
	case 0: l->ckey(ctx, key); l->cnonce(ctx, non); l->cup(ctx, al, aad); (dec ? l->cdec : l->cenc)(ctx, n, dst, src); l->cdig(ctx, 16, tag); break;
	case 1: l->g128key(ctx, key); l->g128iv(ctx, 12, non); l->g128ad(ctx, al, aad); (dec ? l->g128dec : l->g128enc)(ctx, n, dst, src); l->g128dig(ctx, 16, tag); break;
	case 2: l->g256key(ctx, key); l->g256iv(ctx, 12, non); l->g256ad(ctx, al, aad); (dec ? l->g256dec : l->g256enc)(ctx, n, dst, src); l->g256dig(ctx, 16, tag); break;
	case 3: case 4: { uint8_t nc[16] = { 0 }; memcpy(nc, non, 12); l->cset(ctx, key); memcpy(ctx + 48, nc, 16); if (which == 4) memset(ctx + 48, 0xff, 4); (which == 3 ? l->ccrypt : l->ccrypt32)(ctx, n, dst, src); memset(tag, 0, 16); break; }
	case 5: l->akey128(ctx, key); l->aenc128(ctx, n & ~(size_t)15, dst, src); memset(tag, 0, 16); break;
	case 6: l->akey256(ctx, key); l->aenc256(ctx, n & ~(size_t)15, dst, src); memset(tag, 0, 16); break;
	}
}
static const char *names[] = { "ChaCha20-Poly1305", "GCM-AES128", "GCM-AES256", "ChaCha20", "ChaCha20 32-bit counter", "AES-128", "AES-256" };

int main(int c, char **v)
{
	if (c < 3) { fprintf(stderr, "nettle-edges OLD.so NEW.so [N]\n"); return 2; }
	int step = c > 3 && atoi(v[3]) > 1 ? atoi(v[3]) : 1;
	load(&L[0], v[1]); load(&L[1], v[2]); areas(); struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = stop; sa.sa_flags = SA_SIGINFO; sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL);
	static uint8_t text[6 * PG + 64], aad[200], want[6 * PG + 64]; uint8_t key[32], non[12], wt[16], gt[16]; char what[300];
	fill(text, sizeof text); fill(aad, sizeof aad); fill(key, 32); fill(non, 12);
	for (int which = 0; which < 7; which++)
		for (int dec = 0; dec < 1 + (which < 3); dec++)
			for (int li = 0; li < (int)NLEN; li += step) {
				size_t n = len_(li), al = which < 3 ? (size_t)(rnd() % 3 == 0 ? 0 : rnd() % 200) : 0;
				if (which >= 5 && (n & 15)) continue;
				run(0, which, dec, ctxmem[0], key, non, aad, al, n, want, text, wt);
				/* every offset of source and destination (for long texts a few), the context at both places, the key at each offset */
				for (int os = 0; os < 16; os++)
					for (int od = 0; od < 16; od++) {
						if (!fully(n) && (os % 5 || od % 7)) continue;
						int ko = (os + od) & 15, co = (os ^ od) & 8; uint8_t *src = area[0] + os, *dst = area[1] + od, *k_ = area[2] + 64 + ko;
						memcpy(src, text, n); memcpy(k_, key, 32); memset(dst - od, 0x5a, n + od + 32);
						snprintf(what, sizeof what, "%s%s, %zu bytes, %zu more, offsets %d %d, key %d, context %d", names[which], dec ? " decrypting" : "", n, al, os, od, ko, co); now = what;
						for (int k = 0; k < 2; k++) { lib_now = k;
							memset(dst - od, 0x5a, n + od + 32); run(k, which, dec, ctxmem[1] + co, k_, non, aad, al, n, dst, src, gt); cases++;
							size_t m = which >= 5 ? n & ~(size_t)15 : n; int ok = !memcmp(dst, want, m) && !memcmp(gt, wt, 16);
							for (size_t i = 0; i < (size_t)od; i++) ok &= (dst - od)[i] == 0x5a;
							for (size_t i = m; i < m + 32; i++) ok &= dst[i] == 0x5a;
							if (!ok) { char b[400]; snprintf(b, sizeof b, "%s with %s", what, k ? "NEW" : "OLD"); differs(b); }
						}
					}
				/* right before and right after an inaccessible page: text, destination, key and context */
				for (int end = 0; end < 2; end++)
					for (int inplace = 0; inplace < 2; inplace++) {
						uint8_t *src = at(0, n, end), *dst = inplace ? src : at(1, n, end), *k_ = at(2, which == 1 || which == 5 ? 16 : 32, end), *cx = at(3, ctxsize[which], end);
						snprintf(what, sizeof what, "%s%s, %zu bytes, %zu more, next to the page %s, %s", names[which], dec ? " decrypting" : "", n, al, end ? "after" : "before", inplace ? "in place" : "apart"); now = what;
						memcpy(src, text, n); memcpy(k_, key, which == 1 || which == 5 ? 16 : 32);
						for (int k = 0; k < 2; k++) { lib_now = k;
							memcpy(src, text, n); run(k, which, dec, cx, k_, non, aad, al, n, dst, src, gt); cases++;
							size_t m = which >= 5 ? n & ~(size_t)15 : n;
							if (memcmp(dst, want, m) || memcmp(gt, wt, 16)) { char b[400]; snprintf(b, sizeof b, "%s with %s", what, k ? "NEW" : "OLD"); differs(b); }
						}
					}
			}
	/* memxor and memxor3: every offset, next to the pages, and memxor3 with a source overlapping the start of the destination, as CBC does it */
	for (int li = 0; li < (int)NLEN; li++) {
		size_t n = len_(li); if (n > 2 * PG) continue;
		for (int oa = 0; oa < 16; oa++) for (int ob = 0; ob < 16; ob += (n > 300 ? 5 : 1)) for (int od = 0; od < 16; od += (n > 300 ? 3 : 1)) {
			uint8_t *a = area[0] + oa, *b = area[2] + ob, *d = area[1] + od; static uint8_t ref[3 * PG];
			memcpy(a, text, n); memcpy(b, text + 77, n);
			snprintf(what, sizeof what, "memxor3, %zu bytes, offsets %d %d %d", n, oa, ob, od); now = what;
			for (int k = 0; k < 2; k++) { lib_now = k; memset(d - od, 0x5a, n + od + 32); L[k].xor3(d, a, b, n); cases++; if (!k) memcpy(ref, d - od, n + od + 32); else if (memcmp(ref, d - od, n + od + 32)) differs(what); }
			snprintf(what, sizeof what, "memxor, %zu bytes, offsets %d %d", n, oa, od); now = what;
			for (int k = 0; k < 2; k++) { lib_now = k; memset(d - od, 0x5a, od + 32); memset(d + n, 0x5a, 32); memcpy(d, text + 5, n); L[k].xor(d, a, n); cases++; if (!k) memcpy(ref, d - od, n + od + 32); else if (memcmp(ref, d - od, n + od + 32)) differs(what); }
			if (oa == 0) for (size_t by = 1; by <= 48; by += (n > 300 ? 7 : 1)) {   /* b is the destination by bytes lower; a apart */
				snprintf(what, sizeof what, "memxor3 overlapping, %zu bytes, the destination %zu higher, offsets %d %d", n, by, ob, od); now = what;
				for (int k = 0; k < 2; k++) { lib_now = k; uint8_t *base = area[1] + od; memcpy(base, text + 3, n + by + 16); L[k].xor3(base + by, a, base, n); cases++; if (!k) memcpy(ref, base, n + by + 16); else if (memcmp(ref, base, n + by + 16)) differs(what); }
			}
		}
		for (int end = 0; end < 2; end++) {
			uint8_t *a = at(0, n, end), *b = at(2, n, end), *d = at(1, n, end); static uint8_t ref[3 * PG];
			memcpy(a, text, n); memcpy(b, text + 77, n); snprintf(what, sizeof what, "memxor3 and memxor, %zu bytes, next to the page %s", n, end ? "after" : "before"); now = what;
			for (int k = 0; k < 2; k++) { lib_now = k; L[k].xor3(d, a, b, n); cases++; if (!k) memcpy(ref, d, n); else if (memcmp(ref, d, n)) differs(what); }
			for (int k = 0; k < 2; k++) { lib_now = k; memcpy(d, text + 9, n); L[k].xor(d, a, n); cases++; if (!k) memcpy(ref, d, n); else if (memcmp(ref, d, n)) differs(what); }
		}
	}
	/* CBC decryption in place, which uses memxor3 overlapping, at every offset and next to the pages */
	for (int li = 0; li < (int)NLEN; li++) {
		size_t n = len_(li); if (n & 15 || n > 2 * PG) continue;
		for (int o = 0; o < 18; o++) {
			uint8_t *d = o < 16 ? area[1] + o : at(1, n, o - 16), iv[2][16], ref[2 * PG + 16]; memset(iv, 7, sizeof iv);
			snprintf(what, sizeof what, "CBC in place, %zu bytes, %s %d", n, o < 16 ? "offset" : "next to the page", o < 16 ? o : o - 16); now = what;
			for (int k = 0; k < 2; k++) { lib_now = k; uint8_t cx[512] __attribute__((aligned(16))); L[k].adkey128(cx, key); memcpy(d, text, n); L[k].cbc(cx, (void *)L[k].adec128, 16, iv[k], n, d, d); cases++; if (!k) memcpy(ref, d, n); else if (memcmp(ref, d, n) || memcmp(iv[0], iv[1], 16)) differs(what); }
		}
	}
	printf("%ld cases, %ld wrong, nothing read or written beyond an area\n", cases, bad);
	return bad != 0;
}
