/* SPDX-License-Identifier: GPL-2.0-or-later */
/* locker.c: holding the keyboard and pointer, covering the screens, reading the
 * password, and looking after the lock screen's two helpers (g4-lock-ui draws, and
 * g4-lock-auth checks the password).
 *
 * Fails closed: nothing here unlocks the screen except a password PAM has accepted.
 * The grabs are on the root window, so no window can lose them for us; the cover is
 * override-redirect, raised again whenever anything else is mapped or restacked;
 * and the X server keeps the cover after this process ends (RetainPermanent), with
 * the keyboard's focus on it, until the next g4-lock puts its own in its place.
 *
 * Raising it again comes after the fact, though: X has shown the other window by then,
 * and if this process doesn't get the processor for a while (a slow Mac, much to do),
 * it's there to be read. So there are two covers: that one, and an opaque black one
 * inside the overlay window of X's Composite extension, which X itself keeps above every
 * other window, menus too, whatever opens or raises itself. The lock screen and the
 * saver are drawn in it. It's there only while the cover is up, and costs no graphics
 * memory. (Without the extension: the first cover alone.)
 *
 * It's also where a compositor (g4-compositor) draws every window itself, showing only
 * what it draws: if it ever didn't draw the cover (out of graphics memory, a fault,
 * anything), the desktop would show through, locked. Our cover is inside, above whatever
 * the compositor draws. (The first one is 32-bit then, which also keeps an older
 * g4-compositor from setting itself aside for a full-screen window.)
 *
 * Both go up the moment the screen locks, before the lock screen has drawn itself: black
 * first, never the desktop.
 *
 * Covered first, then the keyboard and pointer: locking never waits for another program
 * to let go of them (an open menu holds both), and never gives up. How they're had all
 * the same, and why nothing typed meanwhile reaches that program: "The grabs", below. */
#define _GNU_SOURCE
#include "lock.h"

#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/XKBlib.h>
#include <X11/extensions/XInput2.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/keysym.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

Display *dpy;
bool locked, shown;
double last_input;

typedef struct {
	Window root, cover;
	Window overlay, inner;          /* X's overlay window (held), and our cover in it */
	Visual *argb;                   /* a 32-bit visual for the cover, with a compositor */
	Colormap argb_cmap;
	int w, h;
	GC gc;
	unsigned long bg, fg, grey;
} Scr;

static Scr scr[MAX_SCREENS];
static int nscr;
static Window owner;                    /* holds the selection; `g4-lock --now` writes to it */
static Atom a_state, a_owners, a_instance, a_mode, a_cmd, a_sel, a_bypass, a_cm;
static bool have_composite;
static XFontStruct *font;
static Cursor blank;
static XIC xic;

static bool have_kbd, have_ptr;         /* the grabs */
static bool have_xi;                    /* XInput 2: a keyboard and pointer of our own can be made */
static int own_ptr, own_kbd;            /* ...and their devices, while there are any */
static int spare_ptr, spare_kbd;        /* those, not in use */
static int their_ptr, their_kbd;        /* the pointer and keyboard everyone else has */
static double grab_since, next_adopt;   /* asking for the grabs since then; new devices looked for */
static bool mapped;                     /* the cover is on the screen */
static double map_by;                   /* show it by then, whether the lock screen is ready or not */
static int view = VIEW_PASSWORD;
static Window old_focus;
static bool need_raise, dark;
static double next_raise_check, next_grab_try;
static int saver_x = -1, saver_y = -1;  /* where the pointer was when the screen saver began */

/* The password: never written anywhere, wiped after each try. */
static char pw[PW_MAX];
static int pw_len, pw_chars;
static bool caps;
static char message[200];
static int failures;
static double wait_until;               /* no tries until then, after several wrong ones */
static int delay_for(int failures);
static int wait_shown;

/* The lock screen (g4-lock-ui) */
static pid_t ui_pid;
static Window ui_win;                   /* its window, inside the cover: shown by the locker */
static int ui_cmd = -1, ui_out = -1;
static bool ui_ready;
static unsigned ping_sent, pong_got;    /* "ping N" / "pong N": a lock screen that stops answering is restarted */
static double ping_at, next_ping;
static double ui_restart_at, ui_deaths_since;
static int ui_deaths;
static volatile sig_atomic_t ui_hangs;  /* ended for doing nothing, since the screen locked */
static char ui_buf[128];
static size_t ui_len;

/* The password check (g4-lock-auth) */
static pid_t auth_pid;
static int auth_out = -1;
static double auth_started;
static char auth_buf[2048];
static size_t auth_len;

double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

void say(const char *fmt, ...)
{
	va_list a;
	va_start(a, fmt);
	fputs("g4-lock: ", stderr);
	vfprintf(stderr, fmt, a);
	fputc('\n', stderr);
	va_end(a);
}

static void wipe(void)
{
	explicit_bzero(pw, sizeof pw);
	pw_len = 0;
}

Window lock_root(void) { return scr[0].root; }

bool ui_kill_now(void)
{
	/* (From a signal handler: kill() only.) */
	if (ui_pid <= 0 || kill(ui_pid, SIGKILL))
		return false;
	ui_hangs++;
	return true;
}

void set_state(const char *state)
{
	XChangeProperty(dpy, scr[0].root, a_state, XA_STRING, 8, PropModeReplace,
			(const unsigned char *)state, strlen(state));
	XFlush(dpy);
}

/* Where the lock screen and the saver are drawn: the cover inside the overlay window
 * when there is one, else the cover itself. */
static Window host(int s)
{
	return scr[s].inner ? scr[s].inner : scr[s].cover;
}

/* ---- The helpers ---- */

