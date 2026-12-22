/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * What Podcasts keeps: one SQLite file, ~/.local/share/g4linux/podcasts/podcasts.db, with the shows, their
 * episodes (the notes as they came, read only when shown) and Up Next; the downloads are beside it. The window
 * and the thread that refreshes each have a connection of their own, with SQLite's log ahead of the file (WAL),
 * so a long feed being written never holds the window up.
 */
#include "podcasts.h"
#include <errno.h>
#include <glib/gstdio.h>
#include <sqlite3.h>
#include "g4tr.h"

#define HOUR 3600
#define KEEP_EPISODES FEED_MAX_EPISODES

Store *db;

struct Store {
	sqlite3 *q;
};

static const char SCHEMA[] =
	"CREATE TABLE IF NOT EXISTS shows ("
	" id INTEGER PRIMARY KEY, url TEXT NOT NULL UNIQUE, title TEXT NOT NULL DEFAULT '', author TEXT, about TEXT, link TEXT,"
	" art TEXT, etag TEXT, modified TEXT, checked INTEGER NOT NULL DEFAULT 0, next_check INTEGER NOT NULL DEFAULT 0,"
	" failures INTEGER NOT NULL DEFAULT 0, error TEXT, added INTEGER NOT NULL, keep INTEGER NOT NULL DEFAULT 0,"
	" ended INTEGER NOT NULL DEFAULT 0);"
	"CREATE TABLE IF NOT EXISTS episodes ("
	" id INTEGER PRIMARY KEY, show INTEGER NOT NULL, guid TEXT NOT NULL, title TEXT NOT NULL, notes TEXT, link TEXT,"
	" url TEXT NOT NULL, type TEXT, art TEXT, published INTEGER NOT NULL DEFAULT 0, size INTEGER NOT NULL DEFAULT 0,"
	" duration INTEGER NOT NULL DEFAULT 0, chapters TEXT, chapters_url TEXT, pos REAL NOT NULL DEFAULT 0,"
	" played INTEGER NOT NULL DEFAULT 0, played_at INTEGER NOT NULL DEFAULT 0, file TEXT, file_size INTEGER NOT NULL DEFAULT 0,"
	" file_at INTEGER NOT NULL DEFAULT 0, came INTEGER NOT NULL DEFAULT 0, sum INTEGER NOT NULL DEFAULT 0, UNIQUE(show, guid));"
	"CREATE INDEX IF NOT EXISTS episodes_date ON episodes(published DESC);"
	"CREATE INDEX IF NOT EXISTS episodes_show ON episodes(show, published DESC);"
	"CREATE INDEX IF NOT EXISTS episodes_url ON episodes(show, url);"
	"CREATE INDEX IF NOT EXISTS episodes_file ON episodes(file) WHERE file IS NOT NULL;"
	"CREATE TABLE IF NOT EXISTS queue (place INTEGER NOT NULL, episode INTEGER NOT NULL UNIQUE);";

static gint64 now(void)
{
	return g_get_real_time() / G_USEC_PER_SEC;
}

const char *data_dir(void)
{
	static char *d;
	if (g_once_init_enter(&d))
		g_once_init_leave(&d, g_build_filename(g_get_user_data_dir(), "g4linux", "podcasts", NULL));
	return d;
}

const char *cache_dir(void)
{
	static char *d;
	if (g_once_init_enter(&d))
		g_once_init_leave(&d, g_build_filename(g_get_user_cache_dir(), "g4linux", "podcasts", NULL));
	return d;
}

/* A statement with its values: i int64, d double, s text (NULL: none) */
static sqlite3_stmt *prep(Store *s, const char *sql, const char *types, ...)
{
	sqlite3_stmt *st = NULL;
	if (sqlite3_prepare_v2(s->q, sql, -1, &st, NULL) != SQLITE_OK) {
		g_printerr("g4-podcasts: %s: %s\n", sqlite3_errmsg(s->q), sql);
		return NULL;
	}
	va_list a;
	va_start(a, types);
	for (int i = 1; *types; types++, i++) {
		if (*types == 'i')
			sqlite3_bind_int64(st, i, va_arg(a, gint64));
		else if (*types == 'd')
			sqlite3_bind_double(st, i, va_arg(a, double));
		else
			sqlite3_bind_text(st, i, va_arg(a, const char *), -1, SQLITE_TRANSIENT);
	}
	va_end(a);
	return st;
}

