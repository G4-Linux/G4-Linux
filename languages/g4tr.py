#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""g4tr: G4 Linux's texts and their translations (standard library only; no gettext tools needed).

  g4tr.py measure DIR...       how many texts, plurals made by hand, fragments and dates, per folder
  g4tr.py scan DIR...          the texts not marked yet, and what a person must see to (exit 1 if there are any)
  g4tr.py mark DIR...          mark them: _("...") in code, N_("...") in tables. Safe to run again.
  g4tr.py mark --also "Copy,Paste" DIR...   and these single words, wherever the code shows them
  g4tr.py mark-all ROOT [--except NAME,NAME]   every program under ROOT, and the list of what a person must see to
  g4tr.py extract POT DIR...   write the template from every marked text, menu table, .desktop file and policy
  g4tr.py merge PO POT         bring a language's .po up to date with the template (or begin it)
  g4tr.py compile PO MO        a .po into the .mo the C library reads (refuses broken formats)
  g4tr.py check PO...          formats, plurals, markup, spaces; what's untranslated or not yet reviewed

A line with the comment /* no-tr */ is left alone. See docs/languages.md.
"""
import os, re, struct, sys

# ---- C, as far as its strings need ----
TOK = re.compile(r'''
  (?P<com>/\*.*?\*/|//[^\n]*)
 |(?P<pp>^[ \t]*\#(?:[^\n\\]|\\.|\\\n)*)
 |(?P<str>"(?:[^"\\\n]|\\.|\\\n)*")
 |(?P<chr>'(?:[^'\\\n]|\\.)+')
 |(?P<id>[A-Za-z_]\w*)
 |(?P<num>\.?\d[\w.]*)
 |(?P<ws>\s+)
 |(?P<op>.)
''', re.X | re.S | re.M)

MARKS = {'_': 0, 'N_': 0, 'C_': None, 'NC_': None, 'P_': None, 'Q_': 0}

# Calls whose strings are never for people.
NEVER = re.compile(r'''^(g_print|g_printerr|printf|fprintf|perror|g_warning|g_message|g_debug|g_critical|g_error|warnx?|errx?|
 g_log|syslog|log_\w+|\w*_log|die_log|DBG|TRACE|LOG|
 strcmp|strncmp|strcasecmp|strncasecmp|strstr|strcasestr|strchr|strspn|strcspn|strpbrk|strtok\w*|g_strcmp0|g_str_equal|g_str_has_\w+|
 g_strrstr|g_strstr_len|g_ascii_\w+|g_strsplit\w*|g_strdelimit|sscanf|fscanf|memcmp|memmem|starts|ends|has_prefix|
 fopen|fdopen|open|openat|popen|system|exec\w+|getenv|setenv|unsetenv|g_getenv|g_setenv|access|stat|lstat|unlink|rename|mkdir|opendir|
 g_file_\w+|g_build_\w+|g_mkdir\w*|g_find_program_in_path|g_spawn_\w+|g_subprocess\w*|g_app_info_\w+|
 g_signal_\w+|g_object_\w+|g_type_\w+|g_param_spec_\w+|g_settings_\w+|g_key_file_\w+|g_variant_\w+|g_dbus_\w+|g_bus_\w+|
 g_quark_\w+|g_intern_\w+|g_regex_\w+|g_action_map_\w+|g_simple_action_\w+|g_menu_item_set_\w+|
 gtk_style_context_\w+|gtk_css_\w+|gtk_widget_set_name|gtk_widget_class_\w+|gtk_image_\w+|gtk_icon_\w+|gtk_window_set_icon_name|
 gtk_window_set_role|gtk_window_set_wmclass|gtk_stack_set_visible_child_name|gtk_builder_\w+|gdk_\w+|cairo_\w+|pango_font_\w+|pango_attr_\w+|
 sqlite3_\w+|sql\w*|XInternAtom|XSetClassHint|glGetUniformLocation|gl\w+|assert|CHECK|TEST|check|ok|expect\w*|dlsym|dlopen|setlocale|
 kv|kv_num|text_value|text_number|item_named|say|note|debug|dbg|trace|vlog|XStoreName|dprintf|sfmt|kc_set|put_secret|secret_\w+|soup_\w+|strlen|memcpy|sizeof|is_\w+_name|file_says|taglib_\w+|
 TAGLIB_\w+|icalproperty_\w+|strftime|g_date_time_format|gtk_source_print_\w+|NO|
 sui_class|sui_icon|sui_data|sui_sys|say_run|css_class|add_class|snd_\w+|mpv_\w+|curl_\w+|xml\w+|strftime_raw|__attribute__|_Pragma|G_DEFINE\w*
)$''', re.X)
# Calls whose strings are for people even when they are one word ("Open"): name -> argument numbers (0-based), None = any.
SHOWS = {
 'gtk_label_new': [0], 'gtk_label_new_with_mnemonic': [0], 'gtk_label_set_text': [1], 'gtk_label_set_label': [1],
 'gtk_button_new_with_label': [0], 'gtk_button_new_with_mnemonic': [0], 'gtk_button_set_label': [1],
 'gtk_toggle_button_new_with_label': [0], 'gtk_check_button_new_with_label': [0], 'gtk_check_button_new_with_mnemonic': [0],
 'gtk_radio_button_new_with_label': [1], 'gtk_radio_button_new_with_label_from_widget': [1],
 'gtk_menu_item_new_with_label': [0], 'gtk_menu_item_new_with_mnemonic': [0], 'gtk_check_menu_item_new_with_label': [0],
 'gtk_radio_menu_item_new_with_label': [1], 'gtk_radio_menu_item_new_with_label_from_widget': [1], 'gtk_menu_item_set_label': [1],
 'gtk_window_set_title': [1], 'gtk_header_bar_set_title': [1], 'gtk_header_bar_set_subtitle': [1],
 'gtk_widget_set_tooltip_text': [1], 'gtk_entry_set_placeholder_text': [1], 'gtk_dialog_add_button': [1],
 'gtk_combo_box_text_append_text': [1], 'gtk_combo_box_text_append': [2], 'gtk_tree_view_column_new_with_attributes': [0],
 'gtk_tree_view_column_set_title': [1], 'gtk_file_chooser_dialog_new': [0, 3, 5], 'gtk_file_chooser_native_new': [0, 3, 4],
 'gtk_stack_add_titled': [3], 'gtk_expander_new': [0], 'gtk_frame_new': [0], 'gtk_link_button_new_with_label': [1],
 'gtk_file_filter_set_name': [1], 'atk_object_set_name': [1], 'atk_object_set_description': [1], 'g_menu_append': [1],
 'g_menu_append_submenu': [1], 'g_menu_append_section': [1], 'g_menu_item_new': [0], 'g_menu_item_new_submenu': [0],
 'gtk_message_dialog_new': [4], 'gtk_message_dialog_format_secondary_text': [1], 'g_application_set_name': [0], 'g_set_application_name': [0],
 # ours
 'sui_label': [0], 'sui_markup': [0], 'sui_button': [0], 'page_new': [2, 3], 'header': [2, 3], 'SAY': [0], 'show_error': [1],
}

# Files whose words go to another program (a helper's lines to its window, a log; helpers with special rights stay clear of locales) or to Claude, not to a person here.
SKIP = re.compile(r'(^|/)(claude-g4/.*|helper\.c|keychaind\.c|g4-activity-altivec\.c|g4-activity-signal\.c|dm/.*|backups/(accounts|disk|import|main|restore|run|snap|util)\.c|g4-compositor\.c|test\.c|log\.c|g4tr\.h)$')
COMPARE = re.compile(r'^(strcmp|strncmp|strcasecmp|strncasecmp|strstr|g_strcmp0|g_str_equal|g_str_has_prefix|g_str_has_suffix|strlen|starts|has_prefix)$')

def tokens(src):
    pos = 0
    out = []
    for m in TOK.finditer(src):
        out.append((m.lastgroup, m.group(), m.start(), m.end()))
    return out

class Lit:
    __slots__ = ('text', 'start', 'end', 'line', 'call', 'arg', 'mark', 'init', 'func', 'glue', 'calls', 'markargs', 'nxt', 'menu', 'help', 'static', 'key', 'markname', 'markarg')

def unescape(s):
    def r(m):
        c = m.group(1)
        if c[0] == 'x': return chr(int(c[1:], 16)) if int(c[1:], 16) < 128 else '\\' + c
        if c[0] in '01234567': return chr(int(c, 8))
        return {'n': '\n', 't': '\t', 'r': '\r', 'a': '\a', 'b': '\b', 'f': '\f', 'v': '\v', 'e': '\033', '\n': ''}.get(c, c)
    return re.sub(r'\\(x[0-9a-fA-F]+|[0-7]{1,3}|.|\n)', r, s, flags=re.S)

def shown_here(src):
    """note() and say() write to a log in one program and in a window in another: those of this file that show their words."""
    out = set()
    for m in re.finditer(r'^static [\w *]+?\b(note|say)\([^;{]*\)\n\{\n(.*?)^\}', src, re.M | re.S):
        if re.search(r'gtk_|set_text|_label\(', m[2]) and not re.search(r'stderr|g_printerr|syslog', m[2]): out.add(m[1])
    return out

def literals(src):
    """Every string literal (runs joined), with the call it's an argument of."""
    toks = [t for t in tokens(src)]
    sig = [t for t in toks if t[0] not in ('ws', 'com', 'pp')]
    skip = set()
    for t in toks:
        if t[0] == 'com' and 'no-tr' in t[1]:
            skip.add(src.count('\n', 0, t[2]))
    here = shown_here(src)
    out, stack = [], []       # stack: [kind, name, argno, is_init]
    i, n = 0, len(sig)
    while i < n:
        k, s, a, b = sig[i]
        if k == 'op':
            if s == '(':
                prev = sig[i - 1] if i else None
                nm = prev[1] if prev and prev[0] == 'id' and prev[1] not in ('if', 'while', 'for', 'switch', 'return', 'sizeof') else ''
                stack.append(['(', nm, 0])
            elif s == '[': stack.append(['[', '', 0])
            elif s == '{':
                prev = sig[i - 1][1] if i else ''
                init = prev in ('=', ',', '{', '(') or (prev == ')' and bool(stack) and stack[-1][0] == '(')
                f = ['{', 'init' if init else '', 0]
                if prev == '=' and any(t[1] == 'G4Menu' for t in sig[max(0, i - 7):i]): f[1] = 'init'; f.append('menu')
                if prev == '=' and any(t[1] == 'GOptionEntry' for t in sig[max(0, i - 7):i]): f.append('help')
                if init and stack and len(stack[-1]) == 4 and stack[-1][3] == 'menu': f.append('row')
                stack.append(f)
            elif s in ')]}':
                if stack: stack.pop()
            elif s == ',' and stack: stack[-1][2] += 1
            i += 1; continue
        if k != 'str':
            i += 1; continue
        j = i; parts = []; glue = False
        while j < n and (sig[j][0] == 'str' or (sig[j][0] == 'id' and re.match(r'(PRI\w+|G_G\w+_FORMAT|[A-Z][A-Z0-9_]+)$', sig[j][1])
                                              and j + 1 < n and sig[j + 1][0] == 'str')):
            if sig[j][0] == 'str': parts.append(unescape(sig[j][1][1:-1]))
            else: parts.append('\0'); glue = True
            j += 1
        # a macro's text just before or after belongs to it: the two are one string
        macro = lambda t: t[0] == 'id' and re.match(r'(PRI\w+|G_G\w+_FORMAT|[A-Z][A-Z0-9_]+)$', t[1])
        if (i and macro(sig[i - 1])) or (j < n and macro(sig[j])): glue = True
        L = Lit()
        L.text = ''.join(parts); L.start = a; L.end = sig[j - 1][3]
        L.line = src.count('\n', 0, a) + 1; L.glue = glue
        calls = [f for f in stack if f[0] == '(' and f[1]]
        inner = next((f for f in reversed(stack) if f[0] != '['), None)
        L.calls = [c[1] for c in calls if c[1] not in here]
        L.call = next((f[1] for f in reversed(stack) if f[0] == '(' and f[1] and f[1] not in ()), '')
        L.arg = next((f[2] for f in reversed(stack) if f[0] == '(' and f[1]), 0)
        L.mark = L.call if L.call in MARKS and stack and stack[-1][1] == L.call else None
        L.init = bool(inner and inner[0] == '{' and inner[1] == 'init')
        # file-scope or static tables can't call a function
        # (what --help says in Terminal stays English, as the options themselves are)
        L.help = inner is not None and inner[1] == 'init' and any(len(f) > 3 and f[3] == 'help' for f in stack)
        L.func = any(f[0] == '{' and f[1] == '' for f in stack)
        L.nxt = sig[j][1] if j < n else ''
        L.menu = bool(stack and len(stack[-1]) == 4 and stack[-1][3] == 'row' and stack[-1][2] == 0)
        # the statement it's in: a static's first value can't call a function
        b0 = i - 1
        while b0 >= 0 and sig[b0][1] not in (';', '{', '}'): b0 -= 1
        L.static = any(t[1] == 'static' for t in sig[b0 + 1:i]) and '=' in [t[1] for t in sig[b0 + 1:i]]
        # what it's kept as: a settings file's group or key stays the same in every language
        eq = next((k for k in range(i - 1, b0, -1) if sig[k][1] == '='), b0)
        L.key = eq > b0 + 1 and sig[eq - 1][1] in ('group', 'key', 'section') and bool(L.calls)
        # (or by way of a variable: g = "Desktop Entry"; g_key_file_get_string(k, g, ...))
        if eq > b0 + 1 and re.match(r'\w+$', sig[eq - 1][1]):
            L.key = L.key or bool(re.search(r'\b(?:g_key_file_\w+|kv|kv_num|text_value|text_number|item_named)\((?:[^;"]|"[^"]*")*?\b%s\b' % sig[eq - 1][1], src[L.end:L.end + 3000]))
        # the marks' other strings (a context, the plural)
        L.markname = stack[-1][1] if stack and stack[-1][1] in MARKS else None
        L.markarg = stack[-1][2] if stack else 0
        if (L.line - 1) not in skip or L.mark: out.append(L)
        i = j
    return out

