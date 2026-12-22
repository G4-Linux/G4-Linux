/* Mail: a whole message (mime.c), everything the viewer and the store ask of one. */
#include "mime.c"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	GBytes *b = g_bytes_new(data, size);
	Message *m = mime_parse(b);
	gboolean html = FALSE;
	for (int w = 0; w < 2; w++) {
		const Part *p = mime_best_text(m, w, &html);
		if (p) {
			char *t = mime_part_text(p);
			g_assert(g_utf8_validate(t, -1, NULL));
			if (html) {
				char *x = html_to_text(t, strlen(t));
				g_assert(g_utf8_validate(x, -1, NULL));
				char *pv = make_preview(x, 220);
				g_free(pv);
				g_free(x);
				html_has_remote(t);
			}
			g_free(t);
		}
	}
	GPtrArray *at = g_ptr_array_new();
	mime_attachments(m, at);
	for (guint i = 0; i < at->len; i++) {
		const Part *p = at->pdata[i];
		/* a name to save under: never a path, never hidden */
		g_assert(!p->filename || (*p->filename && *p->filename != '.' && !strchr(p->filename, '/')));
		g_bytes_unref(mime_decode_body(p));
		if (p->cid)
			mime_find_cid(m, p->cid);
	}
	g_ptr_array_free(at, TRUE);
	const char *who[] = {m->from, m->to, m->cc, m->reply_to};
	for (int i = 0; i < 4; i++) {
		GPtrArray *l = addr_parse(who[i]);
		char *f = addr_list_format(l);
		for (guint k = 0; k < l->len; k++)
			addr_valid(((Addr *)l->pdata[k])->addr);
		g_free(f);
		addr_list_free(l);
	}
	mime_free(m);
	g_bytes_unref(b);
	return 0;
}
