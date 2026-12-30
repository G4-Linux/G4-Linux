/* SPDX-License-Identifier: GPL-2.0-or-later */
/* pbbuttonsd's eject key with a pretend drive: what it's told is written to a file, as another process tells it. Run by
 * pbbuttonsd-eject.sh. */
#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <linux/cdrom.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int note, state = CDS_DISC_OK, busy;      /* note: the file */
static const char *mounts = "/dev/null";

static void say(const char *s) { if (write(note, s, strlen(s)) < 0) _exit(3); }

static int drive_ioctl(int fd, unsigned long what, ...)
{
	(void)fd;
	va_list l;
	va_start(l, what);
	long arg = what == CDROM_LOCKDOOR ? va_arg(l, int) : 0;
	va_end(l);
	switch (what) {
	case CDROM_DRIVE_STATUS: return state;
	case CDROM_LOCKDOOR:
		if (busy) {
			busy--;
			errno = EBUSY;
			return -1;
		}
		say(arg ? "lock " : "unlock ");
		return 0;
	case CDROMEJECT:
		g_usleep(800000);
		say("eject ");
		return 0;
	case CDROMCLOSETRAY:
		g_usleep(800000);
		say("close ");
		return 0;
	}
	return -1;
}
static FILE *drive_fopen(const char *f, const char *how) { return fopen(strcmp(f, "/proc/mounts") ? f : mounts, how); }
#define ioctl drive_ioctl
#define fopen drive_fopen
#include "module_cdrom.c"
#undef fopen

/* The rest of pbbuttonsd */
int call_script(char *template, ...)
{
	va_list l;
	va_start(l, template);
	g_autofree char *s = g_strdup_vprintf(template, l);
	va_end(l);
	say(s);
	say(" ");
	return 0;
}
void singletag_to_clients(int action, tag_t tag, tag_t data) { (void)action; (void)tag; (void)data; }

static const char *file;
static int failed;
static void check(const char *what, const char *want, gboolean ok)
{
	g_autofree char *got = NULL;
	g_file_get_contents(file, &got, NULL, NULL);
	ok = ok && !g_strcmp0(got, want);
	printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok)
		printf("      wanted “%s”, got “%s”\n", want, got);
	failed += !ok;
	if (ftruncate(note, 0)) _exit(3);
}

/* The key, pressed so many times; whether pbbuttonsd was free again at once */
static gboolean press(int times)
{
	gint64 t = g_get_monotonic_time();
	for (int i = 0; i < times; i++)
		cdrom_eject();
	gboolean free_ = g_get_monotonic_time() - t < 300000;
	while (modbase_cdrom.mover)
		g_main_context_iteration(NULL, TRUE);
	return free_;
}

int main(int argc, char **argv)
{
	(void)argc;
	setbuf(stdout, NULL);
	file = argv[1];
	note = open(file, O_RDWR | O_CREAT | O_APPEND, 0600);
	modbase_cdrom.cdromdev = "/dev/zero";
	gboolean f = press(1);
	check("the door is unlocked, then the tray comes out, and pbbuttonsd is free meanwhile", "unlock eject ", f);
	f = press(3);
	check("pressed again while it moves: once is enough", "unlock eject ", f);
	busy = 3;
	press(1);
	check("a drive that's busy for a moment is waited for", "unlock eject ", TRUE);
	state = CDS_TRAY_OPEN;
	f = press(1);
	check("with the tray out the key closes it", "close ", f);
	state = CDS_DISC_OK;
	g_autofree char *m = g_strconcat(file, ".mounts", NULL);
	g_file_set_contents(m, "/dev/zero /run/media/somebody/A\\040disc\\040with\\040a\\040long\\040name iso9660 ro 0 0\n", -1, NULL);
	mounts = m;
	press(1);
	check("a mounted disc is unmounted first, by the drive's name", "/bin/umount /dev/zero unlock eject ", TRUE);
	return failed != 0;
}
