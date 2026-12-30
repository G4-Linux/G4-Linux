/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * What the Browser opens with: its start page, or a page of the person's own. Kept in settings.ini:
 *
 *   [start]
 *   opens-with=home                  (anything else, or nothing: the start page)
 *   home=https://example.co.nz/      as it was typed
 */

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
