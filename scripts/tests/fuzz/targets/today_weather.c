/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Today: the weather service's JSON. */
#include "weather.c"

TodaySettings tset;
const Place *place_named(const char *n) { (void)n; return NULL; }
const Place *place_for_zone(const char *z) { (void)z; return NULL; }
char *local_tzid(void) { return g_strdup("UTC"); }

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (parse((const char *)data, size, "Here")) {
		weather_words(w.symbol);
		weather_icon(w.symbol);
		g_free(temp_words(w.high));
		for (int i = 0; i < w.nhours; i++)
			g_free(temp_words(w.hours[i].temp));
	}
	return 0;
}
