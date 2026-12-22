/* SPDX-License-Identifier: GPL-2.0-or-later */
/* buf.h: a file's text as Lathe holds it: an array of lines with a gap where the last
 * edit was, so a 50,000-line file opens in the time it takes to find its line ends, and a
 * key costs the same at the top of it as in a new one. Lines not yet changed point into
 * the text as it was read; a changed line has its own copy.
 *
 * No GTK here: tests/test-core.c runs it alone. Text is UTF-8; columns count bytes. */
#pragma once
#include <glib.h>

typedef struct { int line, col; } Pos;

static inline int pos_cmp(Pos a, Pos b) { return a.line != b.line ? (a.line < b.line ? -1 : 1) : a.col < b.col ? -1 : a.col > b.col; }
static inline Pos pos_min(Pos a, Pos b) { return pos_cmp(a, b) <= 0 ? a : b; }
static inline Pos pos_max(Pos a, Pos b) { return pos_cmp(a, b) >= 0 ? a : b; }

typedef struct {
	char *s;                /* not ended by a zero byte */
	int len;
	int cap;                /* 0: s is part of the file as read (Buf.block) */
	guint16 state;          /* the highlighter's state where the line starts (syntax.h) */
	guint8 end;             /* how it ends in the file: 0 as most do, else 1 + its Eol (file.h) */
} Line;

typedef struct Buf Buf;
/* The text from a to old_end became the text from a to new_end (text, len bytes). */
typedef void (*BufChanged)(Buf *b, Pos a, Pos old_end, Pos new_end, const char *text, int len, gpointer data);

typedef struct {
	Pos a, old_end, new_end;
	char *was, *now;        /* what was there, and what is */
	int was_len, now_len;
	guint8 *ends;           /* how the lines that went ended; NULL: as most do */
	guint group;            /* edits undone together */
} Change;

struct Lang;
struct Buf {
	Line *v;                /* the lines, with a gap */
	int n, size, gap;       /* lines; room; where the gap is */
	char *block;            /* the file as read */
	const struct Lang *lang;
	int longest;            /* bytes in the longest line there has been */
	/* undo: changes[0..at) are done, the rest undone */
	GArray *changes;
	guint at;
	int saved_at;           /* `at` when last saved; -1: that's gone */
	guint group;
	int depth;              /* within buf_begin ... buf_end */
	gboolean sealed;        /* the next typed letter starts a new undo step */
	gboolean readonly, replaying;
	gboolean mixed;         /* the lines don't all end the same way */
	/* highlighting: line states are right up to hl_ok; up to hl_old they'd be right again
	 * if one past hl_need came out the same */
	int hl_ok, hl_old, hl_need;
	GSList *listeners;
	guint serial;           /* goes up with every change */
	guint undo_bytes;
	const char *gone;       /* while listeners are told: the text that was there */
	int gone_len;
	gboolean below;         /* the last change also changed the colours of the lines after it */
};

Buf *buf_new(void);
void buf_free(Buf *b);
/* Take the text (which the buffer then owns), with \n line ends; forgets the undo history. */
void buf_set_text(Buf *b, char *text, gsize len);
char *buf_text(Buf *b, gsize *len);
/* How each line ends, one for every \n in the text. No ends: all the same. A line that is split gives its
 * end to both; lines put in the place of others take theirs; undo brings back what was there. */
void buf_set_ends(Buf *b, const guint8 *ends, int n);
GByteArray *buf_ends(const Buf *b);     /* NULL: all the same */
char *buf_range(Buf *b, Pos a, Pos z, int *len);

static inline Line *buf_line(const Buf *b, int i) { return &b->v[i < b->gap ? i : i + b->size - b->n]; }

Pos buf_clamp(const Buf *b, Pos p);
Pos buf_end_pos(const Buf *b);
/* Every change goes through here. Returns where the new text ends. */
Pos buf_replace(Buf *b, Pos a, Pos z, const char *text, int len);
void buf_begin(Buf *b);         /* changes until buf_end are undone together */
void buf_end(Buf *b);
void buf_seal(Buf *b);
void buf_join(Buf *b);          /* the next change belongs with the last one (typing) */
gboolean buf_undo(Buf *b, Pos *where);
gboolean buf_redo(Buf *b, Pos *where);
gboolean buf_can_undo(const Buf *b);
gboolean buf_can_redo(const Buf *b);
gboolean buf_modified(const Buf *b);
void buf_saved(Buf *b);
void buf_unsaved(Buf *b);       /* never the same as the file (recovered text) */
void buf_listen(Buf *b, BufChanged f, gpointer data);
void buf_unlisten(Buf *b, BufChanged f, gpointer data);

/* Where p is after the text from a to old_end became a to new_end. */
Pos pos_shift(Pos p, Pos a, Pos old_end, Pos new_end, gboolean stay);

/* The next match, on one line, at or after `from` (or the last before it). */
typedef struct {
	char *text;
	gboolean regex, match_case, word;
	GRegex *re;             /* for regex, and for anything not plain ASCII without case */
	int len;
	gboolean bad;           /* the regular expression makes no sense */
	char *why;
} Find;
Find *find_new(const char *text, gboolean regex, gboolean match_case, gboolean word);
void find_free(Find *f);
/* A match in s from byte `from`: TRUE, and where. */
gboolean find_in(const Find *f, const char *s, int len, int from, int *a, int *z);
gboolean buf_find(Buf *b, const Find *f, Pos from, gboolean back, Pos *a, Pos *z);
/* The replacement for the match at a..z of the line ("\1" and so on with regex). */
char *find_expand(const Find *f, const char *s, int len, int a, const char *with);
int buf_replace_all(Buf *b, const Find *f, const char *with, Pos a, Pos z);

/* How the file indents: a tab (0) or that many spaces; dflt if it doesn't say. */
int buf_indent(const Buf *b, int dflt);
