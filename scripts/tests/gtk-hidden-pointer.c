/* The test of gtk-hidden-pointer.sh: a GTK window with a one-line field, a text of several lines, an empty part and a part that hides the pointer
 * itself, as a film does; and another program that types, moves the pointer and looks at what X shows of it. */
#include <gtk/gtk.h>
#include <signal.h>
#include <stdarg.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/Xfixes.h>

/* ---- The window: 400 x 400 at 100,100. The field, the text, the empty part and the film are 100 lines each. */
static int told[2];

static gboolean on_move(GtkWidget *w, GdkEvent *e, gpointer u)
{
	(void)w; (void)e; (void)u;
	return write(told[1], "m", 1) != 1;
}

static void window(void)
{
	gtk_init(NULL, NULL);
	GtkWidget *w = gtk_window_new(GTK_WINDOW_POPUP), *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *part[] = {gtk_entry_new(), gtk_text_view_new(), gtk_event_box_new(), gtk_event_box_new()};
	for (int i = 0; i < 4; i++) {
		gtk_widget_set_size_request(part[i], 400, 100);
		gtk_box_pack_start(GTK_BOX(box), part[i], FALSE, FALSE, 0);
	}
	gtk_container_add(GTK_CONTAINER(w), box);
	gtk_widget_add_events(part[2], GDK_POINTER_MOTION_MASK);
	g_signal_connect(part[2], "motion-notify-event", G_CALLBACK(on_move), NULL);
	gtk_window_move(GTK_WINDOW(w), 100, 100);
	gtk_widget_show_all(w);
	GdkCursor *none = gdk_cursor_new_from_name(gtk_widget_get_display(w), "none");
	gdk_window_set_cursor(gtk_widget_get_window(part[3]), none);
	gtk_main();
}

/* ---- The other program ---- */
static Display *d;
static int failed;

static void nap(int ms) { nanosleep(&(struct timespec){ms / 1000, ms % 1000 * 1000000L}, NULL); }
static void go(int x, int y) { XTestFakeMotionEvent(d, -1, x, y, 0); XFlush(d); }
static void click(void) { XTestFakeButtonEvent(d, 1, 1, 0); XTestFakeButtonEvent(d, 1, 0, 0); XFlush(d); }

static void type(void)
{
	for (KeySym s = XK_a; s < XK_d; s++) {
		XTestFakeKeyEvent(d, XKeysymToKeycode(d, s), 1, 0);
		XTestFakeKeyEvent(d, XKeysymToKeycode(d, s), 0, 0);
	}
	XFlush(d);
}

static int hidden(void)
{
	XFixesCursorImage *i = XFixesGetCursorImage(d);
	int e = 1;
	for (int k = 0; i && e && k < i->width * i->height; k++)
		e = !(i->pixels[k] & 0xff000000UL);
	if (i)
		XFree(i);
	return e;
}

/* The pointer becomes hidden (or not) within a second, and still is a moment later. */
static int becomes(int want)
{
	for (int t = 0; t < 100 && hidden() != want; t++)
		nap(10);
	nap(100);
	return hidden() == want;
}

/* Typed in the field (or text) at X, Y, with the pointer over it: so it's hidden. */
static int write_at(int x, int y)
{
	go(x - 5, y); nap(100); go(x - 1, y); nap(50); click(); nap(100);
	type();
	return becomes(1);
}

G_GNUC_PRINTF(2, 3) static void ok(int good, const char *what, ...)
{
	va_list a;
	va_start(a, what);
	printf("%s  ", good ? "PASS" : "FAIL");
	vprintf(what, a);
	puts("");
	va_end(a);
	fflush(stdout);
	failed += !good;
}

/* A byte for each movement that the empty part was told of: is there any within MS? */
static int heard(int ms)
{
	fd_set s;
	FD_ZERO(&s);
	FD_SET(told[0], &s);
	char b[64];
	return select(told[0] + 1, &s, NULL, NULL, &(struct timeval){ms / 1000, ms % 1000 * 1000}) > 0 && read(told[0], b, sizeof b) > 0;
}

int main(void)
{
	if (pipe(told))
		return 2;
	pid_t p = fork();
	if (!p) {
		window();
		return 0;
	}
	d = XOpenDisplay(NULL);
	if (!d)
		return 2;
	static const char *const name[] = {"the field", "the text"};
	enum { FIELD, TEXT, EMPTY, FILM };
	const int x = 300, y[] = {150, 250, 350, 450}, out = 700;
	nap(2500);
	XSetInputFocus(d, PointerRoot, RevertToPointerRoot, CurrentTime);
	for (int i = FIELD; i <= TEXT; i++) {
		int other = i == FIELD ? TEXT : FIELD;
		ok(write_at(x, y[i]), "%s: typing hides the pointer", name[i]);
		go(x + 1, y[i]);
		ok(becomes(0), "%s: a movement shows it", name[i]);
		write_at(x, y[i]);
		go(x, y[EMPTY]);
		ok(becomes(0), "%s: it's shown over the empty part", name[i]);
		go(x, y[i]);
		ok(becomes(0), "%s: ...and still when it comes back in one movement", name[i]);
		write_at(x, y[i]);
		go(x, y[other]);
		ok(becomes(0), "%s: it's shown over %s", name[i], name[other]);
		write_at(x, y[i]);
		go(out, y[i]);
		ok(becomes(0), "%s: it's shown outside the window", name[i]);
		kill(p, SIGSTOP);
		go(x, y[EMPTY]);
		ok(becomes(0), "%s: ...and as it comes back while the program is busy", name[i]);
		kill(p, SIGCONT);
		nap(200);
	}
	/* One movement into a part is told to that part at once. */
	int n = 0;
	for (int k = 0; k < 10; k++) {
		go(x, y[k & 1 ? FIELD : TEXT]); nap(200);
		while (heard(0))
			;
		go(x, y[EMPTY]);
		n += heard(500);
	}
	ok(n == 10, "a single movement into another part of the window is told to it: %d of 10", n);
	/* What hides the pointer itself keeps it hidden. */
	go(x, y[FILM]);
	ok(becomes(1), "over a film that hides it, it's hidden");
	go(out, y[FILM]);
	ok(becomes(0), "...outside it's shown");
	go(x, y[FILM]);
	ok(becomes(1), "...and back over the film it's hidden again");
	kill(p, SIGKILL);
	waitpid(p, NULL, 0);
	return failed > 0;
}