WORDY = re.compile(r"[A-Za-z]{2,}")
def looks_css(t):
    return bool(re.search(r'[{};]\s*$|^\s*[.#@*][\w-]+.*\{|:\s*[^;]+;', t)) and not re.search(r'[.!?…]\s*$', t) or '{' in t and '}' in t
def sentence(t):
    """Several words written for a person."""
    s = re.sub(r'^(<[a-z][^>]*>)+', '', t.strip())
    if not WORDY.search(s) or looks_css(s) or '\0' in s: return False
    if re.match(r'^[\w.+-]*[/\\_=<>|$@~]', s) and ' ' not in s: return False
    if re.match(r'^(/|\./|https?:|file:|org\.|com\.|net\.|SELECT|AND |OR \(|FROM |WHERE |ORDER BY|INSERT|UPDATE |DELETE|CREATE|DROP|PRAGMA|BEGIN|ALTER|#|--)', s): return False
    if '%' in s and not WORDY.search(re.sub(r'%[-+ 0#]*[\d*.]*(?:hh|h|ll|l|z|j|t)?[a-zA-Z]', '', s)): return False
    if ' ' in s:
        w = s.split()
        return bool(re.match(r"^[“‘\"'(%A-Z0-9]", s) and (len(w) >= 2) and re.search(r'[a-z]{2}', re.sub(r'%\S*', '', s)))
    return False
