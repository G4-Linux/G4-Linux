#!/usr/bin/env python3
"""sponsors.json: whether GitHub shows our sponsors' page to everyone yet (the site's buttons wait for that), and for /thanks who
sponsors G4 Linux there and lets it be seen, the first one first. Needs gh, logged in.

GitHub is asked only for the public ones (includePrivate: false), so a private sponsor's name never gets here. Somebody who
has stopped stays: they helped. Somebody who turned private since goes, with the next run.

    python3 site/tasman/tools/sponsors.py
"""
import json
import os
import subprocess
import urllib.error
import urllib.request

ASK = """query($after: String) { organization(login: "G4-Linux") { sponsorshipsAsMaintainer(first: 100, after: $after, includePrivate: false,
  activeOnly: false, orderBy: {field: CREATED_AT, direction: ASC}) { pageInfo { hasNextPage endCursor }
  nodes { sponsorEntity { ... on User { login } ... on Organization { login } } } } } }"""


class Stay(urllib.request.HTTPRedirectHandler):
    """(before it's approved, GitHub sends whoever asks for it on to the organization's own page)"""
    def redirect_request(self, *a):
        return None


try:
    with urllib.request.build_opener(Stay).open(urllib.request.Request("https://github.com/sponsors/G4-Linux", headers={"User-Agent": "Mozilla/5.0"}), timeout=20) as r:
        open_now = r.status == 200
except urllib.error.HTTPError as e:
    if e.code not in (301, 302, 303, 307, 308, 404):
        raise
    open_now = False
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
    f.write(json.dumps({"open": open_now, "names": names}, indent=1) + "\n")
print("the page on GitHub is %s; %d public sponsors" % ("open" if open_now else "not open yet", len(names)))
