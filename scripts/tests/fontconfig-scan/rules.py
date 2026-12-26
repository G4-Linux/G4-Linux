#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""rules.py OLD NEW: are the rules in what fontconfig says with FC_DEBUG=4 the same, in the same order, file by file? The old one also says when it adds
a rule that says nothing by itself (the place of an alias); those are left out."""
import re
import sys


def rules(name):
    lists, rule = {}, None
    for line in open(name, errors="replace"):
        m = re.match(r"Add Rule\(kind:(\d+), name: (.*?)\) ?(.*)", line)
        if m:
            rule = [m[3]]
            lists.setdefault((int(m[1]), m[2]), []).append(rule)
        elif rule is not None and line.strip():
            rule.append(line.rstrip())
        else:
            rule = None
    said = {k: [tuple(r) for r in v if "".join(r).strip()] for k, v in lists.items()}
    return {k: v for k, v in said.items() if v}


old, new = rules(sys.argv[1]), rules(sys.argv[2])
kinds = [[sum(len(v) for k, v in x.items() if k[0] == i) for i in range(3)] for x in (old, new)]
wrong = [k for k in sorted(set(old) | set(new)) if old.get(k) != new.get(k)]
for k in wrong:
    print("DIFFERENT:", k, len(old.get(k, [])), len(new.get(k, [])))
print(f"{sum(kinds[1])} rules in {len(new)} lists ({kinds[1][0]} for questions, {kinds[1][1]} for fonts found, {kinds[1][2]} for files): the same in the same order"
      if not wrong else f"{len(wrong)} lists differ: {kinds[0]} {kinds[1]}")
sys.exit(1 if wrong or not kinds[1][2] else 0)
