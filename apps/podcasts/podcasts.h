/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Podcasts: G4 Linux's podcast player. Shared declarations for its parts:
 *
 *   main.c     the program: its settings, menus, keys, MPRIS
 *   window.c   the window: toolbar, sidebar, the pages, the sheets
 *   list.c     the episode list, and the notes beside it
 *   feed.c     reading feeds, OPML and chapters (no GTK: feed.h)
 *   notes.c    show notes made safe (no GTK: feed.h)
 *   store.c    what's kept: shows, episodes, Up Next (SQLite)
 *   net.c      asking for things: feeds, artwork, the directory, downloads, each in a thread
 *   art.c      artwork, decoded once at the sizes shown
 *   player.c   playing: where you stopped, the speed, chapters, the sleep timer
 */
#pragma once
#define _GNU_SOURCE
#include "feed.h"
#include "g4tr.h"
#include <gtk/gtk.h>
#include <string.h>

#define APP_NAME "Podcasts"
#define APP_ID "org.g4linux.Podcasts"
#ifndef USER_AGENT
#define USER_AGENT "G4LinuxPodcasts/1 (https://g4linux.com)"
#endif
/* The directory Find Shows searches. "" turns the search off, and the app shows no sign of it: shows are added by
 * their address or a list. (Tests: G4_PODCASTS_DIRECTORY, which may be empty too.) */
#define DIRECTORY ""

typedef struct {
	gint64 id;
	char *url, *title, *author, *about, *link, *art, *error;
	gint64 checked, next_check, added;
	int fresh;                       /* episodes not played that came since it was added */
	int episodes;
	int keep;                        /* newest episodes downloaded by themselves; 0: none */
	gboolean ended;                  /* its address says it has gone (410) */
} Show;

typedef enum { EP_NEW, EP_PARTLY, EP_PLAYED } EpState;

typedef struct {
	gint64 id, show;
	char *title, *show_title, *url, *type, *link, *file, *art;
	gint64 published, size;
	int duration;
	double pos;
	EpState state;
	gboolean queued;
} Episode;

/* ---- store.c ---- */
typedef struct Store Store;              /* a connection: the window has one, a thread its own */
Store *store_open(GError **err);
void store_close(Store *s);
extern Store *db;                        /* the window's */
const char *data_dir(void);              /* ~/.local/share/g4linux/podcasts */
const char *cache_dir(void);             /* ~/.cache/g4linux/podcasts */

GPtrArray *store_shows(Store *s);        /* Show*, by name */
Show *store_show(Store *s, gint64 id);
gint64 store_show_by_url(Store *s, const char *url);
gint64 store_show_add(Store *s, const char *url, const char *title);    /* the one there is, if there is one */
void store_show_remove(Store *s, gint64 id);                            /* its downloads too */
void store_show_no_art(Store *s, gint64 id);
void store_show_keep(Store *s, gint64 id, int keep);
void show_free(Show *s);

typedef enum { LIST_SHOW, LIST_LATEST, LIST_DOWNLOADED, LIST_QUEUE } ListKind;
GPtrArray *store_episodes(Store *s, ListKind kind, gint64 show, const char *search);
Episode *store_episode(Store *s, gint64 id);
void episode_free_(Episode *e);
char *store_notes(Store *s, gint64 id);
void store_chapters(Store *s, gint64 id, char **text, char **url);
void store_set_chapters(Store *s, gint64 id, const char *text);
void store_set_place(Store *s, gint64 id, double pos, int duration);
void store_set_played(Store *s, gint64 id, gboolean played);
void store_all_played(Store *s, gint64 show);

void store_queue_add(Store *s, gint64 id, gboolean first);
void store_queue_remove(Store *s, gint64 id);
void store_queue_order(Store *s, GArray *ids);
gint64 store_queue_first(Store *s);

/* Refreshing: what a feed said, written once all of it is here */
typedef struct {
	char *etag, *modified;
	int failures;
} FeedState;
typedef struct Merge Merge;
void store_feed_state(Store *s, gint64 show, FeedState *st);
Merge *store_merge_begin(Store *s, gint64 show);
void store_merge_episode(const FeedEpisode *e, gpointer merge);
gboolean store_merge_end(Merge *m, const FeedShow *f, const char *etag, const char *modified, gint64 max_age, int *fresh);
void store_feed_same(Store *s, gint64 show, gint64 max_age);            /* nothing new (304) */
void store_feed_failed(Store *s, gint64 show, const char *why, gint64 retry_after, gboolean gone);
void store_feed_moved(Store *s, gint64 show, const char *url);
GArray *store_due(Store *s, gint64 now);                                /* gint64: shows to ask about */
gint64 store_next_due(Store *s);                                        /* 0: none */

/* Downloads */
gint64 store_downloads_size(Store *s);
void store_downloaded(Store *s, gint64 id, const char *file, gint64 size);
void store_undownload(Store *s, gint64 id);                             /* the file too */
GArray *store_wanted(Store *s);                                         /* gint64: to download by themselves */
int store_clean(Store *s, gint64 limit, int days, gint64 room, gint64 but);   /* how many went */

