#!/usr/bin/env python3
"""Generate the built-in demo "records" for SliceCrate.

Everything here is synthesized from scratch with numpy, so the bundled
library is 100% original and free to ship. Each record is a short dusty
loop-based track (drums, keys, bass, a wordless "vox" line, vinyl noise)
with a different tempo, key and feel, so there is something to chop
right after install.

Usage: python3 make_demo_records.py <out_dir>
Writes <name>.wav files; CMake/ffmpeg turns them into .ogg for embedding.
"""
import json
import sys
import wave
from pathlib import Path

import numpy as np

SR = 44100
rng = np.random.default_rng(7)

NOTE = {n: i for i, n in enumerate(["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"])}


def midi_hz(m):
    return 440.0 * 2 ** ((m - 69) / 12)


def env_exp(n, tau):
    t = np.arange(n) / SR
    return np.exp(-t / tau)


def fft_filter(x, lo=None, hi=None, slope=2.0):
    """Gentle zero-phase band-limiting in the frequency domain."""
    X = np.fft.rfft(x)
    f = np.fft.rfftfreq(len(x), 1 / SR)
    g = np.ones_like(f)
    if hi:
        g *= 1 / (1 + (f / hi) ** (2 * slope))
    if lo:
        g *= 1 / (1 + (lo / np.maximum(f, 1e-3)) ** (2 * slope))
    return np.fft.irfft(X * g, len(x))


# ---------------------------------------------------------------- instruments
def kick(punch=1.0):
    n = int(0.45 * SR)
    t = np.arange(n) / SR
    f = 45 + 110 * np.exp(-t / 0.035)
    ph = 2 * np.pi * np.cumsum(f) / SR
    return np.tanh(1.8 * punch * np.sin(ph) * env_exp(n, 0.16))


def snare(tone=190, bright=5000):
    n = int(0.3 * SR)
    noise = fft_filter(rng.standard_normal(n), lo=900, hi=bright) * env_exp(n, 0.07)
    body = np.sin(2 * np.pi * tone * np.arange(n) / SR) * env_exp(n, 0.05)
    s = 0.9 * noise / (np.abs(noise).max() + 1e-9) + 0.5 * body
    return s * 0.8


def hat(open_=False):
    n = int((0.35 if open_ else 0.06) * SR)
    s = fft_filter(rng.standard_normal(n), lo=7000, hi=14000) * env_exp(n, 0.12 if open_ else 0.018)
    return 0.35 * s / (np.abs(s).max() + 1e-9)


def rhodes(m, dur, vel=0.6):
    n = int(dur * SR)
    t = np.arange(n) / SR
    f = midi_hz(m)
    mod = 2.2 * np.exp(-t / 0.25) * np.sin(2 * np.pi * f * t)
    tone = np.sin(2 * np.pi * f * t + mod) + 0.25 * np.sin(2 * np.pi * 2 * f * t) * np.exp(-t / 0.4)
    a = np.minimum(1, t / 0.004)
    rel = np.minimum(1, (dur - t) / 0.05).clip(0, 1)
    trem = 1 + 0.12 * np.sin(2 * np.pi * 4.5 * t)
    return vel * tone * a * rel * trem * np.exp(-t / 1.6)


def pad(m, dur, vel=0.25):
    n = int(dur * SR)
    t = np.arange(n) / SR
    out = np.zeros(n)
    for det in (-0.08, 0.0, 0.07):
        f = midi_hz(m + det)
        ph = (f * t) % 1.0
        out += 2 * ph - 1
    out = fft_filter(out, hi=1800)
    a = np.minimum(1, t / 0.3) * np.minimum(1, (dur - t) / 0.3).clip(0, 1)
    return vel * out / 3 * a


def bass(m, dur, vel=0.8):
    n = int(dur * SR)
    t = np.arange(n) / SR
    f = midi_hz(m)
    s = np.sin(2 * np.pi * f * t) + 0.3 * np.sin(4 * np.pi * f * t)
    a = np.minimum(1, t / 0.005) * np.minimum(1, (dur - t) / 0.03).clip(0, 1)
    return vel * np.tanh(1.5 * s) * a * np.exp(-t / 0.9)


