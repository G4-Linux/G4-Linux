/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Disk Utility (g4-diskutil): G4 Linux's disk tool. */
#pragma once
#include <gtk/gtk.h>
#include <udisks/udisks.h>

#ifndef HELPER
#define HELPER "/usr/libexec/g4-diskutil-helper"
#endif

/* ---- The disks (model.c) ---- */

typedef enum { MEDIA_INTERNAL, MEDIA_EXTERNAL, MEDIA_STICK, MEDIA_CARD, MEDIA_OPTICAL, MEDIA_IMAGE } Media;
typedef enum { SEC_INTERNAL, SEC_EXTERNAL, SEC_DISC, SEC_IMAGES, N_SECTIONS } Section;
typedef enum { SMART_NONE, SMART_UNSUPPORTED, SMART_UNREAD, SMART_OK, SMART_FAILING } Smart;

typedef struct Item Item;
struct Item {
	gboolean is_disk;
	Media media;
	Section section;
	char *path;            /* udisks object path of the block ("" for a test drive) */
	char *drive_path;      /* udisks object path of the drive, or NULL */
	char *device;          /* /dev/sdb1 (a test drive: its file) */
	char *name;            /* as the sidebar shows it */
	char *ident;           /* which disk that device was when it was listed (ident.h) */
	char *fstype, *fsversion, *label, *uuid, *usage;
	char *mount;           /* the first place it is mounted, or NULL */
	char *table;           /* a disk's partition map: "dos", "gpt", "mac", or NULL */
	char *ptype, *pname;   /* a partition's type and name */
	int pnumber;
	char *connection;      /* "USB", "ATA", "FireWire", "SD card", "Disk image" */
	char *vendor, *model, *serial, *revision;
	char *backing;         /* a disk image's file */
	guint64 size, offset, used, avail;
	gboolean have_usage;
	gboolean removable, ejectable, can_poweroff, optical, read_only, has_media, rotational, loop;
	gboolean whole_fs;     /* a volume that is its disk (no partition map), or a disc's */
	gboolean hidden;       /* a partition map's own entry, free space: not in the sidebar */
	gboolean system;       /* on the disk G4 Linux runs from (or the live disc or stick) */
	gboolean root;         /* mounted at / */
	gboolean bootstrap;    /* G4 Linux's bootstrap partition (Open Firmware starts GRUB from it) */
	char *locked;          /* why Disk Utility won't erase, partition or write it; NULL if it will */
	Smart smart;
	gint64 smart_temp_mk;  /* thousandths of a kelvin, or 0 */
	guint64 smart_hours;
	/* A disc drive's disc, from the helper (burn.c) */
	char *disc;            /* "CD-R", "DVD+RW" */
	gboolean test;         /* a test build's stand-in */
	Item *parent;
	GPtrArray *kids;       /* a disk's volumes (Item*) */
};

typedef void (*ModelChanged)(gpointer data);
void model_init(ModelChanged changed, gpointer data);
void model_refresh(void);
GPtrArray *model_disks(void);           /* Item*, in sidebar order */
Item *model_find(const char *device);
gboolean item_known(const Item *it);      /* it and its volumes are what is there now, not an older record */
gboolean item_stuck(const Item *it);      /* not known for so long that waiting won't help */
void item_look_again(const Item *it);
gboolean task_known(const Item *it);      /* the same; if not, says so to the person */
/* Whether device is still the disk or volume it was when ident was noted: asked just
 * before every change. resized: Disk Utility has just resized it. */
