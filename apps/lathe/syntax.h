/* SPDX-License-Identifier: GPL-2.0-or-later */
/* syntax.h: what each piece of a line is (a keyword, a string, a comment...), worked out a
 * line at a time from the state the line before left. A line's colours need only the
 * state it starts in, so only the lines on screen are ever coloured. No GTK here. */
#pragma once
#include "buf.h"

enum {
	S_TEXT, S_KEYWORD, S_TYPE, S_BUILTIN, S_STRING, S_ESCAPE, S_NUMBER, S_COMMENT, S_PREPROC, S_FUNCTION,
	S_VARIABLE, S_TAG, S_ATTR, S_HEADING, S_EMPH, S_STRONG, S_CODE, S_LINK, S_ADDED, S_REMOVED, S_HUNK, S_COUNT
};

typedef struct Lang Lang;
struct Lang {
	const char *id, *name;
	const char *globs;              /* "*.c;*.h;Makefile": the names of its files */
	const char *interpreters;       /* "sh;bash": its #! programs */
	const char *line_comment;       /* "//"; NULL: none */
	const char *block_open, *block_close;
	const char *keywords, *types, *builtins;        /* words, a space between */
	const char *lsp;                /* the name the Language Server Protocol has for it */
	int kind;                       /* the lexer: syntax.c */
	guint flags;
	GHashTable *words;              /* made when first used */
};

const Lang *lang_for(const char *path, const char *first_line, int len);
const Lang *lang_by_id(const char *id);
const Lang *lang_nth(int i);            /* NULL after the last */

/* Colour a line: a class for each byte in out (NULL: only the state is wanted). Returns
 * the state the next line starts in. */
guint16 lang_line(const Lang *l, guint16 state, const char *s, int len, guint8 *out);

#define LONG_LINE 20000         /* longer lines (squeezed JavaScript) stay plain */

/* Make line states right up to line `to`, looking at no more than `most` lines: TRUE when
 * they are. */
gboolean buf_states(Buf *b, int to, int most);
void buf_set_lang(Buf *b, const Lang *l);
