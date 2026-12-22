/* SPDX-License-Identifier: GPL-2.0-or-later */
/* access.h: Accessibility's settings. System Settings writes them; g4-settingsd applies them.
 * All are off, or as the desktop is made, until someone chooses otherwise.
 *
 *   ~/.config/g4linux/access
 *     text-size=100            percent: 100, 115, 130, 150, 175 or 200
 *     pointer-size=24          the pointer's height: 24, 32, 48, 64 or 96
 *     reach-all=no             Tab reaches every control, and the one in focus has a strong ring
 *     contrast=no              Increase Contrast
 *     reduce-motion=no
 *     zoom=no                  Command-Option-= and - make the screen larger round the pointer (zoom.c)
 *     zoom-scroll=yes          ... and Control with scrolling
 *     sticky-keys=no           Shift, Command... pressed one after another, not held together
 *     sticky-sound=yes         a sound as one is pressed
 *     slow-keys=no             a key counts once held for slow-keys-delay ms
 *     slow-keys-delay=300
 *     bounce-keys=no           the same key again within bounce-keys-delay ms is ignored
 *     bounce-keys-delay=300
 *     mouse-keys=no            the keypad moves the pointer
 *     mouse-keys-speed=50      1 to 100
 *
 * Xlib and GLib only, for the daemon. */
#pragma once

#include <X11/Xlib.h>
#include <glib.h>

typedef struct {
	int text_size, pointer_size;
	gboolean reach_all, contrast, reduce_motion, zoom, zoom_scroll;
	gboolean sticky, sticky_sound, slow, bounce, mouse;
	int slow_delay, bounce_delay, mouse_speed;
} AccessPrefs;

extern const int access_text_sizes[], access_pointer_sizes[];
extern const int n_access_text_sizes, n_access_pointer_sizes;

void access_load(AccessPrefs *p);
gboolean access_save(const AccessPrefs *p);
/* X's own sticky, slow, bounce and mouse keys (XKB). FALSE: this X server has no XKB, or refused. */
gboolean access_apply_keys(Display *dpy, const AccessPrefs *p);
gboolean access_any_keys(const AccessPrefs *p);
