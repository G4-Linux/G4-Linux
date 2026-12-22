/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-calendar --self-test: changing parts of a repeating event, as the popover and
 * dragging do (only this occurrence, this and those after), deleting them, and undo,
 * checked against the occurrences that result. It works in a calendar of its own,
 * "Self Test", which it takes away afterwards. For the test scripts; prints PASS or
 * FAIL for each check. */
#include "cal.h"
#include <glib/gstdio.h>

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>

static int passed, failed;

static void check(const char *what, gboolean ok)
{
	printf("%s %s\n", ok ? "PASS" : "FAIL", what);
	if (ok)
		passed++;
	else
		failed++;
}

static GArray *occs(Calendar *c)
{
	GArray *all = store_range(day_start(2027, 2, 1), day_start(2027, 6, 1), TRUE);
	GArray *out = g_array_new(FALSE, TRUE, sizeof(Occ));
	for (guint i = 0; i < all->len; i++)
		if (g_array_index(all, Occ, i).ev->cal == c)
			g_array_append_val(out, g_array_index(all, Occ, i));
	g_array_unref(all);
	return out;
}

static Occ *find_on(GArray *a, int y, int m, int d)
{
	gint64 day = day_start(y, m, d);
	for (guint i = 0; i < a->len; i++) {
		Occ *o = &g_array_index(a, Occ, i);
		if (day_floor(o->start) == day)
			return o;
	}
	return NULL;
}

static int count_at(GArray *a, int minutes)
{
	int n = 0;
	for (guint i = 0; i < a->len; i++)
		n += minute_of_day(g_array_index(a, Occ, i).start) == minutes;
	return n;
}

/* What's changed so far is one step, as the window's main loop has it. */
static void step(void)
{
	while (g_main_context_iteration(NULL, FALSE))
		;
}

static gboolean holds(const char *path, const char *text)
{
	g_autofree char *now = NULL;
	return g_file_get_contents(path, &now, NULL, NULL) && strstr(now, text);
}

/* From here on no file can be written, as when the disk is full; or again they can. */
static void full_disk(gboolean full)
{
	struct rlimit l;
	getrlimit(RLIMIT_FSIZE, &l);
	l.rlim_cur = full ? 0 : l.rlim_max;
	signal(SIGXFSZ, SIG_IGN);
	setrlimit(RLIMIT_FSIZE, &l);
}

static int times_of(const char *uid)
{
	g_autoptr(GArray) all = store_range(day_start(2027, 8, 1), day_start(2027, 9, 1), TRUE);
	int n = 0;
	for (guint i = 0; i < all->len; i++)
		n += !g_strcmp0(g_array_index(all, Occ, i).ev->uid, uid) || !g_strcmp0(g_array_index(all, Occ, i).summary, "Daily");
	return n;
}

static Occ on_the_sixth(const char *uid)
{
	Occ o = {.ev = event_find_uid(uid)};
	o.start = o.rid = day_at(day_start(2027, 8, 6), 9 * 60);
	o.end = o.start + 3600;
	return o;
}

/* An event goes while something holds an occurrence of it (an open menu, a question): it's told. */
static void held_tests(Calendar *c, Calendar *other)
{
	gint64 s = day_at(day_start(2027, 9, 2), 9 * 60);
	Event *e = event_new(c, s, s + 3600, FALSE, "Held");
	g_autofree char *uid = g_strdup(e->uid), *path = g_build_filename(c->dir, e->file, NULL), *text = NULL;
	Occ a = {.ev = e, .start = s}, b = {.ev = event_new(c, s, s + 3600, FALSE, "Another")}, d = {.ev = event_new(other, s, s + 3600, FALSE, "Elsewhere")};
	occ_hold(&a);
	occ_hold(&b);
	occ_hold(&d);
	g_file_get_contents(path, &text, NULL, NULL);
	g_auto(GStrv) parts = g_strsplit(text, "SUMMARY:Held", 2);
	g_autofree char *theirs = g_strjoinv("SUMMARY:Held, by them", parts);
	g_file_set_contents(path, theirs, -1, NULL);
	store_reload_dir(c->dir);
	check("what holds an event that's changed meanwhile is told", !a.ev && !a.start && !a.deleted && b.ev && d.ev && event_find_uid(uid));
	a.ev = event_find_uid(uid);
	g_unlink(path);
	store_reload_dir(c->dir);
	check("...one that's deleted", !a.ev && a.deleted && b.ev && d.ev);
	g_autofree char *dir = g_strdup(other->dir);
	g_autofree char *hidden = g_build_filename(g_get_user_cache_dir(), "g4-calendar-self-test", NULL);
	g_rename(dir, hidden);
	store_rescan();
	check("...and all of a calendar's that goes", !d.ev && d.deleted && b.ev && !store_find_dir(dir));
	g_rename(hidden, dir);
	store_rescan();
	occ_let_go(&a);
	occ_let_go(&b);
	occ_let_go(&d);
	event_delete(b.ev, NULL);
}

