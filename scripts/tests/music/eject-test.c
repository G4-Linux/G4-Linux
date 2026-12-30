/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Ejecting a CD from Music (apps/music/cd.c) with a pretend drive. It behaves as a real one was seen to: with its door
 * locked it takes an eject without an error and keeps the disc. Run by music-eject.sh. */
#include <errno.h>
#include <gst/gst.h>
#include <gtk/gtk.h>
#include <linux/cdrom.h>
#include <stdarg.h>

static struct {
	int disc, locked, busy, stuck, slow;     /* busy: EBUSY so many times; stuck: says a number above 0, and keeps it */
	int unlocks, ejects, asked;              /* how often; asked: the drive's state, while the tray moves */
	gboolean moving;
	GThread *by;
} drive;

static int drive_ioctl(int fd, unsigned long what, ...)
{
	(void)fd;
	va_list l;
	va_start(l, what);
	long arg = va_arg(l, long);
	va_end(l);
	switch (what) {
	case CDROM_DRIVE_STATUS:
		drive.asked += drive.moving && g_thread_self() != drive.by;
		return drive.disc ? CDS_DISC_OK : CDS_TRAY_OPEN;
	case CDROM_DISC_STATUS: return CDS_AUDIO;
	case CDROMREADTOCHDR: *(struct cdrom_tochdr *)arg = (struct cdrom_tochdr){1, 2}; return 0;
	case CDROMREADTOCENTRY: {
		struct cdrom_tocentry *e = (void *)arg;
		e->cdte_addr.lba = e->cdte_track == CDROM_LEADOUT ? 30000 : (e->cdte_track - 1) * 15000;
		e->cdte_ctrl = 0;
		return 0;
	}
	case CDROM_LOCKDOOR:
		if (!arg)
			drive.unlocks++;
		if (drive.busy) {
			drive.busy -= drive.busy > 0;
			errno = EBUSY;
			return -1;
		}
		drive.locked = arg != 0;
		return 0;
	case CDROMEJECT:
		drive.ejects++;
		drive.by = g_thread_self();
		if (drive.busy) {
			errno = EBUSY;
			return -1;
		}
		if (drive.stuck)
			return 2;
		if (drive.locked)
			return 0;
		drive.moving = TRUE;
		g_usleep(drive.slow * 1000);
		drive.moving = FALSE;
		drive.disc = 0;
		return 0;
	}
	errno = ENOTTY;
	return -1;
}
#define ioctl drive_ioctl
#include "cd.c"

GtkWidget *app_window;
GKeyFile *settings;
char *library_override;
Track *player_track;
static char *shown;
static int failed, stopped, changes;

void ui_library_changed(void) {}
void ui_status(const char *t) { (void)t; }
void ui_show_error(const char *a, const char *b) { g_free(shown); shown = g_strdup_printf("%s: %s", a, b); }
void ui_refresh_rows(void) {}
void ui_cd_changed(void) { changes++; }
void ui_set_cover_for_album(Album *a) { (void)a; }
void player_library_changed(void) {}
void player_stop(void) { stopped++; player_track = NULL; }
gboolean player_have(const char *n) { (void)n; return TRUE; }
void online_want_cover(Album *a) { (void)a; }
void online_cd_lookup(const char *d, int n) { (void)d; (void)n; }
GtkWidget *songs_view_new(gboolean a) { (void)a; return NULL; }
void songs_view_set(GtkWidget *w, GPtrArray *t) { (void)w; (void)t; }
cairo_surface_t *ui_icon(const char *n, int s, double r, double g, double b) { (void)n; (void)s; (void)r; (void)g; (void)b; return NULL; }

static void check(const char *what, gboolean ok)
{
	g_print("%s  %s\n", ok ? "PASS" : "FAIL", what);
	failed += !ok;
}

static void insert(void)
{
	memset(&drive, 0, sizeof drive);
	drive.disc = drive.locked = 1;           /* (as udev leaves it) */
	g_clear_pointer(&shown, g_free);
	poll_drive(NULL);
}

/* Until it's done; the longest the window stood still, in ms */
static double eject(void)
{
	gint64 t = g_get_monotonic_time(), most = 0;
	cd_eject();
	do {
		poll_drive(NULL);                /* (as its timer does) */
		g_main_context_iteration(NULL, FALSE);
		gint64 n = g_get_monotonic_time();
		most = MAX(most, n - t);
		t = n;
		g_usleep(1000);
	} while (ejecting);
	return most / 1000.;
}

int main(void)
{
	settings = g_key_file_new();
	insert();
	check("a CD is found", cd_now && cd_now->ntracks == 2);
	drive.slow = 1500;
	player_track = cd_now->tracks->pdata[0];
	double still = eject();
	check("with its door locked by udev: it's unlocked, and the CD comes out", !drive.disc && drive.unlocks == 1 && !cd_now && !shown);
	check("the player stopped first", stopped == 1);
	g_print("      (the window stood still for %.0f ms at most, the tray took 1,500)\n", still);
	check("the window goes on while the tray moves, and doesn't ask the drive", still < 500 && !drive.asked);

	insert();
	drive.busy = 5;
	eject();
	check("the player still has the drive for half a second: waited for", !drive.disc && drive.unlocks == 6 && !shown);

	insert();
	drive.busy = -1;
	gint64 t = g_get_monotonic_time();
	eject();
	double s = (g_get_monotonic_time() - t) / 1e6;
	check("another program keeps it: given up after some 2 seconds", s > 1.5 && s < 5 && drive.disc);
	check("...and said, and the CD is still in the sidebar", shown && strstr(shown, "Another program") && cd_now);

	insert();
	drive.stuck = 1;
	eject();
	check("the drive answers with a number above 0 and keeps it: said", shown && strstr(shown, "let go") && cd_now);

	insert();
	imp.on = TRUE;
	changes = 0;
	cd_eject();
	check("not while a CD is being imported", !ejecting && !drive.ejects && cd_now && !changes);
	return failed != 0;
}
