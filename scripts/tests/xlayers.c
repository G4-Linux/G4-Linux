/* SPDX-License-Identifier: GPL-2.0-or-later */
/* xlayers: a scene for compositor-layers.sh. A wallpaper (red, so that it's seen where it
 * shouldn't be), a window as large as the screen over it (as Files' desktop is), a program's
 * window, a see-through menu over that; then, step by step, small changes and changes of
 * what covers what: rounded corners, shadows, frosted glass in a menu and in a program's
 * window, windows opening, closing, fading, dragged about as jelly, going into the Dock and
 * coming out, one as large as the screen doing the same, one that fades over all of the
 * screen (Launchpad), the desktop's window cut into, gone, and back. After each step the
 * screen is read and its checksum printed, with how many of its pixels are the wallpaper's
 * red. The same steps drawn with every layer and with only those that show must give the
 * same screens. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/extensions/shape.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static Display *d;
static Window root;
static int sw, sh;

static void pattern(Window w, int ww, int hh, unsigned long a, unsigned long b)
{
	GC gc = XCreateGC(d, w, 0, NULL);
	XSetForeground(d, gc, a); XFillRectangle(d, w, gc, 0, 0, ww, hh);
	XSetForeground(d, gc, b);
	for (int y = 0; y < hh; y += 32)
		for (int x = (y / 32 % 2) * 32; x < ww; x += 64) XFillRectangle(d, w, gc, x, y, 32, 32);
	XFreeGC(d, gc);
}

static void fill(Window w, int x, int y, int ww, int hh, unsigned long c)
{
	GC gc = XCreateGC(d, w, 0, NULL);
	XSetForeground(d, gc, c); XFillRectangle(d, w, gc, x, y, ww, hh);
	XFreeGC(d, gc);
}

static Window window(int x, int y, int w, int h, int argb)
{
	XVisualInfo vi;
	XSetWindowAttributes a = {0};
	unsigned long m = CWOverrideRedirect | CWBorderPixel | CWBackPixmap | CWBackPixel;
	a.override_redirect = True;
	if (argb && XMatchVisualInfo(d, DefaultScreen(d), 32, TrueColor, &vi)) {
		a.colormap = XCreateColormap(d, root, vi.visual, AllocNone);
		return XCreateWindow(d, root, x, y, w, h, 0, 32, InputOutput, vi.visual, m | CWColormap, &a);
	}
	return XCreateWindow(d, root, x, y, w, h, 0, CopyFromParent, InputOutput, CopyFromParent, m, &a);
}

static unsigned long long look(long *red, const char *what)
{
	XImage *i = XGetImage(d, root, 0, 0, sw, sh, AllPlanes, ZPixmap);
	unsigned long long h = 1469598103934665603ull;
	*red = 0;
	if (!i) { printf("%s: not read\n", what); exit(2); }
	for (int y = 0; y < sh; y++)
		for (int x = 0; x < sw; x++) {
			unsigned long p = XGetPixel(i, x, y) & 0xffffff;
			h = (h ^ p) * 1099511628211ull;
			*red += p == 0xff0000;
		}
	XDestroyImage(i);
	return h;
}

/* XLAYERS_KEEP=FOLDER: each step's screen kept there as well, NN.ppm.gz, NN as its line's number. */
static void keep(void)
{
	static int n;
	const char *folder = getenv("XLAYERS_KEEP");
	char cmd[600];
	n++;
	if (!folder) return;
	snprintf(cmd, sizeof cmd, "gzip -1 > '%s/%02d.ppm.gz'", folder, n);
	XImage *i = XGetImage(d, root, 0, 0, sw, sh, AllPlanes, ZPixmap);
	FILE *f = i ? popen(cmd, "w") : NULL;
	if (!f) { printf("not kept\n"); exit(2); }
	fprintf(f, "P6 %d %d 255\n", sw, sh);
	for (int y = 0; y < sh; y++)
		for (int x = 0; x < sw; x++) {
			unsigned long p = XGetPixel(i, x, y);
			fputc(p >> 16 & 255, f); fputc(p >> 8 & 255, f); fputc(p & 255, f);
		}
	pclose(f);
	XDestroyImage(i);
}

