/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * putaway.h: a page's process moves its own memory out, into the compressed memory first. (A part of page-part.c.)
 *
 * tabsleep.h asks for it, for a tab that nobody has looked at for a while. Nothing is lost: what the page touches again
 * comes back by itself, 4 KB at a time, and the rest stays out. The kernel lets any process do this to itself; doing it to
 * another one takes a right (CAP_SYS_NICE) that the Browser doesn't have and needn't get.
 *
 * Only what is the process's own and written to: heaps, the scripts' memory, stacks. The programs' files are shared, and
 * the kernel lets go of them by itself.
 *
 * In slices, with a pause after each: the page's process has a lower priority by then (giveway.h), and a click on the
 * tab must not wait until all of it is out. */
#include <glib.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#ifndef MADV_PAGEOUT
#define MADV_PAGEOUT 21
#endif
#define AWAY_PIECE (256u << 10)    /* bytes at once */
#define AWAY_SLICE 0.02            /* seconds of work, and then ... */
#define AWAY_PAUSE 20              /* ... milliseconds for others */

typedef struct { gsize from, to; } AwayPart;

static GArray *away_parts;         /* what's still to go; NULL: nothing is going on */
static guint away_id, away_mb;     /* the timer; so many MB of addresses were asked for */
static void (*away_done)(guint mb);

/* A line of /proc/self/maps: written to by this process alone, and no file behind it. */
static gboolean away_line(const char *line, AwayPart *p)
{
	unsigned long from, to, inode;
	char may[5];
	if (sscanf(line, "%lx-%lx %4s %*s %*s %lu", &from, &to, may, &inode) != 4)
		return FALSE;
	*p = (AwayPart){ from, to };
	return may[0] == 'r' && may[1] == 'w' && may[3] == 'p' && !inode && to > from;
}

static void away_stop(void)
{
	g_clear_handle_id(&away_id, g_source_remove);
	g_clear_pointer(&away_parts, g_array_unref);
}

static gboolean away_slice(gpointer unused)
{
	(void)unused;
	gint64 until = g_get_monotonic_time() + (gint64)(AWAY_SLICE * 1e6);
	while (away_parts->len && g_get_monotonic_time() < until) {
		AwayPart *p = &g_array_index(away_parts, AwayPart, away_parts->len - 1);
		gsize n = MIN(p->to - p->from, AWAY_PIECE);
		/* (Refused for memory that is locked, or gone since: then it stays, or there's nothing to do. It never
		 * destroys anything, whatever lies at that address by now.) */
		(void)madvise((void *)p->from, n, MADV_PAGEOUT);
		p->from += n;
		if (p->from >= p->to)
			g_array_set_size(away_parts, away_parts->len - 1);
	}
	if (away_parts->len)
		return G_SOURCE_CONTINUE;
	away_id = 0;
	away_stop();
	if (away_done)
		away_done(away_mb);
	return G_SOURCE_REMOVE;
}

/* Begins; done is called at the end, unless away_stop() comes first. FALSE: there's no telling what it has. */
static gboolean away_start(void (*done)(guint mb))
{
	FILE *f = fopen("/proc/self/maps", "re");
	char line[512];
	gsize all = 0;
	if (!f)
		return FALSE;
	away_stop();
	away_parts = g_array_new(FALSE, FALSE, sizeof(AwayPart));
	while (fgets(line, sizeof line, f)) {
		AwayPart p;
		if (away_line(line, &p)) {
			g_array_append_val(away_parts, p);
			all += p.to - p.from;
		}
		while (!strchr(line, '\n') && fgets(line, sizeof line, f))
			;      /* (the rest of a long name) */
	}
	fclose(f);
	away_mb = all >> 20;
	away_done = done;
	away_id = g_timeout_add_full(G_PRIORITY_LOW, AWAY_PAUSE, away_slice, NULL, NULL);
	return TRUE;
}
