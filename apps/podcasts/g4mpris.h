/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4mpris.h: a player's side of MPRIS 2 on the session bus (org.mpris.MediaPlayer2.NAME), so the keyboard's
 * play and pause keys, and anything else that speaks it, can drive the player and see what it plays. The same
 * file in each program that has it (the first copy is shell/g4mpris.h).
 *
 *   static const G4Mpris player = {.name = "g4music", .identity = "Music", .desktop = "g4-music", ...};
 *   g4_mpris_start(&player)       once, when there's a player to drive
 *   g4_mpris_changed()            what plays, or how, changed
 *   g4_mpris_seeked(seconds)      it jumped to another place
 *   g4_mpris_stop()               the name given up
 *
 * What the player hasn't got is left NULL (or 0) and said not to be there: no Shuffle, one speed. */
#ifndef G4MPRIS_H
#define G4MPRIS_H
#include <gio/gio.h>
#include <string.h>

typedef struct {
	const char *name, *identity, *desktop;   /* g4music, Music, g4-music */
	const char *const *schemes, *const *types;      /* what OpenUri takes; NULL: nothing */
	/* How it is now */
	const char *(*status)(void);             /* "Playing", "Paused" or "Stopped" */
	void (*metadata)(GVariantBuilder *b);    /* add {sv}: mpris:trackid (always), xesam:title... */
	double (*position)(void);                /* seconds */
	double (*volume)(void);                  /* 0..1 */
	gboolean (*can_next)(void), (*can_previous)(void), (*can_pause)(void), (*can_seek)(void);
	double (*rate)(void);                    /* the speed (NULL: always 1) */
	double min_rate, max_rate;
	gboolean (*shuffle)(void);               /* NULL: hasn't got it */
	const char *(*loop)(void);               /* "None", "Track" or "Playlist"; NULL: hasn't got it */
	/* What it's asked to do */
	void (*raise)(void), (*quit)(void), (*next)(void), (*previous)(void), (*toggle)(void), (*stop)(void);
	void (*seek)(double seconds);            /* to there */
	void (*set_volume)(double v);
	void (*set_rate)(double r);
	void (*set_shuffle)(gboolean on);
	void (*set_loop)(const char *how);
	void (*open_uri)(const char *uri);
} G4Mpris;

#define G4_MPRIS_PATH "/org/mpris/MediaPlayer2"
#define G4_MPRIS_PLAYER "org.mpris.MediaPlayer2.Player"

static const G4Mpris *g4_mpris;
static GDBusConnection *g4_mpris_bus;
static guint g4_mpris_owner;
static GDBusNodeInfo *g4_mpris_info;

static const char g4_mpris_xml[] =
	"<node>"
	" <interface name='org.mpris.MediaPlayer2'>"
	"  <method name='Raise'/><method name='Quit'/>"
	"  <property name='CanQuit' type='b' access='read'/>"
	"  <property name='CanRaise' type='b' access='read'/>"
	"  <property name='HasTrackList' type='b' access='read'/>"
	"  <property name='Identity' type='s' access='read'/>"
	"  <property name='DesktopEntry' type='s' access='read'/>"
	"  <property name='SupportedUriSchemes' type='as' access='read'/>"
	"  <property name='SupportedMimeTypes' type='as' access='read'/>"
	" </interface>"
	" <interface name='org.mpris.MediaPlayer2.Player'>"
	"  <method name='Next'/><method name='Previous'/><method name='Pause'/><method name='PlayPause'/>"
	"  <method name='Stop'/><method name='Play'/>"
	"  <method name='Seek'><arg direction='in' name='Offset' type='x'/></method>"
	"  <method name='SetPosition'><arg direction='in' name='TrackId' type='o'/><arg direction='in' name='Position' type='x'/></method>"
	"  <method name='OpenUri'><arg direction='in' name='Uri' type='s'/></method>"
	"  <signal name='Seeked'><arg name='Position' type='x'/></signal>"
	"  <property name='PlaybackStatus' type='s' access='read'/>"
	"  <property name='LoopStatus' type='s' access='readwrite'/>"
	"  <property name='Rate' type='d' access='readwrite'/>"
	"  <property name='Shuffle' type='b' access='readwrite'/>"
	"  <property name='Metadata' type='a{sv}' access='read'/>"
	"  <property name='Volume' type='d' access='readwrite'/>"
	"  <property name='Position' type='x' access='read'/>"
	"  <property name='MinimumRate' type='d' access='read'/>"
	"  <property name='MaximumRate' type='d' access='read'/>"
	"  <property name='CanGoNext' type='b' access='read'/>"
	"  <property name='CanGoPrevious' type='b' access='read'/>"
	"  <property name='CanPlay' type='b' access='read'/>"
	"  <property name='CanPause' type='b' access='read'/>"
	"  <property name='CanSeek' type='b' access='read'/>"
	"  <property name='CanControl' type='b' access='read'/>"
	" </interface>"
	"</node>";