static gboolean run(Store *s, sqlite3_stmt *st)
{
	if (!st)
		return FALSE;
	int r = sqlite3_step(st);
	sqlite3_finalize(st);
	if (r != SQLITE_DONE && r != SQLITE_ROW) {
		g_printerr("g4-podcasts: saving: %s\n", sqlite3_errmsg(s->q));
		return FALSE;
	}
	return TRUE;
}

#define DO(s, ...) run(s, prep(s, __VA_ARGS__))

static gint64 number(sqlite3_stmt *st)
{
	gint64 v = st && sqlite3_step(st) == SQLITE_ROW ? sqlite3_column_int64(st, 0) : 0;
	sqlite3_finalize(st);
	return v;
}

static char *text(sqlite3_stmt *st, int i)
{
	return g_strdup((const char *)sqlite3_column_text(st, i));
}

Store *store_open(GError **err)
{
	g_autofree char *downloads = g_build_filename(data_dir(), "downloads", NULL);
	g_autofree char *path = g_build_filename(data_dir(), "podcasts.db", NULL);
	if (g_mkdir_with_parents(downloads, 0700) != 0) {
		g_set_error(err, G_FILE_ERROR, g_file_error_from_errno(errno), _("%s can't be made: %s"), downloads, g_strerror(errno));
		return NULL;
	}
	Store *s = g_new0(Store, 1);
	if (sqlite3_open(path, &s->q) != SQLITE_OK) {
		g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_FAILED, _("%s can't be opened: %s"), path, sqlite3_errmsg(s->q));
		store_close(s);
		return NULL;
	}
	sqlite3_busy_timeout(s->q, 10000);
	char *e = NULL;
	if (sqlite3_exec(s->q, "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;", NULL, NULL, &e) != SQLITE_OK ||
	    sqlite3_exec(s->q, SCHEMA, NULL, NULL, &e) != SQLITE_OK) {
		g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_FAILED, _("%s can't be used: %s"), path, e ? e : "?");
		sqlite3_free(e);
		store_close(s);
		return NULL;
	}
	return s;
}

void store_close(Store *s)
{
	if (s)
		sqlite3_close(s->q);
	g_free(s);
}

/* ---- Shows ---- */

void show_free(Show *s)
{
	if (!s)
		return;
	g_free(s->url); g_free(s->title); g_free(s->author); g_free(s->about); g_free(s->link); g_free(s->art); g_free(s->error);
	g_free(s);
}

#define SHOW_COLUMNS \
	"SELECT s.id, s.url, s.title, s.author, s.link, s.art, s.error, s.checked, s.next_check, s.added, s.keep, s.ended," \
	" (SELECT count(*) FROM episodes e WHERE e.show = s.id AND e.played = 0 AND e.came > 0)," \
	" (SELECT count(*) FROM episodes e WHERE e.show = s.id), "

static Show *show_row(sqlite3_stmt *st)
{
	Show *s = g_new0(Show, 1);
	s->id = sqlite3_column_int64(st, 0);
	s->url = text(st, 1);
	s->title = text(st, 2);
	s->author = text(st, 3);
	s->link = text(st, 4);
	s->art = text(st, 5);
	s->error = text(st, 6);
	s->checked = sqlite3_column_int64(st, 7);
	s->next_check = sqlite3_column_int64(st, 8);
	s->added = sqlite3_column_int64(st, 9);
	s->keep = sqlite3_column_int(st, 10);
	s->ended = sqlite3_column_int(st, 11);
	s->fresh = sqlite3_column_int(st, 12);
	s->episodes = sqlite3_column_int(st, 13);
	s->about = text(st, 14);
	if (!s->title || !*s->title) {
		g_free(s->title);
		s->title = g_strdup(s->url);
	}
	return s;
}

