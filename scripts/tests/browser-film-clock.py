#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The clock and the knob in a film's controls tell the film's time, also at its very end (our engine's patch 0315), and when the engine lets them rest while nobody sees them (0314): read from the glass, not asked of the page.

  BROWSER=PATH browser-film-clock.py      with a G4's own Browser of update 26 or later (before that its bars stayed in full screen, and the film can't be read) and its engine, on the X server there is; about a minute and a half on a G4
  WM=COMMAND   starts this first, for a screen without a window manager: without one nothing goes to full screen
  LONG=3       for a slow computer: most waits this many times as long; PICTURES=FOLDER keeps the clock at each second

The film, black, 20 seconds, carries each picture's number as eight black or white fields after a green one. In full screen WebKit's controls stand over it. First the film stands at each second in turn, and the clock's pictures are kept; then it plays, and the clock
on the glass is held against the number there: with the controls shown, after they were hidden, stopped by the page meanwhile, and with the time that's left in place of the length."""
import base64, ctypes, http.server, os, re, shlex, shutil, subprocess, sys, tempfile, threading, time, zlib
B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1)); KEEP = os.environ.get("PICTURES"); bad = 0; said = []; todo = []; wm = None
if not B: print("left out: it needs BROWSER=PATH with our engine"); raise SystemExit(77)
FILM = "c-rllc|276|HsdaB{H(Fkz=_Pp&8ofJ4LeGQXxx=FlJ#go0$<UGNP!sv`Zx^#YHG7t*YBiH!dlqJ!OrW_EcB%`<!L!<lf)+zu)ii{p0K5obx&F&-?TK?9b0@4g^6kN4iqPl?eF|M23(jxLg=3m^8j<5)Fbh)A&N+3J8LD{1ve*=!ZX*UI>~GLnH|K|Nck%(QEj-2lQ|M$PlD)R4Qh~fpoYu4y{w=@6kZL(7&(epXwzcw;J@-j?I!vz|(@wlSsdpK;mlPWi`g~SzHE4z<k#5zK;j3f}xP#&=;pz7Ei3qS;1woiJqb0UFgRUuy}05XT%LYSHJ-Y!xelqD6yG#EG*B0C1!I7-Jm3hc`%k9u|*<{=7ID%iB!TO_*5X1_P-1T((xL|4<!7Q1|xsqKZWK@b91IqX)uo)o#ZlQ5}}BxLILisz{`s?&%;R30hz~uXB`<XY;KliBD11_+zOMbdA1}-J+{{?eJ;{ST@gbf!W)5HhS5?nKEj$6%HR?yI{M1SHb9Unl7>O2ly+4-&lOzAi0%TlQJLS%;e)4v#~6=4bs@rvQN`o_2jm+<KekudcU9=W{rGP`{*U@$0rnG<u+Q+lhCEd!fxK0O4G-)p{@@t~E+cU1fy;n!8RK@OLK^;5+D!0w1N@0xqrqi{=bPfbCitaHPaS4ABGhL@h@-6EkYG0=_}dU{APx!X`~+~B<8_Z77RLyGIuT+R4(l({9(}yL0X`o3|ByBuR=)wBr%&)P!0R_6w80pUV@Rmmme6<bB#i*ipNI7WX_qdc9wd$<o@Y)NYvp*E66U~?FxJF*P>zW`9>bV0zr*8L;Aum`I?=_S%Klgq<`bEZv3MITaJv~HUl|*DcP7+nOjuV&1m7{Z-GGoce5@^o%_lL2^0LG0P?psrjH@9bjvisX7)qo};rIQdc^o_$2`nk15*G8>=o9&~CMp7;BE$@lh(|n-9l4n7uq%}ch3JXTKntTA7#z(Ua5PT^Co^*RX>i1BZ~&UR@qrUiNJrJx6pCLTc=w&_zUy~#r(-*O*Y>3xIlf^hm?;#qVH!w^U1`*5uq%yCbK|&y3_oY!FmYahx3AMA*fZ1%c(T|`kl`g1t>m#eQrLw`b#-!~y0`*ktW+v;pExlwG0_<jG(sLj;4Bo!OhjsNj+OFxz(**Oa)knkJIrK6GnjN53`7f^HU(y}qj^GR9G&J)b*I7%0fV<v!lqM`z<UzSl?L<K^aOq^EJ=t4DH;_PNmhcw;2tSv(P_?9Pzu~&J~xTYibP|AB9UT-AcjqMnFKRq#X>$K5-AHy#cUprE1|o<(~_pKm{K|wX2$cuoyBIbRtW{50L_s`gE<U|G*Tpq<BC8bJV3lCQpn***iyQa3oMNlgAx+@B$y`@#xY{SOQh09gC#sJll|R5g#}`?4knk+kRt8i3Z!f?j{%&3J(`ywW~_{43i%=i+9EJWK+$pqAOvs}GY}t+n89aD=+ofnNYP4==CVL1q9YkBhDeI0qPYyDCa`wcpkJ<VBAXi%D~$$~2}Nu{WQ<S*axtR_6o_N51hMIpsdy?9$V~cVSi)or*vteeeG(N$>qZ7t%$CH0!eVCRx6UF3#Y{R=%z^npud$I%ffu?fm<l)^=?b0dJOw00NL=*ENTN@10||+gEdt}l6@e)N3j)j_sEZK~rXQJ0NCsB$PIhK0loDIrnscbPnq0r6*?B`zV^aMQ?J)my_3mcJ{c~54RQKsa8+|50X`3&|cI-W<sjZh0|8#fhX%DGg;*6mpckk=0g^Mk}#w{ArsMu!%Juih0!ftEV_-QS*bkoXP%!uy)dQOogQrj3lDyvOvM?muQXDtxL-jv_l;Pol&_cN8FcU5SRyCKq6lfV_xyB!}*ssk-s=$WtSl%qIzE&EVO+O6$LAIfIT<_@Gj-h4L8=1?nxbF;^&d~sf8>D~6wecnUAEOX8Ye2^)qVOZVxgDeoIkl)Vy`doHl&63?V_vc@+NO{&gcRg~3>UkFEX6RWx6V7}W7PkCh%NlE7)Fu^}j?MH^^fky|s>}ce9boVQhL?-RP)>yHIF6e*h|gJ9fopzZ3~s9M^HOweKgxuUXw5`$1x!uA)LWe_r$nr7=yv>sR0^yw5XZHpYsXEe!Nvgy(MSbm+NkTg>39D4qLG7~dY<{_KTjr;Z@A=H?XhkC5TZA-@x5z31dVgs?4eQNpTRG^a5Zf6IctUITw5fvu4jRD#c#en6Ata^^$oS$*@CsfeqNET;zgiy{29^oH|K+Ou{PNAf%SpkpT3*x-$86ogrvZjjk-=`%4fxgcsaJlV@<Pf+^VaP2b|PA*5O~xz&dL`0BrrYJ>K8bDBFy=IZzO{(D?@MpHER=gWDW|ZNPSoY-w=)ja1}J@XVjUJwYbl1KlDi_Ka~aw%U=?UW%+gBhLbt#%eu9N07(*R;Z5}YR`$?CBvHQ&MQfu*>_yBeWSlXS1lQVJTPV<#=-m)ufaLgRG)hHD6Gfs<%qrY^yH{=zP|U?rC8_O2U>L%op(QIzIDxgU-Lx64Kq)t0CRV?#cTig{eZf$_^3^H1m>>dU;Ju)_fYPUTybZA%z24d`=Zx1-IvxOzkEFN|CO2TA*-#e@jncWP~^1+oBnl7^Zw;?kc(#8av^Ax{-&l?X+D=K?|!XYs~38~`T$agXMxwiYduBJFK=?bb|&ly|CEZ=F*mChY5jA%$+q{?XLNtsjGN1W`RR<M{h7<owuse3>#>2E+lY9dtTJg#*1E;!W0T`gnVmkf^T`tD@+ZbExXBTi2JE<n4zkUuSW$m}VCsrmXUhw#FGObmOqf3p82ekAOoH|grN&?rHm{@t=^olYDCNkQK$irwKqRbZK?ucvc1lm)1DW8jpWU#L3ooBzt<%@qrGH?|)Ur(fi&)(7Mqurj<Z8Qod;kw`d-wq2*%F!WJGkj2`A^JonPV_$Rq>UHJi5p<5OZAS4{R?hTfe+oyWGnNUlPlBh-2ZV14})B|D6$qb#qx3;<>9dF*w&6S*c?@^CQMLp{>W7uj(tiI3DT`{i!wNu-R*D*RTh|XIVY9c(S~zsaH)6i_ULcVyz<&RHvK>ItAH2!RA0fVWrRPtunkkPHkG!8(2?-NC9@HOg2JMVENGEb!S|{)K+;v!`RF#Zq`)Ax()QP%VCEuvpnBNo_8I?uedyjYddvJzJUL*XU5&I(Kc<LCLAmr>P_B$u_Jklw6<($<6NGjhU>cAB%2)$KR16Aq?6AFHBuLJI_xPkK5nRPG~<t|FRLz`_Ptf`{Lee9AJ0)w-PF7!CRI>;S{72jW7n~eQI$b3!=%N~uzqw+R6A$AO#}JOg7npj)7o41BtF-i5jc0ip)I0e;Xu~-^t}n!K4qx3C-`3YqGwY3@N-&<dFIFy!L##UBn3KLch}x<S=F2~XT(6)ZT+5wCXMCeLg#PYXi;8$M+K}YvyOl<&kBR4TxbJBGY;c(LD_yAJ%w*h$q+QEZY@Nv>^pyXd6?^4yNIaXQQMd44<PysFgHif3hZ%V6gPS1&_*}czj7&yunleMj6n5x|EvoKZ{;_-ups2)h6%9GN9==J=AR3D?ZBQ)4NvnR@$oDHl6CRjucNYz`d3_Eyy>0Cqf`QqJKIwZ6xL5YK;UtA){2^Dm1Q1<Y7dA!*14$de5h%f>I=*j<#BhGBxL@;;i$a_5Qx|lh>Y!Wl}OJ=GPA(ubsPEd5xsANZs;4Qa@w1Qu)_tV@h`8p%)2V}%S`md!HM9wuiU$7WRurnoUa&*<5U9NN~Yio8AWkl?X|_)K0EOKpcw9aLSuZCIYbdD-0nCcG^<??Tcaq2yTbSSa6YZQu?Dh4_Wvjx#QiO&s$P+ipDTtxVEBhEjWW0=@0ONXZuML2K*Z=<t5O?t5sQYBx5L%{X@gTC))I`lEz8)pR62~8LV(-Fm@hNmf|Wv1J78U*k*7L<mBJ`n7*R1)r4ob<28!7Js~a~#?hxAZF~j(J_ysG@Cw7_KgHk%~I%P4og)x-wI-hDjtxo+Sjz$Ee@`YyRXMDWtD`Z%WC`KR59k=r2P4YdgStvr~3-Xq?=v8ADl%Mi|V`u6qrnm*cXa8+&185%}2&JcdL1p@2uKEyeLfP4%>T?tl*8ej)ll%12R%5FJMQ2CgVPlTd^+o7uq@#pq<-#Nelq$n{ijcGO<KwBPYwmYPDOWPa&WrChbL@4$Kz%Z7$WeH9wsU&PM{t@V<OB=8u+<qt_l2$!oH|vx=Q8W#>j~WK&JtGE^^WQVCab@5bHxH%4d?@fv$Ul5w};qLLBV<7$I<AjA6Y=)X5ZjC=Xj?a4-}?4I5)eqVlSIRX0HG<RS>0V_5aAs(ls(Odvm}|;eOA1^3{DFEwsh`{;!;FoeUUxO8?l0IS1OF&!*T6-jCB-kXhf(Nq>1tJ$=8%M}>5>?G*Vf{WV3q+CzRlmwV){X`tq`{%vn5TG{*q4<6o%xS#l3`!CSowm|*36CJZlQ~1-SO1_xb2J0kmnRPW_+x25%FSkUj)Njo@cJTuQjcnQWzF|Ej?QSF(8E;(HR!!4g9KAKuXrfUxJzng_x$CE4_-6kD)lWe;EL8+s_p8;(3Yi+EclCIX`t5LS^9?46e%I!d+ma|p$UW8Hq59lpRYLe8aUORpEC^1?*-eCMtxC@E=>en8_wrIx2~h1h*gg5($NW97YDU*tL<M<Z48fq<Y#U=~dQWDvn~ZRZq7=B%{H^%3qBMQMoVA?Uv=PSk2`+6Fhff9P5;*!I`rz4-Gv-WiPU}HF%M&<y<Vk`*?PUyWss3q*z2MBy-i%c<jzoO^ZLUlCz8rK9p%{I}v&|oTVR|AcJm&VyXJ-r%*csz6l|xsrwbei;G^l|iphOR>*C<mv-zzS+ZMS`CGMb)o2v@_|Xo-^SqN`>tP-!Y|MHMdpex2lYu>Nxt47%Smu8R875AOr3u(+7W<+s1*T%qY3*S4rOVe1~_YlCV*|2Fv`$>bjptK9l#IAZ%NpNHG|&e<K5v8I(CUgoh17vUIeD}%RrTK`n!4xuzPz>zD@UGC!3tK+i<(&FM~OzS2u4M^XnbsRRv<trw3AJ^E{j90rPQ=3Q7y7Ilv=83JDFL;nU;|Hxv8rYj?`xvsy#d?H-7&w;<>`WbxO17Vdk+`&OS%)4(ch>o&l^P(fYScE8WOcBy^@wZROIzAR_ttOjA6K^Rf(}+2hUKD|JRO&1Lo$szY^*UZ`{ibQ`r?6}Df&t<7sb>ZJ&=|L#b3m%7@Uu|wtiKm=!w*maovgn`p(|06IRf%RBWy=L?4;t<}*@7cceWu7e5#<PB(YfP8}R2`vXCz>EB5`kL}ub@eVqV7^<J~`vbPxRb{Z-t6dJ@q86p~HQr5q^^=qmT+|}C?s7kSb7tWV_z})!T<MbXv-_~Ego8Rt?F9~Qgwq4o<)2Xp?QiNff?1@bHbUqD%cQ=Wr&nL$q3h`Hh+d?2>$W4(I0L1sow4wk_bus{C@4in0QAd!Q4ytXCJ^~NLD<SeeU6EnqI0dF=^zBj=08u^jyNRV<7RD<J&Ue*sNT?Y=Dm8^81sMGJ+{z%VY7bL(J+}M-(%*rwbDzZ8J2<auRiPc2!=eZyrxr)mRE}&=f5f%U30eO-fnV(p5x{<shSab@~^%kkJ0Z{LzY$q?<~`?ogQK66%v?z_T0|B#btA{RolCEZ8<I3L(7<AGb%4|iB_)}Sek(<?)TQ4J?@d0U@SwWZ;Q{v^*hRf-63xdtL?l@>|DT&B2PYD9C%9aY#r5OtQoq>l-ifmQ&#o4tmIzfzT<2yA19o;D5xujd@rs1eR{HtfsoAToA}L_^k2$<HRWofOud*$>5K2mo(67mC>k`xf7xTQx7lR!>o@6EA)eUk!Gv$N<@hNNyGbhe!GOu$x*FHYE4xm;J7Z>r#l@6w_Gq46$o)$lc|O6w?C_)XRsEomN$S+1Kd@P`3Vw9uglqcU=#qrwT?cA=)?>eIQSG}m|Mumnn}4b1>ZKCCMfBBdnwMTw(Dh2Q4!5HEH%>TEJW(yTWke(4V?<wV#;L-C6PmX@ap)j?jOctM_``mQImrP3n1O=&&fbZ^hl`<Te3xTFIP%$v+WB?$^{IsK5&g|w?FK6GDCW(7q_pkQSCExiGkvFMaXq$;P*$UR|1)ef)=$R_*SjdC8#XQMO;X`tu~9;Ix%1!d`z_$w4*a_Xis$CHH>b@{Z$hy#N-2!DAG;k9;Q6C6wj$5b{81T~J$^DK7dIh59vJ=3x!9u!ht`k6_~lQtU8W9VT~!iz!lC^QxrGKIT>T>KeObJ)`RPdXH`g~o%!p{*3QuC-EJnEdva-%{d>hr9hcgqC#MP5Gz96}0Y2ro{x@{jH6tozW)Du4|$U}eLs=w<jq~k|G?tm?Oarw?C5FPo>1`k8-?36PF549o7m<>%<HI4DD_po*JO(j20Yxx|7F8xtT@YaMpoT%=ETTtxIA&m?sB@&t2dfH?6{(oSuj*_`{UV^b28m2^PT)g4I{FzjAbt<KCe@n$kFH_1OHtfT=YpvK_U4VW=(?+rDlk%v``@^&jB5<osN5nmLEM13x7{q|PAU$K~b-E15kpBVbfF!B"
PAGE = """<!DOCTYPE html><title>film</title><style>body { margin: 0; background: #fff } video { display: block; width: 640px; height: 360px }</style><video id="film" src="film.mp4" controls></video><script>
const film = document.getElementById("film"), say = (what) => fetch("/said?" + what), wait = (ms) => new Promise((done) => setTimeout(done, ms)); let begun = false;
onclick = async () => { if (begun) return; begun = true; film.requestFullscreen().catch((e) => say("wrong:" + e)); await film.play(); await wait(1500); say("plays"); };
const to = async (t) => { const there = new Promise((done) => { film.onseeked = done; }); film.currentTime = t; await there; };
(async () => { say("here"); for (;;) { const order = await (await fetch("/next")).text(); if (order) try { await eval("(async () => {" + order + "})()"); say("done"); } catch (e) { say("wrong:" + e); } await wait(150); } })();
</script>"""