/* One word in a list, as MPRIS has an artist */
G_GNUC_UNUSED static GVariant *g4_mpris_strv1(const char *s)
{
	const char *v[] = {s ? s : "", NULL};
	return g_variant_new_strv(v, -1);
}

static GVariant *g4_mpris_list(const char *const *v)
{
	static const char *const none[] = {NULL};
	return g_variant_new_strv(v ? v : none, -1);
}

static GVariant *g4_mpris_metadata(void)
{
	GVariantBuilder b;
	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	g4_mpris->metadata(&b);
	return g_variant_builder_end(&b);
}

static gboolean g4_mpris_can(gboolean (*can)(void))
{
	return can && can();
}

static GVariant *g4_mpris_get(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *prop,
			      GError **err, gpointer u)
{
	(void)c; (void)sender; (void)path; (void)iface; (void)err; (void)u;
	const G4Mpris *m = g4_mpris;
	if (!strcmp(prop, "CanQuit") || !strcmp(prop, "CanRaise") || !strcmp(prop, "CanControl") || !strcmp(prop, "CanPlay"))
		return g_variant_new_boolean(TRUE);
	if (!strcmp(prop, "HasTrackList"))
		return g_variant_new_boolean(FALSE);
	if (!strcmp(prop, "Identity"))
		return g_variant_new_string(m->identity);
	if (!strcmp(prop, "DesktopEntry"))
		return g_variant_new_string(m->desktop);
	if (!strcmp(prop, "SupportedUriSchemes"))
		return g4_mpris_list(m->schemes);
	if (!strcmp(prop, "SupportedMimeTypes"))
		return g4_mpris_list(m->types);
	if (!strcmp(prop, "PlaybackStatus"))
		return g_variant_new_string(m->status());
	if (!strcmp(prop, "LoopStatus"))
		return g_variant_new_string(m->loop ? m->loop() : "None");
	if (!strcmp(prop, "Rate"))
		return g_variant_new_double(m->rate ? m->rate() : 1.0);
	if (!strcmp(prop, "MinimumRate"))
		return g_variant_new_double(m->rate ? m->min_rate : 1.0);
	if (!strcmp(prop, "MaximumRate"))
		return g_variant_new_double(m->rate ? m->max_rate : 1.0);
	if (!strcmp(prop, "Shuffle"))
		return g_variant_new_boolean(m->shuffle && m->shuffle());
	if (!strcmp(prop, "Metadata"))
		return g4_mpris_metadata();
	if (!strcmp(prop, "Volume"))
		return g_variant_new_double(m->volume());
	if (!strcmp(prop, "Position"))
		return g_variant_new_int64((gint64)(m->position() * G_USEC_PER_SEC));
	if (!strcmp(prop, "CanGoNext"))
		return g_variant_new_boolean(g4_mpris_can(m->can_next));
	if (!strcmp(prop, "CanGoPrevious"))
		return g_variant_new_boolean(g4_mpris_can(m->can_previous));
	if (!strcmp(prop, "CanSeek"))
		return g_variant_new_boolean(g4_mpris_can(m->can_seek));
	if (!strcmp(prop, "CanPause"))
		return g_variant_new_boolean(g4_mpris_can(m->can_pause));
	return NULL;
}

static gboolean g4_mpris_set(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *prop,
			     GVariant *v, GError **err, gpointer u)
{
	(void)c; (void)sender; (void)path; (void)iface; (void)err; (void)u;
	const G4Mpris *m = g4_mpris;
	if (!strcmp(prop, "Volume") && m->set_volume)
		m->set_volume(g_variant_get_double(v));
	else if (!strcmp(prop, "Rate") && m->set_rate)
		m->set_rate(g_variant_get_double(v));
	else if (!strcmp(prop, "Shuffle") && m->set_shuffle)
		m->set_shuffle(g_variant_get_boolean(v));
	else if (!strcmp(prop, "LoopStatus") && m->set_loop)
		m->set_loop(g_variant_get_string(v, NULL));
	return TRUE;
}

static void g4_mpris_do(void (*what)(void))
{
	if (what)
		what();
}

