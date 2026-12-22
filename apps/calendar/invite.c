/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Invitations that came by mail (iTIP, RFC 5546), for Mail: it hands over the message's
 * calendar part on standard input, shows what this prints, and sends the reply.
 *
 *   g4-calendar --invitation --me ADDRESS,... [--from ADDRESS] < part.ics
 *       what it is and where it stands: a line for each thing, NAME<tab>VALUE
 *   g4-calendar --answer accepted|tentative|declined|add|remove|update --me ... < part.ics
 *       does it in the calendar and, for the first three, prints the reply to send
 *
 * Mail can say anything, so an event that's in a calendar is only changed by a message
 * from its own organizer, and never by an older one; nothing is done without --answer. */
#include "cal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "g4tr.h"

#define MAX_PART (2 * 1024 * 1024)

static const char *address(const char *v)
{
	return v && !g_ascii_strncasecmp(v, "mailto:", 7) ? v + 7 : v ? v : "";
}

static gboolean same_address(const char *a, const char *b)
{
	a = address(a);
	b = address(b);
	return *a && !g_ascii_strcasecmp(a, b);
}

static const char *organizer(icalcomponent *v)
{
	icalproperty *p = v ? icalcomponent_get_first_property(v, ICAL_ORGANIZER_PROPERTY) : NULL;
	return p ? address(icalproperty_get_organizer(p)) : "";
}

static const char *cn_of(icalproperty *p)
{
	icalparameter *n = p ? icalproperty_get_first_parameter(p, ICAL_CN_PARAMETER) : NULL;
	return n && icalparameter_get_cn(n) ? icalparameter_get_cn(n) : "";
}

static icalproperty *attendee(icalcomponent *v, const char *who)
{
	for (icalproperty *p = icalcomponent_get_first_property(v, ICAL_ATTENDEE_PROPERTY); p;
	     p = icalcomponent_get_next_property(v, ICAL_ATTENDEE_PROPERTY))
		if (same_address(icalproperty_get_attendee(p), who))
			return p;
	return NULL;
}

static icalparameter_partstat partstat(icalproperty *p)
{
	icalparameter *s = p ? icalproperty_get_first_parameter(p, ICAL_PARTSTAT_PARAMETER) : NULL;
	return s ? icalparameter_get_partstat(s) : ICAL_PARTSTAT_NEEDSACTION;
}

static void set_partstat(icalproperty *p, icalparameter_partstat s)
{
	icalproperty_remove_parameter_by_kind(p, ICAL_PARTSTAT_PARAMETER);
	icalproperty_remove_parameter_by_kind(p, ICAL_RSVP_PARAMETER);
	icalproperty_add_parameter(p, icalparameter_new_partstat(s));
}

const char *partstat_word(icalproperty *p)
{
	switch (partstat(p)) {
	case ICAL_PARTSTAT_ACCEPTED: return "accepted";
	case ICAL_PARTSTAT_TENTATIVE: return "tentative";
	case ICAL_PARTSTAT_DECLINED: return "declined";
	default: return "none";
	}
}

/* Who's invited to V, one a line, for the editor; NULL if nobody is. */
char *guest_list(icalcomponent *v)
{
	if (!v || !icalcomponent_get_first_property(v, ICAL_ATTENDEE_PROPERTY))
		return NULL;
	GString *s = g_string_new(NULL);
	const char *org = organizer(v);
	if (*org) {
		const char *n = cn_of(icalcomponent_get_first_property(v, ICAL_ORGANIZER_PROPERTY));
		g_string_append_printf(s, _("%s: organizer"), *n ? n : org);
	}
	for (icalproperty *p = icalcomponent_get_first_property(v, ICAL_ATTENDEE_PROPERTY); p;
	     p = icalcomponent_get_next_property(v, ICAL_ATTENDEE_PROPERTY)) {
		const char *a = address(icalproperty_get_attendee(p)), *n = cn_of(p), *w = partstat_word(p);
		if (same_address(a, org))
			continue;
		g_string_append_printf(s, "%s%s: %s", s->len ? "\n" : "", *n ? n : a, !strcmp(w, "accepted") ? C_("a guest", "coming")
				       : !strcmp(w, "tentative") ? C_("a guest", "maybe") : !strcmp(w, "declined") ? C_("a guest", "not coming") : C_("a guest", "no answer yet"));
	}
	char *t = g_utf8_make_valid(s->str, -1);
	g_string_free(s, TRUE);
	return t;
}

