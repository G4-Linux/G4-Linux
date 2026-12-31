#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What each app of the App Store is called once it's installed. Its launcher in Applications is named after Name= in
its package's entry, and Launchpad, the Dock, Search and the menu bar go by that. (GIMP would have been "GNU Image
Manipulation Program" there.) For each app in shell/store.conf with a binary package, the real g4-applications-sync
looks at what installing it brings to the disc's Applications, and this compares:
  - an app has one launcher there, no more and no less (what's an app of the App Store itself, such as ScummVM with a
    game for it, is only listed);
  - its name and the App Store's have a word in common, or one is in the other, in each of G4 Linux's languages;
  - no other package's launcher has the same name: only one of the two would be there;
  - a game isn't among the Utilities;
  - own= in the list, the app's own icon, is the launcher's, and the icon that names is there.
What isn't so and is known is in store-names.txt, with the reason: a new one fails, and so does a line there that's
no longer true. Names that differ but have something in common are only listed.
  bin/forge run scripts/tests/store-names.py [--entries FILE]     FILE: what store-needed-check.sh has written down
  VERBOSE=1   also says each app's name, icon and command
Needs the binary packages and the disc's image, as store-needed-check.sh does. The disc's own apps are left out."""
import concurrent.futures, glob, json, os, re, shutil, subprocess, sys, tempfile, unicodedata

here = os.path.dirname(os.path.abspath(__file__)); root = os.path.dirname(os.path.dirname(here))
work = os.environ.get("WORK", os.path.expanduser("~/work")); image = os.environ.get("G4_IMAGE", work + "/image-root")
conf = os.environ.get("G4_STORE_CONF", root + "/shell/store.conf"); known_file = os.environ.get("G4_STORE_NAMES", here + "/store-names.txt")
if not os.path.isdir(image + "/Applications"):
    sys.exit(print(f"SKIPPED, nothing tested: no disc image at {image}") or 77)
top = tempfile.TemporaryDirectory(); T = top.name
if sys.argv[1:2] == ["--entries"]:
    written = sys.argv[2]
else:
    written = T + "/entries.json"       # (what else it finds is its own test's business)
    subprocess.run([here + "/store-needed-check.sh"], env=dict(os.environ, G4_STORE_ENTRIES=written), stdout=subprocess.DEVNULL)
    if not os.path.exists(written):
        sys.exit(print("FAIL  store-needed-check.sh wrote nothing down") or 2)

def keys(text, group):
    """the lines KEY=VALUE of a file's [group], the first of each key"""
    out, now = {}, None
    for line in text.splitlines():
        if re.match(r"\[.*\]\s*$", line): now = line.strip()[1:-1]
        elif now == group and "=" in line and line[0] != "#": out.setdefault(line.split("=", 1)[0].strip(), line.split("=", 1)[1].strip())
    return out
store = {n: keys(open(conf).read(), n) for n in re.findall(r"^\[(.*)\]$", open(conf).read(), re.M)}

def plain(name):
    return re.sub(r"[^a-z0-9]+", " ", "".join(c for c in unicodedata.normalize("NFKD", name.lower()) if not unicodedata.combining(c))).strip()
def related(a, b):
    """whether two names have a word in common (one that says something), or one is in the other"""
    a, b = plain(a), plain(b); x, y = a.replace(" ", ""), b.replace(" ", "")
    dull = {"the", "of", "and", "for", "game", "player", "editor", "viewer", "manager", "a", "an", "in", "to", "gnu", "linux", "g4", "mac"}
    return bool(set(a.split()) & set(b.split()) - dull) or min(len(x), len(y)) > 2 and (x in y or y in x)

def launchers(n, a):
    """what g4-applications-sync makes of the app: [(the launcher's name, whether it's in Utilities, its keys, its package)]"""
    t = f"{T}/{n}"
    for d in ("/Applications", "/usr/share/applications", "/var/lib/g4linux"):
        shutil.copytree(image + d, t + d, symlinks=True, ignore=shutil.ignore_patterns("*.same", "backup"), dirs_exist_ok=True)
    out, before = [], set(glob.glob(t + "/Applications/**/*.desktop", recursive=True))
    for path, (package, text) in a["entries"].items():
        if path.startswith(("/usr/share/applications/", "/Applications/")):
            with open(t + path, "w") as f: f.write(text)
    subprocess.run(["sh", root + "/branding/system/g4-applications-sync"], env=dict(os.environ, G4_ROOT=t), stdout=subprocess.DEVNULL, check=True)
    for path in sorted(set(glob.glob(t + "/Applications/**/*.desktop", recursive=True)) - before):
        text, dest = open(path).read(), path[len(t + "/Applications/"):-len(".desktop")]
        out.append((dest.removeprefix("Utilities/"), dest.startswith("Utilities/"), keys(text, "Desktop Entry"),
                    next((p for p, x in a["entries"].values() if x == text), "")))
    shutil.rmtree(t)
    return out

