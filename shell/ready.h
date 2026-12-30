/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * ready.h: the Dock's programs started ahead of time, their windows drawn and out of sight, so that a click only has
 * to show one (on a PowerBook6,2 Notes took 1032 ms to open, and 25 ms from there).
 *
 * Off unless chosen (g4ready.h). Then, once the Mac has been quiet for some seconds after login, each program in the
 * Dock that can wait (G4_READY) is started, one after another, at nice 19, with G4_WAITING=1: linger.h in the program
 * marks its window, and g4-wm keeps it out of every list. So nothing here shows it as running: no dot, no Quit. The
 * click (or Launchpad, or Search: run()) asks it over the bus to come forward, as a second start would.
 *
 * Files runs all the time (it draws the desktop), so it isn't started: it's asked to make its next window ahead of time,
 * and to let it go ("runs", below). Whether it's used is told by its windows.
 *
 * Only while there's room: 768 MB or more, 600 MB of it to be had, and not on a battery under 20 %. With less than a
 * quarter of the memory left (or 200 MB) those that wait are ended, all of them; and the kernel, short of memory, takes
 * them first (oom_score_adj). The nearer to that, the oftener it's looked at. One that ends by itself while it waits isn't spoken of, and not started again before the next login.
 * One that its owner has used and closed gets another waiting copy later, when it's quiet. One started before its program
 * was updated is ended at the click and started afresh. If g4-shell ends, so do they (SIGUSR1, by the kernel: it
 * ends one that waits, and nothing that has been shown).
 *
 * A program at nice 19 has to come back to 0 when it's shown, which Linux allows only as far as RLIMIT_NICE says:
 * g4-dm sets that at login. Without it nothing is started here: the program would stay slow for good.
 *
 * For the tests, G4_READY_TEST names a file, read at every look: "after N", "tick N" (0: as without a test), "again N" (seconds), "busy 0|1",
 * "battery N".
 */
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include "g4ready.h"

#define READY_AFTER 20          /* seconds after g4-shell has started, before the first */
#define READY_TICK 5            /* between two looks, while one is to be started */
#define READY_WATCH 30          /* ...and while they only wait: is there still room? (READY_TICK, once half of it has gone) */
#define READY_AGAIN 60          /* after a program's end, before its next waiting copy */
#define READY_ROOM 300          /* after they were ended for want of memory */
#define READY_TWICE (600 * 1000)        /* us: the second click of two, on a window that's there already */

enum { R_NONE, R_STARTING, R_WAITING, R_LEAVING, R_ASKED, R_USED };
static const char *const ready_word[] = {"none", "starting", "waiting", "leaving", "asked", "used"};

typedef struct {
	const char *cmd, *id;
	gboolean runs;          /* it runs anyway: no copy is started here, and pid stays 0 */
	gboolean seen;          /* ...and a window of it is in the Dock's list */
	char *path;             /* its object on the bus: /org/g4linux/Notes */
	char *owner;            /* who has its name on the bus: it's running, ours or not */
	guint watch;
	int state;              /* of the copy started here (pid), or R_NONE */
	GPid pid;
	gboolean wanted;        /* clicked while it can't come yet: shown as soon as it can, or started anew */
	gboolean given_up;      /* it ended while it waited: not again until the next login */
	gint64 asked_at;        /* when it was last clicked */
	gint64 not_before;
	struct stat file;       /* the program it was started from */
} Ready;

static Ready ready[G_N_ELEMENTS(G4_READY)];
static guint ready_timer;
static gboolean ready_begun;

static struct { int after, tick, again, busy, battery; gboolean on; } ready_test;

static void ready_test_read(void)
{
	const char *from = g_getenv("G4_READY_TEST");
	g_autofree char *s = NULL;
	ready_test.on = from != NULL;
	ready_test.busy = ready_test.battery = -1;
	ready_test.after = READY_AFTER, ready_test.tick = READY_TICK, ready_test.again = READY_AGAIN;
	if (!from || !g_file_get_contents(from, &s, NULL, NULL))
		return;
	g_auto(GStrv) l = g_strsplit(s, "\n", -1);
	for (char **p = l; *p; p++) {
		sscanf(*p, "after %d", &ready_test.after);
		sscanf(*p, "tick %d", &ready_test.tick);
		sscanf(*p, "again %d", &ready_test.again);
		sscanf(*p, "busy %d", &ready_test.busy);
		sscanf(*p, "battery %d", &ready_test.battery);
	}
}

