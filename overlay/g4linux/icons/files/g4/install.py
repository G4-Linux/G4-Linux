#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""G4 Linux's icons into a system: install.py SVGS SHARE [JOBS]   (SVGS from draw.py; SHARE is .../usr/share, with icons/WhiteSur in it)

 icons/G4-Set               our apps, file types, devices and alerts, as pictures at 16 to 128 pixels
 icons/G4-Accent-ID         Files, the folders and the Trash in each accent (Settings, General)
 icons/G4-Tint-ID           our apps in shades of the accent (Tint app icons)
 icons/G4[-Dark]-ID[-apps]  the themes g4-settingsd chooses between: only an index each, of what comes first
 g4linux/icons/{dock,accent/ID,tint/ID}  the 128-pixel ones as g4-shell asks for them (links)
And WhiteSur's own pictures of all these become ours, so that no look-alike is left on the disc: stops if one is."""
import hashlib, os, re, shutil, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from names import general, mark
svgs, share, jobs = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), int(sys.argv[3]) if len(sys.argv) > 3 else 4
icons, ws = share + "/icons", share + "/icons/WhiteSur"
ACC = sorted(os.listdir(svgs + "/accent")); SIZES = {16: (16, 16), 24: (17, 24), 32: (25, 32), 48: (33, 48), 64: (49, 64), 128: (65, 512)}
stop = lambda m: sys.exit("g4 icons: " + m)

# Our apps, and the names they go by besides g4-NAME (every name WhiteSur links to those follows).
APPS = {"files": "system-file-manager file-manager", "launchpad": "view-app-grid applications-all applications-other", "browser": "web-browser safari preferences-desktop-navigation applications-internet applications-webapps applications-webbrowsers", "mail": "mail-client internet-mail",
 "calendar": "calendar google-calendar", "photos": "multimedia-photo-manager shotwell", "terminal": "terminal utilities-terminal utilities-terminal_su org.gnome.Ptyxis org.gnome.Terminal.Preferences xterm",
 "music": "gnome-music", "videos": "applications-multimedia", "store": "system-software-install softwarecenter softwarecenter-debian softwarecenter-ubuntu software-properties applications-featured", "update": "system-software-update",
 "settings": "preferences-system applications-system application-default-icon preferences-desktop-icons indicator-cpufreq", "activity": "utilities-system-monitor org.gnome.PowerStats", "archives": "file-roller", "backups": "deja-dup preferences-system-backup", "benchmark": "",
 "books": "gnome-books", "calculator": "calc accessories-calculator gnome-calculator pacalculator", "console": "logview preferences-log", "contacts": "addressbook", "dictionary": "accessories-dictionary applications-education applications-education-language applications-languages",
 "diskutil": "gnome-disks baobab", "editor": "accessories-text-editor text-editor gnome-documents applications-office", "fontbook": "fonts applications-fonts", "install": "", "mixer": "multimedia-volume-control", "notes": "org.gnome.World.Notejot", "passwords": "dialog-password keyring-manager",
 "pictures": "eog org.gnome.Loupe preferences-desktop-wallpaper applications-graphics", "program": "app-icon-preview icon-preview-app icon-library applications-java", "reminders": "basket gnome-todo", "stickies": "tomboy", "torrents": "", "voicememos": "gnome-sound-recorder", "wifi": "network-wireless", "help": "help help-browser", "guide": "", "radio": "", "lathe": "", "podcasts": "org.gnome.Podcasts gnome-podcasts accessories-podcast", "clock": "gnome-clocks preferences-system-time", "maps": "gnome-maps", "camera": "accessories-camera cheese", "scan": "", "msx-games": "",
 # The App Store's kinds (store.conf's kind=), and the menus' categories.
 "genre-arcade": "applications-games", "genre-tool": "applications-utilities applications-engineering applications-development applications-accessories applications-interfacedesign applications-electronics applications-science", **{"genre-" + g: "" for g in "puzzle board cards shooter racing platform strategy adventure emulator".split()}}
