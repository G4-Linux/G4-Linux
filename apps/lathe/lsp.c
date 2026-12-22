/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Language servers (the Language Server Protocol): words to finish what's typed, a name's
 * definition, and mistakes marked as you go. Off until chosen in Preferences, since a server
 * is a large program; without one, Go to Definition looks the word up in the project.
 *
 * One server for each language and window, spoken to over its input and output. The whole
 * text is sent, a moment after a change or before a question: any server takes that. */
#include "lathe.h"
#include "json.h"

#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include "g4tr.h"

#define MESSAGE_MOST (64 * 1024 * 1024)

typedef void (*Answer)(Win *w, const Json *result, gpointer data);
typedef struct { Answer f; gpointer data; GDestroyNotify free; } Asked;

typedef struct {
	int refs;
	Win *w;                 /* NULL: its window has gone */
	char *cmd;
	GSubprocess *proc;
	GOutputStream *to;
	GInputStream *from;
	GByteArray *in;
	guint8 chunk[16384];
	GQueue out;             /* of GBytes */
	gboolean writing, ready, dead;
	int next;
	GHashTable *asked;      /* id -> Asked */
	char *triggers;         /* characters that ask for completions */
} Server;

struct Lsp {
	GPtrArray *servers;
	/* the list of completions */
	GtkWidget *pop, *list, *sw;
	GtkListStore *store;
	View *v;                /* the view it's for; NULL: not shown */
	Pos start;              /* where the word began */
	Json *items;
	int serial;
	guint timer;
	View *timer_view;
};

enum { L_LABEL, L_DETAIL, L_ITEM, L_N };

static void send_next(Server *s);
static void hide(Win *w);

/* ---- The wire ---- */

static void server_unref(Server *s)
{
	if (--s->refs)
		return;
	g_free(s->cmd);
	g_free(s->triggers);
	g_clear_object(&s->proc);
	g_byte_array_free(s->in, TRUE);
	g_queue_clear_full(&s->out, (GDestroyNotify)g_bytes_unref);
	g_hash_table_destroy(s->asked);
	g_free(s);
}

static void asked_free(gpointer p)
{
	Asked *a = p;
	if (a->free)
		a->free(a->data);
	g_free(a);
}

static void on_sent(GObject *src, GAsyncResult *r, gpointer u)
{
	Server *s = u;
	s->writing = FALSE;
	g_bytes_unref(g_queue_pop_head(&s->out));
	if (!g_output_stream_write_all_finish(G_OUTPUT_STREAM(src), r, NULL, NULL))
		s->dead = TRUE;
	send_next(s);
	server_unref(s);
}

static void send_next(Server *s)
{
	if (s->writing || s->dead || !s->out.head)
		return;
	gsize n;
	const void *p = g_bytes_get_data(s->out.head->data, &n);
	s->writing = TRUE;
	s->refs++;
	g_output_stream_write_all_async(s->to, p, n, 0, NULL, on_sent, s);
}

static void put(Server *s, const char *body, gsize len)
{
	if (s->dead)
		return;
	g_autofree char *head = g_strdup_printf("Content-Length: %" G_GSIZE_FORMAT "\r\n\r\n", len);
	gsize n = strlen(head);
	char *all = g_malloc(n + len);
	memcpy(all, head, n);
	memcpy(all + n, body, len);
	g_queue_push_tail(&s->out, g_bytes_new_take(all, n + len));
	if (g_getenv("G4_LATHE_LSP"))
		g_printerr("-> %.*s\n", (int)MIN(len, 400), body);
	send_next(s);
}

static void notify(Server *s, const char *method, const char *params)
{
	g_autoptr(GString) m = g_string_new(NULL);
	g_string_append_printf(m, "{\"jsonrpc\":\"2.0\",\"method\":\"%s\",\"params\":", method);
	g_string_append(m, params);
	g_string_append_c(m, '}');
	put(s, m->str, m->len);
}

static void question(Server *s, const char *method, const char *params, Answer f, gpointer data, GDestroyNotify fr)
{
	int id = ++s->next;
	Asked *a = g_new0(Asked, 1);
	*a = (Asked){f, data, fr};
	g_hash_table_insert(s->asked, GINT_TO_POINTER(id), a);
	g_autoptr(GString) m = g_string_new(NULL);
	g_string_append_printf(m, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"%s\",\"params\":", id, method);
	g_string_append(m, params);
	g_string_append_c(m, '}');
	put(s, m->str, m->len);
}

/* ---- Positions: the protocol counts UTF-16 units ---- */

static int to_utf16(const char *s, int bytes)
{
	int n = 0;
	for (const char *p = s, *end = s + bytes; p < end; p = g_utf8_next_char(p))
		n += (guchar)*p >= 0xf0 ? 2 : 1;
	return n;
}