VOWELS = {  # formant freqs, bandwidths
    "oo": ([300, 870, 2240], [80, 100, 120]),
    "ah": ([730, 1090, 2440], [90, 110, 140]),
    "eh": ([530, 1840, 2480], [80, 100, 130]),
    "oh": ([570, 840, 2410], [80, 100, 130]),
}


def vox(m, dur, vowel="oo", vel=0.35):
    """Additive formant 'singer' with vibrato: a wordless soul-ish ooh/ah."""
    n = int(dur * SR)
    t = np.arange(n) / SR
    f0 = midi_hz(m)
    vib = 1 + 0.012 * np.sin(2 * np.pi * 5.2 * t) * np.minimum(1, t / 0.35)
    ph = 2 * np.pi * np.cumsum(f0 * vib) / SR
    fs, bws = VOWELS[vowel]
    out = np.zeros(n)
    for k in range(1, int(4000 / f0)):
        fk = k * f0
        g = sum(1 / (1 + ((fk - F) / B) ** 2) * (1.0 if i == 0 else 0.6 / i) for i, (F, B) in enumerate(zip(fs, bws)))
        out += g * np.sin(k * ph) / k ** 0.3
    breath = fft_filter(rng.standard_normal(n), lo=fs[1] * 0.8, hi=fs[2] * 1.2) * 0.02
    a = np.minimum(1, t / 0.08) * np.minimum(1, (dur - t) / 0.12).clip(0, 1)
    out = (out / (np.abs(out).max() + 1e-9) + breath) * a
    return vel * out


def place(buf, x, at):
    i = int(at * SR)
    if i >= len(buf):
        return
    j = min(len(buf), i + len(x))
    buf[i:j] += x[: j - i]


def chord_notes(root, quality):
    shapes = {"m7": [0, 3, 7, 10], "maj7": [0, 4, 7, 11], "7": [0, 4, 7, 10], "m9": [0, 3, 7, 10, 14], "6/9": [0, 4, 9, 14]}
    return [root + s for s in shapes[quality]]


# ------------------------------------------------------------------- records
RECORDS = [
    dict(title="Velvet Hours", artist="The Night Shift Trio", genre="Soul", bpm=85, key="A#", feel="swing",
         prog=[(58, "m9"), (63, "7"), (56, "maj7"), (61, "maj7")], vowel="oo", drums="boom"),
    dict(title="Corner Store Gospel", artist="Deacon Lights", genre="Gospel", bpm=78, key="F", feel="straight",
         prog=[(53, "maj7"), (58, "maj7"), (57, "m7"), (62, "m7")], vowel="ah", drums="lazy"),
    dict(title="Brass Rails", artist="Lou Mercer Group", genre="Funk", bpm=102, key="E", feel="sixteenth",
         prog=[(52, "7"), (52, "7"), (57, "7"), (55, "7")], vowel="eh", drums="funk"),
    dict(title="Paper Moons", artist="Ilse & The Quiet", genre="Jazz", bpm=92, key="D", feel="swing",
         prog=[(62, "m9"), (55, "7"), (60, "maj7"), (57, "7")], vowel="oh", drums="brush"),
    dict(title="Late Bus Home", artist="Harbor Static", genre="Lo-fi", bpm=72, key="C", feel="swing",
         prog=[(57, "m7"), (53, "maj7"), (48, "6/9"), (55, "7")], vowel="oo", drums="boom"),
    dict(title="Sunday Loan", artist="Marvella Kings", genre="Soul", bpm=95, key="G", feel="straight",
         prog=[(55, "maj7"), (52, "m7"), (57, "m7"), (62, "7")], vowel="ah", drums="boom"),
]


