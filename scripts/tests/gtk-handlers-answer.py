#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Handlers of signals that want an answer give one (anywhere with Python; nothing is built):

  scripts/tests/gtk-handlers-answer.py

GTK asks some signals' handlers whether they've dealt with it (key-press-event, draw, delete-event...). G_CALLBACK takes any
function, so the compiler says nothing about one declared void; what GTK then reads as its answer is what happened to be in the
register. On PowerPC that's often "yes", and the key or click goes no further: Mail's arrow keys did nothing for that reason.
A handler that can't be found is a fault too: this test can't tell then."""
import os, re, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__))))
SKIP = {"out", "kernel", "overlay", "node_modules"}
# GTK 3's, WebKitGTK's, GtkSourceView's and GIO's signals whose handlers return something
ANSWER = r"""[a-z0-9-]+-event event draw drag-motion drag-drop drag-failed query-tooltip mnemonic-activate can-activate-accel focus
 popup-menu show-help keynav-failed output input change-value match-selected cursor-on-match format-entry-text format-value activate-link state-set
 start-interactive-search select-cursor-row toggle-cursor-row test-collapse-row test-expand-row expand-collapse-cursor-row select-cursor-parent
 scroll-child get-child-position accept-position cancel-position cycle-child-focus cycle-handle-focus move-handle toggle-handle-focus
 paginate preview create-window create-custom-widget create decide-policy load-failed load-failed-with-tls-errors script-dialog permission-request
 context-menu authenticate enter-fullscreen leave-fullscreen run-file-chooser run-color-chooser print show-notification user-message-received
 show-option-menu handle-local-options command-line""".split()
CONNECT = re.compile(r'g_signal_connect(?:_after|_swapped|_object|_data)?\s*\(\s*([^;]*?),\s*"(' + "|".join(ANSWER) + r')(?:::[^"]*)?"\s*,\s*'
                     r'(?:G_CALLBACK\s*\(\s*(\w+)\s*\)|\(\s*GCallback\s*\)\s*(\w+))', re.S)
DEFINED = re.compile(r'^(?:static\s+)?(?:inline\s+)?(?:G_GNUC_UNUSED\s+)?((?:const\s+)?\w+[\s*]+)(\w+)\s*\([^;{]*\)\s*(?:/\*[^\n]*?\*/\s*|//[^\n]*\n\s*)?\{', re.M)
LIBRARY = {"gtk_widget_hide_on_delete", "gtk_true", "gtk_false"}


def look(top):
    """(what's wrong, how many connections there are) in a folder's C files"""
    src = {}
    for folder, dirs, files in os.walk(top):
        dirs[:] = [d for d in dirs if not d.startswith(".") and not (folder == top and d in SKIP) and d != "node_modules"]
        for f in files:
            if f.endswith((".c", ".h")):
                p = os.path.join(folder, f)
                src[os.path.relpath(p, top)] = open(p, encoding="utf-8", errors="replace").read()
    defined = {}
    for f, s in src.items():
        for m in DEFINED.finditer(s): defined.setdefault(m[2], []).append((f, m[1].strip()))
    wrong, n = [], 0
    for f, s in sorted(src.items()):
        for m in CONNECT.finditer(s):
            n += 1
            h = m[3] or m[4]
            if h in LIBRARY: continue
            d = defined.get(h, [])
            # (Another program may have one of the same name.)
            d = [x for x in d if x[0] == f] or [x for x in d if os.path.dirname(x[0]) == os.path.dirname(f)] or d
            at = f"{f}:{s[:m.start()].count(chr(10)) + 1}: {m[2]} -> {h}"
            if not d: wrong.append(at + " (not found)")
            elif any(x[1] == "void" for x in d): wrong.append(at + " is void")
    return wrong, n


bad = 0


def ok(what, right, said=""):
    global bad
    bad += not right
    print(("ok: " if right else "FAIL: ") + what + ("" if right else " " + str(said)))


with tempfile.TemporaryDirectory() as t:
    def file(name, text): open(os.path.join(t, name), "w").write(text)
    file("good.c", """static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer u)   /* (the arrows) */
{
	return FALSE;
}
static void on_clicked(GtkButton *b, gpointer u) { }
static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer u);
void f(GtkWidget *w)
{
	g_signal_connect(w, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(w, "clicked", G_CALLBACK(on_clicked), NULL);
	g_signal_connect(w, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
	g_signal_connect_after(w, "draw",
			       G_CALLBACK(on_draw), NULL);
}
static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer u) { return FALSE; }
""")
    r = look(t)
    ok("a made-up good file: nothing wrong in its three", r == ([], 3), r)
    file("bad.c", """static void on_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
}
void g(GtkWidget *w)
{
	g_signal_connect(w, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(w, "button-press-event", (GCallback)elsewhere, NULL);
}
""")
    r = look(t)
    ok("a made-up bad one: the void handler and the one that isn't there", r == (["bad.c:6: key-press-event -> on_key is void",
       "bad.c:7: button-press-event -> elsewhere (not found)"], 5), r)
with tempfile.TemporaryDirectory() as t:
    for d, one in ("one", "gboolean"), ("two", "void"):
        os.mkdir(os.path.join(t, d))
        for name, text in ("part.h", f"static {one} on_whole(GtkWidget *w, gpointer u)\n{{\n}}\n"), ("main.c", '#include "part.h"\nvoid f(GtkWidget *w)\n{\n\tg_signal_connect(w, "enter-fullscreen", G_CALLBACK(on_whole), NULL);\n}\n'):
            open(os.path.join(t, d, name), "w").write(text)
    r = look(t)
    ok("two programs with a handler of the same name: only the one that is void", r == (["two/main.c:4: enter-fullscreen -> on_whole is void"], 2), r)
wrong, n = look(ROOT)
ok(f"the programs' {n} connections to signals that want an answer: each handler gives one", not wrong and n > 500, "\n   ".join(["", *wrong]))
print(f"{bad} faults")
sys.exit(bool(bad))