ALSO = {"editor": ["g4-text"], "archives": ["g4-archive"], "pictures": [], "msx-games": ["msx-games"]}
ACCENT_APPS = {"files"}
STATUS = {"dialog-information": "alert-information", "dialog-question": "alert-question", "dialog-warning": "alert-warning", "dialog-error": "alert-error"}
# Folders: WhiteSur's kinds, by ours; any other is the plain folder.
FOLDERS = {"documents": "documents txt notes language library", "download": "download torrent", "pictures": "images design drawing paint", "music": "music podcast", "videos": "videos", "public": "public", "templates": "templates",
 "recent": "temp log activities", "remote": "html cloud gdrive dropbox", "development": "development code script git github java projects build docker database godot", "games": "games steam", "mail": "mail", "locked": "locked encrypted root sign important",
 "bookmark": "bookmark", "applications": "appimage flatpak snap deb rpm extension wine windows vbox android mac"}
COLOURS = {"green": "green", "grey": "graphite", "orange": "orange", "pink": "pink", "purple": "purple", "red": "red", "yellow": "yellow", "black": "graphite", "brown": "orange", "blue": "blue", "cyan": "blue"}
def folder(n):
    m = re.match(r"(green|grey|orange|pink|purple|red|yellow)-(.*)", n); acc = None
    if m: acc, n = COLOURS[m[1]], m[2]
    if n.startswith("user-trash"): return acc, "trash-full" if "full" in n else "trash"
    if n == "user-home": return acc, "folder-home"
    if n == "user-desktop": return acc, "folder-desktop"
    if not n.startswith("folder"): return None
    k = n[7:]
    if k in COLOURS: return COLOURS[k], "folder"
    if k == "open": return acc, "folder-open"
    if k == "trash": return acc, "trash"
    return acc, next(("folder-" + o for o, w in FOLDERS.items() if k in w.split()), "folder")
DEVICES = {"harddisk": r"drive-harddisk|drive-multi|drive-partition", "usbdisk": r"device-harddisk-usb|drive-removable-media$", "stick": r"drive-removable-media-usb|flashkey", "opticaldrive": r"drive-optical", "disc-audio": r"media-cdrom-audio", "disc-video": r"media-dvd", "disc-write": r"media-write",
 "disc-blank": r"media-cdr$", "disc": r"media-optical", "card": r"gnome-dev-media", "printer": r"printer", "scanner": r"scanner", "headphones": r"audio-headphones", "speakers": r"audio-speakers", "microphone": r"audio-input-microphone", "chip": r"cpu", "memory": r"memory", "netcard": r"audio-card|network-card",
 "camera": r"camera-photo", "camcorder": r"camera-video", "webcam": r"camera-web", "laptop": r"computer-laptop", "display": r"computer$|video-display", "tv": r"video-television", "remote": r"input-tvremote", "phone": r"phone|input-dialpad", "tablet": r"tablet|input-touchscreen", "player": r"multimedia-player", "mouse": r"input-mouse",
 "keyboard": r"input-keyboard", "touchpad": r"input-touchpad", "gamepad": r"input-gaming", "basestation": r"network-wireless", "network": r"network_fs|network-workgroup", "socket": r"network-rj", "modem": r"network-modem", "battery": r"battery", "bluetooth": r"bluetooth", "sim": r"auth-sim"}