/* XLAYERS_WAIT="PID PID...": whether all of those are at rest: no thread of theirs running,
 * waiting for its turn, or for the disk. */
static int resting(void)
{
	const char *p = getenv("XLAYERS_WAIT");
	while (p && *p) {
		char *end, name[64], line[256];
		long pid = strtol(p, &end, 10);
		if (end == p) break;
		p = end;
		snprintf(name, sizeof name, "/proc/%ld/task", pid);
		DIR *t = opendir(name);
		for (struct dirent *e; t && (e = readdir(t));) {
			if (e->d_name[0] == '.') continue;
			snprintf(line, sizeof line, "/proc/%ld/task/%.20s/stat", pid, e->d_name);
			FILE *f = fopen(line, "r");
			char *c = f && fgets(line, sizeof line, f) ? strrchr(line, ')') : NULL;
			if (f) fclose(f);
			if (c && c[1] && (c[2] == 'R' || c[2] == 'D')) { closedir(t); return 0; }
		}
		if (t) closedir(t);
	}
	return 1;
}

/* (After ms, and then only once the screen has been the same three times running with the
 * compositor and X at rest, 40 s at most: on a busy machine, at low priority, they can wait
 * for the processor for seconds, and the screen stands still meanwhile.) */
static void step(const char *what, int ms)
{
	long red;
	XSync(d, False);
	usleep(ms * 1000);
	unsigned long long h = look(&red, what), was;
	for (int same = 0, k = 0; same < 2 && k < 130; k++) {
		usleep(300000);
		was = h; h = look(&red, what);
		same = h == was && resting() ? same + 1 : 0;
	}
	printf("%016llx %7ld red  %s\n", h, red, what);
	fflush(stdout);
	keep();
}

static Atom at(const char *name) { return XInternAtom(d, name, False); }

static void cardinals(Window w, const char *name, const long *v, int n)
{
	XChangeProperty(d, w, at(name), XA_CARDINAL, 32, PropModeReplace, (const unsigned char *)v, n);
}

/* A program's window in a frame, as g4-wm makes them: round corners at the top, a window
 * inside that says it's one (WM_STATE), and where its icon is. */
static Window framed(int x, int y, int w, int h, int argb, Window *inside)
{
	Window f = window(x, y, w, h, argb);
	XSetWindowAttributes a = {0};
	*inside = XCreateWindow(d, f, 0, 24, w, h - 24, 0, CopyFromParent, InputOutput, CopyFromParent, CWBorderPixel | CWBackPixmap, &a);
	long state[2] = {NormalState, None}, frame[4] = {10, 24, 0, 1}, icon[4] = {480, 700, 48, 48};
	XChangeProperty(d, *inside, at("WM_STATE"), at("WM_STATE"), 32, PropModeReplace, (unsigned char *)state, 2);
	cardinals(f, "_G4_FRAME", frame, 4);
	cardinals(*inside, "_NET_WM_ICON_GEOMETRY", icon, 4);
	XMapWindow(d, *inside);
	return f;
}

static void state(Window inside, long s)
{
	long v[2] = {s, None};
	XChangeProperty(d, inside, at("WM_STATE"), at("WM_STATE"), 32, PropModeReplace, (unsigned char *)v, 2);
	XSync(d, False);
}

static void paint(Window f, Window inside, int w, int h, unsigned long title, unsigned long a, unsigned long b)
{
	XSync(d, False);
	fill(f, 0, 0, w, 24, title);
	pattern(inside, w, h - 24, a, b);
	XSync(d, False);
}

