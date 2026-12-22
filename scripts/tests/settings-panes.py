#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""System Settings' panes are the same everywhere they're named (anywhere with Python; nothing is built):

  scripts/tests/settings-panes.py

Search (shell/search.h) knows every pane, by the same name, words, icon and colour as System Settings; and the panes that
the shell, the other programs and the guide's pages open are ones there are."""
import os, re, sys

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../.."))
bad = 0


def ok(what, wrong):
    global bad
    print(f"   {'FAILED' if wrong else 'ok'}: {what}{': ' + '; '.join(wrong) if wrong else ''}")
    bad |= bool(wrong)


def table(path, first):
    text = open(path, encoding="utf-8").read().split(first, 1)[1].split("\n};", 1)[0]
    text = re.sub(r'N_\(("[^"]*")\)', r"\1", re.sub(r"\s+", " ", text))
    return {r[0]: r[1:] for r in re.findall(r'\{"([a-z]+)", "([^"]+)", "([a-z0-9-]+)", ([.\d]+), ([.\d]+), ([.\d]+), "([^"]+)"', text)}


panes, search = table("apps/settings/main.c", "Pane panes[] = {"), table("shell/search.h", "sr_panes[] = {")
print("== Search, and System Settings' own list")
ok(f"Search has all {len(panes)} panes", [f"not {panes[i][0]}" for i in panes if i not in search] or ["none read"] * (len(panes) < 10))
ok("each as Settings has it, in its order", [f"{i} isn't" for i in search if search[i] != panes.get(i)] or ["another order"] * (list(search) != [i for i in panes if i in search]))
print("== Who opens one")
opened = {}
for top in "apps", "shell", "branding":
    for folder, _, files in os.walk(top):
        for f in files:
            if f.endswith((".c", ".h", ".md", ".conf", ".desktop", ".py", ".sh")):
                text = open(os.path.join(folder, f), encoding="utf-8", errors="replace").read()
                for pane in re.findall(r'g4-settings(?:"\)?,)? "?--pane"?,? "?([a-z]+)|\]\(settings:([a-z]+)', text):
                    opened.setdefault(pane[0] or pane[1], os.path.join(folder, f))
ok(f"{len(opened)} panes are opened from elsewhere, and exist", [f"{p} ({f})" for p, f in opened.items() if p not in panes] or ["none found"] * (len(opened) < 5))
print("PANES: " + ("FAILED" if bad else "passed"))
sys.exit(bad)