# File types: the first that fits.
KINDS = [("archive", r"appimage|appx|msix|x-msi$|x-jar$|x-compress(ed)?$|cpio|x-lh[az]|7z|x-cb[7artz]$|xdgapp|x-asar|java-archive"),
 ("disc", r"disk-?image|disk-format|disc-image|x-iso$|compressed-iso|x-cda$|x-cue$|x-img$|efi\.img|squashfs|audio-cd|brasero|x-k3b|x-content-(audio|video)|media-optical"),
 ("key", r"pkcs|pkix|keepass|kwallet|keystore|signature|kleopatra"), ("program", r"-rom(48)?$|\.rom$|class-file|x-core$|x-bin$|bytecode"),
 ("document", r"wordprocess|sun\.xml\.(writer|wordperfect)|stardivision\.writer|-rtf|mswrite|x-lyx|markdown|texinfo|freeplane"),
 ("sheet", r"sun\.xml\.calc|stardivision\.cal|csv|tab-separated|gnumeric|gunmeric|x-dbf"), ("slides", r"sun\.xml\.impress|stardivision\.impress|kpresenter"),
 ("vector", r"sun\.xml\.draw|dxf|acad|clariscad|corel|x-dia-|xfig|karbon|kontour"), ("audio", r"mpegurl|m3u|-ram$|shorten|rn-realmedia|lmms|ardour|audacity|jokosher|music-"),
 ("video", r"matroska|ms-asf|ms-wpl|-mxf|mplayer|subviewer|microdvd|mpsub|x-ssa$"), ("image", r"krita|-fits"), ("web", r"mswinurl|torrent|x-nzb|metalink"),
 ("code", r"-awk|x-m4$|cmake|linguist|glade|gtk-builder|gambas(3|server)|-patch$|bsdiff|python|text-c$|c-sharp|csharp|fortran|text-tcl|text-r$"),
 ("archive", r"x-xz|x-zoo|stuffit|-shar$|-zstd$|-zlib$|x-pak$|-container$"), ("disc", r"^(blank-)?cd$|qemu-disk|quemu-disk|vdi-disk|vmware|nero-linux"), ("key", r"x509|pem-file|spkac|encrypted$|decrypted$"),
 ("script", r"-php$|powershell"), ("sheet", r"ms-project|lotus-1|kspread|quattropro|siag|qtiplot|spss"), ("slides", r"magicpoint"), ("program", r"^exec$|exe-thumbnailer"), ("data", r"^binary$|-xsd$|rdata"),
 ("text", r"^authors$|^contents2$|zerosize"), ("image", r"^gif$|-wmf$"), ("vector", r"^(draw|cad)$|autocad|x-uml|x-tgif"), ("book", r"^book$|sony-bbeb|winhlp"), ("video", r"^divx$|x-sami"), ("audio", r"musescore|rosegarden"),
 ("document", r"^gddoc$|x-xoj|aportisdoc|troff-man"), ("calendar", r"kde\.alarm|kplato|kde\.plan|x-planner"), ("web", r"-gpx$|google-earth|-xbel$|-maff$|wmlc$"),
 ("text", r"text-x-(log|nfo|todo|credits|generic|plain|bak|copying|readme|authors|changelog)"), ("pdf", r"dvi$"), ("sheet", r"sheet|excel|gdsheet|table-template|kexi"), ("slides", r"presentation|powerpoint|slides"), ("pdf", r"pdf|postscript|djvu|bzdvi|gzpost"), ("calendar", r"calendar"), ("contact", r"addressbook|contact|application-users|vcard"), ("mail", r"rfc822|message|outlook|mbox"),
 ("book", r"epub|ebook|fictionbook|chm|htmlhelp"), ("key", r"pgp|certificate|pem-key|openvpn"), ("font", r"font"), ("disc", r"cd-image|\.iso|virtualbox|ovf|vmdk|wim|macbinary"), ("video", r"video|flash|subrip|srt|kdenlive"), ("audio", r"audio|ogg|clementine|podcast|midi|playlist"),
 ("vector", r"svg|vector|illustrator|drawing|gddraw|dwg|dgn|visio|blender|xopp"), ("image", r"image|photoshop|dicom"), ("archive", r"tar|zip|rar|archive|package|deb|rpm|lz|arj|ace|-ar$|-arc|thz|xar|snap|flatpak|appimage|apk|cab|tzo|pkpass|install"), ("web", r"html|web|css|rss|link|wiki"),
 ("data", r"sql|database|ms-access|root|osm|marble|geogebra|labplot|hex|octet|json|toml|yaml|xml"), ("code", r"text-x-|text-rust|dockerfile|javascript|typescript|coffeescript|gdscript|gdshader|java|godot|designer|code-workspace|qml|qt\.|emacs|scala|perl|ruby"), ("script", r"script|bat$"),
 ("program", r"executable|msdownload|dos|sharedlib|object|wine|software|system-component|desktop|addon|extension|plugin|driver|firmware|renderdoc"), ("settings", r"theme|configuration|resource|remote-connection"),
 ("document", r"word|office|document|richtext|markdown|tex|note|publisher|infopath|scribus|typst|abiword|opendocument"), ("text", r"text|ascii|less|info|readme"), ("blank", r"")]
FORCE = {"text-x-generic": "text", "text-x-readme": "text", "text-x-copying": "text", "text-x-authors": "text", "text-x-changelog": "text", "text-x-install": "text", "text-x-preview": "text", "text-x-script": "script", "text-x-tex": "document", "text-x-typst": "document", "text-x-hex": "data", "text-x-sql": "data",
 "x-office-document": "document", "libreoffice-oasis-text": "document", "application-document": "document", "unknown": "blank", "application-blank": "blank", "application-x-java-archive": "archive", "application-x-ms-shortcut": "program", "inode-symlink": "blank", "text-x-rpm-spec": "code", "text-x-gettext-translation": "code"}
