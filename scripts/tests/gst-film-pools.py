#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""gst-film-pools.py FOLDER [ELEMENT=PROPERTY ...]: part of gst-film-pools.sh, on the system whose GStreamer is tried. FOLDER/films.json says what each film has to give."""
import hashlib, json, os, re, subprocess, sys
D = sys.argv[1]; bad = 0; parsers = {"h264": "h264parse ! avdec_h264", "h264mkv": "matroskademux ! h264parse ! avdec_h264", "vp9": "matroskademux ! avdec_vp9", "mpeg4": "matroskademux ! avdec_mpeg4", "mpeg2video": "mpegvideoparse ! avdec_mpeg2video"}; got = {}
SEEK = """
import ctypes as c, sys
g = c.CDLL("libgstreamer-1.0.so.0"); P = c.c_void_p; ns = lambda t: c.c_int64(int(t * 1e9))
for f in ("gst_parse_launch", "gst_element_get_bus", "gst_bus_timed_pop_filtered"): getattr(g, f).restype = P
g.gst_init(None, None); p = P(g.gst_parse_launch(sys.argv[1].encode(), None)); bus = P(g.gst_element_get_bus(p)); EOS, ASYNC_DONE, PAUSED, PLAYING = 1 << 0, 1 << 21, 3, 4
def wait(what):
    if not g.gst_bus_timed_pop_filtered(bus, c.c_uint64(200 * 10 ** 9), what): sys.exit("not there after 200 s")
g.gst_element_set_state(p, PAUSED); wait(ASYNC_DONE)
for a, b in ((1.5, 1.8), (.25, .5), (2.5, 2.7)):   # flush and accurate, from there to there
    if not g.gst_element_seek(p, c.c_double(1), 3, 3, 1, ns(a), 1, ns(b)): sys.exit("it can't seek")
    wait(ASYNC_DONE); g.gst_element_set_state(p, PLAYING); wait(EOS); g.gst_element_set_state(p, PAUSED)
g.gst_element_set_state(p, 1)
"""


def ok(good, what):
    global bad
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good


for name, film in json.load(open(f"{D}/films.json")).items():
    raw = f"{D}/{name}.raw"; line = f"filesrc location={D}/{name} ! {parsers[film['codec']]} max-threads=1 ! videocodectestsink location={raw}"
    r = subprocess.run([sys.executable, "-c", SEEK, line] if film.get("seek") else ["gst-launch-1.0", "-q", *line.split()], env=dict(os.environ, GST_DEBUG="libav:6", GST_DEBUG_NO_COLOR="1"), capture_output=True, text=True, errors="replace")
    pools, copies, asked = (r.stderr.count(w) for w in ("Updating internal pool", "get output buffer", "returned frame")); where = set(re.findall(r"get_buffer2:<[^>]*> linesize [1-9][0-9]*, data (0x[0-9a-f]+)", r.stderr)); size = os.path.getsize(raw) if os.path.exists(raw) else 0
    data = open(raw, "rb").read() if size else b""; sums = hashlib.md5(data).hexdigest(); os.path.exists(raw) and os.remove(raw); got[name] = [sums, size, pools, copies, asked]
    ok(r.returncode == 0 and size > 0, f"{name}: decoded, {size} bytes ({(r.stdout + r.stderr[-300:]).strip()[:200] if r.returncode else 'to the end'})")
    if "md5" in film: ok(sums == film["md5"], f"{name}: the same pictures as FFmpeg alone")
    if "md5s" in film:   # after each seek the pictures of that place, none torn and none of another place
        n = film["picture"]; at = [film["md5s"].index(m) if (m := hashlib.md5(data[i:i + n]).hexdigest()) in film["md5s"] else None for i in range(0, len(data), n)]; ok(len(at) > 10 and None not in at, f"{name}: each of the {len(at)} pictures after three seeks is one of the film's: {at}")
    if "bytes" in film: ok(size == film["bytes"], f"{name}: as many pictures as there are")
    ok(pools <= film["sizes"] and copies <= 3 * film["sizes"], f"{name}: {pools} pools and {copies} pictures copied for {asked} pictures (no more than {film['sizes']} and {3 * film['sizes']}); {len(where) // 3} pictures' memory")
if os.environ.get("KEEP"): json.dump(got, open(os.environ["KEEP"], "w"))
print("ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad))
