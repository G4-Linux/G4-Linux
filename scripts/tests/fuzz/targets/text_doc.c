/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Text: a file of text in any encoding: opened whole, or not opened. Saved as it is, it's the same file
 * (but for line ends of more than one kind, which become the first's). */
#include "doc.c"

static gsize ends(const char *s, gsize n, gsize *crlf, gsize *cr)
{
	gsize lf = 0;
	*crlf = *cr = 0;
	for (gsize i = 0; i < n; i++) {
		gboolean two = s[i] == '\r' && i + 1 < n && s[i + 1] == '\n';
		if (two)
			(*crlf)++, i++;
		else if (s[i] == '\r')
			(*cr)++;
		else if (s[i] == '\n')
			lf++;
	}
	return lf;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	g_autofree char *f = g_strdup_printf("%s/fuzz-doc-%d.txt", g_get_tmp_dir(), (int)getpid());
	g_file_set_contents(f, (const char *)data, size, NULL);
	for (int e = ENC_AUTO; e < ENC_COUNT; e++) {
		gsize n = 0, m = 0, crlf, cr;
		Format fmt;
		g_autoptr(GError) err = NULL;
		g_autofree char *t = file_load(f, e, &n, &fmt, &err);
		if (!t) {
			g_assert(err && *err->message);
			continue;
		}
		g_assert(strlen(t) == n && g_utf8_validate(t, n, NULL));
		g_autofree char *out = encode(t, n, &fmt, &m, NULL);
		g_assert(out);
		gboolean wide = fmt.enc == ENC_UTF16LE || fmt.enc == ENC_UTF16BE;
		g_autofree char *plain = NULL;
		const char *look = (const char *)data;
		gsize len = size;
		if (wide) {     /* (its line ends are found in the text before they're made one) */
			int skip = fmt.bom ? 2 : 0;
			plain = from_utf16(data + skip, size - skip, fmt.enc == ENC_UTF16BE, &len, NULL);
			look = plain;
		}
		gsize lf = ends(look, len, &crlf, &cr);
		if ((lf > 0) + (crlf > 0) + (cr > 0) <= 1 && (m != size || memcmp(out, data, m)))
			g_error("saved as it was opened, %zu bytes became %zu (encoding %d)", size, m, fmt.enc);
	}
	unlink(f);
	return 0;
}
