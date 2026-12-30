#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A page draws a film into a canvas while the film changes its size, and each picture has the film's colour (our engine's patch 0296).

  browser-film-changes-size.py               with a Browser built here from browser/g4-browser.c, on this computer's own WebKitGTK; needs Xvfb and a compiler
  BROWSER=PATH browser-film-changes-size.py  with that one, on the X server and the message bus there are (for a G4's own Browser and engine)
  CHANGES=50                                 how often it changes

Two small clips, a red one of 320x180 and a blue one of 640x360, are put after one another in a MediaSource. The memory that a program gives back is filled with other bytes here (MALLOC_PERTURB_), so a picture that's
drawn from memory that is no longer its own has a wrong colour or ends the page: without the patch our engine's page ended at the first one."""
import base64, http.server, json, os, shutil, subprocess, sys, tempfile, threading, time, zlib
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); B = os.environ.get("BROWSER"); CHANGES = int(os.environ.get("CHANGES", 50))
if not B and not os.environ.get("FILM_TEST"):
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, FILM_TEST="1")).returncode)
T = tempfile.mkdtemp(prefix="film-", dir=os.environ.get("TMPDIR", "/var/tmp")); H = T + "/home"; os.makedirs(H); bad = 0; state = {}
# 0.4 s each: ffmpeg -f lavfi -i color=c=0xC83232:s=320x180:r=10:d=0.4 -c:v libvpx -g 100 -pix_fmt yuv420p -fflags +bitexact -dash 1, and 0x3250C8:s=640x360
CLIPS = {"small.webm": "c-oV4y}x+AQ(GgW({~{L)X3uWxsk)EsiizMDc7mJk;$pGkx3%BA)S!{1ekgReP@^K^4;AXyt+lyb7flan#P3?o><7bY#{HL@9rKTPblPYdhnViMiB^CCU`ecvWcne4a6LVNCsK~kgFDGUEkQu@8say(BhL=mKN>^rd&EZ94aA-K#o1R4(b+%>y3=XM?0YU8Rs-IC~ck7T$-2C(a6x&8WtZGVA0&jsQkFOh4t%0h6fWjG%-5tYTPobktuXTOX$u<Mv!MO6c?XOKG2<vFem-Q4A;f&u71w`F0Mf??cG2pBrD`(CY2Rbq@P&my12t7G{`Z;)8EgfeX@ap6&UH67(fAoyz{nFNA~B942vC>G%_$WOyFmj%c$kRxP^hioujq2qqU`jiHWIn74r`!wzk&H+Vy!ka~{5-ExO0>@0aoE|H1tyk3V_*>v#Ph*8dOm|1;MAZ(v|pJhzb{g<&HT1EYWdg9L*_g#H%>js_Ov__am;Qyak2C-6!$>fn|JrJsqr`!_c-Z0`c5(~nJznI9UN0e%Aq%m",
         "large.webm": "c-oV4y}x+AQ(GgW({~{L)X3uWxsk)EsiizMDc7mJk;$pGkx3%BA)S!{1Xvdf`pz!d<-5B(cy)`Y=gPF;HH`})Jh6~<*+AYg-`zbxo>0i)^x!p3jG_>(Oz>`?WD{%68;Cg!kqoo~AXhEWy1ucQ-^szZp~WY$EG^s-Ou2M+I8;IufgF2k9n>w3*Bcp&k9I)yGtOybP}(}Dxil}OqmiMlH7q_Xz@oX4QTcIm3+va13=bx4Xku#E)x?-FtC1;mLrdt+Mn;ftFBBJ_O+L__j4&wu#0=NP?XG^#{w}UTF74ewHzX_MWG0mrRHUC+=(@PWB{aw}#M9r;rG2u2ffX3(nHWF;gS_*$QYYr;jSPz&k2f+fG<+~-n9Hcuz?8wr;Lg$7+R@t5!NkN=x{CP+6I)x$ceciq`PsK;t6Nl$qJc!_4gdbcrT@R}@b4D;w+r^aGvxnm+CMY?%=+(T42!okGNdp}WMyCzxWXX8AQ7SeMf?{V8~0yk295?628Ol^k$v5FmRx_Xb<8!*$$zs*;(|>J;0fWxXhIlv34u{SfcS&}Dn%FV?%&+Vu)PadT7PU}%=*yC3=%j26<{s~3IG89eA5U"}
