/* SPDX-License-Identifier: GPL-2.0-or-later */
/* files-eject.sh's: Files' own way to eject a disk (cut out of apps/files/ops.c) with a make-believe disk. */
#include <gtk/gtk.h>
#include <gio/gunixmounts.h>
#include <string.h>
#define _(s) s
static int said;
static char why[200];
static void show_error(GtkWindow *w, const char *a, const char *b) { (void)w; said++; g_snprintf(why, sizeof why, "%s %s", a, b ? b : "(no reason)"); }

/* A disk that is mounted at PATH. As with the real ones, it can't be ejected any more once it's gone. */
typedef struct { GObject o; char *path; gboolean gone, ejects; const char *fails; } Disk;
typedef struct { GObjectClass c; } DiskClass;
static void disk_mount(GMountIface *i);
G_DEFINE_TYPE_WITH_CODE(Disk, disk, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE(G_TYPE_MOUNT, disk_mount))
static void disk_init(Disk *d) { (void)d; }
static void disk_class_init(DiskClass *c) { (void)c; }
#define D(m) ((Disk *)(void *)(m))
static GFile *root(GMount *m) { return g_file_new_for_path(D(m)->path); }
static char *name(GMount *m) { (void)m; return g_strdup("Stick"); }
static GDrive *drive(GMount *m) { (void)m; return NULL; }
static gboolean can_unmount(GMount *m) { return !D(m)->gone; }
static gboolean can_eject(GMount *m) { return D(m)->ejects && !D(m)->gone; }
static int tag_eject, tag_unmount;
static gboolean later(gpointer t)
{
	Disk *d = g_task_get_source_object(t);
	if (d->fails)
		g_task_return_new_error(t, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", d->fails);
	else
		g_task_return_boolean(t, TRUE);
	g_object_unref(t);
	return FALSE;
}
static void begin(GMount *m, GAsyncReadyCallback cb, gpointer u, void *tag)
{
	GTask *t = g_task_new(m, NULL, cb, u);
	g_task_set_source_tag(t, tag);
	D(m)->gone = !g_str_has_prefix(D(m)->path, "/proc");
	g_idle_add(later, t);
}
static void eject(GMount *m, GMountUnmountFlags f, GMountOperation *o, GCancellable *c, GAsyncReadyCallback cb, gpointer u) { (void)f; (void)o; (void)c; begin(m, cb, u, &tag_eject); }
static void unmount(GMount *m, GMountUnmountFlags f, GMountOperation *o, GCancellable *c, GAsyncReadyCallback cb, gpointer u) { (void)f; (void)o; (void)c; begin(m, cb, u, &tag_unmount); }
static gboolean end(GAsyncResult *r, void *tag, GError **e) { return g_task_get_source_tag(G_TASK(r)) == tag && g_task_propagate_boolean(G_TASK(r), e); }
static gboolean eject_end(GMount *m, GAsyncResult *r, GError **e) { (void)m; return end(r, &tag_eject, e); }
static gboolean unmount_end(GMount *m, GAsyncResult *r, GError **e) { (void)m; return end(r, &tag_unmount, e); }
static void disk_mount(GMountIface *i)
{
	i->get_root = root; i->get_name = name; i->get_drive = drive; i->can_unmount = can_unmount; i->can_eject = can_eject;
	i->eject_with_operation = eject; i->eject_with_operation_finish = eject_end;
	i->unmount_with_operation = unmount; i->unmount_with_operation_finish = unmount_end;
}

static int put_away;
static void drive_put_away(GDrive *d) { (void)d; put_away++; }
static void rebuild_sidebars(void) { }
#include "eject.inc"

static int bad;
static void look(const char *what, const char *path, gboolean ejects, const char *fails, int want, int away)
{
	Disk *d = g_object_new(disk_get_type(), NULL);
	d->path = g_strdup(path); d->ejects = ejects; d->fails = fails;
	said = put_away = 0; *why = 0;
	ops_eject_mount(NULL, G_MOUNT(d));
	for (gint64 t = g_get_monotonic_time() + 300000; g_get_monotonic_time() < t;)
		g_main_context_iteration(NULL, FALSE);
	gboolean good = said == want && put_away == away;
	printf("   %s: %s: %d message%s%s%s, %s\n", good ? "ok" : "FAILED", what, said, said == 1 ? "" : "s", *why ? ": " : "", why, put_away ? "out of the list" : "still in the list");
	bad += !good;
	g_object_unref(d);
}
int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	look("a stick that was ejected", "/not/there", TRUE, NULL, 0, 1);
	look("a disk that can only be unmounted", "/not/there", FALSE, NULL, 0, 0);
	look("its files are put away, but it can't be pushed out", "/not/there", TRUE, "Not supported", 0, 1);
	look("a disk still in use, that ejects", "/proc", TRUE, "The disk is busy", 1, 0);
	look("a disk still in use, that doesn't", "/proc", FALSE, "The disk is busy", 1, 0);
	return bad != 0;
}
