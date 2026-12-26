/* SPDX-License-Identifier: GPL-2.0-or-later
 * For certificate-missing.sh, glib-networking's check of a chain that has a gap:
 *   gap ask FILE NAME          GIO's database about the certificate in FILE, by itself; then 6 threads at once; then what the first question that needs the list costs
 *   gap list FILE.pem LIST     is each certificate of FILE.pem found in LIST (a GResource) by its name and key, as GnuTLS reads them? */
#include <gio/gio.h>
#include <gnutls/x509.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static GTlsDatabase *db;
static GTlsCertificate *cert;
static GSocketConnectable *who;
static GTlsCertificateFlags first;
static int wrong;

static GTlsCertificateFlags ask(void) { return g_tls_database_verify_chain(db, cert, G_TLS_DATABASE_PURPOSE_AUTHENTICATE_SERVER, who, NULL, 0, NULL, NULL); }
static gpointer worker(gpointer p) { for (int i = 0; i < 25; i++) if (ask() != first) g_atomic_int_inc(&wrong); return p; }
static long kb(const char *what)
{
	char *s = NULL, *at;
	long n = 0;
	if (g_file_get_contents("/proc/self/status", &s, NULL, NULL) && (at = strstr(s, what))) n = atol(at + strlen(what));
	g_free(s);
	return n;
}

static int list(const char *pem, const char *from)
{
	gnutls_x509_crt_t *c;
	unsigned int n, i, found = 0;
	gnutls_datum_t d;
	gsize size;
	GError *e = NULL;
	GResource *r = g_resource_load(from, &e);
	if (!r || !g_file_get_contents(pem, (char **)&d.data, &size, &e)) { g_print("%s\n", e->message); return 1; }
	d.size = size;
	if (gnutls_x509_crt_list_import2(&c, &n, &d, GNUTLS_X509_FMT_PEM, 0) < 0) return 1;
	for (i = 0; i < n; i++) {
		unsigned char key[128];
		size_t k = sizeof key;
		gnutls_datum_t name, der;
		if (gnutls_x509_crt_get_subject_key_id(c[i], key, &k, NULL) || gnutls_x509_crt_get_raw_dn(c[i], &name) || gnutls_x509_crt_export2(c[i], GNUTLS_X509_FMT_DER, &der)) continue;
		GChecksum *s = g_checksum_new(G_CHECKSUM_SHA256);
		g_checksum_update(s, name.data, name.size);
		g_checksum_update(s, key, k);
		char *path = g_strconcat("/between/", g_checksum_get_string(s), NULL);
		GBytes *b = g_resource_lookup_data(r, path, 0, NULL);
		found += b && g_bytes_get_size(b) == der.size && !memcmp(g_bytes_get_data(b, NULL), der.data, der.size);
	}
	g_print("%u of %u found\n", found, n);
	return found != n;
}

int main(int c, char **v)
{
	GError *e = NULL;
	if (c == 4 && !strcmp(v[1], "list")) return list(v[2], v[3]);
	if (c != 4 || !(cert = g_tls_certificate_new_from_file(v[2], &e))) { g_print("%s\n", e ? e->message : "?"); return 2; }
	who = g_network_address_new(v[3], 443);
	db = g_tls_backend_get_default_database(g_tls_backend_get_default());
	long a = kb("VmRSS:");
	gint64 t = g_get_monotonic_time();
	first = ask();
	gint64 one = g_get_monotonic_time() - t;
	long b = kb("VmRSS:");
	t = g_get_monotonic_time();
	for (int i = 0; i < 100; i++) if (ask() != first) wrong++;
	gint64 more = (g_get_monotonic_time() - t) / 100;
	GThread *w[6];
	for (int i = 0; i < 6; i++) w[i] = g_thread_new("ask", worker, NULL);
	for (int i = 0; i < 6; i++) g_thread_join(w[i]);
	g_print("0x%x, %d other answers from 250; first %ld us and %ld KB, later %ld us\n", first, wrong, (long)one, b - a, (long)more);
	return 0;
}
