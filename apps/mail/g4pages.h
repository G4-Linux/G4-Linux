/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * g4pages.h: when the Mac's memory is all used, a page goes first (Browser and Mail; their
 * copies of this file are the same).
 *
 * The kernel then ends the largest program, and that may be the desktop or the window with
 * the pages. A page's own process holds little that can't be loaded again, so it's marked
 * to go before everything else: the largest page first. A program needs no rights for that;
 * only going later than others does.
 *
 *   g4_pages_go_first(context)   once, before the first page
 *   g4_pages_out_of_memory()     in "web-process-terminated": did the kernel end something
 *                                for want of memory since a page's process last started?
 */
#ifndef G4PAGES_H
#define G4PAGES_H
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* 900 of 1000: as if a page were larger by 90% of all memory and swap. Only a program that
 * has nearly all of it for itself still goes before a page. */
#define G4_PAGES_FIRST 900

/* A program may want to know each page's process: it defines this before. */
#ifndef G4_PAGES_FOUND
#define G4_PAGES_FOUND(pid) ((void)0)
#endif

static guint64 g4_pages_kills;
static int g4_pages_looks, g4_pages_missing;

/* What the kernel has ended for want of memory since the Mac started. */
static inline guint64 g4_pages_count_kills(void)
{
	g_autofree char *s = NULL;
	if (!g_file_get_contents("/proc/vmstat", &s, NULL, NULL))
		return 0;
	const char *at = strstr(s, "\noom_kill ");
	return at ? g_ascii_strtoull(at + 10, NULL, 10) : 0;
}

/* The process's parent, or 0; its name goes to comm (at least 17 bytes). */
static inline int g4_pages_parent(int pid, char *comm)
{
	char path[40], line[128];
	int parent = 0;
	*comm = '\0';
	snprintf(path, sizeof path, "/proc/%d/stat", pid);
	FILE *f = fopen(path, "re");
	if (!f)
		return 0;
	if (fgets(line, sizeof line, f)) {
		char *a = strchr(line, '('), *z = strrchr(line, ')');   /* (a name may hold both) */
		if (a && z && z > a && sscanf(z + 1, " %*c %d", &parent) == 1) {
			*z = '\0';
			g_strlcpy(comm, a + 1, 17);
		}
	}
	fclose(f);
	return parent;
}

/* Marks the page processes below this program that aren't yet. How many those were. */
static inline int g4_pages_mark(void)
{
	int marked = 0;
	GDir *d = g_dir_open("/proc", 0, NULL);
	const char *name;
	while (d && (name = g_dir_read_name(d))) {
		char comm[17], other[17], path[40], now[16] = "";
		int pid = atoi(name), up = pid > 0 ? g4_pages_parent(pid, comm) : 0;
		if (!up || strcmp(comm, "WebKitWebProces"))
			continue;
		for (int i = 0; i < 6 && up > 1 && up != (int)getpid(); i++)   /* (the sandbox's bwrap is between, twice) */
			up = g4_pages_parent(up, other);
		if (up != (int)getpid())
			continue;
		G4_PAGES_FOUND(pid);
		snprintf(path, sizeof path, "/proc/%d/oom_score_adj", pid);
		FILE *f = fopen(path, "r+e");
		if (!f)
			continue;
		if (fgets(now, sizeof now, f) && atoi(now) < G4_PAGES_FIRST) {
			rewind(f);
			marked += fprintf(f, "%d\n", G4_PAGES_FIRST) > 0 && fflush(f) == 0;
		}
		fclose(f);
	}
	if (d)
		g_dir_close(d);
	return marked;
}

static gboolean g4_pages_look(gpointer unused)
{
	(void)unused;
	g4_pages_missing -= g4_pages_mark();
	if (g4_pages_missing > 0 && --g4_pages_looks > 0)
		return G_SOURCE_CONTINUE;
	g4_pages_looks = g4_pages_missing = 0;
	return G_SOURCE_REMOVE;
}

/* WebKit says that a page's process starts, not which one it is, and on a G4 with its memory
 * full it can take many seconds: so it's looked for every 2 seconds, for a minute at most. */
static void g4_pages_starting(GObject *context, gpointer unused)
{
	(void)context; (void)unused;
	g4_pages_kills = g4_pages_count_kills();
	if (!g4_pages_looks)
		g_timeout_add_seconds(2, g4_pages_look, NULL);
	g4_pages_looks = 30;
	g4_pages_missing++;
}

static inline void g4_pages_go_first(gpointer context)
{
	g_signal_connect(context, "initialize-web-extensions", G_CALLBACK(g4_pages_starting), NULL);
}

static inline gboolean g4_pages_out_of_memory(void)
{
	guint64 now = g4_pages_count_kills();
	gboolean more = now > g4_pages_kills;
	g4_pages_kills = now;
	return more;
}
#endif
