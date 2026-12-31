/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Each account's workers. The window never waits on the network: it asks, and the
 * answers come back as events on the main loop (ui_event in window.c).
 *
 *   the worker   one IMAP connection, doing one job at a time from a queue: the
 *                folder list, bringing a folder up to date, a message's text, flags,
 *                moves, saving drafts, searching on the server. A message someone
 *                wants to read goes to the front of the queue.
 *   the idler    a second connection that waits in IDLE on the Inbox, and asks the
 *                worker to look when something arrives (or, on a server without
 *                IDLE, asks every few minutes).
 *                For a POP3 account it's the visitor: it looks at the server every few minutes,
 *                fetches what's new and hangs up; and the worker does what's done here (moves,
 *                drafts, mailboxes, searching), which never waits for the network.
 *   sending      the Outbox's messages, one after another, in a thread of its own, so a
 *                big attachment going out doesn't hold up reading.
 *
 * What's changed here (flags, moves, deletions, drafts, messages to send) is written down
 * first (store.c's ops), then done on the server in the order it was made, now or when it
 * can next be reached: without the network, Mail goes on working, and nothing is lost by
 * quitting. The worker does what's waiting before it asks the server what's there.
 *
 * A big folder is brought in newest first, 400 headers at a time, so the list fills
 * from the top while the rest comes in behind; after that only what changed is
 * fetched (with CONDSTORE, only the flags that changed). */
#include "mail.h"
#include <stdarg.h>
#include "g4tr.h"

#define BATCH 400
#define PREVIEW_UPTO 2000       /* previews for the newest messages of a big folder */
#define PREVIEW_BYTES 900

typedef enum { J_FOLDERS, J_SYNC, J_MORE, J_BODY, J_OPS, J_SEARCH, J_MAILBOX, J_RECONNECT, J_STOP } JobKind;

typedef struct {
	JobKind kind;
	gint64 folder, msg;
	gboolean full;
	char *text;
	guint serial;            /* (J_MAILBOX: what) */
} Job;

typedef struct Worker {
	Account *a;              /* the settings, copied: ours alone */
	GThread *thread, *idler;
	GAsyncQueue *q;
	GMutex lock;
	Imap *im, *idle_im;      /* (pointers guarded by lock, for waking) */
	gint stop;
	gint64 open_folder;      /* the folder the window shows (under lock) */
	GHashTable *queued;      /* folder ids with a sync waiting (under lock) */
	GHashTable *more;        /* folder id -> GArray of UIDs still to fetch (worker only) */
	gboolean blocked;        /* a certificate or password problem: wait to be restarted */
	gboolean announced;      /* EV_ONLINE sent for this connection */
	gboolean inbox_ready;    /* the Inbox was synced once: what comes after is new mail */
	int backoff;
	gint64 retry_at;         /* couldn't connect: not before then (monotonic) */
	gint nudge;              /* counts up when it's worth trying again now (Get Mail, the network is back) */
	gint nudged;             /* (the worker's: the last one it saw) */
	gint64 my_op;            /* the thing this worker is doing (it marks it busy) */
	int not_mine;
	gint64 bad_op;           /* the thing to do the connection broke on last, and how often */
	int bad_times;
	gboolean filled_special; /* fill_next's: Drafts and Sent are done, */
	gint64 filled;           /* and the last mailbox it asked for */
	gboolean troubled;       /* the last thing done had a problem to show */
	gint bodies;             /* messages asked for and not yet fetched */
	gboolean idle_works;
	/* POP3 */
	Pop *pop;                /* the visitor's connection (guarded by lock, for waking) */
	GCond wake;              /* it's time to look again: stop, nudge or ready has changed */
	gboolean ready;          /* the worker has seen to what was here: the visitor may begin (under lock) */
	gint searches;           /* asked for and not yet done */
	gint cant_read;          /* something here couldn't be read when the account started: it's said until it can be */
} Worker;

static void job_free(Job *j)
{
	if (!j)
		return;
	g_free(j->text);
	g_free(j);
}

void event_free(Event *e)
{
	if (!e)
		return;
	g_free(e->acct);
	if (e->bytes)
		g_bytes_unref(e->bytes);
	if (e->ids)
		g_array_unref(e->ids);
	g_free(e->text);
	cert_info_free(e->cert);
	g_free(e);
}

static gboolean dispatch(gpointer p)
{
	ui_event(p);
	event_free(p);
	return G_SOURCE_REMOVE;
}

/* Always queued. g_main_context_invoke runs FN at once, on this thread, whenever nobody's in the main loop, and what's
 * run here uses the window's store and lists, which are the main thread's alone. */
void on_main(GSourceFunc fn, gpointer data)
{
	g_idle_add_full(G_PRIORITY_DEFAULT, fn, data, NULL);
}

static void post(Event *e)
{
	on_main(dispatch, e);
}

static Event *ev(Worker *w, EventKind k)
{
	Event *e = g_new0(Event, 1);
	e->kind = k;
	e->acct = g_strdup(w->a->id);
	return e;
}

#define ALL_WELL -1              /* (MAIL_ERR_NET, a server that can't be reached, is 0) */

/* CODE: what's wrong, for the window to show, or ALL_WELL. */
static void status(Worker *w, int code, const char *fmt, ...) G_GNUC_PRINTF(3, 4);
static void status(Worker *w, int code, const char *fmt, ...)
{
	if (g_atomic_int_get(&w->stop))
		return;                 /* (cut off by quitting: no problem of the server's) */
	Event *e = ev(w, code == ALL_WELL ? EV_STATUS : EV_ERROR);
	va_list ap;
	va_start(ap, fmt);
	e->text = fmt ? g_strdup_vprintf(fmt, ap) : NULL;
	va_end(ap);
	e->code = code;
	if (code != ALL_WELL)
		w->troubled = TRUE;
	post(e);
}

static gboolean stopping(Worker *w)
{
	return g_atomic_int_get(&w->stop);
}

/* ---- The queue ---- */

static void push(Worker *w, Job *j, gboolean front)
{
	if (front)
		g_async_queue_push_front(w->q, j);
	else
		g_async_queue_push(w->q, j);
}

static void push_sync(Worker *w, gint64 folder, gboolean full)
{
	if (!folder || w->a->pop)       /* (POP3: what's in a mailbox is here) */
		return;
	g_mutex_lock(&w->lock);
	gboolean already = g_hash_table_contains(w->queued, &folder);
	if (!already) {
		gint64 *k = g_new(gint64, 1);
		*k = folder;
		g_hash_table_add(w->queued, k);
	}
	g_mutex_unlock(&w->lock);
	if (already && !full)
		return;
	Job *j = g_new0(Job, 1);
	j->kind = J_SYNC;
	j->folder = folder;
	j->full = full;
	push(w, j, FALSE);
}

static Job *ops_job(void)
{
	Job *j = g_new0(Job, 1);
	j->kind = J_OPS;
	return j;
}

/* ---- Connecting ---- */

static void drop(Worker *w)
{
	g_mutex_lock(&w->lock);
	Imap *im = w->im;
	w->im = NULL;
	g_mutex_unlock(&w->lock);
	imap_close(im);
	w->announced = FALSE;
}

static gboolean is_net(GError *e)
{
	return e && e->domain == MAIL_ERROR &&
	       (e->code == MAIL_ERR_NET || e->code == MAIL_ERR_TIMEOUT || e->code == MAIL_ERR_TLS);
}

static Imap *open_imap(Worker *w, GError **err)
{
	return account_imap_connect(w->a, err);
}

/* The worker's connection, made if need be. FALSE: none, and the problem reported. */
static gboolean ensure(Worker *w)
{
	if (w->im)
		return TRUE;
	if (w->blocked)
		return FALSE;
	int nudge = g_atomic_int_get(&w->nudge);
	if (nudge != w->nudged)
		w->backoff = 0;
	else if (g_get_monotonic_time() < w->retry_at)
		return FALSE;
	w->nudged = nudge;
	GError *e = NULL;
	status(w, ALL_WELL, _("Connecting to %s…"), w->a->imap_host);
	Imap *im = open_imap(w, &e);
	if (!im) {
		if (e->code == MAIL_ERR_CERT) {
			Event *x = ev(w, EV_CERT);
			x->cert = conn_take_cert_problem();
			x->text = g_strdup(e->message);
			post(x);
			w->blocked = TRUE;
		} else if (e->code == MAIL_ERR_AUTH || e->code == MAIL_ERR_NO_PASSWORD || e->code == MAIL_ERR_SIGNIN) {
			status(w, e->code, "%s", e->message);
			w->blocked = TRUE;
		} else if (e->code != MAIL_ERR_CANCELLED) {
			status(w, MAIL_ERR_NET, "%s", e->message);
			w->backoff = w->backoff ? MIN(w->backoff * 2, 300) : 5;
			w->retry_at = g_get_monotonic_time() + w->backoff * G_USEC_PER_SEC;
		}
		g_error_free(e);
		return FALSE;
	}
	g_mutex_lock(&w->lock);
	w->im = im;
	g_mutex_unlock(&w->lock);
	w->backoff = 0;
	if (!w->announced) {
		Event *x = ev(w, EV_ONLINE);
		x->text = g_strdup(imap_tls_summary(im));
		post(x);
		w->announced = TRUE;
	}
	return TRUE;
}

static int cmp_uid(gconstpointer a, gconstpointer b)
{
	guint32 x = *(const guint32 *)a, y = *(const guint32 *)b;
	return x < y ? -1 : x > y;
}

static gboolean select_folder(Worker *w, Folder *f, ImapSelected *sel, GError **err)
{
	if (!sel && imap_selected(w->im) && !strcmp(imap_selected(w->im), f->path))
		return TRUE;
	ImapSelected tmp;
	return imap_select(w->im, f->path, FALSE, sel ? sel : &tmp, err);
}

/* ---- Previews: the first bytes of each message's text, decoded ---- */

static char *preview_from(GBytes *b, const char *enc, const char *charset, gboolean html)
{
	gsize n;
	const char *d = g_bytes_get_data(b, &n);
	GBytes *dec;
	if (enc && !strcmp(enc, "base64")) {
		/* whole groups of four only: the rest was cut off mid-group */
		GString *clean = g_string_new(NULL);
		for (gsize i = 0; i < n; i++)
			if (g_ascii_isalnum(d[i]) || d[i] == '+' || d[i] == '/' || d[i] == '=')
				g_string_append_c(clean, d[i]);
		g_string_truncate(clean, clean->len & ~(gsize)3);
		dec = b64_decode(clean->str, clean->len);
		g_string_free(clean, TRUE);
	} else if (enc && !strcmp(enc, "quoted-printable")) {
		dec = qp_decode(d, n, FALSE);
	} else {
		dec = g_bytes_ref(b);
	}
	gsize dn;
	const char *dd = g_bytes_get_data(dec, &dn);
	/* a multibyte character cut in half at the end is dropped by the converter's fallback */
	char *text = charset_to_utf8(dd ? dd : "", dn, charset);
	g_bytes_unref(dec);
	if (html) {
		char *t = html_to_text(text, strlen(text));
		g_free(text);
		text = t;
	}
	char *p = make_preview(text, 220);
	g_free(text);
	return p;
}

static void fetch_previews(Worker *w, gint64 folder, GPtrArray *hs)
{
	/* one FETCH per part number: most messages share "1" or "1.1" */
	GHashTable *groups = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_array_unref);
	for (guint i = 0; i < hs->len; i++) {
		ImapHeader *h = hs->pdata[i];
		if (h->preview || !h->text_section)
			continue;
		GArray *a = g_hash_table_lookup(groups, h->text_section);
		if (!a) {
			a = g_array_new(FALSE, FALSE, sizeof(guint32));
			g_hash_table_insert(groups, g_strdup(h->text_section), a);
		}
		g_array_append_val(a, h->uid);
	}
	GHashTableIter it;
	gpointer k, v;
	g_hash_table_iter_init(&it, groups);
	GHashTable *got = g_hash_table_new_full(NULL, NULL, NULL, (GDestroyNotify)g_bytes_unref);
	while (g_hash_table_iter_next(&it, &k, &v) && !stopping(w)) {
		GArray *a = v;
		char *set = uidset_from_array((guint32 *)a->data, a->len);
		GError *e = NULL;
		if (!imap_fetch_partial(w->im, set, k, PREVIEW_BYTES, got, &e)) {
			g_free(set);
			if (is_net(e))
				drop(w);
			g_error_free(e);
			break;
		}
		g_free(set);
	}
	g_hash_table_unref(groups);
	if (g_hash_table_size(got)) {
		sqlite3 *db = store_open();
		store_begin(db);
		for (guint i = 0; i < hs->len; i++) {
			ImapHeader *h = hs->pdata[i];
			GBytes *b = g_hash_table_lookup(got, GUINT_TO_POINTER(h->uid));
			if (!b || h->preview)
				continue;
			h->preview = preview_from(b, h->text_encoding, h->text_charset, h->text_html);
			store_set_preview(db, folder, h->uid, h->preview);
		}
		store_commit(db);
		store_close(db);
	}
	g_hash_table_unref(got);
}