gboolean same_device(const char *device, const char *ident, gboolean resized);
gboolean same_disk(const char *device, const char *ident);     /* device, a volume perhaps new, is on that disk */
#define OTHER_DISK "This isn't the disk that was chosen any more: was it unplugged, and another put in? Nothing was changed."
#define OTHER_DISK_NOW "This isn't the disk that was chosen any more: was it unplugged, and another put in? Disk Utility stopped."
#ifdef TEST_HOOKS
void test_trace(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
void model_test_rebuild(void);
void test_reach(const char *step);      /* G4_DISKUTIL_TEST_STOP=STEP: wait there for the script */
#else
#define test_trace(...) ((void)0)
#define test_reach(step) ((void)0)
#endif
UDisksClient *model_client(void);
UDisksObject *item_object(const Item *it);
UDisksBlock *item_block(const Item *it);
UDisksFilesystem *item_fs(const Item *it);
UDisksDrive *item_drive(const Item *it);
UDisksPartition *item_partition(const Item *it);
UDisksPartitionTable *item_table(const Item *it);
UDisksLoop *item_loop(const Item *it);
const Item *item_disk(const Item *it);  /* the disk a volume is on (or the disk itself) */
gboolean item_mountable(const Item *it);
char *item_key(const Item *it);         /* the device, or "DEVICE#fs" for a disk's own file system */
char *item_title(const Item *it);      /* "“UNTITLED”" */
const char *fs_name(const char *fstype, const char *version);
const char *table_name(const char *table);
char *fmt_size(guint64 bytes);
void set_proxy_timeout(gpointer proxy);
const char *os_name(void);              /* "G4 Linux 27 Tasman" */
gboolean have_tool(const char *name);
#ifdef TEST_HOOKS
void model_test_disc(const char *media);
#endif

/* ---- Pictures (draw.c) ---- */

typedef enum {
	GLYPH_FIRST_AID, GLYPH_PARTITION, GLYPH_ERASE, GLYPH_RESTORE, GLYPH_BURN, GLYPH_MOUNT, GLYPH_UNMOUNT,
	GLYPH_EJECT, GLYPH_INFO, GLYPH_NEW_IMAGE, GLYPH_OPEN_IMAGE, GLYPH_SIDEBAR, GLYPH_LOCK,
} Glyph;
void set_rgb(cairo_t *cr, guint32 c, double a);
/* A colour of the theme's (g4_text, g4_content...: Light or Dark), or the fallback without one */
guint32 theme_rgb(const char *name, guint32 fallback);
void window_theme_changed(void);
void rounded(cairo_t *cr, double x, double y, double w, double h, double r);
void draw_glyph(cairo_t *cr, Glyph g, double x, double y, double s, guint32 colour);
GtkWidget *glyph_new(Glyph g, int size);
void glyph_set(GtkWidget *w, Glyph g);
void draw_disk_icon(cairo_t *cr, const Item *it, double x, double y, double s);  /* in colour */
void draw_disk_outline(cairo_t *cr, const Item *it, double x, double y, double s, guint32 colour);
GdkPixbuf *sidebar_icon(const Item *it, int size);
void draw_app_icon(cairo_t *cr, double s);
guint32 fs_colour(const Item *v);
double text_scale(void);                /* 1, or more when Settings has a larger text size */
void text_scale_set(void);              /* (again, when that or the screen has changed) */
double text_at(GtkWidget *w, cairo_t *cr, const char *s, double x, double y, int px, int weight, guint32 c, double align, double maxw);

/* ---- The window (window.c) ---- */

void window_new(int width, int height);
GtkWindow *main_window(void);
void window_select(const char *device);
const Item *window_selected(void);
void window_busy(gboolean busy);         /* a task is running: no other may start */
gboolean window_is_busy(void);
void show_error(const char *primary, const char *secondary);
void window_open_sheet(const char *name); /* for tests and screenshots */
void window_erase_for_backups(const char *device, const char *ident);   /* Backups asks: the Erase sheet for that very disk, or none */

/* ---- Sheets (sheet.c): Mac-style sheets that drop from under the toolbar ---- */

typedef struct Sheet Sheet;
typedef void (*SheetFn)(Sheet *s, gpointer data);
GtkWidget *sheet_host(GtkWidget *content);     /* wraps the window's content */
Sheet *sheet_new(const Item *it, const char *title, const char *text);
Sheet *sheet_new_glyph(Glyph g, const char *title, const char *text);
GtkWidget *sheet_body(Sheet *s);               /* a box to add fields to */
GtkWidget *sheet_form(Sheet *s);               /* a grid of "Name:" and field rows */
int sheet_form_row(Sheet *s, const char *caption, GtkWidget *field);
GtkWidget *sheet_note(Sheet *s, const char *text);
/* What a sheet's button does: Escape presses BTN_CANCEL. The keyboard starts on BTN_GO, but
 * on BTN_CANCEL in a sheet with a BTN_DESTROYS, so Return alone never erases anything. */
typedef enum { BTN_GO, BTN_CANCEL, BTN_DESTROYS } ButtonKind;
GtkWidget *sheet_button(Sheet *s, const char *label, ButtonKind kind, SheetFn fn, gpointer data);
void sheet_escape(Sheet *s, GtkWidget *b);      /* Escape presses b instead (until it goes); NULL: nothing */
void sheet_show(Sheet *s);
void sheet_close(Sheet *s);
gboolean sheet_open(void);
/* The progress view: a bar, what's happening, and the log under Show Details. */
void sheet_progress(Sheet *s, const char *title);
void sheet_set_progress(Sheet *s, double fraction, const char *text);   /* fraction < 0: busy */
void sheet_log(Sheet *s, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
void sheet_done(Sheet *s, gboolean ok, const char *title, const char *text);
void sheet_on_stop(Sheet *s, SheetFn fn, gpointer data);
void sheet_show_details(Sheet *s, gboolean show);
GtkWidget *sheet_extra(Sheet *s);               /* room below the log for a note */

/* ---- Running the helper and udisks (run.c) ---- */

typedef struct Job Job;
/* args end with the disk's ident, "id=...", for everything but disc-info: the helper
 * changes that disk, or none.
 * kind 'P' (progress: fraction 0..1, or -1 for busy), 'L' (a line for the log), 'I' (a fact) */
typedef void (*JobLine)(char kind, const char *text, double fraction, gpointer data);
typedef void (*JobDone)(gboolean ok, const char *error, gpointer data); /* error NULL and !ok: cancelled */
Job *helper_run(const char *const *args, const char *input, JobLine line, JobDone done, gpointer data);
void job_cancel(Job *j);
/* While a removable disk is held no other can have its name. For one task: from before its
 * first change until release_disk(). ready may be called at once. */
void hold_disk(const Item *it, const char *ident, JobDone ready, gpointer data);
void release_disk(void);
/* Unmount every mounted volume of an item (a disk: all of them), then call done. */
void unmount_all(const Item *it, JobDone done, gpointer data);
void mount_volume(const char *device, JobDone done, gpointer data);
void mount_volume_path(const char *object_path, JobDone done, gpointer data);
void eject_item(const Item *it, JobDone done, gpointer data);
char *udisks_error(GError *e);      /* an error, for people */
GVariant *no_options(void);

/* ---- The tasks ---- */

char *volume_name_for(const char *format, const char *name);  /* as fat32, exfat, hfsplus or ext4 allow (erase.c) */
gboolean helper_can_write(const Item *disk);                    /* removable: the helper will write it (erase.c) */

void erase_start(const Item *it);
void erase_for_backups(const Item *it);    /* the same sheet, with Linux (ext4) chosen: Backups asks for it */
void partition_start(const Item *it);
void first_aid_start(const Item *it);
void burn_start(const Item *drive);
void restore_start(const Item *disk);
void new_image_start(const Item *it, gboolean folder);
void open_image_start(void);
char *choose_file(const char *title, GtkFileChooserAction action, const char *suggest);  /* image.c */
void info_start(const Item *it);
gboolean first_aid_possible(const Item *it, const char **why);
gboolean partition_possible(const Item *it, const char **why);
gboolean erase_possible(const Item *it, const char **why);
gboolean restore_possible(const Item *it, const char **why);
Item *burn_drive(const Item *selected);   /* the drive Burn would use, or NULL */
