/* SPDX-License-Identifier: GPL-2.0-or-later */
/* file.h: reading and writing a file, its encoding and line endings kept (from Text's doc.c) */
#pragma once
#include <gio/gio.h>

typedef enum {
	ENC_AUTO = -1,          /* file_load: work it out */
	ENC_UTF8 = 0,
	ENC_WIN_LATIN1,         /* ISO-8859-1, with Windows' additions (Windows-1252) */
	ENC_MAC_ROMAN,          /* the classic Mac's */
	ENC_UTF16LE,
	ENC_UTF16BE,
	ENC_COUNT
} Enc;

typedef enum { EOL_LF, EOL_CRLF, EOL_CR, EOL_COUNT } Eol;

typedef struct {
	Enc enc;
	gboolean bom;           /* it began with a byte-order mark */
	Eol eol;
} Format;

/* An ordinary file's bytes (and a zero after them): not a pipe, a device or a folder, nor more than fits */
gboolean file_bytes(const char *path, char **bytes, gsize *len, GError **error);
/* The file's text, in UTF-8 with \n line ends, or NULL and an error. ends: when its lines don't all
 * end the same way, how each does (0: as fmt->eol, else 1 + its Eol), otherwise NULL. */
char *file_load(const char *path, Enc force, gsize *len, Format *fmt, GByteArray **ends, GError **error);
/* Write the text to the file in the format, each line with its own end if there are ends. A character the encoding has no room for is
 * G_CONVERT_ERROR_ILLEGAL_SEQUENCE. */
gboolean file_save(const char *path, const char *text, gsize len, const Format *fmt, const GByteArray *ends, GError **error);
const char *enc_name(Enc e);
const char *enc_short(Enc e);
const char *eol_name(Eol e);
const char *eol_short(Eol e);
