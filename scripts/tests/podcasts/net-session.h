/* SPDX-License-Identifier: GPL-2.0-or-later */
/* (net-test only: a session that knows the test server's own certificate) */
#include <libsoup/soup.h>
static inline SoupSession *test_session(void)
{
	g_autoptr(GTlsDatabase) d = g_tls_file_database_new(g_getenv("TEST_CERT"), NULL);
	return soup_session_new_with_options("timeout", 30, "max-conns", 2, "max-conns-per-host", 1, "tls-database", d, NULL);
}
#define soup_session_new_with_options(...) test_session()
