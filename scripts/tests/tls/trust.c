/* SPDX-License-Identifier: GPL-2.0-or-later
 * trust LIST KEYS SCENARIO: does a change of the system's certificates count for a program that is running? A server and a client in one process, over a socket
 * pair. The server's certificate is signed by a test authority, which is in the system's list or isn't. LIST is that list and is rewritten: only for a test's own root. */
#define _GNU_SOURCE
#include <gio/gio.h>
#include <dlfcn.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
static const char *list, *keys; static char *base, *ca, *other; static GTlsCertificate *cert;
static char *text(const char *n) { char *f = g_build_filename(keys, n, NULL), *s = NULL; if (!g_file_get_contents(f, &s, NULL, NULL)) { printf("no %s\n", f); exit(1); } g_free(f); return s; }
/* how often the list is opened, by whatever library */
static int reads; FILE *counted(const char *f, const char *m) __asm__("fopen64");
FILE *counted(const char *f, const char *m) { static FILE *(*real)(const char *, const char *); if (!real) real = (FILE *(*)(const char *, const char *))dlsym(RTLD_NEXT, "fopen64"); if (list && !strcmp(f, list)) g_atomic_int_inc(&reads); return real(f, m); }
/* the list with the test authority or with another one instead: a new file moved over the old one, as update-ca-certificates does it, or the same file
 * written again with its old date */
