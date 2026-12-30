/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * What the Browser opens with: its start page, or a page of the person's own; and the start page itself, with their
 * bookmarks in it. Kept in settings.ini:
 *
 *   [start]
 *   opens-with=home                  (anything else, or nothing: the start page)
 *   home=https://example.co.nz/      as it was typed
 *   new-tabs=blank                   (anything else, or nothing: the start page)
 *
 * The start page is g4-start:page, made here each time it's asked for: START_FILE, with links to the first bookmarks. It's
 * no file with an address that a page could try, and nothing on the disk holds the list a second time. No website sees
 * it: the scheme is "display isolated", so WebKit refuses a frame, a picture, a link or a window of a page elsewhere that
 * has this address; fetch() and the like may not reach another origin; the answer says that nobody may frame it; and
 * what's asked for from a tab that isn't showing one of these pages itself gets no answer at all. Nothing on the page can
 * run: titles are escaped, and the answer allows no script and no request to anywhere (the bookmarks' icons are in the page itself).
 *
 * (Not webkit_web_view_load_html: such a page isn't in the tab's history, and Back would no longer lead to it.) Somebody's
 * own ~/.config/g4-browser/start.html is opened as the file it is.
 */
#define START_MARKS 12      /* so many bookmarks are on it */
#define START_HERE "<!-- bookmarks -->"
#define START_RULES "default-src 'none'; style-src 'unsafe-inline'; img-src data:; form-action https:; base-uri 'none'; frame-ancestors 'none'"

static char *start_choice(const char *key)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *path = settings_path();
	return g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL) ? g_key_file_get_string(k, "start", key, NULL) : NULL;
}

static void start_choose(const char *key, const char *value)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *path = settings_path(), *dir = g_path_get_dirname(path);
	g_key_file_load_from_file(k, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
	g_key_file_set_string(k, "start", key, value);
	g_mkdir_with_parents(dir, 0700);
	g_key_file_save_to_file(k, path, NULL);
}

/* What somebody typed as the address of their page, made whole ("example.co.nz" is https://example.co.nz). NULL: it's no
 * address of a website, nor of a file that's there. (The address box would search the web for it.) */
static char *home_address(const char *typed)
{
	g_autofree char *t = g_strstrip(g_strdup(typed ? typed : ""));
	if (!*t)
		return NULL;
	g_autofree char *uri = to_uri(t);
	if (!uri || (g_str_has_prefix(uri, SEARCH) && !strstr(t, "://")))
		return NULL;
	if (g_str_has_prefix(uri, "file://")) {
		g_autofree char *file = g_filename_from_uri(uri, NULL, NULL);
		return file && g_file_test(file, G_FILE_TEST_IS_REGULAR) ? g_steal_pointer(&uri) : NULL;
	}
	g_autoptr(GUri) u = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED | G_URI_FLAGS_ENCODED, NULL);
	const char *host = u ? g_uri_get_host(u) : NULL, *scheme = u ? g_uri_get_scheme(u) : "";
	if ((strcmp(scheme, "http") && strcmp(scheme, "https")) || !host || !*host || *host == '.' || strpbrk(uri, " \t\r\n"))
		return NULL;
	return g_steal_pointer(&uri);
}

/* The page of their own, if that's chosen and there is one; or NULL. */
static char *home_page(void)
{
	g_autofree char *with = start_choice("opens-with"), *typed = start_choice("home");
	return g_strcmp0(with, "home") ? NULL : home_address(typed);
}

/* ---- The start page ---- */

static void start_marks(GString *page)
{
	guint n = 0;
	for (guint i = 0; i < marks->len && n < START_MARKS; i++) {
		const char *line = marks->pdata[i], *tab = strchr(line, '\t');
		if (!tab || !worth_keeping(line))
			continue;
		g_autofree char *raw = g_strndup(line, tab - line), *uri = g_utf8_make_valid(raw, -1), *title = g_utf8_make_valid(tab + 1, -1);
		cairo_surface_t *s = icon_of(raw);
		g_autofree char *icon = s ? icon_words(s) : NULL, *picture = icon ? g_strdup_printf("<img alt=\"\" src=\"%s\">", icon) : g_strdup("");
		g_autofree char *start = g_markup_printf_escaped("  <li><a href=\"%s\" title=\"%s\">", uri, *title ? title : uri);
		g_autofree char *name = g_markup_escape_text(*title ? title : uri, -1), *link = g_strconcat(start, picture, name, "</a>\n", NULL);
		g_string_append(page, n++ ? "" : "<ul class=\"marks\">\n");
		g_string_append(page, link);
	}
	if (n)
		g_string_append(page, "</ul>\n");
	if (n == START_MARKS && marks->len > START_MARKS)
		g_string_append(page, "<p class=\"all\">All bookmarks are in the menu.</p>\n");
}

static void on_start_request(WebKitURISchemeRequest *req, gpointer unused)
{
	WebKitWebView *v = webkit_uri_scheme_request_get_web_view(req);
	const char *uri = webkit_uri_scheme_request_get_uri(req);
	g_autofree char *file = NULL;
	g_autoptr(GError) err = NULL;
	if (!v || !own_page(uri) || !own_page(webkit_web_view_get_uri(v))) {
		err = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED, "This page is the Browser's own.");
		webkit_uri_scheme_request_finish_error(req, err);
		return;
	}
	GString *page = g_string_new(NULL);
	if (!strcmp(uri, BLANK_PAGE)) {
		g_string_append(page, "<!DOCTYPE html><meta charset=\"utf-8\"><style>:root { color-scheme: light dark; background: #f5f5f7 }"
		                      " @media (prefers-color-scheme: dark) { :root { background: #1e1e20 } }</style>");
	} else if (g_file_get_contents(START_FILE, &file, NULL, &err)) {
		const char *here = strstr(file, START_HERE);
		g_string_append_len(page, file, here ? here - file : (gssize)strlen(file));
		if (here) {
			start_marks(page);
			g_string_append(page, here + strlen(START_HERE));
		}
	} else {
		webkit_uri_scheme_request_finish_error(req, err);
		g_string_free(page, TRUE);
		return;
	}
	gsize size = page->len;
	g_autoptr(GInputStream) in = g_memory_input_stream_new_from_data(g_string_free(page, FALSE), size, g_free);
	g_autoptr(WebKitURISchemeResponse) answer = webkit_uri_scheme_response_new(in, size);
	SoupMessageHeaders *h = soup_message_headers_new(SOUP_MESSAGE_HEADERS_RESPONSE);
	soup_message_headers_append(h, "Content-Security-Policy", START_RULES);
	soup_message_headers_append(h, "Cache-Control", "no-store");
	webkit_uri_scheme_response_set_http_headers(answer, h);      /* (it takes them) */
	webkit_uri_scheme_response_set_content_type(answer, "text/html");
	webkit_uri_scheme_request_finish_with_response(req, answer);
}

static void start_page_ready(WebKitWebContext *c)
{
	webkit_web_context_register_uri_scheme(c, "g4-start", on_start_request, NULL, NULL);
	webkit_security_manager_register_uri_scheme_as_display_isolated(webkit_web_context_get_security_manager(c), "g4-start");
	g_autofree char *with = start_choice("new-tabs");
	tabs_blank = !g_strcmp0(with, "blank");
}
