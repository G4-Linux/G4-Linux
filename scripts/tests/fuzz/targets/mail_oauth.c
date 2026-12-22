/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Mail: a sign-in server's JSON. */
#define oauth_json_get not_used
#include "fakeconn.h"
#undef oauth_json_get
#include "oauth.c"

const Provider *provider_for_account(const Account *a) { (void)a; return NULL; }
char *secret_lookup(const char *a) { (void)a; return NULL; }
gboolean secret_store_labelled(const char *a, const char *s, const char *l, GError **e) { (void)a; (void)s; (void)l; (void)e; return FALSE; }

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	g_autofree char *s = g_strndup((const char *)data, size);
	static const char *const keys[] = {"access_token", "expires_in", "error", ""};
	for (guint i = 0; i < G_N_ELEMENTS(keys); i++) {
		g_autofree char *v = oauth_json_get(s, keys[i]);
		g_assert(!v || strlen(v) <= size);
	}
	return 0;
}