static Pos from_utf16(Buf *b, int line, int units)
{
	Pos at = buf_clamp(b, (Pos){MAX(0, line), 0});
	if (line != at.line)            /* past the end: the end */
		return line < 0 ? at : buf_end_pos(b);
	Line *l = buf_line(b, at.line);
	const char *p = l->s, *end = l->s + l->len;
	while (p < end && units > 0) {
		units -= (guchar)*p >= 0xf0 ? 2 : 1;
		p = g_utf8_next_char(p);
	}
	at.col = p ? (int)(MIN(p, end) - l->s) : 0;
	return at;
}

static Pos pos_from(Buf *b, const Json *p) { return from_utf16(b, json_int(p, "line", 0), json_int(p, "character", 0)); }

static void add_uri(GString *s, const char *path)
{
	g_autofree char *uri = g_filename_to_uri(path, NULL, NULL);
	json_quote(s, uri ? uri : "", -1);
}

/* {"textDocument":{"uri":...},"position":{...}  (not closed) */
static GString *place(Doc *d, Pos at)
{
	GString *s = g_string_new("{\"textDocument\":{\"uri\":");
	Line *l = buf_line(d->b, at.line);
	add_uri(s, d->path);
	g_string_append_printf(s, "},\"position\":{\"line\":%d,\"character\":%d}", at.line, to_utf16(l->s, at.col));
	return s;
}

/* ---- Servers ---- */

static void server_gone(Server *s)
{
	if (s->dead && !s->proc)
		return;
	s->dead = TRUE;
	Win *w = s->w;
	if (!w)
		return;
	for (guint i = 0; i < w->docs->len; i++) {
		Doc *d = w->docs->pdata[i];
		for (guint k = d->problems->len; k > 0; k--)
			if (g_array_index(d->problems, Problem, k - 1).from == 1)
				g_array_remove_index(d->problems, k - 1);
		d->lsp_version = 0;
		doc_look(d);
	}
}

static Doc *doc_of(Win *w, const char *uri)
{
	g_autofree char *p = uri ? g_filename_from_uri(uri, NULL, NULL) : NULL;
	return p ? win_find_doc(w, p) : NULL;
}

static void diagnostics(Win *w, const Json *p)
{
	Doc *d = doc_of(w, json_str(p, "uri"));
	if (!d || !d->lsp_version)
		return;
	int v = json_int(p, "version", d->lsp_version);
	if (v != d->lsp_version)        /* about older text: newer ones are on their way */
		return;
	for (guint k = d->problems->len; k > 0; k--)    /* (a build's own are older than these) */
		g_array_remove_index(d->problems, k - 1);
	const Json *l = json_get(p, "diagnostics");
	for (int i = 0; i < MIN(json_len(l), 500); i++) {
		const Json *x = json_at(l, i), *r = json_get(x, "range");
		Problem q = {pos_from(d->b, json_get(r, "start")), pos_from(d->b, json_get(r, "end")), CLAMP(json_int(x, "severity", 1), 1, 4), 1,
			     g_strdup(json_str(x, "message") ? json_str(x, "message") : "")};
		g_array_append_val(d->problems, q);
	}
	doc_look(d);
}

static void add_id(GString *s, const Json *id)
{
	if (id->type == J_STRING)
		json_quote(s, id->str, -1);
	else
		g_string_append_printf(s, "%d", json_int(id, NULL, 0));
}

static void handle(Server *s, const Json *m)
{
	const char *method = json_str(m, "method");
	const Json *id = json_get(m, "id");
	if (!method) {                                  /* an answer */
		int n = json_int(id, NULL, 0);
		Asked *a = g_hash_table_lookup(s->asked, GINT_TO_POINTER(n));
		if (!a)
			return;
		g_hash_table_steal(s->asked, GINT_TO_POINTER(n));
		if (s->w)
			a->f(s->w, json_get(m, "result"), a->data);
		asked_free(a);
		return;
	}
	if (id) {                                       /* a question for us */
		g_autoptr(GString) r = g_string_new("{\"jsonrpc\":\"2.0\",\"id\":");
		add_id(r, id);
		if (!strcmp(method, "workspace/configuration")) {
			g_string_append(r, ",\"result\":[");
			for (int i = 0; i < json_len(json_get(json_get(m, "params"), "items")); i++)
				g_string_append(r, i ? ",null" : "null");
			g_string_append(r, "]}");
		} else if (!strcmp(method, "client/registerCapability") || !strcmp(method, "client/unregisterCapability") ||
			   !strcmp(method, "window/workDoneProgress/create") || !strcmp(method, "workspace/workspaceFolders") ||
			   !strcmp(method, "window/showMessageRequest")) {
			g_string_append(r, ",\"result\":null}");
		} else if (!strcmp(method, "workspace/applyEdit")) {
			g_string_append(r, ",\"result\":{\"applied\":false}}");
		} else {
			g_string_append(r, ",\"error\":{\"code\":-32601,\"message\":\"not here\"}}");
		}
		put(s, r->str, r->len);
		return;
	}
	if (s->w && !strcmp(method, "textDocument/publishDiagnostics"))
		diagnostics(s->w, json_get(m, "params"));
}

