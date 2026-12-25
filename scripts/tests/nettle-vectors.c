/* SPDX-License-Identifier: GPL-2.0-or-later */
/* nettle-vectors VECTORS: AES-GCM and ChaCha20-Poly1305 against test vectors that others made, through nettle itself and through
 * GnuTLS's AEAD functions, as the Browser's connections use them. Every valid vector must give its text and its tag, every invalid
 * one must be refused; GnuTLS must refuse what it doesn't take (other nonce sizes) and accept nothing wrong.
 * VECTORS has a line for each:  ALG KEY IV AAD PT CT TAG RESULT WHERE  in hex, "-" for nothing, ALG gcm or chacha, RESULT valid or invalid
 * (scripts/tests/nettle-vectors.py makes it from NIST's CAVP files, Project Wycheproof's and RFC 8439).
 * Built with the disc's compiler: gcc -O2 -o nettle-vectors scripts/tests/nettle-vectors.c -lnettle -lgnutls
 * Which nettle it uses is up to LD_LIBRARY_PATH; it says which one at the start. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <gnutls/gnutls.h>
#include <gnutls/crypto.h>
#include <nettle/chacha-poly1305.h>
#include <nettle/gcm.h>
#include <nettle/memops.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t unhex(const char *s, uint8_t **out)
{
	size_t n = strcmp(s, "-") ? strlen(s) / 2 : 0; uint8_t *b = malloc(n + 16);
	for (size_t i = 0; i < n; i++) sscanf(s + 2 * i, "%2hhx", &b[i]);
	*out = b; return n;
}
static long count[16], bad;
enum { VALID_OK, INVALID_REFUSED, GNUTLS_OK, GNUTLS_REFUSED_INVALID, GNUTLS_NOT_TAKEN_VALID, GNUTLS_NOT_TAKEN_INVALID, NONCE_NOT_FOR_NETTLE, INPLACE_OK, EMPTY_IV_NETTLE, EMPTY_IV_GNUTLS };
static const char *what[] = { "valid: right text and tag (nettle)", "invalid: refused (nettle)", "valid: right (GnuTLS)", "invalid: refused (GnuTLS)",
	"valid, but GnuTLS doesn't take its sizes", "invalid, and GnuTLS doesn't take its sizes", "nonce size that nettle's ChaCha20-Poly1305 hasn't", "in place: the same (nettle)",
	"GCM with an empty IV, which the standard doesn't allow: nettle takes it (TLS never has one)", "GCM with an empty IV: GnuTLS's AEAD functions take it too" };
static void wrong(const char *where, const char *how) { if (bad++ < 30) printf("WRONG %s: %s\n", where, how); }

/* nettle: encrypt (or decrypt) TEXT of N bytes with the given key and nonce, after the AAD; the tag of TL bytes into TAG */
static int nettle_aead(int chacha, int dec, const uint8_t *key, size_t kl, const uint8_t *iv, size_t il, const uint8_t *aad, size_t al,
	const uint8_t *src, size_t n, uint8_t *dst, uint8_t *tag, size_t tl)
{
	if (chacha) {
		struct chacha_poly1305_ctx c; if (kl != 32 || il != CHACHA_POLY1305_NONCE_SIZE || tl > 16) return 0;
		chacha_poly1305_set_key(&c, key); chacha_poly1305_set_nonce(&c, iv); chacha_poly1305_update(&c, al, aad);
		(dec ? chacha_poly1305_decrypt : chacha_poly1305_encrypt)(&c, n, dst, src); chacha_poly1305_digest(&c, tl, tag); return 1;
	}
	if (kl == 16) { struct gcm_aes128_ctx c; gcm_aes128_set_key(&c, key); gcm_aes128_set_iv(&c, il, iv); gcm_aes128_update(&c, al, aad); (dec ? gcm_aes128_decrypt : gcm_aes128_encrypt)(&c, n, dst, src); gcm_aes128_digest(&c, tl, tag); return 1; }
	if (kl == 24) { struct gcm_aes192_ctx c; gcm_aes192_set_key(&c, key); gcm_aes192_set_iv(&c, il, iv); gcm_aes192_update(&c, al, aad); (dec ? gcm_aes192_decrypt : gcm_aes192_encrypt)(&c, n, dst, src); gcm_aes192_digest(&c, tl, tag); return 1; }
	if (kl == 32) { struct gcm_aes256_ctx c; gcm_aes256_set_key(&c, key); gcm_aes256_set_iv(&c, il, iv); gcm_aes256_update(&c, al, aad); (dec ? gcm_aes256_decrypt : gcm_aes256_encrypt)(&c, n, dst, src); gcm_aes256_digest(&c, tl, tag); return 1; }
	return 0;
}