/* ---- Jobs ---- */

static void changed(Worker *w, gint64 folder, GArray *new_ids)
{
	Event *e = ev(w, EV_FOLDER_CHANGED);
	e->folder = folder;
	post(e);
	if (new_ids && new_ids->len) {
		Event *n = ev(w, EV_NEW_MAIL);
		n->folder = folder;
		n->ids = g_array_ref(new_ids);
		post(n);
	}
}

static void do_folders(Worker *w, sqlite3 *db)
{
	GPtrArray *list = g_ptr_array_new();
	GError *e = NULL;
	if (!imap_list(w->im, list, &e)) {
		if (is_net(e))
			drop(w);
		status(w, MAIL_ERR_PROTO, _("Couldn’t list the mailboxes: %s"), e->message);
		g_error_free(e);
		g_ptr_array_free(list, TRUE);
		return;
	}
	/* counts, if LIST didn't bring them: the special folders and the first few others */
	int asked = 0;
	for (guint i = 0; i < list->len && !stopping(w); i++) {
		ImapFolder *f = list->pdata[i];
		if (f->total >= 0 || (f->flags & FOLDER_NOSELECT))
			continue;
		if (!f->role && asked >= 25)
			continue;
		asked++;
		if (!imap_status(w->im, f, &e)) {
			if (is_net(e)) {
				drop(w);
				g_clear_error(&e);
				break;
			}
			g_clear_error(&e);
		}
	}
	store_sync_folders(db, w->a->id, list);
	g_ptr_array_free(list, TRUE);
	post(ev(w, EV_FOLDERS));
	push_sync(w, store_folder_role(db, w->a->id, ROLE_INBOX), FALSE);
	g_mutex_lock(&w->lock);
	gint64 open = w->open_folder;
	g_mutex_unlock(&w->lock);
	push_sync(w, open, FALSE);
}

static GArray *ids_for(sqlite3 *db, gint64 folder, GPtrArray *hs, gboolean unseen_only)
{
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	sqlite3_stmt *s = NULL;
	sqlite3_prepare_v2(db, "SELECT id FROM msgs WHERE folder=? AND uid=?", -1, &s, NULL);
	for (guint i = 0; i < hs->len; i++) {
		ImapHeader *h = hs->pdata[i];
		if (unseen_only && (h->flags & (F_SEEN | F_DELETED)))
			continue;
		sqlite3_reset(s);
		sqlite3_bind_int64(s, 1, folder);
		sqlite3_bind_int64(s, 2, h->uid);
		if (sqlite3_step(s) == SQLITE_ROW) {
			gint64 id = sqlite3_column_int64(s, 0);
			g_array_append_val(ids, id);
		}
	}
	sqlite3_finalize(s);
	return ids;
}

/* Fetch these UIDs' headers (and previews), store them. */
static gboolean fetch_some(Worker *w, sqlite3 *db, gint64 folder, const guint32 *uids, guint n, gboolean previews,
			   GPtrArray **out)
{
	char *set = uidset_from_array(uids, n);
	GPtrArray *hs = g_ptr_array_new_with_free_func((GDestroyNotify)imap_header_free);
	GError *e = NULL;
	/* a server's own previews (PREVIEW) cost nothing: always asked for; the limit is
	 * for fetching the start of each message where there are none */
	gboolean ok = imap_fetch_headers(w->im, set, TRUE, hs, &e);
	g_free(set);
	if (!ok) {
		if (is_net(e))
			drop(w);
		else
			status(w, MAIL_ERR_PROTO, _("Couldn’t read the messages: %s"), e->message);
		g_error_free(e);
		g_ptr_array_free(hs, TRUE);
		return FALSE;
	}
	store_add_headers(db, folder, hs);
	if (previews && w->im)
		fetch_previews(w, folder, hs);
	if (out)
		*out = hs;
	else
		g_ptr_array_free(hs, TRUE);
	return TRUE;
}

static void queue_more(Worker *w, gint64 folder, GArray *missing)
{
	if (!missing->len) {
		g_array_unref(missing);
		return;
	}
	gboolean running = g_hash_table_contains(w->more, &folder);
	gint64 *k = g_new(gint64, 1);
	*k = folder;
	g_hash_table_replace(w->more, k, missing);
	if (running)
		return;   /* its J_MORE carries on with the new list */
	Job *j = g_new0(Job, 1);
	j->kind = J_MORE;
	j->folder = folder;
	push(w, j, FALSE);
}

static void do_more(Worker *w, sqlite3 *db, gint64 folder)
{
	GArray *missing = g_hash_table_lookup(w->more, &folder);
	if (!missing || !missing->len)
		return;
	Folder *f = store_folder(db, folder);
	GError *e = NULL;
	if (!f || !select_folder(w, f, NULL, &e)) {
		if (e && is_net(e))
			drop(w);
		g_clear_error(&e);
		folder_free(f);
		return;
	}
	guint take = MIN(missing->len, BATCH);
	guint from = missing->len - take;
	gboolean previews = (f->total - (int)missing->len) < PREVIEW_UPTO;
	if (fetch_some(w, db, folder, &g_array_index(missing, guint32, from), take, previews, NULL)) {
		g_array_set_size(missing, from);
		store_folder_recount(db, folder);
		changed(w, folder, NULL);
		if (missing->len) {
			Job *j = g_new0(Job, 1);
			j->kind = J_MORE;
			j->folder = folder;
			push(w, j, FALSE);
		} else {
			g_hash_table_remove(w->more, &folder);
		}
	}
	folder_free(f);
}

