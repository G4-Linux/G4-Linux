/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-polkit-agent: G4 Linux's password prompt for administrators' tasks, in place of
 * polkit-gnome's. When a program asks polkit for something only an administrator
 * may do (Software Update, the App Store, `pkexec`), polkit asks the session's agent,
 * and this asks the person:
 *
 *   [padlock]  Software Update wants to make changes.
 *              Enter your password to allow this.
 *
 *              User Name:  Aroha Ngata          (a choice, if polkit offers several)
 *               Password:  ••••••••
 *                                               [Cancel]  [OK]
 *
 * It runs all session long, so it is small: GLib, GIO and polkit-agent-1, and no GTK.
 * The window is another program, g4-polkit-dialog, started for each request and gone
 * once it's answered: GTK, its fonts and its theme are in memory only while someone is
 * being asked (on a G4, some 3 MB here instead of 18-20 MB all session).
 *
 * The two talk over the dialog's standard input and output, pipes only they hold: this
 * tells it what to show, it says what was typed (talk.h). The password goes on to
 * polkit's own helper (polkit-agent-helper-1, which runs PAM as root) through
 * polkit-agent-1, and is wiped here once it's sent. Requests come one at a time; others
 * wait their turn.
 *
 * g4-session starts it once per session (and again if it stops). */
#define _GNU_SOURCE
#define POLKIT_AGENT_I_KNOW_API_IS_SUBJECT_TO_CHANGE
#include <polkitagent/polkitagent.h>
#include <glib-unix.h>
#include <errno.h>
#include <grp.h>
#include <limits.h>
#include <pwd.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "talk.h"

#define VERSION "2"
#ifndef DIALOG
#define DIALOG "/usr/libexec/g4-polkit-dialog"
#endif

/* ---- Who's asking ---- */

/* The programs G4 Linux runs through pkexec, by the name people know them by. */
static const struct { const char *exe, *name; } PROGRAMS[] = {
	{"g4-update", "Software Update"}, {"g4-power", "Energy Saver"}, {"g4-help-stop", "Help"},
	{"g4-install", "Install G4 Linux"}, {"g4-wifi-firmware", "Wi-Fi"}, {"g4-activity-signal", "Activity Monitor"},
	{"g4-backup", "Backups"},
};
/* And the programs that ask, where their windows don't say. */
static const struct { const char *exe, *name; } CALLERS[] = {
	{"g4-store", "App Store"}, {"g4-shell", "G4 Linux"}, {"g4-files", "Files"}, {"g4-terminal", "Terminal"},
	{"g4-music", "Music"}, {"g4-text", "Text"}, {"g4-pictures", "Pictures"}, {"g4-sysinfo", "System Information"},
	{"g4-welcome", "G4 Linux"}, {"xterm", "Terminal"}, {"gvfsd", "Files"}, {"udisksctl", "Files"},
	{"g4-activity", "Activity Monitor"}, {"g4-diskutil", "Disk Utility"},
	{"g4-backups", "Backups"},
};
/* Go past these to whatever started them. */
static const char *PASS_THROUGH[] = {"sh", "bash", "dash", "zsh", "env", "pkexec", "sudo", "python3", "perl", "busybox", "timeout", NULL};

/* Could only an administrator have put a program there? (It, and every folder down to it, are
 * root's, and no one else's to write.) A program's name is believed only then: anyone can call
 * their own "g4-update". */
static gboolean trusted(const char *path)
{
	char real[PATH_MAX];
	struct stat st;
	if (!path || path[0] != '/')
		return FALSE;
	/* (Not there any more, replaced by an update as it ran, say: its folder's word, then.) */
	if (!realpath(path, real)) {
		g_autofree char *dir = g_path_get_dirname(path);
		if (!realpath(dir, real))
			return FALSE;
	}
	for (;;) {
		if (stat(real, &st) < 0 || st.st_uid != 0 || (st.st_mode & 022))
			return FALSE;
		if (!strcmp(real, "/"))
			return TRUE;
		char *slash = strrchr(real, '/');
		slash[slash == real] = 0;
	}
}

