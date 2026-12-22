/* SPDX-License-Identifier: GPL-2.0-or-later */
/* One of Archive Utility's jobs with no window (scripts/tests/archive-safe.sh):
 *   archive-safe expand FILE | compress FILE...   prints result, warning and error
 * A folder's list ends with an error where something is named "bad place", as at one on an old disk. */
#define _GNU_SOURCE
#include "arc.h"
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>

#define UP_TO_THE_BAD_PLACE(type, name) \
	struct type *name(DIR *d) \
	{ \
		static struct type *(*real)(DIR *); \
		if (!real) \
			real = (struct type *(*)(DIR *))dlsym(RTLD_NEXT, #name); \
		struct type *e = real(d); \
		if (!e || strcmp(e->d_name, "bad place")) \
			return e; \
		errno = EIO; \
		return NULL; \
	}
UP_TO_THE_BAD_PLACE(dirent, readdir)
UP_TO_THE_BAD_PLACE(dirent64, readdir64)

GtkApplication *arc_app;
char *arc_ask_password(Job *j) { (void)j; return NULL; }

static void done(GObject *o, GAsyncResult *r, gpointer loop) { (void)o; (void)r; g_main_loop_quit(loop); }

int main(int argc, char **argv)
{
	if (argc < 3)
		return 2;
	Job *j = job_new(argv[1][0] == 'e' ? JOB_EXPAND : JOB_COMPRESS, argv + 2);
	GMainLoop *l = g_main_loop_new(NULL, FALSE);
	job_run(j, done, l);
	g_main_loop_run(l);
	printf("result=%s\nwarning=%s\nerror=%s\n", j->result ? j->result : "", j->warning ? j->warning : "", j->error ? j->error : "");
	int bad = j->error != NULL;
	job_free(j);
	g_main_loop_unref(l);
	return bad;
}
