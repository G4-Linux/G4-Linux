#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A made-up language for tests: every word of an app in [brackets], so that a test run in it shows whatever
still goes by the English words.

    app-brackets.py WORDS.pot XX.po     (WORDS.pot from languages/g4tr.py extract; then its compile makes the .mo)
"""
import re
import sys


def text(entry, key):
    m = re.search(r'^%s ((?:".*"\n?)+)' % re.escape(key), entry, re.M)
    return "".join(re.findall(r'"(.*)"', m.group(1))) if m else None


def bracketed(s):
    return re.sub(r"^( *)(.*?)( *)$", r"\1[\2]\3", s)


def words(entry):
    one, many, ctx = text(entry, "msgid"), text(entry, "msgid_plural"), text(entry, "msgctxt")
    if not one or "\\n" in one:
        return ""
    out = 'msgctxt "%s"\n' % ctx if ctx else ""
    if many:
        return out + 'msgid "%s"\nmsgid_plural "%s"\nmsgstr[0] "%s"\nmsgstr[1] "%s"\n' % (one, many, bracketed(one), bracketed(many))
    return out + 'msgid "%s"\nmsgstr "%s"\n' % (one, bracketed(one))


head = ('msgid ""\nmsgstr ""\n"Language: en\\n"\n"Content-Type: text/plain; charset=UTF-8\\n"\n'
        '"Plural-Forms: nplurals=2; plural=n != 1;\\n"\n')
entries = re.split(r"\n\n+", open(sys.argv[1], encoding="utf-8").read())[1:]
plain = ["\n".join(line for line in e.split("\n") if not line.startswith("#")) + "\n" for e in entries]
with open(sys.argv[2], "w", encoding="utf-8") as f:
    f.write("\n".join([head] + [w for w in map(words, plain) if w]))