/* The script an interpreter runs ("python3 /home/x/thing.py"), or NULL ("sh -c ..."). */
static char *script_of(pid_t pid)
{
	g_autofree char *path = g_strdup_printf("/proc/%d/cmdline", (int)pid), *cmd = NULL;
	gsize len = 0;
	if (!g_file_get_contents(path, &cmd, &len, NULL) || !len)
		return NULL;
	const char *a = cmd + strlen(cmd) + 1;
	if (a >= cmd + len || !*a || *a == '-')
		return NULL;
	if (*a == '/')
		return g_strdup(a);
	g_autofree char *link = g_strdup_printf("/proc/%d/cwd", (int)pid), *cwd = g_file_read_link(link, NULL);
	g_autofree char *full = cwd ? g_build_filename(cwd, a, NULL) : NULL;
	return full && g_file_test(full, G_FILE_TEST_EXISTS) ? g_steal_pointer(&full) : NULL;
}

/* The program a process runs: its whole path. */
static char *exe_of(pid_t pid)
{
	g_autofree char *link = g_strdup_printf("/proc/%d/exe", (int)pid);
	g_autofree char *exe = g_file_read_link(link, NULL);
	if (!exe)
		return NULL;
	char *del = strstr(exe, " (deleted)");
	if (del)
		*del = 0;
	return g_steal_pointer(&exe);
}

static pid_t parent_of(pid_t pid)
{
	g_autofree char *path = g_strdup_printf("/proc/%d/stat", (int)pid), *stat = NULL;
	if (!g_file_get_contents(path, &stat, NULL, NULL))
		return 0;
	char *p = strrchr(stat, ')');
	int ppid = 0;
	return p && sscanf(p + 2, "%*c %d", &ppid) == 1 ? ppid : 0;
}

/* A program's name from its menu entry: the .desktop file whose command it is. (Not the
 * person's own entries: any program of theirs can write those.) */
static char *desktop_name(const char *exe)
{
	const char *const *dirs = g_get_system_data_dirs();
	g_autoptr(GPtrArray) places = g_ptr_array_new_with_free_func(g_free);
	for (int i = 0; dirs[i]; i++)
		g_ptr_array_add(places, g_build_filename(dirs[i], "applications", NULL));
	g_ptr_array_add(places, g_strdup("/Applications"));
	for (guint i = 0; i < places->len; i++) {
		if (!trusted(places->pdata[i]))
			continue;
		g_autoptr(GDir) d = g_dir_open(places->pdata[i], 0, NULL);
		for (const char *n; d && (n = g_dir_read_name(d));) {
			if (!g_str_has_suffix(n, ".desktop"))
				continue;
			g_autofree char *f = g_build_filename(places->pdata[i], n, NULL);
			g_autoptr(GKeyFile) k = g_key_file_new();
			if (!g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL))
				continue;
			g_autofree char *cmd = g_key_file_get_string(k, "Desktop Entry", "Exec", NULL);
			g_auto(GStrv) words = cmd ? g_strsplit(cmd, " ", 2) : NULL;
			g_autofree char *base = words && words[0] ? g_path_get_basename(words[0]) : NULL;
			if (base && !strcmp(base, exe))
				return g_key_file_get_locale_string(k, "Desktop Entry", "Name", NULL, NULL);
		}
	}
	return NULL;
}

static const char *known(const char *exe, gboolean program)
{
	if (program) {
		for (guint i = 0; i < G_N_ELEMENTS(PROGRAMS); i++)
			if (!strcmp(exe, PROGRAMS[i].exe))
				return PROGRAMS[i].name;
		return NULL;
	}
	for (guint i = 0; i < G_N_ELEMENTS(CALLERS); i++)
		if (!strcmp(exe, CALLERS[i].exe))
			return CALLERS[i].name;
	return NULL;
}

/* What pkexec is to run, its whole path: pkexec's own word ("program", which polkit takes only
 * from root), else polkit's message ("...to run `/usr/bin/g4-update --yes' as the super user"). */
