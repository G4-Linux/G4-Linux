#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A big script made up by a machine, for the tests that load one again and again (browser-rounds.py): a small computer of its own whose program is numbers, hundreds of
functions that mix numbers, closures, typed arrays, and strings that are put together and taken apart. The same seed makes the same script, another one makes one with other
names, other numbers and another order.

  rounds-script.py SEED [FUNCTIONS] [TURNS]     writes it to standard output; it calls done(result) at its end
"""
import random, sys


def script(seed, functions=600, turns=60):
    r = random.Random(seed); used = set()
    def name():
        while True:
            n = "_" + "".join(r.choice("abcdefghijkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ0123456789") for _ in range(6))
            if n not in used: used.add(n); return n
    num = lambda: str(r.randrange(1, 2**31)); words = [name(), name(), name(), name(), name(), name(), name(), name()]; TABLE, READ, MEM, ROT, OPS, RUN, MIX, TEXT = words; out = []
    key = r.randrange(1, 255); strings = ["".join(r.choice("abcdefghijklmnopqrstuvwxyz ") for _ in range(r.randrange(8, 40))) for _ in range(functions // 2)]
    out.append("(function(){'use strict';")
    out.append(f"var {TABLE}=[" + ",".join("'" + "".join("%02x" % (ord(c) ^ key) for c in s) + "'" for s in strings) + "];")
    out.append(f"function {READ}(i){{var h={TABLE}[i%{len(strings)}],s='';for(var k=0;k<h.length;k+=2)s+=String.fromCharCode(parseInt(h.substr(k,2),16)^{key});return s}}")
    out.append(f"function {ROT}(x,n){{return x<<n|x>>>32-n}}")
    out.append(f"var {MEM}=new Uint32Array(4096),{TEXT}=[];")
    names = [name() for _ in range(functions)]; made = []
    for i, n in enumerate(names):
        a, b, c, d = name(), name(), name(), name(); kind = i % 6
        if kind == 0:
            body = f"var {c}={a}^{num()};for(var {d}=0;{d}<{r.randrange(8, 40)};{d}++){{{c}=Math.imul({c}^{ROT}({b},{r.randrange(1, 31)}),{num()})+{d}|0;{MEM}[({c}>>>{r.randrange(3, 18)})&4095]^={c}}}return {c}"
        elif kind == 1:
            body = f"var {c}=new Uint8Array({r.randrange(16, 200)});for(var {d}=0;{d}<{c}.length;{d}++){c}[{d}]={a}>>>({d}&15)^{b};var t=0;for(var {d}=0;{d}<{c}.length;{d}+=2)t=t*31+{c}[{d}]|0;return t^{num()}"
        elif kind == 2:
            body = f"var {c}={READ}({a}>>>3),{d}='';for(var k=0;k<{c}.length;k++){d}+=String.fromCharCode({c}.charCodeAt(k)^({b}>>>(k&7)&15));{TEXT}[{a}&255]={d}+{c};return {d}.length*{num()}^{a}|0"
        elif kind == 3:
            body = f"var {c}={{x:{a},y:{b},{name()}:{num()},f:function(q){{return this.x+q*this.y|0}}}};{c}['p'+({a}&{r.choice([3, 7, 15])})]={b};for(var {d} in {c})if(typeof {c}[{d}]==='number'){a}={a}^{c}[{d}]|0;return {c}.f({a})"
        elif kind == 4:
            body = f"switch(({a}^{b})&7){{" + "".join(f"case {k}:{a}={r.choice([f'{a}+{num()}|0', f'{ROT}({a},{r.randrange(1, 31)})', f'Math.imul({a},{num()})', f'{a}^{MEM}[{r.randrange(4096)}]'])};" + ("break;" if r.random() < .7 else "") for k in range(8)) + f"}}return {a}^{b}"
        else:
            body = f"try{{var {c}=[{a},{b},{num()},{num()}].map(function(v,i){{return Math.imul(v,{num()})^i}});return {c}.reduce(function(p,q){{return p+q|0}},{r.randrange(9999)})}}catch({d}){{return {num()}}}"
        made.append(f"function {n}({a},{b}){{{body}}}")
    r.shuffle(made); out += made
    ops = [f"function(m){{m.a={n}(m.a,m.b)}}" for n in names]
    out.append(f"var {OPS}=[" + ",".join(ops) + f",function(m){{var t=m.a;m.a=m.b;m.b=t}},function(m){{m.b=m.b+m.a|0}},function(m){{m.s.push(m.a)}},function(m){{m.b^=m.s.length?m.s.pop():{num()}}}];")
    program = [r.randrange(functions + 4) for _ in range(functions * 5)]
    out.append(f"var {RUN}=new Uint16Array([" + ",".join(map(str, program)) + "]);")
    out.append(f"function {MIX}(m){{for(var i=0;i<{RUN}.length;i++){OPS}[{RUN}[i]](m)}}")
    out.append(f"var m={{a:{num()},b:{num()},s:[]}},turn=0;(function go(){{for(var k=0;k<4&&turn<{turns};k++,turn++){MIX}(m);if(m.s.length>5000)m.s.length=100;if(turn<{turns})later(go);else done((m.a^m.b)>>>0)}})()}})();\n")
    return "\n".join(out)


if __name__ == "__main__": sys.stdout.write(script(*(int(a) for a in sys.argv[1:4])))
