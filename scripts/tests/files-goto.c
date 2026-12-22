/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What Go to Folder makes of what people type, and what Tab fills in. From the repository, in an empty folder F:
 *   cc -std=gnu11 -Wall -Wextra -o F/T scripts/tests/files-goto.c $(pkg-config --cflags --libs gtk+-3.0 gio-unix-2.0 x11) && HOME=F F/T F */
#include "../../apps/files/goto.c"

GList *windows;
void win_go(Win *w, GFile *l, gboolean h, GFile *s) { (void)w; (void)l; (void)h; (void)s; }
Win *win_new(GFile *l, ViewMode m) { (void)l; (void)m; return NULL; }
gboolean file_is_virtual(GFile *f) { (void)f; return FALSE; }

static int bad;
static void is(const char *what, const char *got, const char *want)
{
	gboolean ok = !g_strcmp0(got, want);
	printf("%s %s: %s%s%s\n", ok ? "PASS" : "FAIL", what, got ? got : "nothing", ok ? "" : ", not ", ok ? "" : want ? want : "nothing");
	bad += !ok;
}

int main(int argc, char **argv)
{
	if (argc < 2)
		return 2;
	const char *t = argv[1];
#define AT(x) g_build_filename(t, "g", x, NULL)
	g_autofree char *docs = AT("Documents"), *down = AT("Downloads"), *ete = AT("Été"), *sp = AT("My Files"), *hid = AT(".config"),
		*file = AT("Notes.txt"), *top = g_build_filename(t, "g", NULL), *tail = AT("ends in a space ");
	g_mkdir_with_parents(docs, 0755);
	g_mkdir_with_parents(down, 0755);
	g_mkdir_with_parents(ete, 0755);
	g_mkdir_with_parents(sp, 0755);
	g_mkdir_with_parents(hid, 0755);
	g_mkdir_with_parents(tail, 0755);
	g_file_set_contents(file, "x", 1, NULL);
	g_autofree char *home = g_build_filename(g_get_home_dir(), "x", NULL), *url = g_filename_to_uri(sp, NULL, NULL);
	g_autofree char *a = goto_path("~/x", "/b"), *b = goto_path("/etc", "/b"), *c = goto_path("c/d", "/b"), *u = goto_path(url, "/b"),
		*o = goto_path("~other", "/b");
	is("~/x", a, home);
	is("a full path", b, "/etc");
	is("one from the folder shown", c, "/b/c/d");
	is("a file: address", u, sp);
	is("~other is a name", o, "/b/~other");
	g_autofree char *pasted = g_strdup_printf("  %s \n", docs), *p = there(pasted, "/"), *q = there(tail, "/"), *n = there("nothing here", top);
	is("spaces around a pasted path", p, docs);
	is("a space that is part of the name", q, tail);
	is("not there", n, NULL);
	g_autofree char *deep = g_build_filename(docs, "no", "nor this", NULL), *near = nearest(deep);
	is("the nearest folder", near, docs);
	GPtrArray *names = goto_names(top);
	g_autofree char *d1 = goto_common(names, "do"), *d2 = goto_common(names, "doc"), *d3 = goto_common(names, "Do"), *d4 = goto_common(names, "é"),
		*d5 = goto_common(names, ".c"), *d6 = goto_common(names, "zzz"), *d7 = goto_common(names, "my"), *d8 = goto_common(names, "n");
	is("Tab after “do”: two fit", d1, "Do");
	is("Tab after “doc”", d2, "Documents/");
	is("Tab after “Do”: nothing more", d3, NULL);
	is("Tab after “é”", d4, "Été/");
	is("Tab after “.c”", d5, ".config/");
	is("Tab after “zzz”", d6, NULL);
	is("Tab after “my”", d7, "My Files/");
	is("Tab after “n”: a file, no “/”", d8, "Notes.txt");
	is("a hidden name isn't offered", goto_fits(".config/", "") ? "offered" : NULL, NULL);
	const char *tilde = "~", *two = "~/Do", *bare = "Do";
	is("after “~”", last_part(tilde) == tilde + 1 ? "its end" : NULL, "its end");
	is("after “~/Do”", last_part(two), "Do");
	is("after “Do”", last_part(bare), "Do");
	g_autofree char *order = g_strdup_printf("%s %s %s", (char *)names->pdata[0], (char *)names->pdata[1], (char *)names->pdata[2]);
	is("in order, capitals or not", strstr(order, "Documents/ Downloads/") || !strcmp(order, ".config/ Documents/ Downloads/") ? "yes" : order, "yes");
	g_autofree char *link = AT("a link");
	is("a link to a folder", symlink(docs, link) ? "no link" : NULL, NULL);
	g_ptr_array_unref(names);
	names = goto_names(top);
	g_autofree char *d9 = goto_common(names, "a l");
	is("Tab after “a l”", d9, "a link/");
	g_ptr_array_unref(names);
	names = goto_names("/not/there");
	is("a folder that isn't there", names->len ? "names" : NULL, NULL);
	g_ptr_array_unref(names);
	printf("%d failed\n", bad);
	return bad != 0;
}
