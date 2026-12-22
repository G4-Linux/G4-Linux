#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Is another company's mark left in the finished icons? marks.py WHITESUR-FOLDER ROOT   (WhiteSur as downloaded; ROOT holds usr/share)

install.py replaces them by its rules; this looks at the result instead, every file of it. Each picture of WhiteSur's that shows
such a mark is looked for by its shapes (whatever its name or colours are now), in every theme. Also: no links to nothing, no
empty pictures. Ends with an error if anything is found."""
import hashlib, os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from names import general, mark
ws, root = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
# WhiteSur's pictures that were drawn after another company's own, by name; a / at the end is a whole folder. (The feed
# sign, rss, is everybody's. Its pictures of other people's programs aren't here: they show for that program only.)
MARKED = """mimes/scalable/ mimes/16/ mimes/22/ mimes/24/
 apps/scalable/system-file-manager apps/scalable/web-browser apps/scalable/safari apps/scalable/mail-client apps/scalable/internet-mail apps/scalable/multimedia-photo-manager
 apps/scalable/system-software-install apps/scalable/softwarecenter apps/scalable/system-software-update apps/scalable/view-app-grid apps/scalable/preferences-system apps/scalable/preferences-desktop-icons
 apps/scalable/preferences-desktop-peripherals apps/scalable/calendar apps/scalable/gnome-music apps/scalable/gnome-books apps/scalable/gnome-maps apps/scalable/org.gnome.Podcasts apps/scalable/accessories-camera apps/scalable/terminal apps/scalable/addressbook
 apps/scalable/accessories-document-viewer apps/scalable/org.gnome.Totem apps/scalable/icloud apps/scalable/org.gnome.World.Secrets apps/scalable/org.gnome.PasswordSafe apps/scalable/indicator-weather
 apps/22/applications-graphics apps/22/applications-java apps/22/applications-multimedia apps/22/applications-accessories apps/22/preferences-desktop-navigation apps/22/preferences-desktop-wallpaper
 categories/32/applications-graphics categories/32/applications-java categories/32/applications-multimedia preferences/32/preferences-desktop-wallpaper preferences/32/preferences-desktop-navigation
 places/16/folder-mac places/16/folder-templates places/22/folder-templates places/24/folder-templates places/symbolic/folder-templates-symbolic apps/symbolic/software-store-symbolic""".split()
PATHS = "0.55189-0.68713", "M36.341 21.981c1.017-1.266", "M31.35 48.268"      # Apple's logo as WhiteSur draws it, three times
def shape(path):                            # a drawing without its colours, ids and spaces
    s = open(path, errors="replace").read()
    s = re.sub(r"<!--.*?-->|<metadata.*?</metadata>|<title>.*?</title>", "", s, flags=re.S); s = re.sub(r"#[0-9a-fA-F]{3,8}\b|\s+", "", s)
    return hashlib.sha256(s.encode()).hexdigest()
marked = {}; missing = []
for m in MARKED:
    d = os.path.join(ws, "src", m)
    found = [os.path.join(d, f) for f in os.listdir(d) if f.endswith(".svg")] if m.endswith("/") and os.path.isdir(d) else []
    if not m.endswith("/"):                 # (a name may be a link, in links/)
        p = next((p for p in (os.path.join(ws, b, m + ".svg") for b in ("src", "links")) if os.path.lexists(p)), None)
        for _ in range(8):
            if not p or not os.path.islink(p): break
            t = os.path.normpath(os.path.join(os.path.dirname(p), os.readlink(p)))
            rel = os.path.relpath(t, ws).split(os.sep, 1)[1]
            p = next((q for q in (os.path.join(ws, b, rel) for b in ("src", "links")) if os.path.lexists(q)), None)
        if p and os.path.isfile(p): found = [p]
    if not found: missing.append(m)
    for p in found:
        if os.path.basename(p) != "rss.svg": marked.setdefault(shape(p), os.path.relpath(p, ws))
bad = []; svgs = pngs = links = 0
for d, _, fs in os.walk(root + "/usr/share"):
    for f in fs:
        p = os.path.join(d, f); r = os.path.relpath(p, root + "/usr/share")
        if r.startswith("icons/WhiteSur"):   # a name that is a program's or a company's
            ctx = r.split("/")[2].split("@")[0]; n = f.rsplit(".", 1)[0].removesuffix(".symbolic")
            if f.endswith((".svg", ".png")) and (not general(n) if ctx in ("apps", "preferences", "categories") else ctx != "mimes" and mark(n)): bad.append(f"{r}: a name of someone else's")
        if os.path.islink(p):
            links += 1
            if not os.path.exists(p): bad.append(f"{r}: a link to nothing")
            continue
        if not os.path.getsize(p): bad.append(f"{r}: empty")
        if f.endswith(".png"): pngs += 1
        if not f.endswith(".svg"): continue
        svgs += 1; s = open(p, errors="replace").read()
        if any(l in s for l in PATHS): bad.append(f"{r}: Apple's logo")
        if (o := marked.get(shape(p))): bad.append(f"{r}: is WhiteSur's {o}")
if missing: print("marks.py: not in this WhiteSur, so not looked for:", *missing)
if len(marked) < 100 or svgs < 5000: sys.exit(f"marks.py: too little to go by ({len(marked)} marked pictures, {svgs} drawings)")
if bad: sys.exit("marks.py: in the finished icons:\n  " + "\n  ".join(bad[:60]) + f"\n{len(bad)} in all")
print(f"The finished icons: {svgs} drawings, {pngs} pictures and {links} links, none of them one of {len(marked)} marked pictures")