kind = lambda n: "file-" + (FORCE.get(n) or next(k for k, r in KINDS if re.search(r, n)))

real = lambda p: os.path.realpath(p)
sha = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest()
files = lambda d: sorted(f for f in (os.listdir(d) if os.path.isdir(d) else []) if f.endswith(".svg"))
def src(group, name, size):                 # our drawing for a size: its own at 16 to 32
    small = 16 if size <= 18 else 24 if size <= 26 else 32 if size <= 32 else 0
    return f"{svgs}/{group}/{name}{'-' + str(small) if small else ''}.svg"

# 1. What each name of WhiteSur's is to show: name -> (group, our picture). In four of its folders; links follow what they lead to.
want = {"apps": {}, "places": {}, "devices": {}, "mimes": {}}
target = {}                                 # (context, a picture's name) -> ours
for ours, names in APPS.items():
    for n in names.split():
        p = f"{ws}/apps/scalable/{n}.svg"
        if os.path.exists(p) and f"{ws}/" in real(p): target["apps", os.path.basename(real(p))[:-4]] = ("accent/blue" if ours in ACCENT_APPS else "set", ours)
for f in files(ws + "/places/scalable"):
    if not os.path.islink(f"{ws}/places/scalable/{f}") and (r := folder(f[:-4])): target["places", f[:-4]] = ("accent/" + (r[0] or "blue"), r[1])
for f in files(ws + "/devices/scalable"):
    if not os.path.islink(f"{ws}/devices/scalable/{f}"):
        k = next((k for k, r in DEVICES.items() if re.search(r, f[:-4])), None) or stop(f"no drawing for the device {f}")
        target["devices", f[:-4]] = ("things", "dev-" + k)
for f in files(ws + "/mimes/scalable"):
    if not os.path.islink(f"{ws}/mimes/scalable/{f}"): target["mimes", f[:-4]] = ("things", kind(f[:-4]))
target["apps", "preferences-desktop-peripherals"] = ("things", "dev-mouse")      # (Apple's mouse, with its logo)
target["apps", "accessories-document-viewer"] = ("things", "file-pdf")         # (Adobe's mark)
for ctx in want:
    d = f"{ws}/{ctx}/scalable"
    for f in files(d):
        t = real(f"{d}/{f}"); tc = os.path.relpath(t, ws).split("/")[0]
        if os.path.exists(t) and (o := target.get((tc, os.path.basename(t)[:-4]))): want[ctx][f[:-4]] = o
for ours in APPS:
    for n in ["g4-" + ours] + ALSO.get(ours, []):
        want["apps"][n] = ("accent/blue" if ours in ACCENT_APPS else "set", ours)
want["places"].update({n: ("accent/blue", o) for n, o in {"folder-applications": "folder-applications", "folder-saved-search": "folder-search", "folder-recent": "folder-recent", "folder-remote": "folder-remote", "folder-home": "folder-home", "folder-development": "folder-development"}.items()})
want["devices"].setdefault("printer-network", ("things", "dev-printer"))
# (WhiteSur's picture of these had Apple's logo, so build.sh links them to the laptop. A desktop Mac isn't one: ours are drawn.)
want["devices"].update({n: ("things", "dev-display") for n in "computer display gnome-dev-computer monitor system video-display".split()}); want["devices"]["video-television"] = ("things", "dev-tv")
want["places"].update({"network": ("things", "dev-network"), "network-server": ("things", "dev-network"), "network-workgroup": ("things", "dev-network")})
# (Of the apps' names, only those above as pictures: WhiteSur's hundreds of others lead to its own copy of ours.)
named = {n for ours, names in APPS.items() for n in ["g4-" + ours] + names.split() + ALSO.get(ours, [])}
for ours, names in APPS.items():           # (some of them WhiteSur has only among its categories and settings)
    for n in names.split(): want["apps"][n] = ("accent/blue" if ours in ACCENT_APPS else "set", ours)