FONT = re.compile(r'^JetBrains Mono$|^(Inter|JetBrains Mono|Monospace|Sans|Serif)\b.*(\d|%d|px)')
NAMES = re.compile(r'^([\w. ]+ Standard Time|Coordinated Universal Time|SF (Pro( Text)?|Mono)|Lucida (Grande|Console)|Helvetica( Neue)?|PT Mono|Andale Mono|Courier New|Times New Roman|DejaVu \w+|Noto Color Emoji|G4 Linux( %s| 27( Tasman)?)?|Mac OS X|Power Mac( G4)?( Cube)?|Mac mini|Mac|Xserve|Cube|PowerBook|iBook|iMac|eMac|Wi-Fi|Bluetooth|AirPort|Software Rasterizer|Mesa X11|GDI Generic|Rage 128)$')
def machine(t):
    """For a program, though it has words in it: a key with its values, a kept picture's name, a file's signature, an address."""
    s = re.sub(r'<[^<>]*>', '', t)
    return bool(re.search(r'\|[^|]*\|', s) or re.search(r'\b[a-z]+=(#|%|[a-z0-9])', s) or re.match(r'^\d+ none ', s) or re.match(r'^https?://\S*$', s)
                or re.search(r'(\\xff){2}', s, re.I) or not WORDY.search(re.sub(r'%[-+ 0#]*[\d*.]*(?:hh|h|ll|l|z|j|t)?[a-zA-Z%]|\bms\b', '', s)))
