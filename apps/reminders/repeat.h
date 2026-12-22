/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A repeating reminder that's ticked: that time is done, and the reminder moves on to its next one.
 *
 *   icalcomponent *done = repeat_tick(cal, now);
 * NULL: it doesn't repeat, or that was the last time: it's done like any other. Otherwise cal is now due next,
 * and done is this time's record: a completed to-do with a UID of its own, to be kept in a file beside it.
 *
 * The next time is the first after this one that hasn't gone by: a daily one left for a week comes back once, not
 * seven times. Dates and times are the to-do's own (its time zone's, or the time here), so 9:00 stays 9:00 when the
 * clocks change. Shared by Reminders and Today (a copy in each, like g4menu.h). */
#ifndef REPEAT_H
#define REPEAT_H
#include <glib.h>
#include <libical/ical.h>
#include <string.h>
#include "rrule.h"

static int repeat_cmp(struct icaltimetype a, struct icaltimetype b)
{
	int x[] = {a.year - b.year, a.month - b.month, a.day - b.day, a.is_date || b.is_date ? 0 : a.hour - b.hour,
		   a.is_date || b.is_date ? 0 : a.minute - b.minute, a.is_date || b.is_date ? 0 : a.second - b.second};
	for (int i = 0; i < 6; i++)
		if (x[i])
			return x[i];
	return 0;
}

/* A moment as the clock on the wall shows it: in a zone, or here (NULL). */
static struct icaltimetype repeat_wall(gint64 secs, const icaltimezone *z)
{
	struct icaltimetype t;
	if (z) {
		t = icaltime_from_timet_with_zone((time_t)secs, 0, z);
	} else {
		GDateTime *d = g_date_time_new_from_unix_local(secs);
		t = icaltime_null_time();
		t.year = g_date_time_get_year(d);
		t.month = g_date_time_get_month(d);
		t.day = g_date_time_get_day_of_month(d);
		t.hour = g_date_time_get_hour(d);
		t.minute = g_date_time_get_minute(d);
		t.second = g_date_time_get_second(d);
		g_date_time_unref(d);
	}
	t.zone = NULL;
	return t;
}

static void repeat_drop(icalcomponent *t, icalproperty_kind kind)
{
	icalproperty *p;
	while ((p = icalcomponent_get_first_property(t, kind))) {
		icalcomponent_remove_property(t, p);
		icalproperty_free(p);
	}
}

static gboolean repeat_left_out(icalcomponent *t, struct icaltimetype when)
{
	for (icalproperty *p = icalcomponent_get_first_property(t, ICAL_EXDATE_PROPERTY); p;
	     p = icalcomponent_get_next_property(t, ICAL_EXDATE_PROPERTY))
		if (!repeat_cmp(icalproperty_get_exdate(p), when))
			return TRUE;
	return FALSE;
}