# (Programs of other people's show the icon they bring; these, from the App Store, bring none: our tile for their kind.)
TILES = {"gvim": "genre-tool", "tecnoballz": "genre-arcade", "xgalaga": "genre-arcade"}
want["apps"].update({n: ("set", o) for n, o in TILES.items()})
few = {n: o for n, o in want["apps"].items() if n in TILES or n in named and (general(n) or n == "msx-games")}
# (File types that WhiteSur draws only small, by names of their own: ours at every size, as some are other companies' marks.)
for size in ("16", "22", "24"):
    for f in files(f"{ws}/mimes/{size}"): want["mimes"].setdefault(f[:-4], ("things", kind(f[:-4])))
want["status"] = {**{n: ("things", o) for n, o in STATUS.items()}, "dialog-password": ("set", "passwords")}

# 2. WhiteSur's own pictures of these become ours (without the shadows, which are slow to draw), wherever a copy is.
old = {}                                    # an old picture's sum -> ours
for (ctx, n), o in target.items(): old[sha(f"{ws}/{ctx}/scalable/{n}.svg")] = o
def put(group_name, size, path):
    s = open(src(*group_name, size)).read(); s = re.sub(r'<(?:path|rect)[^>]*filter="url\(#\w+\)"/>', "", s); s = re.sub(r"<filter.*?</filter>", "", s)
    if os.path.islink(path) or os.path.exists(path): os.remove(path)
    open(path, "w").write(s); mine.add(hashlib.sha256(s.encode()).hexdigest())
mine = set(); count = 0
allsvg = lambda: [os.path.join(d, f) for d, _, fs in os.walk(ws) for f in fs if f.endswith(".svg") and not os.path.islink(os.path.join(d, f)) and not d.endswith("symbolic")]
for p in allsvg():
    ctx, size = os.path.relpath(p, ws).split("/")[:2]; n = os.path.basename(p)[:-4]; px = int(size) if size.isdigit() else 64; o = old.get(sha(p))
    if not o and size.isdigit(): o = (want["apps"].get(n) if ctx in ("apps", "preferences", "categories") and px >= (32 if ctx == "preferences" else 22) else (want["mimes"].get(n) or ("things", kind(n))) if ctx == "mimes" else target.get(("devices", n)) if ctx == "devices" and px >= 32 else want["status"].get(n) if ctx == "status" else None)
    if o: put(o, px, p); count += 1
for p in allsvg():
    if sha(p) in old and sha(p) not in mine: stop(f"{p[len(ws)+1:]} is still a picture G4 Linux replaces")
for d, _, fs in os.walk(ws + "/mimes"):
    for f in fs:
        if f.endswith(".svg") and not d.endswith("symbolic") and "/mimes/" in real(f"{d}/{f}") and sha(f"{d}/{f}") not in mine: stop(f"mimes: {f} isn't ours")
for (ctx, n), o in target.items():
    if sha(f"{ws}/{ctx}/scalable/{n}.svg") not in mine: stop(f"{ctx}/{n} doesn't show {o[1]}")
LOGOS = "0.55189-0.68713", "M36.341 21.981c1.017-1.266"      # Apple's logo, as WhiteSur draws it (start-here; preferences-desktop-icons)
for d, _, fs in os.walk(ws):
    for f in fs:
        if f.endswith(".svg") and any(l in open(os.path.join(d, f), errors="replace").read() for l in LOGOS if os.path.exists(os.path.join(d, f))): stop(f"Apple's logo is in {f}")
# Line drawings with a company's mark on them: a plain one beside them instead.
for d, _, fs in os.walk(ws):
    for bad, good in (("folder-templates", "folder-documents"), ("folder-templates-symbolic", "folder-documents-symbolic"), ("folder-mac", "folder"), ("software-store-symbolic", "system-software-install-symbolic")):
        if f"{bad}.svg" in fs and not d.endswith("scalable"):
            g = real(f"{d}/{good}.svg"); os.path.exists(g) or stop(f"no {good} in {d}")
            os.remove(f"{d}/{bad}.svg"); shutil.copyfile(g, f"{d}/{bad}.svg")
for n in named:
    for ctx, z in (("preferences", "32"), ("categories", "32"), ("categories", "22"), ("apps", "22")):
        f = f"{ws}/{ctx}/{z}/{n}.svg"
        if os.path.exists(f) and sha(f) not in mine: stop(f"{ctx}/{z}/{n} isn't ours")