static gboolean is_override(icalcomponent *v)
{
	return icalcomponent_get_first_property(v, ICAL_RECURRENCEID_PROPERTY) != NULL;
}

static gint64 rid_of(icalcomponent *v, icalcomponent *root)
{
	icalproperty *p = icalcomponent_get_first_property(v, ICAL_RECURRENCEID_PROPERTY);
	return p ? prop_time(p, root) : 0;
}

/* The VEVENT in ROOT for the same occurrence as V (of ITS). */
static icalcomponent *match(icalcomponent *root, icalcomponent *v, icalcomponent *its)
{
	gboolean o = is_override(v);
	gint64 rid = rid_of(v, its);
	for (icalcomponent *c = icalcomponent_get_first_component(root, ICAL_VEVENT_COMPONENT); c;
	     c = icalcomponent_get_next_component(root, ICAL_VEVENT_COMPONENT))
		if (is_override(c) == o && (!o || rid_of(c, root) == rid))
			return c;
	return NULL;
}

/* ---- What came ---- */

typedef struct {
	icalcomponent *root;            /* its VCALENDAR */
	GPtrArray *evs;                 /* the VEVENTs of the one event it's about */
	icalcomponent *first;           /* the series itself, or the first occurrence */
	const char *uid;
	icalproperty_method method;
	char **me;                      /* one's own addresses: the first, the one it came to */
	const char *my;                 /* the one that's invited */
	Event *have;                    /* the event, if it's in a calendar */
	icalcomponent *old;             /* and its VEVENT for the same occurrence, or its series */
} Inv;

static gboolean is_me(Inv *in, const char *addr)
{
	for (int i = 0; in->me[i]; i++)
		if (same_address(addr, in->me[i]))
			return TRUE;
	return FALSE;
}

static gboolean inv_read(Inv *in, char *text, const char *me)
{
	in->root = icalparser_parse_string(text);
	if (in->root && icalcomponent_isa(in->root) == ICAL_XROOT_COMPONENT) {
		icalcomponent *c = icalcomponent_get_first_component(in->root, ICAL_VCALENDAR_COMPONENT);
		if (c) {
			icalcomponent *all = in->root;
			in->root = icalcomponent_new_clone(c);
			icalcomponent_free(all);
		}
	}
	if (!in->root || icalcomponent_isa(in->root) != ICAL_VCALENDAR_COMPONENT)
		return FALSE;
	in->me = g_strsplit(me ? me : "", ",", -1);
	in->evs = g_ptr_array_new();
	for (icalcomponent *v = icalcomponent_get_first_component(in->root, ICAL_VEVENT_COMPONENT); v;
	     v = icalcomponent_get_next_component(in->root, ICAL_VEVENT_COMPONENT)) {
		const char *uid = icalcomponent_get_uid(v);
		if (!uid || !*uid || (in->uid && strcmp(uid, in->uid)))
			continue;
		if (!in->uid)
			in->uid = uid;
		g_ptr_array_add(in->evs, v);
		if (!in->first || (is_override(in->first) && !is_override(v)))
			in->first = v;
	}
	if (!in->first)
		return FALSE;
	icalproperty *m = icalcomponent_get_first_property(in->root, ICAL_METHOD_PROPERTY);
	in->method = m ? icalproperty_get_method(m) : ICAL_METHOD_NONE;
	in->my = in->me[0] ? in->me[0] : "";
	for (int i = 0; in->me[i]; i++)
		if (attendee(in->first, in->me[i])) {
			in->my = in->me[i];
			break;
		}
	in->have = event_find_uid(in->uid);
	if (in->have && event_root(in->have)) {
		in->old = match(in->have->root, in->first, in->root);
		if (!in->old)
			in->old = event_master(in->have);
	}
	return TRUE;
}

/* The message is from before what the calendar has? */
static gboolean is_older(Inv *in)
{
	return in->old && icalcomponent_get_sequence(in->first) < icalcomponent_get_sequence(in->old) &&
	       is_override(in->old) == is_override(in->first);
}

/* Its event, but somebody else's to change. */
static gboolean not_theirs(Inv *in)
{
	return in->old && !same_address(organizer(in->old), organizer(in->first));
}