/* ---- net.c ---- */
typedef enum { ADD_OK, ADD_HAVE, ADD_FAILED } AddResult;
typedef void (*AddFunc)(AddResult r, gint64 show, const char *why);
void net_start(void);
void net_stop(void);
void net_add_show(const char *address, AddFunc done);
void net_refresh(gint64 show, gboolean by_hand);         /* 0: every show that's due (by hand: every show) */
gboolean net_refreshing(int *left);
void net_schedule(void);                                 /* look again when the next show is due */
void net_art(gint64 show, const char *url);
typedef struct {
	char *title, *author, *about, *url, *logo;
} Found;
typedef void (*FoundFunc)(GPtrArray *found, const char *why, int serial);
gboolean net_can_search(void);
int net_search(const char *words, FoundFunc done);
typedef void (*BytesFunc)(GBytes *b, gpointer u);
void net_get(const char *url, gsize max, BytesFunc done, gpointer u);    /* (b NULL: it didn't come) */
void net_download(gint64 episode, gboolean by_hand);
void net_download_cancel(gint64 episode);
gboolean net_downloading(void);          /* anything, now or waiting */
double net_download_progress(gint64 episode);            /* -1: isn't downloading; 0..1 */
void net_wanted(void);                                   /* download what shows are set to */

/* ---- art.c ---- */
enum { ART_GRID = 150, ART_PAGE = 128, ART_PANEL = 40, ART_FOUND = 56 };
gboolean art_store(const char *key, const char *data, gsize len);        /* (any thread) each size made and kept */
cairo_surface_t *art_get(const char *key, int size);     /* not to be freed; NULL: none */
extern guint art_changes;                /* goes up when a show has other artwork */
void art_forget(const char *key);
void art_remove(const char *key);
cairo_surface_t *art_decode(const guchar *data, gsize len, int w, int h, gboolean square);   /* NULL: isn't a picture to show */
void art_placeholder(cairo_t *cr, GtkWidget *w, double x, double y, double size);
char *art_key(gint64 show);

/* ---- player.c ---- */
extern Episode *playing;                 /* what plays (or is paused), or NULL */
extern gboolean player_on, player_paused, player_waiting;    /* waiting: for the network */
void player_init(void);
void player_shutdown(void);
void player_play(gint64 episode, double from);           /* from -1: where it was left */
void player_toggle(void);
void player_stop(void);
void player_next(void);                  /* the first in Up Next */
void player_seek(double seconds);
void player_skip(double by);
gboolean player_position(double *pos, double *len);
void player_set_volume(double v);
double player_volume(void);
void player_set_rate(double r);
double player_rate(void);
GPtrArray *player_chapters(void);        /* Chapter*, or NULL */
int player_chapter(void);                /* the one now, or -1 */
void player_chapter_step(int by);
#define SLEEP_END (-1)                   /* when this episode ends */
void player_sleep(int minutes);          /* 0: never mind */
int player_sleep_left(void);             /* seconds; SLEEP_END; 0: not set */
void player_library_changed(void);

/* ---- rows.c: a list's view, its rows all of one height ---- */
typedef struct {
	int height;
	void (*paint)(cairo_t *cr, int i, int w, const GdkRGBA *ink, gboolean chosen);
	char *(*name)(int i);            /* its words, for a screen reader */
	void (*chosen)(void);
	void (*open)(int i);             /* Return, or two clicks */
	void (*menu)(int i, GdkEvent *e);
	void (*moved)(int from, int to); /* dragged, or Option and an arrow: the rows are put in order there */
	gboolean (*remove)(int i);       /* Delete */
	void (*drawn)(void);
} RowsOf;
GtkWidget *rows_new(const RowsOf *of);
GtkWidget *rows_area(void);              /* what has the keys */
void rows_set(int n, int chosen, double scroll, gboolean movable);       /* scroll -1: from the top */
int rows_at(void);                       /* the one chosen, or -1 */
void rows_choose(int i, gboolean middle);
void rows_changed(int i);                /* drawn anew; -1: all */
void rows_move(int from, int to);
double rows_scrolled(void);

/* ---- list.c ---- */
GtkWidget *list_new(void);               /* the list and the notes */
void list_set(ListKind kind, gint64 show, const char *search);
void list_reload(void);                  /* the same one again, its place kept */
void list_changed(gint64 episode);       /* one row */
gint64 list_selected(void);
void list_select(gint64 episode);
void list_focus(void);
void list_menu_for(gint64 episode, GdkEvent *e);
void list_place_header(GtkWidget *w);    /* above the episodes */
void list_theme_changed(void);
void do_play(gint64 id);
void do_download(gint64 id);
void do_queue(gint64 id, gboolean first);
void do_unqueue(gint64 id);
void do_played(gint64 id);
void do_remove_download(gint64 id);

/* ---- window.c ---- */
extern GtkWidget *app_window;
void window_new(GtkApplication *app);
void window_go(const char *page);        /* latest shows downloaded queue find */
void window_open_show(gint64 id);
void window_shows_changed(void);
void window_playing_changed(void);
void window_art_came(gint64 show);
void window_message(const char *text);   /* in the panel for a while */
void window_error(const char *primary, const char *secondary);
void window_tick(void);
void window_add(const char *address);    /* the Add a Show sheet */
void window_import(const char *file);
void window_export(void);
void window_preferences(void);
void window_find(void);
void window_back(void);
void window_unsubscribe(gint64 show);
gint64 window_show(void);                /* the one whose page this is, or 0 */
gint64 window_chosen(void);              /* the episode chosen in the list that's shown, or 0 */
gboolean window_seen(void);
char *when_text(gint64 t);
char *length_text(double secs);
char *size_text(gint64 bytes);           /* "1.3 MB" */
void add_class(GtkWidget *w, const char *c);

/* ---- main.c ---- */
extern GKeyFile *settings;
void save_settings(void);
int setting(const char *key, int otherwise);
void set_setting(const char *key, int v);
