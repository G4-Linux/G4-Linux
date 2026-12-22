/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Ticking reminders from Today: make today-test && ./today-test (a home of its own, in a new folder) */
#include "today.h"
#include <glib/gstdio.h>
#include <string.h>

GtkApplication *app;
static int passes, fails;
#define CHECK(ok, ...) do { if (ok) passes++; else { fails++; g_print("FAIL %d: ", __LINE__); g_print(__VA_ARGS__); g_print("\n"); } } while (0)

static char *path, *dir;

static char *text(void)
{
	char *t = NULL;
	g_file_get_contents(path, &t, NULL, NULL);
	return t ? t : g_strdup("");
}

static int files(void)
{
	int n = 0;
	GDir *d = g_dir_open(dir, 0, NULL);
	for (const char *f; (f = g_dir_read_name(d));)
		n += g_str_has_suffix(f, ".ics");
	g_dir_close(d);
	return n;
}

static void change(const char *from, const char *to)
{
	g_autofree char *t = text();
	g_auto(GStrv) p = g_strsplit(t, from, -1);
	CHECK(g_strv_length(p) > 1, "'%s' is there: %s", from, t);
	g_autofree char *u = g_strjoinv(to, p);
	g_file_set_contents(path, u, -1, NULL);
}

static TReminder *fresh(GPtrArray **all, const char *rule)
{
	GDir *d = g_dir_open(dir, 0, NULL);
	for (const char *f; (f = g_dir_read_name(d));)
		if (g_str_has_suffix(f, ".ics")) {
			g_autofree char *p = g_build_filename(dir, f, NULL);
			g_unlink(p);
		}
	g_dir_close(d);
	g_autoptr(GDateTime) now = g_date_time_new_now_local();
	g_autofree char *day = g_date_time_format(now, "%Y%m%d");
	g_autofree char *t = g_strdup_printf("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:x\r\nBEGIN:VTODO\r\nUID:one\r\nDTSTAMP:20261201T000000Z\r\n"
					     "SUMMARY:Bins\r\nDUE;VALUE=DATE:%s\r\n%sEND:VTODO\r\nEND:VCALENDAR\r\n", day, rule);
	g_file_set_contents(path, t, -1, NULL);
	*all = reminders_due();
	CHECK((*all)->len == 1, "one due");
	return (*all)->pdata[0];
}

int main(void)
{
	g_autofree char *home = g_dir_make_tmp("today-test.XXXXXX", NULL);
	g_setenv("XDG_DATA_HOME", home, TRUE);
	dir = g_build_filename(home, "g4linux", "reminders", "home", NULL);
	g_mkdir_with_parents(dir, 0700);
	path = g_build_filename(dir, "one.ics", NULL);
	GPtrArray *all;
	const char *weekly = "RRULE:FREQ=WEEKLY;COUNT=5\r\n";

	TReminder *r = fresh(&all, weekly);
	g_autofree char *was = text();
	CHECK(reminder_set_done(r, TRUE) && files() == 2, "ticked");
	CHECK(reminder_set_done(r, FALSE) && files() == 1, "unticked");
	g_autofree char *a = text();
	CHECK(!strcmp(a, was), "just as it was");
	g_ptr_array_unref(all);

	/* a note added in Reminders since */
	r = fresh(&all, weekly);
	g_autofree char *was2 = text();
	char *due = strstr(was2, "DUE;VALUE=DATE:");
	g_autofree char *day = g_strndup(due, strcspn(due, "\r\n"));
	reminder_set_done(r, TRUE);
	change("SUMMARY:Bins", "DESCRIPTION:Blue one\r\nSUMMARY:Bins and glass");
	CHECK(reminder_set_done(r, FALSE), "unticked");
	g_autofree char *b = text();
	CHECK(strstr(b, "Blue one") && strstr(b, "Bins and glass"), "the change is kept: %s", b);
	CHECK(strstr(b, day) && strstr(b, "COUNT=5") && !strstr(b, "STATUS:COMPLETED"), "due as it was: %s", b);
	CHECK(files() == 1 && !r->done, "and the completed one is gone");
	CHECK(reminder_set_done(r, TRUE) && files() == 2, "ticked again");
	g_ptr_array_unref(all);

	/* put on another day since */
	r = fresh(&all, weekly);
	reminder_set_done(r, TRUE);
	g_autofree char *t = text();
	char *d2 = strstr(t, "DUE;VALUE=DATE:");
	g_autofree char *next = g_strndup(d2, strcspn(d2, "\r\n"));
	change(next, "DUE;VALUE=DATE:20300101");
	CHECK(reminder_set_done(r, FALSE), "unticked");
	g_autofree char *c = text();
	CHECK(strstr(c, "20300101") && files() == 1, "the new day is kept: %s", c);
	g_ptr_array_unref(all);

	/* deleted since */
	r = fresh(&all, weekly);
	reminder_set_done(r, TRUE);
	g_unlink(path);
	CHECK(!reminder_set_done(r, FALSE) && !g_file_test(path, G_FILE_TEST_EXISTS), "not brought back");
	g_ptr_array_unref(all);

	/* one that doesn't repeat */
	r = fresh(&all, "");
	reminder_set_done(r, TRUE);
	change("SUMMARY:Bins", "SUMMARY:Bins out");
	reminder_set_done(r, FALSE);
	g_autofree char *e = text();
	CHECK(strstr(e, "Bins out") && !strstr(e, "STATUS:COMPLETED") && files() == 1, "not repeating: %s", e);
	g_ptr_array_unref(all);
	g_print("today: %d passed, %d failed (in %s)\n", passes, fails, home);
	return fails ? 1 : 0;
}
