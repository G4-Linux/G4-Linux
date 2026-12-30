/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * lastwords.h: what a program said before it ended.
 *
 * Programs started from the Dock, Launchpad, Search and the menus had their error messages thrown away, so when one
 * closed by itself there was nothing to go by. Now the last 64 KB of them are kept, for each program, in
 * ~/.cache/g4linux/last-words/NAME, which only its owner can read. Each start of the program begins anew.
 *
 * A program's stderr is a pipe that the shell reads: no process more, and a program that says nothing costs a file
 * descriptor, no memory to speak of and no write to the disk. What's said is held here, never more than twice 64 KB,
 * and written when the program ends; while it runs, two seconds after its first words and then once a minute at most.
 *
 * It must never stand in the program's way. So its end of the pipe is one that can also read (Linux allows that):
 * then there's always a reader, and if the shell ends before the program, writing doesn't kill it (SIGPIPE). And it
 * doesn't wait: with the pipe full, because the shell has ended or the program says more than 256 KB in a tenth
 * of a second, the words are lost and the program goes on.
 *
 * Included by g4-shell.c before run(), and by scripts/tests/last-words.py. GLib only.
 */
#include <errno.h>
#include <fcntl.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

#define WORDS_MAX (64 * 1024)
#define WORDS_PIPE (256 * 1024)
#define WORDS_REST 100          /* ms between two looks at a program that talks on */
#ifndef WORDS_SOON
#define WORDS_SOON 2            /* seconds */
#define WORDS_LATER 60
#endif

typedef struct {
	char *file;
	GString *said;          /* NULL: nothing yet */
	int open;               /* copies of the program still running */
	guint save;             /* the timer that writes the file */
	gboolean saved;         /* written once already since the start */
} Words;

typedef struct { Words *w; int fd; } WordsPipe;

static GHashTable *words_all;   /* name -> Words */

/* The program in a command: its name without the folder, past "exec", "env", settings (LANG=C) and an interpreter
 * ("python3 /usr/bin/thing.py" is thing.py). NULL if there's none that can name a file. */
static char *words_name(const char *cmd)
{
	const char *last = NULL;
	for (const char *e = cmd; (e = strstr(e, "exec ")); e += 5)
		if (e == cmd || e[-1] == ' ')
			last = e + 5;
	g_auto(GStrv) argv = NULL;
	if (!g_shell_parse_argv(last ? last : cmd, NULL, &argv, NULL))
		return NULL;
	const char *name = NULL;
	for (char **a = argv; *a; a++) {
		g_autofree char *base = g_path_get_basename(*a);
		if (!strcmp(base, "env") || **a == '-' || (strchr(*a, '=') && **a != '/'))
			continue;
		name = strrchr(*a, '/') ? strrchr(*a, '/') + 1 : *a;
		if (!g_str_has_prefix(base, "python") && !g_str_has_prefix(base, "perl"))
			break;
	}
	if (!name || !g_ascii_isalnum(*name) || strlen(name) > 64)
		return NULL;
	for (const char *c = name; *c; c++)
		if (!g_ascii_isalnum(*c) && !strchr("._+-", *c))
			return NULL;
	return g_strdup(name);
}

/* The file, whole and in one step; not waited for on the disk. */
static void words_write(Words *w)
{
	g_clear_handle_id(&w->save, g_source_remove);
	if (!w->said || !w->said->len)
		return;
	g_autofree char *dir = g_path_get_dirname(w->file), *tmp = g_strconcat(dir, "/.new", NULL);
	/* (from the start of a line, where some has been left out) */
	const char *from = w->said->str;
	gsize len = w->said->len;
	if (len > WORDS_MAX) {
		from += len - WORDS_MAX;
		const char *line = memchr(from, '\n', WORDS_MAX - 1);
		from = line ? line + 1 : from;
		len = w->said->len - (gsize)(from - w->said->str);
	}
	g_mkdir_with_parents(dir, 0700);
	g_unlink(tmp);
	int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (fd < 0)
		return;
	gboolean ok = write(fd, from, len) == (gssize)len;
	if (close(fd) || !ok || g_rename(tmp, w->file))
		g_unlink(tmp);
	w->saved = TRUE;
}

