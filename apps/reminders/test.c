/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Tests of the store, in a folder of their own: make test */
#include <string.h>
#include <glib/gstdio.h>
#include "reminders.h"
#include "repeat.h"

static int passes, fails;
#define CHECK(ok, ...) do { if (ok) passes++; else { fails++; g_print("FAIL %s:%d: ", __FILE__, __LINE__); \
	g_print(__VA_ARGS__); g_print("\n"); } } while (0)

/* As the window does: what's changed so far is one step. */
static void turn(void)
{
	while (g_main_context_iteration(NULL, FALSE))
		;
}

static FileUndoResult go(gboolean redo)
{
	g_autofree char *p = NULL;
	rem_reload();
	FileUndoResult r = rem_undo(redo, &p);
	rem_reload();
	return r;
}

static Reminder *titled(const char *t)
{
	for (guint i = 0; i < rem_reminders()->len; i++)
		if (!strcmp(((Reminder *)rem_reminders()->pdata[i])->title, t))
			return rem_reminders()->pdata[i];
	return NULL;
}

static Reminder *add(List *l, const char *t)
{
	Reminder *r = rem_reminder_new(l, t);
	rem_reminder_save(r);
	turn();
	return r;
}

static void retitle(Reminder *r, const char *t)
{
	g_free(r->title);
	r->title = g_strdup(t);
	rem_reminder_save(r);
}

static void undo_tests(void)
{
	g_print("undo\n");
	List *a = rem_default_list();
	turn();
	rem_undo_start();
	CHECK(go(FALSE) == FILE_UNDO_NONE, "nothing to undo");
	Reminder *r = add(a, "Milk");
	CHECK(go(FALSE) == FILE_UNDO_DONE && !titled("Milk"), "a new one goes");
	CHECK(go(TRUE) == FILE_UNDO_DONE && titled("Milk"), "and is back");
	r = titled("Milk");
	retitle(r, "Oat milk");
	turn();
	CHECK(go(FALSE) == FILE_UNDO_DONE && titled("Milk") && !titled("Oat milk"), "its old title");
	CHECK(go(TRUE) == FILE_UNDO_DONE && titled("Oat milk"), "its new one");

	/* done with its subtask: one step */
	r = titled("Oat milk");
	Reminder *sub = rem_reminder_new(a, "Barista one");
	sub->parent = g_strdup(r->uid);
	rem_reminder_save(sub);
	turn();
	retitle(r, "Oat milk!");        /* (its title first, in the same go: the file twice) */
	r->done = sub->done = TRUE;
	r->done_at = sub->done_at = 1000000;
	rem_reminder_save(r);
	rem_reminder_save(sub);
	turn();
	go(FALSE);
	CHECK(titled("Oat milk") && !titled("Oat milk")->done && !titled("Barista one")->done, "both not done, in one step");

	/* deleted with its subtask */
	rem_reminder_delete(titled("Oat milk"));
	turn();
	CHECK(!titled("Barista one"), "(deleted)");
	go(FALSE);
	CHECK(titled("Oat milk") && titled("Barista one") && titled("Barista one")->parent, "both back, one in the other");

	/* moved to another list, and that list deleted */
	List *b = rem_list_new("Shopping", rem_colours[1]);
	turn();
	rem_reminder_move(titled("Oat milk"), b);
	turn();
	CHECK(titled("Barista one")->list == b, "(moved)");
	rem_list_delete(b);
	turn();
	CHECK(!titled("Oat milk") && rem_lists()->len == 1, "(the list deleted)");
	CHECK(go(FALSE) == FILE_UNDO_DONE && rem_lists()->len == 2 && titled("Oat milk"), "a list deleted is back, with what was in it");
	Reminder *m = titled("Oat milk");
	CHECK(m && !strcmp(m->list->name, "Shopping") && !strcmp(m->list->colour, rem_colours[1]), "with its name and colour");
	go(FALSE);
	CHECK(titled("Oat milk")->list == rem_default_list() && titled("Barista one")->list == rem_default_list(), "moved back");
	go(FALSE);
	CHECK(rem_lists()->len == 1, "the new list gone");
	for (int i = 0; i < 3; i++)
		CHECK(go(TRUE) == FILE_UNDO_DONE, "redo %d", i);
	CHECK(rem_lists()->len == 1 && !titled("Oat milk"), "all of it again");
	for (int i = 0; i < 3; i++)
		go(FALSE);

	/* the arrows of a time: one step */
	r = titled("Oat milk");
	for (int i = 1; i < 6; i++) {
		r->due = 1800000000 + i * 60;
		r->due_time = TRUE;
		rem_undo_tag("info");
		rem_reminder_save(r);
		turn();
	}
	go(FALSE);
	CHECK(titled("Oat milk")->due == 0, "a time set by its arrows, in one step");

	/* changed by another program since */
	r = titled("Oat milk");
	retitle(r, "Soy milk");
	turn();
	g_autofree char *path = g_strdup(r->path), *text = NULL;
	g_file_get_contents(path, &text, NULL, NULL);
	g_autofree char *new = g_strconcat(text, "\r\n", NULL);
	g_file_set_contents(path, new, -1, NULL);
	CHECK(go(FALSE) == FILE_UNDO_CHANGED && titled("Soy milk"), "what something else wrote is left alone");

	/* deleted here, and back since in another list (moved there on another device) */
	{
		List *l = rem_list_new("Elsewhere", rem_colours[2]);
		turn();
		g_autofree char *dir = g_path_get_dirname(add(l, "Something")->path), *there = g_build_filename(dir, "from-a-server.ics", NULL), *ics = NULL;
		Reminder *x = add(rem_default_list(), "Lemons");
		g_file_get_contents(x->path, &ics, NULL, NULL);
		rem_reminder_delete(x);
		turn();
		g_file_set_contents(there, ics, -1, NULL);
		int lemons = 0;
		CHECK(go(FALSE) == FILE_UNDO_CHANGED, "not made a second one of");
		for (guint i = 0; i < rem_reminders()->len; i++)
			lemons += !strcmp(((Reminder *)rem_reminders()->pdata[i])->title, "Lemons");
		CHECK(lemons == 1, "there's one (%d)", lemons);
	}

	for (int i = 0; i < 100; i++) {
		g_autofree char *t = g_strdup_printf("Item %d", i);
		add(rem_default_list(), t);
	}
	int n = 0;
	while (go(FALSE) == FILE_UNDO_DONE)
		n++;
	CHECK(n == 60, "sixty steps kept (%d)", n);
}