def drum_pattern(style):
    # 16 steps: (kick, snare, hat) velocities
    if style == "boom":
        k = [1, 0, 0, 0, 0, 0, 0, 0.7, 0, 0, 1, 0, 0, 0, 0, 0]
        s = [0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0.3]
        h = [0.8, 0, 0.5, 0, 0.8, 0, 0.5, 0, 0.8, 0, 0.5, 0, 0.8, 0, 0.5, 0.3]
    elif style == "lazy":
        k = [1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.8, 0, 0, 0, 0, 0]
        s = [0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0]
        h = [0.6, 0, 0.6, 0, 0.6, 0, 0.6, 0, 0.6, 0, 0.6, 0, 0.6, 0, 0.6, 0]
    elif style == "funk":
        k = [1, 0, 0, 0.6, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0.5, 0, 0]
        s = [0, 0, 0, 0, 1, 0, 0, 0.3, 0, 0.3, 0, 0, 1, 0, 0, 0.4]
        h = [0.8, 0.4] * 8
    elif style == "break":  # busy syncopated breakbeat (original pattern)
        k = [1, 0, 0.7, 0, 0, 0, 0, 0, 0, 0, 1, 0.6, 0, 0, 0, 0]
        s = [0, 0, 0, 0, 1, 0, 0, 0.4, 0, 0.5, 0, 0, 1, 0, 0, 0.6]
        h = [0.7, 0.3, 0.7, 0.3] * 4
    elif style == "halftime":
        k = [1, 0, 0, 0, 0, 0, 0, 0.6, 0, 0, 0, 0, 0, 0, 0.8, 0]
        s = [0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0]
        h = [0.6, 0.3, 0.5, 0.3, 0.6, 0.3, 0.5, 0.5] * 2
    else:  # brush
        k = [0.6, 0, 0, 0, 0, 0, 0, 0, 0.5, 0, 0, 0, 0, 0, 0, 0]
        s = [0, 0, 0, 0, 0.7, 0, 0, 0, 0, 0, 0, 0, 0.7, 0, 0, 0]
        h = [0.5, 0, 0.3, 0.4, 0.5, 0, 0.3, 0.4] * 2
    return k, s, h


def render(rec, bars=8):
    bpm = rec["bpm"]
    beat = 60 / bpm
    bar = 4 * beat
    total = bars * bar + 1.5
    n = int(total * SR)
    stems = {k: np.zeros(n) for k in ("drums", "keys", "bass", "vox")}
    swing = {"swing": 0.18, "straight": 0.0, "sixteenth": 0.08}[rec["feel"]]
    k, s, h = drum_pattern(rec["drums"])
    K, S = kick(), snare(bright=3500 if rec["drums"] == "brush" else 6000)
    H, HO = hat(), hat(True)

    def step_time(b, st):
        off = swing * (beat / 4) if st % 2 == 1 else 0
        return b * bar + st * beat / 4 + off

    for b in range(bars):
        intro = b < 2  # first two bars: keys + vox only, like a record intro
        root, q = rec["prog"][b % 4]
        # keys: chord on 1, a push on the "and" of 2
        for nmidi in chord_notes(root, q):
            place(stems["keys"], rhodes(nmidi, bar * 0.62, 0.22), b * bar)
            place(stems["keys"], rhodes(nmidi + 12 if nmidi < 60 else nmidi, beat * 1.4, 0.12), b * bar + 2.5 * beat)
            place(stems["keys"], pad(nmidi, bar, 0.08), b * bar)
        # vox: a long held note on bars 2,4,6,8 + pickup
        if b % 2 == 1:
            top = chord_notes(root, q)[2] + 12
            place(stems["vox"], vox(top, bar * 0.9, rec["vowel"]), b * bar)
            place(stems["vox"], vox(top - 2, beat * 0.9, rec["vowel"], 0.25), b * bar + 3 * beat)
        if intro:
            continue
        for st in range(16):
            t0 = step_time(b, st)
            v = 0.9 + 0.1 * rng.random()
            if k[st]:
                place(stems["drums"], K * k[st] * v, t0)
            if s[st]:
                place(stems["drums"], S * s[st] * v, t0 + 0.004)
            if h[st]:
                place(stems["drums"], (HO if (rec["drums"] == "funk" and st == 14) else H) * h[st] * v, t0)
        # bass: root on 1, fifth on the "and" of 3, approach note on 4
        bl = root - 24 if root - 24 >= 28 else root - 12
        place(stems["bass"], bass(bl, beat * 1.6), step_time(b, 0))
        place(stems["bass"], bass(bl + 7, beat * 0.8, 0.6), step_time(b, 10))
        place(stems["bass"], bass(bl + (2 if b % 2 else -2), beat * 0.6, 0.5), step_time(b, 14))
    mix = 0.9 * stems["drums"] + 0.7 * stems["keys"] + 0.8 * stems["bass"] + 0.55 * stems["vox"]
    # "dusty record" treatment: band-limit, saturate, add crackle + hiss
    mix = fft_filter(mix, lo=35, hi=9000, slope=1.5)
    mix = np.tanh(1.3 * mix / (np.abs(mix).max() + 1e-9))
    crackle = np.zeros(n)
    pops = rng.random(n) < 0.00035
    crackle[pops] = rng.standard_normal(pops.sum()) * 0.25
    crackle = fft_filter(crackle, lo=1500, hi=8000)
    hiss = fft_filter(rng.standard_normal(n), lo=3000, hi=10000) * 0.006
    out = mix * 0.85 + crackle + hiss
    fade = int(1.2 * SR)
    out[-fade:] *= np.linspace(1, 0, fade)
    out = out / np.abs(out).max() * 0.89
    # slight stereo: a tiny delay on R
    d = int(0.0007 * SR)
    left, right = out, np.concatenate([np.zeros(d), out[:-d]])
    return np.stack([left, right], axis=1)