static void ui_send(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void ui_send(const char *fmt, ...)
{
	if (ui_cmd < 0)
		return;
	char line[300];
	va_list a;
	va_start(a, fmt);
	int n = vsnprintf(line, sizeof line - 1, fmt, a);
	va_end(a);
	if (n < 0)
		return;
	if (n > (int)sizeof line - 2)
		n = sizeof line - 2;
	line[n++] = '\n';
	/* Non-blocking: a lock screen that has stopped reading can't stop the locker. */
	if (write(ui_cmd, line, n) < 0) {
		/* (Gone, or full: its exit, if it has gone, comes with SIGCHLD.) */
	}
}

static const char *state_word(void)
{
	return auth_pid ? "busy" : wait_until > now() ? "wait" : "idle";
}

static void ui_tell_all(void)
{
	ui_send("locked %d", locked);
	ui_send("view %s", view == VIEW_SAVER ? "saver" : "password");
	ui_send("dots %d", pw_chars);
	ui_send("caps %d", caps);
	ui_send("state %s", state_word());
	ui_send("msg %s", message);
}

static void ui_start(void)
{
	if (ui_pid || !shown || !locked || !host(0))
		return;
	int cmd[2], out[2];
	if (pipe2(cmd, O_CLOEXEC) < 0)
		return;
	if (pipe2(out, O_CLOEXEC) < 0) {
		close(cmd[0]);
		close(cmd[1]);
		return;
	}
	char win[32];
	snprintf(win, sizeof win, "0x%lx", host(0));
	char *argv[] = {"g4-lock-ui", "--window", win, NULL};
	pid_t pid = spawn(LIBEXEC "/g4-lock-ui", argv, cmd[0], out[1], false, NULL);
	close(cmd[0]);
	close(out[1]);
	if (pid < 0) {
		close(cmd[1]);
		close(out[0]);
		return;
	}
	ui_pid = pid;
	ui_cmd = cmd[1];
	ui_out = out[0];
	ui_ready = false;
	ui_win = None;
	ui_len = 0;
	ping_sent = pong_got = 0;
	fcntl(ui_cmd, F_SETFL, O_NONBLOCK);
	fcntl(ui_out, F_SETFL, O_NONBLOCK);
	ui_tell_all();
}

static void ui_close(void)
{
	if (ui_cmd >= 0)
		close(ui_cmd);
	if (ui_out >= 0)
		close(ui_out);
	ui_cmd = ui_out = -1;
	ui_ready = false;
	ui_win = None;
}

static void ui_stop(void)
{
	ui_close();
	if (ui_pid)
		kill(ui_pid, SIGTERM);     /* (reaped when its SIGCHLD comes) */
	ui_pid = 0;
	ui_restart_at = 0;
}

/* ---- Drawing the plain screen ---- */

/* The lock screen of last resort: drawn by the locker itself whenever g4-lock-ui
 * isn't (starting, stopped, or missing). Core fonts, ASCII. */
static void draw_plain(int s)
{
	Scr *c = &scr[s];
	Window w = host(s);
	if (!w || !mapped)
		return;
	XClearWindow(dpy, w);
	if (s != 0 || !locked || ui_ready || view == VIEW_SAVER || !font)
		return;
	char stars[2 * 40 + 1] = "";
	for (int i = 0; i < pw_chars && i < 40; i++)
		strcat(stars, "* ");
	const char *lines[5] = {
		"This computer is locked.",
		"Type your password, then press Return.",
		stars,
		auth_pid ? "Checking the password..." : message,
		caps ? "Caps Lock is on." : "",
	};
	int lh = font->ascent + font->descent + 8;
	int y = c->h / 2 - 2 * lh;
	for (int i = 0; i < 5; i++, y += lh) {
		char line[200];
		size_t k = 0;
		/* Core fonts are Latin-1 at best: anything else shows as a question mark. */
		for (const unsigned char *p = (const unsigned char *)lines[i]; *p && k < sizeof line - 1; p++) {
			if (*p >= 0x80) {
				while ((p[1] & 0xc0) == 0x80)
					p++;
				line[k++] = *p == 0xe2 ? '\'' : '?';
			} else {
				line[k++] = *p;
			}
		}
		line[k] = 0;
		if (!k)
			continue;
		XSetForeground(dpy, c->gc, i == 1 || i == 4 ? c->grey : c->fg);
		int w = XTextWidth(font, line, k);
		XDrawString(dpy, host(s), c->gc, (c->w - w) / 2, y, line, k);
	}
}

static void redraw(void)
{
	if (!ui_ready && mapped)
		draw_plain(0);
	ui_tell_all();
}

/* ---- The cover ---- */

/* Is a compositor drawing this screen? (It owns _NET_WM_CM_Sn.) */
static bool compositor_on(int s)
{
	char name[32];
	snprintf(name, sizeof name, "_NET_WM_CM_S%d", s);
	return have_composite && XGetSelectionOwner(dpy, s == 0 ? a_cm : XInternAtom(dpy, name, False)) != None;
}

/* Our opaque black cover inside the overlay window (made if it isn't there yet).
 * True if there is one now: not without X's Composite extension. */
static bool inner_create(int s)
{
	Scr *c = &scr[s];
	if (c->inner)
		return true;
	if (!have_composite)
		return false;
	if (!c->overlay) {
		c->overlay = XCompositeGetOverlayWindow(dpy, c->root);
		/* (Told at once if the compositor takes it down, as it does to set itself aside.) */
		if (c->overlay)
			XSelectInput(dpy, c->overlay, StructureNotifyMask);
	}
	if (!c->overlay)
		return false;
	XSetWindowAttributes a = {0};
	a.background_pixel = BlackPixel(dpy, s);
	a.backing_store = NotUseful;
	a.event_mask = ExposureMask | StructureNotifyMask;
	c->inner = XCreateWindow(dpy, c->overlay, 0, 0, c->w, c->h, 0, CopyFromParent, InputOutput, CopyFromParent,
				 CWBackPixel | CWBackingStore | CWEventMask, &a);
	XStoreName(dpy, c->inner, "Lock Screen (over everything)");
	return true;
}

static void covers_create(void)
{
	for (int s = 0; s < nscr; s++) {
		Scr *c = &scr[s];
		/* Our cover in the overlay window first. */
		bool over = inner_create(s), comp = over && compositor_on(s);
		if (!c->cover) {
			XSetWindowAttributes a = {0};
			a.override_redirect = True;
			a.background_pixel = c->bg;
			a.backing_store = NotUseful;
			a.event_mask = ExposureMask | VisibilityChangeMask;
			unsigned long mask = CWOverrideRedirect | CWBackPixel | CWBackingStore | CWEventMask;
			int depth = CopyFromParent;
			Visual *visual = CopyFromParent;
			if (comp && c->argb) {
				/* 32-bit and opaque black: nothing is drawn in it (the lock screen is in
				 * the overlay window's cover), and a compositor doesn't set itself aside
				 * for it. (Not without one: a window of another depth than the screen's
				 * gets a picture of its own from X, as big as the screen, for nothing.) */
				a.background_pixel = 0xff000000;
				a.border_pixel = 0;
				a.colormap = c->argb_cmap;
				mask |= CWBorderPixel | CWColormap;
				depth = 32;
				visual = c->argb;
			}
			c->cover = XCreateWindow(dpy, c->root, 0, 0, c->w, c->h, 0, depth, InputOutput, visual, mask, &a);
			XClassHint hint = {"g4-lock", "G4-lock"};
			XSetClassHint(dpy, c->cover, &hint);
			XStoreName(dpy, c->cover, "Lock Screen");
			/* Composited desktops: draw it straight to the screen. */
			long one = 1;
			XChangeProperty(dpy, c->cover, a_bypass, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&one, 1);
		}
	}
	mapped = false;
}

static void raise_covers(void)
{
	for (int s = 0; s < nscr; s++) {
		if (scr[s].cover)
			XRaiseWindow(dpy, scr[s].cover);
		if (scr[s].inner)
			XRaiseWindow(dpy, scr[s].inner);
	}
}

static void covers_map(void)
{
	for (int s = 0; s < nscr; s++) {
		if (scr[s].cover)
			XMapRaised(dpy, scr[s].cover);
		if (scr[s].inner) {
			/* (The overlay window too: a compositor setting itself aside unmaps it.) */
			XMapWindow(dpy, scr[s].overlay);
			XMapRaised(dpy, scr[s].inner);
		}
	}
	/* The keys' focus on the cover too: if the locker were ever killed, keys typed
	 * before the next one starts go to the cover, which nobody reads. */
	XSetInputFocus(dpy, scr[0].cover, RevertToPointerRoot, CurrentTime);
	mapped = true;
	next_raise_check = now() + 1;
	set_state(locked ? "locked" : "saver");
	XFlush(dpy);
}

static void covers_destroy(void)
{
	for (int s = 0; s < nscr; s++) {
		if (scr[s].inner) {
			XDestroyWindow(dpy, scr[s].inner);
			scr[s].inner = None;
		}
		if (scr[s].overlay) {
			XCompositeReleaseOverlayWindow(dpy, scr[s].root);
			scr[s].overlay = None;
		}
		if (scr[s].cover) {
			XDestroyWindow(dpy, scr[s].cover);
			scr[s].cover = None;
		}
	}
	mapped = false;
}

static bool is_cover(Window w)
{
	for (int s = 0; s < nscr; s++)
		if (w && (w == scr[s].cover || w == scr[s].inner))
			return true;
	return false;
}

/* Is our cover in the overlay window still above anything else there (a compositor
 * may put its own window there)? */
static void inner_on_top(int s)
{
	Scr *c = &scr[s];
	if (!c->inner)
		return;
	Window r, p, *kids = NULL;
	unsigned int n = 0;
	if (!XQueryTree(dpy, c->overlay, &r, &p, &kids, &n))
		return;
	Window top = n ? kids[n - 1] : None;
	if (kids)
		XFree(kids);
	if (top != c->inner)
		XRaiseWindow(dpy, c->inner);
	XWindowAttributes a;
	if (XGetWindowAttributes(dpy, c->overlay, &a) && a.map_state == IsUnmapped)
		XMapWindow(dpy, c->overlay);
}

/* Is the cover still above everything on the first screen? Checked every second,
 * besides the map and restack events that raise it at once. */
static void check_top(void)
{
	/* The overlay window couldn't be had before, and a compositor draws in it now: our
	 * cover in it, and the lock screen (and the saver) moved there. */
	if (!scr[0].inner && compositor_on(0) && inner_create(0)) {
		XMapWindow(dpy, scr[0].overlay);
		XMapRaised(dpy, scr[0].inner);
		saver_stop();
		ui_stop();
		ui_start();
		if (view == VIEW_SAVER)
			saver_start(host(0), scr[0].w, scr[0].h);
		draw_plain(0);
	}
	inner_on_top(0);
	Window r, p, *kids = NULL;
	unsigned int n = 0;
	if (!XQueryTree(dpy, scr[0].root, &r, &p, &kids, &n))
		return;
	/* (Below the overlay window, which X always keeps first.) */
	if (n && scr[0].overlay && kids[n - 1] == scr[0].overlay)
		n--;
	Window top = n ? kids[n - 1] : None;
	if (kids)
		XFree(kids);
	if (top == scr[0].cover)
		return;
	XWindowAttributes a;
	if (top && XGetWindowAttributes(dpy, top, &a) && a.map_state == IsViewable && a.class == InputOutput)
		raise_covers();
}

/* ---- The grabs ---- */

static bool grab_try(void)
{
	Window r = scr[0].root;
	if (!have_kbd)
		have_kbd = XGrabKeyboard(dpy, r, False, GrabModeAsync, GrabModeAsync, CurrentTime) == GrabSuccess;
	if (!have_ptr)
		have_ptr = XGrabPointer(dpy, r, False, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
					GrabModeAsync, GrabModeAsync, None, view == VIEW_SAVER ? blank : None,
					CurrentTime) == GrabSuccess;
	return have_kbd && have_ptr;
}

static void ungrab(void)
{
	if (have_kbd)
		XUngrabKeyboard(dpy, CurrentTime);
	if (have_ptr)
		XUngrabPointer(dpy, CurrentTime);
	have_kbd = have_ptr = false;
}

/* Another program can hold the keyboard and pointer when the screen locks: an open menu
 * does, and X gives them to no one else until it lets go. What's typed then, the password
 * for one, would go to that program. So the locker doesn't wait for it: the X server is given
 * a second keyboard and pointer, ours alone (XInput 2's master devices), every real one is
 * moved to them, and those are held, all with the server held (XGrabServer), so that no key
 * goes anywhere in between. The other program keeps what it had, a keyboard with no keys, and
 * its menu is as it was when the screen is unlocked, which gives everything back.
 *
 * A window manager's shortcut holds the keyboard too, until its key is let go (Lock Screen's
 * own, say): with a key or a button down, that's waited for, a second at most. After it the
 * keys go to the cover, which has the focus and reads nothing. */
#define OWN_NAME "g4-lock"              /* (X adds " pointer" and " keyboard") */

/* Our own keyboard and pointer, if the X server has them: in use (devices of the person's are
 * attached: this locker's doing, or one's that stopped), or only put by since an earlier time. */
static bool own_find(void)
{
	int n = 0, put_ptr = 0, put_kbd = 0;
	bool used = false;
	own_ptr = own_kbd = spare_ptr = spare_kbd = 0;
	XIDeviceInfo *d = have_xi ? XIQueryDevice(dpy, XIAllDevices, &n) : NULL;
	for (int i = 0; d && i < n; i++) {
		if (d[i].use == XIMasterPointer && !strcmp(d[i].name, OWN_NAME " pointer"))
			put_ptr = d[i].deviceid;
		else if (d[i].use == XIMasterKeyboard && !strcmp(d[i].name, OWN_NAME " keyboard"))
			put_kbd = d[i].deviceid;
		else if (d[i].use == XIMasterPointer && !their_ptr)
			their_ptr = d[i].deviceid, their_kbd = d[i].attachment;
	}
	for (int i = 0; d && i < n; i++)
		if ((d[i].use == XISlavePointer && d[i].attachment == put_ptr) || (d[i].use == XISlaveKeyboard && d[i].attachment == put_kbd))
			used = used || !strstr(d[i].name, "XTEST");
	if (d)
		XIFreeDeviceInfo(d);
	if (!put_ptr || !put_kbd)
		return false;
	if (!used) {
		spare_ptr = put_ptr, spare_kbd = put_kbd;
		return false;
	}
	own_ptr = put_ptr, own_kbd = put_kbd;
	/* Core requests of ours (the grabs, where the pointer is) are about these from now on. */
	XISetClientPointer(dpy, None, own_ptr);
	return true;
}

/* One keyboard's ways to the other: its map, key repeat, Sticky Keys and the like (at first ours has the
 * X server's defaults, until a key is pressed), which of its layouts is in use, and Caps and Num Lock
 * (which X doesn't carry over at all). */
static void keys_carry(int from, int to, bool map)
{
	XkbStateRec st;
	if (map) {
		XkbDescPtr d = XkbGetMap(dpy, XkbAllMapComponentsMask, from);
		if (d) {
			d->device_spec = to;
			XkbSetMap(dpy, XkbAllMapComponentsMask, d);
			d->device_spec = from;
			if (XkbGetControls(dpy, XkbAllControlsMask, d) == Success) {
				d->device_spec = to;
				XkbSetControls(dpy, XkbAllControlsMask, d);
			}
			XkbFreeKeyboard(d, 0, True);
		}
	}
	if (XkbGetState(dpy, from, &st) != Success)
		return;
	XkbLockGroup(dpy, to, st.locked_group);
	XkbLockModifiers(dpy, to, 0xff, st.locked_mods);
}

/* Every real keyboard and pointer to ours: at first, and any plugged in since. */
static void own_adopt(void)
{
	int n = 0;
	XIDeviceInfo *d = XIQueryDevice(dpy, XIAllDevices, &n);
	for (int i = 0; d && i < n; i++) {
		bool ptr = d[i].use == XISlavePointer, kbd = d[i].use == XISlaveKeyboard;
		int to = ptr ? own_ptr : own_kbd;
		/* (Each master's XTEST devices are part of it, and can't be moved.) */
		if (!(ptr || kbd) || d[i].attachment == to || strstr(d[i].name, "XTEST"))
			continue;
		XIAnyHierarchyChangeInfo c = {.attach = {.type = XIAttachSlave, .deviceid = d[i].deviceid, .new_master = to}};
		XIChangeHierarchy(dpy, &c, 1);
	}
	if (d)
		XIFreeDeviceInfo(d);
	next_adopt = now() + 1;
}

/* Our two made. X then notes the new keyboard's layout, its default, as everyone's (the root window's
 * _XKB_RULES_NAMES, which System Settings goes by): that's put back. */
static void own_make(void)
{
	char name[] = OWN_NAME;
	XIAnyHierarchyChangeInfo c = {.add = {.type = XIAddMaster, .name = name, .send_core = True, .enable = True}};
	Atom rules = XInternAtom(dpy, "_XKB_RULES_NAMES", False), type = None;
	int format = 0;
	unsigned long n = 0, left;
	unsigned char *was = NULL;
	bool had = XGetWindowProperty(dpy, DefaultRootWindow(dpy), rules, 0, 1024, False, XA_STRING, &type, &format, &n, &left, &was) == Success &&
		   type == XA_STRING && format == 8;
	XIChangeHierarchy(dpy, &c, 1);
	XSync(dpy, False);
	if (had)
		XChangeProperty(dpy, DefaultRootWindow(dpy), rules, XA_STRING, 8, PropModeReplace, was, (int)n);
	if (was)
		XFree(was);
}

static bool grab_with_own(void)
{
	if (!have_xi)
		return false;
	XGrabServer(dpy);
	ungrab();
	bool used = own_find();
	if (!used && !spare_ptr) {
		own_make();
		own_find();
	}
	if (!own_ptr && spare_ptr) {
		own_ptr = spare_ptr, own_kbd = spare_kbd;
		XISetClientPointer(dpy, None, own_ptr);
	}
	if (own_ptr) {
		say("another program won't let go of the keyboard or pointer: using our own");
		if (!used)
			keys_carry(their_kbd, own_kbd, true);
		own_adopt();
		/* (The pointer that's left behind: out of the way.) */
		XIWarpPointer(dpy, their_ptr, None, scr[0].root, 0, 0, 0, 0, scr[0].w - 1, scr[0].h - 1);
	}
	grab_try();
	XUngrabServer(dpy);
	XFlush(dpy);
	return have_kbd && have_ptr;
}

/* Everyone's keyboards and pointers back where they were (after ungrab). Our two stay, with nothing
 * attached and out of sight, until the X server goes: a program that has just heard of them (GTK
 * sets its cursors for every pointer there is) would be stopped by an X error if they went. */
static void own_release(void)
{
	if (!own_ptr)
		return;
	int n = 0;
	double x = 0, y = 0, wx, wy;
	Window r, c;
	XIButtonState b;
	XIModifierState m;
	XIGroupState g;
	b.mask = NULL;
	XGrabServer(dpy);
	if (XIQueryPointer(dpy, own_ptr, scr[0].root, &r, &c, &x, &y, &wx, &wy, &b, &m, &g))
		XIWarpPointer(dpy, their_ptr, None, scr[0].root, 0, 0, 0, 0, x, y);
	free(b.mask);
	keys_carry(own_kbd, their_kbd, false);
	XIDeviceInfo *d = XIQueryDevice(dpy, XIAllDevices, &n);
	for (int i = 0; d && i < n; i++) {
		bool ptr = d[i].use == XISlavePointer, kbd = d[i].use == XISlaveKeyboard;
		if (!(ptr || kbd) || d[i].attachment != (ptr ? own_ptr : own_kbd) || strstr(d[i].name, "XTEST"))
			continue;
		XIAnyHierarchyChangeInfo h = {.attach = {.type = XIAttachSlave, .deviceid = d[i].deviceid, .new_master = ptr ? their_ptr : their_kbd}};
		XIChangeHierarchy(dpy, &h, 1);
	}
	if (d)
		XIFreeDeviceInfo(d);
	XISetFocus(dpy, own_kbd, None, CurrentTime);
	XIWarpPointer(dpy, own_ptr, None, scr[0].root, 0, 0, 0, 0, scr[0].w - 1, scr[0].h - 1);
	XISetClientPointer(dpy, None, their_ptr);
	XUngrabServer(dpy);
	XFlush(dpy);
	spare_ptr = own_ptr, spare_kbd = own_kbd;
	own_ptr = own_kbd = 0;
}

/* Is a key or a button down? */
static bool pressed(void)
{
	char keys[32];
	Window r, c;
	int rx, ry, wx, wy;
	unsigned int m = 0;
	XQueryKeymap(dpy, keys);
	for (int i = 0; i < 32; i++)
		if (keys[i])
			return true;
	XQueryPointer(dpy, scr[0].root, &r, &c, &rx, &ry, &wx, &wy, &m);
	return m & (Button1Mask | Button2Mask | Button3Mask | Button4Mask | Button5Mask);
}

/* The keyboard and pointer, whoever has them. Asked again (lock_timers) until they're ours. */
static bool grab_take(bool first)
{
	if (first)
		grab_since = now();
	if (grab_try())
		return true;
	return (now() - grab_since > 1 || !pressed()) && grab_with_own();
}

/* Try for a while (the screen saver, before it needs the password: it can wait). */
static bool grab_wait(double seconds)
{
	double end = now() + seconds;
	while (!grab_try()) {
		if (now() > end)
			return false;
		usleep(50000);
	}
	return true;
}

/* The lock screen's window, if it's ready and it's wanted: shown over the saver. */
static void show_ui(void)
{
	if (!ui_win)
		return;
	if (view == VIEW_PASSWORD && ui_ready)
		XMapRaised(dpy, ui_win);
	else
		XUnmapWindow(dpy, ui_win);
}

static void set_view(int v)
{
	if (view == v)
		return;
	view = v;
	if (have_ptr)
		XChangeActivePointerGrab(dpy, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
					 v == VIEW_SAVER ? blank : None, CurrentTime);
	if (v == VIEW_SAVER) {
		Window r, c;
		int wx, wy;
		unsigned int m;
		XQueryPointer(dpy, scr[0].root, &r, &c, &saver_x, &saver_y, &wx, &wy, &m);
		show_ui();
		saver_start(host(0), scr[0].w, scr[0].h);
	} else {
		/* Someone is back: the lock screen first, then the saver goes. */
		show_ui();
		saver_stop();
	}
	XFlush(dpy);
	redraw();
}

/* ---- Locking and unlocking ---- */

static void dismiss(void)
{
	saver_stop();
	ui_stop();
	if (auth_pid) {
		kill(auth_pid, SIGKILL);
		auth_pid = 0;
	}
	if (auth_out >= 0)
		close(auth_out);
	auth_out = -1;
	covers_destroy();
	ungrab();
	own_release();
	/* The keys back where they were. (Errors, if that window has gone, are ignored.) */
	if (old_focus != None && old_focus != PointerRoot)
		XSetInputFocus(dpy, old_focus, RevertToPointerRoot, CurrentTime);
	old_focus = None;
	shown = false;
	view = VIEW_PASSWORD;
	wipe();
	pw_chars = 0;
	dark = false;
	message[0] = 0;
	XFlush(dpy);
}

static void unlock(void)
{
	say("unlocked");
	locked = false;
	failures = 0;
	wait_until = 0;
	state_clear();
	dismiss();
	set_state("unlocked");
	idle_activity();
}

static void remember_focus(void)
{
	int revert;
	Window f = None;
	XGetInputFocus(dpy, &f, &revert);
	old_focus = is_cover(f) ? None : f;
}

/* After a restart: the wrong tries so far (from the note), so the wait after
 * several isn't reset by the locker stopping. */
void lock_restore_failures(int n)
{
	failures = n > 0 ? n : 0;
	/* (A wait that was under way starts again in full.) */
	if (delay_for(failures)) {
		wait_until = now() + delay_for(failures);
		wait_shown = 0;
	}
}

void lock_now(bool relock)
{
	if (locked)
		return;
	if (shown) {                    /* the screen saver: the password is now needed */
		saver_to_locked();
		return;
	}
	if (relock)
		say("locking again: the last locker stopped while the screen was locked");
	else
		set_state("locking");
	remember_focus();
	locked = shown = true;
	ui_hangs = 0;
	view = VIEW_PASSWORD;
	last_input = now();
	dark = false;
	wipe();
	pw_chars = 0;
	message[0] = 0;
	/* Black at once, whoever holds the keyboard; then the keyboard and pointer, for as long as
	 * it takes; and the lock screen over the black as soon as it has drawn itself. */
	covers_create();
	covers_map();
	XSync(dpy, False);
	own_find();
	grab_take(true);
	next_grab_try = now() + .02;
	/* (The note says the screen is covered: g4-sleep waits for it before the Mac sleeps.) */
	state_write(failures);
	ui_start();
}

bool saver_show(void)
{
	if (shown)
		return true;
	set_state("saver");
	if (!grab_wait(1.0)) {
		ungrab();
		set_state("unlocked");
		return false;
	}
	remember_focus();
	shown = true;
	locked = false;
	view = VIEW_PASSWORD;
	last_input = now();
	covers_create();
	set_view(VIEW_SAVER);
	covers_map();
	return true;
}

void saver_to_locked(void)
{
	if (locked || !shown)
		return;
	locked = true;
	ui_hangs = 0;
	state_write(failures);
	if (mapped)
		set_state("locked");
	ui_start();                     /* ready behind the saver for when someone is back */
}

void saver_hide(void)
{
	if (locked || !shown)
		return;
	dismiss();
	set_state("unlocked");
	idle_activity();
}

void lock_wake(void)
{
	if (!shown || view != VIEW_SAVER)
		return;
	if (locked)
		set_view(VIEW_PASSWORD);
	else
		saver_hide();
}

/* ---- The password ---- */

/* After three wrong passwords, a wait: 5 seconds, doubling each time, to 5 minutes. */
static int delay_for(int n)
{
	int d = n < 3 ? 0 : 5 << (n - 3 < 6 ? n - 3 : 6);
	return d > 300 ? 300 : d;
}


static void failed(const char *why)
{
	failures++;
	state_write(failures);
	pw_chars = 0;
	wipe();
	int delay = delay_for(failures);
	wait_until = delay ? now() + delay : 0;
	wait_shown = 0;
	if (why && *why)
		snprintf(message, sizeof message, "%s", why);
	else if (delay)
		snprintf(message, sizeof message, delay >= 120 ? "Too many tries. Try again in %d minutes." : "Too many tries. Try again in %d seconds.",
			 delay >= 120 ? (delay + 59) / 60 : delay);
	else
		snprintf(message, sizeof message, "That didn't match. Try again.");
	say("a wrong password (%d in a row)", failures);
	ui_send("wrong");
	redraw();
}

static void auth_done(int status)
{
	/* What it said: "msg TEXT" lines from PAM, then "ok" or "fail". */
	if (auth_out >= 0) {
		ssize_t n;
		while (auth_len < sizeof auth_buf - 1 && (n = read(auth_out, auth_buf + auth_len, sizeof auth_buf - 1 - auth_len)) > 0)
			auth_len += n;
		close(auth_out);
		auth_out = -1;
	}
	auth_buf[auth_len] = 0;
	bool ok_line = false;
	char said[200] = "";
	for (char *l = strtok(auth_buf, "\n"); l; l = strtok(NULL, "\n")) {
		if (!strcmp(l, "ok"))
			ok_line = true;
		else if (!strncmp(l, "msg ", 4) && strlen(said) + strlen(l) < sizeof said - 2) {
			/* PAM's own words (an account locked after many tries, say), joined up. */
			if (said[0])
				strcat(said, " ");
			strcat(said, l + 4);
		}
	}
	explicit_bzero(auth_buf, sizeof auth_buf);
	auth_len = 0;
	auth_pid = 0;
	/* Only a helper that ran to the end, said so, and exited 0 unlocks. */
	if (ok_line && WIFEXITED(status) && WEXITSTATUS(status) == 0) {
		unlock();
		return;
	}
	if (WIFEXITED(status) && WEXITSTATUS(status) == 127)
		failed("The password couldn't be checked (g4-lock-auth is missing).");
	else if (!WIFEXITED(status))
		failed("The password couldn't be checked. Try again.");
	else
		failed(said);
}

static void submit(void)
{
	if (auth_pid)
		return;
	int in[2], out[2];
	if (pipe2(in, O_CLOEXEC) < 0)
		return;
	if (pipe2(out, O_CLOEXEC) < 0) {
		close(in[0]);
		close(in[1]);
		return;
	}
	char *argv[] = {"g4-lock-auth", NULL};
	pid_t pid = spawn(LIBEXEC "/g4-lock-auth", argv, in[0], out[1], false, NULL);
	close(in[0]);
	close(out[1]);
	if (pid < 0) {
		close(in[1]);
		close(out[0]);
		failed("The password couldn't be checked. Try again.");
		return;
	}
	/* At most PW_MAX bytes: a pipe takes them all at once. */
	ssize_t left = pw_len;
	const char *p = pw;
	while (left > 0) {
		ssize_t n = write(in[1], p, left);
		if (n <= 0)
			break;
		p += n;
		left -= n;
	}
	close(in[1]);
	wipe();                         /* (the dots stay while it's checked) */
	auth_pid = pid;
	auth_out = out[0];
	fcntl(auth_out, F_SETFL, O_NONBLOCK);
	auth_started = now();
	auth_len = 0;
	message[0] = 0;
	redraw();
}

static int utf8_from_latin1(const char *in, int n, char *out, int room)
{
	int k = 0;
	for (int i = 0; i < n; i++) {
		unsigned char c = in[i];
		if (c < 0x80) {
			if (k + 1 > room) break;
			out[k++] = c;
		} else {
			if (k + 2 > room) break;
			out[k++] = 0xc0 | c >> 6;
			out[k++] = 0x80 | (c & 0x3f);
		}
	}
	return k;
}

static void key_press(XKeyEvent *e)
{
	char buf[64];
	KeySym ks = NoSymbol;
	int n = 0;
	if (xic) {
		Status st = XLookupNone;
		n = Xutf8LookupString(xic, e, buf, sizeof buf - 1, &ks, &st);
		if (st == XBufferOverflow || st == XLookupNone || st == XLookupKeySym)
			n = 0;
		if (st == XLookupChars)
			ks = NoSymbol;
	} else {
		char l1[32];
		int m = XLookupString(e, l1, sizeof l1, &ks, NULL);
		n = utf8_from_latin1(l1, m, buf, sizeof buf - 1);
		explicit_bzero(l1, sizeof l1);
	}
	if (n < 0)
		n = 0;

	last_input = now();
	dark = false;
	idle_activity();
	Window r, c;
	int rx, ry, wx, wy;
	unsigned int mods = 0;
	XQueryPointer(dpy, scr[0].root, &r, &c, &rx, &ry, &wx, &wy, &mods);
	bool caps_now = mods & LockMask;
	if (caps_now != caps) {
		caps = caps_now;
		redraw();
	}

	if (view == VIEW_SAVER) {       /* the key that wakes it isn't typed */
		lock_wake();
		goto done;
	}
	if (!locked || auth_pid || now() < wait_until)
		goto done;              /* checking, or waiting after wrong ones: keys are dropped */

	if (ks == XK_Return || ks == XK_KP_Enter || ks == XK_ISO_Enter) {
		submit();
		goto done;
	}
	if (ks == XK_Escape || ((e->state & ControlMask) && (ks == XK_u || ks == XK_U))) {
		wipe();
		pw_chars = 0;
	} else if (ks == XK_BackSpace) {
		while (pw_len > 0 && ((unsigned char)pw[pw_len - 1] & 0xc0) == 0x80)
			pw[--pw_len] = 0;
		if (pw_len > 0) {
			pw[--pw_len] = 0;
			pw_chars--;
		}
	} else if (n > 0 && !(e->state & ControlMask) && (unsigned char)buf[0] >= 0x20 && buf[0] != 0x7f) {
		if (pw_len + n < PW_MAX) {
			memcpy(pw + pw_len, buf, n);
			pw_len += n;
			for (int i = 0; i < n; i++)
				if (((unsigned char)buf[i] & 0xc0) != 0x80)
					pw_chars++;
		}
	} else {
		goto done;
	}
	if (message[0] && !wait_until)
		message[0] = 0;
	redraw();
done:
	explicit_bzero(buf, sizeof buf);
}

/* ---- Events ---- */

static void root_resized(int s, int w, int h)
{
	if (scr[s].w == w && scr[s].h == h)
		return;
	scr[s].w = w;
	scr[s].h = h;
	/* A screen plugged in while locked makes the root bigger: the cover follows. */
	if (scr[s].cover)
		XMoveResizeWindow(dpy, scr[s].cover, 0, 0, w, h);
	if (scr[s].inner)
		XMoveResizeWindow(dpy, scr[s].inner, 0, 0, w, h);
	if (s == 0)
		saver_resize(w, h);
}

void lock_event(XEvent *e)
{
	switch (e->type) {
	case KeyPress:
		if (shown)
			key_press(&e->xkey);
		break;
	case ButtonPress:
	case MotionNotify:
		if (!shown)
			break;
		if (e->type == MotionNotify && view == VIEW_SAVER && saver_x >= 0 &&
		    abs(e->xmotion.x_root - saver_x) < 6 && abs(e->xmotion.y_root - saver_y) < 6)
			break;          /* a nudge of the table isn't someone back */
		last_input = now();
		dark = false;
		idle_activity();
		lock_wake();
		break;
	case Expose:
		if (e->xexpose.count == 0)
			for (int s = 0; s < nscr; s++)
				if (e->xexpose.window == host(s))
					draw_plain(s);
		break;
	case VisibilityNotify:
		if (is_cover(e->xvisibility.window) && e->xvisibility.state != VisibilityUnobscured)
			need_raise = true;
		break;
	case MapNotify:
		if (!is_cover(e->xmap.window))
			need_raise = true;
		break;
	case UnmapNotify:
		/* Only we take the cover down: anyone else who does, it goes straight back. */
		if (is_cover(e->xunmap.window) && mapped && e->xunmap.event != e->xunmap.window) {
			say("something unmapped the cover: putting it back");
			XMapRaised(dpy, e->xunmap.window);
			XSetInputFocus(dpy, scr[0].cover, RevertToPointerRoot, CurrentTime);
		}
		for (int s = 0; s < nscr; s++)
			if (e->xunmap.window == scr[s].overlay && scr[s].overlay && scr[s].inner && mapped)
				XMapWindow(dpy, scr[s].overlay);
		for (int s = 0; s < nscr; s++)
			if (e->xunmap.window == scr[s].inner && scr[s].inner && mapped) {
				say("something unmapped the cover over everything: putting it back");
				XMapRaised(dpy, scr[s].inner);
			}
		break;
	case DestroyNotify:
		for (int s = 0; s < nscr; s++)
			if (e->xdestroywindow.window == scr[s].inner && scr[s].inner) {
				/* (Gone with the overlay window, or destroyed: made again, the lock
				 * screen and saver with it.) */
				say("the cover over everything went: making it again");
				scr[s].inner = None;
				if (s == 0) {
					saver_stop();
					ui_stop();
				}
				if (shown && inner_create(s)) {
					XMapWindow(dpy, scr[s].overlay);
					XMapRaised(dpy, scr[s].inner);
				}
				if (s == 0 && shown) {
					if (view == VIEW_SAVER)
						saver_start(host(0), scr[0].w, scr[0].h);
					ui_start();
					draw_plain(0);
				}
			}
		for (int s = 0; s < nscr; s++)
			if (e->xdestroywindow.window == scr[s].cover && scr[s].cover && e->xdestroywindow.event == scr[s].root) {
				say("something destroyed the cover: making it again");
				scr[s].cover = None;
				if (s == 0) {
					saver_stop();
					ui_stop();
				}
				covers_create();
				covers_map();
				if (s == 0) {
					if (view == VIEW_SAVER)
						saver_start(host(0), scr[0].w, scr[0].h);
					ui_start();
				}
			}
		break;
	case ConfigureNotify:
		for (int s = 0; s < nscr; s++)
			if (e->xconfigure.window == scr[s].root) {
				root_resized(s, e->xconfigure.width, e->xconfigure.height);
				return;
			}
		if (!is_cover(e->xconfigure.window))
			need_raise = true;
		break;
	case CirculateNotify:
	case ReparentNotify:
		need_raise = true;
		break;
	case ClientMessage:
		if (e->xclient.window == owner && e->xclient.message_type == a_cmd && e->xclient.data.l[0] == 1) {
			say("asked to lock (g4-lock --now)");
			lock_now(false);
		}
		break;
	case SelectionClear:
		say("another program took the lock screen's selection");
		break;
	case MappingNotify:
		XRefreshKeyboardMapping(&e->xmapping);
		break;
	}
}

/* ---- The children's pipes ---- */

int lock_poll_fds(struct pollfd *fds)
{
	int n = 0;
	if (ui_out >= 0)
		fds[n++] = (struct pollfd){.fd = ui_out, .events = POLLIN};
	if (auth_out >= 0)
		fds[n++] = (struct pollfd){.fd = auth_out, .events = POLLIN};
	return n;
}

void lock_fds_ready(struct pollfd *fds, int n)
{
	for (int i = 0; i < n; i++) {
		if (!fds[i].revents)
			continue;
		if (fds[i].fd == ui_out && ui_out >= 0) {
			ssize_t k = read(ui_out, ui_buf + ui_len, sizeof ui_buf - 1 - ui_len);
			if (k <= 0) {
				if (k == 0) {   /* it closed its side: it's going */
					close(ui_out);
					ui_out = -1;
				}
				continue;
			}
			ui_len += k;
			ui_buf[ui_len] = 0;
			char *nl;
			while ((nl = strchr(ui_buf, '\n'))) {
				*nl = 0;
				unsigned long id = 0;
				unsigned n = 0;
				if (!ui_ready && sscanf(ui_buf, "ready %lx", &id) == 1) {
					/* Its window, if it really is inside our cover. */
					Window r, parent = None, *kids = NULL;
					unsigned int nk;
					if (XQueryTree(dpy, id, &r, &parent, &kids, &nk) && parent == host(0))
						ui_win = id;
					if (kids)
						XFree(kids);
					ui_ready = ui_win != None;
					next_ping = now() + 2;
					show_ui();
					if (shown && !mapped)
						covers_map();
				} else if (sscanf(ui_buf, "pong %u", &n) == 1) {
					pong_got = n;
				}
				memmove(ui_buf, nl + 1, ui_len - (nl + 1 - ui_buf) + 1);
				ui_len -= nl + 1 - ui_buf;
			}
			if (ui_len >= sizeof ui_buf - 1)
				ui_len = 0;
		} else if (fds[i].fd == auth_out && auth_out >= 0) {
			ssize_t k = read(auth_out, auth_buf + auth_len, sizeof auth_buf - 1 - auth_len);
			if (k > 0)
				auth_len += k;
			else if (k == 0) {
				close(auth_out);
				auth_out = -1;
			}
		}
	}
}

void lock_child_exited(pid_t pid, int status)
{
	if (saver_child_exited(pid, status))
		return;
	if (pid == auth_pid && pid) {
		auth_done(status);
		return;
	}
	if (pid != ui_pid || !pid)
		return;                 /* an old lock screen, already replaced */
	ui_pid = 0;
	ui_close();
	if (!shown)
		return;
	double t = now();
	if (t - ui_deaths_since > 60) {
		ui_deaths = 0;
		ui_deaths_since = t;
	}
	/* Started again, sooner or later; but not until the next lock after five stops in a minute,
	 * nor when a second one hangs, too: the plain one shows what's typed, a picture that stands
	 * still doesn't. */
	bool again = ++ui_deaths <= 5 && ui_hangs < 2;
	if (again)
		ui_restart_at = t + .25 * (1 << (ui_deaths - 1));
	say("the lock screen stopped (%s %d): the plain one %s", WIFSIGNALED(status) ? "signal" : "status",
	    WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status), again ? "until it's back" : "until the next lock");
	if (!mapped)
		covers_map();
	draw_plain(0);
}