static char *pkexec_program(PolkitDetails *details, const char *message)
{
	const char *program = details ? polkit_details_lookup(details, "program") : NULL;
	if (program && *program)
		return g_strdup(program);
	const char *q = message ? strchr(message, '`') : NULL;
	return q && q[1] ? g_strndup(q + 1, strcspn(q + 1, " '")) : NULL;
}

/* The name for a program at PATH: its whole path where its name can't be believed. */
static char *name_for(const char *path, gboolean program)
{
	g_autofree char *base = g_path_get_basename(path);
	if (!trusted(path))
		return g_strdup_printf("“%s”", path);
	const char *name = known(base, program);
	return name ? g_strdup(name) : program ? NULL : desktop_name(base);
}

/* polkit's own words, for under the heading. For what pkexec runs they're "Authentication is needed to run `/usr/bin/g4-update --yes' as the super
 * user": NULL where the heading names that program already. */
static char *words_for(const char *action, PolkitDetails *details, const char *message)
{
	g_autofree char *run = !g_strcmp0(action, "org.freedesktop.policykit.exec") ? pkexec_program(details, message) : NULL;
	g_autofree char *base = run ? g_path_get_basename(run) : NULL;
	return base && trusted(run) && known(base, TRUE) ? NULL : g_strdup(message);
}

/* The name the heading uses: a program G4 Linux knows; else the program that asked
 * (past any shell it ran through); else what pkexec is to run; else "A program". */
static char *who_asks(const char *action, PolkitDetails *details, const char *message)
{
	g_autofree char *run = !g_strcmp0(action, "org.freedesktop.policykit.exec") ? pkexec_program(details, message) : NULL;
	char *name = run ? name_for(run, TRUE) : NULL;
	if (name)
		return name;
	const char *pid_s = details ? polkit_details_lookup(details, "polkit.subject-pid") : NULL;
	pid_t pid = pid_s ? (pid_t)atoi(pid_s) : 0;
	for (int depth = 0; pid > 1 && depth < 6; depth++, pid = parent_of(pid)) {
		g_autofree char *exe = exe_of(pid), *base = exe ? g_path_get_basename(exe) : NULL;
		if (!exe)
			break;
		if (trusted(exe) && (g_strv_contains(PASS_THROUGH, base) || g_str_has_prefix(base, "python"))) {
			g_autofree char *script = script_of(pid);
			if (script && strcmp(base, "pkexec") && strcmp(base, "sudo") && (name = name_for(script, FALSE)))
				return name;
			continue;
		}
		if ((name = name_for(exe, FALSE)))
			return name;
		break;
	}
	if (run) {              /* a program with no name of its own: its command */
		g_autofree char *base = g_path_get_basename(run);
		return g_strdup_printf("“%s”", base);
	}
	return g_strdup("A program");
}

/* ---- The people who may answer ---- */

typedef struct {
	PolkitIdentity *id;
	char *login, *name;
	uid_t uid;
} Person;

static void person_free(Person *p)
{
	g_object_unref(p->id);
	g_free(p->login);
	g_free(p->name);
	g_free(p);
}

static void add_person(GPtrArray *people, uid_t uid)
{
	for (guint i = 0; i < people->len; i++)
		if (((Person *)people->pdata[i])->uid == uid)
			return;
	struct passwd *pw = getpwuid(uid);
	if (!pw)
		return;
	Person *p = g_new0(Person, 1);
	p->id = polkit_unix_user_new(uid);
	p->uid = uid;
	p->login = g_strdup(pw->pw_name);
	g_auto(GStrv) gecos = g_strsplit(pw->pw_gecos ? pw->pw_gecos : "", ",", 2);
	p->name = g_strdup(gecos[0] && *gecos[0] ? gecos[0] : pw->pw_name);
	g_ptr_array_add(people, p);
}