static void read_more(Server *s);

static void on_read(GObject *src, GAsyncResult *r, gpointer u)
{
	Server *s = u;
	gssize n = g_input_stream_read_finish(G_INPUT_STREAM(src), r, NULL);
	if (n <= 0 || !s->w) {
		server_gone(s);
		server_unref(s);
		return;
	}
	g_byte_array_append(s->in, s->chunk, (guint)n);
	read_more(s);                   /* (first: a question put to the person below has a main loop of its own) */
	for (;;) {
		const char *p = (const char *)s->in->data, *end = g_strstr_len(p, s->in->len, "\r\n\r\n");
		if (!end) {
			if (s->in->len > 65536) {       /* that's no language server */
				server_gone(s);
				server_unref(s);
				return;
			}
			break;
		}
		gsize head = (gsize)(end - p) + 4, len = 0;
		g_autofree char *h = g_strndup(p, head);
		g_auto(GStrv) lines = g_strsplit(h, "\r\n", -1);
		for (char **l = lines; *l; l++)
			if (!g_ascii_strncasecmp(*l, "Content-Length:", 15))
				len = (gsize)g_ascii_strtoull(*l + 15, NULL, 10);
		if (!len || len > MESSAGE_MOST) {
			server_gone(s);
			server_unref(s);
			return;
		}
		if (s->in->len < head + len)
			break;
		if (g_getenv("G4_LATHE_LSP"))
			g_printerr("<- %.*s\n", (int)MIN(len, 400), p + head);
		Json *m = json_parse(p + head, len);
		g_byte_array_remove_range(s->in, 0, (guint)(head + len));
		if (m)
			handle(s, m);
		json_free(m);
		if (!s->w)
			break;
	}
	server_unref(s);
}

static void read_more(Server *s)
{
	if (s->dead)
		return;
	s->refs++;
	g_input_stream_read_async(s->from, s->chunk, sizeof s->chunk, 0, NULL, on_read, s);
}

static void open_doc(Server *s, Doc *d);
static char *command_for(const Doc *d);

static void on_ready(Win *w, const Json *r, gpointer data)
{
	Server *s = data;
	const Json *c = json_get(json_get(json_get(r, "capabilities"), "completionProvider"), "triggerCharacters");
	GString *t = g_string_new(NULL);
	for (int i = 0; i < json_len(c); i++)
		if (json_str(json_at(c, i), NULL))
			g_string_append(t, json_str(json_at(c, i), NULL));
	s->triggers = g_string_free(t, FALSE);
	s->ready = TRUE;
	notify(s, "initialized", "{}");
	for (guint i = 0; i < w->docs->len; i++) {
		Doc *d = w->docs->pdata[i];
		g_autofree char *cmd = command_for(d);
		if (cmd && !strcmp(cmd, s->cmd))
			open_doc(s, d);
	}
}

/* The command set in Preferences for the document's language, or NULL */
static char *command_for(const Doc *d)
{
	if (!prefs.servers || !*prefs.servers || !d->path || d->diff || !d->b->lang || !d->b->lang->lsp)
		return NULL;
	const char *id = d->b->lang->id;
	if (!strcmp(id, "cpp"))
		id = "c";
	else if (!strcmp(id, "typescript"))
		id = "javascript";
	g_auto(GStrv) l = g_strsplit(prefs.servers, ";", -1);
	for (char **p = l; *p; p++)
		if (g_str_has_prefix(*p, id) && (*p)[strlen(id)] == '=')
			return g_strdup(*p + strlen(id) + 1);
	return NULL;
}

static Lsp *lsp(Win *w)
{
	if (!w->lsp) {
		w->lsp = g_new0(Lsp, 1);
		w->lsp->servers = g_ptr_array_new();
	}
	return w->lsp;
}

/* The folder a document's server works in: the project, or a loose file's own */
static char *folder_of(const Doc *d)
{
	const char *root = d->w->root;
	gsize n = root ? strlen(root) : 0;
	if (root && !strncmp(d->path, root, n) && (d->path[n] == '/' || !strcmp(root, "/")))
		return g_strdup(root);
	return g_path_get_dirname(d->path);
}