static void g4_mpris_call(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *method,
			  GVariant *params, GDBusMethodInvocation *inv, gpointer u)
{
	(void)c; (void)sender; (void)path; (void)iface; (void)u;
	const G4Mpris *m = g4_mpris;
	gboolean playing = !strcmp(m->status(), "Playing");
	if (!strcmp(method, "Raise")) {
		g4_mpris_do(m->raise);
	} else if (!strcmp(method, "Quit")) {
		g4_mpris_do(m->quit);
	} else if (!strcmp(method, "Next")) {
		g4_mpris_do(m->next);
	} else if (!strcmp(method, "Previous")) {
		g4_mpris_do(m->previous);
	} else if (!strcmp(method, "PlayPause") || (!strcmp(method, "Pause") && playing) || (!strcmp(method, "Play") && !playing)) {
		g4_mpris_do(m->toggle);
	} else if (!strcmp(method, "Stop")) {
		g4_mpris_do(m->stop);
	} else if (!strcmp(method, "Seek") && m->seek) {
		gint64 off;
		g_variant_get(params, "(x)", &off);
		m->seek(MAX(0, m->position() + off / (double)G_USEC_PER_SEC));
	} else if (!strcmp(method, "SetPosition") && m->seek) {
		const char *id;
		gint64 to;
		g_variant_get(params, "(&ox)", &id, &to);
		m->seek(MAX(0, to / (double)G_USEC_PER_SEC));
	} else if (!strcmp(method, "OpenUri") && m->open_uri) {
		const char *uri;
		g_variant_get(params, "(&s)", &uri);
		m->open_uri(uri);
	}
	g_dbus_method_invocation_return_value(inv, NULL);
}

static const GDBusInterfaceVTable g4_mpris_vtable = {g4_mpris_call, g4_mpris_get, g4_mpris_set, {0}};

static void g4_mpris_on_bus(GDBusConnection *c, const char *name, gpointer u)
{
	(void)name; (void)u;
	g4_mpris_bus = c;
	for (int i = 0; g4_mpris_info->interfaces[i]; i++)
		g_dbus_connection_register_object(c, G4_MPRIS_PATH, g4_mpris_info->interfaces[i], &g4_mpris_vtable, NULL, NULL, NULL);
}

G_GNUC_UNUSED static void g4_mpris_start(const G4Mpris *m)
{
	if (g4_mpris_owner)
		return;
	g4_mpris = m;
	if (!g4_mpris_info)
		g4_mpris_info = g_dbus_node_info_new_for_xml(g4_mpris_xml, NULL);
	if (!g4_mpris_info)
		return;
	g_autofree char *name = g_strconcat("org.mpris.MediaPlayer2.", m->name, NULL);
	g4_mpris_owner = g_bus_own_name(G_BUS_TYPE_SESSION, name, G_BUS_NAME_OWNER_FLAGS_NONE, g4_mpris_on_bus, NULL, NULL, NULL, NULL);
}

G_GNUC_UNUSED static void g4_mpris_stop(void)
{
	if (g4_mpris_owner)
		g_bus_unown_name(g4_mpris_owner);
	g4_mpris_owner = 0;
	g4_mpris_bus = NULL;
}

G_GNUC_UNUSED static void g4_mpris_changed(void)
{
	static const char *const said[] = {"PlaybackStatus", "Metadata", "Volume", "Rate", "Shuffle", "LoopStatus",
					   "CanGoNext", "CanGoPrevious", "CanPause", "CanSeek"};
	if (!g4_mpris_bus)
		return;
	GVariantBuilder b;
	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	for (guint i = 0; i < G_N_ELEMENTS(said); i++)
		g_variant_builder_add(&b, "{sv}", said[i],
				      g4_mpris_get(g4_mpris_bus, NULL, NULL, NULL, said[i], NULL, NULL));
	g_dbus_connection_emit_signal(g4_mpris_bus, NULL, G4_MPRIS_PATH, "org.freedesktop.DBus.Properties", "PropertiesChanged",
				      g_variant_new("(sa{sv}as)", G4_MPRIS_PLAYER, &b, NULL), NULL);
}

G_GNUC_UNUSED static void g4_mpris_seeked(double seconds)
{
	if (g4_mpris_bus)
		g_dbus_connection_emit_signal(g4_mpris_bus, NULL, G4_MPRIS_PATH, G4_MPRIS_PLAYER, "Seeked",
					      g_variant_new("(x)", (gint64)(seconds * G_USEC_PER_SEC)), NULL);
}
#endif