/* A reminder due then, repeating so, ticked at that moment: when it's due next ("" if it's done for good). */
static char *next_due(const char *due, const char *rule, const char *at)
{
	g_autofree char *text = g_strdup_printf("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:x\r\nBEGIN:VTODO\r\nUID:u\r\n"
		"SUMMARY:x\r\nDTSTART%s\r\nDUE%s\r\nRRULE:%s\r\nEND:VTODO\r\nEND:VCALENDAR\r\n", due, due, rule);
	icalcomponent *c = icalparser_parse_string(text);
	g_autoptr(GTimeZone) z = g_time_zone_new_local();
	g_autoptr(GDateTime) t = g_date_time_new_from_iso8601(at, z);
	icalcomponent *done = repeat_tick(c, g_date_time_to_unix(t));
	char *r = g_strdup("");
	if (done) {
		icalcomponent *v = icalcomponent_get_first_component(c, ICAL_VTODO_COMPONENT);
		struct icaltimetype d = icalcomponent_get_due(v), s = icalcomponent_get_dtstart(v);
		CHECK(!repeat_cmp(d, s), "%s %s: it starts when it's due", due, rule);
		CHECK(icalcomponent_get_status(icalcomponent_get_first_component(done, ICAL_VTODO_COMPONENT)) == ICAL_STATUS_COMPLETED, "done");
		CHECK(strcmp(icalcomponent_get_uid(done), "u") && !strcmp(icalcomponent_get_uid(c), "u"), "a UID of its own");
		CHECK(!strstr(icalcomponent_as_ical_string(done), "RRULE"), "the record doesn't repeat");
		g_free(r);
		r = d.is_date ? g_strdup_printf("%04d-%02d-%02d", d.year, d.month, d.day)
			      : g_strdup_printf("%04d-%02d-%02d %02d:%02d", d.year, d.month, d.day, d.hour, d.minute);
		icalproperty *p = icalcomponent_get_first_property(v, ICAL_RRULE_PROPERTY);
		if (icalproperty_get_rrule(p).count)
			{
			g_autofree char *q = r;
			r = g_strdup_printf("%s x%d", q, icalproperty_get_rrule(p).count);
		}
		icalcomponent_free(done);
	}
	icalcomponent_free(c);
	return r;
}