# Other people's programs show the icon they bring (hicolor, from their package), not WhiteSur's drawing of it: of the apps', settings' and
# categories' names only the general ones stay (names.py), and elsewhere the glyphs that are a company's mark go too. A general name
# that leads to a program's picture has it as its own first; OURS says where ours fits better.
OURS = {"accessories-notes": "notes", "utilities-notes": "notes", "accessories-painting": "pictures", "multimedia-photo-viewer": "pictures", "multimedia-photo-manager": "photos", "multimedia-video-player": "videos", "audio-player": "music", "multimedia-audio-player": "music",
 "documentation": "help", "preferences-certificates": "passwords", "software-store": "store", "software-center": "store", "software": "store", "software-update-available": "update", "software-update-urgent": "update", "update": "update", "media-cdrom": "diskutil", "media-removable": "diskutil",
 "preferences-smart-status": "diskutil", "system-error": "console", "preferences-desktop-virtual": "launchpad"}
bell = f"{ws}/preferences/32/preferences-desktop-notification.svg"      # (at the large size a messenger's bubble)
if os.path.isfile(bell): shutil.copyfile(real(bell), f"{ws}/apps/scalable/preferences-desktop-notification.svg")
for f in ("apps/scalable", "apps/22", "preferences/32"):               # (a chip with a maker's name on it)
    if os.path.lexists(p := f"{ws}/{f}/preferences-devices-cpu.svg"): put(("things", "dev-chip"), 24 if f.endswith("22") else 64, p)
gone = kept = 0
for ctx in ("apps", "preferences", "categories"):
    for d, _, fs in os.walk(f"{ws}/{ctx}"):
        line = d.endswith("symbolic")
        for f in fs:                       # (first the pictures the general names lead to, while they are there)
            n, p = f.rsplit(".", 1)[0], f"{d}/{f}"
            if not general(n): continue
            if not line and n in OURS: put(("set", OURS[n]), 24 if os.path.basename(d) in ("16", "22") else 64, p); kept += 1
            elif os.path.islink(p) and os.path.isfile(p) and not (os.path.dirname(t := real(p)) == real(d) and general(os.path.basename(t)[:-4])): os.remove(p); shutil.copyfile(t, p); kept += 1
for d, _, fs in os.walk(ws):
    ctx = os.path.relpath(d, ws).split("/")[0].split("@")[0]
    if os.path.islink(d): continue
    for f in fs:
        if f.endswith((".svg", ".png")) and (not general(f[:-4]) if ctx in ("apps", "preferences", "categories") else mark(f[:-4]) if ctx != "mimes" else False): os.remove(f"{d}/{f}"); gone += 1
again = True
while again:                               # and the names that led to them
    again = False
    for d, _, fs in os.walk(ws):
        for f in fs:
            if os.path.islink(f"{d}/{f}") and not os.path.exists(f"{d}/{f}"): os.remove(f"{d}/{f}"); gone += 1; again = True
broken = [os.path.join(d, f) for d, _, fs in os.walk(ws) for f in fs if os.path.islink(os.path.join(d, f)) and not os.path.exists(os.path.join(d, f))]

# 3. Our themes: pictures made once each, the other names links to them.
todo = {}
def picture(group_name, size, path): todo[path] = (src(*group_name, size), size)
# (The sets themselves inherit nothing: GTK goes through a theme's own Inherits before the next in the list, and hicolor
# would come before G4-Set, with whatever pictures the programs installed there.)
def theme(name, comment, sets, inherits):   # sets: context -> name -> (group, ours)
    d = f"{icons}/{name}"; os.makedirs(d, exist_ok=True); idx = []
    ctxs = {"apps": "Applications", "places": "Places", "devices": "Devices", "mimes": "MimeTypes", "status": "Status"}
    for ctx, names in sets.items():
        for z, (lo, hi) in SIZES.items():
            dd = f"{d}/{ctx}/{z}"; os.makedirs(dd, exist_ok=True); first = {}
            idx.append((f"{ctx}/{z}", z, lo, hi, ctxs[ctx]))
            for n, o in sorted(names.items(), key=lambda t: (t[0] != t[1][1] and t[0] != "g4-" + t[1][1], t[0])):
                if o in first: os.path.lexists(f"{dd}/{n}.png") or os.symlink(first[o] + ".png", f"{dd}/{n}.png")
                else: first[o] = n; picture(o, z, f"{dd}/{n}.png")
    with open(d + "/index.theme", "w") as f:
        f.write(f"[Icon Theme]\nName={name}\nComment={comment}\n{"Inherits=" + inherits + chr(10) if inherits else ""}Directories={','.join(i[0] for i in idx) or 'none'}\n")
        for p, z, lo, hi, c in idx: f.write(f"\n[{p}]\nSize={z}\nMinSize={lo}\nMaxSize={hi}\nContext={c}\nType=Scalable\n")
        if not idx: f.write("\n[none]\nSize=16\nType=Fixed\n")