/* Users as given; groups (polkit usually expands them itself) by their members. */
static GPtrArray *people_from(GList *identities)
{
	GPtrArray *people = g_ptr_array_new_with_free_func((GDestroyNotify)person_free);
	for (GList *l = identities; l; l = l->next) {
		if (POLKIT_IS_UNIX_USER(l->data)) {
			add_person(people, polkit_unix_user_get_uid(POLKIT_UNIX_USER(l->data)));
		} else if (POLKIT_IS_UNIX_GROUP(l->data)) {
			struct group *g = getgrgid(polkit_unix_group_get_gid(POLKIT_UNIX_GROUP(l->data)));
			for (char **m = g ? g->gr_mem : NULL; m && *m; m++) {
				struct passwd *pw = getpwnam(*m);
				if (pw)
					add_person(people, pw->pw_uid);
			}
		}
	}
	/* The person at the Mac first, if they may answer; root last. */
	for (guint i = 0; i < people->len; i++)
		if (((Person *)people->pdata[i])->uid == getuid() && i) {
			gpointer me = people->pdata[i];
			memmove(people->pdata + 1, people->pdata, i * sizeof(gpointer));
			people->pdata[0] = me;
		}
	return people;
}

/* ---- A request ---- */

typedef struct {
	GTask *task;
	char *cookie, *message, *icon, *program;
	GPtrArray *people;
	GCancellable *cancellable;
	gulong cancel_id;
	guint cancel_idle;      /* the program has stopped asking: finish() is on its way */
	PolkitAgentSession *session;
	char *typed;            /* the password, until the helper asks for it */
	gboolean finished;
	int tries;
	/* The dialog: its process, the pipe to it and the one from it. */
	GPid dialog;
	int to, from;
	guint from_watch;
	char in[4096];          /* what it has said, not yet a whole line (wiped as it goes) */
	size_t in_len;
} Request;

static GQueue waiting = G_QUEUE_INIT;
static Request *current;

static void request_next(void);

static void wipe(char **s)
{
	if (*s) {
		explicit_bzero(*s, strlen(*s));
		g_free(*s);
		*s = NULL;
	}
}

static void session_drop(Request *r)
{
	if (!r->session)
		return;
	g_signal_handlers_disconnect_by_data(r->session, r);
	polkit_agent_session_cancel(r->session);
	g_object_unref(r->session);
	r->session = NULL;
}

/* The dialog: told to go (its pipe closed; and SIGTERM, should it not). */
static void dialog_close(Request *r)
{
	if (r->from_watch)
		g_source_remove(r->from_watch);
	r->from_watch = 0;
	if (r->to >= 0)
		close(r->to);
	if (r->from >= 0)
		close(r->from);
	r->to = r->from = -1;
	if (r->dialog)
		kill(r->dialog, SIGTERM);
	r->dialog = 0;
	explicit_bzero(r->in, sizeof r->in);
	r->in_len = 0;
}

/* Done, one way or the other: answer polkit, close the window, and on to the next. */
static void finish(Request *r, gboolean ok, const char *why)
{
	if (r->finished)
		return;
	r->finished = TRUE;
	wipe(&r->typed);
	session_drop(r);
	if (r->cancel_id)
		g_cancellable_disconnect(r->cancellable, r->cancel_id);
	r->cancel_id = 0;
	if (r->cancel_idle)
		g_source_remove(r->cancel_idle);
	r->cancel_idle = 0;
	dialog_close(r);
	if (ok)
		g_task_return_boolean(r->task, TRUE);
	else
		g_task_return_new_error(r->task, POLKIT_ERROR, POLKIT_ERROR_CANCELLED, "%s", why ? why : "Cancelled");
	g_object_unref(r->task);
	g_ptr_array_unref(r->people);
	g_free(r->cookie);
	g_free(r->message);
	g_free(r->icon);
	g_free(r->program);
	if (r->cancellable)
		g_object_unref(r->cancellable);
	gboolean was_current = r == current;
	if (!was_current)
		g_queue_remove(&waiting, r);
	g_free(r);
	if (was_current) {
		current = NULL;
		request_next();
	}
}

static gboolean cancelled_idle(gpointer u)
{
	Request *r = u;
	r->cancel_idle = 0;
	finish(r, FALSE, "The program that asked has stopped asking");
	return G_SOURCE_REMOVE;
}

