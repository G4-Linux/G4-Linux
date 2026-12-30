/* SPDX-License-Identifier: GPL-2.0-or-later
 * What the cookie jar (soup-cookie-jar-db, the Browser's) keeps and sends back for a site, for Set-Cookie lines one after the other: at once, and
 * after the program was closed and opened again. FILE: the jar's, made new for each case. */
#include <libsoup/soup.h>
#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>

#define YEAR "; Max-Age=31536000"
#define SITE "; Secure; Domain=.the-site.test"
static const char *file;
static GUri *deep;
static int bad;

static SoupCookieJar *opened (void) { return soup_cookie_jar_db_new (file, FALSE); }

static void sends (SoupCookieJar *jar, const char *what, const char *when, const char *want)
{
	g_autofree char *c = soup_cookie_jar_get_cookies (jar, deep, TRUE);
	gboolean right = !g_strcmp0 (c ? c : "", want);
	bad += !right;
	printf ("   %s: %s, %s: %s\n", right ? "ok" : "BAD", what, when, c && *c ? c : "nothing");
}

/* WHAT, what's sent then, what's sent after a restart, the lines, NULL */
static void check (const char *what, const char *then, const char *later, ...)
{
	const char *line;
	va_list l;
	unlink (file);
	SoupCookieJar *jar = opened ();
	va_start (l, later);
	while ((line = va_arg (l, const char *)))
		soup_cookie_jar_set_cookie_with_first_party (jar, deep, deep, line);
	va_end (l);
	sends (jar, what, "at once", then);
	g_object_unref (jar);
	jar = opened ();
	sends (jar, what, "after a restart", later);
	g_object_unref (jar);
}

int main (G_GNUC_UNUSED int argc, char **argv)
{
	file = argv[1];
	deep = g_uri_parse ("https://www.the-site.test/in/deep", SOUP_HTTP_URI_FLAGS, NULL);
	/* the path */
	check ("two paths, one renewed", "p=deep; p=new", "p=deep; p=new", "p=old" YEAR SITE "; Path=/", "p=deep" YEAR SITE "; Path=/in", "p=new" YEAR SITE "; Path=/", NULL);
	check ("two paths, one deleted", "p=deep", "p=deep", "p=old" YEAR SITE "; Path=/", "p=deep" YEAR SITE "; Path=/in", "p=; Max-Age=0" SITE "; Path=/", NULL);
	check ("one path, renewed", "p=new", "p=new", "p=old" YEAR SITE "; Path=/", "p=new" YEAR SITE "; Path=/", NULL);
	check ("one path, deleted", "", "", "p=old" YEAR SITE "; Path=/", "p=; Max-Age=0" SITE "; Path=/", NULL);
	/* the Domain's case */
	check ("a Domain in capitals", "p=1", "p=1", "p=1" YEAR "; Secure; Path=/; Domain=.The-Site.TEST", NULL);
	check ("...without the dot", "p=1", "p=1", "p=1" YEAR "; Secure; Path=/; Domain=The-Site.test", NULL);
	check ("...renews the one in small letters", "p=2", "p=2", "p=1" YEAR SITE "; Path=/", "p=2" YEAR "; Secure; Path=/; Domain=.THE-SITE.TEST", NULL);
	check ("another site's Domain", "", "", "p=1" YEAR "; Secure; Path=/; Domain=.Other-Site.test", NULL);
	/* Max-Age before Expires */
	check ("Max-Age a year, then Expires in 1970", "p=1", "p=1", "p=1" YEAR "; Expires=Thu, 01 Jan 1970 00:00:00 GMT" SITE "; Path=/", NULL);
	check ("Expires in 1970, then Max-Age a year", "p=1", "p=1", "p=1; Expires=Thu, 01 Jan 1970 00:00:00 GMT" YEAR SITE "; Path=/", NULL);
	check ("Max-Age=0, then Expires in 9999", "", "", "p=1" YEAR SITE "; Path=/", "p=2; Max-Age=0; Expires=Fri, 31 Dec 9999 23:59:59 GMT" SITE "; Path=/", NULL);
	check ("a Max-Age that isn't a number, and Expires in 9999", "p=1", "p=1", "p=1; Max-Age=soon; Expires=Fri, 31 Dec 9999 23:59:59 GMT" SITE "; Path=/", NULL);
	check ("an empty Max-Age, and Expires in 9999", "p=1", "p=1", "p=1; Expires=Fri, 31 Dec 9999 23:59:59 GMT; Max-Age=" SITE "; Path=/", NULL);
	check ("Expires alone", "p=1", "p=1", "p=1; Expires=Fri, 31 Dec 9999 23:59:59 GMT" SITE "; Path=/", NULL);
	check ("for this session", "p=1", "", "p=1" SITE "; Path=/", NULL);
	unlink (file);
	printf ("%d bad\n", bad);
	return bad > 0;
}
