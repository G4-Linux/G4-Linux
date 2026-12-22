/* SPDX-License-Identifier: GPL-2.0-or-later */
/* libsoup's sending, answered from the input: no network. Include before the source. */
#pragma once
#include <libsoup/soup.h>
#include <string.h>

static const char *ans_at, *ans_end;
static guint ans_status;

static void answers_from(const char *p, gsize n)
{
	ans_at = p;
	ans_end = p + n;
}

static GInputStream *fake_send(SoupSession *s, SoupMessage *m, GCancellable *c, GError **err)
{
	(void)s, (void)c;
	if (ans_at >= ans_end) {
		g_set_error_literal(err, G_IO_ERROR, G_IO_ERROR_CONNECTION_REFUSED, "no more answers");
		return NULL;
	}
	const char *nl = memchr(ans_at, '\n', ans_end - ans_at), *line_end = nl ? nl : ans_end;
	g_autofree char *line = g_strndup(ans_at, line_end - ans_at);
	const char *body = nl ? nl + 1 : ans_end;
	const char *stop = g_strstr_len(body, ans_end - body, "\n%%\n");
	ans_status = (guint)g_ascii_strtoull(line, NULL, 10);
	char *loc = strchr(line, ' ');
	SoupMessageHeaders *h = soup_message_get_response_headers(m);
	if (loc && g_utf8_validate(loc + 1, -1, NULL)) {
		soup_message_headers_replace(h, "Location", loc + 1);
		soup_message_headers_replace(h, "ETag", loc + 1);
	}
	ans_at = stop ? stop + 4 : ans_end;
	return g_memory_input_stream_new_from_data(g_memdup2(body, (stop ? stop : ans_end) - body), (stop ? stop : ans_end) - body, g_free);
}

static guint fake_status(SoupMessage *m)
{
	(void)m;
	return ans_status;
}

#define soup_session_send fake_send
#define soup_message_get_status fake_status