def icon_there(icon, a):
    names = {os.path.splitext(os.path.basename(p))[0] for p in a["icons"]}
    return icon in names or os.path.splitext(os.path.basename(icon))[0] in names or any(
        glob.glob(f"{image}/usr/share/{d}/{glob.escape(icon)}.*") for d in ("icons/*/*/apps", "icons/*/*/*", "icons/*/apps/*", "pixmaps"))

known = {}
for line in open(known_file):
    if line.strip() and line[0] != "#":
        app, what, why = (x.strip() for x in line.split("|", 2)); known[app, what] = why
everything = json.load(open(written)); apps = [a for a in everything if not a["on the disc"] and a["package"]]
faults, differ, along, shown, same, at = [], [], [], [], 0, {}
with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
    found = list(pool.map(lambda x: launchers(*x), enumerate(apps)))
for a, got in zip(apps, found):
    app, s, others = a["app"], store[a["app"]], {n for n, x in store.items() if x.get("package") != store[a["app"]].get("package")}
    opens = [os.path.basename(w) for w in s.get("open", "").split()]
    # its own launcher: the one of the same name; else one with a name like it, best the one that starts what the App Store's Open does
    mine = min((g for g in got if related(app, g[0])), default=None,
               key=lambda g: (g[0] != app, g[2].get("Exec", "").split()[:len(opens)] != opens, opens[:1] != g[2].get("Exec", "").split()[:1], g[0]))
    if not got:
        left = sorted({keys(t, "Desktop Entry").get("Name", "?") for p, t in a["entries"].values()})
        faults.append((app, "no launcher", "there's nothing of it in Applications" + (" (left out: " + ", ".join(left) + ")" if left else "")))
        continue
    if not mine:
        faults.append((app, "called " + ", ".join(sorted(g[0] for g in got)), "the two have nothing in common"))
    for g in got:
        n, util, k, package = g
        at.setdefault(n, {}).setdefault(package, app)
        if util and s.get("category") == "Games": faults.append((app, "in Utilities", f"it's a game (Categories={k.get('Categories')})"))
        if g is mine or not mine: continue
        if n in store and (n in others or store[n].get("shares") or store[app].get("shares")): along.append(f"{app}: {n}")
        else: faults.append((app, "also " + n, f"a second launcher{', of ' + package if package != a['package'] else ''}: {k.get('Exec')}"))
    if not mine: continue
    n, util, k, package = mine
    if n == app: same += 1
    else: differ.append(f"{app}: {n}")
    for l in ("de", "fr", "es", "it", "nl", "pt", "pt_BR", "ja", "en_GB", "en_CA"):
        there = k.get(f"Name[{l}]", n)      # (one in another script can't be compared: Japanese has its own letters for Tux Paint)
        if there != n and not re.search("[\u3040-\u9fff]", there) and not related(app, there): faults.append((app, f"called {there} in {l}", "nothing in common with the App Store's name"))
    if s.get("own") and s["own"] != k.get("Icon"): faults.append((app, "own=" + s["own"], f"its launcher's icon is {k.get('Icon')}"))
    if not k.get("Icon") or not icon_there(k["Icon"], a): faults.append((app, f"icon {k.get('Icon')}", "no such icon comes with it or is on the disc"))
    if k.get("Icon", "").startswith("applications-"): faults.append((app, "icon " + k["Icon"], "that's any app's, not its own"))
    shown.append(f"{app}: \"{n}\" in {'Utilities' if util else 'Applications'}, icon {k.get('Icon')}, {k.get('Exec')}")
for n, by in sorted(at.items()):
    for app in list(by.values())[1:]: faults.append((app, "the same name " + n, f"{' and '.join(by)} both have it: only one of them gets a launcher"))
new = 0
for app, what, why in faults:
    if (app, what) in known: print(f"known [{app}] {what}: {why}. {known[app, what]}")
    else: new += 1; print(f"FAIL  [{app}] {what}: {why}")
for app, what in sorted(set(known) - {(a, w) for a, w, _ in faults}):
    new += 1; print(f"FAIL  [{app}] {what}: that isn't so any more, so the line in store-names.txt goes")
if os.environ.get("VERBOSE"): print(*("      " + x for x in shown), sep="\n")
print(f"      brings another app of the App Store along ({len(along)}): " + "; ".join(along))
print(f"      called a little differently ({len(differ)}): " + "; ".join(differ))
print(f"{len(apps)} apps that aren't on the disc: {same} have the App Store's name in Applications, {len(differ)} one like it; {len(set((a, w) for a, w, _ in faults) & set(known))} known, {new} new")
sys.exit(1 if new else 0)
