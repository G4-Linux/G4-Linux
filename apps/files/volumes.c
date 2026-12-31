/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Removable media, for the session's background copy (g4-files --daemon), in place
 * of thunar-volman: when a USB stick, a camera's card or a data CD or DVD is put in,
 * it is mounted (udisks through gvfs's GVolumeMonitor) and a window opens on it.
 * Audio CDs are left to Music; blank discs and disks the system says not to mount
 * (internal partitions) are left alone.
 *
 * ~/.config/g4linux/files.conf may turn this off:
 *   [Removable Media]
 *   Mount=true      mount what is put in
 *   Open=true       and open a window on it
 */
#include "files.h"
#include <string.h>
#include "g4tr.h"

static GVolumeMonitor *mon;
static gint64 since;
static gboolean opt_mount = TRUE, opt_open = TRUE;

static void read_config(void)
{
	char *path = g_build_filename(g_get_user_config_dir(), "g4linux", "files.conf", NULL);
	GKeyFile *k = g_key_file_new();
	if (g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL)) {
		GError *e = NULL;
		gboolean v = g_key_file_get_boolean(k, "Removable Media", "Mount", &e);
		if (!e)
			opt_mount = v;
		g_clear_error(&e);
		v = g_key_file_get_boolean(k, "Removable Media", "Open", &e);
		if (!e)
			opt_open = v;
		g_clear_error(&e);
	}
	g_key_file_free(k);
	g_free(path);
}

static gboolean is_audio_cd(GVolume *v)
{
	GFile *ar = g_volume_get_activation_root(v);
	gboolean audio = ar && g_file_has_uri_scheme(ar, "cdda");
	g_clear_object(&ar);
	return audio;
}

/* Not for a window: audio CDs (Music plays them) and blank discs. */
static gboolean worth_a_window(GMount *m)
{
	GFile *root = g_mount_get_root(m);
	gboolean ok = !g_file_has_uri_scheme(root, "cdda");
	g_object_unref(root);
	char **types = ok ? g_mount_guess_content_type_sync(m, FALSE, NULL, NULL) : NULL;
	for (char **t = types; t && *t; t++)
		if (!strcmp(*t, "x-content/audio-cdda") || g_str_has_prefix(*t, "x-content/blank-"))
			ok = FALSE;
	g_strfreev(types);
	return ok;
}

static void open_window(GMount *m)
{
	if (!opt_open || !worth_a_window(m))
		return;
	GFile *root = g_mount_get_root(m);
	/* Already showing it somewhere: bring that window forward instead. */
	for (GList *l = windows; l; l = l->next) {
		Win *w = l->data;
		if (w->location && !win_is_ready(w) && g_file_equal(w->location, root)) {
			win_present(w);   /* its window, at that tab */
			g_object_unref(root);
			return;
		}
	}
	win_new(root, VIEW_ICONS);
	g_object_unref(root);
}

/* said: "Error mounting /dev/sdb2 at ...: wrong fs type, bad option, bad superblock on /dev/sdb2, missing codepage or helper program,
 * or other error", as mount puts it. That stays underneath, for whoever helps. */
char *volume_trouble(const char *said)
{
	static const struct { const char *has, *means; } known[] = {
		{"unknown filesystem type", N_("Its format is one that G4 Linux can’t read. Nothing on it was changed.")},
		{"wrong fs type", N_("Its format is damaged, or one that G4 Linux can’t read. Nothing on it was changed. If something on it has no copy anywhere, try another computer before you repair or erase it.")},
		{"needs cleaning", N_("Its format is damaged. If something on it has no copy anywhere, try another computer before you repair or erase it.")},
		{"can't read superblock", N_("It couldn’t be read. Take it out, put it in again, and try another USB port. If that doesn’t help, it may be worn out.")},
		{"no medium found", N_("There’s nothing in the drive.")},
	};
	for (guint i = 0; said && i < G_N_ELEMENTS(known); i++)
		if (strstr(said, known[i].has))
			return g_strdup_printf("%s\n\n%s", _(known[i].means), said);
	return g_strdup(said);
}

static void on_mounted(GObject *src, GAsyncResult *res, gpointer u)
{
	(void)u;
	GVolume *v = G_VOLUME(src);
	GError *err = NULL;
	if (!g_volume_mount_finish(v, res, &err)) {
		if (!g_error_matches(err, G_IO_ERROR, G_IO_ERROR_FAILED_HANDLED) && !g_error_matches(err, G_IO_ERROR, G_IO_ERROR_ALREADY_MOUNTED)) {
			char *name = g_volume_get_name(v);
			char *msg = g_strdup_printf(_("The disk “%s” couldn’t be opened."), name), *why = volume_trouble(err->message);
			show_error(NULL, msg, why);
			g_free(why);
			g_free(msg);
			g_free(name);
		}
		g_error_free(err);
		return;
	}
	GMount *m = g_volume_get_mount(v);
	if (m) {
		open_window(m);
		g_object_unref(m);
	}
}

static void on_volume_added(GVolumeMonitor *vm, GVolume *v, gpointer u)
{
	(void)vm;
	(void)u;
	/* Only what is put in while the session runs, not what was there at login. */
	if (!opt_mount || g_get_monotonic_time() - since < 4000000)
		return;
	if (is_audio_cd(v) || !g_volume_should_automount(v) || !g_volume_can_mount(v))
		return;
	GMount *m = g_volume_get_mount(v);
	if (m) {
		open_window(m);
		g_object_unref(m);
		return;
	}
	GMountOperation *op = gtk_mount_operation_new(NULL);
	g_volume_mount(v, G_MOUNT_MOUNT_NONE, op, NULL, on_mounted, NULL);
	g_object_unref(op);
}

void volumes_watch(void)
{
	if (mon)
		return;
	read_config();
	since = g_get_monotonic_time();
	mon = g_volume_monitor_get();
	g_signal_connect(mon, "volume-added", G_CALLBACK(on_volume_added), NULL);
}

void volumes_unwatch(void)
{
	if (!mon)
		return;
	g_signal_handlers_disconnect_by_func(mon, on_volume_added, NULL);
	g_clear_object(&mon);
}