static void repeat_tests(void)
{
	g_print("repeating\n");
	static const struct { const char *due, *rule, *at, *next; } T[] = {
		{";VALUE=DATE:20261222", "FREQ=DAILY", "2026-12-22T10:00:00", "2026-12-23"},
		{";VALUE=DATE:20261222", "FREQ=DAILY", "2026-12-20T10:00:00", "2026-12-23"},        /* early */
		{";VALUE=DATE:20261201", "FREQ=DAILY", "2026-12-22T10:00:00", "2026-12-22"},        /* weeks late: once */
		{":20261222T090000", "FREQ=DAILY", "2026-12-22T09:05:00", "2026-12-23 09:00"},
		{":20261222T090000", "FREQ=DAILY", "2026-12-24T08:00:00", "2026-12-24 09:00"},
		{":20261222T090000", "FREQ=DAILY", "2026-12-24T09:30:00", "2026-12-25 09:00"},
		{":20260926T090000", "FREQ=DAILY", "2026-09-26T09:30:00", "2026-09-27 09:00"},      /* the clocks change */
		{":20270403T090000", "FREQ=DAILY", "2027-04-03T09:30:00", "2027-04-04 09:00"},
		{";VALUE=DATE:20261225", "FREQ=WEEKLY;BYDAY=MO,TU,WE,TH,FR", "2026-12-25T10:00:00", "2026-12-28"},
		{";VALUE=DATE:20261222", "FREQ=WEEKLY", "2026-12-22T10:00:00", "2026-12-29"},
		{";VALUE=DATE:20261222", "FREQ=WEEKLY;INTERVAL=2", "2026-12-30T10:00:00", "2027-01-05"},
		{";VALUE=DATE:20270131", "FREQ=MONTHLY;BYMONTHDAY=28,29,30,31;BYSETPOS=-1", "2027-01-31T10:00:00", "2027-02-28"},
		{";VALUE=DATE:20270228", "FREQ=MONTHLY;BYMONTHDAY=28,29,30,31;BYSETPOS=-1", "2027-02-28T10:00:00", "2027-03-31"},
		{";VALUE=DATE:20270228", "FREQ=MONTHLY;BYMONTHDAY=28,29,30;BYSETPOS=-1", "2027-02-28T10:00:00", "2027-03-30"},
		{";VALUE=DATE:20280229", "FREQ=YEARLY;BYMONTHDAY=28,29;BYMONTH=2;BYSETPOS=-1", "2028-02-29T10:00:00", "2029-02-28"},
		{";VALUE=DATE:20261222", "FREQ=DAILY;COUNT=3", "2026-12-22T10:00:00", "2026-12-23 x2"},
		{";VALUE=DATE:20261222", "FREQ=DAILY;COUNT=5", "2026-12-24T10:00:00", "2026-12-24 x3"},
		{";VALUE=DATE:20261222", "FREQ=DAILY;COUNT=1", "2026-12-22T10:00:00", ""},
		{";VALUE=DATE:20261222", "FREQ=DAILY;UNTIL=20261223", "2026-12-22T10:00:00", "2026-12-23"},
		{";VALUE=DATE:20261223", "FREQ=DAILY;UNTIL=20261223", "2026-12-23T10:00:00", ""},
		{":20261222T200000Z", "FREQ=DAILY", "2026-12-23T09:30:00", "2026-12-23 20:00"},     /* 9:00 here is 20:00 UTC */
	};
	for (guint i = 0; i < G_N_ELEMENTS(T); i++) {
		gint64 t0 = g_get_monotonic_time();
		g_autofree char *n = next_due(T[i].due, T[i].rule, T[i].at);
		int ms = (int)((g_get_monotonic_time() - t0) / 1000);
		CHECK(ms < 200, "%s took %d ms", T[i].rule, ms);
		CHECK(!strcmp(n, T[i].next), "DUE%s %s at %s: %s, not %s", T[i].due, T[i].rule, T[i].at, n, T[i].next);
	}
	g_autoptr(GDateTime) d31 = g_date_time_new_local(2027, 1, 31, 0, 0, 0), leap = g_date_time_new_local(2028, 2, 29, 0, 0, 0);
	for (int i = REPEAT_DAY; i < REPEAT_OTHER; i++) {
		g_autofree char *a = rem_repeat_rule(i, g_date_time_to_unix(d31)), *b = rem_repeat_rule(i, g_date_time_to_unix(leap));
		CHECK(rem_repeat_of(a) == (Repeat)i && rem_repeat_of(b) == (Repeat)i, "%s is known again (%s, %s)", rem_repeat_names[i], a, b);
	}
	CHECK(rem_repeat_of("FREQ=WEEKLY;BYDAY=TU,TH") == REPEAT_OTHER && rem_repeat_of("FREQ=DAILY;COUNT=3") == REPEAT_OTHER, "others are kept as they are");

	/* in the store: ticked, saved, read again; undone in one step */
	Reminder *r = rem_reminder_new(rem_default_list(), "Water the plants");
	g_autoptr(GDateTime) now = g_date_time_new_now_local();
	g_autoptr(GDateTime) mid = g_date_time_new_local(g_date_time_get_year(now), g_date_time_get_month(now), g_date_time_get_day_of_month(now), 0, 0, 0);
	r->due = g_date_time_to_unix(mid);
	r->repeat = rem_repeat_rule(REPEAT_DAY, r->due);
	rem_reminder_save(r);
	turn();
	guint before = rem_reminders()->len;
	CHECK(rem_reminder_complete(r) && !r->done && r->due > g_date_time_to_unix(mid), "it's due tomorrow");
	turn();
	rem_load();
	int n_done = 0, n_open = 0;
	for (guint i = 0; i < rem_reminders()->len; i++) {
		Reminder *x = rem_reminders()->pdata[i];
		if (!strcmp(x->title, "Water the plants"))
			x->done ? n_done++ : n_open++;
	}
	CHECK(rem_reminders()->len == before + 1 && n_done == 1 && n_open == 1, "one done, one to do");
	go(FALSE);
	CHECK(rem_reminders()->len == before && titled("Water the plants")->due == g_date_time_to_unix(mid), "undone in one step");

	/* another program's own alarm, a quarter of an hour before, is still there after a change here */
	r = titled("Water the plants");
	g_autofree char *path = g_strdup(r->path), *text = NULL;
	g_file_get_contents(path, &text, NULL, NULL);
	g_auto(GStrv) two = g_strsplit(text, "END:VTODO", 2);
	g_autofree char *with = g_strconcat(two[0], "BEGIN:VALARM\r\nACTION:DISPLAY\r\nDESCRIPTION:x\r\nTRIGGER:-PT15M\r\nEND:VALARM\r\nEND:VTODO", two[1], NULL);
	g_file_set_contents(path, with, -1, NULL);
	rem_reload();
	r = titled("Water the plants");
	retitle(r, "Water them");
	g_free(g_steal_pointer(&text));
	g_file_get_contents(path, &text, NULL, NULL);
	CHECK(strstr(text, "TRIGGER:-PT15M") && strstr(text, "RRULE:FREQ=DAILY"), "another program's alarm is kept");
	g_free(r->repeat);
	r->repeat = NULL;
	rem_reminder_save(r);
	g_free(g_steal_pointer(&text));
	g_file_get_contents(path, &text, NULL, NULL);
	CHECK(!strstr(text, "RRULE") && !strstr(text, "DTSTART"), "no longer repeating");
	turn();
}

static void clear(const char *dir)
{
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *f;
	while (d && (f = g_dir_read_name(d))) {
		g_autofree char *p = g_build_filename(dir, f, NULL);
		if (g_file_test(p, G_FILE_TEST_IS_DIR) && !g_file_test(p, G_FILE_TEST_IS_SYMLINK))
			clear(p);
		else
			g_unlink(p);
	}
	if (d)
		g_dir_close(d);
	g_rmdir(dir);
}

int main(void)
{
	g_autofree char *home = g_dir_make_tmp("reminders-test-XXXXXX", NULL);
	g_setenv("XDG_DATA_HOME", home, TRUE);
	rem_load();
	undo_tests();
	repeat_tests();
	clear(home);
	g_print("%d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}