/* A change that can't be saved: nothing of it is left, for a later save to write. */
static void full_tests(Calendar *c)
{
	gint64 s = day_at(day_start(2027, 8, 2), 9 * 60);
	Event *e = event_new(c, s, s + 3600, FALSE, "Daily");
	RepeatRule r = {.repeat = REPEAT_DAILY, .ends = ENDS_COUNT, .count = 8};
	rule_set(event_master(e), &r, FALSE);
	event_save(e, NULL);
	step();
	g_autofree char *uid = g_strdup(e->uid), *path = g_build_filename(c->dir, e->file, NULL);
	gboolean eight = times_of(uid) == 8;

	Occ o = on_the_sixth(uid);
	Event *split = NULL;
	GError *err = NULL;
	full_disk(TRUE);
	gboolean saved = occ_target(&o, SCOPE_FUTURE, &split, &err) && occ_save(o.ev, split, &err);
	full_disk(FALSE);
	step();
	check("this and those after, with a full disk: it isn't done, and that's said", eight && !saved && err);
	g_clear_error(&err);
	check("and the series goes on", times_of(uid) == 8);
	event_save(event_find_uid(uid), NULL);
	check("in its file too", holds(path, "COUNT=8"));

	/* the disk is full once the new series is there */
	o = on_the_sixth(uid);
	saved = occ_target(&o, SCOPE_FUTURE, &split, &err) != NULL;
	full_disk(TRUE);
	saved = saved && occ_save(o.ev, split, &err);
	full_disk(FALSE);
	step();
	check("nor are they there twice", !saved && err && times_of(uid) == 8);
	g_clear_error(&err);

	o = on_the_sixth(uid);
	full_disk(TRUE);
	saved = occ_delete(&o, SCOPE_ONE, &err);
	full_disk(FALSE);
	step();
	event_save(event_find_uid(uid), NULL);
	check("one that couldn't be deleted is still there", !saved && err && times_of(uid) == 8 && !holds(path, "EXDATE"));
	g_clear_error(&err);
	event_delete(event_find_uid(uid), NULL);
	step();
}

