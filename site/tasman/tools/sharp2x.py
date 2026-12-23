#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The launch page's copies of the shell, Files, Photos, Music and the compositor, for a screen of twice the size. The pictures the first four make
once and keep (the Dock's and Launchpad's icons, names, stacks, a banner's icon, photographs, albums' covers) are made at a G4's own size, one point to a pixel, and
a 2x screen shows them enlarged, a little soft: here they're made at twice the size, from the same drawings. The compositor's All Windows sets
the desktops' names, the +, the outlines and the margins in the screen's own pixels: twice as many here. Nothing else is changed.

    sharp2x.py shell|files|photos|music|compositor FOLDER      (a scratch copy, before it's made; never the tree's)"""
import os
import sys

what, d = sys.argv[1:3]
done = os.path.join(d, ".sharp2x-" + what)
if os.path.exists(done):
    print("sharp2x: %s: done already" % what)
    sys.exit(0)
HELP = '''static cairo_surface_t *image_2x(cairo_format_t f, int w, int h)
{
	cairo_surface_t *s = cairo_image_surface_create(f, w * 2, h * 2);
	cairo_surface_set_device_scale(s, 2, 2);
	return s;
}
'''
NOTE = '''static GtkWidget *note_image_2x(GdkPixbuf *p)
{
	cairo_surface_t *s = p ? gdk_cairo_surface_create_from_pixbuf(p, 2, NULL) : NULL;
	GtkWidget *w = s ? gtk_image_new_from_surface(s) : gtk_image_new();
	if (s)
		cairo_surface_destroy(s);
	return w;
}

'''


def edit(name, *pairs):
    p = d + "/" + name
    t = open(p).read()
    for a, b in pairs:
        if t.count(a) != 1:
            sys.exit("sharp2x: %s: %r is there %d times: update sharp2x.py" % (name, a, t.count(a)))
        t = t.replace(a, b)
    open(p, "w").write(t)


I, R = "cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ", "cairo_image_surface_create(CAIRO_FORMAT_RGB24, "
if what == "shell":
    edit("launchpad.h", ("cairo_surface_t *img = " + I + "px, px);", "cairo_surface_t *img = image_2x(CAIRO_FORMAT_ARGB32, px, px);"),
         ("cairo_image_surface_create(CAIRO_FORMAT_A8, e->label_w, e->label_h);", "image_2x(CAIRO_FORMAT_A8, e->label_w, e->label_h);"))
    edit("g4-shell.c", ('#include "volume.h"\n', HELP + '#include "volume.h"\n'), ("t->img = " + I + "t->w, t->h);", "t->img = image_2x(CAIRO_FORMAT_ARGB32, t->w, t->h);"),
         ("cairo_surface_t *img = " + I + "px, px);", "cairo_surface_t *img = image_2x(CAIRO_FORMAT_ARGB32, px, px);"))
    # (a stack, drawn whole into one picture, and what's in it from icons of twice the size; without the compositor, the window is cut out from it, point by point)
    edit("stacks.h", ("cairo_surface_t *s = " + I + "sp.w, sp.h);", "cairo_surface_t *s = image_2x(CAIRO_FORMAT_ARGB32, sp.w, sp.h);"),
         ("int px = size <= 48 ? 48 : size <= 64 ? 64 : 128;", "int px = size <= 48 ? 96 : size <= 64 ? 128 : 256;"),
         ("guint32 *row = (guint32 *)(d + y * stride);", "guint32 *row = (guint32 *)(d + y * 2 * stride);"),
         ("while (x < sp.w && (row[x] >> 24) < 24)", "while (x < sp.w && (row[x * 2] >> 24) < 24)"),
         ("while (x < sp.w && (row[x] >> 24) >= 24)", "while (x < sp.w && (row[x * 2] >> 24) >= 24)"))
    # (a banner's icon, and those in the list of the day's)
    edit("notify.h", ("static GtkWidget *note_label(", NOTE + "static GtkWidget *note_label("),
         ("note_icon_pixbuf(n->icon, n->image, NOTE_ICON);\n\tGtkWidget *img = pic ? gtk_image_new_from_pixbuf(pic) : gtk_image_new();",
          "note_icon_pixbuf(n->icon, n->image, NOTE_ICON * 2);\n\tGtkWidget *img = note_image_2x(pic);"),
         ("note_icon_pixbuf(p->icon, p->image, 24);\n\t\tGtkWidget *img = pic ? gtk_image_new_from_pixbuf(pic) : gtk_image_new();",
          "note_icon_pixbuf(p->icon, p->image, 24 * 2);\n\t\tGtkWidget *img = note_image_2x(pic);"))
    # And the room it keeps for the menu bar and the Dock, which it says in points: g4-wm takes them as the screen's own pixels, and at twice the
    # size the panel at the right, or a zoomed window, began half way up the menu bar. (The site's shell2x.py does it too since 23 December,
    # 15:08: never twice.)
    if "s[k] *= 2;" not in open(os.path.join(sys.argv[2], "g4-shell.c"), encoding="utf-8").read():
        edit("g4-shell.c", ("\tWindow x = GDK_WINDOW_XID(gtk_widget_get_window(w));\n\tXChangeProperty(dpy, x, atom(\"_NET_WM_STRUT\")",
                            "\tfor (int i = 0; i < 12; i++)\n\t\ts[i] = i >= 4 && i % 2 && s[i] ? s[i] * 2 + 1 : s[i] * 2;\n"
                            "\tWindow x = GDK_WINDOW_XID(gtk_widget_get_window(w));\n\tXChangeProperty(dpy, x, atom(\"_NET_WM_STRUT\")"))
    # And, without the compositor, the shape the Dock is cut to: given to the X server itself (since 23 December), so in the screen's own pixels.
    # In points it's half the size, and in the wrong place: no Dock in the picture, and no stack, as the click goes past it.
    if "scale_factor(dock)" not in open(os.path.join(sys.argv[2], "g4-shell.c"), encoding="utf-8").read():
        edit("g4-shell.c", ("rs[i] = (XRectangle){q.x, q.y, q.width, q.height};", "rs[i] = (XRectangle){q.x * 2, q.y * 2, q.width * 2, q.height * 2};"))
elif what == "photos":
    edit("thumbs.c", ("MAX(j->w, j->h) > 90 : MAX(j->w, j->h) > 128;", "MAX(j->w, j->h) > 45 : MAX(j->w, j->h) > 64;"),
         ("tile_of(pb, j->w, j->h, j->mode);", "tile_of(pb, j->w * 2, j->h * 2, j->mode);"),
         ("int w = cairo_image_surface_get_width(j->img), h = cairo_image_surface_get_height(j->img);",
          "int w = cairo_image_surface_get_width(j->img) / 2, h = cairo_image_surface_get_height(j->img) / 2;\n\t\t\t\tcairo_surface_set_device_scale(j->img, 2, 2);"))
elif what == "music":
    edit("grid.c", ("static cairo_surface_t *surface_from_pixbuf(GdkPixbuf *p)\n", HELP + "\nstatic cairo_surface_t *surface_from_pixbuf(GdkPixbuf *p)\n"),
         ('g_strdup_printf("%d", size), *name', 'g_strdup_printf("%d", size * 2), *name'),
         ("(gdk_pixbuf_get_width(p) != size || gdk_pixbuf_get_height(p) != size)", "(gdk_pixbuf_get_width(p) != size * 2 || gdk_pixbuf_get_height(p) != size * 2)"),
         ("gdk_pixbuf_new_from_file_at_scale(cover, size, size, FALSE, NULL);", "gdk_pixbuf_new_from_file_at_scale(cover, size * 2, size * 2, FALSE, NULL);"),
         ("\treturn surface_from_pixbuf(p);\n", "\tcairo_surface_t *s2 = surface_from_pixbuf(p);\n\tcairo_surface_set_device_scale(s2, 2, 2);\n\treturn s2;\n"),
         ("p->s = " + R + "sz, sz);", "p->s = image_2x(CAIRO_FORMAT_RGB24, sz, sz);"),
         ("cairo_surface_t *s = " + R + "ART, WORDS_H);", "cairo_surface_t *s = image_2x(CAIRO_FORMAT_RGB24, ART, WORDS_H);"))
    # (Covers, drawn into one picture: that, and the covers it's drawn from, which the library keeps for it and the albums)
    edit("library.c", ("#define COVER_SIZE 256\n", "#define COVER_SIZE 512\n"))
    edit("covers.c", ("#define TEX 256\n", "#define TEX 512\n"),
         ("int W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w);", "int W = gtk_widget_get_allocated_width(w) * 2, H = gtk_widget_get_allocated_height(w) * 2;"),
         ("cairo_set_source_surface(wcr, frame, 0, 0);", "cairo_scale(wcr, .5, .5);\n\tcairo_set_source_surface(wcr, frame, 0, 0);"))
elif what == "files":
    edit("main.c", ("\tGdkPixbuf *pb = icon_pixbuf(icon, size);\n\t/* Centred", "\tint n1 = size;\n\tsize *= 2;\n\tGdkPixbuf *pb = icon_pixbuf(icon, size);\n\t/* Centred"),
         ("\tcairo_paint(cr);\n\tcairo_destroy(cr);\n\tif (icon)\n\t\tg_hash_table_insert(c->surf,", "\tcairo_paint(cr);\n\tcairo_destroy(cr);\n\t(void)n1;\n\tcairo_surface_set_device_scale(s, 2, 2);\n\tif (icon)\n\t\tg_hash_table_insert(c->surf,"))
    edit("thumbs.c", ("int size = j->big ? 256 : 128;", "int size = 256;"), ('j->big ? "large" : "normal"', '"large"'),
         ("int room = MAX(8, j->plain ? j->px : j->px - 6);", "int room = MAX(8, j->plain ? j->px : (j->px - 6) * 2);"),
         ("\tcairo_surface_t *s = " + I + "px, px);\n\tcairo_t *cr = cairo_create(s);\n\tint w = gdk_pixbuf_get_width(pb), h = gdk_pixbuf_get_height(pb);",
          "\tcairo_surface_t *s = " + I + "px * 2, px * 2);\n\tcairo_surface_set_device_scale(s, 2, 2);\n\tcairo_t *cr = cairo_create(s);\n\tint w = gdk_pixbuf_get_width(pb) / 2, h = gdk_pixbuf_get_height(pb) / 2;"),
         ("\tgdk_cairo_set_source_pixbuf(cr, pb, x, y);\n\tcairo_paint(cr);\n", "\tcairo_save(cr);\n\tcairo_translate(cr, x, y);\n\tcairo_scale(cr, .5, .5);\n\tgdk_cairo_set_source_pixbuf(cr, pb, 0, 0);\n\tcairo_paint(cr);\n\tcairo_restore(cr);\n"))
    # (Gallery's large picture, and the small ones under it)
    edit("gallery.c", ("\troom(g, &bw, &bh);\n\tint order[3]", "\troom(g, &bw, &bh);\n\tbw *= 2, bh *= 2;\n\tint order[3]"), ("#define STRIP_PX 50 ", "#define STRIP_PX 100 "),
         ("\t\tcairo_set_source_surface(cr, s, floor(x + (CELL_W - sw) / 2.0), floor(cy - sh / 2.0));\n\t\tcairo_paint_with_alpha(cr, e->hidden ? .5 : 1);\n",
          "\t\tcairo_save(cr);\n\t\tcairo_translate(cr, floor(x + (CELL_W - sw / 2.0) / 2.0), floor(cy - sh / 4.0));\n\t\tif (mine)\n\t\t\tcairo_scale(cr, .5, .5);\n"
          "\t\tcairo_set_source_surface(cr, s, 0, 0);\n\t\tcairo_paint_with_alpha(cr, e->hidden ? .5 : 1);\n\t\tcairo_restore(cr);\n"))
elif what == "compositor":
    p = d + "/g4-compositor.c"
    t = open(p).read()
    for a, b, *n in (
            ("? 24 - w->tw : sw - 24;", "? 48 - w->tw : sw - 48;"),
            ("? 24 - w->th : sh - 24;", "? 48 - w->th : sh - 48;"),
            ("float ax = 40, ay = sp.on ? sp.bar + 30 : 24 + 36, aw = sw - 80, ah = sh - ay - 104;", "float ax = 80, ay = sp.on ? sp.bar + 60 : 48 + 72, aw = sw - 160, ah = sh - ay - 208;"),
            ("room = sw - 2 * 96.0f;", "room = sw - 2 * 192.0f;"),
            ("sp.y = roundf((sp.bar - sp.h - 17) / 2);", "sp.y = roundf((sp.bar - sp.h - 34) / 2);"),
            ("if (*w > 400) *w = 400;", "if (*w > 800) *w = 800;"),
            ("text_texture(sp.name[k], 12, ink, ink, ink,", "text_texture(sp.name[k], 24, ink, ink, ink,"),
            ("ly = y + sp.h + 3;", "ly = y + sp.h + 6;"),
            ("sp_rect(0, off + sp.bar - 1, sw, 1);", "sp_rect(0, off + sp.bar - 2, sw, 2);"),
            ("float cx = sw - 40, cy = roundf(sp.y + sp.h / 2) + off;", "float cx = sw - 80, cy = roundf(sp.y + sp.h / 2) + off;", 2),
            ("sp_rect(cx - 12, cy - 0.75f, 24, 1.5f);", "sp_rect(cx - 24, cy - 1.5f, 48, 3);", 2),
            ("sp_rect(cx - 0.75f, cy - 12, 1.5f, 24);", "sp_rect(cx - 1.5f, cy - 24, 3, 48);", 2),
            ("fill_rounded(cx - 20, cy - 20, 40, 40, 8);", "fill_rounded(cx - 40, cy - 40, 80, 80, 16);"),
            ("sp_frame(x, y, sp.w, sp.h, 3);", "sp_frame(x, y, sp.w, sp.h, 6);"),
            ("sp_frame(x, y, sp.w, sp.h, 2);", "sp_frame(x, y, sp.w, sp.h, 4);"),
            ("float lit = (float)p, r = 10 * sc + 5;", "float lit = (float)p, r = 20 * sc + 10;"),
            ("fill_rounded(x - 5, y - 5, w->tw * sc + 10, w->th * sc + 10, r);", "fill_rounded(x - 10, y - 10, w->tw * sc + 20, w->th * sc + 20, r);"),
            ("struct timeval t = {5, 0};", "struct timeval t = {600, 0};")):
        if t.count(a) != (n[0] if n else 1):
            sys.exit("sharp2x: the compositor: %r is there %d times: update sharp2x.py" % (a, t.count(a)))
        t = t.replace(a, b)
    open(p, "w").write(t)
else:
    sys.exit("sharp2x: what is %s?" % what)
open(done, "w").close()
print("sharp2x: %s at 2x" % what)