class Pages(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(s, *a): pass

    def do_GET(s):
        kind, data, code = "text/plain", b"", 200; part = None
        if s.path.startswith("/said?"): said.append(s.path[6:])
        elif s.path == "/next": data = (todo.pop(0) if todo else "").encode()
        elif s.path == "/film.mp4":
            kind, data = "video/mp4", zlib.decompress(base64.b85decode(FILM)); part = re.match(r"bytes=(\d+)-(\d*)", s.headers.get("Range") or "")
            if part: whole = len(data); a, b = int(part[1]), min(int(part[2] or whole - 1), whole - 1); data = data[a:b + 1]; code = 206
        else: kind, data = "text/html; charset=utf-8", PAGE.encode()
        s.send_response(code); s.send_header("Content-Type", kind); s.send_header("Content-Length", str(len(data))); s.send_header("Accept-Ranges", "bytes"); part and s.send_header("Content-Range", f"bytes {a}-{b}/{whole}"); s.end_headers(); s.wfile.write(data)


def ok(good, what):
    global bad
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; return good


def until(what, seconds):
    end = time.time() + seconds * LONG
    while time.time() < end and p.poll() is None:
        if what(): return True
        time.sleep(.02)
    return False


class Image(ctypes.Structure): _fields_ = [(n, ctypes.c_int) for n in ("width", "height", "offset", "format")] + [("data", ctypes.c_void_p)] + [(n, ctypes.c_int) for n in ("order", "unit", "bits", "pad", "depth", "line")]
x, X = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6"); x.XOpenDisplay.restype = ctypes.c_void_p; x.XDefaultRootWindow.restype = ctypes.c_ulong; x.XGetImage.restype = ctypes.POINTER(Image); x.XDestroyImage.argtypes = [ctypes.POINTER(Image)]
d = ctypes.c_void_p(x.XOpenDisplay(None)); now = ctypes.c_ulong(0); W, H = x.XDisplayWidth(d, 0), x.XDisplayHeight(d, 0)
def move(px, py): X.XTestFakeMotionEvent(d, -1, px, py, now); x.XSync(d, 0)
def click(px, py): move(px, py); X.XTestFakeButtonEvent(d, 1, 1, now); X.XTestFakeButtonEvent(d, 1, 0, now); x.XSync(d, 0)


def green(l, t, w, h):   # of each point there, 0 to 255
    q = x.XGetImage(d, ctypes.c_ulong(x.XDefaultRootWindow(d)), l, t, w, h, ctypes.c_ulong(0xffffffff), 2); i = q.contents; b = ctypes.string_at(i.data, i.line * h); big = i.order; x.XDestroyImage(q); return b[2::4] if big else b[1::4]


# The controls stand in the middle, 25 points above the screen's lower edge; places in them:
BAR = (W // 2 - 234, H - 100, 468, 75); GONE_BY = (10, 48, 36, 18); LENGTH = (418, 48, 42, 18); LINE = (46, 57, 374)
SCALE = min(W / 320, H / 180); LEFT, TOP = (W - 320 * SCALE) / 2, (H - 180 * SCALE) / 2


def number():   # the picture's, by its fields; None: not to be read
    g = green(0, int(TOP + 8 * SCALE), W, 1); at = lambda k: g[int(LEFT + (8 + 16 * k) * SCALE)]; return sum((at(k + 1) > 128) << k for k in range(8)) if at(0) > 128 else None


def bar(): return green(*BAR)
def clock(b, place): l, t, w, h = place; return bytes(255 if v > 105 else 0 for r in range(t, t + h) for v in b[r * BAR[2] + l:][:w])
def knob(b): row = b[LINE[1] * BAR[2] + LINE[0]:][:LINE[2]]; k = [i for i, v in enumerate(row) if v > 235]; return sum(k) / len(k) if k else None
def rest(): move(W // 2 + 40, H // 2 - 60); time.sleep(5 + LONG)   # the pointer; the controls go after some seconds


def do(order):
    said.clear(); todo.append(order); good = until(lambda: "done" in said or any(w.startswith("wrong") for w in said), 20) and "done" in said
    if not good: ok(False, f"{order}: {said}"); raise SystemExit(1)


def standing(place):   # what the clock and the knob look like at each second
    clocks, knobs, strip = [], [], b""
    for k in range(20):
        do(f"film.pause(); await to({k}.5); await wait({int(250 * LONG)});"); time.sleep(.3 * LONG); b = bar(); clocks.append(clock(b, place)); knobs.append(knob(b)); strip += b[46 * BAR[2]:68 * BAR[2]]
    if KEEP: open(f"{KEEP}/clock-{place[0]}.pgm", "wb").write(b"P5 %d %d 255\n" % (BAR[2], len(strip) // BAR[2]) + strip)
    return clocks, knobs


def follow(name, seconds, place, clocks, knobs, limit=1.0):   # while it plays: the clock against the picture's number, the pointer moving
    behind, off = [], []; looks = unread = moves = 0; begin = time.time()
    while time.time() - begin < seconds:
        if time.time() - begin > moves * .7: moves += 1; move(W // 2 + moves % 2 * 9, H // 2 - 60)
        one = number(); b = bar(); two = number(); looks += 1; c = clock(b, place); k = knob(b); time.sleep(.03)
        if None in (one, two) or two < one or c not in clocks: unread += 1; continue
        if two > 190: break
        s = clocks.index(c); behind.append(max(0, one / 10 - s - 1) or min(0, two / 10 - s)); k is not None and off.append((k - knobs[0]) / (knobs[-1] - knobs[0]) * 19 + .5 - one / 10)
    ok(len(behind) > 10 and unread < looks / 3 and max(behind) < limit and min(behind) > -.35 * limit and off and max(map(abs, off)) < limit + .6, f"{name}: {len(behind)} of {looks} looks could be read; the clock is up to {max(behind, default=99):.2f} s behind the picture and {-min(behind, default=-99):.2f} before it, the knob {min(off, default=99):.2f} to {max(off, default=99):.2f} s off")


T = tempfile.mkdtemp(prefix="filmclock-", dir=os.environ.get("TMPDIR", "/var/tmp")); server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start()
if os.environ.get("WM"): wm = subprocess.Popen(shlex.split(os.environ["WM"]), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); time.sleep(2 * LONG)
p = subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/"], env=dict(os.environ, HOME=T, XDG_CONFIG_HOME=T + "/c", XDG_CACHE_HOME=T + "/k", XDG_DATA_HOME=T + "/d"), stdout=subprocess.DEVNULL, stderr=open(os.environ.get("ERRTO", "/dev/null"), "a"))
try:
    if not ok(until(lambda: "here" in said, 60), "the page is there"): raise SystemExit(1)
    time.sleep(2 * LONG); click(320, H // 2)
    if not ok(until(lambda: said and said[-1] != "here", 20) and said[-1] == "plays" and number() is not None, f"it plays in full screen: {said}, picture {number()}"): raise SystemExit(1)
    clocks, knobs = standing(GONE_BY); steps = [b - a for a, b in zip(knobs, knobs[1:]) if None not in (a, b)]
    if not ok(len(set(clocks)) == 20 and len(steps) == 19 and min(steps) > 0 and max(steps) - min(steps) < 2.6, f"standing at 20 seconds: {len(set(clocks))} different clocks, the knob goes on by {min(steps, default=0):.1f} to {max(steps, default=0):.1f} points"): raise SystemExit(1)
    do("await to(25); await wait(500); say('at-' + film.currentTime + '-' + film.ended); say('of-' + film.duration + '-true');"); time.sleep(.3 * LONG); b = bar(); places = [w[3:] for w in said if w[:3] in ("at-", "of-")]; ok(len(set(places)) == 1 and (knob(b) or 0) > knobs[-1] and clock(b, GONE_BY) not in clocks, f"standing, and put to its end: it says {places[0]}, the length is {places[1][:-5]}, the knob is {(knob(b) or 0) - knobs[-1]:.0f} points past where it was at 19.5")
    do("await film.play(); await wait(1500);"); time.sleep(.2); n = number(); ok(n is not None and n < 100, f"and from there it plays from its beginning: picture {n}")
    do("await to(1); await film.play();"); time.sleep(.5 * LONG); follow("playing, the controls shown", 8, GONE_BY, clocks, knobs)
    do("await to(1); await film.play();"); rest(); hidden = not any(clock(bar(), GONE_BY)); time.sleep(2); before = number(); move(W // 2 - 40, H // 2 - 90); begin = time.time(); first = None
    while time.time() - begin < 5 * LONG and first is None:
        c = clock(bar(), GONE_BY); n = number(); first = (clocks.index(c), n / 10, time.time() - begin) if c in clocks and n is not None else None
    ok(hidden and first and -1 < first[0] + .5 - first[1] < 1, f"hidden ({hidden}) and shown again: " + (f"{first[2]:.2f} s after the pointer moved the clock says {first[0]}, the picture is from {first[1]}; it was {before / 10} before" if first else "the clock can't be read"))
    follow("and on", 2.5, GONE_BY, clocks, knobs)
    do("await to(1); await film.play();"); rest(); hidden = not any(clock(bar(), GONE_BY)); do("film.pause();"); time.sleep(1.2 * LONG); c = clock(bar(), GONE_BY); n = number(); ok(hidden and c in clocks and n is not None and clocks.index(c) == n // 10, f"hidden ({hidden}), then stopped by the page: the clock says {clocks.index(c) if c in clocks else 'nothing that can be read'}, the picture is from {n and n / 10}")
    do("await to(7.5);"); time.sleep(LONG); length = clock(bar(), LENGTH); click(BAR[0] + LENGTH[0] + 20, BAR[1] + LENGTH[1] + 8); time.sleep(LONG)
    if ok(clock(bar(), LENGTH) != length, "a click on the length: the time that's left is there"):
        left, knobs = standing(LENGTH); ok(len(set(left)) == 20, f"standing at 20 seconds: {len(set(left))} different times left"); do("await to(1); await film.play();"); time.sleep(.5 * LONG); follow("playing, the time that's left", 7, LENGTH, left, knobs)
    ok(p.poll() is None, "the Browser is still there")
finally:
    p.poll() is None and p.terminate()
    try: p.wait(15)
    except subprocess.TimeoutExpired: p.kill(); p.wait()
    wm and wm.terminate(); shutil.rmtree(T, ignore_errors=True)
print(f"{bad} BAD" if bad else "ALL PASSED"); sys.exit(1 if bad else 0)