/* Undo, when Mail or a sync has written since. */
static void undo_tests(Calendar *c, Calendar *other)
{
	gint64 s = day_at(day_start(2027, 6, 1), 9 * 60);
	Event *e = event_new(c, s, s + 3600, FALSE, "Before");
	step();
	g_autofree char *uid = g_strdup(e->uid), *path = g_build_filename(c->dir, e->file, NULL), *text = NULL;
	icalcomponent_set_summary(event_master(e), "After");
	event_save(e, NULL);
	step();
	check("undone, and redone", store_undo(FALSE) == FILE_UNDO_DONE && holds(path, "SUMMARY:Before") && store_undo(TRUE) == FILE_UNDO_DONE &&
				    holds(path, "SUMMARY:After") && !g_strcmp0(icalcomponent_get_summary(event_master(event_find_uid(uid))), "After"));

	/* an answer from Mail, after the change */
	g_file_get_contents(path, &text, NULL, NULL);
	GString *g = g_string_new(text);
	g_string_replace(g, "SUMMARY:After", "ATTENDEE;PARTSTAT=ACCEPTED:mailto:tom@example.net\r\nSUMMARY:After", 1);
	g_file_set_contents(path, g->str, -1, NULL);
	check("not undone over another's change", store_undo(FALSE) == FILE_UNDO_CHANGED && holds(path, "PARTSTAT=ACCEPTED") && holds(path, "SUMMARY:After"));
	check("which is what's shown", g_strcmp0(event_master(event_find_uid(uid)) ? "yes" : NULL, NULL) &&
				       icalcomponent_get_first_property(event_master(event_find_uid(uid)), ICAL_ATTENDEE_PROPERTY));

	/* undone, then changed: no redo over it */
	e = event_find_uid(uid);
	icalcomponent_set_summary(event_master(e), "Again");
	event_save(e, NULL);
	step();
	store_undo(FALSE);
	g_file_set_contents(path, text, -1, NULL);
	check("nor redone", store_undo(TRUE) == FILE_UNDO_CHANGED && holds(path, "SUMMARY:After"));

	/* deleted, and a sync brings it back */
	store_rescan();
	event_delete(event_find_uid(uid), NULL);
	step();
	g_file_set_contents(path, g->str, -1, NULL);
	check("a deletion isn't undone over one that's back", store_undo(FALSE) == FILE_UNDO_CHANGED && holds(path, "PARTSTAT=ACCEPTED"));

	/* deleted, and it's back in another calendar */
	store_rescan();
	event_delete(event_find_uid(uid), NULL);
	step();
	g_autofree char *there = g_build_filename(other->dir, "from-a-server.ics", NULL);
	g_file_set_contents(there, text, -1, NULL);
	check("nor made a second one of", store_undo(FALSE) == FILE_UNDO_CHANGED && !g_file_test(path, G_FILE_TEST_EXISTS) && event_find_uid(uid));

	/* moved between calendars: one step, there and back */
	event_move_to(event_find_uid(uid), c, NULL);
	step();
	check("moved back to its calendar", store_undo(FALSE) == FILE_UNDO_DONE && event_find_uid(uid)->cal == other);
	check("and again", store_undo(TRUE) == FILE_UNDO_DONE && event_find_uid(uid)->cal == c);

	/* one that was in two calendars all along: deleted from one, and undone */
	g_file_set_contents(there, text, -1, NULL);
	store_rescan();
	event_delete(g_hash_table_lookup(c->by_file, strrchr(path, '/') + 1), NULL);
	step();
	check("a copy that was there before is no reason", store_undo(FALSE) == FILE_UNDO_DONE && g_file_test(path, G_FILE_TEST_EXISTS));
	g_string_free(g, TRUE);
}

static gboolean write_ics(const char *file, int n)
{
	GString *g = g_string_new("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//EN\r\n");
	for (int i = 0; i < n; i++)
		g_string_append_printf(g, "BEGIN:VEVENT\r\nUID:import-%d\r\nDTSTAMP:20261201T000000Z\r\nDTSTART:20270901T090000Z\r\n"
				       "DTEND:20270901T100000Z\r\nSUMMARY:Choir %d\r\nEND:VEVENT\r\n", i, i);
	g_string_append(g, "END:VCALENDAR\r\n");
	gboolean ok = g_file_set_contents(file, g->str, -1, NULL);
	g_string_free(g, TRUE);
	return ok;
}

