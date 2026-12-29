/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Today's settings, in ~/.config/g4linux/today.ini: which widgets, in what order, the
 * weather's place and units, and the World Clock's cities. */
#include "today.h"

#include <string.h>

TodaySettings tset;

static const char *const keys[W_COUNT] = {"calendar", "reminders", "weather", "clock"};
static const char *const names[W_COUNT] = {"Calendar", "Reminders", "Weather", "World Clock"};

const char *widget_name(WidgetKind k) { return names[k]; }
const char *widget_key(WidgetKind k) { return keys[k]; }

static char *path(void)
{
	return g_build_filename(g_get_user_config_dir(), "g4linux", "today.ini", NULL);
}

static int key_kind(const char *s)
{
	for (int k = 0; k < W_COUNT; k++)
		if (!g_strcmp0(s, keys[k]))
			return k;
	return -1;
}

void tset_load(void)
{
	g_free(tset.weather_place);
	town_free(tset.town);
	for (int i = 0; i < 4; i++)
		g_free(tset.clocks[i]);
	memset(&tset, 0, sizeof tset);
	for (int k = 0; k < W_COUNT; k++) {
		tset.order[k] = k;
		tset.shown[k] = TRUE;
	}
	/* (the clocks until others are chosen, as seen from New Zealand) */
	static const char *const def[4] = {"Sydney", "London", "New York", "Tokyo"};
	for (int i = 0; i < 4; i++)
		tset.clocks[i] = g_strdup(def[i]);
	g_autofree char *p = path();
	g_autoptr(GKeyFile) kf = g_key_file_new();
	if (!g_key_file_load_from_file(kf, p, G_KEY_FILE_NONE, NULL))
		return;
	g_auto(GStrv) order = g_key_file_get_string_list(kf, "Today", "widgets", NULL, NULL);
	if (order) {
		gboolean seen[W_COUNT] = {0};
		int n = 0;
		for (int i = 0; order[i] && n < W_COUNT; i++) {
			int k = key_kind(order[i]);
			if (k >= 0 && !seen[k]) {
				seen[k] = TRUE;
				tset.order[n++] = k;
			}
		}
		/* Widgets new since the file was written go at the end. */
		for (int k = 0; k < W_COUNT; k++)
			if (!seen[k])
				tset.order[n++] = k;
	}
	g_auto(GStrv) hidden = g_key_file_get_string_list(kf, "Today", "hidden", NULL, NULL);
	for (int i = 0; hidden && hidden[i]; i++) {
		int k = key_kind(hidden[i]);
		if (k >= 0)
			tset.shown[k] = FALSE;
	}
	g_autofree char *wp = g_key_file_get_string(kf, "Today", "weather-place", NULL);
	if (wp && place_named(wp))
		tset.weather_place = g_strdup(wp);
	gsize n = 0;
	g_auto(GStrv) town = g_key_file_get_string_list(kf, "Today", "weather-town", &n, NULL);
	if (n == 5 && *town[0]) {
		tset.town = g_new0(Town, 1);
		tset.town->name = g_strdup(town[0]);
		tset.town->region = g_strdup(town[1]);
		tset.town->lat = CLAMP(g_ascii_strtod(town[2], NULL), -90, 90);
		tset.town->lon = CLAMP(g_ascii_strtod(town[3], NULL), -180, 180);
		tset.town->tzid = g_strdup(town[4]);
	}
	/* (Until 27.1's update 22 the unit was kept here. Fahrenheit was somebody's choice: it goes to where the whole Mac's is.) */
	char file[4096];
	if (g_key_file_get_boolean(kf, "Today", "fahrenheit", NULL) && g4_temp_file(file, sizeof file) && access(file, F_OK) != 0)
		temp_choose(TRUE);
	g_auto(GStrv) clocks = g_key_file_get_string_list(kf, "Today", "clocks", NULL, NULL);
	for (int i = 0; clocks && clocks[i] && i < 4; i++)
		if (place_named(clocks[i])) {
			g_free(tset.clocks[i]);
			tset.clocks[i] = g_strdup(clocks[i]);
		}
}

/* Every program's from now on: g4temp.h. */
void temp_choose(gboolean fahrenheit)
{
	char file[4096];
	if (!g4_temp_file(file, sizeof file))
		return;
	g_autofree char *dir = g_path_get_dirname(file);
	g_mkdir_with_parents(dir, 0700);
	g_file_set_contents(file, fahrenheit ? "unit=fahrenheit\n" : "unit=celsius\n", -1, NULL);
}

void tset_save(void)
{
	g_autofree char *p = path();
	g_autofree char *dir = g_path_get_dirname(p);
	g_mkdir_with_parents(dir, 0700);
	g_autoptr(GKeyFile) kf = g_key_file_new();
	const char *order[W_COUNT], *hidden[W_COUNT];
	int nh = 0;
	for (int i = 0; i < W_COUNT; i++) {
		order[i] = keys[tset.order[i]];
		if (!tset.shown[i])
			hidden[nh++] = keys[i];
	}
	g_key_file_set_string_list(kf, "Today", "widgets", order, W_COUNT);
	g_key_file_set_string_list(kf, "Today", "hidden", hidden, nh);
	g_key_file_set_string(kf, "Today", "weather-place", tset.weather_place ? tset.weather_place : "");
	if (tset.town) {
		char lat[G_ASCII_DTOSTR_BUF_SIZE], lon[G_ASCII_DTOSTR_BUF_SIZE];
		const char *town[] = {tset.town->name, tset.town->region, g_ascii_formatd(lat, sizeof lat, "%.2f", tset.town->lat),
				      g_ascii_formatd(lon, sizeof lon, "%.2f", tset.town->lon), tset.town->tzid};
		g_key_file_set_string_list(kf, "Today", "weather-town", town, 5);
	}
	g_key_file_set_string_list(kf, "Today", "clocks", (const char *const *)tset.clocks, 4);
	g_key_file_save_to_file(kf, p, NULL);
}
