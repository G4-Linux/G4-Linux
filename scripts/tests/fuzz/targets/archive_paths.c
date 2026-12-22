/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Archive: names and links in archives. Nothing may land outside the folder. */
#include "jobs.c"
#include "outside.h"
#include <signal.h>
#include <sys/resource.h>

char *arc_ask_password(Job *j) { (void)j; return NULL; }

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	static int once;
	if (!once++) {
		struct rlimit r = {16 << 20, 16 << 20};
		signal(SIGXFSZ, SIG_IGN);
		setrlimit(RLIMIT_FSIZE, &r);
	}
	outside_begin("paths");
	g_autofree char *f = g_build_filename(sandbox, "in.bin", NULL);
	if (!g_file_set_contents(f, (const char *)data, size, NULL))
		return 0;
	Job j = {0};
	g_mutex_init(&j.lock);
	j.name = j.dir_name = "x";
	j.dir = inside;
	j.cancel = g_cancellable_new();
	char *reason = NULL;
	gboolean raw;
	/* (the real path, as expand() has it) */
	char *real = realpath(inside, NULL);
	expand_libarchive(&j, f, real, &raw, &reason);
	g_free(reason);
	unlink(f);
	outside_check();
	tidy_tree(NULL, real, 2);
	outside_check();
	remove_tree(real);
	outside_check();
	free(real);
	g_free(j.note);
	g_object_unref(j.cancel);
	g_mutex_clear(&j.lock);
	return 0;
}
