#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A short film that goes round and round in a page (a video with "loop") does so: whole rounds, none that stands still or begins anew too soon (our engine's patch 0302).

  BROWSER=PATH browser-film-loops.py [FILE ...]  with a G4's own Browser and engine, on the X server and the message bus there are
  FOR=20      seconds a film; LONG=3 for a slow computer: all waits this many times as long
  FILE        films of your own instead of the three in here (H.264 without sound, with sound, VP8 with sound, 3 seconds and a few thousand bytes each: all of it has come before the first round is over)

Each film comes over the network, from this program, with "loop"; the first one a second time from the cache, and once without "loop", by a page that plays it again when it has ended. Then each once more from a page and a film on the disk,
in the home folder's .fonts, which a page's process may read in WebKit's sandbox: in most other places a page's film is an error on a Mac (docs/park/film-beside-a-page.md). ONLY=disk or ONLY=network: only those. Says as well how long the picture stands at the turn."""
import base64, ctypes, http.server, json, os, shutil, subprocess, sys, tempfile, threading, time, zlib
B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1)); FOR = float(os.environ.get("FOR", 14)); T = tempfile.mkdtemp(prefix="film-loops-", dir=os.environ.get("TMPDIR", "/var/tmp")); go = 0; state = {}; bad = looked = 0
if not B: print("left out: it needs BROWSER=PATH with our engine"); raise SystemExit(77)
FILMS = {k: zlib.decompress(base64.b85decode(v)) for k, v in {
    "silent.mp4": "c-qBQVQdsd6rQ_lOTkJJPLu@VG}IWSz3$$fZ7HnuS_>r<qEwq0Og4MFbG@azx7*!q?~Wf*2qyi32~k6kk^(<e5KJV&XkrNb5KsxJ2?>G31Wb)$B%%faKk&{syW8F_9E2Yro6gL8Gw*xv&HHBNiV(snE3eC@rXmzXbc7ZahDBD@<19jzCsj=wMhGeDa9TpXFLVW=C%#4jME^=(z;AV@-j4431tDhGGK2w;-?j$qn4!D9L0okIIOXC7Xm`|B>xpEUFfJsDX_XMvZ-tAk*se;l00LH}JNM2&+kxKv)>azRl44A)49gPnTK0jibqg6uA=IX#MU^ut5W>T%?bMrQz2vMdlnj#cY@=q#P_QG1Zkkq70r?x#G9{1AAxhdkN<lY%6m^5pJvC9&1NK;vleuVfyc`kF7K_lcVAUB|+g?-r87=6C@#?;P6B8q&l$2`d0wcNoJzoS+W%`fFGc?6Hx?t*V3bcijmf_Yn{Nt2s)3R$nm1?(5yFG83rE_4fEr4O4Sh9~g^A#?(+O-Y-PkNO*PU(*;kH@Y1>aY-a6Fq#ooZ2r#9M(2@juqwlA9_xpJ?Xaj&}tuo{ER!k`iT73L!0aRepo)s<sUXJQ7hH6@&=6DkYv%f=w+4IBmL^U?+(0GhM?<;_YPOf&f`{{G6+0MGtR4$0DACnRb{bw;HR$NkNtYF`>UM|7x2Z!e_o?60dB;iW)RGRXvA2i6~|b@E=?_kh3*I#G_8HDYgJ<$C;B?UQX(QObZUBDAt?(-879^kWuh^dOk0-T*3^{EW+U`T)D$5T(Tx5k8YPmpR0V7_-IBG8*@i_SDTo}4;o0M2SRzS969+i9jcH@BkP(!;NjN44dX8mTtP(Cwa@ZV7g4BX_GY?Scc|+pZ2m>JKuqx+>#8ZzH!5c!RpKxq57So2N3OqnrY#BsRWD}&;T&pBn9D~I{6?%yX(k3lKxG38I5mSO`@wz!6>tO0S7}R+!l`@INHAb<OHUL2#DVjDQq(R|JbEYDTq%^_cjA6$RWmT|f9&*Mah9ZCw%qNv0L&)=@rs{&75tImi5#<cH07FBdHYr0;iOEHAlGpPf%aSb%lAv4QFv%xnfkuK;K}0%}C31h-N`j>6B*XV>I;=XAIzR_V9(;2xQxXq9Q&3w|BpD(OSzMgKc5GTugP3Um8zMiwS-NhBoM@!53NJpPn*xQ4#v%+Jq+8*bNHd5!^=pqpj%!{Df@u+*i(^>_ir_c^gWyXT1okPHXavshD`a#VT2?Gf9=a7ibL922BZ=iJPOpsL{(JTCL|ts~hvMbzxjqy;wLt6GBYppdisqg`frgq3;>^$Xd~p6E{RK_zUaWK;FC5&7g7od0nHW#x-rbBsy;KQ|CpUH+N1^rff+u#TRv$>DKkBK@7H#_(^#6^-__nU68kQ8N5g*%#UI%dy5XxPM(_K&7i1iNQiZ{kp7oimkpKe2;e{ICxSw6(xB_70BQ(44X7vW^JH{;1_%<v;_JBS_r7)QK_FI_}`u`oUd)$Vc-=lqE4(};PAv6~Je+_R)uXl+LvcJ?}d+NPb1ZbcQF3%^a?p0#ns&3WtkR#b6n_NB;sxuL<)-tQvYPp!If165v|dzkOLw66B~LS-1Cj;(dE4KKcbc5=;@N66m#vg}p)+3URzd%hUu+3WSQ=SMsUd%mn5h&?~w_hb(z#%`@S&@pF2-9+fGwk@|Rc0IRcdF_eI!9}GUXD7zz1HP$v9ko~2FQQxo##_L}^-mhZCqHzmv8-(U-tyOPled2Fltt|EBaV3y`^(<2OMb*<FXET7_a*4B#$s>%UMP#`@*`5-JGrqeV$_c~=#BAt*&BAoe-5sCZ`idvZdjeO*V&HEe+(t<6#",
    "sound.mp4": "c-qBQ4{Y348GpX~X_{u2`;&GpYQdo`l%=`cT|%0s^_oi;ma?>B4Mc(gC!g)hxv|fV?If2Xt?4Kb!H~)rQ(3FDL$I}Mpbc#Ugr*f~f7q(gNt31)O<SR`4Jhk|I<1H<$M5-kweK!hwbI5;_p{&o{QbW7-uHg~o(Umr+M3p7Q&S1?5qbyW{G<?5^{yBpjgPCEHc1Fk)X9uUN`5tO60+nsgdz0r{+Lp)@_rw=;;)8~`ll>|A4B`A)|fqJO=UEUORhZ5LgO;@@~GWiBZ-!Y`$|bMEtf&#);iq!&8jH#Xt1hSzV;}vpM2>lyVIT#6{GlMQWhnz=Lq`RAfFW#iTc#Np~~4b8ZDEm9n?F`HDck}O3{$go@F#m7z$fx*F9ibDFyA{nU*Pfd>*8mRwWg5;g6C*GzN=?rXl#Vik!;DySo<Jh~@b_t}%FRWw!S<<^N1pjN*Ro$dQvLXJ+Z9G~mL_<n9}Km?3qUf1W)-rx?(AQ+K97(UP(ZC%-K(7DJnso%`Zc2dVZ7cC%>rInP$$c0_Rf;{|)I!)<VUegCI^y>l=2KdO0r)cuk?yoh}hoc#%S_MUO}vACBt9{UoHy~(Q=kA11fzRF|&xW~TMWB-)L9`V>aJoXJ9dymK7=h~SrtY^39RiOI(x3jkE94rHxKY;f2&i$qjDgGKD<i!4<VlFU$CSY2E=9b#V*I|AIc%KlzA6N%$0)_yTHvcs6UErqxs;K`};2ng;9yG56uxHJP)BF_xXH)Z!fct^BuoU<N!T{D5xDmJ&NCDpi4grq?&jEh|E)Wu21S|&<z)k?=Gq?xX51`%${|NjAxP(+;>`*tb4ZzqT)UMEXfCIp<fTw|T0E%N6ISt<caKH{A1AGIx6H-rH;SBRFaE39=wV$0=afbPRTm1|h`6OZL(+izprZ$oFdJdy6x@VYAbk4AVsg?x2iu232&N;tsFFU`o_~76xmd)70rBkK9ZpjqwgP>++W@at&Sd07heM{|!UptQIkJZ6a7oHvY8>vT&@s%Dy1s|FY&k;m@5^gE?(V4IFlr&#iN$c~JvKCLNpaJ?TUxn*V0sn!#8v#hxj}qiZN%2Fn{t4jQz!3m*^Fy-!e*yE5IwafN25bgK02%lJ@Dt!40DJ;?4Fkw*pcmK<d>w#X1CVO~at%PPftP`|A#cn%i1HeQT!WBn5ONJdu0hB(h>xP+^8jAM;6=zAV~23mh6VtP9m0_w`X+EU@JrzL06zah|ApL9zQZWJ;f=uO0qkmc3cyD~_+jMWW9FzX(qtK$q7?IKe_gCJQ={}_q4<O;WYE5I6QV`+@L5%|in?g^iWI^&cwJY#LT!)>Z$d-bknk1O@Tw~E==&b3ugm9;zB2IlCtg22`0IPtpJGq1e(OB_^kLgsK{F&ahNjUOi}tXcF)6k&y%7%vBXH>0{)K^?+q>Ar$X0lYl7I(WHGNu<(iR(!MmyW%(Re3}8OzdpJ36MOrXutkP*eD9L^DP^=qQnlr7G~zbW7H<W-lx7DPG`WEZ!5YlNF_uq6uSMtT);lW%(?xOq&uH&7q%*#bT@~aTzJcniDCsHn6%m4JxilL*!zSC`h=ls+^O=B#lTJNrTUhN?fd)6*7jV@<~u*tYt`wBAaOS<a$KG;-aiDuHq_6ytrG-N?bg)9wVlC(@N^*n5@Iq2{5iFwRGB)EUrDyS{VZj8c5N!F+PJ%(zTh2EJ&^)%4Q9F3_(_Ti_SyNT9TpgaDqLhOc?xhQqWYLw`YVDp?u0&gn*;LQ=hcKtCGpZ*;G=WMq3u`HZStJg@CDKO6KWEP=zE=%akOKW~>xinl5FNqneJV1)~n?m^6*p+=gN+iJFGonu3&-gb9o5in8|DG@*uMW<WNC<mJWE=Z3%uMw(SoUnIIHbhvnDB+8D{rEt+mH<~()Yv1`C*S!%9(~@+qi<Nb35#)d!L@a(ByHEF$%s{_4O0)aOru_Wb2QRjqc;wa>W)hpXJo~w>OYdx(JlWbg{(Sz-)Jr48_sj~d|B(3H7gZ8EPMGygr-a2nKlH<wPczHeMYQZD?p>{HeRBTTJ;X;p*cK<|61i{fAvME}!(wJGwX6S0QnS-BgcA3rw;fGnemvALmA83|oF_{XbNdE@>)Y}r?4Q}}VV8XjY-K_Avja<Q_D+}mX8G9X9JZF9e_$V}dH*u|aAT2eGY_|wF%NcBWo~zv?yL`I%VvGhC}m%A+50PIefW`b_G1ovG(SHVAk7C{_DhxQ3k5bh;l#oB3e1+Fw)}igAK_RxH_J*!>62#fAhmnu-#B}zao3jj!aGK`)N|_84UzBXCdOxn{}8$JnVa8zm(-mPJ(L`IZAbIk`8rhk{ySPbZ~M$$FPyz)??Q?w4)!6bVrNxV)R!t^_$m}pF|Ml!H@9u&JJV5>eJ!dene{a(qEb)Q72z1z#KDWV9PJO>)_St$?cTi?YY%*4@8;&?XMC$l*WgdgEkmr1`~}k2ux3?pf0?-r2zTNB_LisbcC)ytY$fjQeYu#2LjHG`=l}Mq%tMvC_e44SzN*#WwMzDxa`s=VzSF+SEUv!%ULpUVuF4#!WTwk&$*!vG*-G}Y^1c5>)oO5}Qgi1@*r*8S%PK-^Avb>4uZaHv)ccT2",
    "sound.webm": "c-pnt4NMbf7zgn84q6IT0fz(4{B~}*sW>#L-z`D_XGJMx!KtWFnc@dnL75W!mI77$7;$Vvaey5vC@2F|L_vcZWkJ!5G2Ik(Dt-%s;X~~0uI0R^%VPE}@lxpX=6HVZbJvpma|8SuP1!yvnDS|7e_mjFpH?jK(HqujmaOziWtYjA_E71fD8wD^f4C}luRWoxNK+j&^b5>isyc*ot*iG#ilW)od1b{`cGWkeI!bj&Pkn7&exRygPwL&zJ+V3{485y^n<{5iLvfO`k6fuU%vv13^b3XM&3Cg=zF%kgBW_rEQBlt@@&-(4&l!6FDhs1wWm!pat0IjUr6h-jht82DVQTnaNd|huh2^)>kLW4+30%4h)9NDzbvdSZXnq5x1&FqVQWW7qbJVKPf~1HsIiVE>`?IAe3DdXJvoTd>lsCj!nwCUjmx#SPgJR;e0h+~;6eXihFR+~9ZmB$1tF4VVofaWX8+G9aKU1pT>={A6e!;$}Y3!9o3|X;kNqo%us0+D%CZn%9SP>E!G}||Ir<d0x?&Uqki$9Q7d&$P5qb_7ZZ!7PuW+!?ZDC+?S&o~;V{;>%oQ<@$jokV)KJm;jrBsXDp^^G&yLyeMCrHJ;IBqtk_4aQ!2`pF4eto6#fwfDU(^Flsyqc>9Z?%$of{Zqrl>cApx%Fg*sy+@W`8lco>jo;NITQ=cR%+=_u|9!d|nV-dPYB_l`dR`+Fnrbd|em!sSv4nuDZaUKzJ?f{EIGiu(bDpa``T810qtF!za(3-T9>`;LTQ5X~6_lx$7u2f@4yr>73f1%e^Aed0yN|4jnR40rGb7@*nF_X?3$|3fyDc?f%LKkYg;64M6|q~^aa(4$^>XhLi;<&jw9GJj&!n}TtxcD+r)}(c>p<p;13qPQ21TW2CNwu&*lmE#<?Evu?MHL%SvHHm5<9ni^{Bj%f{fq-^~^V=m$|N{k8fpPRi|5;yXC_u1Kvfx-j7ionoG0ZiXKneCGE0n5v?~jWW?yh9X-vXx6BB(40HnkEqtAaQ5R~VSU~n>Ag=rR$kbtMH{(X9S9@{olt^f&`t$WZOpUO%OKjR3bz?tX^XVFTlj*S`jI#8P2K@@que9{L+_mYybE`PO(*NkBBJ=SOu15{}mw`Hwuk$gr&T5s~SWRiKXE|3_x1g$yn^T-#EZEN7PAVM`d3=2UQ@K{cXhS^S9)4Ko`Dh0t`~HRh1NW~i7gP>}TD~sER1F%(ejqN9J>MH7t@He3#E`fBqfxg3^^&g-VXDnKOn}WW&*K|9j;7b`o55TUV}31R@}oKqa0Ahff<h1E>mp1KvJNyJc{l_}26(sjwmQuXc1-e@DMNQ1W;Tf07gauS@A}>1j027zUl(H9-#X0*n`zqGrZZkMyOZK`nO0+!ERFru8e?I?0JD;>OE4X49mnGz_ow}AIFp@u<9Jm;BePKR@_zV24YQ!;DPC>CFu*eS`Us|XTW4~ynW@YB7v`{k>y_@dP1(<xM)kC={Py~wSNBhI-T6Q|1*EgY(iI@x1JW~MsZ)^bdJB@B2dQK?6i5?*q#%|8fwTbBu|SO`R+E9038V~SsSrqKfK*8=)dT4vkRJS-)V(l@dHVVE<zcUaFS9RZ;f^L#=L1H@eM{|L3zEI7AldgNmFzzR(nKIlCYF>yS_~u&u@ncS%|O~gEbReOF_4ZEOXq-e4M=y0rKf@<q6A6Qi&PSU*d+1<(gb1&q#@B<P-}o1POK&XX&aC>6HB>3Dg)Bb#L`6|-2l>`#8QhOiA93MhBrb<+#g7zfi#v_QUFN}q%dL$Bp-1ikdlZc5P-yaKsrP$fgmKV1=4TC639W~mxAPgNF@i5g&YO~$&*+DX~@A3)L}qX5vwbKgn^VuEM)*GA4vO%rBgt<BIHMhI^;^*NX@jp&iriObY{ADMeHVZl{xxYZG2}@W2=Hovkv!w(+Qj|GDp%|a3n(oM>3qynE;$X;3x?lkb)$!z*$G=fD9zb1Wpd20}_zr3~*`)9gu${4}sH0=z#R&=qfml1IZjmkbN8{f?5eoe?oIHaN>XyOXzF{&K}_GB6Ny@a}GFX37u=ec?z6oWR4RhI8OZp$H|@0@dVCP;3x<kkanCjz=<YwK-O{E2AppR9guXK%79Zz=zyH#bOSgK2py1eq$0tQx{^6kka48o35`?%%*li%cv2%>1{@8clL(x2;A|&!_;i!AGnZYJBkL+|uL0GX7jci{(<^qAV03ItJEmIn^w4JP@;9vaK(h",
}.items()} if not sys.argv[1:] else {os.path.basename(f): open(f, "rb").read() for f in sys.argv[1:]}
CASES = [(f, "loop") for f in FILMS] + [(next(iter(FILMS)), "loop"), (next(iter(FILMS)), "script")] + [(f, "disk") for f in FILMS]
PAGE = """<!DOCTYPE html><title>film</title><video id="film" width="320" height="180" src="%s"></video><script>
const film = document.getElementById("film"), here = %d; let rounds = 0, last = 0, begun = 0, tops = [], turns = [], at = 0, media = 0, error = "";
if ("%s" !== "script") film.loop = true; else film.addEventListener("ended", () => film.play());
film.addEventListener("playing", () => { begun = performance.now(); }, { once: true }); film.addEventListener("error", () => { error = film.error.message || "the film's error"; });
addEventListener("click", () => film.play().catch((e) => { error = "" + e; }), { once: true });
setInterval(() => { const t = film.currentTime; if (t < last - 1) { rounds++; tops.push(Math.round(last * 10) / 10); } last = t; }, 40);
const each = (now, picture) => { if (picture.mediaTime < media - 1) turns.push(Math.round(now - at)); at = now; media = picture.mediaTime; film.requestVideoFrameCallback(each); }; film.requestVideoFrameCallback(each);
setInterval(async () => { const next = await (await fetch("%s/talk", { method: "POST", body: JSON.stringify({ here, error, rounds, tops, turns, at: film.currentTime, long: film.duration, ready: film.readyState, since: begun && performance.now() - begun }) })).json(); if (next !== here) location.replace(location.protocol === "file:" ? "page" + next + ".html" : "/?" + next); }, 250);
</script>"""
def page(k): return PAGE % (("/" if CASES[k][1] != "disk" else "") + CASES[k][0], k, CASES[k][1], f"http://127.0.0.1:{server.server_port}")


class Pages(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(s, *a): pass

    def send(s, kind, data, code=200, *more):
        s.send_response(code); s.send_header("Content-Type", kind); s.send_header("Content-Length", str(len(data))); s.send_header("Access-Control-Allow-Origin", "*"); [s.send_header(*m) for m in more]; s.end_headers(); s.wfile.write(data)

    def do_GET(s):
        name = s.path[1:].split("?")[0]
        if not name: k = int(s.path.partition("?")[2] or 0); s.send("text/html; charset=utf-8", page(k).encode()); return
        if name not in FILMS: s.send("text/plain", b"no", 404); return
        data = FILMS[name]; kind = "video/webm" if name.endswith(".webm") else "video/mp4"; part = s.headers.get("Range", ""); more = [("Accept-Ranges", "bytes"), ("Cache-Control", "max-age=3600"), ("Last-Modified", "Thu, 01 Jan 2026 00:00:00 GMT")]
        if part.startswith("bytes="): a, _, b = part[6:].partition("-"); a, b = int(a or 0), min(int(b or len(data)), len(data) - 1); s.send(kind, data[a:b + 1], 206, ("Content-Range", f"bytes {a}-{b}/{len(data)}"), *more)
        else: s.send(kind, data, 200, *more)

    def do_POST(s):
        o = json.loads(s.rfile.read(int(s.headers["Content-Length"])))
        if o["here"] == go: state.update(o)
        s.send("application/json", json.dumps(go).encode())


def until(what, seconds):
    end = time.time() + seconds * LONG
    while time.time() < end and p.poll() is None and not state.get("error"):
        if what(): return True
        time.sleep(.05)
    return False


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); server.daemon_threads = True; server.handle_error = lambda *a: None; threading.Thread(target=server.serve_forever, daemon=True).start()
env = dict(os.environ, HOME=T, XDG_CONFIG_HOME=T + "/.config", XDG_CACHE_HOME=T + "/.cache", XDG_DATA_HOME=T + "/.local/share")
x, X = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6"); x.XOpenDisplay.restype = ctypes.c_void_p; d = ctypes.c_void_p(x.XOpenDisplay(None)); now = ctypes.c_ulong(0)
F = T + "/.fonts"; os.makedirs(F)
for name, data in FILMS.items(): open(f"{F}/{name}", "wb").write(data)
for k in range(len(CASES)): open(f"{F}/page{k}.html", "w").write(page(k))
for disk in {"disk": (True,), "network": (False,)}.get(os.environ.get("ONLY"), (False, True)):   # a page from the network can't go on to one from the disk: a Browser for each
    mine = [k for k, c in enumerate(CASES) if (c[1] == "disk") == disk]; state.clear(); go = mine[0]; p = subprocess.Popen([B, f"file://{F}/page{go}.html" if disk else f"http://127.0.0.1:{server.server_port}/"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for k in mine:
            name, how = CASES[k]; state.clear(); go = k; there = until(lambda: state.get("ready", 0) >= 2, 60); time.sleep(LONG); X.XTestFakeMotionEvent(d, -1, x.XDisplayWidth(d, 0) // 2, x.XDisplayHeight(d, 0) * 2 // 3, now); X.XTestFakeButtonEvent(d, 1, 1, now); X.XTestFakeButtonEvent(d, 1, 0, now); x.XSync(d, 0)
            until(lambda: state.get("since", 0) >= FOR * 1000, 2 * FOR + 20); s = dict(state); secs = s.get("since", 0) / 1000; long = s.get("long") or 0; most = secs / long if long else 0
            good = there and not s.get("error") and secs >= FOR and most > 2 and secs / (long + 1) - 1 <= s["rounds"] <= most + 1 and all(t > long - .4 for t in s["tops"]); bad += not good; looked += 1; way = "from the disk" if disk else "by its page" if how == "script" else "from the cache" if (name, how) in CASES[:k] else "over the network"
            print(("   ok: " if good else "   BAD: ") + f"{name} {way}: {s.get('rounds')} rounds of {long:.1f} s in {secs:.1f} s, to {s.get('tops')}; the picture stood {s.get('turns')} ms at the turn; at the end at {s.get('at')} {s.get('error', '')}", flush=True)
    finally:
        p.terminate()
        try: p.wait(20 * LONG)
        except subprocess.TimeoutExpired: p.kill()
shutil.rmtree(T, ignore_errors=True); print("NOTHING TESTED: no case has that name" if not looked else "ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad) if looked else 2)