static void ready_say(Ready *r, const char *what)
{
	if (ready_test.on)
		g_printerr("ready: %s %s\n", r->cmd, what);
}

static void ready_state(Ready *r, int state)
{
	if (r->state != state)
		ready_say(r, ready_word[state]);
	r->state = state;
}

static void ready_look_in(int seconds);
static gboolean ready_look(gpointer u);
static gboolean ready_leave_now(gpointer pid);

/* Is it in the Dock? How far along, or -1. */
static int ready_place(Ready *r)
{
	for (guint i = 0; items && i < items->len; i++)
		if (!g_strcmp0(((Item *)items->pdata[i])->cmd, r->cmd) && ((Item *)items->pdata[i])->pinned)
			return (int)i;
	return -1;
}

static gboolean ready_file(Ready *r, struct stat *st)
{
	g_autofree char *f = g_find_program_in_path(r->cmd);
	return f && !stat(f, st);
}

/* As fast as any other from now on, every thread of it (it's a group of its own), and no first choice for the kernel. */
static void ready_boost(Ready *r)
{
	if (!r->pid)
		return;
	setpriority(PRIO_PGRP, (id_t)r->pid, 0);
	g_autofree char *f = g_strdup_printf("/proc/%d/oom_score_adj", (int)r->pid);
	int fd = open(f, O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		if (write(fd, "0", 1) != 1)
			ready_say(r, "keeps its oom_score_adj");
		close(fd);
	}
}

/* ---- Showing it ---- */

static void ready_shown(GObject *c, GAsyncResult *res, gpointer p)
{
	Ready *r = p;
	g_autoptr(GError) e = NULL;
	g_autoptr(GVariant) v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(c), res, &e);
	if (r->state != R_ASKED)
		return;
	if (v) {
		ready_state(r, R_USED);
		return;
	}
	/* It has gone just now, or doesn't answer: as if it had never been. */
	ready_say(r, "doesn't come");
	if (r->runs) {
		ready_state(r, R_NONE);
		words_run(r->cmd);
		return;
	}
	r->wanted = TRUE;
	if (r->pid)
		kill(r->pid, SIGKILL);          /* (ready_ended starts it anew) */
}

static void ready_ask(Ready *r)
{
	r->wanted = FALSE;
	ready_state(r, R_ASKED);
	g_dbus_connection_call(session_bus(), r->id, r->path, "org.gtk.Application", "Activate", g_variant_new("(a{sv})", NULL),
			       NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START, 10 * 1000, NULL, ready_shown, r);
}

/* A program is to be started: is it one that waits here? Then it comes, or will as soon as it can, and TRUE. */
static gboolean ready_take(const char *cmd)
{
	for (guint i = 0; i < G_N_ELEMENTS(ready); i++) {
		Ready *r = &ready[i];
		if (!r->cmd || strcmp(cmd, r->cmd))
			continue;
		if (r->state == R_NONE || r->state == R_USED)
			return FALSE;
		gboolean again = r->wanted || r->state == R_ASKED;
		r->asked_at = g_get_monotonic_time();
		if (again)
			return TRUE;            /* (the second click of two: it's on its way) */
		ready_boost(r);
		if (r->state == R_WAITING) {
			struct stat now;
			if (r->runs || (ready_file(r, &now) && now.st_ino == r->file.st_ino && now.st_mtime == r->file.st_mtime)) {
				ready_ask(r);
				return TRUE;
			}
			ready_say(r, "is an older one");
			ready_state(r, R_LEAVING);
			kill(r->pid, SIGUSR1);
			g_timeout_add_seconds(2, ready_leave_now, GINT_TO_POINTER(r->pid));     /* (its owner waits) */
		}
		r->wanted = TRUE;
		return TRUE;
	}
	return FALSE;
}

/* Was it on the screen at once, with no time to hop? */
static gboolean ready_at_once(const char *cmd)
{
	for (guint i = 0; i < G_N_ELEMENTS(ready); i++)
		if (ready[i].cmd && !strcmp(cmd, ready[i].cmd))
			return ready[i].state == R_ASKED;
	return FALSE;
}

/* A click in the Dock on a program whose window has only just come up by the click before: the second of a double
 * click, meant to open it. (On a window in front it would put it away.) */
