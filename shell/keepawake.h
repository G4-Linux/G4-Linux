/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * keepawake.h: the screen stays on while a program asks for it (G4 Linux 27).
 *
 * A program that plays a film asks the way Linux desktops understand: on the session bus, with
 * org.freedesktop.ScreenSaver's Inhibit, and takes it back with UnInhibit. The Browser's engine
 * does, for a film with sound, and so do many programs from the Store. Nobody here had that name,
 * so ten minutes into a film the screen went dark and the Mac locked.
 *
 * All it does is reset the X server's idle time (XResetScreenSaver), as a touch of the pointer
 * would: when it's asked, and every 30 seconds until it's taken back. The screen's sleep, the
 * screen saver and the lock count from there (apps/lock/idle.c). Not while the Mac is locked or
 * the display is off: a lock that's there stays, and a display somebody turned off stays off.
 * The lid, sleep and Lock Screen don't ask the idle time, so nothing changes for them.
 *
 * A request ends with its program's connection to the bus, however that ends, and all of them
 * with the shell. Nothing runs while nobody asks.
 *
 * Included by g4-shell.c after badges.h; keepawake_start() where the Dock starts the badges.
 */
#include <X11/extensions/dpms.h>

#define AWAKE_EVERY 30   /* seconds; the shortest time to the screen's sleep in Settings is a minute */

typedef struct {
	guint number;    /* what the program was given, to take it back with */
	char *who;       /* its connection (":1.42") */
	guint watch;
} Awake;

static GList *awake;
static guint awake_timer, awake_last;

static void awake_free(gpointer p)
{
	Awake *a = p;
	g_bus_unwatch_name(a->watch);
	g_free(a->who);
	g_free(a);
}

static gboolean awake_reset(gpointer unused)
{
	(void)unused;
	if (!awake) {
		awake_timer = 0;
		return G_SOURCE_REMOVE;
	}
	Atom type;
	int format;
	unsigned long n = 0, left;
	unsigned char *state = NULL;     /* (g4-lock's; there's none before its first start) */
	XGetWindowProperty(dpy, root, atom("_G4_LOCK_STATE"), 0, 8, False, XA_STRING, &type, &format, &n, &left, &state);
	gboolean open = !state || !n || !strcmp((char *)state, "unlocked");
	if (state)
		XFree(state);
	CARD16 level = DPMSModeOn;
	BOOL on = False;
	int e1, e2;
	if (DPMSQueryExtension(dpy, &e1, &e2) && DPMSCapable(dpy))
		DPMSInfo(dpy, &level, &on);
	if (open && !(on && level != DPMSModeOn)) {
		XResetScreenSaver(dpy);
		XFlush(dpy);
	}
	return G_SOURCE_CONTINUE;
}

static void awake_gone(GDBusConnection *c, const char *who, gpointer unused)
{
	(void)c; (void)unused;
	for (GList *l = awake, *next; l; l = next) {
		next = l->next;
		if (!strcmp(((Awake *)l->data)->who, who)) {
			Awake *a = l->data;
			awake = g_list_delete_link(awake, l);
			awake_free(a);
		}
	}
}

static void awake_call(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *method,
		       GVariant *args, GDBusMethodInvocation *inv, gpointer unused)
{
	(void)path; (void)iface; (void)unused;
	if (!strcmp(method, "Inhibit")) {
		Awake *a = g_new0(Awake, 1);
		guint number = a->number = ++awake_last;
		a->who = g_strdup(sender);
		awake = g_list_prepend(awake, a);
		/* (if it has gone already, that's said at once) */
		a->watch = g_bus_watch_name_on_connection(c, sender, G_BUS_NAME_WATCHER_FLAGS_NONE, NULL, awake_gone, NULL, NULL);
		awake_reset(NULL);
		if (!awake_timer)
			awake_timer = g_timeout_add_seconds(AWAKE_EVERY, awake_reset, NULL);
		g_dbus_method_invocation_return_value(inv, g_variant_new("(u)", number));
		return;
	}
	guint number;
	g_variant_get(args, "(u)", &number);
	for (GList *l = awake; l; l = l->next) {
		Awake *a = l->data;
		if (a->number == number && !strcmp(a->who, sender)) {
			awake = g_list_delete_link(awake, l);
			awake_free(a);
			break;
		}
	}
	g_dbus_method_invocation_return_value(inv, NULL);
}

static void keepawake_start(void)
{
	static const char xml[] = "<node><interface name='org.freedesktop.ScreenSaver'>"
		"<method name='Inhibit'><arg type='s' name='application' direction='in'/><arg type='s' name='reason' direction='in'/>"
		"<arg type='u' name='cookie' direction='out'/></method>"
		"<method name='UnInhibit'><arg type='u' name='cookie' direction='in'/></method></interface></node>";
	static const GDBusInterfaceVTable calls = {awake_call, NULL, NULL, {0}};
	GDBusConnection *c = session_bus();
	if (!c)
		return;
	GDBusNodeInfo *info = g_dbus_node_info_new_for_xml(xml, NULL);
	g_dbus_connection_register_object(c, "/org/freedesktop/ScreenSaver", info->interfaces[0], &calls, NULL, NULL, NULL);
	g_dbus_connection_register_object(c, "/ScreenSaver", info->interfaces[0], &calls, NULL, NULL, NULL);   /* (the older place) */
	g_dbus_node_info_unref(info);
	g_bus_own_name_on_connection(c, "org.freedesktop.ScreenSaver", G_BUS_NAME_OWNER_FLAGS_NONE, NULL, NULL, NULL, NULL);
}
