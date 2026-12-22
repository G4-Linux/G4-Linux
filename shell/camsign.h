/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * camsign.h: a green camera in the menu bar for as long as any program has a camera open,
 * whichever program it is; its menu says which. Otherwise not there.
 *
 * The kernel tells when a camera's device is opened or closed, or comes or goes (inotify):
 * nothing wakes up while nothing happens, and on a Mac without a camera there's one watch,
 * of /dev, for a video* or a FireWire camera to appear. Half a second after a change, the
 * program that had a camera open is looked at again, and if it hasn't any more, all of them
 * are looked through, in a thread: a device only asked its name and closed again never shows.
 * (Another account's programs can't be looked into. For those, the sign is there if the last
 * thing that happened was an opening. They aren't counted: the kernel tells of two closings
 * at once as one, and a count would leave the sign there for good.)
 *
 * A window that fills the screen hides the menu bar: the sign is in the screen's corner then.
 *
 * Included by g4-shell.c after the menus' helpers; camera_bar_item() adds the item.
 */
#include <dirent.h>
#include <gio/gdesktopappinfo.h>
#include <glib-unix.h>
#include <sys/inotify.h>
#include "g4tr.h"
#ifndef CAM_DEV
#define CAM_DEV "/dev"
#endif
#ifndef CAM_FIREWIRE
#define CAM_FIREWIRE "/sys/bus/firewire/devices"
#endif

typedef struct {
	int wd;                         /* the kernel's number for this watch */
	gboolean open;                  /* the last thing told of it was an opening */
	char *path;
} CamDev;

static GtkWidget *cam_item;
static GPtrArray *cam_devs;             /* CamDev* */
static int cam_fd = -1, cam_dir;
static guint cam_soon;
static char *cam_user;                  /* who has it open: a name, or "" */
static int cam_pid;                     /* ...and its PID, if it can be seen */
static gboolean cam_walking, cam_again; /* the thread is looking; something happened meanwhile */

static void cam_dev_free(CamDev *d)
{
	g_free(d->path);
	g_free(d);
}

/* fwN is a camera if one of its units speaks the cameras' protocol (IIDC, 0x00a02d); a disk isn't. */
static gboolean cam_firewire(const char *fw)
{
	gboolean yes = FALSE;
	for (int i = 0; i < 8 && !yes; i++) {
		g_autofree char *f = g_strdup_printf(CAM_FIREWIRE "/%s.%d/specifier_id", fw, i), *t = NULL;
		if (!g_file_get_contents(f, &t, NULL, NULL))
			continue;
		yes = g_ascii_strtoull(t, NULL, 16) == 0xa02d;
	}
	return yes;
}

/* TRUE: a camera that wasn't watched yet */
static gboolean cam_watch(const char *name)
{
	const char *n = g_str_has_prefix(name, "video") ? name + 5 : g_str_has_prefix(name, "fw") ? name + 2 : NULL;
	if (!n || !*n || strspn(n, "0123456789") != strlen(n) || (name[0] == 'f' && !cam_firewire(name)))
		return FALSE;
	g_autofree char *p = g_strconcat(CAM_DEV "/", name, NULL);
	int wd = inotify_add_watch(cam_fd, p, IN_OPEN | IN_CLOSE);
	if (wd < 0)
		return FALSE;
	for (guint i = 0; i < cam_devs->len; i++)
		if (((CamDev *)cam_devs->pdata[i])->wd == wd)
			return FALSE;
	CamDev *d = g_new0(CamDev, 1);
	*d = (CamDev){wd, FALSE, g_steal_pointer(&p)};
	g_ptr_array_add(cam_devs, d);
	return TRUE;
}

static void cam_watch_all(void)
{
	GDir *g = g_dir_open(CAM_DEV, 0, NULL);
	const char *n;
	while (g && (n = g_dir_read_name(g)))
		cam_watch(n);
	if (g)
		g_dir_close(g);
}

