#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Makes the test music: our own, from nothing but sums, so there is no one to ask. songs.py DIR
   Each song is DIR/NAME.s16 (stereo, 44.1 kHz, this machine's byte order), .wav, and .beats (its true beats)."""
import sys, os, wave
import numpy as np
R = 44100
rng = np.random.default_rng(5)

def env(n, a, d): t = np.arange(n) / R; return np.minimum(t / a, 1) * np.exp(-np.maximum(t - a, 0) / d)
def add(buf, at, s, pan=0.0, g=1.0):
    i = int(at * R); n = min(len(s), len(buf) - i)
    if n <= 0 or i < 0: return
    buf[i:i+n, 0] += s[:n] * g * np.sqrt((1 - pan) / 2); buf[i:i+n, 1] += s[:n] * g * np.sqrt((1 + pan) / 2)
def note(m): return 440 * 2 ** ((m - 69) / 12)
def kick():
    n = int(.35 * R); t = np.arange(n) / R; return np.sin(2 * np.pi * (48 * t + 9 * (1 - np.exp(-t * 28)))) * env(n, .002, .11)
def snare():
    n = int(.25 * R); t = np.arange(n) / R; return (rng.normal(size=n) * .6 + np.sin(2 * np.pi * 190 * t) * .5) * env(n, .001, .06)
def hat(d=.03):
    n = int(.12 * R); x = rng.normal(size=n); return np.diff(x, prepend=0) * env(n, .001, d) * .6
def saw(f, dur, a, d, cut=12):
    n = int(dur * R); t = np.arange(n) / R; s = sum(np.sin(2 * np.pi * f * k * t + k) / k * np.exp(-k / cut) for k in range(1, 24) if f * k < 16000)
    return s * env(n, a, d)
def pad(f, dur):
    n = int(dur * R); t = np.arange(n) / R; e = np.sin(np.pi * np.arange(n) / n) ** .7
    return sum(np.sin(2 * np.pi * f * q * t * (1 + .002 * w) + w) * g for w, (q, g) in enumerate([(1, .6), (1.003, .5), (2, .25), (.997, .5), (3, .08)])) * e
def pluck(f, dur=1.6):
    n = int(dur * R); t = np.arange(n) / R; return sum(np.sin(2 * np.pi * f * k * t) / k ** 1.4 * np.exp(-t * (1.6 + k * .9)) for k in range(1, 9)) * np.minimum(t / .003, 1)

def dance(dur=60, bpm=126):
    b = np.zeros((int(dur * R), 2)); q = 60 / bpm; beats = []
    ch = [[45, 57, 60, 64], [41, 53, 57, 60], [48, 55, 60, 64], [43, 55, 59, 62]]
    for i in range(int(dur / q)):
        t = i * q; beats.append(t); bar = i // 4; c = ch[(bar // 2) % 4]; drop = not (16 <= bar < 20)
        if drop: add(b, t, kick(), 0, .9)
        if i % 2 and drop: add(b, t, snare(), 0, .4)
        for s in range(4): add(b, t + s * q / 4, hat(.05 if s == 2 else .018), .3, .18 if drop else .06)
        for s in range(4):
            if s: add(b, t + s * q / 4, saw(note(c[0] - 12), q / 4, .004, .09, 5), 0, .34)
        for s in range(4): add(b, t + s * q / 4, saw(note(c[1 + (i * 3 + s) % 3] + 12), .3, .004, .10, 7), .6 * (-1) ** s, .10)
        if i % 8 == 0:
            for m in c[1:]: add(b, t, pad(note(m), 8 * q), 0, .07)
    return b, beats
def rock(dur=60, bpm=96):
    b = np.zeros((int(dur * R), 2)); q = 60 / bpm; beats = []; roots = [40, 40, 45, 47]
    for i in range(int(dur / q)):
        t = i * q + rng.normal() * .004; beats.append(i * q); r = roots[(i // 4) % 4]
        if i % 4 in (0, 2): add(b, t, kick(), 0, .8); add(b, t + q / 2, kick(), 0, .4 if i % 4 == 2 else 0)
        else: add(b, t, snare(), 0, .65)
        for s in range(2): add(b, t + s * q / 2, hat(.04), .25, .22)
        for s in range(2):
            for m in (r, r + 7, r + 12): x = np.tanh(saw(note(m), q / 2, .003, .3, 9) * 2.2); add(b, t + s * q / 2, x, -.4 if m == r + 7 else .3, .11)
        add(b, t, saw(note(r - 12), q, .004, .25, 4), 0, .3)
    return b, beats
def slow(dur=60):
    b = np.zeros((int(dur * R), 2)); ch = [[50, 57, 62, 66], [47, 54, 59, 62], [43, 50, 59, 62], [45, 52, 57, 61]]
    for i in range(int(dur / 7) + 1):
        for k, m in enumerate(ch[i % 4]): add(b, i * 7 - 1.0 if i else 0, pad(note(m), 9), -.5 + k / 3, .12)
    t = 2.0
    while t < dur: add(b, t, pluck(note(rng.choice([74, 78, 81, 83, 86, 69])), 3), rng.uniform(-.7, .7), .16); t += rng.uniform(.9, 2.6)
    return b, []
def waltz(dur=60, bpm=150):
    b = np.zeros((int(dur * R), 2)); q = 60 / bpm; ch = [[48, 64, 67], [43, 62, 67], [45, 60, 64], [41, 60, 65]]; beats = []
    mel = [76, 79, 84, 83, 79, 76, 74, 77, 81, 79, 76, 72]
    for i in range(int(dur / q)):
        t = i * q; beats.append(t); c = ch[(i // 6) % 4]
        if i % 3 == 0: add(b, t, pluck(note(c[0])), -.2, .5)
        else: [add(b, t, pluck(note(m), .7), .1, .22) for m in c[1:]]
        if i % 2 == 0: add(b, t, pluck(note(mel[(i // 2) % 12])), .35, .34)
    return b, beats
def strobe(dur=20):    # the worst for flashing: a full-band crash ten times a second, silence between
    b = np.zeros((int(dur * R), 2)); n = int(.04 * R)
    for i in range(int(dur * 10)): add(b, i / 10, np.clip(rng.normal(size=n), -1, 1), 0, 1.2)
    return b, []
def tones(dur=20):
    b = np.zeros((int(dur * R), 2)); t = np.arange(len(b)) / R; b[:, 0] = .4 * np.sin(2 * np.pi * 440 * t); b[:, 1] = .4 * np.sin(2 * np.pi * 660 * t); return b, []
def silence(dur=12): return np.zeros((int(dur * R), 2)), []

out = sys.argv[1]; os.makedirs(out, exist_ok=True)
def save(name, x, beats, gain=.85):
    p = np.abs(x).max(); x = np.tanh(x / p * 1.3) * gain if p else x
    i = np.round(x * 32767).astype('=i2'); i.tofile(f'{out}/{name}.s16')
    with wave.open(f'{out}/{name}.wav', 'wb') as w: w.setnchannels(2); w.setsampwidth(2); w.setframerate(R); w.writeframes(i.astype('<i2').tobytes())
    open(f'{out}/{name}.beats', 'w').write('\n'.join(f'{b:.4f}' for b in beats))
songs = dict(dance=dance, rock=rock, slow=slow, waltz=waltz, strobe=strobe, tones=tones, silence=silence)
made = {k: f() for k, f in songs.items()}
for k, (x, b) in made.items(): save(k, x, b)
save('quiet', made['rock'][0], made['rock'][1], .03)
# An album: slow, then the waltz, then rock, then dance, thirty seconds of each
save('album', np.concatenate([made[k][0][:30 * R] for k in ('slow', 'waltz', 'rock', 'dance')]), [])