static void line(const char *name, const char *value)
{
	if (!value || !*value)
		return;
	g_autofree char *v = g_utf8_make_valid(value, -1);
	for (char *p = v; *p; p++)
		if ((unsigned char)*p < 0x20)
			*p = ' ';
	printf("%s\t%s\n", name, v);
}

static void span_of(icalcomponent *v, icalcomponent *root, gint64 *s, gint64 *e, gboolean *allday)
{
	icalproperty *ps = icalcomponent_get_first_property(v, ICAL_DTSTART_PROPERTY);
	icalproperty *pe = icalcomponent_get_first_property(v, ICAL_DTEND_PROPERTY);
	icalproperty *pd = icalcomponent_get_first_property(v, ICAL_DURATION_PROPERTY);
	*allday = ps && icalproperty_get_dtstart(ps).is_date;
	*s = ps ? prop_time(ps, root) : 0;
	*e = pe ? prop_time(pe, root) : *s;
	if (!pe && pd) {
		int secs = icaldurationtype_as_int(icalproperty_get_duration(pd));
		*e = *allday ? add_days(*s, secs / DAY) : *s + secs;
	}
	if (*e < *s)
		*e = *s;
	if (*allday && *e == *s)
		*e = add_days(*s, 1);
}

static int describe(Inv *in, const char *from)
{
	static const struct { icalproperty_method m; const char *w; } METHODS[] = {
		{ICAL_METHOD_REQUEST, "request"}, {ICAL_METHOD_CANCEL, "cancel"}, {ICAL_METHOD_REPLY, "reply"}};
	const char *method = "publish";
	for (gsize i = 0; i < G_N_ELEMENTS(METHODS); i++)
		if (METHODS[i].m == in->method)
			method = METHODS[i].w;
	line("method", method);
	line("uid", in->uid);
	/* (an answer has little in it: the calendar's own copy says more) */
	icalcomponent *say = in->method == ICAL_METHOD_REPLY && in->old ? in->old : in->first;
	icalcomponent *root = say == in->first ? in->root : in->have->root;
	const char *t = icalcomponent_get_summary(say);
	line("title", t && *t ? t : _("Untitled"));
	line("place", icalcomponent_get_location(say));
	gint64 s, e;
	gboolean allday;
	span_of(say, root, &s, &e, &allday);
	if (s) {
		g_autofree char *when = fmt_span(s, e, allday);
		g_autofree char *at = g_strdup_printf("%" G_GINT64_FORMAT, s);
		line("when", when);
		line("start", at);
	}
	if (icalcomponent_get_first_property(say, ICAL_RRULE_PROPERTY))
		line("repeats", "yes");
	icalproperty *o = icalcomponent_get_first_property(in->first, ICAL_ORGANIZER_PROPERTY);
	line("organizer", organizer(in->first));
	line("organizer-name", cn_of(o));
	line("me", in->my);
	if (is_me(in, organizer(in->first)))
		line("mine", "yes");
	if (in->have)
		line("calendar", in->have->cal->name);
	/* (the same plain event sent round again, with nobody's name on either, is only here already) */
	gboolean plain = in->method != ICAL_METHOD_CANCEL && in->method != ICAL_METHOD_REQUEST && in->method != ICAL_METHOD_REPLY &&
			 in->old && !*organizer(in->old) && !*organizer(in->first);
	line("state", !in->have ? "new" : plain ? "here" : not_theirs(in) ? "other" : is_older(in) ? "older" : "here");
	if (in->method == ICAL_METHOD_REPLY) {
		icalproperty *a = icalcomponent_get_first_property(in->first, ICAL_ATTENDEE_PROPERTY);
		const char *who = a ? address(icalproperty_get_attendee(a)) : "";
		line("who", who);
		line("who-name", cn_of(a));
		line("answer", partstat_word(a));
		/* (one can only answer for oneself) */
		if (from && !same_address(from, who))
			line("forged", "yes");
		icalproperty *known = in->old && *who ? attendee(in->old, who) : NULL;
		if (!known)
			line("uninvited", "yes");
		else if (partstat(known) == partstat(a))
			line("done", "yes");
		return 0;
	}
	if (in->old && !not_theirs(in))
		line("answer", partstat_word(attendee(in->old, in->my)));
	/* what else is on then */
	if (in->method != ICAL_METHOD_CANCEL && !allday && e > s) {
		g_autoptr(GArray) occ = store_range(s, e, FALSE);
		for (guint i = 0; i < occ->len; i++) {
			Occ *x = &g_array_index(occ, Occ, i);
			if (!x->allday && x->start < e && x->end > s && g_strcmp0(x->ev->uid, in->uid)) {
				line("clash", x->summary && *x->summary ? x->summary : _("Untitled"));
				break;
			}
		}
	}
	return 0;
}

