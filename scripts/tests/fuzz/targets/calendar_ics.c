/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Calendar: an .ics file, as one a server sent and as one imported; its events, repeats,
 * times, alerts and changes to one of a series. */
#include "store.c"
#include "stubs.h"
#include "outside.h"

static void look(void)
{
	static const gint64 at[] = {1798714800, 0, 253402210800, -62000000000};
	for (guint k = 0; k < G_N_ELEMENTS(at); k++) {
		GArray *a = store_range(at[k], at[k] + 42 * DAY, TRUE);
		g_assert(a->len <= 200000);
		int n[42];
		store_day_counts(at[k], 42, n);
		for (guint i = 0; i < a->len && i < 20; i++) {
			Occ *o = &g_array_index(a, Occ, i);
			g_free(fmt_span(o->start, o->end, o->allday));
			g_free(fmt_date(o->start));
			event_rule_words(o->ev);
			if (o->comp)
				alert_words(event_alert(o->comp), o->allday);
			day_diff(o->start, o->end);
			iso_week(o->start);
			week_start_of(o->start);
		}
		if (a->len && k == 0) {
			Occ o = g_array_index(a, Occ, a->len / 2);
			undo_begin();
			undo_mark(o.ev);
			if (o.comp) {
				Event *split = NULL;
				icalcomponent *c = occ_target(&o, a->len & 1 ? SCOPE_ONE : SCOPE_FUTURE, &split);
				if (c) {
					RepeatRule r;
					rule_get(c, &r);
					event_set_alert(c, 30, FALSE);
				}
				event_save(o.ev, NULL);
			}
			occ_delete(&o, SCOPE_ONE, NULL);
			undo_end();
		}
		g_array_unref(a);
	}
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	static int once;
	if (!once++) {
		g_setenv("TZ", "Pacific/Auckland", TRUE);
		settings.hidden = g_hash_table_new(g_str_hash, g_str_equal);
		time_init();
	}
	outside_begin("ics");
	Calendar *c = g_new0(Calendar, 1);
	c->dir = g_strdup(inside);
	c->id = g_strdup("x");
	c->name = g_strdup("X");
	c->visible = TRUE;
	c->events = g_ptr_array_new_with_free_func((GDestroyNotify)event_free);
	c->by_file = g_hash_table_new(g_str_hash, g_str_equal);
	calendars = g_ptr_array_new_with_free_func((GDestroyNotify)calendar_free);
	g_ptr_array_add(calendars, c);
	store_loaded = TRUE;
	g_autofree char *f = g_build_filename(inside, "a.ics", NULL), *in = g_build_filename(sandbox, "in.bin", NULL);
	if (size && data[size - 1] % 2) {
		g_file_set_contents(f, (const char *)data, size, NULL);
		store_reload_dir(inside);
	} else {
		g_file_set_contents(in, (const char *)data, size, NULL);
		import_ics(in, c, NULL);
		export_ics(c, in, NULL);
	}
	look();
	index_write(c);
	store_reload_dir(inside);
	while (undo_possible())
		undo_last();
	g_ptr_array_unref(calendars);
	calendars = NULL;
	unlink(in);
	outside_check();
	return 0;
}