static void do_sync(Worker *w, sqlite3 *db, gint64 folder, gboolean full)
{
	g_mutex_lock(&w->lock);
	g_hash_table_remove(w->queued, &folder);
	g_mutex_unlock(&w->lock);
	Folder *f = store_folder(db, folder);
	if (!f || (f->flags & FOLDER_NOSELECT) || f->role == ROLE_OUTBOX) {
		folder_free(f);
		return;
	}
	ImapSelected sel = {0};
	GError *e = NULL;
	if (!imap_select(w->im, f->path, FALSE, &sel, &e)) {
		if (is_net(e))
			drop(w);
		else
			status(w, MAIL_ERR_PROTO, _("Couldn’t open %s: %s"), f->name, e->message);
		g_error_free(e);
		folder_free(f);
		return;
	}
	if (f->uidvalidity && sel.uidvalidity != f->uidvalidity) {
		/* the server renumbered the folder: what we have means nothing now */
		store_folder_clear(db, folder);
		f->modseq = 0;
		g_hash_table_remove(w->more, &folder);
	}
	GArray *cached = store_uids(db, folder);
	guint32 max = cached->len ? g_array_index(cached, guint32, cached->len - 1) : 0;
	GArray *new_ids = NULL;
	gboolean is_inbox = f->role == ROLE_INBOX;
	gboolean ok = TRUE;

	gboolean filling = g_hash_table_contains(w->more, &folder);   /* a big folder still coming in */
	if (!cached->len || full || sel.exists < cached->len || imap_had_expunge(w->im) ||
	    (!filling && sel.exists > cached->len && sel.uidnext && sel.uidnext <= max + 1)) {
		/* the full list of UIDs: what's gone, and what we haven't got */
		GArray *all = g_array_new(FALSE, FALSE, sizeof(guint32));
		if (sel.exists && !imap_uid_search(w->im, "ALL", all, &e)) {
			if (is_net(e))
				drop(w);
			g_clear_error(&e);
			ok = FALSE;
		}
		if (ok) {
			GArray *gone = g_array_new(FALSE, FALSE, sizeof(guint32));
			GArray *missing = g_array_new(FALSE, FALSE, sizeof(guint32));
			guint i = 0, j = 0;
			while (i < cached->len || j < all->len) {
				guint32 c = i < cached->len ? g_array_index(cached, guint32, i) : G_MAXUINT32;
				guint32 s = j < all->len ? g_array_index(all, guint32, j) : G_MAXUINT32;
				if (c == s)
					i++, j++;
				else if (c < s)
					g_array_append_val(gone, c), i++;
				else
					g_array_append_val(missing, s), j++;
			}
			if (gone->len)
				store_remove_uids(db, folder, (guint32 *)gone->data, gone->len);
			/* the newest now; the rest in batches behind */
			gboolean first_time = !cached->len;
			guint take = MIN(missing->len, BATCH);
			GPtrArray *hs = NULL;
			if (take && fetch_some(w, db, folder, &g_array_index(missing, guint32, missing->len - take), take, TRUE, &hs)) {
				g_array_set_size(missing, missing->len - take);
				if (is_inbox && w->inbox_ready && !first_time)
					new_ids = ids_for(db, folder, hs, TRUE);
				g_ptr_array_free(hs, TRUE);
			}
			if (w->im)
				queue_more(w, folder, missing);
			else
				g_array_unref(missing);
			g_array_unref(gone);
		}
		g_array_unref(all);
	} else if (sel.exists > cached->len || (sel.uidnext && sel.uidnext > max + 1)) {
		/* only what's new */
		GPtrArray *hs = g_ptr_array_new_with_free_func((GDestroyNotify)imap_header_free);
		char *set = g_strdup_printf("%u:*", max + 1);
		if (imap_fetch_headers(w->im, set, TRUE, hs, &e)) {
			/* "N:*" always returns the last message, even if it's older than N */
			for (guint i = hs->len; i-- > 0;)
				if (((ImapHeader *)hs->pdata[i])->uid <= max)
					g_ptr_array_remove_index(hs, i);
			store_add_headers(db, folder, hs);
			if (w->im)
				fetch_previews(w, folder, hs);
			if (is_inbox && w->inbox_ready)
				new_ids = ids_for(db, folder, hs, TRUE);
		} else {
			if (is_net(e))
				drop(w);
			g_clear_error(&e);
			ok = FALSE;
		}
		g_free(set);
		g_ptr_array_free(hs, TRUE);
	}

	/* flags that changed elsewhere (read on the phone, flagged on the web) */
	guint64 modseq = f->modseq;
	if (ok && w->im && cached->len) {
		GArray *uids = g_array_new(FALSE, FALSE, sizeof(guint32)), *flags = g_array_new(FALSE, FALSE, sizeof(int));
		gboolean cond = imap_has(w->im, "CONDSTORE") && f->modseq && sel.modseq;
		gboolean want = cond ? sel.modseq != (guint64)f->modseq : TRUE;
		char *set = NULL;
		if (want && !cond) {
			/* without CONDSTORE: the newest few thousand, which is where changes happen */
			guint from = cached->len > 3000 ? cached->len - 3000 : 0;
			set = g_strdup_printf("%u:*", g_array_index(cached, guint32, from));
		} else if (want) {
			set = g_strdup("1:*");
		}
		if (set && imap_fetch_flags(w->im, set, cond ? f->modseq : 0, uids, flags, &modseq, &e)) {
			store_begin(db);
			for (guint i = 0; i < uids->len; i++)
				store_set_flags_uid(db, folder, g_array_index(uids, guint32, i), g_array_index(flags, int, i));
			store_commit(db);
		} else if (set) {
			if (is_net(e))
				drop(w);
			g_clear_error(&e);
		}
		g_free(set);
		g_array_unref(uids);
		g_array_unref(flags);
	}
	if (sel.modseq)
		modseq = sel.modseq;
	if (ok)
		store_folder_set_state(db, folder, sel.uidvalidity, sel.uidnext, (gint64)modseq);
	store_folder_recount(db, folder);
	if (is_inbox && ok)
		w->inbox_ready = TRUE;
	changed(w, folder, new_ids);
	if (new_ids)
		g_array_unref(new_ids);
	g_array_unref(cached);
	folder_free(f);
}

static void do_body(Worker *w, sqlite3 *db, gint64 msg)
{
	Msg *m = store_msg(db, msg);
	Folder *f = m ? store_folder(db, m->folder) : NULL;
	Event *x = ev(w, EV_BODY);
	x->msg = msg;
	GError *e = NULL;
	if (!m || !f) {
		x->text = g_strdup(_("The message is no longer here."));
	} else if (select_folder(w, f, NULL, &e)) {
		GBytes *raw = imap_fetch_message(w->im, m->uid, &e);
		if (raw) {
			store_put_body(db, msg, raw);
			x->bytes = raw;
		}
	}
	if (e) {
		if (is_net(e))
			drop(w);
		if (!x->text)
			x->text = g_strdup(e->message);
		g_error_free(e);
	}
	post(x);
	msg_free(m);
	folder_free(f);
}

static char *mailbox_prefix(sqlite3 *db, const char *acct)
{
	/* (some servers keep every mailbox under the Inbox) */
	GPtrArray *all = store_folders(db, acct);
	char *prefix = NULL;
	for (guint i = 0; i < all->len; i++) {
		Folder *f = all->pdata[i];
		if (f->role == ROLE_INBOX || f->role == ROLE_OUTBOX)
			continue;
		if (f->delim && !g_ascii_strncasecmp(f->path, "INBOX", 5) && f->path[5] == f->delim) {
			if (!prefix)
				prefix = g_strdup_printf("INBOX%c", f->delim);
		} else {
			g_clear_pointer(&prefix, g_free);
			break;
		}
	}
	g_ptr_array_free(all, TRUE);
	return prefix;
}

/* The account's mailbox for ROLE, made on the server if it has none (Trash, Drafts, Sent, Junk, Archive). */
static Folder *role_folder(Worker *w, sqlite3 *db, int role, GError **err)
{
	gint64 id = store_folder_role(db, w->a->id, role);
	if (!id) {      /* (perhaps the list just hasn't been read yet, or it was made elsewhere) */
		do_folders(w, db);
		if (!w->im) {
			g_set_error(err, MAIL_ERROR, MAIL_ERR_NET, _("The connection broke."));
			return NULL;
		}
		id = store_folder_role(db, w->a->id, role);
	}
	if (id)
		return store_folder(db, id);
	static const char *const names[] = {[ROLE_DRAFTS] = "Drafts", [ROLE_SENT] = "Sent", [ROLE_JUNK] = "Junk",
					    [ROLE_TRASH] = "Trash", [ROLE_ARCHIVE] = "Archive"};
	if (role < 0 || role >= (int)G_N_ELEMENTS(names) || !names[role]) {
		g_set_error(err, MAIL_ERROR, MAIL_ERR_PROTO, _("This account has no such mailbox."));
		return NULL;
	}
	char *prefix = mailbox_prefix(db, w->a->id);
	char *path = g_strconcat(prefix ? prefix : "", names[role], NULL);
	g_free(prefix);
	gboolean ok = imap_create(w->im, path, err);
	g_free(path);
	if (!ok)
		return NULL;
	do_folders(w, db);
	id = w->im ? store_folder_role(db, w->a->id, role) : 0;
	if (!id && err && !*err)
		g_set_error(err, MAIL_ERROR, w->im ? MAIL_ERR_PROTO : MAIL_ERR_NET, _("The server has no %s mailbox."), names[role]);
	return id ? store_folder(db, id) : NULL;
}

/* The messages of the selected mailbox with this Message-ID. */
static gboolean find_by_msgid(Worker *w, const char *key, GArray *uids, GError **err)
{
	if (!key || key[0] != '<' || strlen(key) < 6)
		return TRUE;                    /* (nothing to look for: never "every message") */
	char *q = imap_quote(key), *crit = g_strdup_printf("HEADER Message-ID %s", q);
	gboolean ok = imap_uid_search(w->im, crit, uids, err);
	g_free(crit);
	g_free(q);
	return ok;
}

static gboolean expunge_array(Worker *w, sqlite3 *db, gint64 folder, GArray *uids, GError **err)
{
	if (!uids->len)
		return TRUE;
	char *set = uidset_from_array((guint32 *)uids->data, uids->len);
	gboolean ok = imap_expunge_uids(w->im, set, err);
	g_free(set);
	if (ok)
		store_remove_uids(db, folder, (guint32 *)uids->data, uids->len);
	return ok;
}

static gboolean op_append(Worker *w, sqlite3 *db, Op *o, GError **err)
{
	Folder *d = role_folder(w, db, o->role, err);
	if (!d)
		return FALSE;
	guint32 uid = 0;
	gboolean ok = TRUE, there = FALSE;
	if (o->state && o->role != ROLE_DRAFTS) {
		/* it was given to the server before, and we never heard: is it there? (A draft goes again whatever:
		 * its text may be newer, and the older are tidied away) */
		Message *m = mime_parse(o->raw);
		GArray *had = g_array_new(FALSE, FALSE, sizeof(guint32));
		ImapSelected sel;
		ok = imap_select(w->im, d->path, FALSE, &sel, err) && find_by_msgid(w, m->msgid, had, err);
		if (ok && had->len) {
			there = TRUE;
			uid = g_array_index(had, guint32, had->len - 1);
		}
		g_array_unref(had);
		mime_free(m);
	} else if (!store_op_handing(db, o->id)) {
		g_set_error(err, MAIL_ERROR, MAIL_ERR_DISK, _("The disk may be full."));
		ok = FALSE;
	}
	if (ok && !there)
		ok = imap_append(w->im, d->path, o->flags, o->raw, &uid, err);
	if (ok) {
		if (uid)
			store_local_arrived(db, o->local, d->id, uid);
		if (o->role == ROLE_DRAFTS && o->key) {
			/* it's there: next, this draft's earlier savings go (written down as well) */
			ok = store_op_tidy(db, o->id, d->id, uid);
		} else {
			ok = store_op_done(db, o->id);
		}
		if (ok)
			o->id = 0;              /* (seen to) */
		else
			g_set_error(err, MAIL_ERROR, MAIL_ERR_DISK, _("The disk may be full."));
		store_folder_recount(db, d->id);
		changed(w, d->id, NULL);
		push_sync(w, d->id, FALSE);
	}
	folder_free(d);
	return ok;
}

static gboolean op_discard(Worker *w, sqlite3 *db, Op *o, GError **err)
{
	gint64 id = store_folder_role(db, w->a->id, ROLE_DRAFTS);
	Folder *d = id ? store_folder(db, id) : NULL;
	if (!d)
		return TRUE;                    /* (no Drafts, so no draft) */
	ImapSelected sel;
	GArray *uids = g_array_new(FALSE, FALSE, sizeof(guint32));
	gboolean ok = imap_select(w->im, d->path, FALSE, &sel, err);
	if (ok && o->folder == d->id && sel.uidvalidity == d->uidvalidity)
		g_array_append_vals(uids, o->uids->data, o->uids->len);
	ok = ok && find_by_msgid(w, o->key, uids, err);
	if (ok && o->add) {     /* (all but the one just saved: flags is its UID, or 0 for the last) */
		g_array_sort(uids, cmp_uid);
		guint32 keep = o->flags ? (guint32)o->flags : uids->len ? g_array_index(uids, guint32, uids->len - 1) : 0;
		for (guint i = uids->len; i-- > 0;)
			if (g_array_index(uids, guint32, i) >= keep)
				g_array_remove_index(uids, i);
	}
	ok = ok && expunge_array(w, db, d->id, uids, err);
	g_array_unref(uids);
	store_folder_recount(db, d->id);
	changed(w, d->id, NULL);
	folder_free(d);
	return ok;
}