/* ---- Doing it ---- */

static void drop_all(icalcomponent *c, icalcomponent_kind k)
{
	for (icalcomponent *x; (x = icalcomponent_get_first_component(c, k));) {
		icalcomponent_remove_component(c, x);
		icalcomponent_free(x);
	}
}

static void take_zones(icalcomponent *to, icalcomponent *from, icalcomponent *v)
{
	g_autoptr(GHashTable) ids = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	tzids_of(v, ids);
	for (icalcomponent *z = icalcomponent_get_first_component(to, ICAL_VTIMEZONE_COMPONENT); z;
	     z = icalcomponent_get_next_component(to, ICAL_VTIMEZONE_COMPONENT)) {
		icalproperty *id = icalcomponent_get_first_property(z, ICAL_TZID_PROPERTY);
		if (id)
			g_hash_table_remove(ids, icalproperty_get_tzid(id));
	}
	add_vtimezones(to, from, ids);
}

/* The VEVENTs in EVS (of FROM) put in ROOT: a series in place of the series and its occurrences changed on their own;
 * an occurrence in place of the same one. One's own alerts stay. */
void merge_events(icalcomponent *root, GPtrArray *evs, icalcomponent *from)
{
	gboolean series = FALSE;
	for (guint i = 0; i < evs->len; i++)
		series |= !is_override(evs->pdata[i]);
	/* (an occurrence that's new here is told of as its series is) */
	icalcomponent *like = NULL;
	for (icalcomponent *c = icalcomponent_get_first_component(root, ICAL_VEVENT_COMPONENT); c;
	     c = icalcomponent_get_next_component(root, ICAL_VEVENT_COMPONENT))
		if (!like || (is_override(like) && !is_override(c)))
			like = c;
	g_autoptr(GPtrArray) add = g_ptr_array_new();
	for (guint i = 0; i < evs->len; i++) {
		icalcomponent *n = icalcomponent_new_clone(evs->pdata[i]), *was = match(root, evs->pdata[i], from);
		icalcomponent *own = was ? was : like;
		if (own) {
			drop_all(n, ICAL_VALARM_COMPONENT);
			for (icalcomponent *a = icalcomponent_get_first_component(own, ICAL_VALARM_COMPONENT); a;
			     a = icalcomponent_get_next_component(own, ICAL_VALARM_COMPONENT))
				icalcomponent_add_component(n, icalcomponent_new_clone(a));
		}
		if (was && !series) {
			if (was == like)
				like = n;
			icalcomponent_remove_component(root, was);
			icalcomponent_free(was);
		}
		g_ptr_array_add(add, n);
	}
	if (series)
		drop_all(root, ICAL_VEVENT_COMPONENT);
	for (guint i = 0; i < add->len; i++) {
		take_zones(root, from, add->pdata[i]);
		icalcomponent_add_component(root, add->pdata[i]);
	}
}

static icalcomponent *new_root(void)
{
	icalcomponent *r = icalcomponent_new(ICAL_VCALENDAR_COMPONENT);
	icalcomponent_add_property(r, icalproperty_new_version("2.0"));
	icalcomponent_add_property(r, icalproperty_new_prodid("-//G4 Linux//Calendar " CAL_VERSION "//EN"));
	return r;
}

static void copy_props(icalcomponent *to, icalcomponent *from, icalproperty_kind k)
{
	for (icalproperty *p = icalcomponent_get_first_property(from, k); p; p = icalcomponent_get_next_property(from, k))
		icalcomponent_add_property(to, icalproperty_new_clone(p));
}