isacc = lambda o: o[0] == "accent/blue"
theme("G4-Set", "G4 Linux's icons", {c: {n: o for n, o in (few if c == "apps" else w).items() if not isacc(o)} for c, w in want.items()}, "")
tints = set(f[:-4] for f in os.listdir(f"{svgs}/tint/blue") if not re.search(r"-(16|24|32)\.svg$", f))
for a in ACC:
    theme("G4-Accent-" + a, f"G4 Linux's folders, Trash and Files, {a}", {c: {n: ("accent/" + a, o[1]) for n, o in (few if c == "apps" else want[c]).items() if isacc(o)} for c in ("apps", "places")}, "")
    theme("G4-Tint-" + a, f"G4 Linux's apps in shades of {a}", {"apps": {n: ("tint/" + a, o[1]) for n, o in few.items() if o[0] == "set" and o[1] in tints}}, "")
    for dark in ("", "-Dark"):
        rest = f"G4-Accent-{a},G4-Set,{'WhiteSur-dark,' if dark else ''}WhiteSur,G4-Own,Adwaita,hicolor"
        if a != "blue": theme(f"G4{dark}-{a}", f"G4{' in Dark' if dark else ''}, {a} (g4-settingsd chooses it)", {}, "G4-Mac," + rest)
        theme(f"G4{dark}-{a}-apps", f"G4{' in Dark' if dark else ''}, {a}, with tinted apps (g4-settingsd chooses it)", {}, f"G4-Mac,G4-Tint-{a}," + rest)
p = subprocess.run(["xargs", "-0", "-P", str(jobs), "-n", "7", "rsvg-convert"], input="\0".join(x for path, (s, z) in todo.items() for x in ("-w", str(z), "-h", str(z), s, "-o", path)).encode())
missing = [x for x in todo if not os.path.exists(x) or not os.path.getsize(x)]
if p.returncode or missing: stop(f"{len(missing)} pictures weren't made: {missing[:3]}")

# 4. g4-shell's: by the short name, 128 pixels.
def shell(sub, theme_name, names):
    d = f"{share}/g4linux/icons/{sub}"; os.makedirs(d, exist_ok=True)
    for n, (ctx, t) in names.items():
        q = f"{icons}/{theme_name}/{ctx}/128/{t}.png"
        if not os.path.exists(q): stop(f"no {q}")
        if os.path.lexists(f"{d}/{n}.png"): os.remove(f"{d}/{n}.png")
        os.symlink(os.path.relpath(q, d), f"{d}/{n}.png")
objects = {n: ("places", t) for n, t in {"trash": "user-trash", "trash-full": "user-trash-full", "folder": "folder", "folder-documents": "folder-documents", "folder-download": "folder-download", "folder-pictures": "folder-pictures", "folder-music": "folder-music", "folder-videos": "folder-videos", "user-desktop": "user-desktop", "applications": "folder-applications"}.items()}
objects["files"] = ("apps", "g4-files")
shell("dock", "G4-Set", {n: ("apps", "g4-" + n) for n in APPS if n not in ACCENT_APPS and not n.startswith("genre-")}); shell("dock", "G4-Accent-blue", objects)
for a in ACC: shell("accent/" + a, "G4-Accent-" + a, objects); shell("tint/" + a, "G4-Tint-" + a, {n: ("apps", "g4-" + n) for n in sorted(tints)})
print(f"G4 Linux's icons: {len(todo)} pictures made, {count} of WhiteSur's replaced, {gone} names left to the programs they belong to, {kept} general names given a picture of their own, {len(broken)} broken links in WhiteSur")