def phrase(t):
    """Lower-case words that may be a piece of a sentence: "the rest of the disk"."""
    return bool(re.match(r"^\s*[a-z][a-z’']*( [a-z][a-z’']*)+[ ,.]*$", t))
def word(t):
    return bool(re.match(r"^[A-Z][a-z’']+(…|:|\.\.\.|\?|!)?$", t.strip()))

def verdict(L):
    """'yes' for people; 'maybe' a word that may be; None not."""
    if L.mark or L.markname: return None
    if L.help: return None
    if L.menu: return None      # (a menu's table: g4menu.h translates it, extract finds it)
    if any(NEVER.match(c) for c in L.calls[-1:]): return None
    if L.key or any(c in MARKS for c in L.calls): return None
    t = L.text
    if machine(t): return None
    a = SHOWS.get(L.call)
    if a is not None and (L.arg in a):
        if NAMES.match(t): return None
        core = re.sub(r'%[-+ 0#]*[\d*.]*(?:hh|h|ll|l|z|j|t)?[a-zA-Z%]', '', t)
        return 'yes' if re.search(r'[A-Za-z]{2,}', re.sub(r'<[^>]*>', '', core)) else None
    if L.nxt in ('==', '!=') or FONT.match(t) or NAMES.match(t): return None
    if sentence(t): return 'yes'
    if word(t) or phrase(t): return 'maybe'
    return None

def files(dirs, ext=('.c', '.h')):
    for d in dirs:
        if os.path.isfile(d): yield d; continue
        for r, ds, fs in os.walk(d):
            ds[:] = sorted(x for x in ds if x not in ('tests', 'test'))
            for f in sorted(fs):
                p = os.path.join(r, f)
                if f.endswith(ext) and not re.match(r'(test|.*-test|selftest)', f) and not SKIP.search(p): yield p

def read(f): return open(f, encoding='utf-8', errors='surrogateescape').read()

PLURAL = re.compile(r'==\s*1\s*\?\s*"[^"]*"\s*:\s*"[^"]*"|!=\s*1\s*\?\s*"[^"]*"\s*:\s*"[^"]*"')

# ---- Marking ----

MACROTEXT = re.compile(r'"([A-Z][^"\\%]*[a-z] [^"]*)"')

def trouble(src):
    """(line, what) for what a script can't put right."""
    at = lambda m: src.count('\n', 0, m.start()) + 1
    for m in PLURAL.finditer(src): yield at(m), 'plural', 'a plural made by hand: P_("%d disk", "%d disks", n) with the whole sentence'
    for m in re.finditer(r'(?:strftime|g_date_time_format)\s*\([^;]*?"[^"]*%-?[eldIpBbA]', src):
        yield at(m), 'date', 'a fixed date pattern: g4_date(t, G4_...) if a person reads it'
    for m in re.finditer(r"%[-+0-9.]*'[-+0-9.]*(?:hh?|ll?|z)?[udif]", src): yield at(m), 'count', "%'d has no separators once LC_NUMERIC is C: g4_count(n)"
    for m in re.finditer(r'\b(?:g_)?snprintf\s*\([^;]*?\b(?:_|C_|P_)\(', src): yield at(m), 'room', 'a translation in a fixed buffer may be cut in the middle of a letter: g_strdup_printf'
    for m in re.finditer(r'\b(atof|strtod|g_strtod)\s*\(', src): yield at(m), 'number', 'reads the locale\'s decimal sign: g_ascii_strtod'

def cmd_scan(dirs):
    n = 0
    for f in files(dirs):
        if os.path.basename(f) == 'g4tr.h': continue
        src = read(f)
        for L in literals(src):
            v = verdict(L)
            if v == 'yes': n += 1; print('%s:%d: unmarked %s' % (f, L.line, repr(L.text)[:150]))
            elif v == 'maybe': print('%s:%d: word? %s' % (f, L.line, repr(L.text)[:150]))
        for line, k, what in sorted(trouble(src)): n += 1; print('%s:%d: %s: %s' % (f, line, k, what))
    print('%d to see to' % n)
    return 1 if n else 0