static gboolean on_trust(gpointer u)
{
	Win *w = u;
	w->trust_timer = 0;
	View *v = win_view(w);
	if (w->trust_asked || w->closing || !(w->root || (v && v->d->path)))
		return G_SOURCE_REMOVE;
	g_autofree char *dir = w->root ? g_strdup(w->root) : folder_of(v->d);
	project_ask(w, dir);
	return G_SOURCE_REMOVE;
}

void lsp_trusted(Win *w)
{
	for (guint i = 0; i < w->docs->len; i++)
		lsp_opened(w->docs->pdata[i]);
}

static Server *server_for(Doc *d, gboolean start)
{
	Win *w = d->w;
	g_autofree char *cmd = command_for(d);
	if (!cmd)
		return NULL;
	/* a server may run what it finds in the folder: plug-ins, modules, settings. A file from
	 * elsewhere that's opened in a project does without one */
	g_autofree char *dir = folder_of(d);
	if (!project_trusted(dir)) {
		g_auto(GStrv) a = NULL;
		g_autofree char *there = g_shell_parse_argv(cmd, NULL, &a, NULL) ? g_find_program_in_path(a[0]) : NULL;
		if (start && there && !w->trust_asked && !w->trust_timer && (!w->root || !strcmp(dir, w->root)))
			w->trust_timer = g_timeout_add(600, on_trust, w);       /* (once the window is there, and git has looked) */
		return NULL;
	}
	int deaths = 0;
	for (guint i = 0; i < lsp(w)->servers->len; i++) {
		Server *s = w->lsp->servers->pdata[i];
		if (!strcmp(s->cmd, cmd)) {
			if (!s->dead)
				return s;
			deaths++;
		}
	}
	g_auto(GStrv) argv = NULL;
	if (!start || deaths > 2 || !g_shell_parse_argv(cmd, NULL, &argv, NULL))
		return NULL;
	g_autofree char *have = g_find_program_in_path(argv[0]);
	if (!have)
		return NULL;
	g_autoptr(GSubprocessLauncher) l = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE |
								     G_SUBPROCESS_FLAGS_STDERR_SILENCE);
	g_free(argv[0]);
	argv[0] = g_canonicalize_filename(have, NULL);  /* (found from here, not from the project's folder) */
	g_subprocess_launcher_set_cwd(l, dir);
	GSubprocess *p = g_subprocess_launcher_spawnv(l, (const char *const *)argv, NULL);
	if (!p)
		return NULL;
	Server *s = g_new0(Server, 1);
	s->refs = 1;
	s->w = w;
	s->cmd = g_strdup(cmd);
	s->proc = p;
	s->to = g_subprocess_get_stdin_pipe(p);
	s->from = g_subprocess_get_stdout_pipe(p);
	s->in = g_byte_array_new();
	s->asked = g_hash_table_new_full(NULL, NULL, NULL, asked_free);
	g_queue_init(&s->out);
	g_ptr_array_add(w->lsp->servers, s);
	g_autoptr(GString) q = g_string_new("{\"processId\":");
	g_string_append_printf(q, "%d,\"rootUri\":", (int)getpid());
	add_uri(q, dir);
	g_string_append(q, ",\"workspaceFolders\":[{\"name\":\"project\",\"uri\":");
	add_uri(q, dir);
	g_string_append(q, "}],\"capabilities\":{\"textDocument\":{\"synchronization\":{\"didSave\":true},\"publishDiagnostics\":{\"versionSupport\":true},"
			   "\"completion\":{\"completionItem\":{\"snippetSupport\":false}},\"definition\":{\"linkSupport\":true}},"
			   "\"workspace\":{\"configuration\":true,\"workspaceFolders\":true}}}");
	question(s, "initialize", q->str, on_ready, s, NULL);
	read_more(s);
	return s;
}

/* ---- Documents ---- */

static void open_doc(Server *s, Doc *d)
{
	if (d->lsp_version)
		return;
	d->lsp_version = 1;
	gsize len;
	g_autofree char *text = buf_text(d->b, &len);
	g_autoptr(GString) p = g_string_sized_new(len + len / 8 + 300);
	g_string_append(p, "{\"textDocument\":{\"uri\":");
	add_uri(p, d->path);
	g_string_append_printf(p, ",\"languageId\":\"%s\",\"version\":1,\"text\":", d->b->lang->lsp);
	json_quote(p, text, (gssize)len);
	g_string_append(p, "}}");
	notify(s, "textDocument/didOpen", p->str);
}