BREAKS = [
    dict(title="Crate Break No. 1", artist="SliceCrate Drums", bpm=90, style="boom", swing=0.16),
    dict(title="Funky Stairs", artist="SliceCrate Drums", bpm=100, style="funk", swing=0.06),
    dict(title="Rolling Thunder Break", artist="SliceCrate Drums", bpm=96, style="break", swing=0.1),
    dict(title="Lazy Sunday Kit", artist="SliceCrate Drums", bpm=84, style="lazy", swing=0.2),
    dict(title="Half Step", artist="SliceCrate Drums", bpm=140, style="halftime", swing=0.0),
    dict(title="Brushes After Hours", artist="SliceCrate Drums", bpm=92, style="brush", swing=0.22),
]


def render_break(br, bars=4):
    """Drums only, with a small fill on the last bar. Dusty like the records."""
    beat = 60 / br["bpm"]
    bar = 4 * beat
    n = int((bars * bar + 0.6) * SR)
    out = np.zeros(n)
    k, s, h = drum_pattern(br["style"])
    K = kick(1.1)
    S = snare(bright=3500 if br["style"] == "brush" else 6500)
    H, HO = hat(), hat(True)
    for b in range(bars):
        for st in range(16):
            t0 = b * bar + st * beat / 4 + (br["swing"] * beat / 4 if st % 2 else 0)
            v = 0.85 + 0.15 * rng.random()
            fill = b == bars - 1 and st >= 12
            if k[st]:
                place(out, K * k[st] * v, t0)
            if s[st] or (fill and st % 1 == 0 and rng.random() < 0.7):
                place(out, S * (s[st] or 0.55) * v, t0 + 0.003)
            if h[st] and not fill:
                place(out, (HO if st == 14 and br["style"] in ("funk", "break") else H) * h[st] * v, t0)
    out = fft_filter(out, lo=30, hi=11000, slope=1.5)
    out = np.tanh(1.6 * out / (np.abs(out).max() + 1e-9))
    hiss = fft_filter(rng.standard_normal(n), lo=3000, hi=10000) * 0.004
    out = out * 0.9 + hiss
    out = out / np.abs(out).max() * 0.89
    d = int(0.0005 * SR)
    return np.stack([out, np.concatenate([np.zeros(d), out[:-d]])], axis=1)


def write_wav(path, data):
    pcm = (np.clip(data, -1, 1) * 32767).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(pcm.tobytes())


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    meta = []
    for i, rec in enumerate(RECORDS):
        fname = f"record_{i + 1:02d}"
        write_wav(out / f"{fname}.wav", render(rec))
        meta.append({"file": fname + ".ogg", **{k: rec[k] for k in ("title", "artist", "genre", "bpm", "key")}})
        print("wrote", fname, rec["title"])
    for i, br in enumerate(BREAKS):
        fname = f"break_{i + 1:02d}"
        write_wav(out / f"{fname}.wav", render_break(br))
        meta.append({"file": fname + ".ogg", "title": br["title"], "artist": br["artist"], "genre": "Breaks",
                     "bpm": br["bpm"], "key": "", "kind": "drums"})
        print("wrote", fname, br["title"])
    (out / "records.json").write_text(json.dumps(meta, indent=2))


if __name__ == "__main__":
    main()
