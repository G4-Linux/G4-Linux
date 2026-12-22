/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The times a repeat rule gives, one after another, without ever searching for long.
 *
 *   Rule *u = rule_new(rrule, start, to);     start: its first time, as the clock on the wall shows it; to: nothing after it is
 *                                             wanted (null: no end). NULL: no rule
 *   rule_from(u, at);                         nothing before that day is wanted (with a COUNT it changes nothing: they're counted)
 *   struct icaltimetype t = rule_next(u);     null: no more
 *   rule_free(u);
 *
 * libical tries one time after another until one fits. With a rule that never comes true (every second of a 30 February) that's
 * every second until the year 2582, and for one by months or years nothing ends it sooner either; and any invitation and any
 * calendar somebody subscribes to can bring one. So libical gets the everyday ones, which it finds at once: by days, weeks, months
 * or years, where the start is one of the rule's own times. The rest is looked through here, day by day, no further than asked
 * for and never more than RULE_STEPS. For the everyday ones both give the same times: scripts/tests/repeat-rules.sh compares them.
 * Calendar, Reminders and Today have a copy each. */
#ifndef RRULE_H
#define RRULE_H
#include <glib.h>
#include <libical/ical.h>

#define RULE_STEPS 1000000              /* days and times looked at, for one rule: under a second on a G4 */
#define RULE_YEAR 2582                  /* no rule goes on after it (libical's own limit) */

typedef struct {
	int n;                          /* its number, from a day long ago */
	int y, m, d, wday, yday;        /* (Sunday is 1; 1 January is 1) */
} RuleDay;

typedef struct {
	icalrecur_iterator *it;         /* an everyday one: libical's */
	struct icalrecurrencetype r;
	struct icaltimetype start;
	int every, first_sec;
	guint64 hours, minutes, seconds;        /* the ones of a day, an hour and a minute that fit, a bit each */
	RuleDay day0, day;              /* the start's, and the one being looked at */
	int from, to;                   /* days wanted */
	int sec;                        /* where to go on in that day; -1: it hasn't been looked at yet */
	int period, pos, total;         /* BYSETPOS: the month or year it's in, how many days have fitted, and will in all */
	int given, steps;
} Rule;

static inline gboolean rule_has(const short *a)
{
	return a[0] != ICAL_RECURRENCE_ARRAY_MAX;
}

/* Is v in the list? Negative ones in it count from the end, where total is the last. */
static gboolean rule_in(const short *a, int size, int v, int total)
{
	for (int i = 0; i < size && a[i] != ICAL_RECURRENCE_ARRAY_MAX; i++)
		if (a[i] == v || (a[i] < 0 && total && total + 1 + a[i] == v))
			return TRUE;
	return FALSE;
}

static RuleDay rule_day(int y, int m, int d)
{
	GDate g;
	g_date_clear(&g, 1);
	g_date_set_dmy(&g, d, m, y);
	return (RuleDay){(int)g_date_get_julian(&g), y, m, d, g_date_get_weekday(&g) % 7 + 1, (int)g_date_get_day_of_year(&g)};
}

static void rule_tomorrow(RuleDay *x)
{
	x->n++;
	x->wday = x->wday % 7 + 1;
	x->yday++;
	if (++x->d <= 28 || x->d <= icaltime_days_in_month(x->m, x->y))
		return;
	x->d = 1;
	if (++x->m > 12)
		x->y++, x->m = 1, x->yday = 1;
}

/* The week it's in, from the day weeks begin on: a week is the year's that has four days of it or more. */
static int rule_week(const Rule *u, const RuleDay *x, int *year, int *weeks)
{
	int mid = x->yday - (x->wday - u->r.week_start + 7) % 7 + 3;
	*year = x->y;
	if (mid < 1)
		mid += icaltime_days_in_year(--*year);
	else if (mid > icaltime_days_in_year(x->y))
		mid -= icaltime_days_in_year((*year)++);
	*weeks = (mid - 1) / 7 + 1 + (icaltime_days_in_year(*year) - mid) / 7;
	return (mid - 1) / 7 + 1;
}

/* Is it the turn of its year, month, week or day? (Every other week, every third month...) */
static gboolean rule_turn(const Rule *u, const RuleDay *x)
{
	int year = x->y, weeks;
	switch (u->r.freq) {
	case ICAL_YEARLY_RECURRENCE:
		if (rule_has(u->r.by_week_no))
			rule_week(u, x, &year, &weeks);
		return (year - u->day0.y) % u->every == 0;
	case ICAL_MONTHLY_RECURRENCE:
		return ((x->y - u->day0.y) * 12 + x->m - u->day0.m) % u->every == 0;
	case ICAL_WEEKLY_RECURRENCE:
		return ((x->n - (x->wday - u->r.week_start + 7) % 7) - (u->day0.n - (u->day0.wday - u->r.week_start + 7) % 7)) / 7 %
		       u->every == 0;
	case ICAL_DAILY_RECURRENCE:
		return (x->n - u->day0.n) % u->every == 0;
	default:
		return TRUE;            /* (counted by the time: rule_time) */
	}
}

/* Does the day fit what the rule says about days? What it doesn't say is as at its start. */
static gboolean rule_fits(const Rule *u, const RuleDay *x)
{
	const struct icalrecurrencetype *r = &u->r;
	gboolean year = r->freq == ICAL_YEARLY_RECURRENCE, month = r->freq == ICAL_MONTHLY_RECURRENCE;
	gboolean mday = rule_has(r->by_month_day), yday = rule_has(r->by_year_day), week = rule_has(r->by_week_no),
		 wday = rule_has(r->by_day), special = yday || week || (wday && !mday);
	if (rule_has(r->by_month) ? !rule_in(r->by_month, ICAL_BY_MONTH_SIZE, x->m, 0) : year && !special && x->m != u->day0.m)
		return FALSE;
	if (mday ? !rule_in(r->by_month_day, ICAL_BY_MONTHDAY_SIZE, x->d, icaltime_days_in_month(x->m, x->y))
		 : (year || month) && !special && x->d != u->day0.d)
		return FALSE;
	if (yday && !rule_in(r->by_year_day, ICAL_BY_YEARDAY_SIZE, x->yday, icaltime_days_in_year(x->y)))
		return FALSE;
	if (week) {
		int y, weeks, w = rule_week(u, x, &y, &weeks);
		if (!rule_in(r->by_week_no, ICAL_BY_WEEKNO_SIZE, w, weeks))
			return FALSE;
	}
	if (!wday)
		return !(r->freq == ICAL_WEEKLY_RECURRENCE || (week && !mday && !yday)) || x->wday == u->day0.wday;
	for (int i = 0; i < ICAL_BY_DAY_SIZE && r->by_day[i] != ICAL_RECURRENCE_ARRAY_MAX; i++) {
		if ((int)icalrecurrencetype_day_day_of_week(r->by_day[i]) != x->wday)
			continue;
		/* (the second Monday, the last Friday: of the month or, in a rule by years that names none, of the year) */
		int nth = icalrecurrencetype_day_position(r->by_day[i]);
		gboolean of_year = year && !rule_has(r->by_month);
		int at = of_year ? x->yday : x->d, days = of_year ? icaltime_days_in_year(x->y) : icaltime_days_in_month(x->m, x->y);
		if (!nth || !(year || month) || nth == (at - 1) / 7 + 1 || -nth == (days - at) / 7 + 1)
			return TRUE;
	}
	return FALSE;
}

/* Is there a time in the day that's being looked at? With BYSETPOS (the first working day, the last...) that takes counting. */
static gboolean rule_today(Rule *u)
{
	const RuleDay *x = &u->day;
	gboolean in = rule_turn(u, x) && rule_fits(u, x);
	gboolean year = u->r.freq == ICAL_YEARLY_RECURRENCE;
	if (rule_has(u->r.by_set_pos) && (year || u->r.freq == ICAL_MONTHLY_RECURRENCE)) {
		int period = year ? x->y : x->y * 12 + x->m;
		if (u->period != period) {      /* (each is begun at its first day: rule_from) */
			u->period = period;
			u->pos = u->total = 0;
			for (RuleDay z = *x; z.y == x->y && (year || z.m == x->m); rule_tomorrow(&z), u->steps++)
				u->total += rule_turn(u, &z) && rule_fits(u, &z);
		}
		in = in && rule_in(u->r.by_set_pos, ICAL_BY_SETPOS_SIZE, ++u->pos, u->total);
	}
	return in && x->n >= u->from;
}

/* The first bit from there on that's set, or top. */
static int rule_bit(guint64 bits, int from, int top)
{
	while (from < top && !(bits >> from & 1))
		from++;
	return from;
}

/* The first time in that day, from second s on, that fits; a day's length if none does. */
static int rule_time(Rule *u, int s)
{
	int unit = u->start.is_date ? 0 : u->r.freq == ICAL_HOURLY_RECURRENCE ? 3600 : u->r.freq == ICAL_MINUTELY_RECURRENCE ? 60
		   : u->r.freq == ICAL_SECONDLY_RECURRENCE ? 1 : 0;
	while (s < 86400 && ++u->steps < RULE_STEPS) {
		if (unit) {             /* every so many hours, minutes or seconds from its start */
			gint64 gone = (gint64)(u->day.n - u->day0.n) * (86400 / unit) + s / unit - u->first_sec / unit;
			int off = (int)(gone % u->every);
			if (off) {
				s = (s / unit + u->every - off) * unit;
				continue;
			}
		}
		int h = s / 3600, m = s / 60 % 60, x = s % 60;
		int h2 = rule_bit(u->hours, h, 24), m2 = rule_bit(u->minutes, m, 60), x2 = rule_bit(u->seconds, x, 60);
		if (h2 > h)
			s = h2 * 3600;
		else if (m2 > m)
			s = h * 3600 + m2 * 60;
		else if (x2 > x)
			s += x2 - x;
		else
			return s;
	}
	return 86400;
}

static guint64 rule_bits(const short *a, int size, gboolean any, int own, int top)
{
	guint64 out = !rule_has(a) ? any ? ~(guint64)0 : (guint64)1 << own : 0;
	for (int i = 0; i < size && a[i] != ICAL_RECURRENCE_ARRAY_MAX; i++)
		if (a[i] >= 0 && a[i] < top)
			out |= (guint64)1 << a[i];
	return out;
}

/* A calendar of another kind (RSCALE: the Chinese, the Hebrew...), or days moved that a month doesn't have (SKIP): only libical
 * knows those. It's asked about the start alone, which takes it no time. */
static gboolean rule_other_fits(const Rule *u)
{
	struct icalrecurrencetype one = u->r;
	if (rule_has(one.by_set_pos) || rule_has(one.by_week_no) || rule_has(one.by_year_day))
		return FALSE;
	one.freq = ICAL_DAILY_RECURRENCE;
	one.interval = one.count = 1;
	one.until = u->start;
	icalrecur_iterator *it = icalrecur_iterator_new(one, u->start);
	gboolean ok = it && !icaltime_is_null_time(icalrecur_iterator_next(it));
	if (it)
		icalrecur_iterator_free(it);
	return ok;
}

/* Go on from this day (to count the days that fit, from the first of its month or year). */
static void rule_go(Rule *u, struct icaltimetype at)
{
	u->day = rule_day(at.year, at.month, at.day);
	u->from = MAX(u->day0.n, u->day.n);
	if (rule_has(u->r.by_set_pos) && u->r.freq == ICAL_YEARLY_RECURRENCE)
		u->day = rule_day(at.year, 1, 1);
	else if (rule_has(u->r.by_set_pos) && u->r.freq == ICAL_MONTHLY_RECURRENCE)
		u->day = rule_day(at.year, at.month, 1);
	u->sec = u->period = -1;
}

static Rule *rule_new(struct icalrecurrencetype r, struct icaltimetype start, struct icaltimetype to)
{
	start.zone = NULL;
	if (start.is_date)              /* (icaltime_null_date() has -1 there) */
		start.hour = start.minute = start.second = 0;
	if (r.freq == ICAL_NO_RECURRENCE || !icaltime_is_valid_time(start) || start.year > RULE_YEAR ||
	    !g_date_valid_dmy(start.day, start.month, start.year) || start.hour < 0 || start.hour > 23 || start.minute < 0 ||
	    start.minute > 59 || start.second < 0 || start.second > 59)
		return NULL;
	Rule *u = g_new0(Rule, 1);
	if (r.week_start < ICAL_SUNDAY_WEEKDAY || r.week_start > ICAL_SATURDAY_WEEKDAY)
		r.week_start = ICAL_MONDAY_WEEKDAY;
	u->r = r;
	u->start = start;
	gboolean other = (r.rscale && g_ascii_strcasecmp(r.rscale, "GREGORIAN")) || r.skip == ICAL_SKIP_FORWARD ||
			 r.skip == ICAL_SKIP_BACKWARD;
	if (other && !rule_other_fits(u)) {     /* its start, and no more */
		icalrecurrencetype_clear(&u->r);
		u->r.freq = ICAL_DAILY_RECURRENCE;
		u->r.count = 1;
		u->r.week_start = ICAL_MONDAY_WEEKDAY;
		other = FALSE;
	}
	gboolean often = u->r.freq == ICAL_HOURLY_RECURRENCE || u->r.freq == ICAL_MINUTELY_RECURRENCE ||
			 u->r.freq == ICAL_SECONDLY_RECURRENCE;
	u->every = MAX(1, u->r.interval);
	u->day0 = rule_day(start.year, start.month, start.day);
	u->to = rule_day(RULE_YEAR, 12, 31).n;
	if (!icaltime_is_null_time(to) && to.year <= RULE_YEAR && g_date_valid_dmy(to.day, to.month, to.year))
		u->to = rule_day(to.year, to.month, to.day).n;
	if (start.is_date) {
		u->hours = u->minutes = u->seconds = 1;
	} else {
		u->first_sec = start.hour * 3600 + start.minute * 60 + start.second;
		u->hours = rule_bits(u->r.by_hour, ICAL_BY_HOUR_SIZE, often, start.hour, 24);
		u->minutes = rule_bits(u->r.by_minute, ICAL_BY_MINUTE_SIZE, often && u->r.freq != ICAL_HOURLY_RECURRENCE,
				       start.minute, 60);
		u->seconds = rule_bits(u->r.by_second, ICAL_BY_SECOND_SIZE, u->r.freq == ICAL_SECONDLY_RECURRENCE,
				       start.second, 60);
	}
	if (!u->hours || !u->minutes || !u->seconds)
		u->to = -1;
	/* (with weeks that begin on another day than Sunday or Monday, libical takes every other week from the wrong one) */
	gboolean everyday = !often && u->r.count <= 5000 && u->r.week_start <= ICAL_MONDAY_WEEKDAY &&
			    !rule_has(u->r.by_week_no) && !rule_has(u->r.by_year_day) && !rule_has(u->r.by_hour) &&
			    !rule_has(u->r.by_minute) && !rule_has(u->r.by_second);
	rule_go(u, start);
	if (everyday && !other) {
		for (; u->day.n < u->day0.n; rule_tomorrow(&u->day))
			rule_today(u);
		everyday = rule_today(u);
		rule_go(u, start);
	}
	if (everyday) {
		if (!icaltime_is_null_time(to) && (icaltime_is_null_time(u->r.until) || icaltime_compare(to, u->r.until) < 0))
			u->r.until = to;
		u->it = icalrecur_iterator_new(u->r, start);
	}
	return u;
}

static void rule_from(Rule *u, struct icaltimetype at)
{
	if (u->r.count || !g_date_valid_dmy(at.day, at.month, at.year) || rule_day(at.year, at.month, at.day).n <= u->day0.n)
		return;
	struct icaltimetype t = u->start;
	t.year = at.year, t.month = at.month, t.day = at.day;
	if (u->it)
		icalrecur_iterator_set_start(u->it, t);
	else
		rule_go(u, t);
}

static struct icaltimetype rule_next(Rule *u)
{
	if (u->it)
		return icalrecur_iterator_next(u->it);
	struct icaltimetype t = u->start;
	while (u->day.n <= u->to && ++u->steps < RULE_STEPS) {
		if (u->sec < 0 && rule_today(u))
			u->sec = u->day.n == u->day0.n ? u->first_sec : 0;
		if (u->sec >= 0 && (u->sec = rule_time(u, u->sec)) < 86400) {
			t.year = u->day.y, t.month = u->day.m, t.day = u->day.d;
			t.hour = u->sec / 3600, t.minute = u->sec / 60 % 60, t.second = u->sec % 60;
			u->sec = t.is_date ? 86400 : u->sec + 1;
			if ((u->r.count && u->given >= u->r.count) ||
			    (!icaltime_is_null_time(u->r.until) && icaltime_compare(t, u->r.until) > 0))
				break;
			u->given++;
			return t;
		}
		rule_tomorrow(&u->day);
		u->sec = -1;
	}
	u->to = -1;
	return icaltime_null_time();
}

static void rule_free(Rule *u)
{
	if (u->it)
		icalrecur_iterator_free(u->it);
	g_free(u);
}
#endif
