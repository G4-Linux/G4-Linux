/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A preview of a progressive JPEG, without unpacking all of it. (The same file in Files and Photos.)
 *
 * A progressive JPEG holds the picture in several passes ("scans"), from coarse to fine. At an eighth of the size
 * each block of 8 x 8 pixels becomes one, and that takes only the block's first value, which comes in the first
 * scans: decoding stops there. Where the colours are stored at half the size both ways (4:2:0, most photos), libjpeg
 * makes 2 x 2 pixels of a colour block, with its other values: those are waited for as well.
 *
 * Encoders often send the last bit of the values later. That bit isn't waited for; two bits or more are.
 *
 * Only for progressive files (an ordinary one takes twice as long this way) whose eighth still fills the preview,
 * in grey or colour, not CMYK. For any other, for a file without its end (it gave no preview before either), and for
 * one that breaks before the values are there, the answer is NULL, and the picture is loaded as it always was.
 *
 * The small picture that cameras put into the Exif block would be quicker still. It must not be used, not even until the
 * real preview is there: some programs leave the old one inside, so a face that somebody blurred would be shown.
 */
#ifndef G4PREVIEW_H
#define G4PREVIEW_H

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include <jpeglib.h>

#define G4_PREVIEW_SCANS 100   /* (encoders make about ten; a file made to keep us busy can have thousands) */

struct g4_preview_err {
	struct jpeg_error_mgr pub;
	jmp_buf jump;
};

static void g4_preview_fail(j_common_ptr ci)
{
	longjmp(((struct g4_preview_err *)ci->err)->jump, 1);
}

/* Damage that libjpeg can go on after is a "message" below 0: it's counted, not said. */
static void g4_preview_message(j_common_ptr ci, int level)
{
	if (level < 0)
		ci->err->num_warnings++;
}

/* How the camera was held (1 to 8; 0 if it isn't said): tag 0x112 of the first directory in the Exif block, as
 * gdk-pixbuf reads it. Nothing is read beyond the block. */
static int g4_preview_orientation(j_decompress_ptr ci)
{
	int found = 0;
	for (jpeg_saved_marker_ptr m = ci->marker_list; m; m = m->next) {
		const guint8 *d = m->data;
		gsize n = m->data_length, at = 0;
		if (m->marker != JPEG_APP0 + 1 || n < 32 || memcmp(d, "Exif", 4))
			continue;
		while (at < 16 && memcmp(d + at, "II*\0", 4) && memcmp(d + at, "MM\0*", 4))
			at++;
		if (at == 16)
			continue;
		gboolean big = d[at] == 'M';
#define G4_EXIF16(p) (big ? (guint)(p)[0] << 8 | (p)[1] : (guint)(p)[1] << 8 | (p)[0])
#define G4_EXIF32(p) (big ? G4_EXIF16(p) << 16 | G4_EXIF16((p) + 2) : G4_EXIF16((p) + 2) << 16 | G4_EXIF16(p))
		gsize dir = G4_EXIF32(d + at + 4);
		if (dir > n || at + dir + 2 > n)
			continue;
		const guint8 *t = d + at + dir;
		guint tags = G4_EXIF16(t);
		if (tags * 12 > n - (at + dir + 2))
			continue;
		for (t += 2; tags--; t += 12) {
			if (G4_EXIF16(t) != 0x112 || G4_EXIF32(t + 4) != 1)
				continue;
			guint type = G4_EXIF16(t + 2), v = type == 3 ? G4_EXIF16(t + 8) : type == 9 ? G4_EXIF32(t + 8) : 9;
			if (type == 3 || type == 9)
				found = v <= 8 ? (int)v : 0;
		}
#undef G4_EXIF16
#undef G4_EXIF32
	}
	return found;
}