/* Whether /proc/PID has one of these open */
static gboolean cam_holds(const char *pid, char *const *paths)
{
	gboolean yes = FALSE;
	char dir[300], link[600], to[256];
	g_snprintf(dir, sizeof dir, "/proc/%s/fd", pid);
	DIR *fds = opendir(dir);
	struct dirent *f;
	while (fds && !yes && (f = readdir(fds))) {
		g_snprintf(link, sizeof link, "%s/%s", dir, f->d_name);
		ssize_t n = readlink(link, to, sizeof to - 1);
		if (n <= 0)
			continue;
		to[n] = 0;
		yes = g_strv_contains((const char *const *)paths, to);
	}
	if (fds)
		closedir(fds);
	return yes;
}

/* ...or closed it, and still has its pictures' memory: the camera goes on sending */
static gboolean cam_maps(const char *pid, char *const *paths)
{
	gboolean yes = FALSE;
	char name[300], *line = NULL;
	size_t room = 0;
	g_snprintf(name, sizeof name, "/proc/%s/maps", pid);
	FILE *f = fopen(name, "re");
	while (f && !yes && getline(&line, &room, f) > 0) {
		char *path = strchr(line, '/');
		if (!path)
			continue;
		path[strcspn(path, "\n")] = 0;
		yes = g_strv_contains((const char *const *)paths, path);
	}
	free(line);
	if (f)
		fclose(f);
	return yes;
}

static int cam_find(char *const *paths, gboolean (*uses)(const char *pid, char *const *paths))
{
	int found = 0;
	DIR *proc = opendir("/proc");
	struct dirent *p;
	while (proc && !found && (p = readdir(proc)))
		if (g_ascii_isdigit(p->d_name[0]) && uses(p->d_name, paths))
			found = atoi(p->d_name);
	if (proc)
		closedir(proc);
	return found;
}

static void cam_walk(GTask *t, gpointer src, gpointer paths, GCancellable *c)
{
	(void)src; (void)c;
	int pid = cam_find(paths, cam_holds);
	g_task_return_int(t, pid ? pid : cam_find(paths, cam_maps));
}

/* A program's name as people know it: its launcher's, or its own. */
static char *cam_name(int pid)
{
	g_autofree char *link = g_strdup_printf("/proc/%d/exe", pid), *exe = g_file_read_link(link, NULL);
	if (!exe)
		return g_strdup("");
	g_autofree char *base = g_path_get_basename(exe);
	Known *k = known_for(base, NULL);
	if (k && k->name)
		return g_strdup(k->name);
	/* (one that isn't in Applications) */
	g_autofree char *id = g_strconcat(base, ".desktop", NULL);
	g_autoptr(GDesktopAppInfo) a = g_desktop_app_info_new(id);
	return g_strdup(a ? g_app_info_get_display_name(G_APP_INFO(a)) : base);
}

/* ---- In the corner of the screen, over a window that fills it ---- */

#define CAM_CORNER_W 34
#define CAM_CORNER_H 18

static GtkWidget *cam_corner;
static guint cam_corner_id;

static void cam_shape(cairo_t *cr, double y)
{
	cairo_new_sub_path(cr);
	cairo_arc(cr, 3.5, y - 3, 2.5, G_PI, 1.5 * G_PI);
	cairo_arc(cr, 9.5, y - 3, 2.5, 1.5 * G_PI, 2 * G_PI);
	cairo_arc(cr, 9.5, y + 3, 2.5, 0, .5 * G_PI);
	cairo_arc(cr, 3.5, y + 3, 2.5, .5 * G_PI, G_PI);
	cairo_close_path(cr);
	cairo_move_to(cr, 13, y - .8);
	cairo_line_to(cr, 17, y - 4);
	cairo_line_to(cr, 17, y + 4);
	cairo_line_to(cr, 13, y + .8);
	cairo_close_path(cr);
	cairo_fill(cr);
}

static gboolean draw_cam_corner(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)w; (void)u;
	cairo_set_source_rgb(cr, .1, .1, .11);
	cairo_paint(cr);
	cairo_translate(cr, 8, 0);
	cairo_set_source_rgb(cr, .16, .72, .3);
	cam_shape(cr, CAM_CORNER_H / 2);
	return TRUE;
}

