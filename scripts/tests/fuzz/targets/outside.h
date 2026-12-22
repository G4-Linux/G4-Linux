/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A folder to expand into, in a folder where nothing else may change:
 * sandbox/in.cpt, sandbox/keep/file, sandbox/a/b/inside. */
#pragma once
#include <ftw.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static char *sandbox, *inside;
static int seen_outside;

static int o_rm(const char *p, const struct stat *st, int flag, struct FTW *ftw)
{
	(void)st, (void)ftw;
	if (flag == FTW_D || flag == FTW_DP || flag == FTW_DNR)
		chmod(p, 0700), rmdir(p);
	else
		unlink(p);
	return 0;
}

static int o_open(const char *p, const struct stat *st, int flag, struct FTW *ftw)
{
	(void)ftw;
	if ((flag == FTW_D || flag == FTW_DNR) && (st->st_mode & 0700) != 0700)
		chmod(p, 0700);
	return 0;
}

static void o_remove(const char *p)
{
	nftw(p, o_open, 20, FTW_PHYS);
	nftw(p, o_rm, 20, FTW_PHYS | FTW_DEPTH);
}

static void o_end(void)
{
	if (sandbox)
		o_remove(sandbox);
}

static void outside_begin(const char *name)
{
	if (!sandbox) {
		sandbox = g_strdup_printf("%s/fuzz-%s-%d", g_get_tmp_dir(), name, (int)getpid());
		inside = g_build_filename(sandbox, "a/b/inside", NULL);
		atexit(o_end);
	}
	g_autofree char *k = g_build_filename(sandbox, "keep", NULL), *kf = g_build_filename(k, "file", NULL);
	if (!g_file_test(kf, G_FILE_TEST_EXISTS)) {
		g_mkdir_with_parents(k, 0755);
		g_file_set_contents(kf, "keep me", -1, NULL);
		chmod(kf, 0644);
	}
	o_remove(inside);
	g_mkdir_with_parents(inside, 0755);
}

static int o_count(const char *p, const struct stat *st, int flag, struct FTW *ftw)
{
	(void)p, (void)st, (void)flag, (void)ftw;
	size_t n = strlen(inside);
	if (strncmp(p, inside, n) || (p[n] && p[n] != '/'))
		seen_outside++;
	return 0;
}

/* Abort if anything outside `inside` was made, changed or removed. */
static void outside_check(void)
{
	g_autofree char *kf = g_build_filename(sandbox, "keep/file", NULL);
	g_autofree char *t = NULL;
	struct stat st;
	seen_outside = 0;
	nftw(sandbox, o_count, 20, FTW_PHYS);
	/* sandbox, a, a/b, keep, keep/file */
	if (seen_outside != 5 || lstat(kf, &st) || (st.st_mode & 0777) != 0644 || st.st_nlink != 1 ||
	    !g_file_get_contents(kf, &t, NULL, NULL) || strcmp(t, "keep me")) {
		fprintf(stderr, "ESCAPED the folder: %d things outside it (5 expected), %s\n", seen_outside, t ? t : "file gone");
		abort();
	}
}
