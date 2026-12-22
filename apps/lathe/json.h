/* SPDX-License-Identifier: GPL-2.0-or-later */
/* json.h: as much JSON as the Language Server Protocol needs. No GTK here. */
#pragma once
#include <glib.h>

typedef enum { J_NULL, J_BOOL, J_NUMBER, J_STRING, J_ARRAY, J_OBJECT } JType;
typedef struct Json Json;
struct Json {
	JType type;
	double num;             /* J_BOOL: 0 or 1 */
	char *str;
	char *key;              /* its name, in an object */
	GPtrArray *in;          /* of Json: an array's or an object's */
};

Json *json_parse(const char *s, gsize len);     /* NULL if it isn't JSON */
void json_free(Json *j);
/* All of these take NULL, and give NULL or the default for what isn't there. */
const Json *json_get(const Json *j, const char *key);
const char *json_str(const Json *j, const char *key);
int json_int(const Json *j, const char *key, int dflt);
int json_len(const Json *j);
const Json *json_at(const Json *j, int i);
void json_quote(GString *out, const char *s, gssize len);