/* Whether the window in front fills the display that has the menu bar */
static gboolean cam_filled(void)
{
	Window front = active_window(), top, child;
	int x = 0, y = 0, n;
	unsigned w = 0, h = 0, m;
	if (!front || !has_atom(front, "_NET_WM_STATE", "_NET_WM_STATE_FULLSCREEN"))
		return FALSE;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	gboolean ok = XGetGeometry(dpy, front, &top, &n, &n, &w, &h, &m, &m) &&
		      XTranslateCoordinates(dpy, front, root, 0, 0, &x, &y, &child);
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	return ok && x <= MX && y <= MY && x + (int)w >= MX + SW && y + (int)h >= MY + BAR;
}

static void cam_corner_look(void)
{
	if (!cam_user || !cam_filled()) {
		if (cam_corner)
			gtk_widget_destroy(cam_corner);
		cam_corner = NULL;
		return;
	}
	if (!cam_corner) {
		cam_corner = gtk_window_new(GTK_WINDOW_POPUP);
		gtk_window_set_default_size(GTK_WINDOW(cam_corner), CAM_CORNER_W, CAM_CORNER_H);
		gtk_widget_set_app_paintable(cam_corner, TRUE);
		g_signal_connect(cam_corner, "draw", G_CALLBACK(draw_cam_corner), NULL);
		gtk_widget_realize(cam_corner);
		cut(gtk_widget_get_window(cam_corner), CAM_CORNER_W, CAM_CORNER_H, CAM_CORNER_H / 2);
		cairo_region_t *none = cairo_region_create();   /* (clicks go through it) */
		gdk_window_input_shape_combine_region(gtk_widget_get_window(cam_corner), none, 0, 0);
		cairo_region_destroy(none);
	}
	gtk_window_move(GTK_WINDOW(cam_corner), MX + SW - CAM_CORNER_W - 8, MY + 6);
	gtk_widget_show(cam_corner);
	gdk_window_raise(gtk_widget_get_window(cam_corner));
}

static gboolean cam_look(gpointer u);

/* Every other second, and only while a camera is on: a window can fill the screen without another coming to the front,
 * and a program can have ended without the kernel telling of its camera. */
static gboolean cam_corner_again(gpointer u)
{
	(void)u;
	char proc[32];
	g_snprintf(proc, sizeof proc, "/proc/%d", cam_pid);
	if (cam_pid && !cam_soon && access(proc, F_OK) != 0)
		cam_soon = g_timeout_add(100, cam_look, NULL);
	cam_corner_look();
	if (cam_user)
		return G_SOURCE_CONTINUE;
	cam_corner_id = 0;
	return G_SOURCE_REMOVE;
}

static void cam_show(int pid)
{
	gboolean open = FALSE;
	for (guint i = 0; i < cam_devs->len; i++)
		open |= ((CamDev *)cam_devs->pdata[i])->open;
	cam_pid = pid;
	g_free(cam_user);
	cam_user = pid ? cam_name(pid) : open ? g_strdup("") : NULL;
	gtk_widget_set_visible(cam_item, cam_user != NULL);
	cam_corner_look();
	if (cam_user && !cam_corner_id)
		cam_corner_id = g_timeout_add_seconds(2, cam_corner_again, NULL);
}

static void cam_walked(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o; (void)u;
	cam_walking = FALSE;
	cam_show((int)g_task_propagate_int(G_TASK(r), NULL));
	if (cam_again && !cam_soon)
		cam_soon = g_timeout_add(500, cam_look, NULL);
	cam_again = FALSE;
}

static gboolean cam_look(gpointer u)
{
	(void)u;
	cam_soon = 0;
	if (cam_walking) {
		cam_again = TRUE;
		return G_SOURCE_REMOVE;
	}
	if (!cam_devs->len) {
		cam_show(0);
		return G_SOURCE_REMOVE;
	}
	g_auto(GStrv) paths = g_new0(char *, cam_devs->len + 1);
	for (guint i = 0; i < cam_devs->len; i++)
		paths[i] = g_strdup(((CamDev *)cam_devs->pdata[i])->path);
	char pid[16];
	g_snprintf(pid, sizeof pid, "%d", cam_pid);
	if (cam_pid && cam_holds(pid, paths)) {
		cam_show(cam_pid);
		return G_SOURCE_REMOVE;
	}
	cam_walking = TRUE;
	g_autoptr(GTask) t = g_task_new(NULL, NULL, cam_walked, NULL);
	g_task_set_task_data(t, g_steal_pointer(&paths), (GDestroyNotify)g_strfreev);
	g_task_run_in_thread(t, cam_walk);
	return G_SOURCE_REMOVE;
}

