/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * pageends.h: a page's process ended by itself: what's known about it is kept. (A part of g4-browser.c.)
 *
 * WebKit only says "crashed", for five things that have nothing to do with each other. So the page's process writes down where in the
 * engine it was (lastwords.h), in a file in memory that the window gets when the process begins; and the kernel says how it ended.
 * The window's side of WebKit ends a page that sends it a message it can't read, with signal 9, and up to 2.54 tells nobody. Here
 * that's a "signal 9" without a last word from the page, when neither the kernel nor standstill.h wanted the memory.
 *
 * It's kept in page-ends.txt beside the cookies: the last 20 times, for the person alone to read (mode 600). "Send a Report" in Help Improve G4
 * Linux takes it along, and says so. There's no address, no title and nothing of a page in it: only the time, numbers, and
 * the names of libraries and threads. What the page's process has written is only taken if it looks like that, for a page
 * that has broken into its process could have written anything.
 *
 *   ends_page(v, m)     the page's process has said which it is
 *   ends_note(v, ...)   it has ended by itself: what's kept of it for a moment longer, or NULL
 *   ends_counted(e)     and that counted against the compiler: it's taken back if it was ended from outside */
#include <gio/gunixfdlist.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>

#define ENDS_KEPT 20
#define ENDS_LONGEST 3200          /* bytes for one, its first lines too: 20 of them are less than 64 KB */
#ifndef ENDS_PACKAGES
#define ENDS_PACKAGES "/var/db/pkg/net-libs"
#endif
#ifndef ENDS_WAIT
#define ENDS_WAIT 1500             /* ms: it's told as soon as the connection breaks, and the process may still be ending */
#endif

typedef struct { int number, words, process; gint64 at; const char *compiler; char *why; gboolean noted, memory, counted; } PageEnd;

static char *ends_path(void) { return g_build_filename(g_get_user_data_dir(), "g4-browser", "page-ends.txt", NULL); }

static void end_clear(gpointer p)
{
	PageEnd *e = p;
	if (e->words >= 0) close(e->words);
	if (e->process >= 0) close(e->process);
	g_free(e->why);
}

static void end_unref(gpointer e) { g_rc_box_release_full(e, end_clear); }
static PageEnd *end_new(int number)
{
	PageEnd *e = g_rc_box_new0(PageEnd);
	e->number = number;
	e->words = e->process = -1;
	e->compiler = !g_strcmp0(g_getenv("JSC_useBaselineJIT"), "true") ? "on" : !g_strcmp0(g_getenv("JSC_useJIT"), "false") ? "off, and no machine code at all" : "off";      /* (what it was started with, just now) */
	return e;
}

static void ends_page(WebKitWebView *v, WebKitUserMessage *m, int number)
{
	PageEnd *e = g_object_get_data(G_OBJECT(v), "end");
	if (e && e->number == number)
		return;
	for (GList *l = views; l; l = l->next)      /* (tabs that share a process) */
		if ((e = g_object_get_data(l->data, "end")) && e->number == number) {
			g_object_set_data_full(G_OBJECT(v), "end", g_rc_box_acquire(e), end_unref);
			return;
		}
	GUnixFDList *files = webkit_user_message_get_fd_list(m);
	struct stat st;
	int pid = process_numbered(number);
	e = end_new(number);
	if (files && g_unix_fd_list_get_length(files) == 1)
		e->words = g_unix_fd_list_get(files, 0, NULL);
	if (e->words >= 0 && (fstat(e->words, &st) || !S_ISREG(st.st_mode)))      /* (anything else could make the window wait) */
		close(e->words), e->words = -1;
	if (pid)
		e->process = syscall(SYS_pidfd_open, pid, 0);
	g_object_set_data_full(G_OBJECT(v), "end", e, end_unref);
}

/* How it ended, from Linux 6.15 on: what a parent is told, though its parent is another one. (linux/pidfd.h, which older systems' headers lack.) */
static gboolean ends_status(int process, int *status)
{
	struct { guint64 mask, group; guint32 who[11]; gint32 status; } info = { .mask = 1 << 3 };      /* PIDFD_INFO_EXIT */
	G_STATIC_ASSERT(sizeof info == 64);
	if (process < 0 || ioctl(process, _IOWR(0xFF, 11, info), &info) || !(info.mask & 1 << 3))      /* PIDFD_GET_INFO */
		return FALSE;
	*status = info.status;
	return TRUE;
}

/* What the page's process has written, a line at a time, if it looks like it. */
static void ends_words(GString *to, int file)
{
	char s[8192];
	ssize_t n = file < 0 ? 0 : pread(file, s, sizeof s - 1, 0);
	s[MAX(n, 0)] = '\0';
	g_auto(GStrv) lines = g_strsplit(s, "\n", 100);
	for (char **l = lines; *l; l++) {
		if (!**l || strlen(*l) > 110 || to->len + strlen(*l) > ENDS_LONGEST - 500)
			continue;
		static const char *const known[] = { "signal: ", "exit: ", "after: ", "nip: ", "lr: ", "ctr: ", "wanted: ", "r1: ", "#" };
		gboolean one = FALSE;
		for (guint i = 0; i < G_N_ELEMENTS(known); i++)
			one |= g_str_has_prefix(*l, known[i]);
		if (!one)
			continue;
		for (char *c = *l; *c; c++)
			if (!g_ascii_isalnum(*c) && !strchr(" .,+#()_:-'", *c))
				*c = '?';
		g_string_append_printf(to, "%s\n", *l);
	}
}