static void on_cancelled(GCancellable *c, gpointer u)
{
	(void)c;
	Request *r = u;
	if (!r->cancel_idle)
		r->cancel_idle = g_idle_add(cancelled_idle, r);
}

/* ---- Talking to polkit's helper ---- */

static void on_request(PolkitAgentSession *s, const char *prompt, gboolean echo, gpointer u)
{
	Request *r = u;
	if (r->typed) {
		polkit_agent_session_response(s, r->typed);
		wipe(&r->typed);
		return;
	}
	/* A second question (a code, a new password): asked in the same field. */
	talk_send(r->to, echo ? "prompt-shown" : "prompt", prompt);
}

static void on_show_error(PolkitAgentSession *s, const char *text, gpointer u)
{
	(void)s;
	talk_send(((Request *)u)->to, "error", text);
}

static void on_show_info(PolkitAgentSession *s, const char *text, gpointer u)
{
	(void)s;
	talk_send(((Request *)u)->to, "note", text);
}

static void on_completed(PolkitAgentSession *s, gboolean gained, gpointer u)
{
	(void)s;
	Request *r = u;
	session_drop(r);
	if (gained) {
		finish(r, TRUE, NULL);
		return;
	}
	r->tries++;
	talk_send(r->to, "wrong", NULL);       /* (the dialog shakes its head, and asks again) */
}

/* ---- What the dialog says ---- */

/* "answer N PASSWORD": OK, with person N and PASSWORD (in base64). */
static void answer(Request *r, char *line)
{
	char *sp = strchr(line, ' ');
	if (!sp)
		return;
	*sp = 0;
	int n = atoi(line);
	char *pass = sp + 1;
	gsize len = 0;
	g_base64_decode_inplace(pass, &len);
	pass[len] = 0;
	if (memchr(pass, 0, len)) {             /* (no NUL can be in a password) */
		explicit_bzero(pass, len);
		return;
	}
	wipe(&r->typed);
	r->typed = g_strndup(pass, len);
	explicit_bzero(pass, len);
	if (r->session) {
		/* Answering a second question. */
		polkit_agent_session_response(r->session, r->typed);
		wipe(&r->typed);
		return;
	}
	Person *p = r->people->pdata[n >= 0 && (guint)n < r->people->len ? n : 0];
	r->session = polkit_agent_session_new(p->id, r->cookie);
	g_signal_connect(r->session, "request", G_CALLBACK(on_request), r);
	g_signal_connect(r->session, "show-error", G_CALLBACK(on_show_error), r);
	g_signal_connect(r->session, "show-info", G_CALLBACK(on_show_info), r);
	g_signal_connect(r->session, "completed", G_CALLBACK(on_completed), r);
	polkit_agent_session_initiate(r->session);
}