/* Undo a move the server has made already: found where they went by their Message-IDs, and moved back. */
static gboolean op_move_back(Worker *w, sqlite3 *db, Op *o, GError **err)
{
	Folder *from = store_folder(db, o->folder), *to = store_folder(db, o->dest);
	gboolean ok = TRUE;
	if (from && to) {
		ImapSelected sel;
		GArray *uids = g_array_new(FALSE, FALSE, sizeof(guint32));
		ok = imap_select(w->im, from->path, FALSE, &sel, err);
		gchar **keys = g_strsplit(o->key ? o->key : "", "\n", -1);
		for (int i = 0; ok && keys[i]; i++)
			ok = find_by_msgid(w, keys[i], uids, err);
		g_strfreev(keys);
		if (ok && uids->len) {
			g_array_sort(uids, cmp_uid);
			char *set = uidset_from_array((guint32 *)uids->data, uids->len);
			ok = imap_move(w->im, set, to->path, err);
			g_free(set);
			if (ok)
				store_remove_uids(db, from->id, (guint32 *)uids->data, uids->len);
			store_folder_recount(db, from->id);
			changed(w, from->id, NULL);
			push_sync(w, to->id, FALSE);
		}
		g_array_unref(uids);
	}
	folder_free(from);
	folder_free(to);
	return ok;
}

static gboolean op_change(Worker *w, sqlite3 *db, Op *o, GError **err)
{
	Folder *f = store_folder(db, o->folder);
	if (!f || !o->uids->len) {
		folder_free(f);
		return TRUE;
	}
	ImapSelected sel;
	gboolean ok = imap_select(w->im, f->path, FALSE, &sel, err);
	if (ok && f->uidvalidity && sel.uidvalidity != f->uidvalidity) {
		/* the server has renumbered the mailbox since: these numbers are other messages now */
		push_sync(w, f->id, TRUE);
		folder_free(f);
		return TRUE;
	}
	if (ok) {
		char *set = uidset_from_array((guint32 *)o->uids->data, o->uids->len);
		if (o->kind == OP_FLAGS) {
			ok = imap_store(w->im, set, o->add, o->flags, err);
			if (ok) {       /* (what the server said while this waited may have been written over it) */
				store_begin(db);
				for (guint i = 0; i < o->uids->len; i++)
					store_mark_uid(db, f->id, g_array_index(o->uids, guint32, i), o->add, o->flags);
				store_commit(db);
			}
		} else {
			Folder *d = o->kind == OP_MOVE ? (o->dest ? store_folder(db, o->dest) : role_folder(w, db, o->role, err))
				  : o->add || f->role == ROLE_TRASH ? NULL : role_folder(w, db, ROLE_TRASH, err);
			if (d) {
				/* (making a Trash may have left the mailbox) */
				ok = select_folder(w, f, NULL, err) && imap_move(w->im, set, d->path, err);
			} else if (o->kind == OP_DELETE && (o->add || f->role == ROLE_TRASH)) {
				ok = imap_expunge_uids(w->im, set, err);
			} else {
				/* (nowhere to put them: never deleted for good instead) */
				ok = FALSE;
				if (err && !*err)
					g_set_error(err, MAIL_ERROR, MAIL_ERR_PROTO, _("The mailbox to move them to is gone."));
			}
			if (ok) {
				store_remove_uids(db, f->id, (guint32 *)o->uids->data, o->uids->len);
				if (d)
					push_sync(w, d->id, FALSE);
			}
			folder_free(d);
		}
		g_free(set);
	}
	if (ok) {
		store_folder_recount(db, f->id);
		changed(w, f->id, NULL);
	}
	folder_free(f);
	return ok;
}

/* The next thing waiting to be done on the server. FALSE: nothing is, or the connection went. */
static gboolean do_op(Worker *w, sqlite3 *db)
{
	Op *o = w->im ? store_op_next(db, w->a->id, FALSE, 0) : NULL;
	if (!o)
		return FALSE;
	if (!store_op_busy(db, o->id, TRUE) && w->my_op != o->id) {
		/* being taken back just now (Undo), which is over in a moment; or it can't be written, and then
		 * it's left till later rather than done and forgotten */
		op_free(o);
		g_usleep(20000);
		return ++w->not_mine < 25;
	}
	w->not_mine = 0;
	w->my_op = o->id;
	GError *e = NULL;
	gboolean ok = TRUE, more = TRUE;
	switch (o->kind) {
	case OP_FLAGS: case OP_MOVE: case OP_DELETE: ok = op_change(w, db, o, &e); break;
	case OP_APPEND: ok = op_append(w, db, o, &e); break;
	case OP_DISCARD: ok = op_discard(w, db, o, &e); break;
	case OP_MOVE_BACK: ok = op_move_back(w, db, o, &e); break;
	case OP_SEND: break;
	}
	if (ok && o->id && !store_op_done(db, o->id)) {
		g_set_error(&e, MAIL_ERROR, MAIL_ERR_DISK, _("The disk may be full."));
		ok = FALSE;
	}
	if (ok) {
		w->my_op = 0;
	} else if (e && e->code == MAIL_ERR_DISK) {
		/* (perhaps done, but it can't be written down: once more when it can be. What's done twice does no
		 * harm, and a copy is looked for first: op_append) */
		more = FALSE;
		status(w, MAIL_ERR_DISK, _("Mail can’t save what it has done. %s"), e->message);
	} else if (!e || is_net(e) || e->code == MAIL_ERR_CANCELLED) {
		store_op_busy(db, o->id, FALSE);
		drop(w);                        /* it waits, and goes first when we're connected again */
		w->backoff = 5;
		w->retry_at = g_get_monotonic_time() + w->backoff * G_USEC_PER_SEC;
		more = FALSE;
		/* (one that breaks the connection every time mustn't stop everything after it) */
		w->bad_times = w->bad_op == o->id ? w->bad_times + 1 : 1;
		w->bad_op = o->id;
		if (w->bad_times >= 5) {
			store_op_error(db, o->id, e ? e->message : _("The connection broke."));
			w->bad_times = 0;
		}
	} else {
		const char *say = e->message;
		if (o->kind == OP_APPEND) {
			/* (still here, in its mailbox, and tried again the next time Mail starts or gets mail) */
			store_op_error(db, o->id, say);
			status(w, MAIL_ERR_PROTO, o->role == ROLE_DRAFTS ? _("%s wouldn’t keep the draft: %s") : _("%s wouldn’t keep the sent message: %s"),
			       w->a->imap_host, say);
		} else {
			store_op_undo(db, o->id, o->folder, o->kind == OP_MOVE || o->kind == OP_DELETE ? o->uids : NULL);
			status(w, MAIL_ERR_PROTO, _("%s couldn’t change the messages: %s"), w->a->imap_host, say);
			push_sync(w, o->folder, TRUE);
			changed(w, o->folder, NULL);
		}
	}
	g_clear_error(&e);
	op_free(o);
	return more;
}

static void do_search(Worker *w, sqlite3 *db, Job *j)
{
	Folder *f = store_folder(db, j->folder);
	Event *x = ev(w, EV_SEARCH);
	x->folder = j->folder;
	x->code = (int)j->serial;
	x->ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	GError *e = NULL;
	if (f && f->role != ROLE_OUTBOX && select_folder(w, f, NULL, &e)) {
		GArray *uids = g_array_new(FALSE, FALSE, sizeof(guint32));
		char *crit;
		if (str_has_8bit(j->text, -1)) {
			crit = g_strdup_printf("TEXT %s", j->text);
		} else {
			char *q = imap_quote(j->text);
			crit = g_strdup_printf("TEXT %s", q);
			g_free(q);
		}
		if (imap_uid_search(w->im, crit, uids, &e)) {
			sqlite3_stmt *s = NULL;
			sqlite3_prepare_v2(db, "SELECT id FROM msgs WHERE folder=? AND uid=?", -1, &s, NULL);
			for (guint i = 0; i < uids->len && x->ids->len < 20000; i++) {
				sqlite3_reset(s);
				sqlite3_bind_int64(s, 1, j->folder);
				sqlite3_bind_int64(s, 2, g_array_index(uids, guint32, i));
				if (sqlite3_step(s) == SQLITE_ROW) {
					gint64 id = sqlite3_column_int64(s, 0);
					g_array_append_val(x->ids, id);
				}
			}
			sqlite3_finalize(s);
		}
		g_free(crit);
		g_array_unref(uids);
	}
	if (e) {
		if (is_net(e))
			drop(w);
		g_error_free(e);
	}
	post(x);
	folder_free(f);
}

/* The mailboxes never opened yet, one at a time while there's nothing else to do: Drafts and Sent first, so
 * they can be read and searched without the network. Not Junk, the Trash or all of a Gmail, nor huge ones:
 * those come in when they're opened. */
static void fill_next(Worker *w, sqlite3 *db)
{
	if (!w->im || !w->inbox_ready || w->blocked || g_hash_table_size(w->more) || g_async_queue_length(w->q) > 0)
		return;
	sqlite3_stmt *s = NULL;
	gint64 id = 0;
	sqlite3_prepare_v2(db, "SELECT id FROM folders WHERE account=? AND id>? AND COALESCE(uidvalidity,0)=0 AND (flags & 1)=0"
			       " AND role IN (0,2,3,6) AND total BETWEEN 1 AND 20000 ORDER BY id LIMIT 1", -1, &s, NULL);
	static const char *const special = "SELECT id FROM folders WHERE account=? AND id!=? AND COALESCE(uidvalidity,0)=0"
					   " AND role IN (2,3) AND total>0 ORDER BY role LIMIT 1";
	if (!w->filled_special) {
		sqlite3_finalize(s);
		sqlite3_prepare_v2(db, special, -1, &s, NULL);
	}
	sqlite3_bind_text(s, 1, w->a->id, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 2, w->filled);
	if (sqlite3_step(s) == SQLITE_ROW)
		id = sqlite3_column_int64(s, 0);
	sqlite3_finalize(s);
	if (id) {
		w->filled = id;
		push_sync(w, id, FALSE);
	} else if (!w->filled_special) {
		w->filled_special = TRUE;
		w->filled = 0;
		push(w, ops_job(), FALSE);      /* (round again, for the others) */
	}
}

