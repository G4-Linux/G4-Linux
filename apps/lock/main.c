/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-lock: G4 Linux's lock screen and screen saver (see lock.h).
 *
 *   g4-lock --session   the session's locker: g4-session keeps it running, and starts
 *                       it again at once if it stops while the screen is locked
 *   g4-lock --now       lock the screen now (the menu bar's Lock Screen). Asks the
 *                       session's locker; with none, locks by itself until unlocked.
 *                       Exits 0 once the screen is locked, 1 if it couldn't be.
 *   g4-lock --lid       the lid has closed: lock if the person asked for that
 *   g4-lock --sleep     the Mac is going to sleep: lock unless the password is never needed
 *   g4-lock --sleep --covered   the same, and wait until every screen is (g4-sleep)
 *   g4-lock --awake     the Mac is awake again, or its lid open: the screen's light back up
 *   g4-lock --status    say unlocked, saver, locking or locked
 *
 * Run as root (pbbuttonsd's lid script), --now, --lid, --sleep and --awake signal every
 * person's locker: SIGUSR1 locks, SIGUSR2 is the lid, SIGRTMIN+1 sleep, SIGRTMIN+2 awake. */
#define _GNU_SOURCE
#include "lock.h"

#include <X11/Xatom.h>
#include <dirent.h>
#include <errno.h>
#include <locale.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/signalfd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { M_SESSION, M_NOW, M_LID, M_SLEEP, M_AWAKE, M_STATUS };

static int x_errors;

/* The watchdog. A program that holds the X server for itself holds up the locker, too, and
 * nobody could unlock: after 8 seconds the screen saver is ended, which may be anyone's.
 * The lock screen is ours and does no such thing: it's far more often the Mac that's slow
 * (little memory, everything loading), so it's ended much later, and later still in the
 * first two minutes, while the desktop starts. (The clock's time: a locker that waits for
 * the X server uses no processor time, whether the server is stuck or only slow.) */
#define HELD_SAVER 8
static double began;
static volatile sig_atomic_t limit;     /* the lock screen's, once the saver's has passed; else 0 */

int lock_patience(void)
{
	return now() - began < 120 ? 60 : 30;
}

static void on_alarm(int s)
{
	(void)s;
	int e = errno;
	static const char saver[] = "g4-lock: held up for 8 seconds: ending the screen saver\n",
		ui30[] = "g4-lock: held up for 30 seconds: ending the lock screen\n",
		ui60[] = "g4-lock: held up for 60 seconds: ending the lock screen\n";
	if (!limit) {
		limit = lock_patience();
		alarm(limit - HELD_SAVER);
		if (saver_kill_now() && write(STDERR_FILENO, saver, sizeof saver - 1) < 0) {}
	} else if (ui_kill_now()) {
		if (write(STDERR_FILENO, limit == 30 ? ui30 : ui60, sizeof ui30 - 1) < 0) {}
	}
	errno = e;
}

/* The main loop has come round, and goes to work. */
static void watch(void)
{
	alarm(0);       /* (first: the old one, coming between the next two, would leave the lock screen 8 seconds) */
	limit = 0;
	alarm(HELD_SAVER);
}

static int x_error(Display *d, XErrorEvent *e)
{
	/* Windows go away between asking and doing: expected, and harmless. */
	if (getenv("G4_LOCK_DEBUG") && x_errors++ < 50) {
		char text[128];
		XGetErrorText(d, e->error_code, text, sizeof text);
		say("X error: %s (request %d.%d)", text, e->request_code, e->minor_code);
	}
	return 0;
}

static int x_gone(Display *d)
{
	(void)d;
	/* The X server has gone, or someone cut us off. Either way, g4-session starts us
	 * again: we lock again if it's still there, and stop if it isn't. */
	_exit(3);
}

static void usage(FILE *f)
{
	fputs("usage: g4-lock --session | --now | --lid [--wait] | --sleep [--wait|--covered] | --awake | --status\n"
	      "  --session  watch for the Mac being left alone, and lock (what g4-session runs)\n"
	      "  --now      lock the screen now\n"
	      "  --lid      the lid has closed: lock if lock-on-lid is set\n"
	      "  --sleep    going to sleep: lock unless the password is never needed\n"
	      "  --awake    awake again, or the lid open: the screen's light back up\n"
	      "  --wait     with --lid and --sleep: if somebody's desktop is still starting, once its locker is there\n"
	      "  --covered  with --sleep: wait until every screen is locked, 30 seconds at most\n"
	      "  --status   unlocked, saver, locking or locked\n"
	      "Settings: ~/.config/g4linux/lock\n", f);
}

/* A process, as /proc has it. Whose it is: the real user, whom "status" has. The folder's owner is the
 * effective one, which is root for anybody's program that's setuid root. */
typedef struct {
	long pid, parent, uid;
	char name[32];
	unsigned long long blocked;
} Proc;

static bool proc_read(long pid, Proc *p)
{
	char path[64], line[128];
	*p = (Proc){.pid = pid, .parent = -1, .uid = -1};
	snprintf(path, sizeof path, "/proc/%ld/status", pid);
	FILE *f = fopen(path, "re");
	if (!f)
		return false;
	while (fgets(line, sizeof line, f)) {
		if (sscanf(line, "Name: %31[^\n]", p->name) == 1 || sscanf(line, "PPid: %ld", &p->parent) == 1 ||
		    sscanf(line, "Uid: %ld", &p->uid) == 1)
			continue;
		if (sscanf(line, "SigBlk: %llx", &p->blocked) == 1)
			break;
	}
	fclose(f);
	return p->uid >= 0;
}

/* Root's own g4-dm: by the program's file, as anyone can give a program any name (sudo's too). */
static bool is_dm(const Proc *p)
{
	char path[64], exe[512];
	snprintf(path, sizeof path, "/proc/%ld/exe", p->pid);
	ssize_t n = p->uid == 0 ? readlink(path, exe, sizeof exe - 1) : -1;
	if (n <= 0)
		return false;
	exe[n] = 0;
	char *gone = strstr(exe, " (deleted)");         /* (updated since it was started) */
	if (gone)
		*gone = 0;
	char *base = strrchr(exe, '/');
	return base && !strcmp(base + 1, "g4-dm");
}

typedef struct {
	long uid[32];
	int n;
} People;

static bool among(const People *p, long uid)
{
	for (int i = 0; i < p->n; i++)
		if (p->uid[i] == uid)
			return true;
	return false;
}

static void add(People *p, long uid)
{
	if (!among(p, uid) && p->n < (int)(sizeof p->uid / sizeof *p->uid))
		p->uid[p->n++] = uid;
}

/* What there is to lock: the processes, and whose desktop is there. Those are whoever the children of
 * root's own g4-dm belong to, which no program of anybody else's can be. Without g4-dm (startx) there's
 * only the name to go by: whoever runs a g4-session. "coming": somebody's desktop is there or on its way.
 * g4-dm's worker is logging them in (a second g4-dm) and the login window has gone. */
typedef struct {
	Proc *list;
	int n;
	People here;
	bool coming;
} Look;

static Look look(void)
{
	struct passwd *pw = getpwnam("g4-greeter");
	Look l = {.n = 0};
	int room = 0, dms = 0;
	long dm[16];
	bool window = false;
	DIR *d = opendir("/proc");
	for (struct dirent *e; d && (e = readdir(d));) {
		char *end;
		long pid = strtol(e->d_name, &end, 10);
		if (*end || pid <= 1 || pid == getpid())
			continue;
		if (l.n == room) {
			Proc *more = realloc(l.list, (size_t)(room += 128) * sizeof *l.list);
			if (!more)
				break;
			l.list = more;
		}
		if (!proc_read(pid, &l.list[l.n]))
			continue;
		if (is_dm(&l.list[l.n]) && dms < (int)(sizeof dm / sizeof *dm))
			dm[dms++] = pid;
		l.n++;
	}
	if (d)
		closedir(d);
	for (Proc *p = l.list; p < l.list + l.n; p++) {
		if (pw && p->uid == (long)pw->pw_uid) {
			window |= !strcmp(p->name, "g4-login");
			continue;
		}
		bool theirs = !dms && !strcmp(p->name, "g4-session");
		for (int i = 0; i < dms; i++)
			theirs |= p->parent == dm[i];
		if (theirs && p->uid)
			add(&l.here, p->uid);
	}
	l.coming = dms ? dms > 1 && !window : l.here.n > 0;
	return l;
}

/* Is it a person's locker? One that doesn't wait for the signal yet (it has only just been started) would
 * be ended by it: that one doesn't count. */
static bool is_locker(const Proc *p, int sig)
{
	return !strcmp(p->name, "g4-lock") && p->uid && (p->blocked >> (sig - 1) & 1);
}

/* As root: tell the lockers, each person's once (told), with "all" also those of people whose desktop
 * isn't g4-dm's. True while somebody's desktop is there or on its way, and their locker hasn't been told. */
static bool tell_lockers(int sig, bool all, People *told)
{
	Look l = look();
	People before = *told;
	for (Proc *p = l.list; p < l.list + l.n; p++)
		if (is_locker(p, sig) && (all || among(&l.here, p->uid)) && !among(&before, p->uid) &&
		    kill((pid_t)p->pid, sig) == 0)
			add(told, p->uid);
	free(l.list);
	bool waiting = !l.here.n;
	for (int i = 0; i < l.here.n; i++)
		waiting |= !among(told, l.here.uid[i]);
	return waiting && l.coming;
}

/* As root: tell every person's locker. 1: there was none to tell (yet). With "patient", for the lid of a
 * Mac that stays awake: closed while somebody's desktop is still starting, their locker is told once it's
 * there, however slow the Mac (ten minutes at most). Opened again meanwhile, it still locks: whoever
 * closed it meant it. It ends at the login window: it isn't for whoever logs in there later. */
static int signal_lockers(int sig, bool patient)
{
	const char *limit = getenv("G4_LID_LIMIT");     /* (another, for tests) */
	double end = now() + (limit ? atof(limit) : 600);
	People told = {.n = 0};
	bool wanted = tell_lockers(sig, true, &told);
	while (patient && wanted && now() < end) {
		sleep(2);
		wanted = tell_lockers(sig, false, &told);
	}
	return told.n ? 0 : 1;
}

/* Is the screen of this locker covered? Its note says so (state.c), or that this person never needs a
 * password: that one has to be from after they were asked ("since"), as it may be another now. */
static bool covered(const Proc *p, const struct timespec *since)
{
	static char env[65536];
	char path[64], file[1024], display[128] = "", dir[800] = "", cache[800] = "";
	snprintf(path, sizeof path, "/proc/%ld/environ", p->pid);
	FILE *f = fopen(path, "re");
	size_t n = f ? fread(env, 1, sizeof env - 1, f) : 0;
	if (f)
		fclose(f);
	env[n] = 0;
	for (char *e = env; e < env + n; e += strlen(e) + 1) {
		if (!strncmp(e, "DISPLAY=", 8))
			snprintf(display, sizeof display, "%s", e + 8);
		else if (!strncmp(e, "XDG_RUNTIME_DIR=", 16) && e[16])
			snprintf(dir, sizeof dir, "%s/g4-lock", e + 16);
		else if (!strncmp(e, "HOME=", 5))
			snprintf(cache, sizeof cache, "%s/.cache/g4linux/g4-lock", e + 5);
	}
	for (char *c = display; *c; c++)
		if (*c == '/')
			*c = '_';
	if (!display[0])
		return false;
	struct stat st;
	snprintf(file, sizeof file, "%s/locked%s", dir[0] ? dir : cache, display);
	if (lstat(file, &st) == 0)
		return true;
	snprintf(file, sizeof file, "%s/open%s", dir[0] ? dir : cache, display);
	return lstat(file, &st) == 0 && (st.st_mtim.tv_sec > since->tv_sec ||
		(st.st_mtim.tv_sec == since->tv_sec && st.st_mtim.tv_nsec >= since->tv_nsec));
}

/* As root, before the Mac sleeps: every locker told, and on once everybody here has their screen covered (a
 * fraction of a second: the cover goes up at once, whatever menu is open). They're told again each second:
 * a locker that stopped is being started again by g4-session. Past the limit the lock screen itself is
 * broken, and a Mac that never slept, shut in a bag, would only cook: 1, and it sleeps all the same.
 * A g4-lock of somebody whose desktop isn't g4-dm's (startx, or any program that calls itself so) is told and
 * waited for, too, but not for long: it can't keep the Mac awake, nor stand in for anybody else's. */
#define OTHERS 3
static int cover_everyone(int sig)
{
	const char *limit = getenv("G4_SLEEP_LIMIT");   /* (another, for tests) */
	double began_at = now(), end = began_at + (limit ? atof(limit) : 30), next = 0;
	struct timespec since = {0};
	for (;;) {
		bool tell = now() >= next, waiting = false;
		if (tell) {
			next = now() + 1;
			clock_gettime(CLOCK_REALTIME_COARSE, &since);   /* (the clock that files' times come from) */
		}
		Look l = look();
		People safe = {.n = 0};
		for (Proc *p = l.list; p < l.list + l.n; p++) {
			if (!is_locker(p, sig))
				continue;
			if (tell)
				kill((pid_t)p->pid, sig);
			if (covered(p, &since))
				add(&safe, p->uid);
		}
		for (Proc *p = l.list; p < l.list + l.n; p++)
			waiting |= is_locker(p, sig) && !among(&safe, p->uid) && !among(&l.here, p->uid) && now() < began_at + OTHERS;
		free(l.list);
		if (l.coming) {
			waiting |= !l.here.n;
			for (int i = 0; i < l.here.n; i++)
				waiting |= !among(&safe, l.here.uid[i]);
		}
		if (!waiting)
			return 0;
		if (now() >= end)
			return 1;
		usleep(100000);
	}
}

static bool read_state(Display *d, Atom a, char *out, size_t room)
{
	Atom type;
	int format;
	unsigned long n = 0, left;
	unsigned char *v = NULL;
	out[0] = 0;
	if (XGetWindowProperty(d, DefaultRootWindow(d), a, 0, 8, False, XA_STRING, &type, &format, &n, &left, &v) == Success && v) {
		snprintf(out, room, "%.*s", (int)n, (char *)v);
	}
	if (v)
		XFree(v);
	return out[0] != 0;
}

/* `g4-lock --now` with the session's locker running: ask it, and wait until the
 * screen is locked. */
static int ask_locker(Window locker)
{
	Atom a_state = XInternAtom(dpy, STATE_ATOM, False);
	Window root = DefaultRootWindow(dpy);
	char st[32];
	XSelectInput(dpy, root, PropertyChangeMask);
	if (read_state(dpy, a_state, st, sizeof st) && !strcmp(st, "locked"))
		return 0;
	XEvent e = {0};
	e.xclient.type = ClientMessage;
	e.xclient.window = locker;
	e.xclient.message_type = XInternAtom(dpy, "_G4_LOCK_COMMAND", False);
	e.xclient.format = 32;
	e.xclient.data.l[0] = 1;
	XSendEvent(dpy, locker, False, NoEventMask, &e);
	XFlush(dpy);
	double end = now() + 12;
	while (now() < end) {
		while (XPending(dpy)) {
			XNextEvent(dpy, &e);
			if (e.type == PropertyNotify && e.xproperty.atom == a_state &&
			    read_state(dpy, a_state, st, sizeof st) && !strcmp(st, "locked"))
				return 0;
		}
		struct pollfd p = {.fd = ConnectionNumber(dpy), .events = POLLIN};
		poll(&p, 1, 200);
	}
	fprintf(stderr, "g4-lock: the screen couldn't be locked: the session's locker doesn't answer\n");
	return 1;
}

static bool note_exists(void)
{
	/* (Before X is open: the session loop's own test, for the exit status.) */
	const char *rt = getenv("XDG_RUNTIME_DIR"), *disp = getenv("DISPLAY");
	if (!rt || !*rt || !disp)
		return false;
	char name[128], path[700];
	snprintf(name, sizeof name, "%s", disp);
	for (char *c = name; *c; c++)
		if (*c == '/')
			*c = '_';
	snprintf(path, sizeof path, "%s/g4-lock/locked%s", rt, name);
	return access(path, F_OK) == 0;
}

int main(int argc, char **argv)
{
	began = now();
	int mode = -1;
	bool patient = false, cover = false;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--session")) mode = M_SESSION;
		else if (!strcmp(argv[i], "--now") || !strcmp(argv[i], "-l")) mode = M_NOW;
		else if (!strcmp(argv[i], "--lid")) mode = M_LID;
		else if (!strcmp(argv[i], "--sleep")) mode = M_SLEEP;
		else if (!strcmp(argv[i], "--awake")) mode = M_AWAKE;
		else if (!strcmp(argv[i], "--wait")) patient = true;
		else if (!strcmp(argv[i], "--covered")) cover = true;
		else if (!strcmp(argv[i], "--status")) mode = M_STATUS;
		else if (!strcmp(argv[i], "--version")) { printf("g4-lock %s, for G4 Linux\n", LOCK_VERSION); return 0; }
		else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(stdout); return 0; }
		else { usage(stderr); return 2; }
	}
	if (mode < 0) {
		usage(stderr);
		return 2;
	}

	/* No core files, its helpers' neither: what's typed passes through here. */
	const struct rlimit none = {0, 0};
	setrlimit(RLIMIT_CORE, &none);

	/* Signals are read in the main loop (signalfd): blocked from the start, so one
	 * that comes early can't end us before we're ready for it. */
	sigset_t sigs;
	sigemptyset(&sigs);
	int list[] = {SIGCHLD, SIGTERM, SIGINT, SIGHUP, SIGUSR1, SIGUSR2, SIGRTMIN + 1, SIGRTMIN + 2};
	for (unsigned i = 0; i < sizeof list / sizeof *list; i++)
		sigaddset(&sigs, list[i]);
	sigprocmask(SIG_BLOCK, &sigs, NULL);
	signal(SIGPIPE, SIG_IGN);

	if (getuid() == 0 && mode != M_STATUS) {
		if (mode == M_SESSION) {
			fprintf(stderr, "g4-lock: run as the person whose screen it locks, not as root\n");
			return 2;
		}
		sigprocmask(SIG_UNBLOCK, &sigs, NULL);          /* (it may wait: the Mac shutting down ends it) */
		int sig = mode == M_NOW ? SIGUSR1 : mode == M_LID ? SIGUSR2 : mode == M_AWAKE ? SIGRTMIN + 2 : SIGRTMIN + 1;
		if (cover && mode == M_SLEEP)
			return cover_everyone(sig);
		return signal_lockers(sig, patient && mode != M_NOW && mode != M_AWAKE);
	}
	if (mode == M_LID || mode == M_SLEEP || mode == M_AWAKE) {
		fprintf(stderr, "g4-lock: --lid, --sleep and --awake are for root (pbbuttonsd)\n");
		return 2;
	}

	setlocale(LC_ALL, "");
	if (!XSupportsLocale())
		setlocale(LC_CTYPE, "C.UTF-8");
	XSetLocaleModifiers("@im=none");

	for (int i = 0; !(dpy = XOpenDisplay(NULL)) && i < 6; i++)
		usleep(500000);
	if (!dpy) {
		fprintf(stderr, "g4-lock: can't open the display\n");
		/* No X: the session is over. Unless a lock was in force: then the session
		 * loop tries again, in case the display was only busy. */
		return mode == M_SESSION ? (note_exists() ? 4 : 0) : 1;
	}
	XSetErrorHandler(x_error);
	XSetIOErrorHandler(x_gone);

	if (mode == M_STATUS) {
		char st[32];
		puts(read_state(dpy, XInternAtom(dpy, STATE_ATOM, False), st, sizeof st) ? st : "unlocked");
		return 0;
	}
	if (mode == M_NOW) {
		Window o = XGetSelectionOwner(dpy, XInternAtom(dpy, "_G4_LOCK_S0", False));
		if (o != None)
			return ask_locker(o);
	}

	if (!lock_init(mode == M_SESSION)) {
		if (mode == M_SESSION) {
			say("another locker is running on %s", DisplayString(dpy));
			return 0;
		}
		Window o = XGetSelectionOwner(dpy, XInternAtom(dpy, "_G4_LOCK_S0", False));
		return o != None ? ask_locker(o) : 1;
	}
	state_init();
	state_open(false);
	settings_load();
	int failures = 0;
	bool relock = state_locked_note(&failures);
	if (mode == M_SESSION)
		idle_init();
	if (relock) {
		lock_restore_failures(failures);
		lock_now(true);
	}
	/* (Once our own cover is up: what a stopped locker left is cleared away.) */
	lock_cleanup_retained();
	if (!relock)
		set_state("unlocked");
	if (mode == M_NOW && !relock)
		lock_now(false);

	int sfd = signalfd(-1, &sigs, SFD_CLOEXEC | SFD_NONBLOCK);
	int xfd = ConnectionNumber(dpy);
	struct sigaction sa = {.sa_handler = on_alarm, .sa_flags = SA_RESTART};
	sigaction(SIGALRM, &sa, NULL);
	for (;;) {
		watch();
		while (XPending(dpy)) {
			XEvent e;
			XNextEvent(dpy, &e);
			if (XFilterEvent(&e, None))
				continue;
			if (mode == M_SESSION && idle_event(&e))
				continue;
			lock_event(&e);
		}
		double t = now(), next = t + 60;
		lock_timers(t, &next);
		if (mode == M_SESSION)
			idle_timers(t, &next);
		XFlush(dpy);
		if (mode == M_NOW && !locked && !shown) {
			/* Locked by itself, and now unlocked: done. */
			lock_finish();
			return 0;
		}
		if (XPending(dpy))
			continue;

		struct pollfd fds[8] = {{.fd = xfd, .events = POLLIN}, {.fd = sfd, .events = POLLIN}};
		int n = 2 + lock_poll_fds(fds + 2);
		int ifd = mode == M_SESSION ? idle_fd() : -1, iat = n;
		if (ifd >= 0)
			fds[n++] = (struct pollfd){.fd = ifd, .events = POLLIN};
		double wait = next - now();
		int ms = wait <= 0 ? 0 : wait > 60 ? 60000 : (int)(wait * 1000) + 1;
		alarm(0);
		if (poll(fds, n, ms) < 0 && errno != EINTR)
			usleep(10000);
		watch();
		lock_fds_ready(fds + 2, (ifd >= 0 ? iat : n) - 2);
		if (ifd >= 0 && fds[iat].revents)
			idle_fd_ready();

		struct signalfd_siginfo si;
		while (read(sfd, &si, sizeof si) == sizeof si) {
			int s = si.ssi_signo;
			if (s == SIGCHLD) {
				int status;
				pid_t pid;
				while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
					light_child_exited(pid);
					lock_child_exited(pid, status);
				}
			} else if (s == SIGTERM || s == SIGINT) {
				if (locked) {
					say("asked to stop while the screen is locked: staying");
					continue;
				}
				idle_finish();
				lock_finish();
				return 0;
			} else if (s == SIGHUP) {
				settings_load();
			} else if (s == SIGUSR1) {
				say("asked to lock (root)");
				lock_now(false);
			} else if (s == SIGUSR2) {
				settings_changed();
				if (settings.lock_on_lid) {
					say("the lid closed: locking");
					lock_now(false);
				}
			} else if (s == SIGRTMIN + 2) {
				if (mode == M_SESSION)
					idle_awake();
			} else if (s == SIGRTMIN + 1) {
				settings_changed();
				state_open(settings.require_password < 0);
				if (settings.require_password >= 0) {
					say("going to sleep: locking");
					lock_now(false);
				}
			}
		}
	}
}