static gboolean ready_second_click(const char *cmd)
{
	for (guint i = 0; cmd && i < G_N_ELEMENTS(ready); i++)
		if (ready[i].cmd && !strcmp(cmd, ready[i].cmd))
			return ready[i].asked_at && g_get_monotonic_time() - ready[i].asked_at < READY_TWICE;
	return FALSE;
}

/* ---- Its beginning and its end ---- */

static void ready_child(gpointer u)
{
	(void)u;
	setpgid(0, 0);
	setpriority(PRIO_PROCESS, 0, 19);
	prctl(PR_SET_PDEATHSIG, SIGUSR1);
	int fd = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		if (write(fd, "900", 3) != 3) {
			/* (then it goes no sooner than another) */
		}
		close(fd);
	}
}

static void ready_ended(GPid pid, int status, gpointer p)
{
	Ready *r = p;
	g_spawn_close_pid(pid);
	if (pid != r->pid)
		return;
	int was = r->state;
	gint64 now = g_get_monotonic_time();
	r->pid = 0;
	r->not_before = MAX(r->not_before, now + ready_test.again * G_USEC_PER_SEC);
	ready_state(r, R_NONE);
	if (r->wanted) {
		/* (clicked, and then it ended: started as any other, its owner waits) */
		r->wanted = FALSE;
		words_run(r->cmd);
	} else if ((was == R_STARTING || was == R_WAITING) && (status != 0 || !r->owner)) {
		/* (With 0, and somebody has its name: its owner had opened it another way, and this one had nothing to do. The
		 * bus may tell of its end later than the kernel does, so the name alone doesn't say.) */
		ready_say(r, "ended by itself: not again");
		r->given_up = TRUE;
	}
	ready_look_in(ready_test.tick);
}

/* One that runs all the time: one of its actions. */
static void ready_tell(Ready *r, const char *action, GAsyncReadyCallback done)
{
	g_dbus_connection_call(session_bus(), r->id, r->path, "org.gtk.Actions", "Activate", g_variant_new("(sava{sv})", action, NULL, NULL),
			       NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START, 30 * 1000, NULL, done, r);
}

static void ready_made(GObject *c, GAsyncResult *res, gpointer p)
{
	Ready *r = p;
	g_autoptr(GVariant) v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(c), res, NULL);
	if (r->state != R_STARTING)
		return;
	ready_state(r, v ? R_WAITING : R_NONE);
	r->not_before = g_get_monotonic_time() + ready_test.again * G_USEC_PER_SEC;
	if (r->wanted) {
		r->wanted = FALSE;
		if (v)
			ready_ask(r);
		else
			words_run(r->cmd);
	}
	ready_look_in(ready_test.tick);
}

static void ready_start(Ready *r)
{
	if (r->runs) {
		ready_state(r, R_STARTING);
		ready_tell(r, "get-ready", ready_made);
		return;
	}
	char *argv[] = {(char *)r->cmd, NULL};
	g_auto(GStrv) env = g_environ_setenv(g_get_environ(), "G4_WAITING", "1", TRUE);
	if (!ready_file(r, &r->file)) {
		r->given_up = TRUE;             /* (not on this Mac) */
		return;
	}
	int fd = words_begin_quietly(r->cmd);
	if (g_spawn_async_with_fds(g_get_home_dir(), argv, env, G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL |
				   (fd < 0 ? G_SPAWN_STDERR_TO_DEV_NULL : 0), ready_child, NULL, &r->pid, -1, -1, fd, NULL)) {
		ready_state(r, R_STARTING);
		g_child_watch_add(r->pid, ready_ended, r);
	} else
		r->given_up = TRUE;
	if (fd >= 0)
		close(fd);
}

static gboolean ready_leave_now(gpointer pid)
{
	for (guint i = 0; i < G_N_ELEMENTS(ready); i++)
		if (ready[i].pid == GPOINTER_TO_INT(pid) && ready[i].state == R_LEAVING)
			kill(ready[i].pid, SIGKILL);
	return G_SOURCE_REMOVE;
}

/* No longer wanted. (SIGUSR1, not SIGTERM: shown a moment ago by a start that didn't come from here, it stays.) */
static void ready_leave(Ready *r)
{
	if (r->state != R_STARTING && r->state != R_WAITING)
		return;
	if (r->wanted)
		return;
	if (r->runs) {
		ready_state(r, R_NONE);
		ready_tell(r, "let-go", NULL);
		return;
	}
	ready_state(r, R_LEAVING);
	kill(r->pid, SIGUSR1);
	g_timeout_add_seconds(10, ready_leave_now, GINT_TO_POINTER(r->pid));
}

