/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The end of a recording in Voice Memos (apps/voicememos/audio.c) while the disk doesn't answer. voicememos-disk.sh runs it.
 *   voicememos-disk well|stuck|full|cancel FILE */
#define _GNU_SOURCE
#include "audio.c"
#include <signal.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>

/* What writing to a file does: once nothing for so many seconds; and after that, if full, no more */
static volatile int stuck, full;

static gboolean no_room(int fd)
{
	struct stat s;
	if (fstat(fd, &s) || !S_ISREG(s.st_mode))
		return FALSE;
	int n = stuck;
	stuck = 0;
	if (n) {
		g_usleep((gulong)n * G_USEC_PER_SEC);
		full *= 2;
	}
	if (full < 2)
		return FALSE;
	errno = ENOSPC;
	return TRUE;
}

ssize_t write(int fd, const void *b, size_t n) { return no_room(fd) ? -1 : syscall(SYS_write, fd, b, n); }
ssize_t writev(int fd, const struct iovec *v, int n) { return no_room(fd) ? -1 : syscall(SYS_writev, fd, v, n); }

static gboolean over, well;
static double secs = -1;
static void on_done(Recorder *r, gboolean ok, const char *error, gpointer u) { (void)r; (void)error; (void)u; over = TRUE; well = ok; }
static void on_read(gboolean ok, GByteArray *peaks, gint64 samples, gpointer u) { (void)ok; (void)peaks; (void)u; secs = (double)samples / 48000; over = TRUE; }

/* The main loop, as the window has it */
static void go_on(int ms)
{
	gint64 from = g_get_monotonic_time();
	while (!over && g_get_monotonic_time() - from < ms * (gint64)1000)
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(2000);
}

static void hangs(int s)
{
	(void)s;
	static const char t[] = "held for good\n";
	_exit(syscall(SYS_write, 1, t, sizeof t - 1) < 0 ? 2 : 1);
}

int main(int argc, char **argv)
{
	if (argc != 3 || !audio_init(NULL))
		return 2;
	const char *what = argv[1], *path = argv[2];
	g_setenv("G4_VOICEMEMOS_SOURCE", "audiotestsrc is-live=true", TRUE);
	signal(SIGALRM, hangs);
	Recorder *r = recorder_start(path, on_done, NULL, NULL);
	if (!r)
		return 2;
	/* Until some two seconds are in the file (a slow Mac takes a while to begin) */
	struct stat s;
	for (int i = 0; i < 300 && !over && (stat(path, &s) || s.st_size < 8192); i++)
		go_on(100);
	if (strcmp(what, "well")) {
		full = strcmp(what, "stuck") != 0;
		stuck = 15;
		go_on(5000);            /* (the queue has room for two) */
	}
	alarm(40);
	gint64 t = g_get_monotonic_time(), n = recorder_samples(r);
	if (!strcmp(what, "cancel"))
		recorder_cancel(r);
	else
		recorder_finish(r);
	int held = (int)((g_get_monotonic_time() - t) / 1000);
	if (!strcmp(what, "cancel")) {
		fprintf(stderr, "%s: held for %d ms\n", what, held);
		printf("it comes back, and no file: %s\n", access(path, F_OK) ? "yes" : "no");
	} else {
		go_on(30000);
		gboolean ended = over;
		over = FALSE;
		decode_file(path, 0, -1, NULL, on_read, NULL);
		go_on(20000);
		double all = (double)n / 48000;
		fprintf(stderr, "%s: held for %d ms, %.2f s recorded, %.2f s in the file\n", what, held, all, secs);
		printf("%s, %s, %s\n", held < 3000 ? "not held" : "held", !ended ? "never ended" : well ? "ended well" : "ended, not well",
		       secs > (full ? 1 : all - .1) && secs < all + .1 ? "the sound is there" : "sound is missing");
	}
	alarm(0);
	recorder_free(r);
	return 0;
}
