#!/usr/bin/env python3
"""Turn generated audio sources into game-ready Ogg Vorbis files.

    python audio/tools/process_audio.py            # process every cue in cues.json
    python audio/tools/process_audio.py --only sfx_book_pickup mus_vestibule_l0_drone
    python audio/tools/process_audio.py --check    # re-measure existing outputs only

Sources:  audio/src/<kind>/<name>__take<N>.<ext>   (untouched generator output)
Outputs:  project/assets/audio/<name>[_NN].ogg     (flat; the clip name is the stem)
Report:   audio/tools/report.json                  (loudness, peak, size, loop seam)

What it does per cue kind (targets come from docs/audio-bible.md):
  oneshot  mono, trim silence, short fades, loudness-normalise, limit at -1 dBFS
  steps    mono, slice a run of footsteps into single steps, then as oneshot
  stinger  stereo, trim leading silence, fade the tail, normalise, limit
  loop     crossfade the tail into the head so the whole buffer loops seamlessly
  bed      as loop, stereo, for ambience
  stem     as loop, stereo, for adaptive music layers; also reports pitch-class chroma

WebAudio loops the whole buffer (AudioBufferSourceNode.loop with no loop points),
so for loops the FILE is the loop: its last sample must flow into its first.

Needs ffmpeg/ffprobe (with libvorbis) on PATH and numpy. Deterministic: same
sources in, byte-identical decoded audio out (the Vorbis bitstream itself may
differ between ffmpeg builds).
"""
import argparse
import json
import os
import re
import subprocess
import sys

import numpy as np

SR = 44100
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SRC_DIR = os.path.join(ROOT, "audio", "src")
OUT_DIR = os.path.join(ROOT, "project", "assets", "audio")
CUES = os.path.join(os.path.dirname(__file__), "cues.json")
REPORT = os.path.join(os.path.dirname(__file__), "report.json")

CEILING_DB = -1.0          # sample-peak ceiling (true-peak approximated by 4x oversampled check)