static void set(int with, int inplace)
{
	char *s = g_strconcat(base, with ? ca : other, NULL), *t = g_strconcat(list, ".new", NULL); struct stat st, now;
	if (inplace) { if (stat(list, &st)) abort(); g_usleep(50000); int fd = open(list, O_WRONLY); if (fd < 0 || write(fd, s, strlen(s)) != (ssize_t)strlen(s)) abort(); struct timespec ts[2] = { st.st_atim, st.st_mtim }; futimens(fd, ts); close(fd); stat(list, &now); if (now.st_ino != st.st_ino || now.st_size != st.st_size || now.st_mtime != st.st_mtime) { printf("not in place\n"); exit(1); } }
	else { int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd < 0 || write(fd, s, strlen(s)) != (ssize_t)strlen(s)) abort(); close(fd); if (rename(t, list)) abort(); }
	g_free(s); g_free(t);
}
static gpointer server(gpointer io) { GIOStream *s = g_tls_server_connection_new(io, cert, NULL); char c; if (g_tls_connection_handshake(G_TLS_CONNECTION(s), NULL, NULL)) g_input_stream_read(g_io_stream_get_input_stream(s), &c, 1, NULL, NULL); g_io_stream_close(s, NULL, NULL); g_object_unref(s); return NULL; }
static GIOStream *stream(int fd) { GSocket *s = g_socket_new_from_fd(fd, NULL); GIOStream *c = G_IO_STREAM(g_socket_connection_factory_create_connection(s)); g_object_unref(s); return c; }
/* a connection: 1 accepted, 0 refused for an unknown authority, -1 anything else */
static int secure(const char *host, GTlsDatabase *db)
{
	int fd[2]; if (socketpair(AF_UNIX, SOCK_STREAM, 0, fd)) abort(); GIOStream *a = stream(fd[0]), *b = stream(fd[1]); GThread *t = g_thread_new("server", server, a); GSocketConnectable *id = g_network_address_new(host, 443); GError *e = NULL;
	GIOStream *c = g_tls_client_connection_new(b, id, &e); if (!c) { printf("%s\n", e->message); exit(1); } if (db) g_tls_connection_set_database(G_TLS_CONNECTION(c), db); gboolean ok = g_tls_connection_handshake(G_TLS_CONNECTION(c), NULL, &e); GTlsCertificateFlags f = g_tls_connection_get_peer_certificate_errors(G_TLS_CONNECTION(c));
	int r = ok && !f ? 1 : !ok && f == G_TLS_CERTIFICATE_UNKNOWN_CA ? 0 : -1 - (int)f; g_clear_error(&e); g_io_stream_close(c, NULL, NULL); g_thread_join(t); g_object_unref(c); g_object_unref(a); g_object_unref(b); g_object_unref(id); return r;
}
/* the database itself */
static int ask(GTlsDatabase *db) { GSocketConnectable *id = g_network_address_new("server.example.com", 443); GTlsCertificateFlags f = g_tls_database_verify_chain(db, cert, G_TLS_DATABASE_PURPOSE_AUTHENTICATE_SERVER, id, NULL, 0, NULL, NULL); g_object_unref(id); return !f ? 1 : f == G_TLS_CERTIFICATE_UNKNOWN_CA ? 0 : -1 - (int)f; }
static GTlsDatabase *open_new(void) { GType t = G_OBJECT_TYPE(g_tls_backend_get_default_database(g_tls_backend_get_default())); GError *e = NULL; GTlsDatabase *db = g_initable_new(t, NULL, &e, NULL); if (!db) { printf("%s\n", e->message); exit(1); } return db; }
static long kb(void) { long a = 0, b = 0; FILE *f = fopen("/proc/self/statm", "r"); if (!f || fscanf(f, "%ld %ld", &a, &b) != 2) b = 0; if (f) fclose(f); return b * (sysconf(_SC_PAGESIZE) / 1024); }
static GTlsDatabase *shared; static int wrong;
static gpointer worker(gpointer p) { for (int i = 0; i < 12; i++) { if (secure("server.example.com", shared) != 1) g_atomic_int_inc(&wrong); if (ask(shared) != 1) g_atomic_int_inc(&wrong); if (secure("elsewhere.example.com", shared) != -1 - G_TLS_CERTIFICATE_BAD_IDENTITY) g_atomic_int_inc(&wrong); } return NULL; }
int main(int c, char **v)
{
	if (c < 4) return 2; list = v[1]; keys = v[2]; const char *w = v[3]; base = text("base.pem"); ca = text("ca.pem"); other = text("other.pem"); if (strlen(ca) != strlen(other)) { size_t n = MAX(strlen(ca), strlen(other)); char *a = g_strnfill(n + 1, '\n'), *b = g_strnfill(n + 1, '\n'); memcpy(a, ca, strlen(ca)); memcpy(b, other, strlen(other)); ca = a; other = b; }
	char *f = g_build_filename(keys, "server-and-key.pem", NULL); GError *e = NULL; cert = g_tls_certificate_new_from_file(f, &e); if (!cert) { printf("%s\n", e->message); return 1; } GTlsBackend *be = g_tls_backend_get_default(); if (!g_tls_backend_supports_tls(be)) { printf("no TLS\n"); return 1; }
	int inplace = strstr(w, "-inplace") != NULL, with = strstr(w, "remove") || !strcmp(w, "now-with"); if (!strchr(w, '-')) with = 1; set(with, 0);
	if (!strcmp(w, "open")) { g_object_unref(g_tls_backend_get_default_database(be)); return 0; }
	if (!strcmp(w, "connect")) return secure("server.example.com", NULL) != 1;
	if (!strcmp(w, "reads")) { int a = secure("server.example.com", NULL), b = secure("server.example.com", NULL); if (a != 1 || b != 1) return 1; printf("%d\n", reads); return 0; }
	if (!strcmp(w, "threads")) { shared = open_new(); GThread *t[6]; for (int i = 0; i < 6; i++) t[i] = g_thread_new("worker", worker, NULL); for (int i = 0; i < 6; i++) g_thread_join(t[i]); printf("%-22s 6 threads, 144 connections and 72 questions at once, %d wrong\n", w, wrong); g_object_unref(shared); return wrong != 0; }
	if (!strcmp(w, "databases")) { long a = 0; for (int i = 0; i < 60; i++) { set(i & 1, 0); GTlsDatabase *db = open_new(); if (i % 5 == 0) set(!(i & 1), 0); int now = i % 5 == 0 ? !(i & 1) : i & 1; if (i % 7 && secure("server.example.com", db) != now) { wrong++; printf("wrong at %d\n", i); } if (ask(db) != (i & 1)) { wrong++; printf("wrong answer at %d\n", i); } if (i % 3 == 0) secure("server.example.com", db); g_object_unref(db); if (i == 19) a = kb(); } long d = kb() - a; printf("%-22s 60 opened and closed, %d wrong, memory %s\n", w, wrong, d < 3000 ? "stays" : "GROWS"); fprintf(stderr, "%ld kB more after the first 20\n", d); return wrong != 0; }
	int first = -9, r[4] = { -9, -9, -9, -9 }; GTlsDatabase *db = NULL;
	if (strstr(w, "opened")) { db = g_tls_backend_get_default_database(be); set(!with, inplace); } first = secure("server.example.com", NULL); if (!db) db = g_tls_backend_get_default_database(be); r[0] = ask(db);
	if (strstr(w, "later")) set(!with, inplace); r[1] = secure("server.example.com", NULL); r[2] = ask(db); r[3] = secure("elsewhere.example.com", NULL); printf("%-22s first connection %d, database %d; then %d, %d; another host %d\n", w, first, r[0], r[1], r[2], r[3]); return 0;
}
