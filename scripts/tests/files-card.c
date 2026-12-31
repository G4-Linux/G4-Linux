/* SPDX-License-Identifier: GPL-2.0-or-later */
/* files-card.sh's: what the sidebar lists of a card with two volumes, asked of the real system: Files' own code, cut out of apps/files/volumes.c. */
#include <gio/gio.h>
#include <stdlib.h>
#include <string.h>
#include "card.inc"
static GVolumeMonitor *vm;
static int bad, done;
static void spin(int ms) { for (gint64 t = g_get_monotonic_time() + ms * 1000; g_get_monotonic_time() < t; g_usleep(2000)) while (g_main_context_iteration(NULL, FALSE)); }
/* As sidebar_build() goes through them: how many of the card's volumes stand there open, and how many closed */
static GVolume *count(int *open, int *closed)
{
	GVolume *one = NULL;
	*open = *closed = 0;
	GList *vols = g_volume_monitor_get_volumes(vm);
	for (GList *l = vols; l; l = l->next) {
		char *n = g_volume_get_name(l->data);
		GMount *m = g_volume_get_mount(l->data);
		if (g_str_has_prefix(n, "CARD")) {
			if (m)
				++*open;
			else if (g_volume_can_mount(l->data) && !volume_put_away(l->data))
				++*closed;
			if (!strcmp(n, "CARDONE"))
				one = g_object_ref(l->data);
		}
		g_clear_object(&m);
		g_free(n);
	}
	g_list_free_full(vols, g_object_unref);
	return one;
}
static void look(const char *what, int open, int closed)
{
	int o, c;
	GVolume *v = count(&o, &c);
	g_clear_object(&v);
	gboolean ok = o == open && c == closed;
	g_print("%s: %s: %d open, %d closed in the list%s\n", ok ? "ok" : "FAILED", what, o, c, ok ? "" : " (wrong)");
	done++; bad += !ok;
}
static int waits;
static void mounted(GObject *s, GAsyncResult *r, gpointer u) { (void)u; g_volume_mount_finish(G_VOLUME(s), r, NULL); waits = 0; }
static void ejected(GObject *s, GAsyncResult *r, gpointer u)
{
	if (g_mount_eject_with_operation_finish(G_MOUNT(s), r, NULL))
		drive_put_away(u);
	waits = 0;
}
static void unmounted(GObject *s, GAsyncResult *r, gpointer u) { (void)u; g_mount_unmount_with_operation_finish(G_MOUNT(s), r, NULL); waits = 0; }
static void wait_for(void) { for (int i = 0; waits && i < 100; i++) spin(100); spin(1200); }
static void act(const char *how)
{
	int o, c;
	GVolume *v = count(&o, &c);
	GMount *m = v ? g_volume_get_mount(v) : NULL;
	GDrive *d = v ? g_volume_get_drive(v) : NULL;
	waits = 1;
	if (!strcmp(how, "open") && v)
		g_volume_mount(v, 0, NULL, NULL, mounted, NULL);
	else if (!strcmp(how, "eject") && m)
		g_mount_eject_with_operation(m, 0, NULL, NULL, ejected, d);
	else if (!strcmp(how, "unmount") && m)
		g_mount_unmount_with_operation(m, 0, NULL, NULL, unmounted, NULL);
	else {
		g_print("FAILED: nothing to %s\n", how);
		bad++; waits = 0;
	}
	wait_for();
}
static void run(const char *what) { if (system(what)) { g_print("FAILED: %s\n", what); bad++; } spin(4000); }
int main(int argc, char **argv)
{
	(void)argc;
	vm = g_volume_monitor_get();
	spin(1500);
	look("a card is in", 0, 2);
	act("open"); look("one of its two opened", 1, 1);
	act("eject"); look("ejected: gone, both of them", 0, 0);
	act("open"); look("opened again in another way, as Disk Utility can", 1, 1);
	act("unmount"); look("closed, not ejected: still to be had", 0, 2);
	act("open"); act("eject"); look("ejected once more", 0, 0);
	run(argv[1]); look("pulled out", 0, 0);
	run(argv[2]); look("put in again", 0, 2);
	g_print("== %d looked at, %d wrong\n", done, bad);
	return bad != 0;
}