void lsp_opened(Doc *d)
{
	Server *s = server_for(d, TRUE);
	if (s && s->ready)
		open_doc(s, d);
}

void lsp_closed(Doc *d)
{
	if (d->look_timer)
		g_source_remove(d->look_timer);
	d->look_timer = 0;
	if (!d->lsp_version)
		return;
	d->lsp_version = 0;
	for (guint k = d->problems->len; k > 0; k--)
		if (g_array_index(d->problems, Problem, k - 1).from == 1)
			g_array_remove_index(d->problems, k - 1);
	Server *s = server_for(d, FALSE);
	if (!s || !s->ready)
		return;
	g_autoptr(GString) p = g_string_new("{\"textDocument\":{\"uri\":");
	add_uri(p, d->path);
	g_string_append(p, "}}");
	notify(s, "textDocument/didClose", p->str);
}

/* Send the text as it is now, if it's changed since */
static void sync_now(Doc *d)
{
	if (!d->look_timer)
		return;
	g_source_remove(d->look_timer);
	d->look_timer = 0;
	Server *s = server_for(d, FALSE);
	if (!s || !s->ready || !d->lsp_version)
		return;
	gsize len;
	g_autofree char *text = buf_text(d->b, &len);
	g_autoptr(GString) p = g_string_sized_new(len + len / 8 + 300);
	g_string_append(p, "{\"textDocument\":{\"uri\":");
	add_uri(p, d->path);
	g_string_append_printf(p, ",\"version\":%d},\"contentChanges\":[{\"text\":", ++d->lsp_version);
	json_quote(p, text, (gssize)len);
	g_string_append(p, "}]}");
	notify(s, "textDocument/didChange", p->str);
}

static gboolean on_sync(gpointer u)
{
	sync_now(u);
	return G_SOURCE_REMOVE;
}

void lsp_changed(Doc *d)
{
	if (!d->lsp_version)
		return;
	if (d->look_timer)
		g_source_remove(d->look_timer);
	d->look_timer = g_timeout_add(d->b->n > 5000 ? 1500 : 500, on_sync, d);
}

void lsp_saved(Doc *d)
{
	if (!d->lsp_version)
		return;
	sync_now(d);
	Server *s = server_for(d, FALSE);
	if (!s || !s->ready)
		return;
	g_autoptr(GString) p = g_string_new("{\"textDocument\":{\"uri\":");
	add_uri(p, d->path);
	g_string_append(p, "}}");
	notify(s, "textDocument/didSave", p->str);
}

/* ---- Go to Definition ---- */

static char *word_at(View *v)
{
	char *s = edit_selection(v->e);
	if (s && *s && !strchr(s, '\n'))
		return s;
	g_free(s);
	Pos at = edit_cursor(v->e).at;
	Line *l = buf_line(v->d->b, at.line);
	int a = at.col, z = at.col;
#define WORD(c) (g_ascii_isalnum(c) || (c) == '_' || ((c) & 0x80))
	while (a > 0 && WORD(l->s[a - 1]))
		a--;
	while (z < l->len && WORD(l->s[z]))
		z++;
	return z > a ? g_strndup(l->s + a, (gsize)(z - a)) : NULL;
}

static void on_definition(Win *w, const Json *r, gpointer word)
{
	const Json *x = r && r->type == J_ARRAY ? json_at(r, 0) : r;
	const char *uri = json_str(x, "uri") ? json_str(x, "uri") : json_str(x, "targetUri");
	const Json *range = json_get(x, "targetSelectionRange") ? json_get(x, "targetSelectionRange") : json_get(x, "range");
	g_autofree char *path = uri ? g_filename_from_uri(uri, NULL, NULL) : NULL;
	View *v = path ? win_open(w, path, -1, 0, -1) : NULL;
	if (v) {
		Pos at = pos_from(v->d->b, json_get(range, "start"));
		edit_goto(v->e, at.line, at.col, -1);
	} else if (word) {
		g_autofree char *m = g_strdup_printf(_("There’s no definition of “%s” to go to."), (char *)word);
		win_say(w, m);
	}
}

void lsp_definition(View *v)
{
	Win *w = v->d->w;
	Server *s = server_for(v->d, FALSE);
	g_autofree char *word = word_at(v);
	if (!word)
		return;
	if (s && s->ready && v->d->lsp_version) {
		sync_now(v->d);
		GString *p = place(v->d, edit_cursor(v->e).at);
		g_string_append_c(p, '}');
		question(s, "textDocument/definition", p->str, on_definition, g_strdup(word), g_free);
		g_string_free(p, TRUE);
		return;
	}
	win_show_side(w, 1);            /* no server: every place the word is */
	search_show(w, word);
}