# Calls that find something by its name in a file, or keep it there.
KEYS = re.compile(r'^(g_key_file_\w+|kv|kv_num|text_value|text_number|item_named)$')
def both(lits, also=()):
    """The same words a key and a label in one file: only a person can say which is which."""
    keys = {L.text: L.line for L in lits if not L.mark and (L.key or any(KEYS.match(c) for c in L.calls[-1:]))}
    return [(L, keys[L.text]) for L in lits if L.text in keys and (verdict(L) == 'yes' or verdict(L) == 'maybe' and L.text in also)]

REFUSED = []
def cmd_mark(dirs, also=()):
    total = tables = 0; refused = []
    # what the program compares with is a word between programs, wherever else it's written
    compared = {}
    for f in files(dirs):
        for L in literals(read(f)):
            if COMPARE.match(L.call) and len(L.text) > 2: compared[L.text] = '%s:%d' % (f, L.line)
    for f in files(dirs):
        if os.path.basename(f) == 'g4tr.h': continue
        src = read(f); out = src; k = 0; lits = literals(src); two = both(lits, also)
        if two:
            for L, at in two: print('%s:%d: REFUSED, the same words are a key at line %d: %s' % (f, L.line, at, repr(L.text)[:80]))
            print('%s: nothing marked. Put _( ) round the label yourself, or /* no-tr */ at its line\'s end, then run this again' % f)
            refused.append(f); continue
        for L in sorted(lits, key=lambda L: -L.start):
            v = verdict(L)
            if v == 'maybe' and L.text in also: v = 'yes'
            if v == 'yes' and L.text in compared:
                print('%s:%d: not marked, it is compared at %s: %s' % (f, L.line, compared[L.text], repr(L.text)[:80])); continue
            if v != 'yes' or L.glue:
                if v == 'yes': print('%s:%d: by hand (a macro inside the text)' % (f, L.line))
                continue
            t = L.init or L.static or not L.func
            out = out[:L.start] + ('N_(' if t else '_(') + out[L.start:L.end] + ')' + out[L.end:]
            k += 1
            if t: tables += 1; print('%s:%d: in a table: translate it where it is shown, _(...): %s' % (f, L.line, repr(L.text)[:80]))
        sizes = 0
        if not SKIP.search(f):      # a file's size is for the eye: with the region's decimal point
            out, sizes = re.subn(r'\bg_format_size\(', 'g4_size(', out)
            if sizes: print('%s: %d file sizes, now g4_size' % (f, sizes))
        if k or sizes:
            if not re.search(r'#include "(g4tr|g4menu)\.h"', out):
                m = list(re.finditer(r'^#include [<"].*$', out, re.M))
                p = m[-1].end() if m else 0
                # (not inside an #if: after the first run of includes)
                if m:
                    p = m[0].end()
                    for a, b in zip(m, m[1:]):
                        if out[a.end():b.start()].strip(): break
                        p = b.end()
                out = out[:p] + '\n#include "g4tr.h"' + out[p:]
            with open(f, 'w', encoding='utf-8', errors='surrogateescape') as h: h.write(out)
            print('%s: %d marked' % (f, k)); total += k
    print('%d marked, %d of them in tables' % (total, tables))
    if refused: print('%d files REFUSED: %s' % (len(refused), ' '.join(refused))); REFUSED.extend(refused)
    return total

def cmd_mark_all(root, but=()):
    """Every program and the shell in one go; what a person must then see to goes to standard output, a list for each."""
    import contextlib, io, shutil
    here = os.path.dirname(os.path.abspath(__file__)); n = 0
    dirs = ['shell'] + sorted('apps/' + d for d in os.listdir(os.path.join(root, 'apps')) if os.path.isdir(os.path.join(root, 'apps', d)))
    for d in dirs:
        p = os.path.join(root, d); name = os.path.basename(d)
        if name in but or SKIP.search(d + '/x.c'): print('== %s: left alone' % d); continue
        said = io.StringIO()
        with contextlib.redirect_stdout(said): k = cmd_mark([p])
        for r, _, fs in os.walk(p):
            if any(f.endswith(('.c', '.h')) and 'g4tr.h"' in read(os.path.join(r, f)) for f in fs if f != 'g4tr.h'):
                shutil.copyfile(os.path.join(here, 'g4tr.h'), os.path.join(r, 'g4tr.h'))
        # first in main
        mains = [f for f in files([p]) if re.search(r'^int main\(', read(f), re.M)]
        for f in mains:
            s = read(f)
            if not k or 'g4_tr_init();' in s: continue
            # (a folder of several programs: only those that show something)
            near = [s] + [read(os.path.join(os.path.dirname(f), h)) for h in re.findall(r'#include "([^"]+)"', s) if h != 'g4tr.h' and os.path.exists(os.path.join(os.path.dirname(f), h))]
            if len(mains) > 1 and not any(re.search(r'\b(_|N_|C_|P_)\("', x) for x in near): continue
            t = re.sub(r'(^int main\([^)]*\)\s*\{\n)', r'\1\tg4_tr_init();\n', s, count=1, flags=re.M)
            if t != s:
                if not re.search(r'#include "(g4tr|g4menu)\.h"', t): t = re.sub(r'(^#include [<"].*\n)(?!#include)', r'\1#include "g4tr.h"\n', t, count=1, flags=re.M)
                with open(f, 'w', encoding='utf-8', errors='surrogateescape') as h: h.write(t)
                if not os.path.exists(os.path.join(os.path.dirname(f), 'g4tr.h')): shutil.copyfile(os.path.join(here, 'g4tr.h'), os.path.join(os.path.dirname(f), 'g4tr.h'))
        eye = [l for l in said.getvalue().splitlines() if re.search(r': (in a table|by hand|not marked|REFUSED|nothing marked)', l)]
        for f in files([p]): eye += ['%s:%d: %s: %s' % (f, line, w, what) for line, w, what in sorted(trouble(read(f)))]
        print('\n== %s: %d marked, %d to see to' % (d, k, len(eye)))
        for l in eye: print('  ' + os.path.relpath(l, root) if False else '  ' + l.replace(root.rstrip('/') + '/', ''))
        n += k
    print('\n%d marked in all' % n)
    if REFUSED: print('%d files REFUSED, nothing marked in them: %s' % (len(REFUSED), ' '.join(REFUSED)))

