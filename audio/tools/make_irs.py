#!/usr/bin/env python3
"""Make the per-room reverb impulse responses, and the reverb presets that go with them.

    python audio/tools/make_irs.py

Writes project/assets/audio/ir_<preset>.ogg (stereo, 44.1 kHz, wet only: no direct sound)
and audio/tools/reverb.json (each preset's parameters, its IR file and its MEASURED decay).
build_audio_cues.py copies reverb.json into project/data/audio_cues.json "reverb".

The IRs are synthesised, not recorded, so they are free, deterministic (seeded) and easy to
re-tune: decorrelated noise in three bands, each with its own exponential decay (RT60), a
pre-delay, a short build-up, and a cluster of early reflections sized to the room. The same
numbers are given as PARAMETERS too, for an engine that runs an algorithmic reverb instead of
convolution (a WebAudio ConvolverNode takes the IR directly).

Needs numpy and ffmpeg with libvorbis.
"""
import io
import json
import os
import subprocess

import numpy as np

SR = 44100
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT_DIR = os.path.join(ROOT, "project", "assets", "audio")
JSON = os.path.join(os.path.dirname(__file__), "reverb.json")
LN1000 = np.log(1000.0)     # RT60: the time to fall 60 dB

# name: decay per band (s, below 300 Hz / 300 Hz-3.5 kHz / above 3.5 kHz), pre-delay (ms),
# early reflections (count, first ms, last ms), wet return (linear), a short description
PRESETS = {
    "small_study": dict(rt=(0.55, 0.45, 0.30), predelay_ms=4, er=(14, 3, 25), wet=0.12,
                        about="a small, furnished room: a study, a carrel, an alcove, a side chamber"),
    "gallery":     dict(rt=(1.70, 1.40, 0.90), predelay_ms=14, er=(18, 10, 60), wet=0.22,
                        about="a long room lined with wood and books, with galleries: warm, highs soaked up"),
    "tall_hall":   dict(rt=(2.60, 2.20, 1.50), predelay_ms=22, er=(20, 15, 90), wet=0.28,
                        about="a high hall of plaster, brick or stone: a big, even, airy tail"),
    "stone_vault": dict(rt=(3.60, 3.20, 2.30), predelay_ms=12, er=(24, 8, 70), wet=0.32,
                        about="bare stone: a vault, a cellar, a stone stair, the Closed Stacks: long and bright"),
}
SENDS = {"sfx": 1.0, "ambience": 0.35, "voice": 0.5, "music": 0.0, "ui": 0.0}


def bands(n, ch, rng):
    """Three band-limited noises (low/mid/high), complementary in power, decorrelated per channel."""
    x = rng.standard_normal((n, ch)).astype(np.float64)
    X = np.fft.rfft(x, axis=0)
    f = np.fft.rfftfreq(n, 1.0 / SR)
    lf = np.log2(np.maximum(f, 1.0))

    def edge(fc, width=0.5):                     # raised cosine over +-width octaves
        t = np.clip((lf - np.log2(fc)) / (2 * width) + 0.5, 0.0, 1.0)
        return 0.5 - 0.5 * np.cos(np.pi * t)
    hi_of_300, hi_of_3500 = edge(300.0), edge(3500.0)
    masks = [np.sqrt(1 - hi_of_300), np.sqrt(hi_of_300 * (1 - hi_of_3500)), np.sqrt(hi_of_3500)]
    return [np.fft.irfft(X * m[:, None], n=n, axis=0) for m in masks]