/* ---- Completions ---- */

static void hide(Win *w)
{
	Lsp *l = w->lsp;
	if (!l)
		return;
	l->serial++;
	l->v = NULL;
	if (l->timer)
		g_source_remove(l->timer);
	l->timer = 0;
	if (l->pop)
		gtk_widget_hide(l->pop);
}

static Pos word_start(View *v)
{
	Pos at = edit_cursor(v->e).at;
	Line *l = buf_line(v->d->b, at.line);
	while (at.col > 0 && WORD(l->s[at.col - 1]))
		at.col--;
	return at;
}

typedef struct { const Json *x; int rank, order; } Pick;

static int by_rank(gconstpointer a, gconstpointer b)
{
	const Pick *p = a, *q = b;
	if (p->rank != q->rank)
		return p->rank - q->rank;
	const char *s = json_str(p->x, "sortText"), *t = json_str(q->x, "sortText");
	int c = s && t ? strcmp(s, t) : 0;
	return c ? c : p->order - q->order;
}

static void accept(Win *w)
{
	Lsp *l = w->lsp;
	GtkTreeIter it;
	int i = -1;
	if (!l->v || !gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(l->list)), NULL, &it))
		return;
	gtk_tree_model_get(GTK_TREE_MODEL(l->store), &it, L_ITEM, &i, -1);
	const Json *x = json_at(l->items, i), *te = json_get(x, "textEdit");
	const char *text = json_str(te, "newText") ? json_str(te, "newText") : json_str(x, "insertText") ? json_str(x, "insertText") : json_str(x, "label");
	View *v = l->v;
	Pos start = l->start, at = edit_cursor(v->e).at;
	const Json *r = json_get(te, "range") ? json_get(te, "range") : json_get(te, "insert");
	if (r) {                        /* (its end is where the cursor was: what's typed since goes too) */
		Pos a = pos_from(v->d->b, json_get(r, "start"));
		if (a.line == at.line && a.col <= at.col)
			start = a;
	}
	g_autofree char *s = g_strdup(text ? text : "");
	hide(w);
	if (*s)
		edit_replace(v->e, start, at, s);
	hide(w);
}

static void on_pick(GtkTreeView *t, GtkTreePath *p, GtkTreeViewColumn *c, Win *w)
{
	(void)t; (void)p; (void)c;
	accept(w);
}

static void pop_make(Win *w)
{
	Lsp *l = w->lsp;
	l->pop = gtk_window_new(GTK_WINDOW_POPUP);
	gtk_window_set_transient_for(GTK_WINDOW(l->pop), w->win);
	gtk_window_set_attached_to(GTK_WINDOW(l->pop), GTK_WIDGET(w->win));
	gtk_window_set_type_hint(GTK_WINDOW(l->pop), GDK_WINDOW_TYPE_HINT_COMBO);
	gtk_window_set_resizable(GTK_WINDOW(l->pop), FALSE);
	add_class(l->pop, "lathe-complete");
	l->store = gtk_list_store_new(L_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
	l->list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(l->store));
	g_object_unref(l->store);
	GtkTreeView *t = GTK_TREE_VIEW(l->list);
	gtk_tree_view_set_headers_visible(t, FALSE);
	gtk_tree_view_set_enable_search(t, FALSE);
	gtk_tree_view_set_activate_on_single_click(t, TRUE);
	gtk_widget_set_can_focus(l->list, FALSE);
	GtkTreeViewColumn *c = gtk_tree_view_column_new();
	GtkCellRenderer *r = gtk_cell_renderer_text_new();
	g_object_set(r, "family", edit_look.font, "size-points", 9.5, "ypad", 2, "xpad", 6, NULL);
	gtk_tree_view_column_pack_start(c, r, FALSE);
	gtk_tree_view_column_add_attribute(c, r, "text", L_LABEL);
	r = gtk_cell_renderer_text_new();
	g_object_set(r, "size-points", 8.5, "sensitive", FALSE, "ellipsize", PANGO_ELLIPSIZE_END, "xpad", 6, NULL);
	gtk_tree_view_column_pack_start(c, r, TRUE);
	gtk_tree_view_column_add_attribute(c, r, "text", L_DETAIL);
	gtk_tree_view_append_column(t, c);
	list_rows(l->list, text_px(21));
	g_signal_connect(t, "row-activated", G_CALLBACK(on_pick), w);
	l->sw = gtk_scrolled_window_new(NULL, NULL);
	add_class(l->sw, "lathe-complete-list");
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(l->sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(l->sw), FALSE);
	gtk_container_add(GTK_CONTAINER(l->sw), l->list);
	gtk_container_add(GTK_CONTAINER(l->pop), l->sw);
	gtk_widget_show_all(l->sw);
}