/* ---- Timers ---- */

static void at(double *next, double t)
{
	if (t < *next)
		*next = t;
}

void lock_timers(double t, double *next)
{
	if (need_raise) {
		need_raise = false;
		if (shown && mapped)
			raise_covers();
	}
	if (!shown)
		return;
	if (!mapped) {
		if (t >= map_by)
			covers_map();
		else
			at(next, map_by);
	}
	if (locked && !(have_kbd && have_ptr)) {
		if (t >= next_grab_try) {
			if (grab_take(false))
				say("the keyboard and pointer are held");
			next_grab_try = t + (t - grab_since < 2 ? .02 : .1);
		}
		at(next, next_grab_try);
	}
	if (locked && own_ptr) {        /* (a keyboard plugged in goes to everyone's at first) */
		if (t >= next_adopt)
			own_adopt();
		at(next, next_adopt);
	}
	if (ui_restart_at && !ui_pid) {
		if (t >= ui_restart_at) {
			ui_restart_at = 0;
			ui_start();
		} else {
			at(next, ui_restart_at);
		}
	}
	/* Is the lock screen still answering? One that hangs is killed (the plain
	 * screen shows) and started again. */
	static double looked;
	if (t - looked > 5 && ping_sent != pong_got)
		ping_at = t;    /* it's the locker that was held up: the answer may be there, unread */
	looked = t;
	if (ui_pid && ui_ready) {
		if (t >= next_ping) {
			if (ping_sent != pong_got && t - ping_at > lock_patience()) {
				say("the lock screen hasn't answered for %.0f seconds: ending it", t - ping_at);
				ui_kill_now();
			} else if (ping_sent == pong_got) {
				ui_send("ping %u", ++ping_sent);
				ping_at = t;
			}
			next_ping = t + 2;
		}
		at(next, next_ping);
	}
	saver_timers(t, next);
	if (mapped) {
		if (t >= next_raise_check) {
			check_top();
			next_raise_check = t + 1;
		}
		at(next, next_raise_check);
	}
	if (wait_until) {
		int left = (int)ceil(wait_until - t);
		if (left <= 0) {
			wait_until = 0;
			message[0] = 0;
			redraw();
		} else if (left != wait_shown) {
			wait_shown = left;
			snprintf(message, sizeof message, "Too many tries. Try again in %d second%s.", left, left == 1 ? "" : "s");
			redraw();
		}
		at(next, t + .25);
	}
	if (auth_pid && t - auth_started > 60) {
		say("the password check took too long: stopped");
		kill(auth_pid, SIGKILL);
		auth_started = t;       /* (its end comes with SIGCHLD) */
	}
	/* A minute on the lock screen with nothing typed: what was typed goes, and the
	 * screen turns off (if it turns off at all). */
	if (locked && view == VIEW_PASSWORD && !auth_pid && !dark) {
		if (t - last_input >= 60) {
			dark = true;
			if (pw_chars) {
				wipe();
				pw_chars = 0;
				redraw();
			}
			if (settings.screen_saver > 0)
				set_view(VIEW_SAVER);
			else if (settings.display_sleep > 0)
				display_off();
		} else {
			at(next, last_input + 60);
		}
	}
}