def make_ir(name, p):
    rng = np.random.default_rng(sum(map(ord, name)) * 7919)     # seeded: the same file every run
    rt_max = max(p["rt"])
    n = int(SR * (1.25 * rt_max + p["predelay_ms"] / 1000.0))
    t = np.arange(n) / SR
    late = np.zeros((n, 2))
    for b, rt in zip(bands(n, 2, rng), p["rt"]):                # amplitude falls 1000x (60 dB) in rt
        late += b * np.exp(-LN1000 * t / rt)[:, None]
    pd = p["predelay_ms"] / 1000.0
    er_n, er0, er1 = p["er"]
    onset = pd + er0 / 1000.0
    build = np.clip((t - onset) / 0.02, 0.0, 1.0) ** 2          # the tail builds over 20 ms
    late *= build[:, None]
    # early reflections: sparse taps, each slightly different per ear
    er = np.zeros((n, 2))
    times = np.sort(rng.uniform(er0, er1, er_n)) / 1000.0 + pd
    for k, tt in enumerate(times):
        a = 0.9 * np.exp(-k / er_n * 1.5)
        for c in range(2):
            i = int((tt + rng.uniform(0, 0.0015)) * SR)
            if i < n:
                er[i, c] += a * rng.choice((-1.0, 1.0)) * rng.uniform(0.6, 1.0)
    er = np.apply_along_axis(lambda v: np.convolve(v, np.hanning(9) / np.hanning(9).sum(), "same"), 0, er)
    late_rms = np.sqrt(np.mean(late[int(onset * SR):int((onset + 0.05) * SR)] ** 2)) + 1e-12
    ir = late / late_rms * 0.25 + er * 1.0
    tail = int(0.05 * n)
    ir[-tail:] *= np.cos(np.linspace(0, np.pi / 2, tail))[:, None]
    ir /= np.sqrt(np.sum(ir ** 2) / 2)                          # unit energy per channel
    return ir.astype(np.float32)


def rt60_measured(ir, lo=None, hi=None):
    """Schroeder backward integration, T30 (from -5 to -35 dB) extrapolated to 60 dB."""
    x = ir.mean(axis=1).astype(np.float64)
    if lo or hi:                                 # soft (raised-cosine, +-0.5 octave) band edges:
        X = np.fft.rfft(x)                       # a brick-wall filter rings and reads long
        lf = np.log2(np.maximum(np.fft.rfftfreq(len(x), 1.0 / SR), 1.0))
        edge = lambda fc: 0.5 - 0.5 * np.cos(np.pi * np.clip((lf - np.log2(fc)) / 1.0 + 0.5, 0, 1))
        m = np.ones_like(lf)
        if lo:
            m *= edge(lo)
        if hi:
            m *= 1 - edge(hi)
        x = np.fft.irfft(X * m, n=len(x))
    e = np.cumsum((x ** 2)[::-1])[::-1]
    edc = 10 * np.log10(e / e[0] + 1e-30)
    i5, i35 = np.argmax(edc <= -5), np.argmax(edc <= -35)
    return round(float((i35 - i5) / SR * 2.0), 2)


def encode(ir, path):
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "f32le", "-ar", str(SR), "-ac", "2", "-i", "-",
                    "-c:a", "libvorbis", "-q:a", "6", "-map_metadata", "-1", path],
                   input=np.ascontiguousarray(ir).tobytes(), check=True)


def main():
    out = {"_doc": "Reverb presets (generated by audio/tools/make_irs.py). ir = a wet-only stereo impulse "
                   "response for a ConvolverNode; the rest describes the same reverb for an algorithmic one. "
                   "rt60_s = decay per band (low <300 Hz, mid, high >3.5 kHz); measured = Schroeder T30 of the "
                   "IR file itself. wet = the return level; sends = how much of each bus goes to the reverb.",
           "sends": SENDS, "presets": {}}
    for name, p in PRESETS.items():
        ir = make_ir(name, p)
        path = os.path.join(OUT_DIR, "ir_%s.ogg" % name)
        encode(ir, path)
        out["presets"][name] = {
            "ir": "ir_" + name, "about": p["about"],
            "rt60_s": {"low": p["rt"][0], "mid": p["rt"][1], "high": p["rt"][2]},
            "predelay_ms": p["predelay_ms"],
            "early_ms": [p["er"][1], p["er"][2]],
            "wet": p["wet"],
            "measured_rt60_s": {"broadband": rt60_measured(ir), "low": rt60_measured(ir, hi=300),
                                "mid": rt60_measured(ir, 300, 3500), "high": rt60_measured(ir, lo=3500)},
            "seconds": round(len(ir) / SR, 2), "kb": round(os.path.getsize(path) / 1024, 1),
        }
        print(name, out["presets"][name]["measured_rt60_s"], out["presets"][name]["kb"], "KB")
    with io.open(JSON, "w", encoding="utf-8", newline="\n") as f:
        json.dump(out, f, indent=1)
        f.write("\n")


if __name__ == "__main__":
    main()
