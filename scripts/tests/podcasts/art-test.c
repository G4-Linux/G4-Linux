/* SPDX-License-Identifier: GPL-2.0-or-later */
/* art-test: Podcasts' artwork reader (apps/podcasts/art.c) given pictures made to use up the memory. Each is tried in
 * a process of its own, which may take no more than 100 MB over what it had, or 8 if it can be read a row at a time; made by art-pictures.py.
 *   art-test DIR      no-NAME: must be refused; yes-NAME: must be shown */
#include "podcasts.h"
#include <stdio.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

const char *cache_dir(void) { return g_get_tmp_dir(); }

static long most(void)
{
	struct rusage r;
	getrusage(RUSAGE_SELF, &r);
	return r.ru_maxrss / 1024;
}

int main(int argc, char **argv)
{
	int failed = 0, n = 0;
	GDir *d = argc > 1 ? g_dir_open(argv[1], 0, NULL) : NULL;
	for (const char *f; d && (f = g_dir_read_name(d));) {
		g_autofree char *path = g_build_filename(argv[1], f, NULL), *data = NULL;
		gsize len;
		if (!g_file_get_contents(path, &data, &len, NULL))
			continue;
		n++;
		fflush(stdout);
		pid_t p = fork();
		if (!p) {
			long had = most();
			cairo_surface_t *s = art_decode((guchar *)data, len, ART_GRID, ART_GRID, TRUE);
			gboolean shown = s != NULL, want = g_str_has_prefix(f, "yes");
			long took = most() - had, may = strstr(f, "-c") ? 8 : 100;
			gboolean ok = shown == want && took < may && (!s || cairo_image_surface_get_width(s) == ART_GRID);
			printf("%s %s: %s, %ld MB\n", ok ? "ok   " : "FAIL ", f, shown ? "shown" : "refused", took);
			fflush(stdout);
			_exit(!ok);
		}
		int st = 1;
		waitpid(p, &st, 0);
		failed += st != 0;
	}
	printf("art-test: %d passed, %d failed\n", n - failed, failed);
	return failed || !n;
}