/* A file imported again takes back what was changed here since, or it goes into the wrong calendar: it's one step for Undo. */
static void import_tests(Calendar *c, Calendar *other)
{
	int replaced = -1;
	g_autofree char *file = g_build_filename(other->dir, ".import.ics", NULL);
	check("a file imported", write_ics(file, 3) && import_ics(file, c, &replaced, NULL) == 3 && replaced == 0);
	step();
	Event *e = event_find_uid("import-1");
	if (!e)
		return;
	g_autofree char *path = g_build_filename(c->dir, e->file, NULL);
	icalcomponent_set_summary(event_master(e), "Changed here");
	event_save(e, NULL);
	step();
	check("and again: one that was changed is replaced, and that's known", import_ics(file, c, &replaced, NULL) == 3 && replaced == 1 &&
									       holds(path, "SUMMARY:Choir 1"));
	step();
	check("undone: the change is back", store_undo(FALSE) == FILE_UNDO_DONE && holds(path, "SUMMARY:Changed here") && event_find_uid("import-2"));
	check("done again, and undone", store_undo(TRUE) == FILE_UNDO_DONE && holds(path, "SUMMARY:Choir 1") &&
					store_undo(FALSE) == FILE_UNDO_DONE && holds(path, "SUMMARY:Changed here"));

	guint had = other->events->len;
	import_ics(file, other, &replaced, NULL);
	step();
	gboolean came = other->events->len == had + 3 && replaced == 0;
	check("into the wrong calendar, and undone: none of it is left", came && store_undo(FALSE) == FILE_UNDO_DONE && other->events->len == had);

	/* more than is kept: Undo doesn't take what was before it instead */
	write_ics(file, 2001);
	came = import_ics(file, other, &replaced, NULL) == 2001;
	step();
	check("a very large one isn't undone, nor what was before it", came && store_undo(FALSE) == FILE_UNDO_NONE && holds(path, "SUMMARY:Changed here") &&
								       other->events->len == had + 2001);
	g_unlink(file);
}