static void print_reply(Inv *in, icalparameter_partstat st)
{
	icalcomponent *r = new_root();
	icalcomponent_add_property(r, icalproperty_new_method(ICAL_METHOD_REPLY));
	for (guint i = 0; i < in->evs->len; i++) {
		icalcomponent *v = in->evs->pdata[i];
		/* (an answer for the series is one for all of it) */
		if (v != in->first && !is_override(in->first))
			continue;
		static const icalproperty_kind KEEP[] = {ICAL_UID_PROPERTY, ICAL_SEQUENCE_PROPERTY, ICAL_RECURRENCEID_PROPERTY,
			ICAL_DTSTART_PROPERTY, ICAL_DTEND_PROPERTY, ICAL_DURATION_PROPERTY, ICAL_SUMMARY_PROPERTY, ICAL_ORGANIZER_PROPERTY};
		icalcomponent *n = icalcomponent_new(ICAL_VEVENT_COMPONENT);
		for (gsize k = 0; k < G_N_ELEMENTS(KEEP); k++)
			copy_props(n, v, KEEP[k]);
		/* (put_in's, for one's own server: never sent) */
		icalproperty *o = icalcomponent_get_first_property(n, ICAL_ORGANIZER_PROPERTY);
		if (o)
			icalproperty_remove_parameter_by_kind(o, ICAL_SCHEDULEAGENT_PARAMETER);
		icalcomponent_add_property(n, icalproperty_new_dtstamp(icaltime_current_time_with_zone(icaltimezone_get_utc_timezone())));
		icalproperty *a = attendee(v, in->my);
		g_autofree char *mail = g_strconcat("mailto:", in->my, NULL);
		icalproperty *mine = icalproperty_new_attendee(mail);
		if (*cn_of(a))
			icalproperty_add_parameter(mine, icalparameter_new_cn(cn_of(a)));
		set_partstat(mine, st);
		icalcomponent_add_property(n, mine);
		take_zones(r, in->root, n);
		icalcomponent_add_component(r, n);
	}
	char *text = icalcomponent_as_ical_string_r(r);
	fputs(text, stdout);
	free(text);
	icalcomponent_free(r);
}

/* It's not to be in the calendar: the event, or only the occurrences the message names. */
static gboolean take_out(Inv *in, GError **err)
{
	if (!in->have)
		return TRUE;
	icalcomponent *m = event_master(in->have);
	if (!is_override(in->first) || !m || is_override(m))
		return event_delete(in->have, err);
	icalproperty *start = icalcomponent_get_first_property(m, ICAL_DTSTART_PROPERTY);
	if (!start) {
		g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_INVAL, _("The event in your calendar is damaged: it doesn’t say when it starts."));
		return FALSE;
	}
	gboolean allday = icalproperty_get_dtstart(start).is_date;
	for (guint i = 0; i < in->evs->len; i++) {
		icalcomponent *was = match(in->have->root, in->evs->pdata[i], in->root);
		if (was) {
			icalcomponent_remove_component(in->have->root, was);
			icalcomponent_free(was);
		}
		icalcomponent_add_property(m, new_time_prop(ICAL_EXDATE_PROPERTY, rid_of(in->evs->pdata[i], in->root), allday));
	}
	if (!allday)
		ensure_vtimezone(in->have->root);
	return event_save(in->have, err);
}

static gboolean put_in(Inv *in, gboolean answered, icalparameter_partstat st, GError **err)
{
	Calendar *c = in->have ? in->have->cal : store_default_calendar();
	if (!calendar_writable(c)) {
		g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_PERM, _("The calendar “%s” can’t be changed."), c ? c->name : "");
		return FALSE;
	}
	for (guint i = 0; i < in->evs->len; i++)
		if (!icalcomponent_get_first_property(in->evs->pdata[i], ICAL_DTSTART_PROPERTY)) {
			g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_INVAL, _("The invitation doesn’t say when it is."));
			return FALSE;
		}
	for (guint i = 0; answered && i < in->evs->len; i++) {
		icalcomponent *v = in->evs->pdata[i];
		icalproperty *a = attendee(v, in->my);
		if (!a && *in->my) {
			g_autofree char *mail = g_strconcat("mailto:", in->my, NULL);
			a = icalproperty_new_attendee(mail);
			icalcomponent_add_property(v, a);
		}
		if (a)
			set_partstat(a, st);
		icalproperty *o = icalcomponent_get_first_property(v, ICAL_ORGANIZER_PROPERTY);
		/* (Mail answers: the calendar's server needn't as well) */
		if (o && !in->have) {
			icalproperty_remove_parameter_by_kind(o, ICAL_SCHEDULEAGENT_PARAMETER);
			icalproperty_add_parameter(o, icalparameter_new_scheduleagent(ICAL_SCHEDULEAGENT_CLIENT));
		}
	}
	if (in->have) {
		merge_events(in->have->root, in->evs, in->root);
		return event_save(in->have, err);
	}
	/* (when to be told is one's own to say, not the sender's) */
	for (guint i = 0; i < in->evs->len; i++) {
		drop_all(in->evs->pdata[i], ICAL_VALARM_COMPONENT);
		gint64 s, e;
		gboolean allday;
		span_of(in->evs->pdata[i], in->root, &s, &e, &allday);
		int alert = allday ? settings.alert_allday : settings.alert_event;
		if (alert != -1)
			event_set_alert(in->evs->pdata[i], alert, allday);
	}
	icalcomponent *r = new_root();
	merge_events(r, in->evs, in->root);
	if (event_from_root(c, r, err))
		return TRUE;
	return FALSE;
}

