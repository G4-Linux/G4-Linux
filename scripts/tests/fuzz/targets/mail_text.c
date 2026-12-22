/* Mail: HTML made into text, and the small decoders. The first byte chooses. */
#include "mime.c"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (!size)
		return 0;
	char *s = g_strndup((const char *)data + 1, size - 1);     /* (up to a NUL, as a header or text is) */
	char *r = NULL;
	switch (data[0] % 8) {
	case 0: case 1: case 2: {
		char *u = g_utf8_make_valid(s, -1);
		r = html_to_text(u, strlen(u));
		g_assert(g_utf8_validate(r, -1, NULL));
		html_has_remote(u);
		g_free(u);
		break;
	}
	case 3:
		r = rfc2047_decode(s);
		g_assert(g_utf8_validate(r, -1, NULL));
		break;
	case 4: {
		r = mutf7_decode(s);
		if (g_utf8_validate(r, -1, NULL))
			g_free(mutf7_encode(r));
		break;
	}
	case 5: {
		GPtrArray *l = addr_parse(s);
		r = addr_list_format(l);
		addr_list_free(l);
		break;
	}
	case 6:
		parse_rfc5322_date(s);
		r = flowed_to_text(s, size & 1);
		break;
	case 7: {
		g_bytes_unref(b64_decode(s, strlen(s)));
		g_bytes_unref(uu_decode(s, strlen(s)));
		g_bytes_unref(qp_decode(s, strlen(s), FALSE));
		char *nl = strchr(s, '\n');
		if (nl)
			*nl++ = 0;
		r = charset_to_utf8(nl ? nl : s, -1, nl ? s : NULL);
		g_assert(g_utf8_validate(r, -1, NULL));
		break;
	}
	}
	g_free(r);
	g_free(s);
	return 0;
}
