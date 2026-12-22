#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""No program may tell its buttons and menu items apart by their English words: in another language they
   say something else. (Photos' Rename… would have deleted the album.)   languages/tests/read-back-test.py"""
import glob, os, re, sys

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
SHOWN = r'gtk_(?:menu_item_get_label|button_get_label|label_get_text|label_get_label|window_get_title|widget_get_tooltip_text|tool_button_get_label|combo_box_text_get_active_text)'
COMPARE = r'(?:strcmp|strcmp0|strcasecmp|strncmp|str_equal|strstr|has_prefix|has_suffix)'
WORDS = r'"[^"]*[A-Za-z]{2}[^"]*"'

def faults(src):
    found = [m.start() for m in re.finditer(COMPARE + r'\s*\([^;{]*?\b' + SHOWN + r'\s*\([^;{]*?,\s*' + WORDS, src)]
    # (by way of a variable, within the next lines)
    for m in re.finditer(r'(\w+)\s*=\s*' + SHOWN + r'\s*\(', src):
        near = src[m.end():m.end() + 800].split('\n}')[0]
        if re.search(COMPARE + r'\s*\(\s*' + m[1] + r'\s*,\s*' + WORDS, near):
            found.append(m.start())
    return found

bad = 0
for text, n in (('if (!strcmp(gtk_menu_item_get_label(m), "Rename…")) {', 1), ('if (!strcmp(gtk_menu_item_get_label(m), _("Rename…"))) {', 0),
                ('const char *l = gtk_button_get_label(b);\n\tif (!g_strcmp0(l, "Stop"))', 1), ('if (!strcmp(id, "Rename")) x();', 0)):
    if len(faults(text)) != n:
        bad += 1
        print('FAIL the test itself:', text)
for f in sorted(glob.glob('apps/**/*.[ch]', recursive=True) + glob.glob('shell/*.[ch]')):
    if os.path.basename(f).startswith('test') or f.endswith('-test.c'):
        continue
    src = open(f, errors='replace').read()
    for at in faults(src):
        bad += 1
        print('FAIL %s:%d: %s' % (f, src.count('\n', 0, at) + 1, src[at:].split('\n')[0][:120]))
print('read-back-test: %s' % ('%d FAILED' % bad if bad else 'all passed'))
sys.exit(bool(bad))