/* A guest's answer, on the organizer's own copy. */
static gboolean note_answer(Inv *in, const char *from, GError **err)
{
	icalproperty *a = icalcomponent_get_first_property(in->first, ICAL_ATTENDEE_PROPERTY);
	const char *who = a ? icalproperty_get_attendee(a) : NULL;
	icalproperty *known = in->old && who ? attendee(in->old, who) : NULL;
	if (!known || !same_address(from, who) || is_override(in->old) != is_override(in->first)) {
		g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_INVAL, _("The answer isn’t for an event in your calendars, or isn’t from someone who’s invited."));
		return FALSE;
	}
	set_partstat(known, partstat(a));
	return event_save(in->have, err);
}

int invitation_main(const char *answer, const char *me, const char *from)
{
	g_autoptr(GString) text = g_string_new(NULL);
	char buf[8192];
	for (size_t n; (n = fread(buf, 1, sizeof buf, stdin)) > 0 && text->len < MAX_PART;)
		g_string_append_len(text, buf, (gssize)n);
	store_load_now();
	Inv in = {0};
	if (text->len >= MAX_PART || !g_utf8_validate(text->str, (gssize)text->len, NULL) || !inv_read(&in, text->str, me)) {
		g_printerr("%s\n", _("This isn’t an invitation Calendar can read."));   /* (Mail shows it) */
		return 1;
	}
	if (!answer)
		return describe(&in, from);
	static const struct { const char *word; icalparameter_partstat st; } SAY[] = {
		{"accepted", ICAL_PARTSTAT_ACCEPTED}, {"tentative", ICAL_PARTSTAT_TENTATIVE}, {"declined", ICAL_PARTSTAT_DECLINED}};
	icalparameter_partstat st = ICAL_PARTSTAT_NONE;
	for (gsize i = 0; i < G_N_ELEMENTS(SAY); i++)
		if (!strcmp(answer, SAY[i].word))
			st = SAY[i].st;
	g_autoptr(GError) err = NULL;
	gboolean ok = FALSE;
	if (strcmp(answer, "update") && not_theirs(&in))
		g_set_error(&err, G_FILE_ERROR, G_FILE_ERROR_PERM, _("The event in your calendar is from somebody else, so this message can’t change it."));
	else if (strcmp(answer, "update") && is_older(&in))
		g_set_error(&err, G_FILE_ERROR, G_FILE_ERROR_INVAL, _("The event has been changed since this message was sent. Answer the newer one."));
	else if (st != ICAL_PARTSTAT_NONE && in.method == ICAL_METHOD_REQUEST)
		ok = st == ICAL_PARTSTAT_DECLINED ? take_out(&in, &err) : put_in(&in, TRUE, st, &err);
	else if (!strcmp(answer, "add") && in.method != ICAL_METHOD_CANCEL && in.method != ICAL_METHOD_REPLY)
		ok = put_in(&in, FALSE, st, &err);
	else if (!strcmp(answer, "remove") && in.method == ICAL_METHOD_CANCEL)
		ok = take_out(&in, &err);
	else if (!strcmp(answer, "update") && in.method == ICAL_METHOD_REPLY)
		ok = note_answer(&in, from, &err);
	else
		g_set_error(&err, G_FILE_ERROR, G_FILE_ERROR_INVAL, _("That can’t be answered so."));
	store_flush();
	if (!ok) {
		g_printerr("%s\n", err ? err->message : _("The event couldn’t be saved."));
		return 1;
	}
	if (st != ICAL_PARTSTAT_NONE)
		print_reply(&in, st);
	return 0;
}
