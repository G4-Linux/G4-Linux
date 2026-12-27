/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For compose-table.sh: opens Xlib's own input method as the lock screen does, then composes characters with dead keys; prints what came out. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <locale.h>
#include <stdio.h>
#include <string.h>
static Display *d; static Window w; static XIC ic;
static void key(KeySym s)
{
	KeyCode k = XKeysymToKeycode(d, s); unsigned int st = 0;
	if (!k) { printf("(no key for %s)", XKeysymToString(s)); return; }
	for (int l = 0; l < 4; l++) if (XkbKeycodeToKeysym(d, k, 0, l) == s) { st = (l & 1 ? ShiftMask : 0) | (l & 2 ? Mod5Mask : 0); break; }
	XKeyEvent e = { .type = KeyPress, .display = d, .window = w, .root = DefaultRootWindow(d), .keycode = k, .state = st, .same_screen = True };
	if (XFilterEvent((XEvent *)&e, w)) {      /* (a composed character comes back as an event with keycode 0) */
		XEvent n; while (XCheckTypedEvent(d, KeyPress, &n)) { char t[32] = ""; Status r; KeySym q; int c = Xutf8LookupString(ic, &n.xkey, t, 31, &q, &r); t[c > 0 ? c : 0] = 0; printf("%s", t); }
		return;
	}
	char t[32] = ""; Status r; KeySym q; int c = Xutf8LookupString(ic, &e, t, 31, &q, &r); t[c > 0 ? c : 0] = 0; printf("%s", t);
}
int main(void)
{
	setlocale(LC_ALL, ""); if (!XSupportsLocale()) setlocale(LC_CTYPE, "C.UTF-8"); XSetLocaleModifiers("@im=none");
	if (!(d = XOpenDisplay(NULL))) return 1;
	w = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, 9, 9, 0, 0, 0);
	XIM im = XOpenIM(d, NULL, NULL, NULL); if (!im) return 2;
	ic = XCreateIC(im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing, XNClientWindow, w, XNFocusWindow, w, NULL); if (!ic) return 3;
	KeySym s[][3] = {{XK_dead_acute, XK_e}, {XK_dead_diaeresis, XK_u}, {XK_dead_tilde, XK_n}, {XK_dead_circumflex, XK_O}, {XK_dead_grave, XK_a}, {XK_a}, {XK_dead_acute, XK_dead_acute}};
	for (unsigned i = 0; i < sizeof s / sizeof *s; i++) { for (int j = 0; j < 3 && s[i][j]; j++) key(s[i][j]); printf(" "); }
	puts("."); XCloseIM(im); return 0;
}