static void fade(Window w, int from, int to, int steps)
{
	for (int i = 0; i <= steps; i++) {
		long v = (long)(0xffffffffu / 100 * (unsigned)(from + (to - from) * i / steps));
		if (i == steps && to == 100) XDeleteProperty(d, w, at("_NET_WM_WINDOW_OPACITY"));
		else cardinals(w, "_NET_WM_WINDOW_OPACITY", &v, 1);
		XSync(d, False);
		usleep(40000);
	}
}

int main(void)
{
	if (!(d = XOpenDisplay(NULL))) return 2;
	root = DefaultRootWindow(d); sw = DisplayWidth(d, 0); sh = DisplayHeight(d, 0);
	Atom op = XInternAtom(d, "_NET_WM_WINDOW_OPACITY", False);
	Pixmap wall = XCreatePixmap(d, root, sw, sh, DefaultDepth(d, 0));
	fill(wall, 0, 0, sw, sh, 0xff0000);
	XChangeProperty(d, root, XInternAtom(d, "_XROOTPMAP_ID", False), XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&wall, 1);
	step("the wallpaper alone", 1500);

	Window desk = window(0, 0, sw, sh, 0), prog = window(200, 150, 500, 400, 0), menu = window(300, 250, 200, 220, 1);
	XMapWindow(d, desk); XSync(d, False); pattern(desk, sw, sh, 0x204060, 0x305070);
	step("the desktop's window over it", 1500);
	XMapWindow(d, prog); XSync(d, False); pattern(prog, 500, 400, 0xe0e0e0, 0xc0d0c0);
	step("a program's window", 1500);
	XMapWindow(d, menu); XSync(d, False); fill(menu, 0, 0, 200, 220, 0x80404040);
	step("a see-through menu over it", 1500);
	fill(menu, 0, 40, 200, 20, 0xc0102080);
	step("a line of the menu", 400);
	fill(prog, 20, 20, 60, 30, 0x008000);
	step("the program draws, beside the menu", 400);
	fill(prog, 90, 90, 60, 60, 0x800080);
	step("the program draws, under the menu", 400);
	fill(desk, 40, 600, 80, 80, 0xffff00);
	step("the desktop draws", 400);
	fill(desk, 180, 130, 100, 100, 0x00ffff);
	step("the desktop draws, partly under the program", 400);
	XMoveWindow(d, prog, 260, 200);
	step("the program's window moved", 600);
	XMoveWindow(d, menu, 700, 500);
	step("the menu moved, half off the window", 600);

	/* Frosted glass in a menu: over what's under it. */
	long glass[5] = {0, 0, 200, 220, 8};
	cardinals(menu, "_G4_GLASS_REGION", glass, 5);
	XMoveWindow(d, menu, 420, 300);
	step("the menu is glass", 800);
	fill(menu, 0, 80, 200, 20, 0xc0208010);
	step("a line of the glass menu", 400);
	fill(prog, 200, 130, 60, 60, 0x808000);
	step("the program draws under the glass", 400);

	/* A framed window: opening, its corners, its shadow. */
	Window in1, in2, f1 = framed(80, 60, 420, 320, 0, &in1);
	XMapWindow(d, f1); paint(f1, in1, 420, 320, 0xd0d0d8, 0xf0f0f0, 0xe0e8ff);
	step("a framed window", 1500);
	fill(f1, 0, 0, 6, 6, 0xc0c0d0);
	step("its round corner drawn", 400);
	fill(f1, 200, 4, 40, 12, 0x404050);
	step("its title drawn", 400);
	fill(in1, 0, 260, 20, 36, 0x108040);
	step("its lower corner drawn", 400);
	fill(desk, 66, 200, 12, 20, 0xffffff);
	step("the desktop draws in its shadow", 400);
	fill(desk, 74, 54, 12, 12, 0xffffff);
	step("the desktop draws behind its round corner", 400);

	/* One with a see-through picture that's solid but for its frosted sidebar. */
	Window f2 = framed(300, 120, 460, 380, 1, &in2);
	long side[5] = {0, 0, 140, 356, 0};
	cardinals(in2, "_G4_GLASS_REGION", side, 5);
	XMapWindow(d, f2); paint(f2, in2, 460, 380, 0xffd8d8e0, 0xfff8f8f8, 0xffe8f0e8);
	fill(in2, 0, 0, 140, 356, 0x60303040);
	step("a framed window with a glass sidebar", 1500);
	fill(in2, 20, 40, 60, 14, 0xff202020);
	step("its sidebar drawn", 400);
	fill(in2, 220, 140, 80, 60, 0xffa02020);
	step("its page drawn", 400);
	fill(in1, 240, 100, 60, 60, 0x2020a0);
	step("the window under its sidebar drawn", 400);
	fill(desk, 400, 560, 40, 40, 0x00ff00);
	step("the desktop draws beside them", 400);

	/* Dragged, as jelly (only while a button is down: xdotool's), drawn where g4-wm says;
	 * then really moved. */
	XSync(d, False);
	if (system("xdotool mousemove 520 130 mousedown 1")) return 2;
	for (int i = 0; i <= 24; i++) {
		long to[2] = {300 - 8 * i, 120 + 6 * i};
		XWarpPointer(d, None, DefaultRootWindow(d), 0, 0, 0, 0, 520 - 8 * i, 130 + 6 * i);
		cardinals(f2, "_G4_MOVE_TO", to, 2);
		if (i % 5 == 2) fill(desk, 30 + 4 * i, 640, 30, 30, 0x102030 * (unsigned)i);
		if (i % 6 == 3) fill(in2, 200, 200, 30, 30, 0xff000000 | 0x0a0b0c * (unsigned)i);
		XSync(d, False); usleep(30000);
	}
	XMoveWindow(d, f2, 108, 264);
	XDeleteProperty(d, f2, at("_G4_MOVE_TO"));
	XSync(d, False);
	if (system("xdotool mouseup 1 mousemove 1000 20")) return 2;
	step("dragged", 2500);

	/* Fading, and back; the desktop draws meanwhile. */
	fade(in2, 100, 30, 12); fill(desk, 500, 600, 50, 50, 0x5050ff); fade(in2, 30, 100, 12);
	step("faded, and solid again", 800);

	/* Into the Dock, the desktop drawing meanwhile, and out again. */
	state(in2, IconicState); usleep(20000); XUnmapWindow(d, f2);
	for (int i = 0; i < 12; i++) { fill(desk, 440 + 6 * i, 600 + 4 * i, 30, 30, 0x201008 * (unsigned)(i + 1)); XSync(d, False); usleep(40000); }
	step("gone into the Dock", 1500);
	state(in2, NormalState); XMapWindow(d, f2); paint(f2, in2, 460, 380, 0xffd8d8e0, 0xfff8f8f8, 0xffe8f0e8);
	fill(in2, 0, 0, 140, 356, 0x60303040);
	step("and out again", 2500);

	/* One as large as the screen, square as a maximised one: it covers everything once it's
	 * still, and nothing while it opens, goes into the Dock, comes out, or closes. */
	Window in3, f3 = framed(0, 0, sw, sh, 0, &in3);
	long square[4] = {0, 24, 0, 0};
	cardinals(f3, "_G4_FRAME", square, 4);
	XMapWindow(d, f3); paint(f3, in3, sw, sh, 0xc8c8d0, 0xf0e8e0, 0xe0e0f0);
	step("a window as large as the screen", 1500);
	state(in3, IconicState); usleep(20000); XUnmapWindow(d, f3);
	step("into the Dock from there", 1500);
	state(in3, NormalState); XMapWindow(d, f3); paint(f3, in3, sw, sh, 0xc8c8d0, 0xf0e8e0, 0xe0e0f0);
	step("and out of it", 2500);
	XUnmapWindow(d, f3); usleep(20000); XDestroyWindow(d, f3);
	step("the large one closed", 1500);

	/* One that covers the screen, fading in and out (Launchpad), drawn under meanwhile. */
	Window pad = window(0, 0, sw, sh, 1);
	long none = 0;
	cardinals(pad, "_NET_WM_WINDOW_OPACITY", &none, 1);
	XMapWindow(d, pad); XSync(d, False); fill(pad, 0, 0, sw, sh, 0xb0202020); fill(pad, 300, 300, 100, 100, 0xffe0e0e0);
	fade(pad, 0, 60, 8);
	step("a window over all of it, at 60 in 100", 800);
	fill(in1, 0, 260, 20, 36, 0x108040);
	step("the same, drawn again under it", 800);
	fill(desk, 20, 700, 40, 40, 0xff8000); fill(in1, 10, 10, 60, 40, 0x00a0a0);
	step("what's under it draws", 800);
	fade(pad, 60, 100, 6);
	step("that window whole", 800);
	fade(pad, 100, 0, 10); XDestroyWindow(d, pad);
	step("and gone", 800);

	/* Closed. */
	XUnmapWindow(d, f2); usleep(20000); XDestroyWindow(d, f2);
	fill(desk, 300, 640, 40, 20, 0x8080ff);
	step("a framed window closed", 1500);
	XUnmapWindow(d, f1); usleep(20000); XDestroyWindow(d, f1);
	step("the other closed", 1500);
	XMoveWindow(d, menu, 700, 500);
	step("the menu half off the window again", 600);

	unsigned long half = 0x80000000ul;
	XChangeProperty(d, prog, op, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&half, 1);
	step("the program's window half see-through", 600);
	XChangeProperty(d, desk, op, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&half, 1);
	step("the desktop's window too: the wallpaper through it", 600);
	XDeleteProperty(d, desk, op); XDeleteProperty(d, prog, op);
	step("both solid again", 600);

	XRectangle r[2] = {{0, 0, sw, 300}, {0, 400, sw, sh - 400}};       /* (a strip cut out of it) */
	XShapeCombineRectangles(d, desk, ShapeBounding, 0, 0, r, 2, ShapeSet, Unsorted);
	step("a strip cut out of the desktop's window", 600);
	XShapeCombineRectangles(d, desk, ShapeBounding, 0, 0, r, 0, ShapeSet, Unsorted);
	step("shaped to nothing", 600);
	XShapeCombineMask(d, desk, ShapeBounding, 0, 0, None, ShapeSet);
	XSync(d, False); pattern(desk, sw, sh, 0x204060, 0x305070);
	step("whole again", 600);
	XUnmapWindow(d, desk);
	step("the desktop's window gone", 1500);

	/* Another wallpaper, the old one freed, as g4-shell does: seen; and one that comes
	 * while it's covered: seen once it isn't. */
	Atom wp = XInternAtom(d, "_XROOTPMAP_ID", False);
	Pixmap green = XCreatePixmap(d, root, sw, sh, DefaultDepth(d, 0));
	pattern(green, sw, sh, 0x00a000, 0x40c040);
	XChangeProperty(d, root, wp, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&green, 1);
	XFreePixmap(d, wall);
	step("a green wallpaper", 800);
	XMapWindow(d, desk); XSync(d, False); pattern(desk, sw, sh, 0x204060, 0x305070);
	step("the desktop's window over that", 1500);
	wall = XCreatePixmap(d, root, sw, sh, DefaultDepth(d, 0));
	fill(wall, 0, 0, sw, sh, 0xff0000);
	XChangeProperty(d, root, wp, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&wall, 1);
	XFreePixmap(d, green);
	step("the wallpaper changed under it", 800);
	XUnmapWindow(d, desk);
	step("the desktop's window gone again", 1500);
	XCloseDisplay(d);
	return 0;
}
