#!/usr/bin/env python3
"""Tint app icons: every app of ours in shades of each accent. The tile takes one of four steps, white parts and black
stay, every other colour keeps its lightness and takes the accent's hue."""
import glob, math, os, re, sys
H=os.environ["G4_ICONS_OUT"]; ACC=dict(blue="#1577f0",purple="#9b45ae",pink="#ea4c93",red="#d63a3e",orange="#ee7a1c",yellow="#eab010",green="#55ab3e",graphite="#667080")
def lin(v): v/=255; return v/12.92 if v<=.04045 else ((v+.055)/1.055)**2.4
def unl(v): v=max(0,min(1,v)); return round(255*(v*12.92 if v<=.0031308 else 1.055*v**(1/2.4)-.055))
def lch(h):
    r,g,b=[lin(int(h[i:i+2],16)) for i in (1,3,5)]
    l,m,s=[x**(1/3) for x in (.4122214708*r+.5363325363*g+.0514459929*b,.2119034982*r+.6806995451*g+.1073969566*b,.0883024619*r+.2817188376*g+.6299787005*b)]
    L=.2104542553*l+.793617785*m-.0040720468*s; a=1.9779984951*l-2.428592205*m+.4505937099*s; b=.0259040371*l+.7827717662*m-.808675766*s
    return L,math.hypot(a,b),math.atan2(b,a)
def hexa(L,C,h):
    a,b=C*math.cos(h),C*math.sin(h); l,m,s=(L+.3963377774*a+.2158037573*b)**3,(L-.1055613458*a-.0638541728*b)**3,(L-.0894841775*a-1.291485548*b)**3
    return "#%02x%02x%02x"%tuple(unl(v) for v in (4.0767416621*l-3.3077115913*m+.2309699292*s,-1.2684380046*l+2.6097574011*m-.3413193965*s,-.0041960863*l-.7034186147*m+1.707614701*s))

def fit(L,C,h):          # the strongest colour of this hue and lightness that a screen can show
    for _ in range(40):
        a,b=C*math.cos(h),C*math.sin(h); l,m,s=(L+.3963377774*a+.2158037573*b)**3,(L-.1055613458*a-.0638541728*b)**3,(L-.0894841775*a-1.291485548*b)**3
        if all(-.002<=v<=1.002 for v in (4.0767416621*l-3.3077115913*m+.2309699292*s,-1.2684380046*l+2.6097574011*m-.3413193965*s,-.0041960863*l-.7034186147*m+1.707614701*s)): break
        C*=.95
    return hexa(L,C,h)
# The tile's lightness, top and bottom, for each app: neighbours differ, and white motifs always show.
DEEP=(.40,.28); MID=(.58,.46); FULL=(.68,.55); SOFT=(.76,.64)
STEP=dict(launchpad=DEEP,browser=MID,calendar=FULL,photos=SOFT,terminal=DEEP,music=SOFT,videos=MID,store=FULL,settings=MID,activity=DEEP,books=MID,lathe=DEEP,torrents=DEEP,fontbook=MID,dictionary=MID,wifi=FULL,program=FULL,reminders=SOFT,contacts=SOFT,calculator=FULL,passwords=MID,console=MID,maps=MID,camera=MID,scan=FULL,guide=DEEP)
KEEP={"#0b1220","#1b1c20","#ffffff"}
APPS="browser launchpad mail calendar photos terminal music videos store settings activity archives backups benchmark books calculator console contacts dictionary diskutil editor fontbook install mixer notes passwords pictures program reminders stickies torrents update voicememos wifi help radio lathe podcasts clock maps camera scan guide".split()
def recolour(svg,name,acc):
    aL,aC,ah=lch(ACC[acc]); yel=acc=="yellow"
    g=re.search(r'<linearGradient id="t".*?</linearGradient>',svg).group(0); t0,t1=re.findall(r'stop-color="(#[0-9a-f]{6})"',g)
    if name=="mail":        # its own way round: a coloured envelope on a pale tile
        env=fit(.62,aC,ah); flap=fit(.50,aC,ah); svg=svg.replace(g,g.replace(t0,fit(.97,aC*.10,ah)).replace(t1,fit(.89,aC*.28,ah)))
        return svg.replace("#ffffff",env).replace("#b4e3c0",flap).replace(mail_cut,"#ffffff")
    hi,lo=STEP.get(name,FULL)
    if yel: hi,lo={DEEP:(.50,.38),MID:(.73,.61),FULL:(.80,.68),SOFT:(.85,.74)}[(hi,lo)]   # (a deep yellow is olive: kept lighter)
    body=svg.replace(g,"@@")
    def one(m):
        h=m.group(0)
        if h in KEEP: return h
        L,C,_=lch(h)
        if C<.012 and L>.9: return h
        return fit(min(L,.97), aC*(1 if L<.7 else max(.12,(1-L)*2.6)), ah)
    body=re.sub(r"#[0-9a-f]{6}",one,body)
    return body.replace("@@",g.replace(t0,fit(hi,aC,ah)).replace(t1,fit(lo,aC,ah)))
mail_cut="#2a9d53"
for acc in ACC:
    o=f"{H}/tint/{acc}"; os.makedirs(o,exist_ok=True)
    for n in APPS:
        for z in ("","-32","-24","-16"): open(f"{o}/{n}{z}.svg","w").write(recolour(open(f"{H}/set/{n}{z}.svg").read(),n,acc))