static int by_name(gconstpointer a, gconstpointer b)
{
	const Show *x = *(Show *const *)a, *y = *(Show *const *)b;
	const char *p = x->title, *q = y->title;
	p += g_ascii_strncasecmp(p, "The ", 4) ? 0 : 4;
	q += g_ascii_strncasecmp(q, "The ", 4) ? 0 : 4;
	g_autofree char *i = g_utf8_casefold(p, -1), *j = g_utf8_casefold(q, -1);
	return g_utf8_collate(i, j);
}

GPtrArray *store_shows(Store *s)
{
	GPtrArray *a = g_ptr_array_new_with_free_func((GDestroyNotify)show_free);
	sqlite3_stmt *st = prep(s, SHOW_COLUMNS "NULL FROM shows s", "");
	while (st && sqlite3_step(st) == SQLITE_ROW)
		g_ptr_array_add(a, show_row(st));
	sqlite3_finalize(st);
	g_ptr_array_sort(a, by_name);
	return a;
}

Show *store_show(Store *s, gint64 id)
{
	sqlite3_stmt *st = prep(s, SHOW_COLUMNS "s.about FROM shows s WHERE s.id = ?", "i", id);
	Show *w = st && sqlite3_step(st) == SQLITE_ROW ? show_row(st) : NULL;
	sqlite3_finalize(st);
	return w;
}

gint64 store_show_by_url(Store *s, const char *url)
{
	/* (http and https of one address are one show) */
	const char *rest = strstr(url, "://");
	if (!rest)
		return 0;
	g_autofree char *a = g_strconcat("http", rest, NULL), *b = g_strconcat("https", rest, NULL);
	return number(prep(s, "SELECT id FROM shows WHERE url IN (?, ?)", "ss", a, b));
}

gint64 store_show_add(Store *s, const char *url, const char *title)
{
	gint64 id = store_show_by_url(s, url);
	if (id)
		return id;
	if (!DO(s, "INSERT INTO shows (url, title, added) VALUES (?, ?, ?)", "ssi", url, title ? title : "", now()))
		return 0;
	return sqlite3_last_insert_rowid(s->q);
}

void store_show_remove(Store *s, gint64 id)
{
	sqlite3_stmt *st = prep(s, "SELECT id FROM episodes WHERE show = ? AND file IS NOT NULL", "i", id);
	g_autoptr(GArray) files = g_array_new(FALSE, FALSE, sizeof(gint64));
	while (st && sqlite3_step(st) == SQLITE_ROW) {
		gint64 e = sqlite3_column_int64(st, 0);
		g_array_append_val(files, e);
	}
	sqlite3_finalize(st);
	for (guint i = 0; i < files->len; i++)
		store_undownload(s, g_array_index(files, gint64, i));
	if (!DO(s, "BEGIN IMMEDIATE", ""))
		return;
	DO(s, "DELETE FROM queue WHERE episode IN (SELECT id FROM episodes WHERE show = ?)", "i", id);
	DO(s, "DELETE FROM episodes WHERE show = ?", "i", id);
	DO(s, "DELETE FROM shows WHERE id = ?", "i", id);
	DO(s, "COMMIT", "");
}

void store_show_no_art(Store *s, gint64 id)
{
	DO(s, "UPDATE shows SET art = NULL WHERE id = ?", "i", id);
}

void store_show_keep(Store *s, gint64 id, int keep)
{
	DO(s, "UPDATE shows SET keep = ? WHERE id = ?", "ii", (gint64)keep, id);
}

/* ---- Episodes ---- */

void episode_free_(Episode *e)
{
	if (!e)
		return;
	g_free(e->title); g_free(e->show_title); g_free(e->url); g_free(e->type); g_free(e->link); g_free(e->file); g_free(e->art);
	g_free(e);
}

#define EPISODE_COLUMNS \
	"SELECT e.id, e.show, e.title, s.title, e.url, e.type, e.link, e.file, e.art, e.published, e.size, e.duration, e.pos," \
	" e.played, q.place IS NOT NULL FROM episodes e JOIN shows s ON s.id = e.show LEFT JOIN queue q ON q.episode = e.id "