# ---- .po, .pot and .mo ----

class Msg:
    def __init__(s, ctx, id_, plural=None):
        s.ctx, s.id, s.plural, s.refs, s.notes, s.flags, s.comments, s.str = ctx, id_, plural, [], [], set(), [], []
    key = property(lambda s: (s.ctx, s.id))

def esc(t): return t.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\t', '\\t').replace('\r', '\\r').replace('\033', '\\033').replace('\004', '\\004')
def quoted(t):
    if '\n' in t[:-1]: return '""\n' + '\n'.join('"%s"' % esc(x) for x in re.findall(r'[^\n]*\n|[^\n]+', t))
    return '"%s"' % esc(t)

def write_po(path, header, msgs, obsolete=()):
    out = ['%s\nmsgid ""\nmsgstr %s\n' % ('\n'.join(header[0]) or '#', quoted(header[1]))]
    for m in msgs:
        l = list(m.comments) + ['#. ' + n for n in m.notes]
        refs = sorted(set(m.refs))
        l += ['#: ' + r for r in refs[:6]] + (['#: (and %d more)' % (len(refs) - 6)] if len(refs) > 6 else [])
        if m.flags: l.append('#, ' + ', '.join(sorted(m.flags)))
        if m.ctx is not None: l.append('msgctxt ' + quoted(m.ctx))
        l.append('msgid ' + quoted(m.id))
        if m.plural is not None:
            l.append('msgid_plural ' + quoted(m.plural))
            for i, s in enumerate(m.str or ['', '']): l.append('msgstr[%d] %s' % (i, quoted(s)))
        else: l.append('msgstr ' + quoted(m.str[0] if m.str else ''))
        out.append('\n'.join(l) + '\n')
    for m in obsolete:
        if m.str and any(m.str): out.append('#~ msgid %s\n#~ msgstr %s\n' % (quoted(m.id).replace('\n', '\n#~ '), quoted(m.str[0]).replace('\n', '\n#~ ')))
    open(path, 'w', encoding='utf-8').write('\n'.join(out))

def read_po(path):
    header, msgs, cur, field = ([], ''), [], None, None
    comments, notes, refs, flags = [], [], [], set()
    ctx = None
    def fin():
        nonlocal header
        if cur is None: return
        if cur.id == '' and cur.ctx is None: header = (cur.comments, cur.str[0] if cur.str else '')
        else: msgs.append(cur)
    for ln, line in enumerate(open(path, encoding='utf-8'), 1):
        line = line.rstrip('\n')
        if line.startswith('#~') or not line.strip():
            continue
        m = re.match(r'(msgctxt|msgid_plural|msgid|msgstr(?:\[(\d+)\])?)\s+"(.*)"\s*$', line)
        if line.startswith('#'):
            if field and field.startswith('msgstr'): fin(); cur = None; field = None
            if line.startswith('#:'): refs += line[2:].split() if '(and' not in line else []
            elif line.startswith('#,'): flags |= {x.strip() for x in line[2:].split(',')}
            elif line.startswith('#.'): notes.append(line[2:].strip())
            else: comments.append(line)
        elif m:
            w, idx, t = m.group(1), m.group(2), unescape(m.group(3))
            if w in ('msgctxt', 'msgid') and field and field.startswith('msgstr'): fin(); cur = None
            if w == 'msgctxt': ctx = t
            elif w == 'msgid':
                cur = Msg(ctx, t); cur.comments, cur.notes, cur.refs, cur.flags = comments, notes, refs, flags
                comments, notes, refs, flags, ctx = [], [], [], set(), None
            elif w == 'msgid_plural': cur.plural = t
            else: cur.str.append(t)
            field = w
        elif line.startswith('"'):
            t = unescape(line.strip()[1:-1])
            if field == 'msgctxt': ctx += t
            elif field == 'msgid': cur.id += t
            elif field == 'msgid_plural': cur.plural += t
            else: cur.str[-1] += t
        else: sys.exit('%s:%d: not understood: %s' % (path, ln, line))
    fin()
    return header, msgs