static void ready_leave_all(void)
{
	for (guint i = 0; i < G_N_ELEMENTS(ready); i++)
		ready_leave(&ready[i]);
}

/* g4-shell is about to start again in place: its children stay, and the new one wouldn't know them. */
static void ready_reload(void)
{
	for (guint i = 0; i < G_N_ELEMENTS(ready); i++)
		if (!ready[i].runs)             /* (what Files has ready stays: the new one asks for it, and it's there) */
			ready_leave(&ready[i]);
	for (int n = 0; n < 50; n++) {
		gboolean any = FALSE;
		for (guint i = 0; i < G_N_ELEMENTS(ready); i++)
			if (ready[i].state == R_LEAVING && waitpid(ready[i].pid, NULL, WNOHANG) == 0)
				any = TRUE;
		if (!any)
			break;
		g_usleep(10 * 1000);
	}
}

/* ---- The bus: who has the program's name ---- */

static void ready_name(GDBusConnection *c, const char *name, const char *owner, gpointer p)
{
	(void)c;
	(void)name;
	Ready *r = p;
	g_free(r->owner);
	r->owner = g_strdup(owner);
	if (r->runs)
		ready_look_in(ready_test.tick);
	if (r->runs || r->state != R_STARTING)
		return;
	ready_state(r, R_WAITING);
	if (r->wanted)
		ready_ask(r);                   /* (clicked while it was starting) */
	ready_look_in(ready_test.tick);
}

static void ready_name_gone(GDBusConnection *c, const char *name, gpointer p)
{
	(void)c;
	(void)name;
	Ready *r = p;
	if (!r->owner)
		return;
	g_clear_pointer(&r->owner, g_free);
	if (r->runs && r->state != R_ASKED && r->state != R_STARTING)
		ready_state(r, R_NONE);         /* (those two hear of it from their call) */
	r->not_before = MAX(r->not_before, g_get_monotonic_time() + ready_test.again * G_USEC_PER_SEC);
	ready_look_in(ready_test.tick);
}

/* A window in the Dock's list, of the program with this name on the bus: one that waited has been shown, by a start
 * that didn't come from here (a file opened with it, a command). */
static void ready_window(const char *bus)
{
	for (guint i = 0; bus && i < G_N_ELEMENTS(ready); i++)
		if (ready[i].cmd && !g_strcmp0(ready[i].owner, bus)) {
			ready[i].seen = TRUE;
			if (ready[i].runs || ready[i].state != R_NONE)
				ready_state(&ready[i], R_USED);
		}
}

/* Round a look at that list (ready_window for each): of one that runs all the time, has the last window been closed? */
static void ready_windows_begin(void)
{
	for (guint i = 0; i < G_N_ELEMENTS(ready); i++)
		ready[i].seen = FALSE;
}

static void ready_windows_end(void)
{
	for (guint i = 0; i < G_N_ELEMENTS(ready); i++)
		if (ready[i].runs && ready[i].state == R_USED && !ready[i].seen) {
			ready_state(&ready[i], R_NONE);
			ready[i].not_before = g_get_monotonic_time() + ready_test.again * G_USEC_PER_SEC;
			ready_look_in(ready_test.tick);
		}
}

/* ---- Now and then ---- */

/* Did the processor rest for four fifths of the time since the last look? (Waiting for the disk isn't rest.) */
static gboolean ready_quiet(void)
{
	static guint64 idle_was, all_was;
	unsigned long long v[8] = {0};
	FILE *f = fopen("/proc/stat", "r");
	if (!f)
		return FALSE;
	int n = fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
	fclose(f);
	guint64 all = 0;
	for (int i = 0; i < n; i++)
		all += v[i];
	gboolean first = !all_was, quiet = !first && all > all_was && (v[3] - idle_was) * 5 >= (all - all_was) * 4;
	idle_was = v[3];
	all_was = all;
	return ready_test.busy >= 0 ? !ready_test.busy : quiet;
}

static gboolean ready_battery_low(void)
{
	double pc = -1;
	gboolean charging = FALSE;
	if (ready_test.battery >= 0)
		pc = ready_test.battery;
	else
		g4_battery_look(&pc, &charging);
	return pc >= 0 && pc < 20 && !charging;
}