static Episode *episode_row(sqlite3_stmt *st)
{
	Episode *e = g_new0(Episode, 1);
	e->id = sqlite3_column_int64(st, 0);
	e->show = sqlite3_column_int64(st, 1);
	e->title = text(st, 2);
	e->show_title = text(st, 3);
	e->url = text(st, 4);
	e->type = text(st, 5);
	e->link = text(st, 6);
	e->file = text(st, 7);
	e->art = text(st, 8);
	e->published = sqlite3_column_int64(st, 9);
	e->size = sqlite3_column_int64(st, 10);
	e->duration = sqlite3_column_int(st, 11);
	e->pos = sqlite3_column_double(st, 12);
	e->state = sqlite3_column_int(st, 13) ? EP_PLAYED : e->pos > 0 ? EP_PARTLY : EP_NEW;
	e->queued = sqlite3_column_int(st, 14);
	return e;
}

GPtrArray *store_episodes(Store *s, ListKind kind, gint64 show, const char *search)
{
	/* (LIKE's own signs in what was typed are only letters) */
	GString *like = g_string_new("%");
	for (const char *p = search ? search : ""; *p; p++) {
		if (strchr("%_\\", *p))
			g_string_append_c(like, '\\');
		g_string_append_c(like, *p);
	}
	g_string_append_c(like, '%');
	static const char *const where[] = {
		[LIST_SHOW] = EPISODE_COLUMNS "WHERE e.show = ?1 AND (e.title LIKE ?2 ESCAPE '\\') ORDER BY e.published DESC, e.id LIMIT 4000",
		[LIST_LATEST] = EPISODE_COLUMNS "WHERE ?1 = 0 AND (e.title LIKE ?2 ESCAPE '\\' OR s.title LIKE ?2 ESCAPE '\\')"
				" ORDER BY e.published DESC, e.id LIMIT 300",
		[LIST_DOWNLOADED] = EPISODE_COLUMNS "WHERE ?1 = 0 AND e.file IS NOT NULL AND (e.title LIKE ?2 ESCAPE '\\' OR"
				    " s.title LIKE ?2 ESCAPE '\\') ORDER BY e.published DESC, e.id",
		[LIST_QUEUE] = EPISODE_COLUMNS "WHERE ?1 = 0 AND q.place IS NOT NULL AND (e.title LIKE ?2 ESCAPE '\\' OR"
			       " s.title LIKE ?2 ESCAPE '\\') ORDER BY q.place",
	};
	GPtrArray *a = g_ptr_array_new_with_free_func((GDestroyNotify)episode_free_);
	sqlite3_stmt *st = prep(s, where[kind], "is", kind == LIST_SHOW ? show : (gint64)0, like->str);
	while (st && sqlite3_step(st) == SQLITE_ROW)
		g_ptr_array_add(a, episode_row(st));
	sqlite3_finalize(st);
	g_string_free(like, TRUE);
	return a;
}

Episode *store_episode(Store *s, gint64 id)
{
	sqlite3_stmt *st = prep(s, EPISODE_COLUMNS "WHERE e.id = ?", "i", id);
	Episode *e = st && sqlite3_step(st) == SQLITE_ROW ? episode_row(st) : NULL;
	sqlite3_finalize(st);
	return e;
}

static char *one_text(sqlite3_stmt *st)
{
	char *t = st && sqlite3_step(st) == SQLITE_ROW ? text(st, 0) : NULL;
	sqlite3_finalize(st);
	return t;
}

char *store_notes(Store *s, gint64 id)
{
	return one_text(prep(s, "SELECT notes FROM episodes WHERE id = ?", "i", id));
}

void store_chapters(Store *s, gint64 id, char **t, char **url)
{
	*t = one_text(prep(s, "SELECT chapters FROM episodes WHERE id = ?", "i", id));
	*url = one_text(prep(s, "SELECT chapters_url FROM episodes WHERE id = ?", "i", id));
}

void store_set_chapters(Store *s, gint64 id, const char *t)
{
	DO(s, "UPDATE episodes SET chapters = ? WHERE id = ?", "si", t, id);
}

