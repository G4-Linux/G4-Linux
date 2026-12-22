/* SPDX-License-Identifier: GPL-2.0-or-later */
/* rrule.h's own search for thousands of made-up rules, against libical's (by days and more) and one that tries everything (by weeks
 * and less), and rules that never come true against the clock. Run by repeat-rules.sh.
 *
 *   repeat-rules                              the tests; the exit status says whether all passed
 *   repeat-rules --times RULE START N [FROM]  the first N times of a rule by the own search, one on a line (from a day on)
 */
#include "repeat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int passed, failed;
static guint32 seed = 20261222;

static int pick(int n)          /* 0 to n - 1, the same ones each time */
{
	seed = seed * 1664525u + 1013904223u;
	return (int)((seed >> 8) % (guint32)n);
}

static void ok(gboolean good, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void ok(gboolean good, const char *fmt, ...)
{
	good ? passed++ : failed++;
	if (good || failed > 40)
		return;
	va_list a;
	va_start(a, fmt);
	g_autofree char *s = g_strdup_vprintf(fmt, a);
	va_end(a);
	printf("FAIL %s\n", s);
}

static double seconds(void)     /* of processor, so a busy machine changes nothing */
{
	return (double)clock() / CLOCKS_PER_SEC;
}

/* The own search, whoever would have been asked. */
static Rule *own(struct icalrecurrencetype r, struct icaltimetype start, struct icaltimetype to)
{
	Rule *u = rule_new(r, start, to);
	if (u && u->it) {
		icalrecur_iterator_free(u->it);
		u->it = NULL;
	}
	return u;
}

/* Some of a range, in order: ",3,5,9"; below 0 too if asked. */
static void some(GString *out, const char *part, int lo, int hi, int most, gboolean minus)
{
	int n = 1 + pick(most), v = lo;
	g_string_append_printf(out, ";%s=", part);
	if (minus && pick(4) == 0) {
		g_string_append_printf(out, "-%d", 1 + pick(MIN(hi, 31)));
		return;
	}
	for (int i = 0; i < n; i++) {
		v += pick(MAX(1, (hi - lo) / most));
		if (v > hi)
			break;
		g_string_append_printf(out, "%s%d", i ? "," : "", v++);
	}
}

static void days(GString *out, gboolean nth)
{
	static const char *day[] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
	static const int which[] = {1, 2, 3, 4, 5, -1, -2};
	int have = 0, n = 1 + pick(4);
	g_string_append(out, ";BYDAY=");
	for (int i = 0; i < n; i++) {
		int d = pick(7);
		if (have & 1 << d)
			continue;
		g_string_append(out, have ? "," : "");
		have |= 1 << d;
		if (nth)
			g_string_append_printf(out, "%d", which[pick(7)]);
		g_string_append(out, day[d]);
	}
}

/* A rule, as it might be or as nobody would write it. */
static char *a_rule(int freq, gboolean date)
{
	static const char *name[] = {"SECONDLY", "MINUTELY", "HOURLY", "DAILY", "WEEKLY", "MONTHLY", "YEARLY"};
	GString *s = g_string_new("FREQ=");
	g_string_append(s, name[freq]);
	int every = pick(5) < 3 ? 1 : pick(8) ? 2 + pick(6) : 12 + pick(90);
	gboolean month = pick(3) == 0, mday = freq != 4 && pick(3) == 0, wday = pick(freq == 4 ? 2 : 3) == 0,
		 yday = freq == 6 && !month && !mday && pick(4) == 0;
	if (every > 1)
		g_string_append_printf(s, ";INTERVAL=%d", every);
	if (month)
		some(s, "BYMONTH", 1, 12, 4, FALSE);
	if (mday)
		some(s, "BYMONTHDAY", 1, 31, 4, TRUE);
	if (yday)
		some(s, "BYYEARDAY", 1, 366, 5, TRUE);
	if (wday)
		days(s, freq >= 5 && pick(2));
	if (!date) {
		if (pick(freq > 2 ? 5 : 3) == 0)
			some(s, "BYHOUR", 0, 23, 4, FALSE);
		if (pick(freq > 1 ? 5 : 3) == 0)
			some(s, "BYMINUTE", 0, 59, 4, FALSE);
		if (pick(freq > 0 ? 5 : 3) == 0)
			some(s, "BYSECOND", 0, 59, 4, FALSE);
	}
	if (freq >= 5 && (mday || wday || yday) && pick(3) == 0)
		some(s, "BYSETPOS", 1, 6, 2, TRUE);
	if (freq == 4 && pick(2))
		g_string_append(s, pick(2) ? ";WKST=SU" : ";WKST=TH");
	return g_string_free(s, FALSE);
}

static struct icaltimetype later(struct icaltimetype t, int days)
{
	icaltime_adjust(&t, days, 0, 0, 0);
	return t;
}

static gboolean same(struct icaltimetype a, struct icaltimetype b)
{
	return a.year == b.year && a.month == b.month && a.day == b.day && a.is_date == b.is_date &&
	       (a.is_date || (a.hour == b.hour && a.minute == b.minute && a.second == b.second));
}

static gint order(gconstpointer a, gconstpointer b)
{
	return icaltime_compare(*(const struct icaltimetype *)a, *(const struct icaltimetype *)b);
}

#define SOME 60

static gboolean listed(const short *a, int v, int last)
{
	for (; *a != ICAL_RECURRENCE_ARRAY_MAX; a++)
		if (v == (*a < 0 ? last + 1 + *a : *a))
			return TRUE;
	return FALSE;
}

/* By hand: every second, minute, hour, day or week that has its turn is tried, one after another. */
static int by_hand(struct icalrecurrencetype r, struct icaltimetype start, struct icaltimetype end, struct icaltimetype *out)
{
	gint64 unit = r.freq == ICAL_SECONDLY_RECURRENCE ? 1 : r.freq == ICAL_MINUTELY_RECURRENCE ? 60
		      : r.freq == ICAL_HOURLY_RECURRENCE ? 3600 : 86400;
	gboolean week = r.freq == ICAL_WEEKLY_RECURRENCE;
	GDate first, d;
	g_date_clear(&first, 1);
	g_date_set_dmy(&first, start.day, start.month, start.year);
	int wday0 = icaltime_day_of_week(start), back = week ? (wday0 - (int)r.week_start + 7) % 7 : 0, n = 0;
	gint64 from = start.hour * 3600 + start.minute * 60 + start.second, last_day = -1;
	gboolean fits = FALSE;
	for (gint64 at = week ? -back * 86400 : from / unit * unit;; at += unit * MAX(1, r.interval) * (week ? 7 : 1)) {
		for (int day = 0; day < (week ? 7 : 1); day++) {
			gint64 now = at + day * 86400;
			if (now < 0)
				continue;
			if (now / 86400 != last_day) {
				last_day = now / 86400;
				d = first;
				g_date_add_days(&d, (guint)last_day);
				int m = g_date_get_month(&d), y = g_date_get_year(&d), mday = g_date_get_day(&d);
				if (y > end.year || (y == end.year && (m > end.month || (m == end.month && mday > end.day))))
					return n;
				int wday = g_date_get_weekday(&d) % 7 + 1;
				fits = (r.by_month[0] == ICAL_RECURRENCE_ARRAY_MAX || listed(r.by_month, m, 0)) &&
				       (r.by_month_day[0] == ICAL_RECURRENCE_ARRAY_MAX ||
					listed(r.by_month_day, mday, g_date_get_days_in_month(m, y))) &&
				       (r.by_day[0] != ICAL_RECURRENCE_ARRAY_MAX ? listed(r.by_day, wday, 0) : !week || wday == wday0);
			}
			if (!fits)
				continue;
			int H = (int)(now / 3600 % 24), M = (int)(now / 60 % 60), S = (int)(now % 60);
			gboolean aH = r.by_hour[0] == ICAL_RECURRENCE_ARRAY_MAX, aM = r.by_minute[0] == ICAL_RECURRENCE_ARRAY_MAX,
				 aS = r.by_second[0] == ICAL_RECURRENCE_ARRAY_MAX;
			for (int h = unit <= 3600 ? H : 0; h <= (unit <= 3600 ? H : 23); h++) {
				if (start.is_date ? h != 0 : aH ? unit > 3600 && h != start.hour : !listed(r.by_hour, h, 0))
					continue;
				for (int m = unit <= 60 ? M : 0; m <= (unit <= 60 ? M : 59); m++) {
					if (start.is_date ? m != 0 : aM ? unit > 60 && m != start.minute : !listed(r.by_minute, m, 0))
						continue;
					for (int x = unit == 1 ? S : 0; x <= (unit == 1 ? S : 59); x++) {
						if (start.is_date ? x != 0 : aS ? unit > 1 && x != start.second : !listed(r.by_second, x, 0))
							continue;
						if (last_day == 0 && h * 3600 + m * 60 + x < from)
							continue;
						struct icaltimetype t = start;
						t.year = g_date_get_year(&d), t.month = g_date_get_month(&d), t.day = g_date_get_day(&d);
						t.hour = h, t.minute = m, t.second = x;
						if (n >= SOME || (r.count && n >= r.count) || icaltime_compare(t, end) > 0 ||
						    (!icaltime_is_null_time(r.until) && icaltime_compare(t, r.until) > 0))
							return n;
						out[n++] = t;
					}
				}
			}
		}
	}
}

static void compare(int count)
{
	static const int spans[] = {1, 12, 90, 1500, 3000, 9000, 22000};       /* days */
	int never = 0, everyday = 0, times = 0;
	for (int i = 0; i < count; i++) {
		int freq = i % 7;
		gboolean date = freq > 2 && pick(4) == 0;
		g_autofree char *base = a_rule(freq, date);
		struct icaltimetype start = icaltime_null_time();
		start.year = 1995 + pick(40), start.month = 1 + pick(12), start.day = 1 + pick(icaltime_days_in_month(start.month, start.year));
		start.is_date = date;
		if (!date)
			start.hour = pick(24), start.minute = pick(60), start.second = pick(3) ? 0 : pick(60);
		struct icaltimetype end = later(start, spans[freq]), at = later(start, pick(spans[freq]));
		g_autofree char *rule = pick(5) == 0 ? g_strdup_printf("%s;COUNT=%d", base, 1 + pick(40))
					: pick(5) == 0 ? g_strdup_printf("%s;UNTIL=%s", base, icaltime_as_ical_string(at)) : g_strdup(base);
		g_autofree char *from = g_strdup(icaltime_as_ical_string(start));
		struct icalrecurrencetype r = icalrecurrencetype_from_string(rule);
		if (r.freq == ICAL_NO_RECURRENCE) {
			ok(FALSE, "%s isn't taken by libical", rule);
			continue;
		}
		/* ours */
		struct icaltimetype got[SOME], got2[SOME], got3[SOME];
		int n = 0, n2 = 0, n3 = 0;
		Rule *u = own(r, start, end);
		for (; n < SOME && !icaltime_is_null_time(got[n] = rule_next(u)); n++);
		rule_free(u);
		while (n && icaltime_compare(got[n - 1], end) > 0)      /* (it goes on to the end of that day) */
			n--;
		gboolean good;
		if (freq < 5) {
			struct icaltimetype hand[SOME];
			int h = by_hand(r, start, end, hand);
			good = n == h;
			for (int k = 0; good && k < n; k++)
				good = same(got[k], hand[k]);
			ok(good, "%s from %s: %d times, not %d; the first %s, not %s (by hand)", rule, from, n, h,
			   n ? icaltime_as_ical_string(got[0]) : "-", h ? icaltime_as_ical_string(hand[0]) : "-");
			times += h;
		}
		/* one that never comes true takes libical long: enough to see a few of those */
		if (!n && freq >= 5) {
			u = own(r, start, icaltime_null_time());
			gboolean ever = !icaltime_is_null_time(rule_next(u));
			rule_free(u);
			if (!ever && ++never > 12)
				continue;
		}
		/* libical's (which loses count of the more frequent ones, and starts one of every other week in the wrong week if its
		 * start isn't one of its days or weeks begin on a Thursday) */
		struct icaltimetype want[SOME + 1];
		int w = 0;
		struct icalrecurrencetype q = r;
		if (icaltime_is_null_time(q.until) || icaltime_compare(end, q.until) < 0)
			q.until = end;
		gboolean count_on = freq > 2 && !(freq == 4 && r.interval > 1 && rule_has(r.by_day) &&
						  (r.week_start == ICAL_THURSDAY_WEEKDAY ||
						   !rule_in(r.by_day, ICAL_BY_DAY_SIZE, icaltime_day_of_week(start), 0)));
		icalrecur_iterator *it = count_on ? icalrecur_iterator_new(q, start) : NULL;
		for (; it && w < SOME && !icaltime_is_null_time(want[w] = icalrecur_iterator_next(it)); w++);
		if (it)
			icalrecur_iterator_free(it);
		qsort(want, w, sizeof want[0], order);
		good = !count_on || n == w;
		for (int k = 0; good && count_on && k < n; k++)
			good = same(got[k], want[k]);
		times += w;
		ok(good, "%s from %s: %d times, not %d; the first %s, not %s", rule, from, n, w, n ? icaltime_as_ical_string(got[0]) : "-",
		   w ? icaltime_as_ical_string(want[0]) : "-");
		/* from a later day on: what's left of the same ones */
		u = own(r, start, end);
		rule_from(u, at);
		for (; n2 < SOME && !icaltime_is_null_time(got2[n2] = rule_next(u)); n2++);
		rule_free(u);
		struct icaltimetype day = at;
		day.hour = day.minute = day.second = 0;
		int skip = 0;
		while (!r.count && skip < n && icaltime_compare(got[skip], day) < 0)
			skip++;
		good = n - skip <= n2;
		for (int k = skip; good && k < n; k++)
			good = same(got[k], got2[k - skip]);
		ok(good, "%s from %s, looked at from %s on: %d times, not %d", rule, from, icaltime_as_ical_string(at), n2, n - skip);
		/* and as the programs ask, whoever does the search */
		u = rule_new(r, start, end);
		everyday += u->it != NULL;
		rule_from(u, later(at, -2));
		for (; n3 < SOME && !icaltime_is_null_time(got3[n3] = rule_next(u)); n3++);
		rule_free(u);
		int a = 0, b = 0;
		while (a < n2 && icaltime_compare(got2[a], at) < 0)
			a++;
		while (b < n3 && icaltime_compare(got3[b], at) < 0)
			b++;
		good = TRUE;
		for (; good && a < n2 && b < n3 && icaltime_compare(got2[a], end) <= 0; a++, b++)
			good = same(got2[a], got3[b]);
		ok(good && (b < n3 || a == n2 || n3 == SOME || icaltime_compare(got2[a], end) > 0),
		   "%s from %s, asked for from %s on: not the same times", rule, from, icaltime_as_ical_string(at));
	}
	printf("%d rules, %d times; %d are libical's to do, %d never come true\n", count, times, everyday, never);
}

/* No rule may take long, however it's asked. */
static void quick(const char *rule, const char *from, int least)       /* (-1: some or none) */
{
	struct icalrecurrencetype r = icalrecurrencetype_from_string(rule);
	struct icaltimetype start = icaltime_from_string(from);
	if (r.freq == ICAL_NO_RECURRENCE) {
		ok(FALSE, "%s isn't taken by libical", rule);
		return;
	}
	for (int how = 0; how < 3; how++) {
		double t = seconds();
		int n = 0;
		/* a month on the screen; everything there is; a year, long after it began */
		Rule *u = rule_new(r, start, how == 0 ? later(start, 42) : how == 1 ? icaltime_null_time() : later(start, 8000));
		if (how == 2)
			rule_from(u, later(start, 7634));
		while (n < 1000 && !icaltime_is_null_time(rule_next(u)))
			n++;
		rule_free(u);
		t = seconds() - t;
		ok(t < (r.rscale ? 2 : .4), "%s: %.2f s of processor for %d times (%d)", rule, t, n, how);
		if (how == 1)
			ok(n >= least && (least || !n), "%s: %d times, not %d", rule, n, least);
	}
	free(r.rscale);                 /* (libical gives it away) */
}

static void never_true(void)
{
	static const char *freq[] = {"SECONDLY", "MINUTELY", "HOURLY", "DAILY", "WEEKLY", "MONTHLY", "YEARLY"};
	static const char *more[] = {"", ";COUNT=5", ";UNTIL=21000101T000000Z", ";INTERVAL=7", ";COUNT=1000000;INTERVAL=2"};
	for (guint f = 0; f < G_N_ELEMENTS(freq); f++) {
		for (guint m = 0; m < G_N_ELEMENTS(more); m++) {
			/* 30 February; the thirteenth month; a Monday that's a 29 February, and only in a year in 28 */
			g_autofree char *a = g_strdup_printf("FREQ=%s;BYMONTH=2;BYMONTHDAY=30%s", freq[f], more[m]);
			g_autofree char *b = g_strdup_printf("FREQ=%s;BYMONTH=13%s", freq[f], more[m]);
			g_autofree char *c = g_strdup_printf("FREQ=%s;BYMONTH=2;BYMONTHDAY=29;BYDAY=MO%s", freq[f], more[m]);
			if (f != 4)
				quick(a, "20270301T060000", 0);
			quick(b, "20270301T060000", 0);
			if (f != 4)
				quick(c, "20270301T060000", strstr(more[m], "INTERVAL") ? -1 : 1);
		}
	}
	/* times of the day that never come round */
	quick("FREQ=HOURLY;INTERVAL=24;BYHOUR=5", "20270301T060000", 0);
	quick("FREQ=MINUTELY;INTERVAL=60;BYMINUTE=5", "20270301T060000", 0);
	quick("FREQ=SECONDLY;INTERVAL=2;BYSECOND=1", "20270301T060000", 0);
	quick("FREQ=SECONDLY;BYSECOND=60", "20270301T060000", 0);
	quick("FREQ=DAILY;BYSECOND=60;COUNT=3", "20270301T060000", 0);
	/* the 53rd working day of a month; a leap day every other year, from an odd one */
	quick("FREQ=MONTHLY;BYDAY=MO,TU,WE,TH,FR;BYSETPOS=53", "20270301T060000", 0);
	quick("FREQ=YEARLY;BYDAY=MO;BYSETPOS=-60", "20270301T060000", 0);
	quick("FREQ=YEARLY;INTERVAL=2;BYMONTH=2;BYMONTHDAY=29", "20270301T060000", 0);
	quick("FREQ=YEARLY;BYWEEKNO=54", "20271231T060000", 0);
	quick("FREQ=YEARLY;INTERVAL=32767", "20270301T060000", 1);
	quick("FREQ=MONTHLY;INTERVAL=32767", "20270301", 1);
	quick("FREQ=SECONDLY", "20270301T060000", 1000);
	quick("FREQ=DAILY;COUNT=2000000000", "20270301", 1000);
	/* other calendars: their new year is found, what no calendar has isn't looked for */
	quick("RSCALE=CHINESE;FREQ=YEARLY", "20130210", 300);
	quick("RSCALE=HEBREW;FREQ=YEARLY;BYMONTH=5L;BYMONTHDAY=8;SKIP=FORWARD", "20140208", 1);
	quick("RSCALE=GREGORIAN;FREQ=MONTHLY;SKIP=FORWARD;COUNT=4", "20140131", 4);
	quick("RSCALE=CHINESE;FREQ=YEARLY;BYMONTH=1;BYMONTHDAY=31", "20270301", 1);
	quick("RSCALE=CHINESE;FREQ=MONTHLY;BYMONTHDAY=1;BYSETPOS=9", "20270301", 1);
	quick("RSCALE=CHINESE;FREQ=SECONDLY;BYMONTH=1;BYMONTHDAY=31", "20270301T060000", 1);
}

/* A reminder that repeats, ticked: whatever its rule, that takes no time, and it's due next as the rule says. */
static void ticked(const char *rule, const char *due, gint64 now, const char *next)
{
	g_autofree char *text = g_strdup_printf("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:x\r\nBEGIN:VTODO\r\nUID:1\r\nDUE:%s\r\n"
						"RRULE:%s\r\nSUMMARY:Bins\r\nEND:VTODO\r\nEND:VCALENDAR\r\n", due, rule);
	icalcomponent *cal = icalparser_parse_string(text);
	double t = seconds();
	icalcomponent *done = repeat_tick(cal, now);
	t = seconds() - t;
	icalcomponent *todo = icalcomponent_get_first_component(cal, ICAL_VTODO_COMPONENT);
	const char *is = done ? icaltime_as_ical_string(icalcomponent_get_due(todo)) : "over";
	ok(!strcmp(is, next), "%s, due %s and ticked: %s, not %s", rule, due, is, next);
	ok(t < .4, "%s, ticked: %.2f s of processor", rule, t);
	if (done)
		icalcomponent_free(done);
	icalcomponent_free(cal);
}

static void reminders(void)
{
	gint64 now = 1810000000;                /* 11 May 2027, 01:46:40 */
	ticked("FREQ=DAILY", "20270501T090000Z", now, "20270511T090000Z");
	ticked("FREQ=WEEKLY;COUNT=5", "20270501T090000Z", now, "20270515T090000Z");
	ticked("FREQ=WEEKLY;COUNT=2", "20270501T090000Z", now, "over");
	ticked("FREQ=MINUTELY;INTERVAL=5", "20270101T000000Z", now, "20270511T015000Z");       /* (left for four months) */
	ticked("FREQ=SECONDLY;INTERVAL=10", "20200101T000000Z", now, "20270511T014650Z");
	ticked("FREQ=DAILY;BYHOUR=9,18", "20270510T180000Z", now, "20270511T090000Z");
	ticked("FREQ=SECONDLY;BYMONTH=2;BYMONTHDAY=30", "20270501T090000Z", now, "over");
	ticked("FREQ=MINUTELY;BYMONTH=2;BYMONTHDAY=30;COUNT=9", "20270501T090000Z", now, "over");
	ticked("FREQ=HOURLY;BYMONTH=2;BYMONTHDAY=30", "20270501T090000Z", now, "over");
	ticked("FREQ=DAILY;BYMONTH=2;BYMONTHDAY=30", "20270501T090000Z", now, "over");
	ticked("FREQ=WEEKLY;BYMONTH=13", "20270501T090000Z", now, "over");
	ticked("FREQ=MONTHLY;BYMONTH=2;BYMONTHDAY=30", "20270501T090000Z", now, "over");
	ticked("FREQ=YEARLY;BYMONTH=2;BYMONTHDAY=30", "20270501T090000Z", now, "over");
}

/* Rules people have, with their times written out (they're libical's too, but for the last three). */
static void known(void)
{
	static const struct { const char *rule, *start, *times; } t[] = {
		{"FREQ=WEEKLY;INTERVAL=2;BYDAY=MO,WE,FR", "19970901T090000", "19970901T090000 19970903T090000 19970905T090000 19970915T090000"},
		{"FREQ=MONTHLY;BYDAY=-1FR", "19970926T090000", "19970926T090000 19971031T090000 19971128T090000"},
		{"FREQ=MONTHLY;BYDAY=TU,WE,TH;BYSETPOS=3", "19970904T090000", "19970904T090000 19971007T090000 19971106T090000"},
		{"FREQ=MONTHLY;BYMONTHDAY=13;BYDAY=FR", "19970902T090000", "19980213T090000 19980313T090000 19981113T090000"},
		{"FREQ=YEARLY;INTERVAL=4;BYMONTH=11;BYDAY=TU;BYMONTHDAY=2,3,4,5,6,7,8", "19961105", "19961105 20001107 20041102"},
		{"FREQ=YEARLY;BYMONTH=2;BYMONTHDAY=29", "20240229", "20240229 20280229 20320229"},
		{"FREQ=DAILY;UNTIL=20270303T090000", "20270301T090000", "20270301T090000 20270302T090000 20270303T090000"},
		{"FREQ=HOURLY;INTERVAL=5", "20270301T200000", "20270301T200000 20270302T010000 20270302T060000 20270302T110000"},
		{"FREQ=YEARLY;BYWEEKNO=20;BYDAY=MO", "19970512T090000", "19970512T090000 19980511T090000 19990517T090000"},
		{"FREQ=YEARLY;BYWEEKNO=53", "20201230", "20201230 20261230 20321229"},
		{"FREQ=HOURLY;INTERVAL=5;BYHOUR=9,17", "20270301T090000", "20270301T090000 20270304T170000 20270306T090000 20270309T170000"},
	};
	for (guint i = 0; i < G_N_ELEMENTS(t); i++) {
		struct icalrecurrencetype r = icalrecurrencetype_from_string(t[i].rule);
		for (int how = 0; how < 3; how++) {
			struct icaltimetype start = icaltime_from_string(t[i].start);
			if (how == 2 && start.is_date)          /* (as icaltime_null_date() has it) */
				start.hour = start.minute = start.second = -1;
			Rule *u = how == 1 ? own(r, start, icaltime_null_time()) : rule_new(r, start, icaltime_null_time());
			GString *s = g_string_new(NULL);
			for (gsize k = 0; k < strlen(t[i].times) && s->len < strlen(t[i].times); k++)
				g_string_append_printf(s, "%s%s", k ? " " : "", icaltime_as_ical_string(rule_next(u)));
			ok(!strcmp(s->str, t[i].times), "%s from %s: %s", t[i].rule, t[i].start, s->str);
			g_string_free(s, TRUE);
			rule_free(u);
		}
	}
}

int main(int argc, char **argv)
{
	icalerror_set_errors_are_fatal(0);
	if (argc >= 5 && !strcmp(argv[1], "--times")) {
		Rule *u = own(icalrecurrencetype_from_string(argv[2]), icaltime_from_string(argv[3]), icaltime_null_time());
		if (u && argc > 5)
			rule_from(u, icaltime_from_string(argv[5]));
		for (int i = 0; u && i < atoi(argv[4]); i++) {
			struct icaltimetype t = rule_next(u);
			if (icaltime_is_null_time(t))
				break;
			puts(icaltime_as_ical_string(t));
		}
		if (u)
			rule_free(u);
		return 0;
	}
	known();
	compare(argc > 1 ? atoi(argv[1]) : 14000);
	never_true();
	reminders();
	printf("repeat rules: %d passed, %d failed\n", passed, failed);
	return failed != 0;
}
