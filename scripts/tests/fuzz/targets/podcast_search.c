/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Podcasts: the directory's answers to a search, redirections among them ("302 Location", as in fakesoup.h). */
#include "fakesoup.h"
#include "net.c"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	static Worker w;
	if (!w.soup)
		w.soup = soup_session_new();
	answers_from((const char *)data, size);
	Job j = {.kind = J_SEARCH, .url = (char *)"kōrero & co"};
	do_search(&w, &j);
	g_assert(j.found || j.why);
	for (guint i = 0; j.found && i < j.found->len; i++) {
		Found *f = j.found->pdata[i];
		g_assert(f->url && f->title && g_str_has_prefix(f->url, "http"));
		g_assert(!f->logo || g_str_has_prefix(f->logo, "https://gpodder.net"));
	}
	if (j.found)
		g_ptr_array_unref(j.found);
	g_free(j.why);
	return 0;
}