static char *ends_engine(void)
{
	GString *s = g_string_new(NULL);
	GDir *d = g_dir_open(ENDS_PACKAGES, 0, NULL);
	const char *name;
	while (d && (name = g_dir_read_name(d)))
		if (g_str_has_prefix(name, "webkit-gtk-"))
			g_string_append_printf(s, "%s%s", s->len ? " or " : "", name);
	if (d)
		g_dir_close(d);
	if (!s->len)
		g_string_printf(s, "webkit %u.%u.%u", webkit_get_major_version(), webkit_get_minor_version(), webkit_get_micro_version());
	return g_string_free(s, FALSE);
}

static void ends_keep(const char *path, const char *one)
{
	g_autofree char *old = NULL, *dir = g_path_get_dirname(path);
	const char *from = "";
	g_autoptr(GError) err = NULL;
	if (g_file_get_contents(path, &old, NULL, NULL)) {
		int n = 0;
		for (const char *p = old + strlen(old); n < ENDS_KEPT - 1 && p > old; )      /* back to the start of the 19th from the end */
			if ((--p == old || p[-1] == '\n') && g_str_has_prefix(p, "== "))
				from = p, n++;
		if (strlen(from) > (ENDS_KEPT - 1) * ENDS_LONGEST)      /* (somebody else's) */
			from = "";
	}
	g_autofree char *all = g_strconcat(from, one, NULL);
	g_mkdir_with_parents(dir, 0700);
	if (!g_file_set_contents_full(path, all, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, &err))
		g_warning("%s", err->message);
	else
		g_chmod(path, 0600);
}

static gboolean ends_write(gpointer data)
{
	PageEnd *e = data;
	int status = 0;
	g_autoptr(GDateTime) at = g_date_time_new_from_unix_local(e->at);
	g_autofree char *when = g_date_time_format(at, "%Y-%m-%d %H:%M:%S"), *engine = ends_engine(), *path = ends_path();
	g_autoptr(GString) one = g_string_new(NULL), said = g_string_new(NULL);
	gboolean known = ends_status(e->process, &status);
	ends_words(said, e->words);
	g_string_append_printf(one, "== %s a page's process ended by itself\nengine: %s, %s\n", when, engine, e->why);
	if (known && WIFSIGNALED(status))
		g_string_append_printf(one, "kernel: ended by signal %d\n", WTERMSIG(status));
	else if (known)
		g_string_append_printf(one, "kernel: it ended itself, with %d\n", WEXITSTATUS(status));
	else
		g_string_append(one, "kernel: not known how it ended\n");
	if (!said->len)
		g_string_append(one, known && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL ?
				"page: no last word, so it came from outside (somebody, the kernel, or WebKit over a message it couldn't read)\n" : "page: no last word\n");
	g_string_append(one, said->str);
	ends_keep(path, one->str);
	if (e->counted && known && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL && e->words >= 0 && !said->len && !e->memory) {
		g_autofree char *settings = settings_path();
		if (compiler_acquitted(settings)) {
			apply_jit(jit_wanted());
			settings_show();
		}
	}
	return G_SOURCE_REMOVE;
}

/* WebKit says that it has ended; ours: standstill.h did it; kernels: the kernel did, for want of memory. */
static PageEnd *ends_note(WebKitWebView *v, WebKitWebProcessTerminationReason why, gboolean ours, gboolean kernels)
{
	PageEnd *e = g_object_steal_data(G_OBJECT(v), "end");
	if (!e)
		e = end_new(0);
	if (e->noted) {      /* (by another tab of the same process) */
		end_unref(e);
		return NULL;
	}
	e->noted = TRUE;
	e->memory = ours || kernels || why == WEBKIT_WEB_PROCESS_EXCEEDED_MEMORY_LIMIT;
	e->at = g_get_real_time() / G_USEC_PER_SEC;
	e->why = g_strdup_printf("compiler %s\nwindow: %s%s", e->compiler, why == WEBKIT_WEB_PROCESS_EXCEEDED_MEMORY_LIMIT ? "WebKit says too much memory" : "WebKit says crashed",
				 ours ? ", the Browser ended it for want of memory" : kernels ? ", the kernel ended something for want of memory" : "");
	g_timeout_add_full(G_PRIORITY_LOW, ENDS_WAIT, ends_write, e, end_unref);
	return e;
}

static void ends_counted(PageEnd *e)
{
	e->counted = TRUE;
	compiler.counted++;
}
