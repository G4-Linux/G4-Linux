/* SPDX-License-Identifier: GPL-2.0-or-later */
/* feed.h: reading what podcasts publish: RSS and Atom feeds, OPML lists, chapters, show notes. No GTK and no
 * network here, so the tests can feed it anything (scripts/tests/podcasts/). All of it is from strangers: each
 * thing kept has a greatest length, and nothing outside the text itself is ever opened. */
#pragma once
#include <glib.h>

#define FEED_MAX_BYTES (24 * 1024 * 1024)       /* a feed, unpacked */
#define FEED_MAX_EPISODES 2000                  /* the newest of a show's kept */
#define FEED_MAX_TITLE 400                      /* bytes */
#define FEED_MAX_NOTES (64 * 1024)
#define FEED_MAX_URL 2048
#define FEED_MAX_CHAPTERS 400
#define OPML_MAX_BYTES (4 * 1024 * 1024)
#define OPML_MAX_SHOWS 2000

typedef struct {
	char *guid, *title, *notes, *link, *url, *type, *art, *chapters_url;
	char *chapters;                  /* "seconds\ttitle\n"..., from the feed itself */
	gint64 published;                /* 0: not said */
	gint64 size;
	int duration;                    /* seconds; 0: not said */
} FeedEpisode;

typedef struct {
	char *title, *author, *about, *link, *art;
	int ttl;                         /* minutes; 0: not said */
	int episodes;
	gboolean feed;                   /* it was a feed at all */
	gboolean cut;                    /* there was more than is kept */
} FeedShow;

typedef void (*FeedEpisodeFunc)(const FeedEpisode *e, gpointer u);
FeedEpisode *feed_episode_copy(const FeedEpisode *e);
void feed_episode_free(FeedEpisode *e);

/* Feed text in as it comes; each episode goes to the function as it's read. */
typedef struct FeedParser FeedParser;
FeedParser *feed_parser_new(FeedEpisodeFunc each, gpointer u);
gboolean feed_parser_push(FeedParser *p, const char *data, gsize len);  /* FALSE: enough, no more wanted */
FeedShow *feed_parser_end(FeedParser *p);                               /* frees it */
void feed_show_free(FeedShow *s);

/* The feed a web page names (<link rel="alternate" type="application/rss+xml">), or NULL */
char *feed_in_page(const char *html, gsize len, const char *base);

typedef struct {
	char *title, *url;
} OpmlShow;
GPtrArray *opml_read(const char *data, gsize len);                      /* OpmlShow*; NULL: not OPML */
char *opml_write(GPtrArray *shows, const char *title);                  /* OpmlShow* */
void opml_show_free(OpmlShow *s);

typedef struct {
	double at;
	char *title;
} Chapter;
GPtrArray *chapters_from_text(const char *text);                        /* as FeedEpisode.chapters */
char *chapters_from_json(const char *data, gsize len);                  /* podcast:chapters -> that text, or NULL */
void chapter_add(GString *to, double at, const char *title);

/* Show notes as plain words with marks: what a text view can show. No scripts, styles, frames or forms. */
typedef enum { MARK_BOLD, MARK_ITALIC, MARK_HEADING, MARK_QUOTE, MARK_CODE, MARK_LINK, MARK_TIME, MARK_PICTURE } MarkKind;
typedef struct {
	MarkKind kind;
	int start, end;                  /* bytes */
	char *href;                      /* a link's or picture's address (http, https, mailto) */
	int seconds;                     /* a time in the episode */
} Mark;
typedef struct {
	char *text;
	GArray *marks;                   /* Mark */
	int pictures;
} Notes;
Notes *notes_read(const char *html, const char *base);
void notes_free(Notes *n);

/* Words made safe for one line: tags and entities undone, no controls or direction overrides, cut to MAX bytes */
char *clean_line(const char *s, gsize max);
char *clean_url(const char *s, const char *base);                       /* http or https, whole; else NULL */
gint64 feed_date(const char *s);
int feed_duration(const char *s);