int self_test(void)
{
	store_load_now();
	store_undo_start();
	g_autofree char *root = vdir_root(DAV_CALDAV);
	g_autofree char *dir = vdir_create(root, NULL, "Self Test", "#34c759", NULL);
	store_rescan();
	Calendar *c = store_find_dir(dir);
	check("a calendar to test in", c != NULL);
	if (!c)
		return 1;

	/* Mondays at 9 am, eight of them, from 1 March 2027 (across 4 April's change). */
	gint64 s = day_at(day_start(2027, 3, 1), 9 * 60);
	Event *e = event_new(c, s, s + 3600, FALSE, "Weekly");
	g_autofree char *uid = g_strdup(e->uid);
	RepeatRule r = {.repeat = REPEAT_WEEKLY, .ends = ENDS_COUNT, .count = 8};
	rule_set(event_master(e), &r, FALSE);
	event_save(e, NULL);
	step();
	g_autoptr(GArray) a = occs(c);
	check("eight Mondays", a->len == 8 && count_at(a, 9 * 60) == 8);

	/* Only 15 March: at 11, and renamed. */
	Occ o = *find_on(a, 2027, 3, 15);
	icalcomponent *t = occ_target(&o, SCOPE_ONE, NULL, NULL);
	icalcomponent_set_summary(t, "Moved");
	gint64 ns = day_at(day_start(2027, 3, 15), 11 * 60);
	icalproperty *p = icalcomponent_get_first_property(t, ICAL_DTSTART_PROPERTY);
	set_prop_time(p, ns, FALSE);
	p = icalcomponent_get_first_property(t, ICAL_DTEND_PROPERTY);
	set_prop_time(p, ns + 3600, FALSE);
	event_save(e, NULL);
	step();
	g_array_unref(a);
	a = occs(c);
	Occ *m = find_on(a, 2027, 3, 15);
	check("only this one moved", a->len == 8 && m && minute_of_day(m->start) == 11 * 60 && !g_strcmp0(m->summary, "Moved"));
	check("the others stay at 9", count_at(a, 9 * 60) == 7);

	/* Delete only 22 March. */
	o = *find_on(a, 2027, 3, 22);
	occ_delete(&o, SCOPE_ONE, NULL);
	step();
	g_array_unref(a);
	a = occs(c);
	check("only that one deleted", a->len == 7 && !find_on(a, 2027, 3, 22));

	/* From 5 April on: at 2 pm. */
	o = *find_on(a, 2027, 4, 5);
	Event *split = NULL;
	t = occ_target(&o, SCOPE_FUTURE, &split, NULL);
	ns = day_at(day_start(2027, 4, 5), 14 * 60);
	p = icalcomponent_get_first_property(t, ICAL_DTSTART_PROPERTY);
	set_prop_time(p, ns, FALSE);
	p = icalcomponent_get_first_property(t, ICAL_DTEND_PROPERTY);
	set_prop_time(p, ns + 3600, FALSE);
	event_save(e, NULL);
	if (split)
		event_save(split, NULL);
	step();
	g_array_unref(a);
	a = occs(c);
	check("this and those after: a new series", split != NULL && split != e && g_strcmp0(split->uid, e->uid));
	check("before it, as they were", find_on(a, 2027, 3, 29) && minute_of_day(find_on(a, 2027, 3, 29)->start) == 9 * 60);
	check("from it, at 2 pm (across the change to standard time)", count_at(a, 14 * 60) == 3);
	check("none lost, none doubled", a->len == 7);

	/* Delete the new series from 12 April. */
	o = *find_on(a, 2027, 4, 12);
	occ_delete(&o, SCOPE_FUTURE, NULL);
	step();
	g_array_unref(a);
	a = occs(c);
	check("delete this and those after", a->len == 5 && find_on(a, 2027, 4, 5) && !find_on(a, 2027, 4, 12));

	/* Undo, twice: the deletion, then the split. */
	step();
	store_undo(FALSE);
	g_array_unref(a);
	a = occs(c);
	check("undo brings them back", a->len == 7);
	step();
	store_undo(FALSE);
	store_reload_dir(c->dir);
	g_array_unref(a);
	a = occs(c);
	check("undo the split", a->len == 7 && count_at(a, 14 * 60) == 0);
	e = event_find_uid(uid);           /* (read again by the undo) */
	check("the event is there after undo", e != NULL);
	if (!e)
		return 1;

	/* An all-day event moved a day by dragging. */
	Event *ad = event_new(c, day_start(2027, 5, 10), day_start(2027, 5, 11), TRUE, "Day off");
	Occ ao = {.ev = ad, .start = ad->start, .end = ad->end, .allday = TRUE};
	icalcomponent *at = occ_target(&ao, SCOPE_ALL, NULL, NULL);
	set_prop_time(icalcomponent_get_first_property(at, ICAL_DTSTART_PROPERTY), day_start(2027, 5, 11), TRUE);
	set_prop_time(icalcomponent_get_first_property(at, ICAL_DTEND_PROPERTY), day_start(2027, 5, 12), TRUE);
	event_save(ad, NULL);
	g_array_unref(a);
	a = occs(c);
	check("an all-day event moved a day", find_on(a, 2027, 5, 11) && !find_on(a, 2027, 5, 10));

	/* Its file as other programs will read it. */
	g_autofree char *path = g_build_filename(c->dir, e->file, NULL);
	g_autofree char *text = NULL;
	g_file_get_contents(path, &text, NULL, NULL);
	check("written with its zone, and the zone's rules", text && strstr(text, "DTSTART;TZID=Pacific/Auckland:20270301T090000") &&
						     strstr(text, "BEGIN:VTIMEZONE") && strstr(text, "TZID:Pacific/Auckland"));
	/* Another program (Mail's g4-calendar --answer) writes it: a change made here before that's heard of isn't put over it. */
	g_autoptr(GError) err = NULL;
	g_autofree char *theirs = NULL, *now = NULL;
	{
		GString *g = g_string_new(text);
		g_string_replace(g, "SUMMARY:Weekly", "SUMMARY:Theirs", 0);     /* (as long as it was) */
		theirs = g_string_free(g, FALSE);
	}
	store_watch(NULL);
	g_file_set_contents(path, theirs, -1, NULL);
	icalcomponent_set_summary(event_master(e), "Mine");
	gboolean saved = event_save(e, &err);
	g_file_get_contents(path, &now, NULL, NULL);
	check("not saved over another program's change", !saved && err && !g_strcmp0(now, theirs));
	g_clear_error(&err);
	while (g_main_context_iteration(NULL, FALSE))
		;
	e = event_find_uid(uid);
	check("and theirs is read", e && !g_strcmp0(icalcomponent_get_summary(event_master(e)), "Theirs"));
	/* and one that's only waited for (a file's time moves on every few ms: two writes in one, as long as each other, look the same) */
	g_usleep(20000);
	g_file_set_contents(path, text, -1, NULL);
	for (gint64 end = g_get_monotonic_time() + 5 * G_USEC_PER_SEC; g_get_monotonic_time() < end;) {
		g_main_context_iteration(NULL, FALSE);
		g_usleep(20000);
		e = event_find_uid(uid);
		if (e && !g_strcmp0(icalcomponent_get_summary(event_master(e)), "Weekly"))
			break;
	}
	check("a change is noticed by itself", e && !g_strcmp0(icalcomponent_get_summary(event_master(e)), "Weekly"));
	{
		g_autofree char *dir2 = vdir_create(root, NULL, "Self Test 2", "#ff9500", NULL);
		store_rescan();
		Calendar *other = store_find_dir(dir2);
		/* To another calendar: with what another program has just written in it, or not at all. And not over the same event there. */
		g_autofree char *there = g_build_filename(dir2, e->file, NULL);
		g_usleep(20000);
		g_file_set_contents(path, theirs, -1, NULL);
		gboolean moved = event_move_to(e, other, &err);
		g_clear_pointer(&now, g_free);
		g_file_get_contents(path, &now, NULL, NULL);
		check("not moved without another program's change", !moved && err && !g_strcmp0(now, theirs) && !g_file_test(there, G_FILE_TEST_EXISTS));
		g_clear_error(&err);
		g_file_set_contents(path, theirs, -1, NULL);
		store_reload_dir(c->dir);
		while (g_main_context_iteration(NULL, FALSE))
			;
		g_file_set_contents(there, text, -1, NULL);
		store_reload_dir(dir2);
		Event *here = NULL;
		for (guint i = 0; i < c->events->len; i++)
			if (!g_strcmp0(((Event *)c->events->pdata[i])->uid, uid))
				here = c->events->pdata[i];
		moved = here && event_move_to(here, other, &err);
		g_clear_pointer(&now, g_free);
		g_file_get_contents(there, &now, NULL, NULL);
		check("nor over the same event there", !moved && err && !g_strcmp0(now, text) && g_file_test(path, G_FILE_TEST_EXISTS));
		g_clear_error(&err);
		g_file_set_contents(path, theirs, -1, NULL);
		store_reload_dir(c->dir);
		g_unlink(there);
		store_reload_dir(dir2);
		e = event_find_uid(uid);
		moved = e && event_move_to(e, other, &err);
		g_clear_pointer(&now, g_free);
		g_file_get_contents(there, &now, NULL, NULL);
		check("then it's moved, with their change", moved && now && strstr(now, "SUMMARY:Theirs") && !g_file_test(path, G_FILE_TEST_EXISTS));
		g_clear_error(&err);
		e = event_find_uid(uid);
		check("and back", e && e->cal == other && event_move_to(e, c, NULL) && g_file_test(path, G_FILE_TEST_EXISTS));
		undo_tests(c, other);
		full_tests(c);
		import_tests(c, other);
		held_tests(c, other);
		vdir_delete(dir2, NULL);
		store_rescan();
		e = event_find_uid(uid);
	}
	g_unlink(path);
	check("nor one it deleted brought back", e && !event_save(e, &err) && !g_file_test(path, G_FILE_TEST_EXISTS));
	g_clear_error(&err);
	while (g_main_context_iteration(NULL, FALSE))
		;
	c->readonly = TRUE;
	Event *ro = c->events->len ? c->events->pdata[0] : NULL;
	check("a calendar that can't be changed isn't", ro && !event_delete(ro, &err) && err && strstr(err->message, "can’t be changed") && !event_save(ro, NULL));
	g_clear_error(&err);
	c->readonly = FALSE;

	vdir_delete(c->dir, &err);
	printf("self-test: %d passed, %d failed\n", passed, failed);
	return failed ? 1 : 0;
}
