#!/usr/bin/env python3
"""sponsors.json, for /thanks: who sponsors G4 Linux on GitHub and lets it be seen, the first one first. Needs gh, logged in.

GitHub is asked only for the public ones (includePrivate: false), so a private sponsor's name never gets here. Somebody who
has stopped stays: they helped. Somebody who turned private since goes, with the next run.

    python3 site/tasman/tools/sponsors.py
"""
import json
import os
import subprocess

ASK = """query($after: String) { organization(login: "G4-Linux") { sponsorshipsAsMaintainer(first: 100, after: $after, includePrivate: false,
  activeOnly: false, orderBy: {field: CREATED_AT, direction: ASC}) { pageInfo { hasNextPage endCursor }
  nodes { sponsorEntity { ... on User { login } ... on Organization { login } } } } } }"""
names, after = [], None
while True:
    said = subprocess.run(["gh", "api", "graphql", "-f", "query=" + ASK] + (["-f", "after=" + after] if after else []), check=True, capture_output=True, text=True).stdout
    page = json.loads(said)["data"]["organization"]["sponsorshipsAsMaintainer"]
    for n in page["nodes"]:
        login = (n["sponsorEntity"] or {}).get("login")
        if login and login not in names:
            names.append(login)
    if not page["pageInfo"]["hasNextPage"]:
        break
    after = page["pageInfo"]["endCursor"]
with open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "sponsors.json"), "w", encoding="utf-8") as f:
    f.write(json.dumps(names, indent=1) + "\n")
print("%d public sponsors" % len(names))