FMT = re.compile(r'%(?:(\d+)\$)?([-+ 0#\']*)(\*|\d+)?(?:\.(\*|\d+))?(hh|h|ll|l|z|j|t)?([a-zA-Z%])')
def formats(t):
    """{argument number: type}"""
    out, n = {}, 0
    for m in FMT.finditer(t):
        if m.group(6) == '%': continue
        for star in (m.group(3), m.group(4)):
            if star == '*': n += 1; out[n] = '*'
        if m.group(1): out[int(m.group(1))] = (m.group(5) or '') + m.group(6)
        else: n += 1; out[n] = (m.group(5) or '') + m.group(6)
    return out
def is_format(m): return 'c-format' in m.flags

def problems(m, forms):
    ids = [m.id] + ([m.plural] if m.plural is not None else [])
    strs = m.str
    if not any(strs): return
    if m.plural is not None and len(strs) != forms: yield 'has %d forms, the language has %d' % (len(strs), forms)
    if m.plural is not None and not all(strs): yield 'a plural form is empty'
    want = formats(ids[-1]) if is_format(m) else {}
    for s in strs:
        if not s: continue
        if is_format(m):
            got = formats(s)
            for k, v in got.items():
                if want.get(k) != v: yield 'its %%-values differ from the English: %r' % s
            gone = [k for k in want if k not in got]
            # (one left out is safe only if it's a word or a small number: %s, %d)
            if any(want[k] not in ('s', 'd') for k in gone): yield 'leaves out a value it must have: %r' % s
            if m.plural is None and gone and 'may-omit' not in m.flags: yield 'leaves out %%-value %s (add the flag may-omit if that is meant)' % gone
        for r, what in ((r'^\s*', 'spaces before'), (r'\s*$', 'spaces after')):
            if re.search(r, m.id).group() != re.search(r, s).group(): yield 'the %s differ' % what
        if sorted(re.findall(r'</?[a-z]+[^>]*>', m.id)) != sorted(re.findall(r'</?[a-z]+[^>]*>', s)): yield 'the <markup> differs'
        if '\0' in s: yield 'has a null'

def nplurals(header):
    m = re.search(r'nplurals\s*=\s*(\d+)', header[1]); return int(m.group(1)) if m else 2

def cmd_check(paths):
    bad = 0
    for p in paths:
        header, msgs = read_po(p); un = rev = fuzzy = 0
        for m in msgs:
            if not any(m.str): un += 1; continue
            if 'fuzzy' in m.flags: fuzzy += 1
            if any(c.strip() == '# unreviewed' for c in m.comments): rev += 1
            for w in problems(m, nplurals(header)): bad += 1; print('%s: %r: %s' % (p, m.id[:70], w))
        print('%s: %d texts, %d untranslated, %d to look at again (fuzzy), %d not yet read by a native speaker' % (p, len(msgs), un, fuzzy, rev))
    return 1 if bad else 0

def cmd_compile(po, mo):
    header, msgs = read_po(po); e = {b'': header[1].encode()}; bad = 0
    for m in msgs:
        if 'fuzzy' in m.flags or not m.str or not all(m.str): continue
        for w in problems(m, nplurals(header)): bad += 1; print('%s: %r: %s' % (po, m.id[:70], w), file=sys.stderr)
        k = (m.ctx + '\004' if m.ctx is not None else '') + m.id + ('\0' + m.plural if m.plural is not None else '')
        e[k.encode()] = '\0'.join(m.str).encode()
    if bad: return 1
    # Big-endian, as a G4 reads it (the C library takes either). Sorted by the bytes of the English up to the null.
    keys = sorted(e, key=lambda k: k.split(b'\0')[0]); n = len(keys)
    off = 28 + 16 * n; ids = b''; strs = b''; a = []; b = []
    for k in keys: a.append((len(k), off + len(ids))); ids += k + b'\0'
    off += len(ids)
    for k in keys: b.append((len(e[k]), off + len(strs))); strs += e[k] + b'\0'
    data = struct.pack('>7I', 0x950412de, 0, n, 28, 28 + 8 * n, 0, 0) + b''.join(struct.pack('>2I', *x) for x in a + b) + ids + strs
    os.makedirs(os.path.dirname(os.path.abspath(mo)), exist_ok=True)
    open(mo, 'wb').write(data)
    print('%s: %d texts, %d bytes' % (mo, n - 1, len(data)))
    return 0

