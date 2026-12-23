/* SPDX-License-Identifier: GPL-2.0-or-later */
/* json.c: a result is read by g4-bench and by the window. */
#ifndef JSON_H
#define JSON_H
#include <stddef.h>
#include <stdio.h>

enum jtype { JNULL, JBOOL, JNUM, JSTR, JARR, JOBJ };
struct json { enum jtype type; double num; char *str; char *key; struct json *child, *next; };
struct json *json_read(const char *text, size_t n, char *why, size_t whyn);	/* NULL, and why */
struct json *json_file(const char *path, char *why, size_t whyn);
void json_free(struct json *);
const struct json *json_get(const struct json *, const char *key);	/* NULL where there's none */
const char *json_str(const struct json *, const char *key, const char *or);
double json_num(const struct json *, const char *key, double or);
int json_len(const struct json *);
void json_puts(FILE *, const char *s);		/* with its quotes */
void json_putn(FILE *, double v);		/* null for what isn't a number */
/* The processor's clock, from a result's "mac", in MHz: its top speed, and the fastest that was measured. 0 where it isn't known. */
double mac_clock(const struct json *mac);
double mac_clock_measured(const struct json *mac);
const char *clock_unit(double mhz, double *value, int *digits);	/* as it's written, and as About This Mac has it: 998.4 is "1 GHz" */
#endif
