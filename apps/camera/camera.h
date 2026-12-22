/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Camera: G4 Linux's own: a live picture from a webcam, photos with a countdown, short
 * videos, a mirror and a few cheap effects. Photos go where Photos keeps what it imports
 * (~/Pictures/Photos/YEAR/MONTH), so they're in its library.
 *
 *   convert.c   a camera's bytes (JPEG, YUV, Bayer) to pixels, and back to JPEG
 *   effects.c   the effects, the mirror and the scaling to the window
 *   source.c    the cameras there are; Video4Linux ones, and the test picture
 *   iidc.c      FireWire cameras (IIDC), through the kernel's /dev/fw*
 *   engine.c    the thread that reads the camera and hands pictures to the window
 *   record.c    a video's file, through GStreamer
 *   save.c      where photos and videos go, and a photo's date and size (EXIF)
 *   window.c    the window
 *
 * A pixel is 0x00RRGGBB in the processor's own byte order, as cairo's RGB24 is. */
#pragma once

#include <gtk/gtk.h>

#define CAM_APP_ID "org.g4linux.Camera"
#define MAX_SIDE 4096           /* a picture's largest side */

/* ---- convert.c ---- */

typedef enum {
	PIX_NONE, PIX_JPEG, PIX_YUYV, PIX_YVYU, PIX_UYVY, PIX_YUV420, PIX_YVU420, PIX_NV12, PIX_YUV411, PIX_GREY,
	PIX_RGB24, PIX_BGR24, PIX_BGGR, PIX_GBRG, PIX_GRBG, PIX_RGGB,
} Pix;

typedef struct {
	int w, h;
	guint32 *px;
	gsize room;             /* pixels px has room for */
} Pic;

gboolean pic_size(Pic *p, int w, int h);
void pic_copy(Pic *to, const Pic *from);
void pic_free(Pic *p);
gsize pix_bytes(Pix f, int stride, int w, int h);       /* a picture's length; 0 for JPEG */
int pix_stride(Pix f, int w);                           /* a row's, when the camera doesn't say */
/* FALSE: too short, or not a picture. Never reads past len. JPEG sets its own size. */
gboolean pix_to_pic(Pix f, const guint8 *data, gsize len, int w, int h, int stride, Pic *out);
/* A JPEG, malloc'd by the JPEG library (free it with free); NULL if there's no memory. */
guint8 *pic_to_jpeg(const Pic *p, int quality, gsize *len);
/* Webcams leave out a JPEG's Huffman tables, the standard's: put in, so any program reads it. */
GBytes *jpeg_with_tables(const guint8 *data, gsize len);

/* ---- effects.c ---- */

typedef enum { FX_NONE, FX_MONO, FX_SEPIA, FX_NOIR, FX_WARM, FX_VIVID, FX_POSTER, FX_TWIN, FX_BLOCKS, FX_COUNT } Fx;
const char *fx_name(Fx f);
void fx_apply(Pic *p, Fx f);
void pic_mirror(Pic *p);
/* The whole of p, smoothly, into a w by h part of out at x, y. */
void pic_scale(const Pic *p, Pic *out, int x, int y, int w, int h);

/* ---- source.c and iidc.c ---- */

typedef struct {
	char *id;               /* "v4l2:/dev/video0", "iidc:/dev/fw1", "pattern:..." */
	char *name;
} Cam;

typedef struct {
	Pix pix;
	int w, h, stride;
	double fps;             /* 0: it doesn't say */
} Shape;

typedef struct Source Source;
struct Source {
	Shape shape;
	int fd;                 /* readable when a picture's there */
	/* The newest picture there is, older ones given back: 1, 0 none yet, -1 it has gone (errno). */
	int (*frame)(Source *s, const guint8 **data, gsize *len);
	void (*done)(Source *s);        /* finished with that one */
	void (*close)(Source *s);
};

GPtrArray *cams_list(const Cam *in_use);        /* Cam* */
gboolean cams_there(void);                      /* whether there may be one: none is opened to find out */
Cam *cam_new(const char *id, const char *name);
void cam_free(Cam *c);
/* stop: readable when it needn't go on trying (or -1). BUSY: another program has it. */
Source *source_open(const char *id, int w, int h, int stop, GError **error);
const char *cam_silent(void);           /* what's said of a camera that doesn't answer */
/* Which of what a camera offers to try first: higher is better (tested on its own). */
double shape_score(const Shape *s, int w, int h);

void iidc_list(GPtrArray *cams);
Source *iidc_open(const char *path, int w, int h, GError **error);

/* ---- record.c ---- */

typedef struct Recorder Recorder;
/* error NULL: it's written. Called in the main loop, after recorder_stop or if it fails. */
typedef void (*RecorderDone)(const char *error, gpointer data);
Recorder *recorder_new(const char *path, int w, int h, double fps, const char *sound, RecorderDone done, gpointer data,
		       GError **error);
gboolean recorder_play(Recorder *r, GError **error);    /* begins it: in the main loop (recorder_new: any thread) */
void recorder_frame(Recorder *r, GBytes *jpeg);         /* any thread */
gboolean recorder_has_sound(Recorder *r);
void recorder_stop(Recorder *r);
void recorder_free(Recorder *r);

/* ---- engine.c ---- */

typedef struct {
	void (*picture)(cairo_surface_t *s, gpointer data);     /* the newest, as big as was asked */
	void (*photo)(Pic *p, gpointer data);                   /* asked for by engine_photo; it's the caller's */
	void (*stopped)(const char *why, gpointer data);        /* the camera can't be used, or went */
	void (*started)(const Shape *s, gpointer data);
	gpointer data;
} EngineCalls;

void engine_start(const char *id, const EngineCalls *calls);
void engine_stop(void);                         /* the camera is let go before this returns (unless it's stuck) */
gboolean engine_running(void);
void engine_view(int w, int h);                 /* the window's picture, in pixels */
void engine_look(Fx fx, gboolean mirror, gboolean grid);
void engine_photo(void);
void engine_record(Recorder *r);                /* NULL: no more */
void engine_figures(int *shown, int *read, double *ms);  /* pictures since the start; a picture's average time */
void grid_tile(int i, int w, int h, GdkRectangle *r);

/* ---- save.c ---- */

char *save_path(gboolean video, gint64 when, GError **error);   /* a free name, its folder made */
/* A video is written beside its place, then checked, put on the disk for good, and given its name. */
char *video_begin(const char *path, GError **error);            /* the file to write */
gboolean video_whole(const char *file);                         /* can be played: its index is there */
gboolean video_finish(char *file, const char *path, GError **error);    /* (frees file; may wait for the disk) */
int video_rescue(void);         /* videos a crash or a flat battery cut short: named, and kept. How many */
goffset video_room(void);       /* bytes free where videos go */
gboolean save_photo(const char *path, const Pic *p, gint64 when, GError **error);
guint8 *exif_make(int w, int h, gint64 when, gsize *len);

/* ---- window.c ---- */

int cam_run(int argc, char **argv);
