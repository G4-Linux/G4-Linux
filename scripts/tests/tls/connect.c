/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Connects as G4 Linux's programs do with GIO, against the system's list of authorities, and says what became of it:
 *   connect ADDRESS PORT NAME [imap|smtp]    TLS from the first byte, or after STARTTLS; NAME is who the server should be
 *   connect -n COUNT ADDRESS PORT NAME       that often one after the other: how many of the sessions were resumed
 *   connect -g ADDRESS PORT NAME             and gets what's there: how much, and its SHA-256
 *   connect -a FILE ...                      with the authorities in FILE instead of the system's
 *   connect -m TEXT ...                      and says whether a file with TEXT in its name is mapped at the end
 * "accepted" or "refused:" with GIO's reasons; ends with 0 for accepted, 1 for refused, 2 if there was no connection. */
#include <gio/gio.h>
#include <stdlib.h>
#include <string.h>

static GTlsCertificateFlags why;

static gboolean refuse(GTlsConnection *c, GTlsCertificate *cert, GTlsCertificateFlags f, gpointer d)
{
	(void)c; (void)cert; (void)d;
	why = f;
	return FALSE;
}

static gboolean say(GIOStream *s, const char *line, const char *wanted, GError **e)
{
	GInputStream *in = g_io_stream_get_input_stream(s);
	char b[4096];
	gsize n = 0;
	if (line && !g_output_stream_write_all(g_io_stream_get_output_stream(s), line, strlen(line), NULL, NULL, e))
		return FALSE;
	/* the answer's last line: "250 ..." for SMTP, "* ..." or "a ..." for IMAP */
	for (;;) {
		gssize r = g_input_stream_read(in, b + n, 1, NULL, e);
		if (r != 1)
			return FALSE;
		if (b[n] != '\n' && n < sizeof b - 2) {
			n++;
			continue;
		}
		b[n] = 0;
		n = 0;
		if (!strncmp(b, wanted, strlen(wanted)))
			return TRUE;
	}
}

static const char *mapped;

static void say_mapped(void)
{
	char *s = NULL;
	if (g_file_get_contents("/proc/self/maps", &s, NULL, NULL))
		g_print("%s %s\n", mapped, strstr(s, mapped) ? "in use" : "not opened");
	g_free(s);
}

int main(int argc, char **argv)
{
	static const char *const names[] = { "unknown authority", "other name", "not yet valid", "expired", "revoked", "insecure", "not good for this" };
	int count = 1, resumed = 0, i;
	gboolean whole;
	GTlsDatabase *trusted = NULL;
	GError *e = NULL;
	if (argc > 2 && !strcmp(argv[1], "-a")) {
		if (!(trusted = g_tls_file_database_new(argv[2], &e))) {
			g_print("%s: %s\n", argv[2], e->message);
			return 2;
		}
		argv += 2;
		argc -= 2;
	}
	if (argc > 2 && !strcmp(argv[1], "-m")) {
		mapped = argv[2];
		atexit(say_mapped);
		argv += 2;
		argc -= 2;
	}
	if (argc > 2 && !strcmp(argv[1], "-n")) {
		count = atoi(argv[2]);
		argv += 2;
		argc -= 2;
	}
	whole = argc > 1 && !strcmp(argv[1], "-g");
	argv += whole;
	argc -= whole;
	if (argc < 4)
		return 2;
	for (i = 0; i < count; i++) {
		int port = atoi(argv[2]);
		GSocketClient *client = g_socket_client_new();
		GSocketConnection *plain;
		GSocketConnectable *who = g_network_address_new(argv[3], port);
		GIOStream *tls;
		gboolean re = FALSE;
		g_socket_client_set_timeout(client, 60);
		if (!(plain = g_socket_client_connect_to_host(client, argv[1], port, NULL, &e)))
			goto none;
		if (argc > 4 && !strcmp(argv[4], "smtp") &&
		    !(say(G_IO_STREAM(plain), NULL, "220 ", &e) && say(G_IO_STREAM(plain), "EHLO client.example.com\r\n", "250 ", &e) && say(G_IO_STREAM(plain), "STARTTLS\r\n", "220 ", &e)))
			goto none;
		if (argc > 4 && !strcmp(argv[4], "imap") && !(say(G_IO_STREAM(plain), NULL, "* ", &e) && say(G_IO_STREAM(plain), "a STARTTLS\r\n", "a OK", &e)))
			goto none;
		if (!(tls = g_tls_client_connection_new(G_IO_STREAM(plain), who, &e)))
			goto none;
		why = 0;
		if (trusted)
			g_tls_connection_set_database(G_TLS_CONNECTION(tls), trusted);
		g_signal_connect(tls, "accept-certificate", G_CALLBACK(refuse), NULL);
		if (!g_tls_connection_handshake(G_TLS_CONNECTION(tls), NULL, &e)) {
			GString *s = g_string_new(NULL);
			guint k;
			for (k = 0; k < G_N_ELEMENTS(names); k++)
				if (why & (1u << k))
					g_string_append_printf(s, "%s%s", s->len ? ", " : "", names[k]);
			g_print("refused: %s\n", s->len ? s->str : e->message);
			return why ? 1 : 2;
		}
		if (count > 1 || whole) {
			/* the session's ticket comes with the first data */
			char *h = g_strdup_printf("GET / HTTP/1.0\r\nHost: %s\r\n\r\n", argv[3]), b[65536], *end;
			GChecksum *sum = g_checksum_new(G_CHECKSUM_SHA256);
			gsize total = 0;
			gboolean body = FALSE;
			gssize r = 0;
			if (g_output_stream_write_all(g_io_stream_get_output_stream(tls), h, strlen(h), NULL, NULL, &e))
				while ((r = g_input_stream_read(g_io_stream_get_input_stream(tls), b, sizeof b, NULL, &e)) > 0) {
					char *from = b;
					if (!body && (end = g_strstr_len(b, r, "\r\n\r\n"))) {
						body = TRUE;
						from = end + 4;
					}
					if (body) {
						g_checksum_update(sum, (guchar *)from, r - (from - b));
						total += r - (from - b);
					}
				}
			if (whole)
				g_print("%" G_GSIZE_FORMAT " bytes, SHA-256 %s%s%s\n", total, g_checksum_get_string(sum), e ? ", then: " : "", e ? e->message : "");
			g_checksum_free(sum);
			g_clear_error(&e);
			g_free(h);
			g_object_get(tls, "session-reused", &re, NULL);
			resumed += re;
		}
		if (i == count - 1) {
			char *c = g_tls_connection_get_ciphersuite_name(G_TLS_CONNECTION(tls));
			g_print("accepted (%s)", c ? c : "?");
			if (count > 1)
				g_print(", %d of %d resumed", resumed, count - 1);
			g_print("\n");
		}
		g_io_stream_close(tls, NULL, NULL);
		g_object_unref(tls);
		g_object_unref(plain);
		g_object_unref(who);
		g_object_unref(client);
	}
	return 0;
none:
	g_print("no connection: %s\n", e ? e->message : "?");
	return 2;
}