void store_set_place(Store *s, gint64 id, double pos, int duration)
{
	if (duration > 0)
		DO(s, "UPDATE episodes SET pos = ?, duration = ? WHERE id = ?", "dii", pos, (gint64)duration, id);
	else
		DO(s, "UPDATE episodes SET pos = ? WHERE id = ?", "di", pos, id);
}

void store_set_played(Store *s, gint64 id, gboolean played)
{
	DO(s, "UPDATE episodes SET played = ?, played_at = ?, pos = 0 WHERE id = ?", "iii", (gint64)played, played ? now() : 0, id);
}

void store_all_played(Store *s, gint64 show)
{
	DO(s, "UPDATE episodes SET played = 1, played_at = ?, pos = 0 WHERE show = ? AND played = 0", "ii", now(), show);
}

/* ---- Up Next ---- */

void store_queue_add(Store *s, gint64 id, gboolean first)
{
	if (!DO(s, "BEGIN IMMEDIATE", ""))
		return;
	DO(s, "DELETE FROM queue WHERE episode = ?", "i", id);
	DO(s, first ? "INSERT INTO queue SELECT coalesce(min(place), 0) - 1, ? FROM queue"
		    : "INSERT INTO queue SELECT coalesce(max(place), 0) + 1, ? FROM queue", "i", id);
	DO(s, "COMMIT", "");
}

void store_queue_remove(Store *s, gint64 id)
{
	DO(s, "DELETE FROM queue WHERE episode = ?", "i", id);
}

/* The order given: the ids of all that's in it */
void store_queue_order(Store *s, GArray *ids)
{
	if (!DO(s, "BEGIN IMMEDIATE", ""))
		return;
	for (guint i = 0; i < ids->len; i++)
		DO(s, "UPDATE queue SET place = ? WHERE episode = ?", "ii", (gint64)i, g_array_index(ids, gint64, i));
	DO(s, "COMMIT", "");
}

gint64 store_queue_first(Store *s)
{
	return number(prep(s, "SELECT episode FROM queue ORDER BY place LIMIT 1", ""));
}

/* ---- Refreshing ---- */

struct Merge {
	Store *s;
	gint64 show, came;
	sqlite3_stmt *find, *alike, *rename, *put;
	GHashTable *seen;         /* the ids of what the feed still has */
	int fresh;
	gboolean first, bad;
};

void store_feed_state(Store *s, gint64 show, FeedState *f)
{
	sqlite3_stmt *st = prep(s, "SELECT etag, modified, failures FROM shows WHERE id = ?", "i", show);
	memset(f, 0, sizeof *f);
	if (st && sqlite3_step(st) == SQLITE_ROW) {
		f->etag = text(st, 0);
		f->modified = text(st, 1);
		f->failures = sqlite3_column_int(st, 2);
	}
	sqlite3_finalize(st);
}

Merge *store_merge_begin(Store *s, gint64 show)
{
	Merge *m = g_new0(Merge, 1);
	m->s = s;
	m->show = show;
	m->came = now();
	/* (it may have been removed while its feed came) */
	m->bad = !DO(s, "BEGIN IMMEDIATE", "") || !number(prep(s, "SELECT count(*) FROM shows WHERE id = ?", "i", show));
	m->first = !number(prep(s, "SELECT count(*) FROM episodes WHERE show = ?", "i", show));
	m->seen = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	m->find = prep(s, "SELECT id, sum FROM episodes WHERE show = ? AND guid = ?", "");
	m->alike = prep(s, "SELECT id FROM episodes WHERE show = ? AND url = ? AND title = ? LIMIT 1", "");
	m->rename = prep(s, "UPDATE episodes SET guid = ? WHERE id = ?", "");
	m->put = prep(s,
		"INSERT INTO episodes (show, guid, title, notes, link, url, type, art, published, size, duration, chapters, chapters_url,"
		" came, sum) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15)"
		" ON CONFLICT(show, guid) DO UPDATE SET title = ?3, notes = ?4, link = ?5, url = ?6, type = ?7, art = ?8,"
		" published = CASE WHEN ?9 > 0 THEN ?9 ELSE published END, size = ?10,"
		" duration = CASE WHEN ?11 > 0 THEN ?11 ELSE duration END, chapters = coalesce(?12, chapters), chapters_url = ?13, sum = ?15",
		"");
	return m;
}