/* Someone wants to read a message: (it was put at the front of the queue). */
static gboolean body_waiting(Worker *w)
{
	gboolean yes = g_atomic_int_get(&w->bodies) > 0;
	if (yes)
		push(w, ops_job(), FALSE);      /* (the rest of what's waiting, after it) */
	return yes;
}

/* ---- Mailboxes made, renamed and deleted ---- */

static gboolean say(GError **err, const char *text)
{
	g_set_error_literal(err, MAIL_ERROR, MAIL_ERR_PROTO, text);
	return FALSE;
}

static gboolean has_inside(sqlite3 *db, Folder *f)
{
	GPtrArray *all = store_folders(db, f->account);
	gboolean yes = FALSE;
	gsize n = strlen(f->path);
	for (guint i = 0; i < all->len && !yes && f->delim; i++) {
		const char *p = ((Folder *)all->pdata[i])->path;
		yes = !strncmp(p, f->path, n) && p[n] == f->delim;
	}
	g_ptr_array_free(all, TRUE);
	return yes;
}

/* Everything in the mailbox F into the Trash; TRUE once the server says that it's empty. (By number, never "all of them":
 * one that arrives meanwhile would go without having been moved.) */
static gboolean empty_into_trash(Worker *w, sqlite3 *db, Folder *f, GError **err)
{
	Folder *trash = NULL;
	gboolean empty = FALSE, ok = TRUE;
	for (int i = 0; i < 4 && ok && !empty; i++) {
		ImapSelected sel;
		ok = imap_select(w->im, f->path, FALSE, &sel, err);
		if (!ok || !sel.exists) {
			empty = ok;
			break;
		}
		if (!trash) {
			trash = role_folder(w, db, ROLE_TRASH, err);
			/* (which may have looked at other mailboxes) */
			ok = trash && imap_select(w->im, f->path, FALSE, &sel, err);
		}
		GArray *uids = g_array_new(FALSE, FALSE, sizeof(guint32));
		ok = ok && imap_uid_search(w->im, "ALL", uids, err);
		if (ok && uids->len) {
			char *set = uidset_from_array((guint32 *)uids->data, uids->len);
			ok = imap_move(w->im, set, trash->path, err);
			g_free(set);
		}
		g_array_unref(uids);
	}
	if (trash)
		push_sync(w, trash->id, FALSE);
	folder_free(trash);
	if (ok && !empty)
		return say(err, "Messages keep arriving in it. Those it had are in the Trash.");
	return ok;
}

static gboolean mailbox_do(Worker *w, sqlite3 *db, Job *j, gint64 *made, GError **err)
{
	Folder *f = j->folder ? store_folder(db, j->folder) : NULL;
	char *name = j->text ? mutf7_encode(j->text) : NULL, *path = NULL;
	gboolean ok = FALSE;
	if (j->folder && !f) {
		say(err, "The mailbox is no longer there.");
	} else if (j->serial == MB_NEW) {
		char *prefix = f ? g_strdup_printf("%s%c", f->path, f->delim ? f->delim : '/') : mailbox_prefix(db, w->a->id);
		path = g_strconcat(prefix ? prefix : "", name, NULL);
		g_free(prefix);
		ok = imap_create(w->im, path, err);
	} else if (f->role || j->folder == store_folder_role(db, w->a->id, ROLE_INBOX)) {
		say(err, "Mail needs that mailbox.");
	} else if (j->serial == MB_DELETE && has_inside(db, f)) {
		say(err, "There are mailboxes inside it. Delete or move those first.");
	} else if (j->serial == MB_DELETE && store_folder_unsent(db, f->id)) {
		say(err, "A change to it hasn’t reached the server yet. Try again in a moment.");
	} else {
		/* (not while it's the one that's open there: some servers mind) */
		ImapSelected sel;
		ok = j->serial == MB_RENAME || (f->flags & FOLDER_NOSELECT) || imap_has(w->im, "X-GM-EXT-1") || empty_into_trash(w, db, f, err);
		ok = ok && imap_select(w->im, "INBOX", TRUE, &sel, err);
		if (ok && j->serial == MB_RENAME) {
			const char *last = f->delim ? strrchr(f->path, f->delim) : NULL;
			char *in = last ? g_strndup(f->path, last - f->path + 1) : g_strdup("");
			path = g_strconcat(in, name, NULL);
			g_free(in);
			ok = imap_rename(w->im, f->path, path, err);
			if (ok) {
				store_begin(db);
				store_folder_renamed(db, f, path);
				store_commit(db);
			}
		} else if (ok) {
			ok = imap_delete_folder(w->im, f->path, err);
			if (ok) {
				store_begin(db);
				store_folder_deleted(db, f->id);
				store_commit(db);
			}
		}
	}
	if (ok && w->im) {
		do_folders(w, db);
		Folder *n = path ? store_folder_by_path(db, w->a->id, path) : NULL;
		if (n)
			*made = n->id;
		folder_free(n);
	}
	g_free(path);
	g_free(name);
	folder_free(f);
	return ok;
}

static void do_mailbox(Worker *w, sqlite3 *db, Job *j)
{
	GError *e = NULL;
	gint64 made = j->folder;
	gboolean ok = w->im && mailbox_do(w, db, j, &made, &e);
	Event *x = ev(w, EV_MAILBOX);
	x->code = (int)j->serial;
	x->folder = made;
	if (!ok)
		x->text = g_strdup(e ? e->message : w->blocked ? _("Mail can’t connect to this account until its problem is fixed.")
							       : _("Mail can’t reach the server just now. Nothing was changed."));
	if (is_net(e))
		drop(w);
	g_clear_error(&e);
	post(x);
}

/* The store, as soon as it can be had. What store_open gives instead is empty, and going by that everything would be fetched
 * again, and kept nowhere. NULL: W is to end. */
static sqlite3 *open_store(Worker *w)
{
	char *said = NULL;
	while (!stopping(w)) {
		sqlite3 *db = store_open();
		if (store_on_disk(db)) {
			g_free(said);
			return db;
		}
		store_close(db);
		char *say = store_away();
		if (g_strcmp0(say, said))
			status(w, MAIL_ERR_DISK, "%s", say);
		g_free(said);
		said = say;
		const gint64 until = g_get_monotonic_time() + (gint64)store_again() * G_USEC_PER_SEC;
		g_mutex_lock(&w->lock);
		while (!stopping(w) && g_cond_wait_until(&w->wake, &w->lock, until))
			;
		g_mutex_unlock(&w->lock);
	}
	g_free(said);
	return NULL;
}

static gpointer worker_main(gpointer p)
{
	Worker *w = p;
	sqlite3 *db = open_store(w);
	if (!db)
		return NULL;
	Job *first = g_new0(Job, 1);
	first->kind = J_FOLDERS;
	push(w, first, TRUE);
	while (!stopping(w)) {
		fill_next(w, db);
		gint64 wait = w->backoff && !w->im ? MAX(w->retry_at - g_get_monotonic_time(), 0) + 100000 : 120 * G_USEC_PER_SEC;
		Job *j = g_async_queue_timeout_pop(w->q, wait);
		if (stopping(w)) {
			job_free(j);
			break;
		}
		if (!j) {
			/* nothing to do for a while: look at the open folder (and the Inbox, without IDLE) */
			if (w->blocked)
				continue;
			g_mutex_lock(&w->lock);
			gint64 open = w->open_folder;
			g_mutex_unlock(&w->lock);
			if (!w->idle_works)
				push_sync(w, store_folder_role(db, w->a->id, ROLE_INBOX), FALSE);
			if (open)
				push_sync(w, open, FALSE);
			if (!w->im) {
				Job *f = g_new0(Job, 1);
				f->kind = J_FOLDERS;
				push(w, f, TRUE);
			}
			continue;
		}
		if (j->kind == J_BODY)
			g_atomic_int_add(&w->bodies, -1);
		if (j->kind == J_STOP) {
			job_free(j);
			break;
		}
		if (j->kind == J_RECONNECT) {
			/* (the network changed: the connection it was made on may be dead without saying so) */
			drop(w);
			j->kind = J_FOLDERS;
		}
		if (!ensure(w)) {
			if (j->kind == J_BODY) {
				Event *x = ev(w, EV_BODY);
				x->msg = j->msg;
				x->text = g_strdup(w->blocked ? _("Mail can’t connect to this account until its problem is fixed.")
							      : _("Mail can’t reach the server just now."));
				post(x);
				job_free(j);
			} else {
				if (j->kind == J_MAILBOX)
					do_mailbox(w, db, j);   /* (says so) */
				if (j->kind == J_SYNC) {
					g_mutex_lock(&w->lock);
					g_hash_table_remove(w->queued, &j->folder);
					g_mutex_unlock(&w->lock);
				}
				job_free(j);
			}
			/* (the next try is after a while: what's waiting to be done stays written down) */
			continue;
		}
		w->troubled = FALSE;
		/* what was changed here goes first, so what the server then says is what it is now
		 * (a message someone is waiting to read comes before all) */
		if (j->kind != J_BODY)
			while (!stopping(w) && do_op(w, db))
				if (body_waiting(w))
					break;
		if (!w->im) {
			if (j->kind == J_MAILBOX)
				do_mailbox(w, db, j);
			if (j->kind == J_SYNC) {
				g_mutex_lock(&w->lock);
				g_hash_table_remove(w->queued, &j->folder);
				g_mutex_unlock(&w->lock);
			}
			job_free(j);
			push(w, g_new0(Job, 1), FALSE);    /* (J_FOLDERS: connected again, and everything looked at) */
			continue;
		}
		switch (j->kind) {
		case J_FOLDERS: do_folders(w, db); break;
		case J_SYNC: do_sync(w, db, j->folder, j->full); break;
		case J_MORE: do_more(w, db, j->folder); break;
		case J_BODY: do_body(w, db, j->msg); break;
		case J_OPS: break;
		case J_SEARCH: do_search(w, db, j); break;
		case J_MAILBOX: do_mailbox(w, db, j); break;
		case J_RECONNECT: case J_STOP: break;
		}
		job_free(j);
		if (w->im && !w->troubled)
			status(w, ALL_WELL, NULL);
	}
	drop(w);
	store_close(db);
	return NULL;
}

/* ---- The idler ---- */