/* Show what still fits what's typed */
static void fill(Win *w, View *v)
{
	Lsp *l = w->lsp;
	Pos at = edit_cursor(v->e).at;
	Line *line = buf_line(v->d->b, at.line);
	g_autofree char *want = g_strndup(line->s ? line->s + l->start.col : "", (gsize)MAX(0, at.col - l->start.col));
	gsize n = strlen(want);
	g_autoptr(GArray) picks = g_array_new(FALSE, FALSE, sizeof(Pick));
	for (int i = 0; i < json_len(l->items); i++) {
		const Json *x = json_at(l->items, i);
		const char *f = json_str(x, "filterText") ? json_str(x, "filterText") : json_str(x, "label");
		if (!f || !json_str(x, "label"))        /* (nothing to show) */
			continue;
		while (*f == ' ')
			f++;
		if (!strcmp(f, want))   /* (it's there already) */
			continue;
		Pick p = {x, !strncmp(f, want, n) ? 0 : !g_ascii_strncasecmp(f, want, n) ? 1 : fuzzy(want, f) > 0 && n > 1 ? 2 : -1, i};
		if (p.rank >= 0)
			g_array_append_val(picks, p);
	}
	if (!picks->len) {
		hide(w);
		return;
	}
	g_array_sort(picks, by_rank);
	if (!l->pop)
		pop_make(w);
	gtk_list_store_clear(l->store);
	int rows = MIN((int)picks->len, 100);
	for (int i = 0; i < rows; i++) {
		Pick *p = &g_array_index(picks, Pick, i);
		const char *label = json_str(p->x, "label"), *detail = json_str(p->x, "detail");
		while (*label == ' ')
			label++;
		gtk_list_store_insert_with_values(l->store, NULL, -1, L_LABEL, label, L_DETAIL, detail, L_ITEM, p->order, -1);
	}
	GtkTreePath *first = gtk_tree_path_new_first();
	gtk_tree_view_set_cursor(GTK_TREE_VIEW(l->list), first, NULL, FALSE);
	gtk_tree_path_free(first);
	l->v = v;
	GdkRectangle r;
	if (!edit_rect_at(v->e, l->start, &r)) {
		hide(w);
		return;
	}
	int ox, oy, width = 380, height;
	height = MIN(rows, 9) * list_row(l->list) + 2;
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(l->sw), GTK_POLICY_NEVER, rows > 9 ? GTK_POLICY_AUTOMATIC : GTK_POLICY_NEVER);
	gtk_widget_set_size_request(l->sw, width, height);
	gtk_window_resize(GTK_WINDOW(l->pop), width, height);
	gdk_window_get_origin(gtk_widget_get_window(GTK_WIDGET(v->e)), &ox, &oy);
	GdkRectangle area;
	gdk_monitor_get_workarea(gdk_display_get_monitor_at_window(gtk_widget_get_display(GTK_WIDGET(v->e)), gtk_widget_get_window(GTK_WIDGET(v->e))), &area);
	int x = MIN(ox + r.x - 8, area.x + area.width - width), y = oy + r.y + r.height + 2;
	if (y + height > area.y + area.height)
		y = oy + r.y - height - 2;
	gtk_window_move(GTK_WINDOW(l->pop), MAX(area.x, x), y);
	gtk_widget_show(l->pop);
}

typedef struct { View *v; Pos start; int serial; gboolean asked; } Want;

static void on_items(Win *w, const Json *r, gpointer data)
{
	Want *q = data;
	Lsp *l = w->lsp;
	View *v = win_view(w);
	if (q->serial != l->serial || v != q->v)
		return;
	Pos at = edit_cursor(v->e).at;
	if (at.line != q->start.line || at.col < q->start.col)
		return;
	const Json *items = json_get(r, "items") ? json_get(r, "items") : r;
	json_free(l->items);
	l->items = NULL;
	if (!json_len(items))
		return;
	/* the answer goes when this returns: take its list */
	Json *own = (Json *)items;
	l->items = g_new0(Json, 1);
	*l->items = *own;
	l->items->key = NULL;
	own->in = NULL;
	own->type = J_NULL;
	l->start = q->start;
	fill(w, v);
}

void lsp_complete(View *v, gboolean asked)
{
	Win *w = v->d->w;
	Server *s = server_for(v->d, asked);
	if (!s || !s->ready || !v->d->lsp_version) {
		if (asked && !s)
			tell(w, _("Suggestions come from a language server."), _("Install one, then turn it on in Lathe’s Preferences."));
		return;
	}
	sync_now(v->d);
	hide(w);
	Want *q = g_new0(Want, 1);
	*q = (Want){v, word_start(v), w->lsp->serial, asked};
	GString *p = place(v->d, edit_cursor(v->e).at);
	g_string_append(p, ",\"context\":{\"triggerKind\":1}}");
	question(s, "textDocument/completion", p->str, on_items, q, g_free);
	g_string_free(p, TRUE);
}

