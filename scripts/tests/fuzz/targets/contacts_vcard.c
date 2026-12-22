/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Contacts: a vCard file, read, changed and written. */
#include "vcard.c"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	char *s = g_strndup((const char *)data, size);
	GPtrArray *cards = vcard_parse(s);
	for (guint i = 0; i < cards->len; i++) {
		VCard *c = cards->pdata[i];
		char *w = vcard_write(c);
		g_assert(strlen(w) <= 2 * strlen(s) + 200);
		GPtrArray *again = vcard_parse(w);
		if (g_utf8_validate(s, -1, NULL))
			g_assert(again->len == 1 && ((VCard *)again->pdata[0])->props->len == c->props->len);
		g_ptr_array_unref(again);
		g_free(w);
		for (guint k = 0; k < c->props->len && k < 200; k++) {
			VProp *p = c->props->pdata[k];
			char *t = vprop_text(p), *l = vcard_label(c, p);
			g_assert(g_utf8_validate(t, -1, NULL));
			g_strfreev(vprop_parts(p));
			vprop_has_type(p, "CELL");
			vprop_param(p, "ENCODING");
			if (k < 4)
				vprop_set_text(p, t);
			if (k == 1 && g_ascii_strncasecmp(p->name, "X-AB", 4))  /* (a label has none itself) */
				vcard_set_label(c, p, l ? l : "home");
			g_free(l);
			g_free(t);
		}
		VCard *copy = vcard_copy(c);
		vcard_remove(copy, "TEL");
		vcard_remove(copy, "EMAIL");
		g_free(vcard_write(copy));
		vcard_free(copy);
	}
	g_ptr_array_unref(cards);
	g_free(s);
	return 0;
}