static gpointer idler_main(gpointer p)
{
	Worker *w = p;
	int backoff = 0, nudge = 0;
	while (!stopping(w)) {
		if (w->blocked || backoff) {
			for (int i = 0; i < MAX(backoff, 2) * 4 && !stopping(w) && g_atomic_int_get(&w->nudge) == nudge; i++)
				g_usleep(250000);
			if (w->blocked)
				continue;
		}
		nudge = g_atomic_int_get(&w->nudge);
		GError *e = NULL;
		Imap *im = open_imap(w, &e);
		if (!im) {
			g_error_free(e);
			backoff = backoff ? MIN(backoff * 2, 300) : 10;
			continue;
		}
		g_mutex_lock(&w->lock);
		w->idle_im = im;
		g_mutex_unlock(&w->lock);
		backoff = 0;
		if (!imap_has(im, "IDLE")) {
			/* no IDLE: the worker looks every few minutes instead */
			w->idle_works = FALSE;
			g_mutex_lock(&w->lock);
			w->idle_im = NULL;
			g_mutex_unlock(&w->lock);
			imap_close(im);
			int every = setting_int("check-minutes", 5);
			for (int i = 0; i < MAX(every, 1) * 120 && !stopping(w); i++)
				g_usleep(500000);
			continue;
		}
		w->idle_works = TRUE;
		ImapSelected sel;
		gboolean ok = imap_select(im, "INBOX", TRUE, &sel, &e);
		while (ok && !stopping(w)) {
			gboolean ch = FALSE;
			/* RFC 2177: renew well within 29 minutes, which NAT boxes also like */
			ok = imap_idle(im, 24 * 60, &ch, &e);
			if (ok && ch) {
				sqlite3 *db = store_open();
				push_sync(w, store_folder_role(db, w->a->id, ROLE_INBOX), FALSE);
				store_close(db);
			}
		}
		g_clear_error(&e);
		g_mutex_lock(&w->lock);
		w->idle_im = NULL;
		g_mutex_unlock(&w->lock);
		imap_close(im);
		if (!stopping(w))
			backoff = g_atomic_int_get(&w->nudge) == nudge ? 5 : 1;
	}
	return NULL;
}

/* ---- POP3 ---- */

/* It's worth looking at the server again now. */
static void nudge(Worker *w)
{
	g_mutex_lock(&w->lock);
	g_atomic_int_inc(&w->nudge);
	g_cond_broadcast(&w->wake);
	g_mutex_unlock(&w->lock);
}

static gboolean goes_on(gpointer u) { return !stopping(u); }

/* (nobody has typed any further) */
static gboolean search_wanted(gpointer u)
{
	Worker *w = u;
	return !stopping(w) && g_atomic_int_get(&w->searches) <= 1;
}

/* The next thing waiting to be done, done here. FALSE: nothing is, or it can't be done just now. */
static gboolean here_op(Worker *w, sqlite3 *db, PopBox *b)
{
	Op *o = store_op_next(db, w->a->id, FALSE, 0);
	if (!o)
		return FALSE;
	if (!store_op_busy(db, o->id, TRUE) && w->my_op != o->id) {     /* (as do_op) */
		op_free(o);
		g_usleep(20000);
		return ++w->not_mine < 25;
	}
	w->not_mine = 0;
	w->my_op = o->id;
	GError *e = NULL;
	GArray *folders = g_array_new(FALSE, FALSE, sizeof(gint64));
	gboolean ok = popbox_op(b, o, folders, &e), more = TRUE;
	if (!ok && (e->code == MAIL_ERR_DISK || e->code == MAIL_ERR_BUSY)) {
		more = FALSE;           /* (it stays written down, and is tried again) */
		status(w, e->code, "%s", e->message);
	} else {
		w->my_op = 0;
		if (!ok) {
			more = store_op_undo(db, o->id, o->folder, o->kind == OP_MOVE || o->kind == OP_DELETE ? o->uids : NULL);
			status(w, MAIL_ERR_PROTO, _("Mail couldn’t change the messages: %s"), e->message);
		}
		for (guint i = 0; i < folders->len; i++)
			changed(w, g_array_index(folders, gint64, i), NULL);
	}
	g_clear_error(&e);
	g_array_unref(folders);
	op_free(o);
	return more;
}

static void here_mailbox(Worker *w, sqlite3 *db, PopBox *b, Job *j)
{
	GError *e = NULL;
	GArray *folders = g_array_new(FALSE, FALSE, sizeof(gint64));
	Event *x = ev(w, EV_MAILBOX);
	x->folder = j->folder;
	x->code = (int)j->serial;
	(void)db;
	if (popbox_mailbox(b, j->serial, j->folder, j->text, &x->folder, folders, &e)) {
		post(ev(w, EV_FOLDERS));
		for (guint i = 0; i < folders->len; i++)
			changed(w, g_array_index(folders, gint64, i), NULL);
	} else {
		x->text = g_strdup(e->message);
	}
	g_clear_error(&e);
	g_array_unref(folders);
	post(x);
}

/* What Mail has put aside, said once. */
static void tell_aside(Worker *w, PopBox *b)
{
	int day = 0;
	char *t = popbox_told(b, &day);
	if (!t)
		return;
	Event *e = ev(w, EV_NOTE);
	e->text = t;
	e->code = day;
	post(e);
}

/* The files and the store are held against each other. FALSE: they couldn't all be read, and that's said. */
static gboolean here_prepare(Worker *w, PopBox *b)
{
	GError *e = NULL;
	gboolean ok = popbox_prepare(b, goes_on, w, &e);
	if (!ok && !g_atomic_int_get(&w->cant_read))
		status(w, e->code, "%s", e->message);
	g_atomic_int_set(&w->cant_read, !ok);
	g_clear_error(&e);
	tell_aside(w, b);
	return ok;
}

/* The worker of a POP3 account. */
static gpointer here_main(gpointer p)
{
	Worker *w = p;
	sqlite3 *db = open_store(w);
	if (!db)
		return NULL;
	PopBox *b = popbox_open(w->a, db);
	gboolean ours = FALSE, told = FALSE, good = TRUE;
	gint64 look_at = 0;                     /* (not good: when it's tried again, and how many seconds after the last time) */
	int wait = 60;
	gboolean words = TRUE;                  /* (some messages' words aren't in yet: a few at a time, with pauses) */
	while (!stopping(w)) {
		if (!good && g_get_monotonic_time() >= look_at) {
			good = here_prepare(w, b);
			words = TRUE;           /* (they weren't looked at while it was stuck) */
			wait = MIN(wait * 2, 3600);
			look_at = g_get_monotonic_time() + (gint64)wait * G_USEC_PER_SEC;
			post(ev(w, EV_FOLDERS));
		}
		if (!ours) {
			GError *e = NULL;
			ours = popbox_ours(b, &e);
			if (ours) {
				/* what was left to do first: then the files and the store are held against each other */
				while (!stopping(w) && here_op(w, db, b))
					;
				good = here_prepare(w, b);
				look_at = g_get_monotonic_time() + (gint64)wait * G_USEC_PER_SEC;
				g_mutex_lock(&w->lock);
				w->ready = TRUE;
				g_cond_broadcast(&w->wake);
				g_mutex_unlock(&w->lock);
			} else if (!told) {
				/* (another Mail has it: its messages can be read, and what's done to them waits) */
				status(w, e->code, "%s", e->message);
			}
			if (ours || !told)
				post(ev(w, EV_FOLDERS));
			told = TRUE;
			g_clear_error(&e);
		}
		Job *j = g_async_queue_timeout_pop(w->q, !ours ? 3 * G_USEC_PER_SEC : words ? 30000 : good ? 120 * G_USEC_PER_SEC : 10 * G_USEC_PER_SEC);
		if (!j && ours && words) {
			words = popbox_words(b, 3);
			continue;
		}
		if (stopping(w) || (j && j->kind == J_STOP)) {
			job_free(j);
			break;
		}
		while (ours && !stopping(w) && here_op(w, db, b))
			;
		if (j && j->kind == J_BODY) {
			g_atomic_int_add(&w->bodies, -1);
			Event *x = ev(w, EV_BODY);
			x->msg = j->msg;
			x->bytes = store_body(db, j->msg);
			Msg *m = x->bytes ? NULL : store_msg(db, j->msg);
			if (m && popbox_unreadable(b, m->id)) {
				x->text = g_strdup(_("The message can’t be read from this computer’s disk. Mail is fetching it from the mail server again."));
				nudge(w);
			} else if (m) {
				x->text = g_strdup(_("The message can’t be read from this computer’s disk, and it isn’t on the mail server any more."));
			} else if (!x->bytes) {
				x->text = g_strdup(_("The message is no longer here."));
			}
			msg_free(m);
			post(x);
		} else if (j && j->kind == J_SEARCH) {
			Event *x = ev(w, EV_SEARCH);
			x->folder = j->folder;
			x->code = (int)j->serial;
			x->ids = g_array_new(FALSE, FALSE, sizeof(gint64));
			popbox_search(b, j->folder, j->text, x->ids, search_wanted, w);
			g_atomic_int_add(&w->searches, -1);
			post(x);
		} else if (j && j->kind == J_MAILBOX) {
			here_mailbox(w, db, b, j);
		}
		job_free(j);
	}
	popbox_close(b);
	store_close(db);
	return NULL;
}

static void visit_using(Pop *p, gpointer u)
{
	Worker *w = u;
	g_mutex_lock(&w->lock);
	w->pop = p;
	if (stopping(w))
		pop_wake(p);
	g_mutex_unlock(&w->lock);
}

static void visit_online(const char *tls, gpointer u)
{
	Event *x = ev(u, EV_ONLINE);
	x->text = g_strdup(tls);
	post(x);
}

static void visit_arrived(gint64 folder, GArray *ids, gpointer u)
{
	Worker *w = u;
	changed(w, folder, w->inbox_ready ? ids : NULL);
}

/* How a visit that failed is told, and whether there's any point in another before somebody has seen to it. */
static void visit_failed(Worker *w, GError *e, int times, gboolean asked)
{
	switch (e->domain == MAIL_ERROR ? e->code : MAIL_ERR_NET) {
	case MAIL_ERR_CERT: {
		Event *x = ev(w, EV_CERT);
		x->cert = conn_take_cert_problem();
		x->text = g_strdup(e->message);
		post(x);
		w->blocked = TRUE;
		break;
	}
	case MAIL_ERR_AUTH: case MAIL_ERR_NO_PASSWORD: case MAIL_ERR_SIGNIN:
		status(w, e->code, "%s", e->message);
		w->blocked = TRUE;
		break;
	case MAIL_ERR_CANCELLED:
		break;
	case MAIL_ERR_BUSY:             /* (the phone is fetching mail just now, say: only if it lasts) */
		if (times < 3 && !asked)
			break;
		/* fall through */
	default:
		status(w, e->code, "%s", e->message);
	}
}