static gboolean on_timer(gpointer u)
{
	Win *w = u;
	View *v = w->lsp->timer_view;
	w->lsp->timer = 0;
	if (win_view(w) == v)
		lsp_complete(v, FALSE);
	return G_SOURCE_REMOVE;
}

void lsp_typed(View *v, gunichar c)
{
	Win *w = v->d->w;
	if (!v->d->lsp_version || edit_cursors(v->e) > 1)
		return;
	Lsp *l = lsp(w);
	Server *s = server_for(v->d, FALSE);
	gboolean word = c == '_' || g_unichar_isalnum(c);
	if (l->v == v && word) {
		fill(w, v);
		return;
	}
	hide(w);
	Pos a = word_start(v), at = edit_cursor(v->e).at;
	if (s && s->ready && ((word && at.col - a.col >= 2 && !g_ascii_isdigit(buf_line(v->d->b, a.line)->s[a.col])) ||
			      (c < 128 && c > 32 && s->triggers && strchr(s->triggers, (int)c)))) {
		l->timer_view = v;
		l->timer = g_timeout_add(word ? 180 : 60, on_timer, w);
	}
}

void lsp_moved(View *v)
{
	Lsp *l = v->d->w->lsp;
	if (!l)
		return;
	if (l->timer_view == v && l->timer && v->d->views->len && !gtk_widget_get_mapped(v->page))
		hide(v->d->w);
	if (l->v != v)
		return;
	Pos at = edit_cursor(v->e).at;
	Pos a = word_start(v);
	if (at.line != l->start.line || pos_cmp(a, l->start) != 0 || gtk_widget_in_destruction(GTK_WIDGET(v->e)))
		hide(v->d->w);
}

void lsp_view_gone(View *v)
{
	Lsp *l = v->d->w->lsp;
	if (l && (l->v == v || l->timer_view == v)) {
		hide(v->d->w);
		l->timer_view = NULL;
	}
	if (l)
		l->serial++;            /* (an answer on its way is for a view that's gone) */
}

gboolean lsp_key(View *v, GdkEventKey *k)
{
	Lsp *l = v->d->w->lsp;
	if (!l || l->v != v || (k->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_MOD4_MASK | GDK_SUPER_MASK)))
		return FALSE;
	int d = 0;
	switch (k->keyval) {
	case GDK_KEY_Escape: hide(v->d->w); return TRUE;
	case GDK_KEY_Tab: case GDK_KEY_Return: case GDK_KEY_KP_Enter: accept(v->d->w); return TRUE;
	case GDK_KEY_Down: d = 1; break;
	case GDK_KEY_Up: d = -1; break;
	case GDK_KEY_Page_Down: d = 8; break;
	case GDK_KEY_Page_Up: d = -8; break;
	default: return FALSE;
	}
	GtkTreePath *p;
	gtk_tree_view_get_cursor(GTK_TREE_VIEW(l->list), &p, NULL);
	int n = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(l->store), NULL), i = p ? gtk_tree_path_get_indices(p)[0] : 0;
	gtk_tree_path_free(p);
	p = gtk_tree_path_new_from_indices(CLAMP(i + d, 0, n - 1), -1);
	gtk_tree_view_set_cursor(GTK_TREE_VIEW(l->list), p, NULL, FALSE);
	gtk_tree_path_free(p);
	return TRUE;
}

void lsp_free(Win *w)
{
	if (w->trust_timer)
		g_source_remove(w->trust_timer);
	w->trust_timer = 0;
	Lsp *l = w->lsp;
	if (!l)
		return;
	hide(w);
	for (guint i = 0; i < l->servers->len; i++) {
		Server *s = l->servers->pdata[i];
		s->w = NULL;
		if (!s->dead)           /* (a polite shutdown needs an answer; it keeps nothing of ours) */
			g_subprocess_send_signal(s->proc, SIGTERM);
		s->dead = TRUE;
		server_unref(s);
	}
	g_ptr_array_free(l->servers, TRUE);
	json_free(l->items);
	if (l->pop)
		gtk_widget_destroy(l->pop);
	g_free(l);
	w->lsp = NULL;
}

int lsp_shown(Win *w) { return w->lsp && w->lsp->v ? gtk_tree_model_iter_n_children(GTK_TREE_MODEL(w->lsp->store), NULL) : 0; }
