/* SPDX-License-Identifier: GPL-2.0-or-later */
/* access.c: Accessibility's settings, read, written, and the keyboard's applied (access.h). */
#include "access.h"
#include "apply.h"

#include <X11/XKBlib.h>

const int access_text_sizes[] = {100, 115, 130, 150, 175, 200};
const int access_pointer_sizes[] = {24, 32, 48, 64, 96};
const int n_access_text_sizes = G_N_ELEMENTS(access_text_sizes);
const int n_access_pointer_sizes = G_N_ELEMENTS(access_pointer_sizes);

static int nearest_of(const int *list, int n, int v)
{
	int best = list[0];
	for (int i = 1; i < n; i++)
		if (ABS(list[i] - v) < ABS(best - v))
			best = list[i];
	return best;
}

void access_load(AccessPrefs *p)
{
	g_autofree char *f = g4_config_file("access");
	g_autoptr(KvFile) kv = kv_load(f, NULL);
	*p = (AccessPrefs){
		.text_size = nearest_of(access_text_sizes, n_access_text_sizes, kv_get_int(kv, "text-size", 100)),
		.pointer_size = nearest_of(access_pointer_sizes, n_access_pointer_sizes, kv_get_int(kv, "pointer-size", 24)),
		.reach_all = kv_get_bool(kv, "reach-all", FALSE),
		.contrast = kv_get_bool(kv, "contrast", FALSE),
		.reduce_motion = kv_get_bool(kv, "reduce-motion", FALSE),
		.zoom = kv_get_bool(kv, "zoom", FALSE),
		.zoom_scroll = kv_get_bool(kv, "zoom-scroll", TRUE),
		.sticky = kv_get_bool(kv, "sticky-keys", FALSE),
		.sticky_sound = kv_get_bool(kv, "sticky-sound", TRUE),
		.slow = kv_get_bool(kv, "slow-keys", FALSE),
		.bounce = kv_get_bool(kv, "bounce-keys", FALSE),
		.mouse = kv_get_bool(kv, "mouse-keys", FALSE),
		.slow_delay = CLAMP(kv_get_int(kv, "slow-keys-delay", 300), 50, 2000),
		.bounce_delay = CLAMP(kv_get_int(kv, "bounce-keys-delay", 300), 50, 2000),
		.mouse_speed = CLAMP(kv_get_int(kv, "mouse-keys-speed", 50), 1, 100),
	};
}

gboolean access_save(const AccessPrefs *p)
{
	g_autofree char *f = g4_config_file("access");
	g_autoptr(KvFile) kv = kv_load(f, "# Accessibility, from System Settings. g4-settingsd applies these at once and at each login.\n");
	kv_set_int(kv, "text-size", p->text_size);
	kv_set_int(kv, "pointer-size", p->pointer_size);
	kv_set_bool(kv, "reach-all", p->reach_all);
	kv_set_bool(kv, "contrast", p->contrast);
	kv_set_bool(kv, "reduce-motion", p->reduce_motion);
	kv_set_bool(kv, "zoom", p->zoom);
	kv_set_bool(kv, "zoom-scroll", p->zoom_scroll);
	kv_set_bool(kv, "sticky-keys", p->sticky);
	kv_set_bool(kv, "sticky-sound", p->sticky_sound);
	kv_set_bool(kv, "slow-keys", p->slow);
	kv_set_int(kv, "slow-keys-delay", p->slow_delay);
	kv_set_bool(kv, "bounce-keys", p->bounce);
	kv_set_int(kv, "bounce-keys-delay", p->bounce_delay);
	kv_set_bool(kv, "mouse-keys", p->mouse);
	kv_set_int(kv, "mouse-keys-speed", p->mouse_speed);
	return kv_save(kv);
}

gboolean access_any_keys(const AccessPrefs *p)
{
	return p->sticky || p->slow || p->bounce || p->mouse;
}

gboolean access_apply_keys(Display *dpy, const AccessPrefs *p)
{
	XkbDescPtr xkb = XkbGetMap(dpy, 0, XkbUseCoreKbd);
	if (!xkb)
		return FALSE;
	gboolean ok = XkbGetControls(dpy, XkbAllControlsMask, xkb) == Success && xkb->ctrls;
	if (ok) {
		XkbControlsPtr c = xkb->ctrls;
		const unsigned ours = XkbStickyKeysMask | XkbSlowKeysMask | XkbBounceKeysMask | XkbMouseKeysMask | XkbMouseKeysAccelMask |
				      XkbAccessXTimeoutMask;
		c->enabled_ctrls &= ~ours;
		c->enabled_ctrls |= (p->sticky ? XkbStickyKeysMask : 0) | (p->slow ? XkbSlowKeysMask : 0) |
				    (p->bounce ? XkbBounceKeysMask : 0) | (p->mouse ? XkbMouseKeysMask | XkbMouseKeysAccelMask : 0);
		/* Pressed twice, a modifier stays down until pressed again. Two keys at once don't turn it
		 * off: someone who sometimes can hold two would lose the setting without knowing why. */
		c->ax_options &= ~(XkbAX_TwoKeysMask | XkbAX_StickyKeysFBMask);
		c->ax_options |= XkbAX_LatchToLockMask | (p->sticky && p->sticky_sound ? XkbAX_StickyKeysFBMask : 0);
		c->slow_keys_delay = (unsigned short)p->slow_delay;
		c->debounce_delay = (unsigned short)p->bounce_delay;
		/* A step at once, then moving after a third of a second, gathering speed for a second. */
		c->mk_delay = 300;
		c->mk_interval = 20;
		c->mk_time_to_max = 50;
		c->mk_max_speed = (unsigned short)MAX(p->mouse_speed * 30 / 100, 1);
		c->mk_curve = 0;
		ok = XkbSetControls(dpy, XkbControlsEnabledMask | XkbStickyKeysMask | XkbSlowKeysMask | XkbBounceKeysMask |
						 XkbMouseKeysMask | XkbMouseKeysAccelMask, xkb);
		XSync(dpy, False);
	}
	XkbFreeKeyboard(xkb, 0, True);
	return ok;
}