/* Does the file end as a JPEG does? One that was cut off doesn't. (Leaves the file at its beginning.) */
static gboolean g4_preview_whole(FILE *f)
{
	gboolean ok = !fseek(f, -2, SEEK_END) && getc(f) == 0xFF && getc(f) == JPEG_EOI;
	rewind(f);
	return ok;
}

/* Is enough of component c there for an eighth: its blocks' first values, and the others if they're used too? */
static gboolean g4_preview_enough(j_decompress_ptr ci, int c)
{
#if JPEG_LIB_VERSION >= 70
	int size = ci->comp_info[c].DCT_h_scaled_size;
#else
	int size = ci->comp_info[c].DCT_scaled_size;
#endif
	for (int k = 0; k < (size > 1 ? DCTSIZE2 : 1); k++)
		if (ci->coef_bits[c][k] < 0 || ci->coef_bits[c][k] > 1)   /* (-1: not yet there; else the bits missing) */
			return FALSE;
	return TRUE;
}

/* The picture at an eighth of its size, not turned upright, if that still fills w x h (as stored) when fitted.
 * *orientation: how it has to be turned (or NULL). */
static GdkPixbuf *g4_preview_progressive(const char *path, int w, int h, int *orientation)
{
	struct jpeg_decompress_struct ci;
	struct g4_preview_err err;
	GdkPixbuf *volatile pb = NULL;
	FILE *f = w > 0 && h > 0 ? fopen(path, "rb") : NULL;
	if (!f)
		return NULL;
	if (!g4_preview_whole(f)) {
		fclose(f);
		return NULL;
	}
	memset(&ci, 0, sizeof ci);
	ci.err = jpeg_std_error(&err.pub);
	err.pub.error_exit = g4_preview_fail;
	err.pub.emit_message = g4_preview_message;
	if (setjmp(err.jump))
		goto no;
	jpeg_create_decompress(&ci);
	jpeg_stdio_src(&ci, f);
	jpeg_save_markers(&ci, JPEG_APP0 + 1, 0xFFFF);
	jpeg_read_header(&ci, TRUE);
	if (!ci.progressive_mode || (ci.num_components != 1 && ci.num_components != 3) ||
	    (ci.image_width / 8 < (guint)w && ci.image_height / 8 < (guint)h) ||
	    (gint64)ci.image_width * ci.image_height > 80000000)
		goto no;
	if (orientation)
		*orientation = g4_preview_orientation(&ci);
	ci.buffered_image = TRUE;
	ci.scale_num = 1;
	ci.scale_denom = 8;
	ci.out_color_space = JCS_RGB;
	ci.do_fancy_upsampling = FALSE;
	ci.do_block_smoothing = FALSE;
	jpeg_start_decompress(&ci);
	for (gboolean enough = FALSE; !enough;) {
		int r = jpeg_consume_input(&ci);
		if (r == JPEG_REACHED_EOI || r == JPEG_SUSPENDED || err.pub.num_warnings || ci.input_scan_number > G4_PREVIEW_SCANS)
			goto no;
		enough = r == JPEG_SCAN_COMPLETED;
		for (int c = 0; enough && c < ci.num_components; c++)
			enough = g4_preview_enough(&ci, c);
	}
	jpeg_start_output(&ci, ci.input_scan_number);
	if (ci.output_components != 3)
		goto no;
	pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, (int)ci.output_width, (int)ci.output_height);
	if (!pb)
		goto no;
	guchar *pix = gdk_pixbuf_get_pixels(pb);
	int stride = gdk_pixbuf_get_rowstride(pb);
	while (ci.output_scanline < ci.output_height) {
		JSAMPROW row = pix + (gsize)ci.output_scanline * stride;
		if (jpeg_read_scanlines(&ci, &row, 1) != 1)
			goto no;
	}
	jpeg_destroy_decompress(&ci);
	fclose(f);
	return pb;
no:
	if (pb)
		g_object_unref(pb);
	jpeg_destroy_decompress(&ci);
	fclose(f);
	return NULL;
}

#endif