def cmd_extract(pot, dirs):
    msgs = {}
    def add(ctx, id_, plural, ref, note=None, fmt=None):
        if not id_: return
        m = msgs.setdefault((ctx, id_), Msg(ctx, id_, plural))
        if plural is not None: m.plural = plural
        m.refs.append(ref)
        if note and note not in m.notes: m.notes.append(note)
        if (fmt if fmt is not None else bool(formats(id_))) and '% ' not in id_: m.flags.add('c-format')
    base = os.path.commonpath([os.path.abspath(d) for d in dirs]) if len(dirs) > 1 else os.path.dirname(os.path.abspath(dirs[0]))
    ref = lambda f, line: '%s:%d' % (os.path.relpath(os.path.abspath(f), base), line)
    for f in files(dirs):
        if os.path.basename(f) == 'g4tr.h': continue
        src = read(f); notes = {}
        for m in re.finditer(r'/\*\s*TR:\s*(.*?)\*/', src, re.S):
            notes[src.count('\n', 0, m.end()) + 1] = ' '.join(re.sub(r'\n\s*\*', ' ', m.group(1)).split())
        lits = [L for L in literals(src) if L.markname or L.menu]; i = 0
        while i < len(lits):
            L = lits[i]; note = notes.get(L.line) or notes.get(L.line - 1)
            if L.menu:
                t = re.sub(r'^[+{]', '', L.text)
                if t and t not in ('-', '=', '}') and L.text[0] != '=':
                    add(None, t, None, ref(f, L.line), fmt=False)
                    # (About, Hide and Quit NAME are made from the program's own name)
            elif L.markname in ('C_', 'P_') and L.markarg == 0 and i + 1 < len(lits):
                M = lits[i + 1]; i += 1
                if L.markname == 'C_': add(L.text, M.text, None, ref(f, L.line), note)
                else: add(None, L.text, M.text, ref(f, L.line), note, fmt=True)
            else: add(None, L.text, None, ref(f, L.line), note)
            i += 1
    for d in dirs:
        for r, ds, fs in os.walk(d) if os.path.isdir(d) else ():
            ds[:] = sorted(x for x in ds if x not in ('tests', 'test'))
            for f in sorted(fs):
                p = os.path.join(r, f)
                if f.endswith('.desktop'):
                    for n, l in enumerate(open(p, encoding='utf-8'), 1):
                        m = re.match(r'(Name|GenericName|Comment)=(.+)', l)
                        if m: add(None, m.group(2).strip(), None, ref(p, n), 'A program\'s name.' if m.group(1) == 'Name' else None, fmt=False)
                elif f == 'menu.conf':
                    for n, l in enumerate(open(p, encoding='utf-8'), 1):
                        m = re.match(r'\[(.+)\]|([^#=\s][^=]*)=', l)
                        if m: add(None, m.group(1) or m.group(2), None, ref(p, n), fmt=False)
                elif f.endswith('.policy'):
                    t = open(p, encoding='utf-8').read()
                    for m in re.finditer(r'<(?:message|description)>(.*?)</', t, re.S):
                        add(None, ' '.join(m.group(1).split()).replace('&amp;', '&'), None, ref(p, t.count('\n', 0, m.start()) + 1), fmt=False)
    out = sorted(msgs.values(), key=lambda m: (m.refs[0].split(':')[0], int(m.refs[0].split(':')[1])))
    write_po(pot, (['# G4 Linux: every text people read. Made by languages/g4tr.py extract; docs/languages.md says how to translate.'],
                    'Project-Id-Version: G4 Linux\nMIME-Version: 1.0\nContent-Type: text/plain; charset=UTF-8\nContent-Transfer-Encoding: 8bit\n'), out)
    print('%s: %d texts' % (pot, len(out)))

def cmd_merge(po, pot):
    _, new = read_po(pot)
    if not os.path.exists(po): sys.exit('%s: begin it with a header (docs/languages.md)' % po)
    header, old = read_po(po); had = {m.key: m for m in old}; used = set()
    for m in new:
        o = had.get(m.key)
        if o:
            used.add(m.key); m.str = o.str; m.comments = o.comments; m.flags |= o.flags & {'fuzzy', 'may-omit'}
            if (o.plural is None) != (m.plural is None): m.str = []
    write_po(po, header, new, [m for m in old if m.key not in used])
    print('%s: %d texts, %d kept, %d new, %d gone' % (po, len(new), len(used), len(new) - len(used), len(old) - len(used)))

def cmd_measure(dirs):
    uniq = {}
    for d in dirs:
        y = m = p = frag = df = 0
        for f in files([d]):
            src = read(f); p += len(PLURAL.findall(src)); df += len(re.findall(r'strftime|g_date_time_format', src))
            for L in literals(src):
                v = 'yes' if L.markname and L.markname != 'C_' or L.menu else verdict(L)
                if v == 'yes':
                    y += 1; uniq[L.text] = 1
                    if re.match(r'^\s*[a-z,.;]|^ ', L.text) or L.text.endswith(' '): frag += 1
                elif v == 'maybe': m += 1; uniq.setdefault(L.text, 0)
        print('%-28s texts %5d  words? %4d  plurals by hand %3d  fragments %3d  dates %3d' % (d, y, m, p, frag, df))
    print('different texts %d, words that may be %d, English words %d' % (sum(uniq.values()), sum(1 for v in uniq.values() if not v),
          sum(len(re.findall(r"[A-Za-z\u2019']+", t)) for t, v in uniq.items() if v)))

if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) < 2: sys.exit(__doc__)
    c, r = a[0], a[1:]
    if c == 'scan': sys.exit(cmd_scan(r))
    elif c == 'mark': cmd_mark(r[2:], r[1].split(',')) if r[0] == '--also' else cmd_mark(r)
    elif c == 'mark-all': cmd_mark_all(r[0], r[2].split(',') if len(r) > 2 else ())
    elif c == 'measure': cmd_measure(r)
    elif c == 'extract': cmd_extract(r[0], r[1:])
    elif c == 'merge': cmd_merge(r[0], r[1])
    elif c == 'compile': sys.exit(cmd_compile(r[0], r[1]))
    elif c == 'check': sys.exit(cmd_check(r))
    else: sys.exit(__doc__)
    sys.exit(1 if REFUSED else 0)
