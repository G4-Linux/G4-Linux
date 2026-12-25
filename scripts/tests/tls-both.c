/* SPDX-License-Identifier: GPL-2.0-or-later */
/* tls-both [MB] [CERTS]: GnuTLS and OpenSSL talk to each other in this program, GnuTLS as client and as server, with each cipher of TLS 1.3
 * and of TLS 1.2. Each end sends MB megabytes (100 if not given) in records of every size while the other one sends too, and checks every
 * byte it gets. In TLS 1.3 the ends ask for new keys by turns, over and over (KeyUpdate): one at a time, as GnuTLS refuses a request
 * that crosses its own, and at most three a second, as it refuses more than eight key updates a second. The certificates are a P-256 key's chain from CERTS
 * (data/certs of the libraries' kit: le-chain.pem, le-key.pem, le-root.pem), for the name kit.example, checked by the client.
 * Built with the disc's compiler: gcc -O2 -o tls-both scripts/tests/tls-both.c -lgnutls -lssl -lcrypto
 * Which nettle GnuTLS uses is up to LD_LIBRARY_PATH; it says which one at the start. */
#include <errno.h>
#include <gnutls/gnutls.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define P 65521   /* the data repeat after a prime number of bytes, so that no record lines up with them */
static uint8_t data[P + 16384];
static uint32_t s = 7; static uint32_t rnd(void) { s ^= s << 13; s ^= s >> 17; return s ^= s << 5; }
static size_t size(void) { uint32_t r = rnd(); return r % 8 == 0 ? 1 + r / 8 % 40 : r % 8 == 1 ? 16384 : 1 + r / 8 % 16384; }
static double wall(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static double cpu(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return t.tv_sec + t.tv_nsec / 1e9; }

/* GnuTLS's records go into what OpenSSL reads and come from what it writes */
struct wire { BIO *to_ossl, *from_ossl; gnutls_session_t g; };
static ssize_t push(gnutls_transport_ptr_t t, const void *d, size_t n) { return BIO_write(((struct wire *)t)->to_ossl, d, n); }
static ssize_t pull(gnutls_transport_ptr_t t, void *d, size_t n) { struct wire *w = t; int r = BIO_read(w->from_ossl, d, n); if (r <= 0) { gnutls_transport_set_errno(w->g, EAGAIN); return -1; } return r; }
static int ready(gnutls_transport_ptr_t t, unsigned ms) { (void)ms; return BIO_pending(((struct wire *)t)->from_ossl) > 0; }

static int one(int gnutls_server, int v13, const char *gname, const char *oname, gnutls_cipher_algorithm_t galg, size_t total, const char *certs)
{
	char path[3][300], prio[200]; const char *er; int ok = 1; long ku = 0;
	snprintf(path[0], 300, "%s/le-chain.pem", certs); snprintf(path[1], 300, "%s/le-key.pem", certs); snprintf(path[2], 300, "%s/le-root.pem", certs);
	snprintf(prio, sizeof prio, "NORMAL:-VERS-ALL:+VERS-TLS1.%d:-CIPHER-ALL:+%s", v13 ? 3 : 2, gname);
	gnutls_certificate_credentials_t gc; gnutls_certificate_allocate_credentials(&gc);
	if (gnutls_server ? gnutls_certificate_set_x509_key_file(gc, path[0], path[1], GNUTLS_X509_FMT_PEM) < 0 : gnutls_certificate_set_x509_trust_file(gc, path[2], GNUTLS_X509_FMT_PEM) <= 0) { printf("certificates for GnuTLS not read\n"); return 0; }
	SSL_CTX *x = SSL_CTX_new(gnutls_server ? TLS_client_method() : TLS_server_method());
	SSL_CTX_set_min_proto_version(x, v13 ? TLS1_3_VERSION : TLS1_2_VERSION); SSL_CTX_set_max_proto_version(x, v13 ? TLS1_3_VERSION : TLS1_2_VERSION);
	if (v13 ? !SSL_CTX_set_ciphersuites(x, oname) : !SSL_CTX_set_cipher_list(x, oname)) { printf("OpenSSL doesn't know %s\n", oname); return 0; }
	if (gnutls_server) { SSL_CTX_load_verify_locations(x, path[2], NULL); SSL_CTX_set_verify(x, SSL_VERIFY_PEER, NULL); }
	else if (SSL_CTX_use_certificate_chain_file(x, path[0]) != 1 || SSL_CTX_use_PrivateKey_file(x, path[1], SSL_FILETYPE_PEM) != 1) { printf("certificates for OpenSSL not read\n"); return 0; }
	SSL *o = SSL_new(x); BIO *a = BIO_new(BIO_s_mem()), *b = BIO_new(BIO_s_mem()); BIO_set_mem_eof_return(a, -1); BIO_set_mem_eof_return(b, -1); SSL_set_bio(o, a, b);
	if (gnutls_server) { SSL_set_tlsext_host_name(o, "kit.example"); SSL_set1_host(o, "kit.example"); SSL_set_connect_state(o); } else SSL_set_accept_state(o);
	gnutls_session_t g; struct wire w = { a, b, NULL }; gnutls_init(&g, (gnutls_server ? GNUTLS_SERVER : GNUTLS_CLIENT) | GNUTLS_NONBLOCK); w.g = g;
	if (gnutls_priority_set_direct(g, prio, &er)) { printf("GnuTLS doesn't take %s at %s\n", prio, er); return 0; }
	gnutls_credentials_set(g, GNUTLS_CRD_CERTIFICATE, gc);
	if (!gnutls_server) { gnutls_server_name_set(g, GNUTLS_NAME_DNS, "kit.example", 11); gnutls_session_set_verify_cert(g, "kit.example", 0); }
	gnutls_transport_set_ptr(g, &w); gnutls_transport_set_push_function(g, push); gnutls_transport_set_pull_function(g, pull); gnutls_transport_set_pull_timeout_function(g, ready);
	int rg = GNUTLS_E_AGAIN, ro = 0;
	for (int i = 0; i < 100 && (rg || ro != 1); i++) {
		if (rg) { rg = gnutls_handshake(g); if (rg && gnutls_error_is_fatal(rg)) break; }
		if (ro != 1) { ro = SSL_do_handshake(o); if (ro != 1 && SSL_get_error(o, ro) != SSL_ERROR_WANT_READ) break; }
	}
	double t0 = cpu();
	if (rg || ro != 1) { printf("no handshake: GnuTLS %s, OpenSSL %s\n", gnutls_strerror(rg), ERR_error_string(ERR_peek_last_error(), NULL)); ok = 0; goto out; }
	if (gnutls_cipher_get(g) != galg || strcmp(SSL_get_cipher_name(o), oname) || gnutls_protocol_get_version(g) != (v13 ? GNUTLS_TLS1_3 : GNUTLS_TLS1_2)) { printf("not the cipher asked for: %s, %s\n", gnutls_cipher_get_name(gnutls_cipher_get(g)), SSL_get_cipher_name(o)); ok = 0; goto out; }
	if (gnutls_server ? SSL_get_verify_result(o) != X509_V_OK : 0) { printf("OpenSSL didn't accept the certificate\n"); ok = 0; goto out; }
	static uint8_t got[16384 + 64];
	size_t gs = 0, gr = 0, os = 0, orr = 0, step = total / 16 + 1, next = step; long idle = 0; size_t gn = size(), on = size(); double last = 0; int turn = 0;
	while ((gs < total || os < total || gr < total || orr < total) && idle < 1000) {
		size_t before = gs + gr + os + orr;
		if (v13 && gs >= next && os >= next && wall() - last > .34) {
			if (turn) { if (!SSL_key_update(o, SSL_KEY_UPDATE_REQUESTED)) { printf("OpenSSL's key update refused\n"); ok = 0; break; } }
			else { int r; while ((r = gnutls_session_key_update(g, GNUTLS_KU_PEER)) == GNUTLS_E_AGAIN); if (r) { printf("GnuTLS's key update: %s\n", gnutls_strerror(r)); ok = 0; break; } }
			ku++; turn ^= 1; next += step; last = wall();
		}
		if (gs < total) { size_t n = gn < total - gs ? gn : total - gs; ssize_t r = gnutls_record_send(g, data + gs % P, n); if (r > 0) { gs += r; gn = size(); } else if (r != GNUTLS_E_AGAIN) { printf("GnuTLS sends: %s\n", gnutls_strerror(r)); ok = 0; break; } }
		for (;;) { ssize_t r = gnutls_record_recv(g, got, sizeof got); if (r == GNUTLS_E_AGAIN) break; if (r <= 0) { printf("GnuTLS receives: %s\n", r ? gnutls_strerror(r) : "the end"); ok = 0; goto out; } if (gr + r > total || memcmp(got, data + gr % P, r)) { printf("GnuTLS got wrong data at %zu\n", gr); ok = 0; goto out; } gr += r; }
		if (os < total) { size_t n = on < total - os ? on : total - os; int r = SSL_write(o, data + os % P, n); if (r > 0) { os += r; on = size(); } else if (SSL_get_error(o, r) != SSL_ERROR_WANT_READ && SSL_get_error(o, r) != SSL_ERROR_WANT_WRITE) { printf("OpenSSL sends: %s\n", ERR_error_string(ERR_peek_last_error(), NULL)); ok = 0; break; } }
		for (;;) { int r = SSL_read(o, got, sizeof got); if (r <= 0) { int e = SSL_get_error(o, r); if (e == SSL_ERROR_WANT_READ) break; printf("OpenSSL receives: error %d %s\n", e, ERR_error_string(ERR_peek_last_error(), NULL)); ok = 0; goto out; } if (orr + r > total || memcmp(got, data + orr % P, r)) { printf("OpenSSL got wrong data at %zu\n", orr); ok = 0; goto out; } orr += r; }
		idle = gs + gr + os + orr == before ? idle + 1 : 0;
	}
	if (ok && (gr != total || orr != total)) { printf("stuck: GnuTLS got %zu, OpenSSL %zu of %zu\n", gr, orr, total); ok = 0; }
out:;
	double t = cpu() - t0;
	printf("%-7s %-6s %-29s %s, %zu MB each way, %ld key updates, %.1f s, %.1f MB/s for both ends together: %s\n", gnutls_server ? "GnuTLS" : "OpenSSL", gnutls_server ? "server" : "server",
		oname, v13 ? "TLS 1.3" : "TLS 1.2", total >> 20, ku, t, t > 0 ? 2 * total / t / 1e6 : 0, ok ? "ok" : "WRONG");
	fflush(stdout); gnutls_deinit(g); SSL_free(o); SSL_CTX_free(x); gnutls_certificate_free_credentials(gc); return ok;
}

int main(int c, char **v)
{
	size_t mb = c > 1 ? strtoul(v[1], NULL, 10) : 100; const char *certs = c > 2 ? v[2] : "data/certs"; int bad = 0;
	FILE *m = fopen("/proc/self/maps", "r"); char l[600]; gnutls_global_init(); while (m && fgets(l, sizeof l, m)) if (strstr(l, "libnettle") && strstr(l, "r-xp")) printf("nettle: %s", strchr(l, '/'));
	if (m) fclose(m);
	for (size_t i = 0; i < sizeof data; i++) data[i] = rnd() >> 7;
	static const struct { int v13; const char *g, *o; gnutls_cipher_algorithm_t a; } k[] = {
		{ 1, "AES-128-GCM", "TLS_AES_128_GCM_SHA256", GNUTLS_CIPHER_AES_128_GCM }, { 1, "AES-256-GCM", "TLS_AES_256_GCM_SHA384", GNUTLS_CIPHER_AES_256_GCM },
		{ 1, "CHACHA20-POLY1305", "TLS_CHACHA20_POLY1305_SHA256", GNUTLS_CIPHER_CHACHA20_POLY1305 },
		{ 0, "AES-128-GCM", "ECDHE-ECDSA-AES128-GCM-SHA256", GNUTLS_CIPHER_AES_128_GCM }, { 0, "AES-256-GCM", "ECDHE-ECDSA-AES256-GCM-SHA384", GNUTLS_CIPHER_AES_256_GCM },
		{ 0, "CHACHA20-POLY1305", "ECDHE-ECDSA-CHACHA20-POLY1305", GNUTLS_CIPHER_CHACHA20_POLY1305 } };
	for (int gs = 0; gs < 2; gs++) for (size_t i = 0; i < sizeof k / sizeof *k; i++) bad += !one(gs, k[i].v13, k[i].g, k[i].o, k[i].a, mb << 20, certs);
	printf("%d wrong\n", bad); return bad != 0;
}
