/* SPDX-License-Identifier: GPL-2.0-or-later */
/* page.h: the guide's pages, read from their files, without a window (GLib only, so they can be tested alone).
 *
 * A page is Markdown, as much of it as the guide needs:
 *   # Title                          the first line
 *   ## Heading   ### Smaller one     "## Heading {#name}" gives it a name for links, whatever its words
 *   words, **bold**, *italic*, `code`, {Command-Shift-G} (drawn as keys)
 *   - item   1. item                 two spaces in for a list in a list; a line further in carries on the item
 *   | To do this | Press |           a table: its second line |---|---|
 *   > words                          a note
 *   ![what it shows](name.png)       a small picture, from the pages' own folder
 *   [words](page)  [words](page#heading)  [words](settings:wifi)  [words](https://...)
 *   <!-- a line for the page's writers -->
 * A translation, LANGUAGE/PAGE.md, begins with the English page it was made from: <!-- from 1a2b3c4d -->, the first
 * 8 digits of its SHA-256 (make check lists those whose English has changed since). Keys keep their English names in
 * every language: the window shows them as that language's keyboards have them.
 * Anything else is shown as it's written. A backslash before a sign shows the sign.
 *
 * The files are treated as if anyone could have written them: only ordinary files of a sensible size and proper
 * UTF-8, links only of the four kinds above, and nothing in a page is ever run. */
#ifndef GUIDE_PAGE_H
#define GUIDE_PAGE_H
#include <glib.h>

enum { BOLD = 1, ITALIC = 2, CODE = 4, KEYS = 8 };

typedef struct {
	char *text;             /* (KEYS: "Command-Shift-G") */
	char *link;             /* or NULL: "page", "page#heading", "#heading", "settings:pane", "https://..." */
	int style;
} Span;

typedef enum { B_HEAD, B_WORDS, B_ITEM, B_NUMBER, B_ROW, B_NOTE, B_PICTURE } BlockKind;

typedef struct {
	BlockKind kind;
	int level;              /* a heading's 1-3; how far in an item is, 0-2 */
	int number;             /* a numbered item's; a table's: which on the page (from 0) */
	gboolean first;         /* a table's headings */
	char *name;             /* a heading's name for links; a picture's file */
	GPtrArray *cells;       /* of GPtrArray of Span: a row's cells, one for the rest */
} Block;

typedef struct {
	char *title;
	GPtrArray *blocks;
} Page;

typedef struct {
	char *id, *title, *section, *words;
	char **apps;            /* the programs whose Help opens it: "g4-files", "g4-text#text" */
	Page *page;             /* once it's been read */
	GPtrArray *plain, *folded;   /* each block's words, and those as search compares them (once searched) */
	char *f_title, *f_words;
} Topic;

typedef struct {
	char *dir;
	GPtrArray *topics;
} Book;

typedef struct {
	int topic, block, score;
	char *heading;          /* the one it's under (NULL: the page's top) */
	char *words;            /* a line of the page with what was looked for */
} Found;

gboolean id_ok(const char *id);                /* a-z, 0-9 and "-" */
gboolean link_ok(const char *link);
Page *page_parse(const char *text, gsize n, GError **error);
void page_free(Page *p);
int page_heading(const Page *p, const char *name);      /* the block, or -1 */
char *block_plain(const Block *b);
char *file_read(const char *path, gsize most, gsize *n, GError **error);

Book *book_open(const char *dir, GError **error);
void book_free(Book *b);
int book_find(const Book *b, const char *id);
char *book_for_app(const Book *b, const char *app);     /* "page" or "page#heading", or NULL */
Page *book_page(Book *b, int i, GError **error);        /* (kept: not to be freed) */
char *book_file(const Book *b, const char *name);       /* in the person's language if there is one */
GPtrArray *book_search(Book *b, const char *words);     /* of Found, the best first */

/* As search compares: small letters, no accents, straight quotes. One character for each, so places are the same. */
gunichar fold_char(gunichar c);
char *fold(const char *s);
char **fold_words(const char *s);
#endif
