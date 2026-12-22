#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""g4tr.py's own test: what it marks, what it leaves, and which translations it refuses."""
import contextlib, io, os, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import g4tr
bad = 0
def ok(what, got, want):
    global bad
    if got != want: bad += 1; print('FAIL %s:\n  %r\n  not %r' % (what, got, want))
d = tempfile.mkdtemp()
def marked(src, *a):
    p = os.path.join(d, 'x.c'); open(p, 'w').write('#include <gtk/gtk.h>\n' + src)
    with contextlib.redirect_stdout(io.StringIO()):
        g4tr.cmd_mark([p], *a)
        once = open(p).read(); g4tr.cmd_mark([p], *a)
    ok('marking twice changes nothing', open(p).read(), once)
    return once.replace('#include <gtk/gtk.h>\n', '').replace('#include "g4tr.h"\n', '')
for what, src, want in (
    ('a label', 'void f(void){ gtk_label_new("Open"); }', 'void f(void){ gtk_label_new(_("Open")); }'),
    ('both sides of a choice', 'void f(void){ gtk_label_new(a ? "On" : "Off"); }', 'void f(void){ gtk_label_new(a ? _("On") : _("Off")); }'),
    ('joined strings', 'void f(void){ gtk_label_new("One text " "in two."); }', 'void f(void){ gtk_label_new(_("One text " "in two.")); }'),
    ('a table', 'static const char *t[] = {"Some words"};', 'static const char *t[] = {N_("Some words")};'),
    ('a static in a function', 'void f(void){ static const char *t = "Some words"; }', 'void f(void){ static const char *t = N_("Some words"); }'),
    ('a log line', 'void f(void){ g_printerr("Some words\\n"); }', None),
    ('a signal', 'void f(void){ g_signal_connect(w, "row-selected", 0, 0); }', None),
    ('CSS', 'void f(void){ x = "Label { color: red; }"; }', None),
    ('a comparison', 'void f(void){ if (!strcmp(a, "Some words")) g(); }', None),
    ('a kept picture\'s name', 'void f(void){ key = "1 Enter Password|Inter Medium 13px|.72\\n"; }', None),
    ('a key with its values', 'void f(void){ x = g_strdup_printf("%s accent=#%06x mode=%s", a, b, c); }', None),
    ('an address to type over', 'void f(void){ gtk_entry_set_placeholder_text(e, "https://"); }', None),
    ('a file\'s signature', 'static const char p[] = "StuffIt (c)1997-\\xFF\\xFF Aladdin, Inc.";', None),
    ('markup with no words', 'void f(void){ x = g_strdup_printf("%s <span size=\'small\'>%s</span>", a, b); }', None),
    ('--help\'s words', 'static const GOptionEntry E[] = {{"new", 0, 0, G_OPTION_ARG_NONE, 0, "Start a new note", 0}};', None),
    ('Windows\' name for a time zone', 'static const char *z[] = {"New Zealand Standard Time"};', None),
    ('a font\'s name', 'static const char *t[] = {"Lucida Grande", "SF Pro Text", "DejaVu Sans"};', None),
    ('a settings file\'s group', 'void f(void){ char *key = k(), *group = g_strdup_printf("Folder %d", n); }', None),
    ('a key by way of a variable', 'void f(void){ const char *g = "Desktop Entry"; n = g_key_file_get_string(k, g, "Name", 0); }', None),
    ('a sensor file\'s key', 'void f(void){ x = text_number(info, "AC Power", 1); }', None),
    ('left alone when asked', 'void f(void){ gtk_label_new("Inter"); /* no-tr */ }', None),
    ('a menu table', 'static const G4Menu M[] = {{"Save Tape As", "win.save", "<Primary>s"}};', None)):
    ok(what, marked(src), want or src)
ok('a macro before', marked('void f(void){ gtk_label_new(MARK " (Sound). It goes away"); }'), 'void f(void){ gtk_label_new(MARK " (Sound). It goes away"); }')
ok('the app\'s own name', marked('void f(void){ g_set_application_name("Calendar"); gdk_set_program_class("Calendar"); }'), 'void f(void){ g_set_application_name(_("Calendar")); gdk_set_program_class("Calendar"); }')
ok('note() that logs', marked('static void note(const char *t)\n{\n\tfprintf(stderr, "%s", t);\n}\nvoid f(void){ note("Some words."); }'), 'static void note(const char *t)\n{\n\tfprintf(stderr, "%s", t);\n}\nvoid f(void){ note("Some words."); }')
ok('note() that shows', marked('static void note(const char *t)\n{\n\tgtk_label_set_text(l, t);\n}\nvoid f(void){ note("Some words."); }'), 'static void note(const char *t)\n{\n\tgtk_label_set_text(l, t);\n}\nvoid f(void){ note(_("Some words.")); }')
ok('a file\'s size', marked('void f(void){ char *s = g_format_size(n), *full = g_format_size_full(n, 0); }'), 'void f(void){ char *s = g4_size(n), *full = g_format_size_full(n, 0); }')
src = 'void f(void){ x = text_number(info, "Mains Power", 1); gtk_label_new("Mains Power"); gtk_label_new("Open"); }'
ok('a key and a label with the same words: the file is refused', (marked(src), bool(g4tr.REFUSED)), (src, True)); g4tr.REFUSED.clear()
src = src.replace('gtk_label_new("Mains Power")', 'gtk_label_new(_("Mains Power"))')
ok('until a person has marked the label', (marked(src), g4tr.REFUSED), (src.replace('gtk_label_new("Open")', 'gtk_label_new(_("Open"))'), []))
ok('one word asked for', marked('void f(void){ item(m, "Copy"); }', ['Copy']), 'void f(void){ item(m, _("Copy")); }')
M = g4tr.Msg
def probs(id_, s, plural=None, flags=('c-format',), forms=2):
    m = M(None, id_, plural); m.str = s if isinstance(s, list) else [s]; m.flags = set(flags); return len(list(g4tr.problems(m, forms)))
ok('a good format', probs('%s on %d', '%2$d mit %1$s'), 0)
ok('a wrong type', probs('%d disks', '%s disks'), 1)
ok('a value too many', probs('%s', '%s %s'), 1)
ok('a value left out', probs('Your %s', 'Ihr Mac') > 0, True)
ok('left out on purpose', probs('Your %s', 'Ihr Mac', flags=('c-format', 'may-omit')), 0)
ok('a lost line end', probs('Hello\n', 'Hallo'), 1)
ok('markup', probs('<b>Hi</b>', 'Hallo', flags=()), 1)
ok('too few plurals', probs('%d a', ['%d b'], '%d as') > 0, True)
ok('one form is enough in Japanese', probs('%d a', ['%d b'], '%d as', forms=1), 0)
ok('separators', [w for _, w, _ in g4tr.trouble('g_strdup_printf("%\'d of %d", n, m);')], ['count'])
# a catalogue goes out and comes back the same
p = os.path.join(d, 'x.po'); a = M('verb', 'Say "hi"\n\\ and\ttab'); a.str = ['Ü\n']; b = M(None, 'a', 'b'); b.str = ['x', 'y']
g4tr.write_po(p, (['# x'], 'Content-Type: text/plain; charset=UTF-8\n'), [a, b]); _, back = g4tr.read_po(p)
ok('a .po read back', [(m.ctx, m.id, m.plural, m.str) for m in back], [(m.ctx, m.id, m.plural, m.str) for m in (a, b)])
print('g4tr.py: %s' % ('%d failed' % bad if bad else 'all passed')); sys.exit(bad != 0)