static gboolean ready_may_be_fast_again(void)
{
	struct rlimit l;
	return geteuid() == 0 || (!getrlimit(RLIMIT_NICE, &l) && (l.rlim_cur == RLIM_INFINITY || l.rlim_cur >= 20));
}

static gboolean ready_look(gpointer u)
{
	(void)u;
	ready_timer = 0;
	ready_test_read();
	long total, available;
	g4_ready_memory(&total, &available);
	gboolean quiet = ready_quiet();
	if (!g4_ready_on()) {
		ready_leave_all();
		return G_SOURCE_REMOVE;         /* (switched on: ready_setting) */
	}
	if (total < G4_READY_TOTAL || !ready_may_be_fast_again()) {
		if (ready_test.on)
			g_printerr("ready: not on this Mac\n");
		return G_SOURCE_REMOVE;
	}
	gint64 now = g_get_monotonic_time();
	Ready *next = NULL;
	int waiting = 0, starting = 0, first = G_MAXINT;
	for (guint i = 0; i < G_N_ELEMENTS(ready); i++) {
		Ready *r = &ready[i];
		int at = ready_place(r);
		if (at < 0)
			ready_leave(r);         /* (taken out of the Dock) */
		else if (available < G4_READY_SHORT(total) && (r->state == R_STARTING || r->state == R_WAITING)) {
			ready_say(r, "goes: memory is short");
			ready_leave(r);
			r->not_before = now + (ready_test.on ? ready_test.again : READY_ROOM) * G_USEC_PER_SEC;
		}
		waiting += r->state == R_WAITING;
		starting += r->state == R_STARTING || r->state == R_LEAVING || r->state == R_ASKED;
		if (at >= 0 && at < first && r->state == R_NONE && (r->owner != NULL) == r->runs && !r->given_up) {
			next = r;
			first = at;
		}
	}
	int watch = available < 2 * G4_READY_SHORT(total) ? READY_TICK : READY_WATCH, in = waiting ? watch : 0;
	if (next || starting) {
		gboolean room = available >= G4_READY_AVAILABLE && !ready_battery_low();
		if (next && !starting && room && quiet && now >= next->not_before) {
			ready_start(next);
			in = READY_TICK;
		} else
			in = room ? READY_TICK : waiting ? watch : 2 * READY_WATCH;
	}
	if (in)
		ready_look_in(ready_test.on && ready_test.tick ? ready_test.tick : in);
	return G_SOURCE_REMOVE;
}

/* The next look, no later than that. */
static void ready_look_in(int seconds)
{
	static gint64 at;
	gint64 want = g_get_monotonic_time() + seconds * G_USEC_PER_SEC;
	if (!ready_begun || (ready_timer && at <= want))
		return;
	g_clear_handle_id(&ready_timer, g_source_remove);
	at = want;
	ready_timer = g_timeout_add_seconds((guint)MAX(1, seconds), ready_look, NULL);
}

/* The switch in System Settings: on, they start when it's quiet; off, those that wait go. */
static void ready_setting(void)
{
	if (!ready_begun || !session_bus())
		return;
	gboolean on = g4_ready_on();
	for (guint i = 0; i < G_N_ELEMENTS(ready); i++) {
		Ready *r = &ready[i];
		if (on && !r->watch)
			r->watch = g_bus_watch_name_on_connection(session_bus(), r->id, G_BUS_NAME_WATCHER_FLAGS_NONE, ready_name,
								  ready_name_gone, r, NULL);
	}
	if (on)
		ready_look_in(ready_test.tick);
	else
		ready_leave_all();
}

static gboolean ready_after_login(gpointer u)
{
	(void)u;
	ready_begun = TRUE;
	for (guint i = 0; i < G_N_ELEMENTS(ready); i++) {
		ready[i].cmd = G4_READY[i].cmd;
		ready[i].id = G4_READY[i].id;
		ready[i].runs = G4_READY[i].runs;
		ready[i].path = g_strconcat("/", ready[i].id, NULL);
		g_strdelimit(ready[i].path, ".", '/');
	}
	ready_setting();
	return G_SOURCE_REMOVE;
}

static void ready_begin(void)
{
	ready_test_read();
	g_timeout_add_seconds((guint)ready_test.after, ready_after_login, NULL);
}