/* Lines from the dialog, read straight into r->in (no copies left in buffers). */
static gboolean on_dialog_said(int fd, GIOCondition cond, gpointer u)
{
	(void)cond;
	Request *r = u;
	ssize_t n = read(fd, r->in + r->in_len, sizeof r->in - 1 - r->in_len);
	if (n <= 0) {
		if (n < 0 && errno == EINTR)
			return G_SOURCE_CONTINUE;
		/* It has gone (closed, or crashed): as Cancel. */
		r->from_watch = 0;
		finish(r, FALSE, "Authentication dialog was dismissed by the user");
		return G_SOURCE_REMOVE;
	}
	r->in_len += n;
	char *nl;
	while (!r->finished && (nl = memchr(r->in, '\n', r->in_len))) {
		*nl = 0;
		size_t used = nl - r->in + 1;
		if (!strcmp(r->in, "cancel")) {
			finish(r, FALSE, "Authentication dialog was dismissed by the user");
			return G_SOURCE_REMOVE;         /* (finish removed this watch and freed r) */
		}
		if (!strncmp(r->in, "answer ", 7))
			answer(r, r->in + 7);
		explicit_bzero(r->in, used);
		memmove(r->in, r->in + used, r->in_len - used);
		r->in_len -= used;
		explicit_bzero(r->in + r->in_len, used);
	}
	if (r->in_len >= sizeof r->in - 1) {    /* a line that long is nothing the dialog sends */
		finish(r, FALSE, "The password prompt said something it shouldn't");
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

/* The dialog quit (or was killed). */
static void on_dialog_gone(GPid pid, gint status, gpointer u)
{
	(void)status;
	(void)u;
	g_spawn_close_pid(pid);
	if (current && current->dialog == pid) {
		current->dialog = 0;
		finish(current, FALSE, "Authentication dialog was dismissed by the user");
	}
}

/* The window, as its own program: told who asks, why, and who may answer. */
static gboolean show_request(Request *r)
{
	char *argv[] = {DIALOG, NULL};
	GError *e = NULL;
	if (!g_spawn_async_with_pipes(NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_CLOEXEC_PIPES, NULL, NULL,
				      &r->dialog, &r->to, &r->from, NULL, &e)) {
		g_printerr("g4-polkit-agent: can't show the password prompt (%s): %s\n", DIALOG, e->message);
		g_error_free(e);
		r->dialog = 0;
		return FALSE;
	}
	g_child_watch_add(r->dialog, on_dialog_gone, NULL);
	r->from_watch = g_unix_fd_add(r->from, G_IO_IN | G_IO_HUP | G_IO_ERR, on_dialog_said, r);
	talk_send(r->to, "program", r->program);
	talk_send(r->to, "message", r->message);
	talk_send(r->to, "icon", r->icon);
	for (guint i = 0; i < r->people->len; i++) {
		Person *p = r->people->pdata[i];
		/* As shown: the name; with the login too where there's a choice to make. */
		g_autofree char *item = r->people->len > 1 && strcmp(p->name, p->login) ? g_strdup_printf("%s (%s)", p->name, p->login)
										     : g_strdup(p->name);
		talk_send(r->to, "person", item);
	}
	talk_send(r->to, "show", NULL);
	return TRUE;
}

static void request_next(void)
{
	while (!current && !g_queue_is_empty(&waiting)) {
		current = g_queue_pop_head(&waiting);
		if (!show_request(current))
			finish(current, FALSE, "The password prompt couldn't be shown");
	}
}

/* ---- polkit's listener ---- */

typedef struct { PolkitAgentListener parent; } G4Listener;
typedef struct { PolkitAgentListenerClass parent_class; } G4ListenerClass;
G_DEFINE_TYPE(G4Listener, g4_listener, POLKIT_AGENT_TYPE_LISTENER)

static void initiate(PolkitAgentListener *l, const gchar *action_id, const gchar *message, const gchar *icon_name,
		     PolkitDetails *details, const gchar *cookie, GList *identities, GCancellable *cancellable,
		     GAsyncReadyCallback callback, gpointer data)
{
	GTask *task = g_task_new(l, cancellable, callback, data);
	if (g_getenv("G4_POLKIT_DEBUG")) {
		g_auto(GStrv) keys = details ? polkit_details_get_keys(details) : NULL;
		g_printerr("g4-polkit-agent: %s, \"%s\"\n", action_id, message);
		for (char **k = keys; k && *k; k++)
			g_printerr("  %s = %s\n", *k, polkit_details_lookup(details, *k));
	}
	GPtrArray *people = people_from(identities);
	if (!people->len) {
		g_ptr_array_unref(people);
		g_task_return_new_error(task, POLKIT_ERROR, POLKIT_ERROR_FAILED, "No one here may allow %s", action_id);
		g_object_unref(task);
		return;
	}
	Request *r = g_new0(Request, 1);
	r->task = task;
	r->people = people;
	r->cookie = g_strdup(cookie);
	r->message = words_for(action_id, details, message);
	r->icon = g_strdup(icon_name);
	r->program = who_asks(action_id, details, message);
	r->to = r->from = -1;
	if (cancellable) {
		r->cancellable = g_object_ref(cancellable);
		r->cancel_id = g_cancellable_connect(cancellable, G_CALLBACK(on_cancelled), r, NULL);
	}
	g_queue_push_tail(&waiting, r);
	request_next();
}

static gboolean initiate_finish(PolkitAgentListener *l, GAsyncResult *res, GError **error)
{
	(void)l;
	return g_task_propagate_boolean(G_TASK(res), error);
}

static void g4_listener_init(G4Listener *l) { (void)l; }

static void g4_listener_class_init(G4ListenerClass *c)
{
	PolkitAgentListenerClass *lc = POLKIT_AGENT_LISTENER_CLASS(c);
	lc->initiate_authentication = initiate;
	lc->initiate_authentication_finish = initiate_finish;
}

/* ---- Being the session's prompt ---- */

/* On a slow disc or a busy disk polkit can take longer to start than D-Bus waits (25 seconds). It's
 * asked for again, less and less often; then nothing runs, and its name appearing on the bus (the
 * first program that needs it starts it) is what brings us in. */
static struct {
	PolkitSubject *subject;
	PolkitAgentListener *listener;
	gpointer handle;
	guint again, watch;
	guint tries;
} reg;

static gboolean be_prompt(gpointer u);

static void polkit_there(GDBusConnection *c, const char *name, const char *owner, gpointer u)
{
	(void)c; (void)name; (void)owner; (void)u;
	if (reg.handle)
		return;
	if (reg.again)
		g_source_remove(reg.again);
	reg.again = g_idle_add(be_prompt, NULL);
}

static gboolean be_prompt(gpointer u)
{
	static const guint wait[] = {5, 15, 30, 60, 60, 60, 60, 60};
	(void)u;
	g_autoptr(GError) err = NULL;
	reg.again = 0;
	reg.handle = polkit_agent_listener_register(reg.listener, POLKIT_AGENT_REGISTER_FLAGS_NONE, reg.subject,
						    "/org/g4linux/PolicyKit1/AuthenticationAgent", NULL, &err);
	if (reg.handle) {
		if (reg.tries)
			g_printerr("g4-polkit-agent: the session's password prompt now\n");
		if (reg.watch)
			g_bus_unwatch_name(reg.watch);
		reg.watch = 0;
		return G_SOURCE_REMOVE;
	}
	if (!reg.tries)
		g_printerr("g4-polkit-agent: not the session's password prompt yet, trying again: %s\n", err ? err->message : "?");
	if (!reg.watch)
		reg.watch = g_bus_watch_name(G_BUS_TYPE_SYSTEM, "org.freedesktop.PolicyKit1", G_BUS_NAME_WATCHER_FLAGS_NONE,
					     polkit_there, NULL, NULL, NULL);
	if (reg.tries < G_N_ELEMENTS(wait))
		reg.again = g_timeout_add_seconds(wait[reg.tries], be_prompt, NULL);
	reg.tries++;
	return G_SOURCE_REMOVE;
}

int main(int argc, char **argv)
{
	gboolean idle = FALSE;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--version")) {
			printf("g4-polkit-agent %s, for G4 Linux\n", VERSION);
			return 0;
		}
		/* For measuring its size beside the session's own agent: everything it loads
		 * and its connection to polkit, but not registered, so it asks no one anything. */
		idle |= !strcmp(argv[i], "--idle");
	}
	g_set_prgname("g4-polkit-agent");
	signal(SIGPIPE, SIG_IGN);               /* (a dialog that has gone: its pipe says so) */
	if (idle) {
		g_autoptr(PolkitAuthority) a = polkit_authority_get_sync(NULL, NULL);
		g_main_loop_run(g_main_loop_new(NULL, FALSE));
		return 0;
	}

	g_autoptr(GError) err = NULL;
	reg.subject = polkit_unix_session_new_for_process_sync(getpid(), NULL, &err);
	if (!reg.subject) {
		g_printerr("g4-polkit-agent: this isn't in a login session (%s)\n", err ? err->message : "no session");
		return 1;
	}
	reg.listener = g_object_new(g4_listener_get_type(), NULL);
	be_prompt(NULL);
	GMainLoop *loop = g_main_loop_new(NULL, FALSE);
	g_main_loop_run(loop);
	polkit_agent_listener_unregister(reg.handle);
	g_object_unref(reg.listener);
	g_object_unref(reg.subject);
	return 0;
}