PAGE = """<!DOCTYPE html><html><head><title>film</title><style>body { margin: 0; background: #ddd }</style></head><body><video id="film" muted width="320" height="180"></video><canvas id="canvas" width="64" height="36"></canvas><script>
const film = document.getElementById("film"), pen = document.getElementById("canvas").getContext("2d", { willReadFrequently: true }), changes = %d, close = (a, b) => a.every((v, i) => Math.abs(v - b[i]) < 24);
let last = 0, said = { at: 0, ready: 0, there: "", changes: 0, pictures: 0, wrong: [], end: false, error: "" }, source = new MediaSource();
const say = () => { said.at = film.currentTime; said.ready = film.readyState; said.there = [...Array(film.buffered.length).keys()].map((i) => film.buffered.start(i).toFixed(2) + "-" + film.buffered.end(i).toFixed(2)).join(); return fetch("/say", { method: "POST", body: JSON.stringify(said) }); };
const look = () => { pen.fillStyle = "#0f0"; pen.fillRect(0, 0, 64, 36); pen.drawImage(film, 0, 0, 64, 36); const all = pen.getImageData(0, 0, 64, 36).data; said.pictures++; if (film.videoWidth != last) { last = film.videoWidth; said.changes++; }
  for (const [x, y] of [[4, 3], [32, 18], [60, 33]]) { const c = [...all.slice(4 * (64 * y + x), 4 * (64 * y + x) + 3)]; if (!close(c, [200, 50, 50]) && !close(c, [50, 80, 200])) { said.wrong.push([film.currentTime.toFixed(2), film.videoWidth, x, y, c.join()]); break; } } };
const picture = () => new Promise((done) => requestAnimationFrame(done));
const show = async () => { for (let i = 0; i <= changes; i++) { film.currentTime = i * .4 + .2; await new Promise((done) => film.addEventListener("seeked", done, { once: true })); for (let k = 0; k < 4; k++) { await picture(); look(); } } said.end = true; say(); };
source.addEventListener("sourceopen", async () => { try {
  const clips = await Promise.all(["small.webm", "large.webm"].map(async (n) => (await fetch(n)).arrayBuffer())), buffer = source.addSourceBuffer('video/webm; codecs="vp8"'); buffer.mode = "sequence";
  for (let i = 0; i <= changes; i++) { await new Promise((done, no) => { buffer.addEventListener("updateend", done, { once: true }); buffer.addEventListener("error", no, { once: true }); buffer.appendBuffer(clips[i & 1]); });}
  source.endOfStream(); await show(); } catch (e) { said.error = String(e); say(); } }, { once: true });
film.addEventListener("error", () => { said.error = film.error.message || "the film's error " + film.error.code; say(); });
film.src = URL.createObjectURL(source); setInterval(say, 1000);
</script></body></html>"""


class Pages(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass

    def do_GET(s):
        name = s.path[1:]; data = zlib.decompress(base64.b85decode(CLIPS[name])) if name in CLIPS else (PAGE % CHANGES).encode() if name == "film" else None
        if data is None: s.send_error(404); return
        s.send_response(200); s.send_header("Content-Type", "video/webm" if name in CLIPS else "text/html; charset=utf-8"); s.send_header("Content-Length", str(len(data))); s.end_headers(); s.wfile.write(data)

    def do_POST(s):
        global state
        d = json.loads(s.rfile.read(int(s.headers["Content-Length"]))); s.send_response(200); s.send_header("Content-Length", "0"); s.end_headers()
        if d["pictures"] >= state.get("pictures", 0) or d["error"]: state = d


def ok(good, what):
    global bad
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good


if not B and subprocess.run(["pkg-config", "--exists", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0"]).returncode: print("needs WebKitGTK's headers"); sys.exit(2)
try:
    if not B:
        B = T + "/g4-browser"; flags = subprocess.run(["pkg-config", "--cflags", "--libs", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0", "x11"], capture_output=True, text=True, check=True).stdout.split()
        subprocess.run(["gcc", "-O1", "-w", f"-I{ROOT}/browser", "-o", B, f"{ROOT}/browser/g4-browser.c", f"{ROOT}/browser/reader.c", *flags, "-lm"], check=True)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); server.daemon_threads = True; server.handle_error = lambda *a: None; threading.Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ, HOME=H, XDG_CONFIG_HOME=H + "/.config", XDG_CACHE_HOME=H + "/.cache", XDG_DATA_HOME=H + "/.local/share", MALLOC_PERTURB_="90")
    p = subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/film"], env=env, stdout=subprocess.DEVNULL, stderr=open(os.environ.get("ERR", "/dev/null"), "w")); end = time.time() + 120 + 6 * CHANGES; seen, since = -1, time.time()
    while p.poll() is None and time.time() < end and not (state.get("end") or state.get("error")):
        time.sleep(.2)
        if state.get("pictures", 0) != seen: seen, since = state.get("pictures", 0), time.time()
        if time.time() - since > 60: break
    ok(p.poll() is None, "the Browser is still there"); ok(state.get("end") and not state["error"], "the film is shown to its end" + (": " + state["error"] if state.get("error") else "" if state.get("end") else f": no more pictures after {state.get('pictures', 0)}"))
    n, wrong = state.get("pictures", 0), state.get("wrong", []); ok(n and not wrong, f"{n} pictures of it are drawn" + (f", {len(wrong)} have a wrong colour (time, width, place, colour): {wrong[:3]}" if wrong else "")); ok(state.get("changes", 0) >= CHANGES * .8, f"{state.get('changes', 0)} changes of its size are seen of {CHANGES}")
finally:
    try: p.kill()
    except NameError: pass
    shutil.rmtree(T, ignore_errors=True)
print("ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad))