/* What an episode says, as one number (FNV-1a): the same again needn't be written */
static gint64 sum_of(const FeedEpisode *e)
{
	const char *parts[] = {e->title, e->notes, e->link, e->url, e->type, e->art, e->chapters, e->chapters_url};
	guint64 h = G_GUINT64_CONSTANT(14695981039346656037);
	for (guint i = 0; i < G_N_ELEMENTS(parts); i++) {
		for (const guchar *p = (const guchar *)(parts[i] ? parts[i] : ""); *p; p++)
			h = (h ^ *p) * G_GUINT64_CONSTANT(1099511628211);
		h = (h ^ 1) * G_GUINT64_CONSTANT(1099511628211);
	}
	const gint64 n[] = {e->published, e->size, e->duration};
	for (guint i = 0; i < G_N_ELEMENTS(n); i++)
		h = (h ^ (guint64)n[i]) * G_GUINT64_CONSTANT(1099511628211);
	return (gint64)(h >> 1);
}

void store_merge_episode(const FeedEpisode *e, gpointer u)
{
	Merge *m = u;
	if (m->bad || !m->put || !m->find)
		return;
	gint64 sum = sum_of(e), id = 0;
	sqlite3_bind_int64(m->find, 1, m->show);
	sqlite3_bind_text(m->find, 2, e->guid, -1, SQLITE_TRANSIENT);
	gboolean had = sqlite3_step(m->find) == SQLITE_ROW, same = FALSE;
	if (had) {
		id = sqlite3_column_int64(m->find, 0);
		same = sqlite3_column_int64(m->find, 1) == sum;
	}
	sqlite3_reset(m->find);
	/* (some feeds make new names for all their episodes each time: the same title with the same file is the same one) */
	if (!had && !m->first && m->alike && m->rename) {
		sqlite3_bind_int64(m->alike, 1, m->show);
		sqlite3_bind_text(m->alike, 2, e->url, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(m->alike, 3, e->title, -1, SQLITE_TRANSIENT);
		if (sqlite3_step(m->alike) == SQLITE_ROW) {
			id = sqlite3_column_int64(m->alike, 0);
			had = !g_hash_table_contains(m->seen, &id);
		}
		sqlite3_reset(m->alike);
		if (had) {
			sqlite3_bind_text(m->rename, 1, e->guid, -1, SQLITE_TRANSIENT);
			sqlite3_bind_int64(m->rename, 2, id);
			sqlite3_step(m->rename);
			sqlite3_reset(m->rename);
		}
	}
	if (had)
		g_hash_table_add(m->seen, g_memdup2(&id, sizeof id));
	if (same)
		return;
	/* (not from the future: it would stay at the top) */
	gint64 when = MIN(e->published, m->came);
	sqlite3_stmt *p = m->put;
	int i = 1;
	sqlite3_bind_int64(p, i++, m->show);
	sqlite3_bind_text(p, i++, e->guid, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(p, i++, e->title, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(p, i++, e->notes, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(p, i++, e->link, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(p, i++, e->url, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(p, i++, e->type, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(p, i++, e->art, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(p, i++, when ? when : had ? 0 : m->came);
	sqlite3_bind_int64(p, i++, e->size);
	sqlite3_bind_int64(p, i++, e->duration);
	sqlite3_bind_text(p, i++, e->chapters, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(p, i++, e->chapters_url, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(p, i++, m->first ? 0 : m->came);
	sqlite3_bind_int64(p, i++, sum);
	if (sqlite3_step(p) != SQLITE_DONE)
		m->bad = TRUE;
	else if (!had) {
		id = sqlite3_last_insert_rowid(m->s->q);
		g_hash_table_add(m->seen, g_memdup2(&id, sizeof id));
		m->fresh += !m->first;
	}
	sqlite3_reset(p);
	sqlite3_clear_bindings(p);
}

/* When to ask again: as often as the show has something new, an eighth of the time between its last episodes,
 * but never more than once an hour nor less than twice a day; and not before the feed itself says. */
static gint64 next_check(Store *s, gint64 show, gint64 max_age)
{
	gint64 gap = number(prep(s, "SELECT (max(published) - min(published)) / max(1, count(*) - 1) FROM"
				    " (SELECT published FROM episodes WHERE show = ? ORDER BY published DESC LIMIT 10)", "i", show));
	gint64 last = number(prep(s, "SELECT max(published) FROM episodes WHERE show = ?", "i", show));
	gint64 wait = CLAMP(MAX(gap, (now() - last) / 4) / 8, HOUR, 12 * HOUR);
	return now() + MAX(wait, MIN(max_age, 24 * HOUR));
}

gboolean store_merge_end(Merge *m, const FeedShow *f, const char *etag, const char *modified, gint64 max_age, int *fresh)
{
	Store *s = m->s;
	sqlite3_finalize(m->put);
	sqlite3_finalize(m->find);
	sqlite3_finalize(m->alike);
	sqlite3_finalize(m->rename);
	gboolean ok = !m->bad;
	if (ok) {
		ok = DO(s, "UPDATE shows SET title = coalesce(?, title), author = ?, about = ?, link = ?, art = ?, etag = ?, modified = ?,"
			   " checked = ?, failures = 0, error = NULL, ended = 0 WHERE id = ?", "sssssssii",
			f->title, f->author, f->about, f->link, f->art, etag, modified, now(), m->show);
		/* A feed that names its episodes anew each time mustn't fill the disk: of those it no longer has, the
		 * ones beyond the newest go, but for what's downloaded, queued or part played. */
		g_autoptr(GArray) old = g_array_new(FALSE, FALSE, sizeof(gint64));
		sqlite3_stmt *st = prep(s, "SELECT id FROM episodes WHERE show = ?1 AND file IS NULL AND pos = 0"
					   " AND id NOT IN (SELECT episode FROM queue) ORDER BY published DESC, id LIMIT -1 OFFSET ?2",
					"ii", m->show, (gint64)KEEP_EPISODES);
		while (st && sqlite3_step(st) == SQLITE_ROW) {
			gint64 id = sqlite3_column_int64(st, 0);
			if (!g_hash_table_contains(m->seen, &id))
				g_array_append_val(old, id);
		}
		sqlite3_finalize(st);
		for (guint i = 0; i < old->len; i++)
			DO(s, "DELETE FROM episodes WHERE id = ?", "i", g_array_index(old, gint64, i));
		DO(s, "UPDATE shows SET next_check = ? WHERE id = ?", "ii", next_check(s, m->show, max_age), m->show);
	}
	if (ok)
		ok = DO(s, "COMMIT", "");
	if (!ok)
		sqlite3_exec(s->q, "ROLLBACK", NULL, NULL, NULL);
	if (fresh)
		*fresh = ok ? m->fresh : 0;
	g_hash_table_unref(m->seen);
	g_free(m);
	return ok;
}

void store_feed_same(Store *s, gint64 show, gint64 max_age)
{
	DO(s, "UPDATE shows SET checked = ?, next_check = ?, failures = 0, error = NULL WHERE id = ?", "iii", now(),
	   next_check(s, show, max_age), show);
}

void store_feed_failed(Store *s, gint64 show, const char *why, gint64 retry_after, gboolean gone)
{
	gint64 n = number(prep(s, "SELECT failures FROM shows WHERE id = ?", "i", show));
	/* An hour, then two, four... to a day; or as long as it asked for */
	gint64 wait = MAX(HOUR << MIN(n, 4), 0);
	wait = CLAMP(MAX(wait, retry_after), HOUR, 7 * 24 * HOUR);
	DO(s, "UPDATE shows SET checked = ?, next_check = ?, failures = failures + 1, error = ?, ended = ? WHERE id = ?", "iisii", now(),
	   now() + MIN(wait, MAX(24 * HOUR, retry_after)), why, (gint64)gone, show);
}

void store_feed_moved(Store *s, gint64 show, const char *url)
{
	/* (from http to https, the one that has the address is the show itself) */
	gint64 had = store_show_by_url(s, url);
	if (!had || had == show)
		DO(s, "UPDATE shows SET url = ? WHERE id = ?", "si", url, show);
}

GArray *store_due(Store *s, gint64 when)
{
	GArray *a = g_array_new(FALSE, FALSE, sizeof(gint64));
	sqlite3_stmt *st = prep(s, "SELECT id FROM shows WHERE next_check <= ? AND ended = 0 ORDER BY next_check", "i", when);
	while (st && sqlite3_step(st) == SQLITE_ROW) {
		gint64 id = sqlite3_column_int64(st, 0);
		g_array_append_val(a, id);
	}
	sqlite3_finalize(st);
	return a;
}

gint64 store_next_due(Store *s)
{
	return number(prep(s, "SELECT min(next_check) FROM shows WHERE ended = 0", ""));
}

/* ---- Downloads ---- */

static char *download_path(const char *file)
{
	return g_build_filename(data_dir(), "downloads", file, NULL);
}

gint64 store_downloads_size(Store *s)
{
	return number(prep(s, "SELECT sum(file_size) FROM episodes WHERE file IS NOT NULL", ""));
}

void store_downloaded(Store *s, gint64 id, const char *file, gint64 size)
{
	/* (its show was removed while it came: nothing would ever count the file, or take it away) */
	if (DO(s, "UPDATE episodes SET file = ?, file_size = ?, file_at = ? WHERE id = ?", "siii", file, size, now(), id) &&
	    !sqlite3_changes(s->q)) {
		g_autofree char *p = download_path(file);
		g_unlink(p);
	}
}

void store_undownload(Store *s, gint64 id)
{
	g_autofree char *f = one_text(prep(s, "SELECT file FROM episodes WHERE id = ?", "i", id));
	if (f && !strchr(f, '/')) {
		g_autofree char *p = download_path(f);
		g_unlink(p);
	}
	DO(s, "UPDATE episodes SET file = NULL, file_size = 0 WHERE id = ?", "i", id);
}

GArray *store_wanted(Store *s)
{
	/* The newest KEEP of each show set so, not played and never here before (one the person removed stays gone) */
	GArray *a = g_array_new(FALSE, FALSE, sizeof(gint64));
	sqlite3_stmt *st = prep(s, "SELECT e.id FROM shows s JOIN episodes e ON e.show = s.id WHERE s.keep > 0 AND e.file IS NULL AND e.file_at = 0"
				   " AND e.played = 0 AND (SELECT count(*) FROM episodes n WHERE n.show = s.id AND"
				   " n.published > e.published) < s.keep ORDER BY e.published DESC LIMIT 100", "");
	while (st && sqlite3_step(st) == SQLITE_ROW) {
		gint64 id = sqlite3_column_int64(st, 0);
		g_array_append_val(a, id);
	}
	sqlite3_finalize(st);
	return a;
}

/* Downloads that have done their work go: those played more than DAYS ago (less than 0: they stay), then, while
 * ROOM more bytes don't fit under LIMIT (0: no limit), the ones played, longest ago first. What hasn't been
 * played is never taken; nor is BUT, the one playing. If that wouldn't make the room, none is taken for it. */
int store_clean(Store *s, gint64 limit, int days, gint64 room, gint64 but)
{
	int gone = 0;
	gint64 last = 0;
	if (room > 0 && limit > 0 && room > limit - number(prep(s, "SELECT coalesce(sum(file_size), 0) FROM episodes WHERE file IS NOT NULL"
								   " AND (played != 1 OR id = ?)", "i", but)))
		limit = 0;
	for (;;) {
		gint64 id = 0;
		if (days >= 0)
			id = number(prep(s, "SELECT id FROM episodes WHERE file IS NOT NULL AND played = 1 AND played_at <= ? AND id != ?"
					    " LIMIT 1", "ii", now() - (gint64)days * 86400, but));
		if (!id && limit > 0 && store_downloads_size(s) + room > limit)
			id = number(prep(s, "SELECT id FROM episodes WHERE file IS NOT NULL AND played = 1 AND id != ?"
					    " ORDER BY played_at LIMIT 1", "i", but));
		/* (the same one again: its going couldn't be written, on a full disk say) */
		if (!id || id == last)
			return gone;
		last = id;
		store_undownload(s, id);
		gone++;
	}
}
