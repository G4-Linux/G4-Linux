#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The other apps in style 1. Each: a tile, a drawing on 64 units, and ten by ten pixels for size 16.
Pixels: w white, p pale, a accent, b second accent, d dark, . the tile. -> svg/set/NAME[-32|-24|-16].svg"""
import importlib.util, math, os
H = os.environ["G4_ICONS_OUT"]; HERE = os.path.dirname(os.path.abspath(__file__))
_s = importlib.util.spec_from_file_location("mc", HERE + "/base.py"); mc = importlib.util.module_from_spec(_s); _s.loader.exec_module(mc)
lg, tile_path = mc.lg, mc.tile_path; W = "#ffffff"
BLUR = '<filter id="ts" x="-20%" y="-20%" width="140%" height="140%"><feGaussianBlur stdDeviation="1.3"/></filter>'
def q(x, y, w, h, r, f, e=""): return f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="{r:g}" fill="{f}" {e}/>'
def c(x, y, r, f, e=""): return f'<circle cx="{x:g}" cy="{y:g}" r="{r:g}" fill="{f}" {e}/>'
def f(d, col, e=""): return f'<path d="{d}" fill="{col}" {e}/>'
def s(d, col, w, e=""): return f'<path d="{d}" fill="none" stroke="{col}" stroke-width="{w}" stroke-linecap="round" stroke-linejoin="round" {e}/>'
def rot(a, x, y, b): return f'<g transform="rotate({a} {x} {y})">{b}</g>'
def app(name, stops, big, px, pal, defs=""):
    A = dict(w=W, **pal)
    for n in (64, 32, 24, 16):
        d = defs
        if n == 64: x, S, e = 4, 56, 17.5; sh = f'<path d="{tile_path(4, 5.2, 56, 17.5)}" fill="#0b1220" opacity=".2" filter="url(#ts)"/>'; d += BLUR; body = big
        else:
            x, S, e, sh = 1, n - 2, n * .27, ""; k = (n - 2) / 56
            if n > 16: body = f'<g transform="translate({n/2} {n/2}) scale({k:.4f}) translate(-32 -32)">{big}</g>'
            else:
                rows = px.split(); assert len(rows) == 10 and all(len(r) == 10 for r in rows), (name, [len(r) for r in rows]); body = ""
                for ch in sorted(set("".join(rows)) - {"."}): body += f'<path fill="{A[ch]}" d="' + "".join(f"M{3+i} {3+j}h1v1h-1z" for j, r in enumerate(rows) for i, v in enumerate(r) if v == ch) + '"/>'
        open(f"{H}/set/{name}{'' if n == 64 else '-' + str(n)}.svg", "w").write(f'<svg xmlns="http://www.w3.org/2000/svg" width="{n}" height="{n}" viewBox="0 0 {n} {n}"><defs>{d}{lg("t", stops, 0, x, 0, x + S)}</defs>{sh}<path d="{tile_path(x, x, S, e)}" fill="url(#t)"/>{body}</svg>\n')

# Activity Monitor: a dial and its needle
app("activity", ["#35705f", "#1c4238"], s("M14.6 42A18.4 18.4 0 0 1 49.4 42", "#8fc7b5", 6) + s("M14.6 42A18.4 18.4 0 0 1 32 17.6", W, 6) + s("M32 38L42.4 25.6", "#ff8a3d", 4) + c(32, 38, 4.6, W) + q(22, 47, 20, 4, 2, W),
    "..wwwppp.. .w......p. w......a.p w.....a..p w....a...p ....ww.... ....ww.... .......... ..wwwwww.. ..........", dict(p="#8fc7b5", a="#ff8a3d"))
# Archive Utility: a carton with its tape
app("archives", ["#c48a55", "#8f5b2c"], f("M13 27H51V46.4Q51 50.4 47 50.4H17Q13 50.4 13 46.4Z", W) + f("M17.6 14.6H46.4L52.4 25.6H11.6Z", "#ffe3c2") + f("M28 14.6H36V33.6L32 31L28 33.6Z", "#e8793a") + q(36.5, 43, 9.4, 2.8, 1.4, "#d9b48f"),
    ".pppaappp. ppppaapppp wwwwaawwww wwwwaawwww wwwwwwwwww wwwwwwwwww wwwwwwwwww wwwwwwdddw wwwwwwwwww ..........", dict(p="#ffe3c2", a="#e8793a", d="#d9b48f"))
# Backups: a portable disk and its lead
app("backups", ["#4a93e6", "#1f5cb4"], s("M40 41H45Q50.4 41 50.4 35.6V25.4", W, 3) + q(46.9, 17.6, 7, 9.4, 1.8, W) + q(48.4, 13.4, 4, 5.2, .8, "#bcd9fb") + q(12.4, 14.6, 28, 35.6, 5, W) + q(17.4, 19.8, 18, 13, 2.4, "#bcd9fb") + c(20.2, 43.6, 2.2, "#23b26d") + q(25.6, 42.2, 10, 2.8, 1.4, "#bcd9fb"),
    "wwwwwww.pp wpppppw.pp wpppppw.ww wpppppw.ww wwwwwww..w wwwwwww..w wwwwwwwwww waawwww... wwwwwww... ..........", dict(p="#9cc6f8", a="#23b26d"))
# Benchmark: a stopwatch
app("benchmark", ["#a8447e", "#6a1d4b"], q(30, 15.6, 4, 5, 0, "#ecc3d9") + q(27.6, 11.6, 8.8, 5.4, 1.8, W) + rot(42, 32, 35, q(29.6, 13.6, 4.8, 5.4, 1.4, "#ecc3d9")) + c(32, 35, 17, W) + f("M32 35V22.4A12.6 12.6 0 0 1 42.9 41.3Z", "#ffc83d") + s("M32 35L41.6 40.6", "#6a1d4b", 3) + c(32, 35, 3, "#6a1d4b"),
    "...wwww... ....pp..p. ..wwwaww.. .wwwwaaww. .wwwwaaaw. .wwwwdaaw. .wwwwwddw. .wwwwwwww. ..wwwwww.. ..........", dict(p="#ecc3d9", a="#ffc83d", d="#6a1d4b"))
# Books: three on a shelf
app("books", ["#b24a58", "#7a2734"], q(12.6, 16, 9.6, 31, 2, W) + q(23.8, 20, 8.6, 27, 2, "#ffc66b") + rot(-14, 40, 47, q(36.4, 17.6, 9.4, 30, 2, "#f6d3d8")) + q(12.6, 21, 9.6, 3.4, 0, "#d8808c") + q(23.8, 25, 8.6, 3, 0, "#d98a1f") + q(11, 48.4, 42, 3.4, 1.7, W),
    "ww........ ww.aa..... wwpaa.bb.. wwpaa.bb.. wwpaa..bb. wwpaa..bb. wwpaa..bb. wwpaa...bb .......... wwwwwwwwww".replace("wwp", "ww."), dict(a="#ffc66b", b="#f6d3d8", p=W))
# Calculator
keys = "".join(q(20.6 + i * 8.2, 32 + j * 7.4, 5.8, 5, 1.5, "#ee6c23" if i == 2 else "#c9ced6") for i in range(3) for j in range(2))
app("calculator", ["#ff9a4a", "#e0601a"], q(15.6, 12, 32.8, 40, 5.4, W) + q(20.6, 17, 22.8, 10, 2, "#3a4452") + q(35.6, 20, 4.4, 4, .8, "#9ff0c8") + keys,
    ".wwwwwwww. .wddddddw. .wddddddw. .wwwwwwww. .wpwppwaw. .wpwppwaw. .wwwwwwww. .wpwppwaw. .wwwwwwww. ..........", dict(d="#3a4452", p="#b3bac5", a="#ee6c23"))
# Console: a log
dots = "".join(c(19.4, 23 + i * 7.6, 2, col) + q(24.4, 21.6 + i * 7.6, w, 2.8, 1.4, "#c4ccb0") for i, (col, w) in enumerate((("#6aa84f", 20), ("#6aa84f", 14), ("#e2513f", 20), ("#6aa84f", 17))))
app("console", ["#8a9a4a", "#5d6b28"], q(12.6, 15, 38.8, 34.6, 5, W) + dots,
    "wwwwwwwwww wawppppppw wwwwwwwwww wawppppwww wwwwwwwwww wrwppppppw wwwwwwwwww wawpppppww wwwwwwwwww ..........".replace("r", "b"), dict(a="#6aa84f", p="#b9c29f", b="#e2513f"))
# Contacts: a card
app("contacts", ["#ff9478", "#dc5540"], q(11.6, 17.4, 40.8, 29.6, 4.8, W) + c(23.4, 27.8, 4.6, "#e2624c") + f("M15.6 40.6Q15.6 33.8 23.4 33.8T31.2 40.6Q31.2 41.8 30 41.8H16.8Q15.6 41.8 15.6 40.6Z", "#e2624c") + q(35.4, 25.4, 12.4, 3, 1.5, "#f9c5ba") + q(35.4, 31.4, 12.4, 3, 1.5, "#f9c5ba") + q(35.4, 37.4, 8, 3, 1.5, "#f9c5ba"),
    ".......... wwwwwwwwww wwaawwpppw wwaawwwwww wwwwwwpppw waaaawwwww waaaawppww wwwwwwwwww .......... ..........", dict(a="#e2624c", p="#f3ab9c"))
# Dictionary: an open book, an A on its left page
app("dictionary", ["#3f6fd8", "#223f9c"], f("M32 20Q24 14.4 11.8 16.4V45.4Q24 43.4 32 49Z", W) + f("M32 20Q40 14.4 52.2 16.4V45.4Q40 43.4 32 49Z", "#dbe5fb") + s("M17.4 37L21.8 24.6L26.2 37M19 33H24.6", "#2c50b4", 2.8) + s("M37 26.2L46.6 24.4M37 32L46.6 30.2M37 37.8L43 36.6", "#8fabec", 2.6),
    ".www..ppp. wwwwwppppp wwawwpdddp wawawppppp waaawpdddp wawawppppp wwwwwppppp .www..ppp. .......... ..........", dict(a="#2c50b4", p="#dbe5fb", d="#8fabec"))
# Disk Utility: an open drive, platter and arm, and a spanner's work done: a tick
app("diskutil", ["#6f9cc0", "#3c6489"], q(13, 13.4, 33.6, 37.2, 5, W) + c(29.8, 28.4, 11.4, "#b9cfe0") + c(29.8, 28.4, 3.4, W) + s("M40.6 44.4L33.4 33.2", "#3c6489", 3) + c(40.6, 44.4, 2.6, "#3c6489") + c(45.6, 43.6, 9.4, "#28b36b", 'stroke="#fff" stroke-width="2.4"') + s("M41.6 43.9L44.6 46.8L49.8 41", W, 2.8),
    "wwwwwwww.. wwppppww.. wppppppw.. wppwwppw.. wppwwppw.. wpppaaaa.. wwppaaaa.. wwwwaaaa.. wwwwaaaa.. ..........", dict(p="#a9c4d9", a="#28b36b"))
# Text: a page and a pencil
app("editor", ["#62a4f5", "#2b68cf"], q(14, 12.6, 29, 39, 4.4, W) + "".join(q(19.4, 20 + i * 6.4, w, 2.8, 1.4, "#b5d2f8") for i, w in enumerate((18, 18, 12, 8))) + f("M46.2 20.4L52.6 26.8L36.6 42.8L30.2 36.4Z", "#ffa12e") + f("M30.2 36.4L36.6 42.8L27.6 45.4Z", "#ffe2bd") + f("M46.2 20.4L48.6 18Q50 16.6 51.4 18L55 21.6Q56.4 23 55 24.4L52.6 26.8Z", "#e5563f"),
    "wwwwwww... wpppppw.b. wwwwwwwbbb wpppwwaab. wwwwwaaa.. wppwaaa... wwwddaw... wwwdwww... wwwwwww... ..........".replace("bbb", "bab"), dict(p="#a5c8f6", a="#ffa12e", b="#e5563f", d="#3a4452"))
# Font Book: a capital and a small letter on their line
app("fontbook", ["#8c5aa6", "#583070"], s("M13.8 41L22.6 18.6L31.4 41M17.2 33.8H28", W, 4.6) + c(41.4, 34.4, 6.4, "none", 'stroke="#ffc66b" stroke-width="4.4"') + s("M48 27.4V41", "#ffc66b", 4.4) + q(11.6, 47.4, 40.8, 2.8, 1.4, "#d9bfe6"),
    "..w....... ..w....... .w.w...... .w.w...... .w.w.aaaa. wwwwwa..a. w...wa..a. w...w.aaa. .......... pppppppppp", dict(a="#ffc66b", p="#c9a6da"))
# Install G4 Linux: onto a laptop
app("install", ["#3fbf86", "#1b8558"], q(15.6, 15, 32.8, 25.4, 4, W) + q(19, 18.4, 26, 18.6, 1.6, "#1b7a52") + s("M32 21.4V32M27.2 28L32 32.8L36.8 28", W, 3.2) + f("M10.8 42.4H53.2V44Q53.2 48.6 48.6 48.6H15.4Q10.8 48.6 10.8 44Z", W) + q(27, 42.4, 10, 2.2, 1, "#a9dfc6"),
    ".wwwwwwww. .wddwwddw. .wddwwddw. .wdwwwwdw. .wddwwddw. .wdddddww. .wwwwwwww. .......... wwwwwwwwww ..........", dict(d="#1b7a52"))
# Sound Mixer: three faders
app("mixer", ["#ef5a5f", "#b1262f"], "".join(q(x - 1.7, 14.6, 3.4, 35, 1.7, "#f7b3b5") + q(x - 5.4, y, 10.8, 7.8, 2.6, W) + q(x - 2.6, y + 3, 5.2, 1.8, .9, "#c93a42") for x, y in ((18.4, 31.4), (32, 18.6), (45.6, 36))),
    ".p..pp..p. .p..pp..p. .p.wwww.p. .p.wwww.p. .p..pp..p. www.pp..p. www.pp.www .p..pp.www .p..pp..p. ..........", dict(p="#f39a9d"))
# Notes: a notebook, bound at the side, with its band
app("notes", ["#f0935a", "#c65c20"], q(16.6, 12.6, 33, 39, 4.6, W) + "".join(s(f"M13.6 {y}H20.4", "#7a3a14", 2.8) for y in (19, 25.6, 32.2, 38.8, 45.4)) + q(25.6, 21, 13, 3, 1.5, "#f3c2a0") + q(25.6, 27.4, 13, 3, 1.5, "#f3c2a0") + q(25.6, 33.8, 8, 3, 1.5, "#f3c2a0") + q(42.4, 12.6, 3.6, 39, 0, "#d94a3a"),
    ".wwwwwwaw. ddwwwwwaw. .wwpppwaw. ddwwwwwaw. .wwpppwaw. ddwwwwwaw. .wwppwwaw. ddwwwwwaw. .wwwwwwaw. ..........", dict(d="#7a3a14", p="#eeb58d", a="#d94a3a"))
# Passwords: a key
app("passwords", ["#d9b23a", "#997210"], rot(-45, 32, 32, f("M20.6 22A10 10 0 1 0 29.8 35.6H50.2Q51.4 35.6 52.2 34.8L54.4 32.6Q55.2 31.8 54.4 31L52.8 29.2Q52 28.4 50.8 28.4H29.8A10 10 0 0 0 20.6 22ZM18.6 28.6A3.4 3.4 0 1 1 18.59 28.6Z", W, 'fill-rule="evenodd"') + q(40, 34, 3.8, 6.4, 1.2, W) + q(46.4, 34, 3.8, 5, 1.2, W)),
    "......www. .....w..ww .....w..ww .....wwwww ....wwwww. ...www.... ..www..... .www...... wwww...... ww.w......".replace("ww.w......", "ww.ww....."), {})
# Pictures: a painting on an easel
app("pictures", ["#cf86a6", "#93496b"], s("M32 13V18M24.6 42L20 51.4M39.4 42L44 51.4", "#6e2f4c", 3.6) + q(13.4, 17.4, 37.2, 25.4, 3, W) + f("M17.4 21.4H46.6V38.8H17.4Z", "#cfeaf4") + c(39.4, 26.4, 3, "#ffb52e") + f("M17.4 38.8V35L25 28.4L31.6 34.4L36.4 31.4L46.6 37V38.8Z", "#3f9a68") + q(11.4, 42.4, 41.2, 3.4, 1.7, "#6e2f4c"),
    "....dd.... wwwwwwwwww wppppppapw wppppppppw wpbbpppppw wbbbbbpbbw wwwwwwwwww dddddddddd ..d....d.. .d......d.", dict(d="#6e2f4c", p="#cfeaf4", a="#ffb52e", b="#3f9a68"))
# A program without a picture: a plain block
app("program", ["#a3adbb", "#6d7787"], f("M32 12.6L49.4 21.8L32 31L14.6 21.8Z", W) + f("M13.6 24.4L30.6 33.4V51.4L15.2 43.2Q13.6 42.4 13.6 40.6Z", "#dfe4ea") + f("M50.4 24.4L33.4 33.4V51.4L48.8 43.2Q50.4 42.4 50.4 40.6Z", "#bcc5d0"),
    "...wwww... .wwwwwwww. p.wwwwww.d ppp.ww.ddd pppp..dddd pppp..dddd pppp..dddd .ppp..ddd. ...p..d... ..........", dict(p="#dfe4ea", d="#bcc5d0"))
# Reminders: a bell
app("reminders", ["#ffd447", "#e3a008"], c(32, 47.6, 4.6, "#a35a00") + f("M32 12Q34.8 12 34.8 15.2Q44 17.4 44 28.4V35.6L48.4 41.2Q50 43.6 47.4 44.4H16.6Q14 43.6 15.6 41.2L20 35.6V28.4Q20 17.4 29.2 15.2Q29.2 12 32 12Z", W),
    "....ww.... ...wwww... ..wwwwww.. ..wwwwww.. ..wwwwww.. ..wwwwww.. .wwwwwwww. wwwwwwwwww ....aa.... ....aa....", dict(a="#a35a00"))
# Stickies: two notes
app("stickies", ["#8ea4bc", "#5b708a"], rot(9, 38, 26, q(24.6, 13, 25, 25, 2.6, "#ff9db0")) + rot(-5, 27, 37, f("M16.6 23H38.6Q41.2 23 41.2 25.6V41L32.6 49.6H16.6Q14 49.6 14 47V25.6Q14 23 16.6 23Z", "#ffe066") + f("M41.2 41L32.6 49.6V43.2Q32.6 41 34.8 41Z", "#dcae1c") + q(19, 29.4, 16, 2.8, 1.4, "#c79a12") + q(19, 35.4, 11, 2.8, 1.4, "#c79a12")),
    "....bbbbbb ....bbbbbb aaaaaaabbb aaaaaaabbb addddaabbb aaaaaaabbb adddaaa... aaaaadd... aaaaad.... ..........", dict(a="#ffe066", b="#ff9db0", d="#c79a12"))
# Torrents: a magnet
app("torrents", ["#4468b8", "#22386f"], rot(35, 32, 32, f("M17 18.6H26V33A6 6 0 0 0 38 33V18.6H47V33A15 15 0 0 1 17 33Z", W) + q(17, 14.6, 9, 8.4, 1.4, "#ff6b5a") + q(38, 14.6, 9, 8.4, 1.4, "#ff6b5a")),
    ".......... .aaa..aaa. .aaa..aaa. .www..www. .www..www. .www..www. .wwwwwwww. ..wwwwww.. ...wwww... ..........", dict(a="#ff6b5a"))
# Software Update: two arrows in a round
app("update", ["#38bdd8", "#127f9f"], s("M17.6 29A15 15 0 0 1 44.4 23.6", W, 4.8) + f("M48.6 14.6V27.4H35.8Z", W) + s("M46.4 35A15 15 0 0 1 19.6 40.4", W, 4.8) + f("M15.4 49.4V36.6H28.2Z", W),
    "...wwww..w .ww....www .w....wwww w......... .......... .......... .........w wwww....w. www....ww. w..wwww...", {})
# Voice Memos: a microphone on its stand
app("voicememos", ["#25bfcb", "#0b7c8e"], q(24.4, 11.6, 15.2, 25.4, 7.6, W) + s("M18.4 30.4A13.6 13.6 0 0 0 45.6 30.4M32 44.4V50.4M24.4 51H39.6", W, 3.6) + s("M29.4 19.4H34.6M29.4 24.6H34.6", "#0f8b9b", 2.4),
    "...wwww... ...wddw... ...wwww... ...wddw... .w.wwww.w. .w.wwww.w. ..w.ww.w.. ...wwww... ....ww.... ..wwwwww..", dict(d="#0f8b9b"))
# Wi-Fi: a base station and its waves
app("wifi", ["#5b8def", "#3155c4"], s("M15.6 26.4A23 23 0 0 1 48.4 26.4", "#c2d4fb", 4.4) + s("M21.6 33A14.8 14.8 0 0 1 42.4 33", W, 4.4) + c(32, 40, 3.8, W) + q(18, 46.6, 28, 5, 2.5, W),
    "..pppppp.. .p......p. p..wwww..p ..w....w.. .......... ....ww.... ....ww.... .......... .wwwwwwww. ..........", dict(p="#c2d4fb"))
# Help: a lifebelt
app("help", ["#4fa3e8", "#2467b4"], c(32, 32, 14, "none", 'stroke="#fff" stroke-width="10.4"') + "".join(rot(45 + 90 * i, 32, 32, f("M27.6 12.8H36.4V23.2H27.6Z", "#ff6a4d")) for i in range(4)),
    "..wwwwww.. .awwwwwwa. waa....aaw ww......ww ww......ww ww......ww ww......ww waa....aaw .awwwwwwa. ..wwwwww..", dict(a="#ff6a4d"))
# Guide: a handbook in brown leather, a ribbon at its page
app("guide", ["#9c4d1f", "#5a2407"], q(15, 12, 34, 38, 4.6, W) + f("M19.6 12H22.6V50H19.6Q15 50 15 45.4V16.6Q15 12 19.6 12Z", "#f2ccaa") + c(35.6, 21.6, 3.1, "#8a3f14") + q(32.9, 27.2, 5.4, 14, 2.7, "#8a3f14") + f("M40.6 44H46.2V55L43.4 52.6L40.6 55Z", "#ffc94a"),
    ".pwwwwwww. .pwwaawww. .pwwaawww. .pwwwwwww. .pwwaawww. .pwwaawww. .pwwaawww. .pwwwwyyw. .pwwwwyyw. ......yy..", dict(p="#f2ccaa", a="#8a3f14", y="#ffc94a"))
# Radio: a portable, its aerial up
app("radio", ["#c96a4a", "#8a3a22"], s("M20 24L43.4 11.6", W, 2.8) + q(11.6, 23, 40.8, 27.4, 5, W) + c(23.4, 36.7, 7.6, "#e3b19f") + c(23.4, 36.7, 2.8, "#9c4a30") + q(35.4, 28.6, 12.6, 5, 1.4, "#ffc66b") + c(38.4, 41.6, 2.7, "#9c4a30") + c(45.4, 41.6, 2.7, "#9c4a30"),
    ".......ww. ....www... .www...... wwwwwwwwww wpppwwaaaw wpdpwwwwww wpppwwdwdw wwwwwwwwww .......... ..........", dict(p="#dda18c", a="#ffb13d", d="#9c4a30"))
# The code editor: braces and a few lines of code
app("lathe", ["#2f62cc", "#17337f"], s("M22.4 16.4Q17.4 16.4 17.4 21.4V27.4Q17.4 32 13 32Q17.4 32 17.4 36.6V42.6Q17.4 47.6 22.4 47.6M41.6 16.4Q46.6 16.4 46.6 21.4V27.4Q46.6 32 51 32Q46.6 32 46.6 36.6V42.6Q46.6 47.6 41.6 47.6", W, 4) + q(24.4, 23, 11, 3.4, 1.7, "#ffb74a") + q(28, 30.3, 12, 3.4, 1.7, "#8fd6ff") + q(24.4, 37.6, 8, 3.4, 1.7, "#8fd6ff"),
    "..ww..ww.. .w......w. .w.aa...w. .w......w. w...bbb..w w........w .w.bb...w. .w......w. .w......w. ..ww..ww..", dict(a="#ffb74a", b="#8fd6ff"))
# Podcasts: headphones, something playing between them
app("podcasts", ["#22bfae", "#0b8a8d"], s("M14.6 37V32A17.4 17.4 0 0 1 49.4 32V37", W, 4.6) + q(11, 33.6, 10.4, 17, 4.4, W) + q(42.6, 33.6, 10.4, 17, 4.4, W) + f("M27.6 29.4V42.2Q27.6 44 29.2 43L38.2 37.4Q39.6 36.4 38.2 35.4L29.2 28.6Q27.6 27.6 27.6 29.4Z", "#ffd166"),
    "..wwwwww.. .w......w. w........w w...a....w w...aa...w ww..aaa.ww ww..aa..ww ww..a...ww ww......ww ..........", dict(a="#ffd166"))
# Clock: an alarm clock with two bells
app("clock", ["#ff7a52", "#d8421f"], s("M21.6 47L17.6 51.6M42.4 47L46.4 51.6", "#8c2410", 4) + rot(-38, 19.4, 18.4, f("M11.8 20.6A7.6 7.6 0 0 1 27 20.6Z", "#ffd9a0")) + rot(38, 44.6, 18.4, f("M37 20.6A7.6 7.6 0 0 1 52.2 20.6Z", "#ffd9a0")) + c(32, 34, 17, W) + c(32, 34, 12.6, "#ffe9dc") + s("M32 26.4V34L37.4 37.4", "#8c2410", 3.4) + c(32, 34, 2.2, "#8c2410"),
    ".aa....aa. aa.wwww.aa a.wwwwww.a .wwwddwww. .wwwddwww. .wwwdddww. .wwwwwwww. ..wwwwww.. ...wwww... ..d....d..", dict(a="#ffd9a0", d="#8c2410"))
# Maps: a signpost
app("maps", ["#6fb84a", "#377a24"], q(29.8, 11, 4.4, 41, 2.2, "#7a4a22") + f("M17 15.6H42.4Q43.8 15.6 44.8 16.7L49.6 21.4Q50.6 22.4 49.6 23.4L44.8 28.1Q43.8 29.2 42.4 29.2H17Q14.6 29.2 14.6 26.8V18Q14.6 15.6 17 15.6Z", W) + f("M47 32.4H25.6Q24.2 32.4 23.2 33.5L18.6 38Q17.6 39 18.6 40L23.2 44.5Q24.2 45.6 25.6 45.6H47Q49.4 45.6 49.4 43.2V34.8Q49.4 32.4 47 32.4Z", "#ffe08a") + q(20, 21, 17, 2.8, 1.4, "#9fce86") + q(27, 37.6, 17, 2.8, 1.4, "#c99a2a"),
    "....dd.... wwwwwwww.. wwwwwwwww. wwwwwwww.. ....dd.... ..aaaaaaaa .aaaaaaaaa ..aaaaaaaa ....dd.... ....dd....", dict(d="#7a4a22", a="#ffe08a"))
# Camera: a box camera, its lens and flash
app("camera", ["#6a78dc", "#37429c"], q(17.4, 14.6, 11, 6, 2, "#c9cff8") + q(10.8, 18.6, 42.4, 30.6, 6, W) + q(10.8, 28, 42.4, 4, 0, "#ffb13d") + c(32, 34, 11.4, W) + c(32, 34, 9.2, "#2b3377") + c(32, 34, 4.4, "#7f8ff5") + c(29.8, 31.8, 1.6, W) + q(42.6, 22, 6.4, 3.6, 1.2, "#c9cff8"),
    ".ppp...... wwwwwwwwww wwwddddwpw aaddddddaa wwddppddww wwddppddww wwddddddww wwwddddwww wwwwwwwwww ..........", dict(p="#aab4f5", d="#2b3377", a="#ffb13d"))
# Scan: a flatbed with its lid up, the light on its way along the glass
app("scan", ["#a8937c", "#6b5844"], f("M17.6 11.6H46.4Q48.8 11.6 49.2 13.8L52.4 33H11.6L14.8 13.8Q15.2 11.6 17.6 11.6Z", "#d9c7b1") + f("M19.6 15.2H44.4L47 29H17Z", "#fbf6ef") + q(10.8, 31, 42.4, 19.4, 4.6, W) + q(15.2, 35, 33.6, 7.4, 1.8, "#4a3a2b") + q(27, 33.4, 5.6, 10.6, 1.8, "#5ff0b4") + q(15.2, 45, 9, 2.4, 1.2, "#cdb9a2"),
    ".pppppppp. .pwwwwwwp. .pwwwwwwp. .pppppppp. wwwwwwwwww wdddaadddw wdddaadddw wwwwwwwwww wppwwwwwww ..........", dict(p="#d3bfa7", a="#5ff0b4", d="#4a3a2b"))
# MSX Games: a plain cartridge
app("msx-games", ["#e8604f", "#a82f2b"], f("M17.4 12.8H46.6Q50 12.8 50 16.2V42H46V51.2H18V42H14V16.2Q14 12.8 17.4 12.8Z", W) + q(19.6, 18.4, 24.8, 16.6, 2.2, "#ffcf6b") + "".join(q(21.4 + i * 5.6, 44.6, 3.4, 6.6, 0, "#d9893b") for i in range(4)),
    "wwwwwwwwww waaaaaaaaw waaaaaaaaw waaaaaaaaw waaaaaaaaw wwwwwwwwww wwwwwwwwww .wdwddwdw. .wdwddwdw. ..........", dict(a="#ffcf6b", d="#d9893b"))
# The Menace from Triton: a small ship, side on
app("msx-triton", ["#3a3f86", "#181b45"], f("M20 27L16.4 17.4H23.6L33 26Z", "#a9b4f5") + f("M14 27.4H36Q47 27.4 53.4 33Q47 38.6 36 38.6H14Q16.4 33 14 27.4Z", W) + f("M24 36L17 46.4H25.6L36 36Z", "#a9b4f5") + f("M34 27.4H37Q43 27.6 46.6 30.4H36Q34 30.4 34 28.6Z", "#4fc3f7") + f("M13 29.4L7.4 33L13 36.6Q14 33 13 29.4Z", "#ff9a3d") + c(44, 17, 1.5, W) + c(50, 24, 1.1, W) + c(47, 47, 1.3, W),
    ".......... .pp....w.. ..pp...... ..wwwww... awwwwbbww. awwwwwwwww ..wwwww... ..ppp..... .pp.....w. ..........", dict(p="#a9b4f5", a="#ff9a3d", b="#4fc3f7"))
# Mutants from the Deep: a diver's brass helmet
app("msx-mutants", ["#1c86a8", "#0a3f5e"], f("M14 45.4Q14 41.4 18.6 41.4H45.4Q50 41.4 50 45.4L51.4 51H12.6Z", "#c98a2b") + c(32, 28.6, 16.6, "#f2bd58") + c(32, 28.6, 9.6, "#fff3d6") + c(32, 28.6, 6.8, "#0d4a6b") + q(12, 25, 5, 7.4, 1.6, "#c98a2b") + q(47, 25, 5, 7.4, 1.6, "#c98a2b") + q(29, 9.6, 6, 4.6, 1.4, "#c98a2b") + "".join(c(x, 46.4, 1.5, "#fff3d6") for x in (20, 28, 36, 44)),
    "....dd.... ..aaaaaa.. .aawwwwaa. daawbbwaad daawbbwaad .aawwwwaa. .aaaaaaaa. ..aaaaaa.. dddddddddd dddddddddd", dict(a="#f2bd58", d="#c98a2b", b="#0d4a6b"))
# The Sword of Ianna: a broadsword
app("msx-ianna", ["#7d8f45", "#465321"], f("M27.6 14.6L32 9.8L36.4 14.6V39H27.6Z", W) + f("M32 9.8L36.4 14.6V39H32Z", "#cfd8dc") + q(20.4, 38, 23.2, 4.8, 2.4, "#f2bd58") + q(30, 42, 4, 8, 0, "#7a4a22") + c(32, 51.6, 3.2, "#f2bd58"),
    "....wp.... ....wp.... ....wp.... ....wp.... ....wp.... ....wp.... ..aaaaaa.. ....dd.... ....dd.... ....aa....", dict(p="#cfd8dc", a="#f2bd58", d="#7a4a22"))

# The App Store's kinds, for programs that have no picture of their own
app("genre-arcade", ["#f0568f", "#b3215c"], q(13, 38, 38, 13, 4.4, W) + q(24.6, 22, 4.6, 18, 0, "#ffd3e2") + c(26.9, 19.4, 7.6, "#ffd23f") + c(43, 38, 0, W) + q(37.6, 34.4, 9, 5, 2.4, "#ffd23f") + q(18, 43.6, 28, 2.8, 1.4, "#f3a3c0"),
    "..aaa..... ..aaa..... ..aaa..... ...p...... ...p...... ...p..aa.. wwwwwwwwww wppppppppw wwwwwwwwww ..........", dict(a="#ffd23f", p="#ffd3e2"))
app("genre-puzzle", ["#38b48e", "#157056"], f("M14 24H24.4A6 6 0 1 1 35.6 24H46V34.4A6 6 0 1 1 46 45.600V52H14V44.6A5.400 5.400 0 1 0 14 33.800Z", W, 'transform="translate(1.500 -2.500)"'),
    "...ww..... ...ww..... wwwwwwww.. wwwwwwww.. .wwwwwwwww .wwwwwwwww wwwwwwww.. wwwwwwww.. wwwwwwww.. ..........", {})
app("genre-board", ["#a9774a", "#6f4420"], "".join(q(13 + i * 9.5, 13 + j * 9.5, 9.5, 9.5, 0, W if (i + j) % 2 == 0 else "#e2c7a6") for i in range(4) for j in range(4)) + c(27.4, 36.4, 7, "#33373f") + c(27.4, 36.4, 3.6, "#5a606b") + c(41.600, 22.6, 6, "#e2513f") + c(41.600, 22.6, 3, "#f58a7c"),
    "wwpp..wwpp wwpp..wwpp ppwwaawwpp ppwwaawwpp wwppwwppww ddppwwppww ddwwppwwpp ddwwppwwpp wwppwwppww wwppwwppww".replace("..", "ww"), dict(p="#e2c7a6", d="#33373f", a="#e2513f"))
app("genre-cards", ["#3f9d5a", "#1d6235"], rot(-12, 32, 34, q(13, 15, 23, 33, 3.6, "#cfeed8")) + rot(8, 32, 34, q(26, 15.4, 24, 34, 3.6, W) + f("M38 25Q41.800 28.600 44.6 32.4Q45.8 37 41.800 37.6Q39.8 37.6 39 36.2L40.2 40.6H35.8L37 36.2Q36.2 37.6 34.2 37.6Q30.2 37 31.4 32.4Q34.2 28.600 38 25Z", "#26313d")),
    "pppwwwwww. pppwwwwww. pppwwdww.. pppwdddw.. pppwdddw.. pppwwdww.. pppwwwww.. pppwwwww.. ..........  ..........".replace("  ", " ").replace("dww..", "dwww.").replace("ddw..", "ddww.").replace("wwwww..", "wwwwww."), dict(p="#cfeed8", d="#26313d"))
app("genre-shooter", ["#3d4a86", "#1c2450"], c(32, 32, 15.4, "none", 'stroke="#fff" stroke-width="4"') + s("M32 11.6V22M32 42V52.400M11.600 32H22M42 32H52.400", W, 4) + c(32, 32, 3.6, "#ff6b5a"),
    "....ww.... ..wwwwww.. .w..ww..w. .w......w. www.aa.www www.aa.www .w......w. .w..ww..w. ..wwwwww.. ....ww....", dict(a="#ff6b5a"))
app("genre-racing", ["#f0a02e", "#c4660c"], q(15, 11.6, 4, 41, 2, W) + "".join(q(19 + i * 8, 14 + j * 7, 8, 7, 0, W if (i + j) % 2 == 0 else "#2b2f36") for i in range(4) for j in range(4)),
    "wwwddwwdd. wwwddwwdd. wddwwddww. wddwwddww. wwwddwwdd. wwwddwwdd. w......... w......... w......... w.........", dict(d="#2b2f36"))
app("genre-platform", ["#4cb8ee", "#1c78bd"], q(10.6, 42.6, 20, 9, 2, "#6fcf6a") + q(33.4, 31.600, 20, 9, 2, "#6fcf6a") + q(10.6, 46, 20, 6, 2, "#8a5a34") + q(33.4, 35, 20, 6, 2, "#8a5a34") + c(43.4, 21, 5.400, "#ffd23f") + c(43.4, 21, 2.6, "#fff1b8") + q(15.6, 27.600, 10, 15, 4.6, W) + c(18.8, 33, 1.300, "#26313d") + c(23, 33, 1.300, "#26313d"),
    ".......aa. .......aa. .ww....... .ww....... .ww..ggggg .ww..ddddd ggggg..... ddddd..... ddddd..... ..........", dict(a="#ffd23f", g="#6fcf6a", d="#8a5a34"))
app("genre-strategy", ["#8a6fb8", "#523a80"], f("M17 50V25H14V13H20.4V18H25.800V13H38.200V18H43.600V13H50V25H47V50Z", W) + f("M27 50V39A5 5 0 0 1 37 39V50Z", "#523a80") + q(12.6, 48, 38.8, 4, 2, "#dccff2") + q(22.6, 28, 4, 6, 1, "#c5b3e6") + q(37.4, 28, 4, 6, 1, "#c5b3e6"),
    "ww.wwww.ww ww.wwww.ww wwwwwwwwww .wwwwwwww. .wpwwwwpw. .wwwwwwww. .wwwddwww. .wwwddwww. .wwwddwww. pppppppppp", dict(p="#c5b3e6", d="#523a80"))
app("genre-adventure", ["#c98a4c", "#86501e"], f("M14 17L26 13L38 18L50 14V46L38 50L26 45.6L14 49Z", "#fff1d6") + f("M26 13L38 18V50L26 45.600Z", "#f2d9ac") + s("M19.4 40Q24 31 30 33.6T38.600 26", "#c2502a", 2.800, 'stroke-dasharray="3.6 4.6"') + s("M41 19.600L47 25.600M47 19.600L41 25.600", "#c2502a", 3.2),
    "...pp...ww wwwppwwaaw wwwppwwaaw wwwppwwwww wwwppawwww wwwaawwwww wwawpwwwww wawwppwwww wwwwppwwww ww..ppww..".replace("wwwppawwww", "wwwppaawww").replace("wwawpwwwww", "wwappwwwww"), dict(p="#f2d9ac", a="#c2502a"))
app("genre-emulator", ["#5f7fa8", "#334f73"], q(12, 13, 40, 29, 5, W) + q(16.4, 17, 25.600, 21, 3, "#223247") + s("M21.600 24.6H28M21.600 30H33", "#7ee0a8", 2.8) + c(47, 21, 1.900, "#e2513f") + c(47, 27, 1.900, "#a9bbd2") + q(9.6, 45, 44.800, 7, 2.4, "#d6e0ec") + q(14, 47.200, 28, 2.600, 1.300, "#8ea4bf"),
    "wwwwwwwwww wddddddwaw wdgggddwww wddddddwpw wdggggdwww wddddddwww wwwwwwwwww .......... pppppppppp pppppppppp", dict(d="#223247", g="#7ee0a8", a="#e2513f", p="#c3d1e2"))
app("genre-tool", ["#7d8a99", "#495563"], rot(45, 32, 32, f("M27.6 20.800V12.600A9.400 9.400 0 0 0 27.600 30V50A4.400 4.400 0 0 0 36.400 50V30A9.400 9.400 0 0 0 36.400 12.600V20.800L32 23.400Z", W, 'transform="translate(0 1)"') + c(32, 49, 1.800, "#5a6675")),
    ".......w.. ......ww.. ......w..w ......wwww .....wwww. ....www... ...www.... ..www..... .www...... .ww.......", {})