static icalcomponent *repeat_tick(icalcomponent *cal, gint64 now)
{
	icalcomponent *t = !cal || icalcomponent_isa(cal) == ICAL_VTODO_COMPONENT ? cal
			   : icalcomponent_get_first_component(cal, ICAL_VTODO_COMPONENT);
	icalproperty *rp = t ? icalcomponent_get_first_property(t, ICAL_RRULE_PROPERTY) : NULL;
	icalproperty *dp = t ? icalcomponent_get_first_property(t, ICAL_DUE_PROPERTY) : NULL;
	if (!rp || !dp)
		return NULL;
	struct icaltimetype due = icalcomponent_get_due(t), start = due;
	if (icaltime_is_null_time(due) || !icaltime_is_valid_time(due))
		return NULL;
	const icaltimezone *zone = due.zone;
	start.zone = NULL;
	struct icaltimetype wall = repeat_wall(now, due.is_date ? NULL : zone);
	struct icalrecurrencetype r = icalproperty_get_rrule(rp);
	if (r.freq == ICAL_NO_RECURRENCE)
		return NULL;
	int count = r.count;
	r.count = 0;                    /* (counted here) */
	struct icaltimetype until = r.until;
	gboolean ends = !icaltime_is_null_time(until);
	if (ends && icaltime_is_utc(until) && !due.is_date)
		until = repeat_wall(icaltime_as_timet_with_zone(until, icaltimezone_get_utc_timezone()), zone);
	else if (ends && icaltime_is_utc(until))
		until = repeat_wall(icaltime_as_timet_with_zone(until, icaltimezone_get_utc_timezone()), NULL);
	r.until = icaltime_null_time();
	Rule *it = rule_new(r, start, icaltime_null_time());
	if (it && !count)               /* (to count them, all are looked at) */
		rule_from(it, wall);
	struct icaltimetype n = icaltime_null_time();
	int gone = 1;                   /* times used up: this one, and those that went by */
	gboolean found = FALSE;
	for (int i = 0; it && i < 40000 && !found; i++) {
		n = rule_next(it);
		if (icaltime_is_null_time(n) || (ends && repeat_cmp(n, until) > 0) || (count && gone >= count))
			break;
		if (repeat_cmp(n, start) <= 0)
			continue;
		int c = repeat_cmp(n, wall);
		found = (due.is_date ? c >= 0 : c > 0) && !repeat_left_out(t, n);
		if (!found)
			gone++;
	}
	if (it)
		rule_free(it);
	if (!found)
		return NULL;

	struct icaltimetype utc = icaltime_from_timet_with_zone((time_t)now, 0, icaltimezone_get_utc_timezone());
	icalcomponent *done = icalcomponent_new_clone(cal);
	icalcomponent *dt = icalcomponent_isa(done) == ICAL_VTODO_COMPONENT ? done
			    : icalcomponent_get_first_component(done, ICAL_VTODO_COMPONENT);
	static const icalproperty_kind drop[] = {ICAL_RRULE_PROPERTY, ICAL_RDATE_PROPERTY, ICAL_EXDATE_PROPERTY,
		ICAL_DTSTART_PROPERTY, ICAL_UID_PROPERTY, ICAL_STATUS_PROPERTY, ICAL_COMPLETED_PROPERTY,
		ICAL_PERCENTCOMPLETE_PROPERTY, ICAL_RECURRENCEID_PROPERTY};
	for (guint i = 0; i < G_N_ELEMENTS(drop); i++)
		repeat_drop(dt, drop[i]);
	icalcomponent *a;
	while ((a = icalcomponent_get_first_component(dt, ICAL_VALARM_COMPONENT))) {
		icalcomponent_remove_component(dt, a);
		icalcomponent_free(a);
	}
	g_autofree char *id = g_uuid_string_random(), *uid = g_ascii_strup(id, -1);
	icalcomponent_add_property(dt, icalproperty_new_uid(uid));
	icalcomponent_add_property(dt, icalproperty_new_status(ICAL_STATUS_COMPLETED));
	icalcomponent_add_property(dt, icalproperty_new_completed(utc));
	icalcomponent_add_property(dt, icalproperty_new_percentcomplete(100));

	struct icaltimetype next = due;
	next.year = n.year, next.month = n.month, next.day = n.day;
	if (!next.is_date)
		next.hour = n.hour, next.minute = n.minute, next.second = n.second;
	icalproperty_set_due(dp, next);
	icalproperty *sp = icalcomponent_get_first_property(t, ICAL_DTSTART_PROPERTY);
	if (sp) {
		/* (the rule counts from here; its zone's name goes with it) */
		repeat_drop(t, ICAL_DTSTART_PROPERTY);
		sp = icalproperty_new_dtstart(next);
		icalparameter *tz = icalproperty_get_first_parameter(dp, ICAL_TZID_PARAMETER);
		if (tz)
			icalproperty_add_parameter(sp, icalparameter_new_clone(tz));
		icalcomponent_add_property(t, sp);
	}
	if (count) {
		r = icalproperty_get_rrule(rp);
		r.count = count - gone;
		icalproperty_set_rrule(rp, r);
	}
	repeat_drop(t, ICAL_STATUS_PROPERTY);
	repeat_drop(t, ICAL_COMPLETED_PROPERTY);
	repeat_drop(t, ICAL_PERCENTCOMPLETE_PROPERTY);
	icalcomponent_add_property(t, icalproperty_new_status(ICAL_STATUS_NEEDSACTION));
	repeat_drop(t, ICAL_LASTMODIFIED_PROPERTY);
	icalcomponent_add_property(t, icalproperty_new_lastmodified(utc));
	repeat_drop(t, ICAL_DTSTAMP_PROPERTY);
	icalcomponent_add_property(t, icalproperty_new_dtstamp(utc));
	return done;
}
#endif