/* The visitor of a POP3 account: a look every few minutes, and no connection in between. */
static gpointer visitor_main(gpointer p)
{
	Worker *w = p;
	g_mutex_lock(&w->lock);
	while (!w->ready && !stopping(w))
		g_cond_wait(&w->wake, &w->lock);
	g_mutex_unlock(&w->lock);
	sqlite3 *db = open_store(w);
	if (!db)
		return NULL;
	PopBox *b = popbox_open(w->a, db);
	PopMemory m = {0};
	PopWatch watch = {goes_on, visit_using, visit_online, visit_arrived, w};
	int failed = 0, seen = g_atomic_int_get(&w->nudge);
	gboolean asked = FALSE;
	while (!stopping(w)) {
		GError *e = NULL;
		char *note = NULL;
		gboolean unreachable = FALSE, busy = FALSE;
		if (!w->blocked) {
			status(w, ALL_WELL, _("Connecting to %s…"), w->a->imap_host);
			if (popbox_check(b, &m, &watch, &note, &e)) {
				w->inbox_ready = TRUE;
				failed = 0;
				if (note)
					status(w, MAIL_ERR_PROTO, "%s", note);
				else if (g_atomic_int_get(&w->cant_read))
					status(w, MAIL_ERR_DISK, "%s", _("Mail couldn’t read what it keeps on this computer. It will try again."));
				tell_aside(w, b);
			} else {
				unreachable = is_net(e) || e->code == MAIL_ERR_CANCELLED;
				busy = e->code == MAIL_ERR_BUSY;
				failed++;
				visit_failed(w, e, failed, asked);
			}
			g_clear_error(&e);
			g_free(note);
		}
		/* (not reached: soon again, then less and less often. Somebody else is in the mailbox: in a minute, a few times) */
		gint64 wait = unreachable ? MIN(10 << MIN(failed - 1, 5), 300) : MAX(MAX(setting_int("check-minutes", 5), 1) * 60, m.delay);
		if (busy && failed < 4)
			wait = MAX(60, m.delay);
		gint64 until = g_get_monotonic_time() + wait * G_USEC_PER_SEC;
		g_mutex_lock(&w->lock);
		while (!stopping(w) && seen == g_atomic_int_get(&w->nudge) &&
		       (w->blocked ? (g_cond_wait(&w->wake, &w->lock), TRUE) : g_cond_wait_until(&w->wake, &w->lock, until)))
			;
		asked = seen != g_atomic_int_get(&w->nudge);
		seen = g_atomic_int_get(&w->nudge);
		g_mutex_unlock(&w->lock);
	}
	popbox_memory_clear(&m);
	popbox_close(b);
	store_close(db);
	return NULL;
}

/* ---- The window's side ---- */

void sync_start(Account *a)
{
	if (a->worker || !a->enabled)
		return;
	Worker *w = g_new0(Worker, 1);
	w->a = account_copy(a);
	w->q = g_async_queue_new_full((GDestroyNotify)job_free);
	g_mutex_init(&w->lock);
	g_cond_init(&w->wake);
	w->queued = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	w->more = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, (GDestroyNotify)g_array_unref);
	a->worker = w;
	w->thread = g_thread_new("mail-worker", w->a->pop ? here_main : worker_main, w);
	w->idler = g_thread_new(w->a->pop ? "mail-visit" : "mail-idle", w->a->pop ? visitor_main : idler_main, w);
}

static gpointer reap(gpointer p)
{
	Worker *w = p;
	g_thread_join(w->thread);
	g_thread_join(w->idler);
	g_async_queue_unref(w->q);
	g_hash_table_unref(w->queued);
	g_hash_table_unref(w->more);
	g_mutex_clear(&w->lock);
	g_cond_clear(&w->wake);
	account_free(w->a);
	g_free(w);
	return NULL;
}

void sync_stop(Account *a)
{
	Worker *w = a->worker;
	if (!w)
		return;
	a->worker = NULL;
	g_atomic_int_set(&w->stop, 1);
	g_mutex_lock(&w->lock);
	imap_wake(w->im);
	imap_wake(w->idle_im);
	pop_wake(w->pop);
	g_cond_broadcast(&w->wake);
	g_mutex_unlock(&w->lock);
	Job *j = g_new0(Job, 1);
	j->kind = J_STOP;
	g_async_queue_push_front(w->q, j);
	/* the threads finish on their own; someone waits for them, not the window */
	g_thread_unref(g_thread_new("mail-reap", reap, w));
}

void sync_restart(Account *a)
{
	sync_stop(a);
	sync_start(a);
}

static Worker *W(Account *a)
{
	return a ? a->worker : NULL;
}

void sync_get_mail(Account *a)
{
	Worker *w = W(a);
	if (!w)
		return;
	w->blocked = FALSE;
	nudge(w);
	Job *j = g_new0(Job, 1);
	j->kind = J_FOLDERS;
	push(w, j, FALSE);
	g_mutex_lock(&w->lock);
	gint64 open = w->open_folder;
	g_mutex_unlock(&w->lock);
	push_sync(w, open, FALSE);
}

void sync_open_folder(Account *a, gint64 folder)
{
	Worker *w = W(a);
	if (!w)
		return;
	g_mutex_lock(&w->lock);
	w->open_folder = folder;
	g_mutex_unlock(&w->lock);
	push_sync(w, folder, FALSE);
}

void sync_fetch_body(Account *a, gint64 msg)
{
	Worker *w = W(a);
	if (!w) {
		Event *e = g_new0(Event, 1);
		e->kind = EV_BODY;
		e->acct = g_strdup(a ? a->id : "");
		e->msg = msg;
		e->text = g_strdup(_("This account is turned off."));
		post(e);
		return;
	}
	Job *j = g_new0(Job, 1);
	j->kind = J_BODY;
	j->msg = msg;
	g_atomic_int_inc(&w->bodies);
	push(w, j, TRUE);
}

/* The network came back, or changed: the connections made on the old one may be dead. */
void sync_network_changed(Account *a)
{
	Worker *w = W(a);
	if (!w)
		return;
	/* (in one step: a visit that begins because of it isn't the one that's cut off) */
	g_mutex_lock(&w->lock);
	g_atomic_int_inc(&w->nudge);
	g_cond_broadcast(&w->wake);
	imap_wake(w->idle_im);
	pop_wake(w->pop);
	g_mutex_unlock(&w->lock);
	Job *j = g_new0(Job, 1);
	j->kind = J_RECONNECT;
	push(w, j, TRUE);
}

/* ---- Changes: written down, then done ---- */

/* What's written down and not done: seen to now. */
void sync_do_waiting(Account *a)
{
	if (W(a))
		push(W(a), ops_job(), TRUE);
}

/* Something still to tell a server that can be reached (Mail waits a moment for it before it quits). */
gboolean sync_busy(void)
{
	for (guint i = 0; i < accounts->len; i++) {
		Account *a = accounts->pdata[i];
		Worker *w = W(a);
		if (!w)
			continue;
		g_mutex_lock(&w->lock);
		gboolean on = w->im != NULL || w->a->pop;       /* (POP3: it's done here) */
		g_mutex_unlock(&w->lock);
		if (on && store_ops_waiting(ui_db, a->id, FALSE))
			return TRUE;
	}
	return FALSE;
}

static gint64 add_op(Account *a, Op *o, gint64 show_in, int show_flags)
{
	o->account = a->id;
	gint64 id = store_op_add(ui_db, o, show_in, show_flags);
	Worker *w = W(a);
	if (id && w && o->kind != OP_SEND)
		push(w, ops_job(), TRUE);
	return id;
}

gint64 sync_set_flags(Account *a, gint64 folder, GArray *uids, gboolean add, int flags)
{
	Op o = {.kind = OP_FLAGS, .folder = folder, .uids = uids, .add = add, .flags = flags};
	return a && uids->len ? add_op(a, &o, 0, 0) : 0;
}

/* (DEST 0: the account's mailbox for ROLE, made if there's none) */
gint64 sync_move(Account *a, gint64 folder, GArray *uids, gint64 dest, int role)
{
	Op o = {.kind = OP_MOVE, .folder = folder, .uids = uids, .dest = dest, .role = role};
	return a && uids->len ? add_op(a, &o, 0, 0) : 0;
}

gint64 sync_delete(Account *a, gint64 folder, GArray *uids, gboolean forever)
{
	Op o = {.kind = OP_DELETE, .folder = folder, .uids = uids, .add = forever};
	return a && uids->len ? add_op(a, &o, 0, 0) : 0;
}

gint64 sync_move_back(Account *a, gint64 now_in, gint64 dest, const char *msgids)
{
	Op o = {.kind = OP_MOVE_BACK, .folder = now_in, .dest = dest, .key = (char *)msgids};
	return a ? add_op(a, &o, 0, 0) : 0;
}

/* A draft, in Drafts here at once and on the server when it can be. KEY is its Message-ID: saving it again
 * replaces it. FALSE: it couldn't be kept. */
gboolean sync_save_draft(Account *a, const char *key, GBytes *msg)
{
	gint64 drafts = store_folder_role(ui_db, a->id, ROLE_DRAFTS);
	Op o = {.kind = OP_APPEND, .role = ROLE_DRAFTS, .flags = F_SEEN | F_DRAFT, .key = (char *)key, .raw = msg};
	GArray *old = drafts ? store_uids_of(ui_db, drafts, key, FALSE) : NULL;
	o.account = a->id;
	gint64 id = store_op_add(ui_db, &o, drafts, F_SEEN | F_DRAFT);
	if (id) {
		store_drop_drafts(ui_db, a->id, key, id);
		if (old)        /* (the server's copy is out of date: out of sight, and gone when this one is there) */
			store_set_gone(ui_db, drafts, (guint32 *)old->data, old->len, TRUE);
		if (W(a))
			push(W(a), ops_job(), TRUE);
	}
	if (old)
		g_array_unref(old);
	return id != 0;
}

/* A draft with no Message-ID (another program's), by its number: replaced by one that has. */
void sync_discard_uid(Account *a, gint64 folder, guint32 uid)
{
	GArray *u = g_array_new(FALSE, FALSE, sizeof(guint32));
	g_array_append_val(u, uid);
	/* (out of sight only once it's written down why) */
	if (sync_delete(a, folder, u, TRUE))
		store_set_gone(ui_db, folder, &uid, 1, TRUE);
	g_array_unref(u);
}

