/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Text: a file of text in any encoding, and an RTF document read, written and read again.
 * (A buffer with no window: no display is needed.) */
#include "doc.c"
#undef MAX_BYTES
#include "rich.c"

Settings settings = {.font = (char *)"", .mono_font = (char *)"Mono", .font_size = 12};

static Rich *made(GtkTextBuffer *b)
{
	Rich *r = g_new0(Rich, 1);
	r->buf = b;
	r->ppp = 1;
	r->tail = para_default;
	return r;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	static int once;
	if (!once++)
		gtk_init_check(NULL, NULL);     /* (its types; there's no display) */
	g_autofree char *f = g_strdup_printf("%s/fuzz-%d.txt", g_get_tmp_dir(), (int)getpid());
	g_file_set_contents(f, (const char *)data, size, NULL);
	for (int e = ENC_AUTO; e < ENC_COUNT; e++) {
		gsize n;
		Format fmt;
		g_autofree char *t = file_load(f, e, &n, &fmt, NULL);
		g_assert(!t || (strlen(t) == n && g_utf8_validate(t, n, NULL)));
	}
	unlink(f);
	if (!rich_is_rtf(NULL, (const char *)data, size))
		return 0;
	g_autofree char *in = g_memdup2(data, size);      /* (no zero after it) */
	Rtf t = {.text = g_string_new(NULL), .runs = g_array_new(FALSE, FALSE, sizeof(Run)),
		 .paras = g_array_new(FALSE, FALSE, sizeof(Para)), .fonts = g_hash_table_new_full(NULL, NULL, NULL, font_free),
		 .colours = g_ptr_array_new_with_free_func(g_free), .font_name = g_string_new(NULL)};
	rtf_parse(&t, in, in + size);
	g_assert(g_utf8_validate(t.text->str, t.text->len, NULL) && g_utf8_strlen(t.text->str, -1) == t.chars);
	/* (a size of nothing, or less, is no size: the document's own) */
	static const char *const none[] = {"{\\rtf1\\fs0 x}", "{\\rtf1\\fs-24 x}"};
	for (guint i = 0; i < 2; i++)
		if (size == strlen(none[i]) && !memcmp(data, none[i], size))
			for (guint k = 0; k < t.runs->len; k++)
				g_assert(g_array_index(t.runs, Run, k).c.size == 0);
	int runs = t.runs->len;
	g_string_free(t.text, TRUE);
	g_array_free(t.runs, TRUE);
	g_array_free(t.paras, TRUE);
	g_hash_table_destroy(t.fonts);
	g_ptr_array_free(t.colours, TRUE);
	g_string_free(t.font_name, TRUE);
	if (runs > 300 || size > 20000)
		return 0;
	GtkTextBuffer *b = gtk_text_buffer_new(NULL);
	Rich *r = made(b);
	g_assert(rich_load(r, in, size, NULL));
	g_object_unref(b);
	g_free(r);
	return 0;
}