static gboolean words_save(gpointer p)
{
	Words *w = p;
	w->save = 0;
	words_write(w);
	return G_SOURCE_REMOVE;
}

static gboolean words_come(int fd, GIOCondition c, gpointer p);

static gboolean words_look(gpointer p)
{
	WordsPipe *wp = p;
	g_unix_fd_add(wp->fd, G_IO_IN | G_IO_HUP | G_IO_ERR, words_come, wp);
	return G_SOURCE_REMOVE;
}

static gboolean words_come(int fd, GIOCondition c, gpointer p)
{
	(void)c;
	WordsPipe *wp = p;
	Words *w = wp->w;
	static char buf[16 * 1024];
	gssize n;
	gboolean some = FALSE;
	/* (at most a pipeful, then the shell's own work) */
	for (int i = 0; i < WORDS_PIPE / (int)sizeof buf && (n = read(fd, buf, sizeof buf)) > 0; i++) {
		if (!w->said)
			w->said = g_string_new(NULL);
		g_string_append_len(w->said, buf, n);
		if (w->said->len > 2 * WORDS_MAX - sizeof buf)
			g_string_erase(w->said, 0, (gssize)(w->said->len - WORDS_MAX));
		some = TRUE;
	}
	if (some && !w->save)
		w->save = g_timeout_add_seconds(w->saved ? WORDS_LATER : WORDS_SOON, words_save, w);
	if (some || (n < 0 && (errno == EAGAIN || errno == EINTR))) {
		g_timeout_add(WORDS_REST, words_look, wp);
		return G_SOURCE_REMOVE;
	}
	/* It has ended, and everything it started. */
	close(fd);
	g_free(wp);
	if (w->save)
		words_write(w);
	if (!--w->open && w->said) {
		g_string_free(w->said, TRUE);
		w->said = NULL;
	}
	return G_SOURCE_REMOVE;
}

/* For a program about to start: what its stderr is to be, to close after starting it. -1: nothing's kept.
 * KEEP: what it said last time stays until it says something now (one started ahead of time: ready.h). */
static int words_begin_as(const char *cmd, gboolean keep)
{
	g_autofree char *name = words_name(cmd);
	int p[2];
	if (!name || pipe2(p, O_CLOEXEC | O_NONBLOCK))
		return -1;
	g_autofree char *again = g_strdup_printf("/proc/self/fd/%d", p[1]);
	int theirs = open(again, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	fcntl(p[1], F_SETPIPE_SZ, WORDS_PIPE);
	close(p[1]);
	if (theirs < 0) {
		close(p[0]);
		return -1;
	}
	if (!words_all)
		words_all = g_hash_table_new(g_str_hash, g_str_equal);
	Words *w = g_hash_table_lookup(words_all, name);
	if (!w) {
		w = g_new0(Words, 1);
		w->file = g_build_filename(g_get_user_cache_dir(), "g4linux", "last-words", name, NULL);
		g_hash_table_insert(words_all, g_steal_pointer(&name), w);
	}
	if (!w->open++) {
		w->saved = FALSE;
		if (!keep)
			g_unlink(w->file);
	}
	WordsPipe *wp = g_new0(WordsPipe, 1);
	wp->w = w;
	wp->fd = p[0];
	words_look(wp);
	return theirs;
}

static int words_begin(const char *cmd) { return words_begin_as(cmd, FALSE); }
static int words_begin_quietly(const char *cmd) __attribute__((unused));
static int words_begin_quietly(const char *cmd) { return words_begin_as(cmd, TRUE); }

/* A command, by the shell (sh), from the home folder. */
static void words_run(const char *cmd)
{
	char *argv[] = {"/bin/sh", "-c", (char *)cmd, NULL};
	int fd = words_begin(cmd);
	g_spawn_async_with_fds(g_get_home_dir(), argv, NULL, G_SPAWN_STDOUT_TO_DEV_NULL | (fd < 0 ? G_SPAWN_STDERR_TO_DEV_NULL : 0),
			       NULL, NULL, NULL, -1, -1, fd, NULL);
	if (fd >= 0)
		close(fd);
}
