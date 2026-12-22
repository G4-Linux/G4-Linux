/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Reminders' store: a folder for each list, a file for each reminder (vdir), read and
 * written with libical. A file is changed only where Reminders has something to say:
 * everything else in it (another program's properties, a repeat rule) is kept.
 *
 *   ~/.local/share/g4linux/reminders/LIST/displayname     the list's name
 *   ~/.local/share/g4linux/reminders/LIST/color           its colour, #rrggbb
 *   ~/.local/share/g4linux/reminders/LIST/UID.ics         a VCALENDAR with one VTODO
 */
#define FILE_UNDO_CODE
#include "reminders.h"
#include "repeat.h"

#include <glib/gstdio.h>
#include <libical/ical.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

const char *const rem_colours[N_COLOURS] = {
	"#e03a3e", "#f5821f", "#fdb827", "#61bb46", "#009ddc", "#963d97", "#a2845e", "#7d8590",
};
const char *const rem_colour_names[N_COLOURS] = {
	"Red", "Orange", "Yellow", "Green", "Blue", "Purple", "Brown", "Graphite",
};

#define FLAG_PROP "X-G4LINUX-FLAGGED"

static char *root;
static GPtrArray *lists;        /* List* */
static GPtrArray *items;        /* Reminder* */

const char *rem_root(void)
{
	if (!root)
		root = g_build_filename(g_get_user_data_dir(), "g4linux", "reminders", NULL);
	return root;
}

/* ---- Small things ---- */

static gint64 file_stamp(const char *path)
{
	struct stat st;
	if (stat(path, &st) != 0)
		return 0;
	return (gint64)st.st_mtim.tv_sec * 1000000000 + st.st_mtim.tv_nsec + st.st_size;
}

/* ---- Undo ---- */

static void remove_file(const char *path)
{
	FileChange *c = file_undo_begin(path);
	g_unlink(path);
	file_undo_end(c);
}

/* A file was put back, or taken away again: rem_reload() is to read it, however quick this was. */
static void undo_wrote(const char *path)
{
	for (guint i = 0; i < items->len; i++)
		if (!strcmp(((Reminder *)items->pdata[i])->path, path))
			((Reminder *)items->pdata[i])->stamp = 0;
	if (!g_str_has_suffix(path, ".ics")) {
		g_autofree char *dir = g_path_get_dirname(path);
		g_rmdir(dir);           /* (a list's, if its name or colour was the last thing in it) */
	}
}

static char *where(const char *uid, const char *not)
{
	for (guint i = 0; i < items->len; i++) {
		Reminder *r = items->pdata[i];
		if (!strcmp(r->uid, uid) && strcmp(r->path, not) && g_file_test(r->path, G_FILE_TEST_EXISTS))
			return g_strdup(r->path);
	}
	return NULL;
}

void rem_undo_start(void)
{
	file_undo_start();
	file_undo_where = where;
}
void rem_undo_tag(const char *tag) { file_undo_tag(tag, 3); }

FileUndoResult rem_undo(gboolean redo, char **path) { return file_undo(redo, undo_wrote, path); }

static char *read_line(const char *dir, const char *name)
{
	g_autofree char *path = g_build_filename(dir, name, NULL);
	char *s = NULL;
	if (!g_file_get_contents(path, &s, NULL, NULL))
		return NULL;
	g_strstrip(s);
	return s;
}

static void write_line(const char *dir, const char *name, const char *value)
{
	g_autofree char *path = g_build_filename(dir, name, NULL);
	g_autofree char *line = g_strconcat(value, "\n", NULL);
	FileChange *c = file_undo_begin(path);
	g_file_set_contents(path, line, -1, NULL);
	file_undo_end(c);
}

static char *new_uid(void)
{
	char *u = g_uuid_string_random();
	for (char *c = u; *c; c++)
		*c = g_ascii_toupper(*c);
	return u;
}

static gboolean valid_colour(const char *c)
{
	if (!c || c[0] != '#' || (strlen(c) != 7 && strlen(c) != 9))
		return FALSE;
	for (const char *p = c + 1; *p; p++)
		if (!g_ascii_isxdigit(*p))
			return FALSE;
	return TRUE;
}

/* ---- iCalendar ---- */

static icalcomponent *todo_of(Reminder *r)
{
	icalcomponent *c = r->cal;
	if (!c)
		return NULL;
	if (icalcomponent_isa(c) == ICAL_VTODO_COMPONENT)
		return c;
	return icalcomponent_get_first_component(c, ICAL_VTODO_COMPONENT);
}

static gint64 local_seconds(int y, int mo, int d, int h, int mi, int s)
{
	g_autoptr(GDateTime) t = g_date_time_new_local(y, mo, d, h, mi, s);
	return t ? g_date_time_to_unix(t) : 0;
}

static gint64 utc_seconds(struct icaltimetype t)
{
	return icaltime_as_timet_with_zone(t, icaltimezone_get_utc_timezone());
}

static struct icaltimetype ical_local(gint64 secs, gboolean date_only)
{
	g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(secs);
	struct icaltimetype t = date_only ? icaltime_null_date() : icaltime_null_time();
	t.year = g_date_time_get_year(d);
	t.month = g_date_time_get_month(d);
	t.day = g_date_time_get_day_of_month(d);
	if (!date_only) {
		t.hour = g_date_time_get_hour(d);
		t.minute = g_date_time_get_minute(d);
		t.second = 0;
	}
	return t;
}

static struct icaltimetype ical_utc_now(void)
{
	return icaltime_current_time_with_zone(icaltimezone_get_utc_timezone());
}

/* Take the fields out of the file's to-do. */
static void read_fields(Reminder *r)
{
	icalcomponent *t = todo_of(r);
	g_free(r->title);
	g_free(r->notes);
	g_free(r->parent);
	g_clear_pointer(&r->repeat, g_free);
	r->title = r->notes = r->parent = NULL;
	r->due = r->done_at = r->created = 0;
	r->due_time = r->done = r->flagged = FALSE;
	r->priority = 0;
	if (!t)
		return;
	const char *s = icalcomponent_get_summary(t);
	r->title = g_strdup(s ? s : "");
	s = icalcomponent_get_description(t);
	r->notes = g_strdup(s ? s : "");

	if (icalcomponent_get_first_property(t, ICAL_DUE_PROPERTY)) {
		struct icaltimetype d = icalcomponent_get_due(t);
		if (!icaltime_is_null_time(d) && icaltime_is_valid_time(d)) {
			if (d.is_date) {
				r->due = local_seconds(d.year, d.month, d.day, 0, 0, 0);
			} else {
				r->due_time = TRUE;
				if (d.zone)
					r->due = icaltime_as_timet_with_zone(d, d.zone);
				else if (icaltime_is_utc(d))
					r->due = utc_seconds(d);
				else    /* floating: the time here */
					r->due = local_seconds(d.year, d.month, d.day, d.hour, d.minute, d.second);
			}
		}
	}
	icalproperty *rr = r->due ? icalcomponent_get_first_property(t, ICAL_RRULE_PROPERTY) : NULL;
	if (rr) {
		char *rule = icalproperty_get_value_as_string_r(rr);
		r->repeat = g_strdup(rule);
		free(rule);
	}
	icalproperty *p = icalcomponent_get_first_property(t, ICAL_COMPLETED_PROPERTY);
	r->done = icalcomponent_get_status(t) == ICAL_STATUS_COMPLETED || p;
	if (p)
		r->done_at = utc_seconds(icalproperty_get_completed(p));
	p = icalcomponent_get_first_property(t, ICAL_PRIORITY_PROPERTY);
	if (p)
		r->priority = CLAMP(icalproperty_get_priority(p), 0, 9);
	for (p = icalcomponent_get_first_property(t, ICAL_X_PROPERTY); p;
	     p = icalcomponent_get_next_property(t, ICAL_X_PROPERTY)) {
		const char *name = icalproperty_get_x_name(p), *v = icalproperty_get_x(p);
		if (name && !g_ascii_strcasecmp(name, FLAG_PROP))
			r->flagged = v && !g_ascii_strcasecmp(v, "TRUE");
	}
	for (p = icalcomponent_get_first_property(t, ICAL_RELATEDTO_PROPERTY); p;
	     p = icalcomponent_get_next_property(t, ICAL_RELATEDTO_PROPERTY)) {
		icalparameter *rt = icalproperty_get_first_parameter(p, ICAL_RELTYPE_PARAMETER);
		if (!rt || icalparameter_get_reltype(rt) == ICAL_RELTYPE_PARENT) {
			const char *v = icalproperty_get_relatedto(p);
			if (v && *v)
				r->parent = g_strdup(v);
			break;
		}
	}
	p = icalcomponent_get_first_property(t, ICAL_CREATED_PROPERTY);
	if (p)
		r->created = utc_seconds(icalproperty_get_created(p));
	else if ((p = icalcomponent_get_first_property(t, ICAL_DTSTAMP_PROPERTY)))
		r->created = utc_seconds(icalproperty_get_dtstamp(p));
}

static void remove_all(icalcomponent *t, icalproperty_kind kind)
{
	icalproperty *p;
	while ((p = icalcomponent_get_first_property(t, kind))) {
		icalcomponent_remove_property(t, p);
		icalproperty_free(p);
	}
}

static void remove_flag(icalcomponent *t)
{
	for (icalproperty *p = icalcomponent_get_first_property(t, ICAL_X_PROPERTY); p;) {
		icalproperty *next = icalcomponent_get_next_property(t, ICAL_X_PROPERTY);
		const char *name = icalproperty_get_x_name(p);
		if (name && !g_ascii_strcasecmp(name, FLAG_PROP)) {
			icalcomponent_remove_property(t, p);
			icalproperty_free(p);
		}
		p = next;
	}
}

/* Put the fields back into the file's to-do. */
static void write_fields(Reminder *r)
{
	icalcomponent *t = todo_of(r);
	if (!t)
		return;
	remove_all(t, ICAL_SUMMARY_PROPERTY);
	icalcomponent_add_property(t, icalproperty_new_summary(r->title ? r->title : ""));
	remove_all(t, ICAL_DESCRIPTION_PROPERTY);
	if (r->notes && *r->notes)
		icalcomponent_add_property(t, icalproperty_new_description(r->notes));

	remove_all(t, ICAL_DUE_PROPERTY);
	/* Its alarms: one at the time it's due, so other programs remind too. Another program's own (a quarter of an
	 * hour before) stay, while there's a time for them. */
	icalcomponent *a;
	for (a = icalcomponent_get_first_component(t, ICAL_VALARM_COMPONENT); a;) {
		icalcomponent *next = icalcomponent_get_next_component(t, ICAL_VALARM_COMPONENT);
		icalproperty *tp = icalcomponent_get_first_property(a, ICAL_TRIGGER_PROPERTY);
		struct icaltriggertype tr = {0};
		if (tp)
			tr = icalproperty_get_trigger(tp);
		gboolean at_due = !tp || (icaltime_is_null_time(tr.time) && !icaldurationtype_as_int(tr.duration));
		if (at_due || !r->due) {
			icalcomponent_remove_component(t, a);
			icalcomponent_free(a);
		}
		a = next;
	}
	if (r->due) {
		icalcomponent_add_property(t, icalproperty_new_due(ical_local(r->due, !r->due_time)));
		if (r->due_time) {
			a = icalcomponent_new_valarm();
			icalcomponent_add_property(a, icalproperty_new_action(ICAL_ACTION_DISPLAY));
			icalcomponent_add_property(a, icalproperty_new_description("Reminder"));
			struct icaltriggertype trig;
			memset(&trig, 0, sizeof trig);
			trig.time = icaltime_null_time();
			trig.duration = icaldurationtype_null_duration();
			icalproperty *tp = icalproperty_new_trigger(trig);
			icalproperty_add_parameter(tp, icalparameter_new_related(ICAL_RELATED_END));
			icalcomponent_add_property(a, tp);
			icalcomponent_add_component(t, a);
		}
	}

	/* How it repeats: from its due date (DTSTART has to be there with a rule). */
	icalproperty *rr = icalcomponent_get_first_property(t, ICAL_RRULE_PROPERTY);
	if (r->repeat && r->due) {
		char *was = rr ? icalproperty_get_value_as_string_r(rr) : NULL;
		if (g_strcmp0(was, r->repeat)) {
			g_autofree char *line = g_strconcat("RRULE:", r->repeat, NULL);
			icalproperty *n = icalproperty_new_from_string(line);
			if (n && icalproperty_isa(n) == ICAL_RRULE_PROPERTY) {
				remove_all(t, ICAL_RRULE_PROPERTY);
				remove_all(t, ICAL_EXDATE_PROPERTY);
				icalcomponent_add_property(t, n);
			} else if (n) {
				icalproperty_free(n);
			}
		}
		free(was);
		remove_all(t, ICAL_DTSTART_PROPERTY);
		icalcomponent_add_property(t, icalproperty_new_dtstart(ical_local(r->due, !r->due_time)));
	} else if (rr) {
		remove_all(t, ICAL_RRULE_PROPERTY);
		remove_all(t, ICAL_RDATE_PROPERTY);
		remove_all(t, ICAL_EXDATE_PROPERTY);
		remove_all(t, ICAL_DTSTART_PROPERTY);
	}

	remove_all(t, ICAL_STATUS_PROPERTY);
	remove_all(t, ICAL_COMPLETED_PROPERTY);
	remove_all(t, ICAL_PERCENTCOMPLETE_PROPERTY);
	if (r->done) {
		icalcomponent_add_property(t, icalproperty_new_status(ICAL_STATUS_COMPLETED));
		struct icaltimetype when = r->done_at ? icaltime_from_timet_with_zone(r->done_at, 0,
					   icaltimezone_get_utc_timezone()) : ical_utc_now();
		icalcomponent_add_property(t, icalproperty_new_completed(when));
		icalcomponent_add_property(t, icalproperty_new_percentcomplete(100));
	} else {
		icalcomponent_add_property(t, icalproperty_new_status(ICAL_STATUS_NEEDSACTION));
	}

	remove_all(t, ICAL_PRIORITY_PROPERTY);
	if (r->priority > 0)
		icalcomponent_add_property(t, icalproperty_new_priority(r->priority));

	remove_flag(t);
	if (r->flagged) {
		icalproperty *x = icalproperty_new_x("TRUE");
		icalproperty_set_x_name(x, FLAG_PROP);
		icalcomponent_add_property(t, x);
	}

	/* Its parent: the RELATED-TO that says so (others, of other kinds, stay). */
	for (icalproperty *p = icalcomponent_get_first_property(t, ICAL_RELATEDTO_PROPERTY); p;) {
		icalproperty *next = icalcomponent_get_next_property(t, ICAL_RELATEDTO_PROPERTY);
		icalparameter *rt = icalproperty_get_first_parameter(p, ICAL_RELTYPE_PARAMETER);
		if (!rt || icalparameter_get_reltype(rt) == ICAL_RELTYPE_PARENT) {
			icalcomponent_remove_property(t, p);
			icalproperty_free(p);
		}
		p = next;
	}
	if (r->parent)
		icalcomponent_add_property(t, icalproperty_new_relatedto(r->parent));

	remove_all(t, ICAL_LASTMODIFIED_PROPERTY);
	icalcomponent_add_property(t, icalproperty_new_lastmodified(ical_utc_now()));
	remove_all(t, ICAL_DTSTAMP_PROPERTY);
	icalcomponent_add_property(t, icalproperty_new_dtstamp(ical_utc_now()));
}

/* ---- Reading ---- */

static void reminder_free(Reminder *r)
{
	if (!r)
		return;
	if (r->cal)
		icalcomponent_free(r->cal);
	g_free(r->uid);
	g_free(r->path);
	g_free(r->title);
	g_free(r->notes);
	g_free(r->parent);
	g_free(r->repeat);
	g_free(r);
}

static void list_free(List *l)
{
	if (!l)
		return;
	g_free(l->id);
	g_free(l->dir);
	g_free(l->name);
	g_free(l->colour);
	g_free(l);
}

static gboolean read_file(Reminder *r)
{
	char *text = NULL;
	if (!g_file_get_contents(r->path, &text, NULL, NULL))
		return FALSE;
	icalcomponent *c = icalparser_parse_string(text);
	g_free(text);
	if (!c)
		return FALSE;
	if (r->cal)
		icalcomponent_free(r->cal);
	r->cal = c;
	icalcomponent *t = todo_of(r);
	if (!t)
		return FALSE;
	const char *uid = icalcomponent_get_uid(t);
	g_free(r->uid);
	r->uid = g_strdup(uid && *uid ? uid : r->path);
	read_fields(r);
	r->stamp = file_stamp(r->path);
	return TRUE;
}

static void read_list_meta(List *l)
{
	char *name = read_line(l->dir, "displayname");
	char *colour = read_line(l->dir, "color");
	g_free(l->name);
	g_free(l->colour);
	l->name = name && *name ? name : g_strdup(l->id);
	if (name && !*name)
		g_free(name);
	l->colour = valid_colour(colour) ? g_strndup(colour, 7) : g_strdup(rem_colours[4]);
	g_free(colour);
}

static gint by_list_order(gconstpointer a, gconstpointer b)
{
	const List *x = *(List **)a, *y = *(List **)b;
	gboolean dx = !g_strcmp0(x->name, "Reminders"), dy = !g_strcmp0(y->name, "Reminders");
	if (dx != dy)
		return dx ? -1 : 1;
	return g_utf8_collate(x->name, y->name);
}

static gint by_age(gconstpointer a, gconstpointer b)
{
	const Reminder *x = *(Reminder **)a, *y = *(Reminder **)b;
	if (x->created != y->created)
		return x->created < y->created ? -1 : 1;
	return g_strcmp0(x->uid, y->uid);
}

void rem_load(void)
{
	if (lists)
		g_ptr_array_free(lists, TRUE);
	if (items)
		g_ptr_array_free(items, TRUE);
	lists = g_ptr_array_new_with_free_func((GDestroyNotify)list_free);
	items = g_ptr_array_new_with_free_func((GDestroyNotify)reminder_free);
	g_mkdir_with_parents(rem_root(), 0700);
	GDir *d = g_dir_open(rem_root(), 0, NULL);
	const char *name;
	while (d && (name = g_dir_read_name(d))) {
		if (name[0] == '.')
			continue;
		g_autofree char *dir = g_build_filename(rem_root(), name, NULL);
		if (!g_file_test(dir, G_FILE_TEST_IS_DIR))
			continue;
		List *l = g_new0(List, 1);
		l->id = g_strdup(name);
		l->dir = g_strdup(dir);
		read_list_meta(l);
		g_ptr_array_add(lists, l);
		GDir *ld = g_dir_open(dir, 0, NULL);
		const char *f;
		while (ld && (f = g_dir_read_name(ld))) {
			if (!g_str_has_suffix(f, ".ics"))
				continue;
			Reminder *r = g_new0(Reminder, 1);
			r->list = l;
			r->path = g_build_filename(dir, f, NULL);
			if (read_file(r))
				g_ptr_array_add(items, r);
			else
				reminder_free(r);
		}
		if (ld)
			g_dir_close(ld);
	}
	if (d)
		g_dir_close(d);
	g_ptr_array_sort(lists, by_list_order);
	g_ptr_array_sort(items, by_age);
}

GPtrArray *rem_lists(void) { return lists; }
GPtrArray *rem_reminders(void) { return items; }

List *rem_list_by_id(const char *id)
{
	for (guint i = 0; id && i < lists->len; i++)
		if (!strcmp(((List *)lists->pdata[i])->id, id))
			return lists->pdata[i];
	return NULL;
}

Reminder *rem_find(const char *uid)
{
	for (guint i = 0; uid && i < items->len; i++)
		if (!g_strcmp0(((Reminder *)items->pdata[i])->uid, uid))
			return items->pdata[i];
	return NULL;
}

List *rem_default_list(void)
{
	for (guint i = 0; i < lists->len; i++)
		if (!g_strcmp0(((List *)lists->pdata[i])->name, "Reminders"))
			return lists->pdata[i];
	return lists->len ? lists->pdata[0] : rem_list_new("Reminders", rem_colours[4]);
}

GPtrArray *rem_subtasks(Reminder *r)
{
	GPtrArray *out = g_ptr_array_new();
	for (guint i = 0; i < items->len; i++) {
		Reminder *s = items->pdata[i];
		if (s->parent && !g_strcmp0(s->parent, r->uid))
			g_ptr_array_add(out, s);
	}
	return out;
}

/* ---- Lists ---- */

List *rem_list_new(const char *name, const char *colour)
{
	g_autofree char *u = new_uid();
	List *l = g_new0(List, 1);
	l->id = g_strndup(u, 8);
	l->dir = g_build_filename(rem_root(), l->id, NULL);
	g_mkdir_with_parents(l->dir, 0700);
	l->name = g_strdup(name);
	l->colour = g_strdup(valid_colour(colour) ? colour : rem_colours[4]);
	write_line(l->dir, "displayname", l->name);
	write_line(l->dir, "color", l->colour);
	g_ptr_array_add(lists, l);
	g_ptr_array_sort(lists, by_list_order);
	return l;
}

void rem_list_rename(List *l, const char *name)
{
	g_free(l->name);
	l->name = g_strdup(name);
	write_line(l->dir, "displayname", name);
	g_ptr_array_sort(lists, by_list_order);
}

void rem_list_set_colour(List *l, const char *colour)
{
	if (!valid_colour(colour))
		return;
	g_free(l->colour);
	l->colour = g_strdup(colour);
	write_line(l->dir, "color", colour);
}

void rem_list_delete(List *l)
{
	for (guint i = items->len; i-- > 0;) {
		Reminder *r = items->pdata[i];
		if (r->list == l) {
			remove_file(r->path);
			g_ptr_array_remove_index(items, i);
		}
	}
	GDir *d = g_dir_open(l->dir, 0, NULL);
	const char *f;
	while (d && (f = g_dir_read_name(d))) {
		g_autofree char *p = g_build_filename(l->dir, f, NULL);
		remove_file(p);
	}
	if (d)
		g_dir_close(d);
	g_rmdir(l->dir);
	g_ptr_array_remove(lists, l);
}

/* ---- Reminders ---- */

Reminder *rem_reminder_new(List *l, const char *title)
{
	Reminder *r = g_new0(Reminder, 1);
	r->list = l;
	r->uid = new_uid();
	g_autofree char *file = g_strconcat(r->uid, ".ics", NULL);
	r->path = g_build_filename(l->dir, file, NULL);
	icalcomponent *cal = icalcomponent_new_vcalendar();
	icalcomponent_add_property(cal, icalproperty_new_version("2.0"));
	icalcomponent_add_property(cal, icalproperty_new_prodid("-//G4 Linux//Reminders " REMINDERS_VERSION "//EN"));
	icalcomponent *t = icalcomponent_new_vtodo();
	icalcomponent_add_property(t, icalproperty_new_uid(r->uid));
	icalcomponent_add_property(t, icalproperty_new_created(ical_utc_now()));
	icalcomponent_add_component(cal, t);
	r->cal = cal;
	r->title = g_strdup(title ? title : "");
	r->notes = g_strdup("");
	r->created = g_get_real_time() / G_USEC_PER_SEC;
	r->unsaved = TRUE;
	g_ptr_array_add(items, r);
	return r;
}

void (*rem_not_saved)(void);

gboolean rem_reminder_save(Reminder *r)
{
	write_fields(r);
	char *text = icalcomponent_as_ical_string_r(r->cal);
	if (!text)
		return FALSE;
	GError *e = NULL;
	FileChange *c = file_undo_begin(r->path);
	gboolean ok = g_file_set_contents(r->path, text, -1, &e);
	file_undo_end(c);
	free(text);
	r->failed = !ok;
	if (!ok) {
		if (rem_not_saved)
			rem_not_saved();
		g_printerr("g4-reminders: %s\n", e->message);
		g_clear_error(&e);
		return FALSE;
	}
	r->stamp = file_stamp(r->path);
	r->unsaved = FALSE;
	return TRUE;
}

gboolean rem_reminder_complete(Reminder *r)
{
	gint64 t = g_get_real_time() / G_USEC_PER_SEC;
	if (r->repeat && r->due && !r->done) {
		write_fields(r);
		icalcomponent *before = icalcomponent_new_clone(r->cal), *copy = repeat_tick(r->cal, t);
		if (copy) {
			/* This time's record first: whatever happens after, what was done isn't lost. */
			Reminder *d = g_new0(Reminder, 1);
			d->list = r->list;
			d->cal = copy;
			d->uid = g_strdup(icalcomponent_get_uid(todo_of(d)));
			g_autofree char *file = g_strconcat(d->uid, ".ics", NULL);
			d->path = g_build_filename(r->list->dir, file, NULL);
			read_fields(d);
			if (rem_reminder_save(d)) {
				read_fields(r);
				if (rem_reminder_save(r)) {
					g_ptr_array_add(items, d);
					icalcomponent_free(before);
					return TRUE;
				}
				remove_file(d->path);
			}
			reminder_free(d);
			icalcomponent_free(r->cal);
			r->cal = before;
			read_fields(r);
			return FALSE;
		}
		icalcomponent_free(before);
	}
	r->done = TRUE;
	r->done_at = t;
	rem_reminder_save(r);
	return FALSE;
}

void rem_reminder_delete(Reminder *r)
{
	g_autoptr(GPtrArray) subs = rem_subtasks(r);
	for (guint i = 0; i < subs->len; i++)
		rem_reminder_delete(subs->pdata[i]);
	remove_file(r->path);
	g_ptr_array_remove(items, r);
}

void rem_reminder_move(Reminder *r, List *to)
{
	if (r->list == to)
		return;
	g_autofree char *file = g_path_get_basename(r->path);
	g_autofree char *dest = g_build_filename(to->dir, file, NULL);
	FileChange *from = file_undo_begin(r->path), *there = file_undo_begin(dest);
	gboolean moved = g_rename(r->path, dest) == 0;
	file_undo_end(from);
	file_undo_end(there);
	if (!moved)
		return;
	g_free(r->path);
	r->path = g_strdup(dest);
	r->list = to;
	r->stamp = file_stamp(r->path);
	/* Its subtasks go with it. */
	g_autoptr(GPtrArray) subs = rem_subtasks(r);
	for (guint i = 0; i < subs->len; i++)
		rem_reminder_move(subs->pdata[i], to);
}

/* ---- Changes from elsewhere ---- */

gboolean rem_reload(void)
{
	gboolean changed = FALSE;
	/* Lists gone, and the names and colours of those still here. */
	for (guint i = lists->len; i-- > 0;) {
		List *l = lists->pdata[i];
		if (!g_file_test(l->dir, G_FILE_TEST_IS_DIR)) {
			for (guint k = items->len; k-- > 0;)
				if (((Reminder *)items->pdata[k])->list == l)
					g_ptr_array_remove_index(items, k);
			g_ptr_array_remove_index(lists, i);
			changed = TRUE;
			continue;
		}
		g_autofree char *old_name = g_strdup(l->name), *old_colour = g_strdup(l->colour);
		read_list_meta(l);
		changed |= g_strcmp0(old_name, l->name) || g_strcmp0(old_colour, l->colour);
	}
	/* Reminders gone or changed. */
	for (guint i = items->len; i-- > 0;) {
		Reminder *r = items->pdata[i];
		if (r->unsaved)         /* new, its title still being typed */
			continue;
		gint64 s = file_stamp(r->path);
		if (!s) {
			g_ptr_array_remove_index(items, i);
			changed = TRUE;
		} else if (s != r->stamp) {
			if (!read_file(r))
				g_ptr_array_remove_index(items, i);
			changed = TRUE;
		}
	}
	/* New lists and reminders. */
	GDir *d = g_dir_open(rem_root(), 0, NULL);
	const char *name;
	while (d && (name = g_dir_read_name(d))) {
		if (name[0] == '.')
			continue;
		g_autofree char *dir = g_build_filename(rem_root(), name, NULL);
		if (!g_file_test(dir, G_FILE_TEST_IS_DIR))
			continue;
		List *l = rem_list_by_id(name);
		if (!l) {
			l = g_new0(List, 1);
			l->id = g_strdup(name);
			l->dir = g_strdup(dir);
			read_list_meta(l);
			g_ptr_array_add(lists, l);
			changed = TRUE;
		}
		GDir *ld = g_dir_open(dir, 0, NULL);
		const char *f;
		while (ld && (f = g_dir_read_name(ld))) {
			if (!g_str_has_suffix(f, ".ics"))
				continue;
			g_autofree char *path = g_build_filename(dir, f, NULL);
			gboolean known = FALSE;
			for (guint k = 0; k < items->len && !known; k++)
				known = !strcmp(((Reminder *)items->pdata[k])->path, path);
			if (known)
				continue;
			Reminder *r = g_new0(Reminder, 1);
			r->list = l;
			r->path = g_strdup(path);
			if (read_file(r)) {
				g_ptr_array_add(items, r);
				changed = TRUE;
			} else {
				reminder_free(r);
			}
		}
		if (ld)
			g_dir_close(ld);
	}
	if (d)
		g_dir_close(d);
	if (changed) {
		g_ptr_array_sort(lists, by_list_order);
		g_ptr_array_sort(items, by_age);
	}
	return changed;
}

typedef struct {
	GCallback cb;
	gpointer data;
	guint timer;
	GPtrArray *monitors;
} Watch;

static Watch watch;

static void watch_dirs(void);

static gboolean settle(gpointer u)
{
	(void)u;
	watch.timer = 0;
	watch_dirs();   /* a new list's folder is watched too */
	((void (*)(gpointer))watch.cb)(watch.data);
	return G_SOURCE_REMOVE;
}

static void on_event(GFileMonitor *m, GFile *f, GFile *other, GFileMonitorEvent ev, gpointer u)
{
	(void)m; (void)f; (void)other; (void)ev; (void)u;
	if (watch.timer)
		g_source_remove(watch.timer);
	watch.timer = g_timeout_add(250, settle, NULL);
}

static void watch_dir(const char *dir)
{
	for (guint i = 0; i < watch.monitors->len; i++)
		if (!strcmp(g_object_get_data(watch.monitors->pdata[i], "dir"), dir))
			return;
	g_autoptr(GFile) f = g_file_new_for_path(dir);
	GFileMonitor *m = g_file_monitor_directory(f, G_FILE_MONITOR_NONE, NULL, NULL);
	if (!m)
		return;
	g_object_set_data_full(G_OBJECT(m), "dir", g_strdup(dir), g_free);
	g_signal_connect(m, "changed", G_CALLBACK(on_event), NULL);
	g_ptr_array_add(watch.monitors, m);
}

static void watch_dirs(void)
{
	/* (a list deleted and then put back has a new folder of the same name) */
	for (guint i = watch.monitors->len; i-- > 0;)
		if (!g_file_test(g_object_get_data(watch.monitors->pdata[i], "dir"), G_FILE_TEST_IS_DIR))
			g_ptr_array_remove_index(watch.monitors, i);
	watch_dir(rem_root());
	for (guint i = 0; i < lists->len; i++)
		watch_dir(((List *)lists->pdata[i])->dir);
}

void rem_watch(GCallback changed, gpointer data)
{
	watch.cb = changed;
	watch.data = data;
	if (!watch.monitors)
		watch.monitors = g_ptr_array_new_with_free_func(g_object_unref);
	watch_dirs();
}

/* ---- How often ---- */

const char *const rem_repeat_names[] = {"Never", "Every Day", "Every Weekday", "Every Week", "Every 2 Weeks",
					"Every Month", "Every Year", "Custom", NULL};

static int by_len(const short *a, int max)
{
	int n = 0;
	while (n < max && a[n] != ICAL_RECURRENCE_ARRAY_MAX)
		n++;
	return n;
}

Repeat rem_repeat_of(const char *rule)
{
	if (!rule || !*rule)
		return REPEAT_NEVER;
	struct icalrecurrencetype r = icalrecurrencetype_from_string(rule);
	int days = by_len(r.by_day, ICAL_BY_DAY_SIZE), mdays = by_len(r.by_month_day, ICAL_BY_MONTHDAY_SIZE);
	int months = by_len(r.by_month, ICAL_BY_MONTH_SIZE), pos = by_len(r.by_set_pos, ICAL_BY_SETPOS_SIZE);
	if (r.count || !icaltime_is_null_time(r.until) || by_len(r.by_hour, ICAL_BY_HOUR_SIZE) ||
	    by_len(r.by_minute, ICAL_BY_MINUTE_SIZE) || by_len(r.by_year_day, ICAL_BY_YEARDAY_SIZE) ||
	    by_len(r.by_week_no, ICAL_BY_WEEKNO_SIZE))
		return REPEAT_OTHER;
	/* (the last of the 28th to the 31st: rem_repeat_rule's end of a month) */
	gboolean month_end = pos == 1 && r.by_set_pos[0] == -1 && mdays > 1 && r.by_month_day[0] == 28;
	gboolean one_day = !days && (month_end || (!pos && mdays <= 1));
	switch (r.freq) {
	case ICAL_DAILY_RECURRENCE:
		return r.interval <= 1 && !days && !mdays && !months && !pos ? REPEAT_DAY : REPEAT_OTHER;
	case ICAL_WEEKLY_RECURRENCE:
		if (mdays || months || pos)
			return REPEAT_OTHER;
		if (days == 5 && r.interval <= 1) {
			int bits = 0;
			for (int i = 0; i < 5; i++)
				bits |= 1 << r.by_day[i];
			return bits == (1 << 2 | 1 << 3 | 1 << 4 | 1 << 5 | 1 << 6) ? REPEAT_WEEKDAY : REPEAT_OTHER;
		}
		return days > 1 ? REPEAT_OTHER : r.interval <= 1 ? REPEAT_WEEK : r.interval == 2 ? REPEAT_TWO_WEEKS : REPEAT_OTHER;
	case ICAL_MONTHLY_RECURRENCE:
		return r.interval <= 1 && !months && one_day ? REPEAT_MONTH : REPEAT_OTHER;
	case ICAL_YEARLY_RECURRENCE:
		return r.interval <= 1 && months <= 1 && one_day ? REPEAT_YEAR : REPEAT_OTHER;
	default:
		return REPEAT_OTHER;
	}
}

char *rem_repeat_rule(Repeat how, gint64 due)
{
	g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(due);
	int day = g_date_time_get_day_of_month(d);
	switch (how) {
	case REPEAT_DAY: return g_strdup("FREQ=DAILY");
	case REPEAT_WEEKDAY: return g_strdup("FREQ=WEEKLY;BYDAY=MO,TU,WE,TH,FR");
	case REPEAT_WEEK: return g_strdup("FREQ=WEEKLY");
	case REPEAT_TWO_WEEKS: return g_strdup("FREQ=WEEKLY;INTERVAL=2");
	case REPEAT_MONTH:
		if (day <= 28)
			return g_strdup("FREQ=MONTHLY");
		return g_strdup_printf("FREQ=MONTHLY;BYMONTHDAY=28,29%s%s;BYSETPOS=-1", day > 29 ? ",30" : "", day > 30 ? ",31" : "");
	case REPEAT_YEAR:
		if (day == 29 && g_date_time_get_month(d) == 2)
			return g_strdup("FREQ=YEARLY;BYMONTHDAY=28,29;BYMONTH=2;BYSETPOS=-1");
		return g_strdup("FREQ=YEARLY");
	default: return NULL;
	}
}

/* ---- Times ---- */

static GDate *date_of(gint64 secs)
{
	g_autoptr(GDateTime) t = g_date_time_new_from_unix_local(secs);
	return g_date_new_dmy(g_date_time_get_day_of_month(t), g_date_time_get_month(t), g_date_time_get_year(t));
}

static int days_from_today(gint64 secs)
{
	GDate *d = date_of(secs);
	GDate *today = date_of(g_get_real_time() / G_USEC_PER_SEC);
	int n = g_date_days_between(today, d);
	g_date_free(d);
	g_date_free(today);
	return n;
}

gint64 reminder_alarm(Reminder *r)
{
	if (!r->due || r->done)
		return 0;
	return r->due_time ? r->due : r->due + 9 * 3600;
}

gboolean reminder_is_today(Reminder *r)
{
	return r->due && !r->done && days_from_today(r->due) <= 0;
}

gboolean reminder_overdue(Reminder *r)
{
	if (!r->due || r->done)
		return FALSE;
	if (r->due_time)
		return r->due < g_get_real_time() / G_USEC_PER_SEC;
	return days_from_today(r->due) < 0;
}

char *reminder_due_text(Reminder *r)
{
	if (!r->due)
		return NULL;
	g_autoptr(GDateTime) t = g_date_time_new_from_unix_local(r->due);
	int n = days_from_today(r->due);
	g_autofree char *day = n == 0 ? g_strdup("Today") : n == 1 ? g_strdup("Tomorrow") : n == -1 ? g_strdup("Yesterday")
			     : n > 1 && n < 7 ? g_date_time_format(t, "%A")
			     : g_date_time_format(t, "%a %-e %b %Y");
	if (!r->due_time)
		return g_steal_pointer(&day);
	g_autofree char *time = g_date_time_format(t, "%-l:%M %p");
	return g_strdup_printf("%s, %s", day, time);
}
