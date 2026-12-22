/* Mail: an IMAP server's answers. The first byte chooses what was asked. */
#include "imap.c"
#include "fakeconn.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (!size)
		return 0;
	the_conn = (Conn){(const char *)data + 1, size - 1, 0};
	GError *e = NULL;
	Imap *im = g_new0(Imap, 1);
	im->line = g_string_new(NULL);
	im->caps = g_ptr_array_new_with_free_func(g_free);
	im->host = g_strdup("server");
	im->c = &the_conn;
	switch (data[0] % 9) {
	case 0: {
		imap_close(im);
		im = imap_connect("server", 993, TRUE, "me", "secret", data[0] & 64, &e);
		break;
	}
	case 1: {
		set_caps(im, "LIST-EXTENDED LIST-STATUS SPECIAL-USE");
		GPtrArray *out = g_ptr_array_new();
		imap_list(im, out, &e);
		g_ptr_array_free(out, TRUE);
		break;
	}
	case 2: {
		ImapSelected s;
		imap_select(im, "INBOX", FALSE, &s, &e);
		break;
	}
	case 3: {
		GArray *u = g_array_new(FALSE, FALSE, 4);
		if (imap_uid_search(im, "ALL", u, &e))
			g_free(uidset_from_array((guint32 *)(void *)u->data, u->len));
		g_array_free(u, TRUE);
		break;
	}
	case 4: case 5: {
		GPtrArray *out = g_ptr_array_new_with_free_func((GDestroyNotify)imap_header_free);
		imap_fetch_headers(im, "1:*", TRUE, out, &e);
		g_ptr_array_free(out, TRUE);
		break;
	}
	case 6: {
		GBytes *b = imap_fetch_message(im, 7, &e);
		if (b)
			g_bytes_unref(b);
		break;
	}
	case 7: {
		GArray *u = g_array_new(FALSE, FALSE, 4), *f = g_array_new(FALSE, FALSE, sizeof(int));
		guint64 ms = 0;
		imap_fetch_flags(im, "1:*", 0, u, f, &ms, &e);
		g_array_free(u, TRUE);
		g_array_free(f, TRUE);
		break;
	}
	case 8: {
		set_caps(im, "IDLE");
		gboolean ch;
		imap_idle(im, 1, &ch, &e);
		break;
	}
	}
	imap_close(im);
	g_clear_error(&e);
	return 0;
}