int main(int argc, char **argv)
{
	if (argc < 2) { fprintf(stderr, "nettle-vectors VECTORS\n"); return 2; }
	Dl_info di; if (dladdr((void *)nettle_chacha_poly1305_encrypt, &di)) printf("nettle: %s\n", di.dli_fname);
	gnutls_global_init();
	FILE *f = fopen(argv[1], "r"); if (!f) { perror(argv[1]); return 2; }
	static char line[1 << 20]; long lines = 0;
	while (fgets(line, sizeof line, f)) {
		char alg[16], k[200], iv[1200], a[300000], p[300000], c[300000], t[100], res[16], where[200];
		if (sscanf(line, "%15s %199s %1199s %299999s %299999s %299999s %99s %15s %199s", alg, k, iv, a, p, c, t, res, where) != 9) continue;
		lines++;
		uint8_t *key, *nonce, *aad, *pt, *ct, *tag; int chacha = !strcmp(alg, "chacha"), valid = !strcmp(res, "valid"), rfc = !strcmp(p, "?"), ptknown = !rfc && strcmp(p, "*"), noiv = strstr(where, "ZeroLengthIv") != NULL;
		size_t kl = unhex(k, &key), il = unhex(iv, &nonce), al = unhex(a, &aad), pl = ptknown ? unhex(p, &pt) : 0, cl = unhex(c, &ct), tl = unhex(t, &tag);
		if (!ptknown) pt = NULL;
		if (ptknown && pl != cl) { wrong(where, "text and cipher text differ in length in the file"); goto next; }
		uint8_t *out = malloc(cl + 16), *mine = malloc(16 + 1), *buf = malloc(cl + 16);
		/* nettle */
		if (chacha && il != CHACHA_POLY1305_NONCE_SIZE) count[NONCE_NOT_FOR_NETTLE]++;
		else if (!nettle_aead(chacha, 1, key, kl, nonce, il, aad, al, ct, cl, out, mine, tl)) wrong(where, "nettle can't take its sizes");
		else {
			int tag_ok = memeql_sec(mine, tag, tl);
			int text_ok = ptknown ? !memcmp(out, pt, cl) : !rfc || (cl >= 34 && !memcmp(out, "Internet-Drafts are draft documents", 34));
			if (valid && tag_ok && text_ok) count[VALID_OK]++;
			else if (!valid && !tag_ok) count[INVALID_REFUSED]++;
			else if (noiv && tag_ok) count[EMPTY_IV_NETTLE]++;
			else wrong(where, valid ? (tag_ok ? "wrong text" : "its tag isn't accepted") : "a wrong tag is accepted");
			if (valid && ptknown) {   /* the other way, and in place */
				uint8_t t2[16]; if (!nettle_aead(chacha, 0, key, kl, nonce, il, aad, al, pt, cl, out, t2, tl) || memcmp(out, ct, cl) || memcmp(t2, tag, tl)) wrong(where, "encryption differs");
				memcpy(buf, pt, cl); nettle_aead(chacha, 0, key, kl, nonce, il, aad, al, buf, cl, buf, t2, tl);
				if (memcmp(buf, ct, cl) || memcmp(t2, tag, tl)) wrong(where, "encryption in place differs");
				else { nettle_aead(chacha, 1, key, kl, nonce, il, aad, al, buf, cl, buf, t2, tl); if (memcmp(buf, pt, cl) || memcmp(t2, tag, tl)) wrong(where, "decryption in place differs"); else count[INPLACE_OK]++; }
			}
		}
		/* GnuTLS: it takes the cipher text and the tag together and must say no to a wrong tag */
		{
			gnutls_cipher_algorithm_t ga = chacha ? GNUTLS_CIPHER_CHACHA20_POLY1305 : kl == 16 ? GNUTLS_CIPHER_AES_128_GCM : kl == 24 ? GNUTLS_CIPHER_AES_192_GCM : GNUTLS_CIPHER_AES_256_GCM;
			gnutls_datum_t kd = { key, (unsigned)kl }; gnutls_aead_cipher_hd_t h; uint8_t *both = malloc(cl + tl + 1); memcpy(both, ct, cl); memcpy(both + cl, tag, tl);
			size_t ol = cl + 16; int r = gnutls_aead_cipher_init(&h, ga, &kd);
			if (r < 0) wrong(where, "GnuTLS won't take its key");
			else {
				r = gnutls_aead_cipher_decrypt(h, nonce, il, aad, al, tl, both, cl + tl, out, &ol);
				if (r == GNUTLS_E_INVALID_REQUEST || r == GNUTLS_E_SHORT_MEMORY_BUFFER) count[valid ? GNUTLS_NOT_TAKEN_VALID : GNUTLS_NOT_TAKEN_INVALID]++;
				else if (!valid) { if (r == GNUTLS_E_DECRYPTION_FAILED) count[GNUTLS_REFUSED_INVALID]++; else if (noiv && !r) count[EMPTY_IV_GNUTLS]++; else wrong(where, r ? gnutls_strerror(r) : "GnuTLS accepts a wrong tag"); }
				else if (r) wrong(where, gnutls_strerror(r));
				else if (ol != cl || (ptknown && memcmp(out, pt, cl))) wrong(where, "GnuTLS gives a wrong text");
				else {
					count[GNUTLS_OK]++;
					if (ptknown) { size_t el = cl + tl; uint8_t *e = malloc(el + 16); r = gnutls_aead_cipher_encrypt(h, nonce, il, aad, al, tl, pt, cl, e, &el); if (r || el != cl + tl || memcmp(e, both, el)) wrong(where, "GnuTLS encrypts differently"); free(e); }
				}
				gnutls_aead_cipher_deinit(h);
			}
			free(both);
		}
		free(out); free(mine); free(buf);
	next:
		free(key); free(nonce); free(aad); free(pt); free(ct); free(tag);
	}
	printf("%ld vectors\n", lines);
	for (int i = 0; i < 10; i++) printf("%8ld  %s\n", count[i], what[i]);
	printf("%ld wrong\n", bad);
	return bad != 0 || lines == 0;
}