static gboolean on_cam_event(gint fd, GIOCondition c, gpointer u)
{
	(void)c; (void)u;
	union { struct inotify_event e; char room[4096]; } b;
	ssize_t n;
	gboolean look = FALSE;
	while ((n = read(fd, &b, sizeof b)) > 0)
		for (char *p = b.room; p < b.room + n;) {
			const struct inotify_event *e = (const struct inotify_event *)(const void *)p;
			p += sizeof *e + e->len;
			if (e->mask & IN_Q_OVERFLOW) {          /* (some weren't told: only what can be seen counts) */
				for (guint i = 0; i < cam_devs->len; i++)
					((CamDev *)cam_devs->pdata[i])->open = FALSE;
				look = TRUE;
			} else if (e->wd == cam_dir) {
				/* (a new camera may have been opened before it was watched) */
				if (e->len && cam_watch(e->name))
					look = TRUE;
			} else {
				for (guint i = 0; i < cam_devs->len; i++) {
					CamDev *d = cam_devs->pdata[i];
					if (d->wd != e->wd)
						continue;
					look = TRUE;
					if (e->mask & IN_IGNORED) {     /* unplugged */
						g_ptr_array_remove_index(cam_devs, i);
						break;
					}
					d->open = (e->mask & IN_OPEN) != 0;
				}
			}
		}
	if (look && !cam_soon)
		cam_soon = g_timeout_add(500, cam_look, NULL);
	return G_SOURCE_CONTINUE;
}

static gboolean draw_cam(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	double y = floor(gtk_widget_get_allocated_height(w) / 2.);
	if (gtk_widget_get_state_flags(gtk_widget_get_ancestor(w, GTK_TYPE_MENU_ITEM)) & GTK_STATE_FLAG_PRELIGHT)
		ink(w, cr, 1);                  /* (green on the blue of an open menu is hard to see) */
	else
		cairo_set_source_rgb(cr, .16, .72, .3);
	cam_shape(cr, y);
	return TRUE;
}

static void on_cam_menu(GtkWidget *menu, gpointer u)
{
	(void)u;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(menu));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	/* TR: %s is a program's name */
	g_autofree char *t = cam_user && *cam_user ? g_strdup_printf(_("%s is using the camera"), cam_user)
						   : g_strdup(_("A program is using the camera"));
	menu_add(menu, t, NULL, NULL);          /* (to be read: a disabled one is faint) */
	menu_line(menu);
	menu_add(menu, _("Open Camera"), G_CALLBACK(on_run), "g4-camera");
	gtk_widget_show_all(menu);
}

static void camera_bar_item(GtkWidget *right)
{
	GtkWidget *menu = gtk_menu_new();
	g_signal_connect(menu, "show", G_CALLBACK(on_cam_menu), NULL);
	menu_add(menu, _("Open Camera"), NULL, NULL);
	style_menu(menu);
	cam_item = bar_item(right, drawing(18, G_CALLBACK(draw_cam)), menu);
	gtk_widget_show_all(cam_item);
	gtk_widget_set_no_show_all(cam_item, TRUE);
	gtk_widget_hide(cam_item);
	cam_devs = g_ptr_array_new_with_free_func((GDestroyNotify)cam_dev_free);
	cam_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (cam_fd < 0)
		return;
	/* (made, and allowed to be opened: udev sets that a moment later) */
	cam_dir = inotify_add_watch(cam_fd, CAM_DEV, IN_CREATE | IN_ATTRIB);
	cam_watch_all();
	g_unix_fd_add(cam_fd, G_IO_IN, on_cam_event, NULL);
	if (cam_devs->len)
		cam_soon = g_timeout_add(500, cam_look, NULL);  /* (one that was open before the bar was) */
}