/* ---- Starting ---- */

static unsigned long colour(int s, int r, int g, int b)
{
	XColor c = {.red = r * 257, .green = g * 257, .blue = b * 257, .flags = DoRed | DoGreen | DoBlue};
	Colormap cm = DefaultColormap(dpy, s);
	return XAllocColor(dpy, cm, &c) ? c.pixel : (r + g + b > 382 ? WhitePixel(dpy, s) : BlackPixel(dpy, s));
}

static bool owner_is_session(Window w)
{
	Atom type;
	int format;
	unsigned long n, left;
	unsigned char *v = NULL;
	bool yes = false;
	if (XGetWindowProperty(dpy, w, a_mode, 0, 16, False, XA_STRING, &type, &format, &n, &left, &v) == Success && v)
		yes = n == 7 && !memcmp(v, "session", 7);
	if (v)
		XFree(v);
	return yes;
}

bool lock_init(bool session)
{
	a_state = XInternAtom(dpy, STATE_ATOM, False);
	a_owners = XInternAtom(dpy, "_G4_LOCK_OWNERS", False);
	a_instance = XInternAtom(dpy, "_G4_LOCK_INSTANCE", False);
	a_mode = XInternAtom(dpy, "_G4_LOCK_MODE", False);
	a_cmd = XInternAtom(dpy, "_G4_LOCK_COMMAND", False);
	a_sel = XInternAtom(dpy, "_G4_LOCK_S0", False);
	a_bypass = XInternAtom(dpy, "_NET_WM_BYPASS_COMPOSITOR", False);
	a_cm = XInternAtom(dpy, "_NET_WM_CM_S0", False);
	int ev, er, major = 0, minor = 2;
	have_composite = XCompositeQueryExtension(dpy, &ev, &er) && XCompositeQueryVersion(dpy, &major, &minor) &&
			 (major > 0 || minor >= 3);       /* (the overlay window: Composite 0.3) */

	int xi_major = 2, xi_minor = 0;
	have_xi = XQueryExtension(dpy, "XInputExtension", &major, &ev, &er) &&
		  XIQueryVersion(dpy, &xi_major, &xi_minor) == Success;

	nscr = ScreenCount(dpy) < MAX_SCREENS ? ScreenCount(dpy) : MAX_SCREENS;
	font = XLoadQueryFont(dpy, "9x15bold");
	if (!font)
		font = XLoadQueryFont(dpy, "fixed");
	for (int s = 0; s < nscr; s++) {
		Scr *c = &scr[s];
		c->root = RootWindow(dpy, s);
		c->w = DisplayWidth(dpy, s);
		c->h = DisplayHeight(dpy, s);
		c->bg = colour(s, 0, 0, 0);             /* black: the cover of last resort, as the overlay's */
		c->fg = colour(s, 255, 255, 255);
		c->grey = colour(s, 190, 196, 214);
		c->gc = XCreateGC(dpy, c->root, 0, NULL);
		XVisualInfo vi;
		if (XMatchVisualInfo(dpy, s, 32, TrueColor, &vi)) {
			c->argb = vi.visual;
			c->argb_cmap = XCreateColormap(dpy, c->root, vi.visual, AllocNone);
		}
		if (font)
			XSetFont(dpy, c->gc, font->fid);
		/* Windows mapped or restacked (to raise the cover over them), and the root's
		 * own size (a screen plugged in). */
		XSelectInput(dpy, c->root, SubstructureNotifyMask | StructureNotifyMask);
	}
	Pixmap none = XCreatePixmap(dpy, scr[0].root, 1, 1, 1);
	XColor black = {0};
	blank = XCreatePixmapCursor(dpy, none, none, &black, &black, 0, 0);
	XFreePixmap(dpy, none);

	XSetWindowAttributes a = {.override_redirect = True};
	owner = XCreateWindow(dpy, scr[0].root, -10, -10, 1, 1, 0, CopyFromParent, InputOutput, CopyFromParent,
			      CWOverrideRedirect, &a);
	XChangeProperty(dpy, owner, a_instance, XA_STRING, 8, PropModeReplace, (unsigned char *)"g4-lock", 7);
	XChangeProperty(dpy, owner, a_mode, XA_STRING, 8, PropModeReplace,
			(unsigned char *)(session ? "session" : "now"), session ? 7 : 3);

	/* One locker for each display. The session's own waits for one that `g4-lock
	 * --now` started alone to finish; any other leaves it be. */
	for (bool told = false;;) {
		Window cur = XGetSelectionOwner(dpy, a_sel);
		if (cur == None) {
			XSetSelectionOwner(dpy, a_sel, owner, CurrentTime);
			if (XGetSelectionOwner(dpy, a_sel) == owner)
				break;
			continue;
		}
		if (!session || owner_is_session(cur)) {
			XDestroyWindow(dpy, owner);
			XFlush(dpy);
			return false;
		}
		if (!told)
			say("waiting for the lock screen that's up to finish");
		told = true;
		usleep(500000);
	}

	/* Keys as the person types them (their keyboard's layout, dead keys), through
	 * Xlib's own input method: never an input method server, which would see them. */
	XIM xim = XOpenIM(dpy, NULL, NULL, NULL);
	if (xim)
		xic = XCreateIC(xim, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
				XNClientWindow, owner, XNFocusWindow, scr[0].root, NULL);
	if (xic)
		XSetICFocus(xic);
	else
		say("no input method: keys are read as Latin-1");

	/* The password is never swapped out. (If memory can't be locked, carry on.) */
	mlock(pw, sizeof pw);
	/* Our windows stay if we're killed: the cover keeps the screen hidden until the
	 * next locker takes over (and clears away what this one leaves). */
	XSetCloseDownMode(dpy, RetainPermanent);
	XFlush(dpy);
	return true;
}