/* The draft KEY isn't wanted any more (sent, or thrown away). UID: the server's, if it has no Message-ID. */
void sync_discard_draft(Account *a, const char *key, gint64 folder, guint32 uid)
{
	if (key)
		store_drop_drafts(ui_db, a->id, key, 0);
	gint64 drafts = store_folder_role(ui_db, a->id, ROLE_DRAFTS);
	GArray *uids = drafts && key ? store_uids_of(ui_db, drafts, key, FALSE) : g_array_new(FALSE, FALSE, sizeof(guint32));
	if (uid && uid < LOCAL_UID && folder == drafts) {
		gboolean have = FALSE;
		for (guint i = 0; i < uids->len && !have; i++)
			have = g_array_index(uids, guint32, i) == uid;
		if (!have)
			g_array_append_val(uids, uid);
	}
	Op o = {.kind = OP_DISCARD, .folder = drafts, .uids = uids, .key = (char *)key};
	if (add_op(a, &o, 0, 0) && drafts)
		store_set_gone(ui_db, drafts, (guint32 *)uids->data, uids->len, TRUE);
	g_array_unref(uids);
}

void sync_search(Account *a, gint64 folder, const char *text, guint serial)
{
	Worker *w = W(a);
	if (!w)
		return;
	Job *j = g_new0(Job, 1);
	j->kind = J_SEARCH;
	j->folder = folder;
	j->text = g_strdup(text);
	j->serial = serial;
	g_atomic_int_inc(&w->searches);
	push(w, j, TRUE);
}

void sync_mailbox(Account *a, MailboxDo what, gint64 folder, const char *name)
{
	Worker *w = W(a);
	if (!w)
		return;
	Job *j = g_new0(Job, 1);
	j->kind = J_MAILBOX;
	j->folder = folder;
	j->text = g_strdup(name);
	j->serial = what;
	if (!w->a->pop)
		g_atomic_int_inc(&w->nudge);    /* (somebody's waiting: connect now) */
	push(w, j, TRUE);
}

/* ---- Sending: the Outbox ---- */

static GHashTable *sending;           /* (the main thread's) accounts whose Outbox is being sent */

typedef struct {
	Account *a;                   /* a copy */
	gboolean again;               /* asked for while it was at it */
} Sender;

/* The message as it goes out: the copy kept has who it was blind-copied to, and nobody else may see that. */
GBytes *without_bcc(GBytes *msg)
{
	gsize n;
	const char *d = g_bytes_get_data(msg, &n);
	const char *end = g_strstr_len(d, n, "\r\n\r\n");
	const char *p = d, *stop = end ? end + 2 : d + n;
	GString *o = g_string_sized_new(n + 1);
	while (p < stop) {
		const char *e = memchr(p, '\n', stop - p);
		e = e ? e + 1 : stop;
		while (e < stop && (*e == ' ' || *e == '\t')) {    /* (folded: its other lines) */
			const char *x = memchr(e, '\n', stop - e);
			e = x ? x + 1 : stop;
		}
		if (g_ascii_strncasecmp(p, "Bcc:", 4))
			g_string_append_len(o, p, e - p);
		p = e;
	}
	g_string_append_len(o, stop, d + n - stop);
	return g_string_free_to_bytes(o);
}

static gboolean sender_finished(gpointer p);
static void wait_to_send(Account *a);
void (*sync_idle_hook)(void);         /* the Outbox isn't being sent any more */

static Event *send_event(Sender *s, int code, gint64 folder)
{
	Event *e = g_new0(Event, 1);
	e->kind = EV_SENT;
	e->acct = g_strdup(s->a->id);
	e->code = code;
	e->folder = folder;
	return e;
}

typedef struct {
	sqlite3 *db;
	gint64 op;
} Handing;

static gboolean handing(gpointer u)
{
	Handing *h = u;
	return store_op_handing(h->db, h->op);
}

/* Send one. FALSE: the rest needn't be tried now (no network, or a sign-in or certificate to see to). */
static gboolean send_one(Sender *s, sqlite3 *db, Op *o, gint64 outbox)
{
	GPtrArray *rcpts = g_ptr_array_new_with_free_func(g_free);
	gchar **v = g_strsplit(o->rcpts ? o->rcpts : "", "\n", -1);
	for (int i = 0; v[i]; i++)
		if (*v[i])
			g_ptr_array_add(rcpts, g_strdup(v[i]));
	g_strfreev(v);
	GBytes *msg = without_bcc(o->raw);
	GError *e = NULL;
	Event *begun = send_event(s, (int)MIN(g_bytes_get_size(msg), G_MAXINT), outbox);
	begun->kind = EV_SENDING;
	post(begun);
	Handing h = {db, o->id};
	gboolean ok = account_smtp(s->a, rcpts, msg, handing, &h, &e);
	g_bytes_unref(msg);
	g_ptr_array_free(rcpts, TRUE);
	if (ok && store_op_sent(db, o, !s->a->server_saves_sent)) {
		Event *x = send_event(s, -1, outbox);
		x->msg = o->orig;
		post(x);
		return TRUE;
	}
	if (ok)         /* sent, and it can't be written down: never a reason to send it again */
		g_set_error(&e, MAIL_ERROR, MAIL_ERR_UNKNOWN, _("The message was sent, but Mail couldn’t save that. The disk may be full."));
	int code = e->domain == MAIL_ERROR ? e->code : MAIL_ERR_NET;
	gboolean go_on = FALSE;
	switch (code) {
	case MAIL_ERR_UNKNOWN:
		/* (if this can't be written either, the disk still says it was being handed over, and it stays busy) */
		store_op_unknown(db, o->id, e->message);
		go_on = TRUE;
		break;
	case MAIL_ERR_PROTO:
	case MAIL_ERR_LATER:
		/* the server said no to this message, or not now: it stays, with the reason, and the next is tried */
		go_on = TRUE;
		if (!store_op_not_handed(db, o->id))
			break;                  /* (as above: it isn't tried again without a word) */
		if (code == MAIL_ERR_PROTO)
			store_op_error(db, o->id, e->message);
		else
			store_op_later(db, o, e->message);
		break;
	default:        /* anything else would stop them all */
		store_op_busy(db, o->id, FALSE);
	}
	Event *x = send_event(s, code, outbox);
	x->msg = o->local;
	x->text = g_strdup(e->message);
	if (code == MAIL_ERR_CERT)
		x->cert = conn_take_cert_problem();
	post(x);
	g_error_free(e);
	return go_on;
}

static gpointer send_main(gpointer p)
{
	Sender *s = p;
	sqlite3 *db = store_open();
	gint64 outbox = store_folder_role(db, s->a->id, ROLE_OUTBOX), last = 0;
	gboolean go_on = TRUE;
	Op *o;
	/* once through, first to last: each is tried at most once however it goes */
	while (go_on && (o = store_op_next(db, s->a->id, TRUE, last))) {
		last = o->id;
		if (store_op_busy(db, o->id, TRUE))     /* (else it's just been taken back, or can't be written) */
			go_on = send_one(s, db, o, outbox);
		op_free(o);
	}
	store_close(db);
	on_main(sender_finished, s);
	return NULL;
}

static gboolean sender_finished(gpointer p)
{
	Sender *s = p;
	Account *a = account_by_id(s->a->id);
	g_hash_table_remove(sending, s->a->id);
	if (a) {
		/* (the time for one put off may have come, or be the next to wait for) */
		gboolean again = s->again;
		if (again)
			sync_send_waiting(a);
		else
			wait_to_send(a);
	}
	account_free(s->a);
	g_free(s);
	if (sync_idle_hook && !sync_sending())
		sync_idle_hook();
	return G_SOURCE_REMOVE;
}

gboolean sync_sending(void)
{
	return sending && g_hash_table_size(sending);
}

/* One timer for each account: until the first message that was put off is due. */
static gboolean send_due(gpointer u)
{
	Account *a = account_by_id(u);
	if (a) {
		a->send_timer = 0;
		sync_send_waiting(a);
	}
	return G_SOURCE_REMOVE;
}

static void wait_to_send(Account *a)
{
	gint64 at = store_send_due(ui_db, a->id), t = g_get_real_time() / G_USEC_PER_SEC;
	if (a->send_timer)
		g_source_remove(a->send_timer);
	a->send_timer = 0;
	/* (one that's due and wasn't sent has the network to wait for: window.c's resend) */
	if (at > t)
		a->send_timer = g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, (guint)MIN(at - t + 1, 3600), send_due, g_strdup(a->id), g_free);
}

/* (someone has said to) one that may have been sent goes again, as it was */
void sync_resend(Account *a, gint64 op)
{
	if (store_op_resend(ui_db, op))
		sync_send_waiting(a);
}

/* What's in the account's Outbox and due: sent now (one thread at a time). */
void sync_send_waiting(Account *a)
{
	if (!a || !a->enabled)
		return;
	gint64 at = store_send_due(ui_db, a->id);
	if (!at || at > g_get_real_time() / G_USEC_PER_SEC) {
		if (at && !(sending && g_hash_table_contains(sending, a->id)))
			wait_to_send(a);
		return;
	}
	if (!sending)
		sending = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	Sender *was = g_hash_table_lookup(sending, a->id);
	if (was) {
		was->again = TRUE;
		return;
	}
	Sender *s = g_new0(Sender, 1);
	s->a = account_copy(a);
	g_hash_table_insert(sending, g_strdup(a->id), s);
	g_thread_unref(g_thread_new("mail-send", send_main, s));
}

/* A message to send, with its Bcc: in the Outbox (kept) first, then on its way. ORIG is marked with ORIG_FLAG
 * (answered, forwarded) once it's sent. FALSE: it couldn't be kept, so it isn't being sent either. */
gboolean sync_send(Account *a, GPtrArray *rcpts, GBytes *msg, gint64 orig, int orig_flag)
{
	GString *r = g_string_new(NULL);
	for (guint i = 0; i < rcpts->len; i++)
		g_string_append_printf(r, "%s%s", i ? "\n" : "", (char *)rcpts->pdata[i]);
	Op o = {.kind = OP_SEND, .rcpts = r->str, .raw = msg, .orig = orig, .orig_flag = orig_flag};
	gint64 id = add_op(a, &o, store_outbox(ui_db, a->id, TRUE), F_SEEN);
	g_string_free(r, TRUE);
	if (!id)
		return FALSE;
	sync_send_waiting(a);
	return TRUE;
}

/* Everything that was refused, once more (Get Mail). */
void sync_retry(Account *a)
{
	store_ops_retry(ui_db, a->id);
	sync_send_waiting(a);
}