# ---------------------------------------------------------------- ffmpeg I/O
def run(cmd, data=None):
    p = subprocess.run(cmd, input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if p.returncode != 0:
        raise RuntimeError("command failed: %s\n%s" % (" ".join(cmd), p.stderr.decode("utf-8", "replace")[-2000:]))
    return p


def decode(path, channels, af=None):
    """Decode any file to float32 [n, channels] at SR. Mono is an average of channels.
    af: an optional ffmpeg filter chain applied first (a cue's "pre_af", e.g. a
    rubberband pitch shift that puts a stem into the house key)."""
    cmd = ["ffmpeg", "-v", "error", "-i", path]
    if af:
        cmd += ["-af", af]
    p = run(cmd + ["-ac", str(channels), "-ar", str(SR), "-f", "f32le", "-acodec", "pcm_f32le", "-"])
    return np.frombuffer(p.stdout, dtype=np.float32).reshape(-1, channels).copy()


def encode_ogg(x, path, q):
    ch = x.shape[1]
    run(["ffmpeg", "-v", "error", "-y", "-f", "f32le", "-ar", str(SR), "-ac", str(ch), "-i", "-",
         "-c:a", "libvorbis", "-q:a", str(q), "-map_metadata", "-1", path],
        data=np.ascontiguousarray(x, dtype=np.float32).tobytes())


def loudness(x):
    """Integrated loudness (LUFS) via ffmpeg's EBU R128 meter. Pads short clips so
    the 400 ms gating blocks exist; the absolute/relative gates drop the padding."""
    ch = x.shape[1]
    pad = np.zeros((SR, ch), dtype=np.float32)
    y = np.concatenate([pad, x, pad]) if len(x) < 3 * SR else x
    p = run(["ffmpeg", "-v", "info", "-nostats", "-f", "f32le", "-ar", str(SR), "-ac", str(ch), "-i", "-",
             "-af", "ebur128=peak=true", "-f", "null", "-"], data=np.ascontiguousarray(y).tobytes())
    err = p.stderr.decode("utf-8", "replace")
    summary = err[err.rfind("Summary:"):]
    m_i = re.search(r"I:\s+(-?[\d.]+|-inf)\s+LUFS", summary)
    m_tp = re.search(r"Peak:\s+(-?[\d.]+|-inf)\s+dBFS", summary)
    i = float(m_i.group(1)) if m_i and m_i.group(1) != "-inf" else -70.0
    tp = float(m_tp.group(1)) if m_tp and m_tp.group(1) != "-inf" else -120.0
    return i, tp


# ---------------------------------------------------------------- DSP helpers
def db(v):
    return 20.0 * np.log10(max(float(v), 1e-12))


def undb(d):
    return 10.0 ** (d / 20.0)


def envelope(x, win_s=0.01):
    """RMS envelope over mono-summed channels, one value per window."""
    m = x.mean(axis=1)
    w = max(1, int(win_s * SR))
    n = len(m) // w
    if n == 0:
        return np.array([np.sqrt(np.mean(m ** 2))]), w
    e = np.sqrt(np.mean(m[: n * w].reshape(n, w) ** 2, axis=1))
    return e, w


def remove_dc(x):
    return x - x.mean(axis=0, keepdims=True)


def fade(x, fin_s, fout_s):
    n = len(x)
    fi = min(n, int(fin_s * SR))
    fo = min(n, int(fout_s * SR))
    if fi > 0:
        x[:fi] *= np.linspace(0.0, 1.0, fi, dtype=np.float32)[:, None]
    if fo > 0:
        x[n - fo:] *= np.linspace(1.0, 0.0, fo, dtype=np.float32)[:, None] ** 2   # a soft, curved tail
    return x


def trim_silence(x, floor_db=-55.0, rel_db=-45.0, pre_s=0.004, post_s=0.06):
    """Cut leading/trailing silence. A window counts as sound if it is above both an
    absolute floor and a level relative to the clip's loudest window."""
    e, w = envelope(x)
    thr = max(undb(floor_db), e.max() * undb(rel_db))
    on = np.nonzero(e > thr)[0]
    if len(on) == 0:
        return x
    a = max(0, on[0] * w - int(pre_s * SR))
    b = min(len(x), (on[-1] + 1) * w + int(post_s * SR))
    return x[a:b]


def trim_soft_ends(x, rel_db=-9.0, win_s=1.0, max_s=8.0):
    """For loops: generated music and beds often swell in or fade out. Cut until the
    1 s RMS reaches the body's median level minus rel_db, from both ends (bounded)."""
    e, w = envelope(x, win_s)
    if len(e) < 4:
        return x
    body = np.median(e)
    thr = body * undb(rel_db)
    lim = int(max_s / win_s)
    a = 0
    while a < min(lim, len(e) - 2) and e[a] < thr:
        a += 1
    b = len(e)
    while b > max(a + 2, len(e) - lim) and e[b - 1] < thr:
        b -= 1
    return x[a * w: min(len(x), b * w)]


def loop_crossfade(x, xfade_s):
    """Make x loop seamlessly: fold the last X seconds over the first X with an
    equal-power crossfade, and drop the tail. Output length = len(x) - X.
    The wrap goes ...x[N-X-1] | out[0] ~= x[N-X]... which is continuous by construction."""
    n = len(x)
    X = int(xfade_s * SR)
    X = min(X, n // 3)
    if X < 2:
        return x
    t = np.linspace(0.0, 1.0, X, dtype=np.float32)[:, None]
    fin = np.sin(t * np.pi / 2.0)
    fout = np.cos(t * np.pi / 2.0)
    out = x[: n - X].copy()
    out[:X] = x[:X] * fin + x[n - X:] * fout
    return out


def loop_with_intro(x, xfade_s, rel_db=-9.0, max_intro_s=8.0):
    """INTRO, THEN LOOP, for the engine's AudioSource loop points (loop_start ms;
    loop_end 0 = the buffer's end). The file plays its natural opening once, then
    repeats [loop_start, end).

    The intro is the swell before the 1 s RMS first reaches the body level (as
    trim_soft_ends finds it), but at least the crossfade length, rounded UP to a
    10 ms boundary because loop_start is authored in whole milliseconds and must
    land on an exact sample at 44.1 and 48 kHz. A fade-out tail is cut from the end.
    The last X seconds of the body are crossfaded INTO the X seconds just before
    loop_start, so the wrap end -> loop_start continues exactly as the first pass
    did from intro -> body. Returns (audio, loop_start_samples)."""
    X = int(xfade_s * SR)
    e, w = envelope(x, 1.0)
    thr = np.median(e) * undb(rel_db)
    a = 0
    while a < min(int(max_intro_s), len(e) - 2) and e[a] < thr:
        a += 1
    b = len(e)
    while b > max(a + 2, len(e) - int(max_intro_s)) and e[b - 1] < thr:
        b -= 1
    step = SR // 100
    ls = max(a * w, X)
    ls = -(-ls // step) * step
    end = min(len(x), b * w)
    body = x[ls:end].copy()
    X = min(X, len(body) // 3, ls)
    t = np.linspace(0.0, 1.0, X, dtype=np.float32)[:, None]
    n = len(body)
    body[n - X:] = body[n - X:] * np.cos(t * np.pi / 2.0) + x[ls - X: ls] * np.sin(t * np.pi / 2.0)
    return np.concatenate([x[:ls], body]), ls


def seam_ratio(x, loop_start=0):
    """How much louder the jump across the loop point (end -> loop_start) is than a
    typical sample-to-sample step (1.0 = indistinguishable; > 4 would likely click)."""
    m = x.mean(axis=1)
    d = np.abs(np.diff(m))
    typical = np.sqrt(np.mean(d ** 2)) + 1e-9
    wrap = abs(float(m[loop_start]) - float(m[-1]))
    return wrap / typical


def true_peak_db(x):
    """4x oversampled peak via FFT interpolation (approximates EBU true peak)."""
    m = np.abs(x).max()
    if len(x) < 64:
        return db(m)
    worst = 0.0
    for c in range(x.shape[1]):
        s = x[:, c].astype(np.float64)
        spec = np.fft.rfft(s)
        up = np.fft.irfft(spec, n=len(s) * 4) * 4
        worst = max(worst, float(np.abs(up).max()))
    return db(max(worst, m))


def limit(x, ceiling_db):
    """Transparent-enough peak limiter for one-shots: per-sample gain with instant attack
    via a 2 ms look-ahead max, 60 ms release. Only acts above the ceiling."""
    c = undb(ceiling_db)
    peak = np.abs(x).max(axis=1)
    la = int(0.002 * SR)
    # look-ahead: running max over the next la samples
    padded = np.concatenate([peak, np.zeros(la, dtype=peak.dtype)])
    look = np.maximum.reduce([padded[i: i + len(peak)] for i in range(la + 1)])
    want = np.minimum(1.0, c / np.maximum(look, 1e-9))
    rel = np.exp(-1.0 / (0.06 * SR))
    g = np.empty_like(want)
    cur = 1.0
    for i in range(len(want)):          # release smoothing (one-shots are short)
        cur = want[i] if want[i] < cur else want[i] + (cur - want[i]) * rel
        g[i] = cur
    return x * g[:, None].astype(np.float32)


MAX_LIMIT_DB = 6.0         # never squash a transient by more than this to reach a target


def normalise(x, target_lufs, use_limiter):
    """Gain to the target loudness, then keep peaks under the ceiling.
    One-shots may be limited by up to MAX_LIMIT_DB; past that the gain is reduced
    instead ("transient-capped"), because crushing a click or a thump changes what it
    is. Loops are never limited (a limiter's state does not wrap, so it could tick at
    the seam): they are peak-capped instead.
    Short clips are measured the same way as long ones (padded; see loudness())."""
    i, _ = loudness(x)
    gain = target_lufs - i
    y = x * np.float32(undb(gain))
    over = true_peak_db(y) - CEILING_DB
    if over <= 0:
        return y, gain, ""
    if not use_limiter:
        return y * np.float32(undb(-over)), gain - over, "peak-capped %.1f dB under target" % over
    # Limiting removes exactly the transient energy that dominates a short clip's
    # loudness, so one pass lands under target: add make-up gain and limit again,
    # until the target is met or the limiting would exceed MAX_LIMIT_DB.
    capped = False
    for _ in range(5):
        y = x * np.float32(undb(gain))
        over = true_peak_db(y) - CEILING_DB
        if over > MAX_LIMIT_DB:
            gain -= over - MAX_LIMIT_DB
            y = x * np.float32(undb(gain))
            over = MAX_LIMIT_DB
            capped = True
        if over > 0:
            y = limit(y, CEILING_DB - 0.3)            # margin for the oversampled peak
        got, _ = loudness(y)
        if capped or abs(got - target_lufs) <= 0.5:
            break
        gain += target_lufs - got
    notes = []
    if target_lufs - got > 0.5:
        notes.append("transient-capped %.1f dB under target" % (target_lufs - got))
    if over > 0:
        notes.append("limited %.1f dB" % over)
    return y, gain, "; ".join(notes)


HOUSE_SET = {"D", "E", "F", "G", "A", "A#", "C"}    # D minor / aeolian (docs/audio-bible.md section 1)
PITCHES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
# A key per wing (design ruling, 2026-11-26; audio-bible section 1): natural minor keys, as semitones from D minor.
KEYS = {"D minor": 0, "E minor": 2, "C minor": -2, "A minor": 7, "G minor": 5}
KEY_OF = {}                      # cue out -> its "key" (cues.json); filled by main(), default D minor


def key_set(name="D minor"):
    s = KEYS[name]
    return {PITCHES[(PITCHES.index(n) + s) % 12] for n in HOUSE_SET}


def in_key(ch, keyset=HOUSE_SET):
    """Share of chroma energy on the key's pitch classes (1.0 = all in key); the house key unless told."""
    tot = sum(v for _, v in ch)
    return round(sum(v for n, v in ch if n in keyset) / (tot + 1e-12), 2)


def chroma(x):
    """Pitch-class energy (C..B) from 55 Hz to 2 kHz, for checking a stem's key."""
    names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
    m = x.mean(axis=1).astype(np.float64)
    hop = SR // 2
    acc = np.zeros(12)
    win = np.hanning(SR)
    for s in range(0, len(m) - SR, hop):
        spec = np.abs(np.fft.rfft(m[s: s + SR] * win))
        f = np.fft.rfftfreq(SR, 1.0 / SR)
        sel = (f > 55) & (f < 2000)
        pc = (np.round(12 * np.log2(f[sel] / 440.0)) + 9) % 12
        np.add.at(acc, pc.astype(int), spec[sel] ** 2)
    acc /= acc.max() + 1e-12
    order = np.argsort(acc)[::-1]
    return [(names[k], round(float(acc[k]), 2)) for k in order]


def slice_steps(x, max_s=0.9, min_s=0.06):
    """Split a run of footsteps into single steps by onset."""
    e, w = envelope(x, 0.005)
    peak = e.max()
    on_thr = peak * undb(-24.0)
    off_thr = peak * undb(-42.0)
    steps = []
    i = 0
    n = len(e)
    while i < n:
        if e[i] > on_thr:
            a = i
            # a step ends when the level stays below off_thr for 40 ms, or the next onset
            j = a + 1
            quiet = 0
            while j < n:
                if e[j] < off_thr:
                    quiet += 1
                    if quiet * w >= 0.04 * SR:
                        break
                else:
                    quiet = 0
                # a fresh onset after a dip is a new step
                if j - a > int(0.12 * SR / w) and e[j] > on_thr and e[j - 1] < on_thr * 0.5:
                    break
                j += 1
            s0 = max(0, a * w - int(0.005 * SR))
            s1 = min(len(x), j * w + int(0.03 * SR))
            seg = x[s0:s1]
            if min_s * SR <= len(seg):
                steps.append(seg[: int(max_s * SR)])
            i = j
        else:
            i += 1
    # drop steps far quieter than the loudest (scuffs, room noise)
    if steps:
        lv = [np.sqrt(np.mean(s ** 2)) for s in steps]
        top = max(lv)
        steps = [s for s, l in zip(steps, lv) if l > top * undb(-18.0)]
    return steps


# ---------------------------------------------------------------- per-kind
def process_cue(cue, defaults):
    kind = cue["kind"]
    p = dict(defaults.get(kind, {}))
    p.update({k: v for k, v in cue.items() if k not in ("src",)})
    ch = int(p["channels"])
    target = float(p["lufs"])
    results = []

    takes = [decode(os.path.join(SRC_DIR, s), ch, cue.get("pre_af")) for s in cue["src"]]
    for s, t in zip(cue["src"], takes):          # a generator can return digital silence (pass 2's guqin)
        if np.abs(t).max() < 1e-4:
            raise RuntimeError("source is silent: " + s)
    for m in cue.get("mix", []):                 # a layer mixed into every take: {"src", "gain_db", "offset_s"}
        lay = decode(os.path.join(SRC_DIR, m["src"]), ch, m.get("pre_af"))
        if np.abs(lay).max() < 1e-4:
            raise RuntimeError("mix source is silent: " + m["src"])
        lay = lay * float(undb(float(m.get("gain_db", -12.0))))
        off = int(float(m.get("offset_s", 0.0)) * SR)
        for k, t in enumerate(takes):            # tile the layer over the take (it is a loop), from its offset
            reps = int(np.ceil((len(t) + off) / len(lay))) + 1
            tiled = np.concatenate([lay] * reps)[off: off + len(t)]
            takes[k] = (t + tiled).astype(np.float32)

    if kind == "steps":
        pieces = []
        for t in takes:
            pieces.extend(slice_steps(remove_dc(t)))
        names = ["%s_%02d" % (cue["out"], k + 1) for k in range(len(pieces))]
        clips = [(n, fade(trim_silence(s, pre_s=0.003, post_s=0.04), 0.002, 0.04), "oneshot", {}) for n, s in zip(names, pieces)]
    elif kind in ("oneshot", "stinger"):
        clips = []
        for k, t in enumerate(takes):
            name = "%s_%02d" % (cue["out"], k + 1)
            y = trim_silence(remove_dc(t), post_s=0.25 if kind == "stinger" else 0.06)
            y = fade(y, 0.003, 0.6 if kind == "stinger" else 0.05)
            clips.append((name, y, kind, {}))
    else:  # loop, bed, stem
        clips = []
        if p.get("join") and len(takes) > 1:
            # "join": the takes are one long clip (two 30 s takes of the same bed -> 60 s):
            # each take's soft ends trimmed, then equal-power crossfaded into the next
            # LEVEL-MATCHED first: each take brought to the first's loudness, or the loop steps between them
            # (the Vestibule's ruined autumn bed was -34.5 for 30 s, then -28.3: the 2026-11-30 loudness walk)
            X = int(float(p["xfade"]) * SR)
            y = trim_soft_ends(remove_dc(takes[0]))
            l0 = loudness(y)[0]
            for t in takes[1:]:
                t = trim_soft_ends(remove_dc(t))
                lt = loudness(t)[0]
                if l0 > -70.0 and lt > -70.0:
                    t = (t * np.float32(undb(l0 - lt))).astype(np.float32)
                r = np.linspace(0.0, 1.0, X, dtype=np.float32)[:, None]
                y = np.concatenate([y[:-X], y[-X:] * np.cos(r * np.pi / 2) + t[:X] * np.sin(r * np.pi / 2), t[X:]])
            takes = [y]
        for k, t in enumerate(takes):
            name = cue["out"] if len(takes) == 1 else "%s_%02d" % (cue["out"], k + 1)
            y = remove_dc(t)
            meta = {}
            if p.get("intro"):                     # play the opening once, loop the body
                y, ls = loop_with_intro(y, float(p["xfade"]))
                meta["loop_start"] = ls
            else:
                if kind in ("bed", "stem"):
                    y = trim_soft_ends(y)
                y = loop_crossfade(y, float(p["xfade"]))
            clips.append((name, y, kind, meta))

    for name, y, k, meta in clips:
        y, gain, note = normalise(y, target, use_limiter=(k in ("oneshot", "stinger", "steps")))
        out = os.path.join(OUT_DIR, name + ".ogg")
        encode_ogg(y, out, p["q"])
        # Vorbis can overshoot a very sharp transient by about 1 dB (inter-sample), so
        # check the decoded file and, if it is over the ceiling, encode it again quieter.
        over = true_peak_db(decode(out, ch)) - CEILING_DB
        if over > 0.2:
            y = y * np.float32(undb(-over - 0.2))
            gain -= over + 0.2
            note = "; ".join(filter(None, [note, "codec overshoot: %.1f dB down" % (over + 0.2)]))
            encode_ogg(y, out, p["q"])
        results.append(measure(name, out, ch, k, target, p, gain, note, src_len=len(y),
                               loop_start=meta.get("loop_start", 0)))
    return results


BUS_FIELD = {"sfx": 0, "music": 1000, "ui": 2000, "voice": 3000, "ambience": 4000}   # AudioSource `bus`


def measure(name, path, ch, kind, target, p, gain=None, note="", src_len=None, loop_start=0):
    back = decode(path, ch)
    i, tp = loudness(back)
    size_kb = os.path.getsize(path) / 1024.0
    r = {
        "name": name, "kind": kind, "channels": ch,
        "seconds": round(len(back) / SR, 3),
        "lufs": round(i, 1), "target": target, "true_peak_db": round(tp, 1),
        "size_kb": round(size_kb, 1), "budget_kb": p.get("budget_kb"),
        "over_budget": bool(p.get("budget_kb") and size_kb > p["budget_kb"]),
        "bus": p.get("bus", "sfx"), "bus_field": BUS_FIELD[p.get("bus", "sfx")],
    }
    if gain is not None:
        r["gain_db"] = round(float(gain), 1)
    if note:
        r["note"] = note
    if src_len is not None:
        r["sample_drift"] = int(len(back) - src_len)    # Vorbis must be gapless for loops
    if kind in ("loop", "bed", "stem"):
        r["loop_start_ms"] = int(round(loop_start * 1000 / SR))
        r["loop_end_ms"] = 0                         # 0 = the clip's end
        r["seam_ratio"] = round(float(seam_ratio(back, loop_start)), 2)
    if kind == "stem":
        r["chroma"] = chroma(back)
        r["key"] = KEY_OF.get(name, "D minor")
        r["in_key"] = in_key(r["chroma"], key_set(r["key"]))
    return r


def outputs_of(cue_out):
    """Existing output files that belong to a cue (bare name or _NN variants)."""
    pat = re.compile(re.escape(cue_out) + r"(_\d\d)?\.ogg$")
    return sorted(fn for fn in os.listdir(OUT_DIR) if pat.fullmatch(fn))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--only", nargs="*", help="cue 'out' names to process")
    ap.add_argument("--check", action="store_true", help="measure existing outputs, do not process")
    a = ap.parse_args()

    with open(CUES, encoding="utf-8") as f:
        spec = json.load(f)
    for cue in spec["cues"]:
        if cue.get("key"):
            assert cue["key"] in KEYS, (cue["out"], cue["key"])
            KEY_OF[cue["out"]] = cue["key"]
    os.makedirs(OUT_DIR, exist_ok=True)
    report = []
    prev = {}
    if os.path.exists(REPORT):
        with open(REPORT, encoding="utf-8") as f:
            prev = {r["name"]: r for r in json.load(f)}
    if os.path.exists(REPORT) and a.only:
        with open(REPORT, encoding="utf-8") as f:
            # a cue's own rows only (its bare name or _NN): a prefix dropped amb_vestibule_ruined_autumn with amb_vestibule_ruined
            mine = re.compile("(?:%s)(?:_\\d\\d)?$" % "|".join(re.escape(o) for o in a.only))
            report = [r for r in json.load(f) if not mine.fullmatch(r["name"])]

    for cue in spec["cues"]:
        if a.only and cue["out"] not in a.only:
            continue
        if a.check:
            p = dict(spec["defaults"][cue["kind"]]); p.update(cue)
            for fn in outputs_of(cue["out"]):
                ls_ms = prev.get(fn[:-4], {}).get("loop_start_ms", 0)
                report.append(measure(fn[:-4], os.path.join(OUT_DIR, fn), int(p["channels"]), cue["kind"],
                                      float(p["lufs"]), p, loop_start=int(round(ls_ms * SR / 1000))))
            continue
        for fn in outputs_of(cue["out"]):          # a re-slice may make fewer variants
            os.remove(os.path.join(OUT_DIR, fn))
        report.extend(process_cue(cue, spec["defaults"]))
        print("done", cue["out"], flush=True)

    report.sort(key=lambda r: r["name"])
    with open(REPORT, "w", encoding="utf-8", newline="\n") as f:
        json.dump(report, f, indent=1)
        f.write("\n")
    # For game core: the AudioSource loop points of every looping clip, and the boot set
    # (project.json "audio_boot": every one-shot and stinger; beds and stems load with
    # their room). Both are derived, so they can never disagree with the files.
    loops = {r["name"]: {"loop_start_ms": r["loop_start_ms"], "loop_end_ms": r["loop_end_ms"],
                         "bus": r["bus_field"]} for r in report if "loop_start_ms" in r}
    # A cue with "room" loads with that room (or wing), so it stays out of the boot set.
    room_of = {c["out"]: c.get("room") or c.get("load") for c in spec["cues"]}
    cue_of = lambda name: name if name in room_of else re.sub(r"_\d\d$", "", name)
    boot = sorted(r["name"] for r in report if r["kind"] in ("oneshot", "stinger", "steps")
                  and not room_of.get(cue_of(r["name"])))
    for fn, obj in (("loop_points.json", loops), ("audio_boot.json", boot)):
        with open(os.path.join(os.path.dirname(__file__), fn), "w", encoding="utf-8", newline="\n") as f:
            json.dump(obj, f, indent=1)
            f.write("\n")

    bad = 0
    print("\n%-32s %5s %6s %6s %6s %7s %s" % ("file", "ch", "sec", "LUFS", "tgt", "KB", "notes"))
    for r in report:
        flags = []
        capped = "capped" in r.get("note", "")
        # louder than target is always wrong; quieter is wrong unless the script chose
        # it (transient/peak cap), which the note records
        tol = 1.0 if r["kind"] in ("loop", "bed", "stem") else 2.0   # short clips measure noisily
        if r["lufs"] - r["target"] > 1.0 or (r["target"] - r["lufs"] > tol and not capped):
            flags.append("LOUDNESS")
        if r["true_peak_db"] > CEILING_DB + 0.5:
            flags.append("PEAK")
        if r["over_budget"]:
            flags.append("BUDGET")
        is_loop = r["kind"] in ("loop", "bed", "stem")
        if is_loop and r.get("seam_ratio", 0) > 4:
            flags.append("SEAM")
        if is_loop and r.get("sample_drift"):          # a loop that is not gapless clicks
            flags.append("DRIFT %d" % r["sample_drift"])
        if r.get("in_key") is not None and r["in_key"] < 0.9:
            flags.append("KEY")
        bad += bool(flags)
        extra = " ".join(flags + ([r["note"]] if r.get("note") else []))
        if "seam_ratio" in r:
            extra += " seam=%.2f" % r["seam_ratio"]
        if "chroma" in r:
            extra += " key~%s in_key=%.2f" % (",".join(n for n, _ in r["chroma"][:4]), r["in_key"])
        print("%-32s %5d %6.2f %6.1f %6.1f %7.1f %s" % (r["name"], r["channels"], r["seconds"], r["lufs"], r["target"], r["size_kb"], extra))
    total = sum(r["size_kb"] for r in report)
    print("\n%d files, %.0f KB total, %d flagged" % (len(report), total, bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