/* The windows of lockers that stopped, which the X server kept: gone, now that this
 * one is running (and, if the screen was locked, has its own cover up). */
void lock_cleanup_retained(void)
{
	/* (And its keyboard and pointer, if it had its own: everyone's devices back.) */
	if (!locked && own_find())
		own_release();
	Atom type;
	int format;
	unsigned long n = 0, left;
	unsigned char *v = NULL;
	Window *old = NULL;
	if (XGetWindowProperty(dpy, scr[0].root, a_owners, 0, 64, False, XA_WINDOW, &type, &format, &n, &left, &v) == Success &&
	    v && format == 32)
		old = (Window *)v;
	else
		n = 0;
	/* Ourselves first, so if this one stops part-way the next clears up both. */
	XChangeProperty(dpy, scr[0].root, a_owners, XA_WINDOW, 32, PropModeAppend, (unsigned char *)&owner, 1);
	for (unsigned long i = 0; i < n; i++) {
		if (old[i] == owner || old[i] == None)
			continue;
		unsigned char *mark = NULL;
		unsigned long mn = 0;
		if (XGetWindowProperty(dpy, old[i], a_instance, 0, 4, False, XA_STRING, &type, &format, &mn, &left, &mark) == Success &&
		    mark && mn == 7 && !memcmp(mark, "g4-lock", 7) && XGetSelectionOwner(dpy, a_sel) != old[i]) {
			say("clearing away a stopped locker's windows");
			XKillClient(dpy, old[i]);
		}
		if (mark)
			XFree(mark);
	}
	if (v)
		XFree(v);
	XChangeProperty(dpy, scr[0].root, a_owners, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&owner, 1);
	XSync(dpy, False);
}

void lock_finish(void)
{
	if (shown && !locked)
		saver_hide();
	if (!locked) {
		set_state("unlocked");
		/* Leaving normally: nothing of ours is kept. */
		XSetCloseDownMode(dpy, DestroyAll);
	}
	XSync(dpy, False);
}
