#!/usr/bin/env python3
"""SHIPPING AUDIO: the game's clips re-encoded for the download, the masters untouched.

    python audio/tools/ship_audio.py                      # build/ship-audio/ (only what changed)
    python audio/tools/ship_audio.py --project-out build/ship-project
                                                          # ...and a project whose assets/audio is it
    python audio/tools/ship_audio.py --check              # quality and seams against the masters

The dev build plays project/assets/audio (Ogg Vorbis, the masters). The export plays these:
Ogg Opus at a bitrate per family, the same file names (a clip is still <name>.ogg; Ogg Opus plays
wherever Ogg Vorbis does, Safari 18.4 and later included), so audio_cues.json and the engine's
clip lookup do not change.

  mus_  music stems, stereo        OPUS_KBPS["mus"]  (a stem that is effectively mono: mono, less)
  amb_  room tones, stereo         OPUS_KBPS["amb"]
  stg_  stingers, stereo           OPUS_KBPS["stg"]
  sfx_  one-shots and loops, mono  OPUS_KBPS["sfx"]
  ui_   mono                       OPUS_KBPS["ui"]
  ir_   impulse responses: copied as they are (a convolver hears every artefact)

LOOPS STAY SAMPLE-EXACT. Every clip WebAudio loops (stems, beds, loop events) is encoded WRAPPED:
the loop's own last 20 ms before it and its first 20 ms after it, so the codec sees the seam as the
middle of the sound; the Ogg Opus header's pre-skip then hides the lead-in and the last page's
granule position trims the tail. Decoded (ffmpeg, Edge's decodeAudioData), the file is the loop,
sample for sample in length, and its seam is the master's.

Every encode is measured against its master (into build/ship-audio/ship_audio.json; --check
re-reads it): the mean band-level difference (1/3-octave bands, frames 43 ms, only bands within
40 dB of the frame's loudest), its 95th percentile, the decoded length and the loop seam. A file
over LIMITS steps up the LADDER until it is within them; one still over at the top fails the run.
docs/audio-pipeline.md section 3 has the numbers.
Needs ffmpeg (libopus) and numpy. Deterministic per ffmpeg build.
"""
import argparse
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys

import numpy as np

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
MASTERS = os.path.join(ROOT, "project", "assets", "audio")
CUES = os.path.join(ROOT, "project", "data", "audio_cues.json")
OUT = os.path.join(ROOT, "build", "ship-audio")
SR = 48000                         # Opus decodes at 48 kHz
WRAP = 960                         # 20 ms each side of a loop
OPUS_KBPS = {"mus": 56, "mus_mono": 40, "amb": 56, "stg": 64, "sfx": 56, "ui": 56}
LADDER = (0, 8, 16, 32, 48, 72)       # a file over the limits steps up by these until it is within them
LEAN_KBPS = {"mus": 48, "mus_mono": 40, "amb": 48, "stg": 56, "sfx": 48, "ui": 48}   # --lean: these, no ladder
MONO_SIDE_DB = -30.0               # a stereo stem whose side is this far under its mid ships mono
# THE LIMITS a ship encode must meet against its master: the mean and 95th-percentile difference of its
# 1/3-octave band levels (dB). For scale: a transparent re-encode (Vorbis q6) scores 0.3-0.5 / 1-2; Opus
# 56k on a room tone 0.7 / 2.1. A stem is heard under three others and the bed, so its limits are wider.
LIMITS = {"mus": (0.9, 4.0), "default": (0.8, 2.6)}
CLICK_LIMIT = 3.0                  # a loop's seam: no more than 3x the file's usual high-frequency energy
                                   # (and no worse than twice the master's)


def run(cmd, data=None):
    p = subprocess.run(cmd, input=data, capture_output=True)
    if p.returncode:
        raise RuntimeError(" ".join(cmd[:6]) + ": " + p.stderr.decode(errors="replace")[-400:])
    return p


def pcm(path, ch):
    p = run(["ffmpeg", "-v", "error", "-i", path, "-f", "f32le", "-ac", str(ch), "-ar", str(SR),
             "-af", "aresample=resampler=soxr:precision=28", "-"])
    return np.frombuffer(p.stdout, dtype=np.float32).reshape(-1, ch).copy()


def channels_of(path):
    p = run(["ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries", "stream=channels",
             "-of", "csv=p=0", path])
    return int(p.stdout.decode().strip() or 1)


# ---- Ogg pages: the pre-skip and the last granule are rewritten for a wrapped loop ----------------
def _crc_table():
    t = []
    for i in range(256):
        r = i << 24
        for _ in range(8):
            r = ((r << 1) ^ 0x04C11DB7) if r & 0x80000000 else (r << 1)
        t.append(r & 0xFFFFFFFF)
    return t


CRC = _crc_table()


def ogg_crc(b):
    c = 0
    for x in b:
        c = ((c << 8) & 0xFFFFFFFF) ^ CRC[((c >> 24) & 0xFF) ^ x]
    return c


def ogg_pages(data):
    i, out = 0, []
    while i < len(data):
        assert data[i:i + 4] == b"OggS", "not an Ogg page"
        nseg = data[i + 26]
        segs = data[i + 27:i + 27 + nseg]
        n = 27 + nseg + sum(segs)
        out.append(bytearray(data[i:i + n]))
        i += n
    return out


def page_fix_crc(p):
    p[22:26] = b"\0\0\0\0"
    p[22:26] = struct.pack("<I", ogg_crc(bytes(p)))


def unwrap_opus(path, head, length):
    """A wrapped encode -> the loop: pre-skip grows by `head`, the stream ends after `length` samples."""
    pages = ogg_pages(open(path, "rb").read())
    first = pages[0]
    body = 27 + first[26]
    assert first[body:body + 8] == b"OpusHead"
    pre = struct.unpack_from("<H", first, body + 10)[0]
    struct.pack_into("<H", first, body + 10, pre + head)
    page_fix_crc(first)
    last = pages[-1]
    end = pre + head + length
    old = struct.unpack_from("<q", last, 6)[0]
    assert old >= end, (old, end)
    prev = max((struct.unpack_from("<q", p, 6)[0] for p in pages[:-1]
                if struct.unpack_from("<q", p, 6)[0] >= 0), default=0)
    assert end > prev, "the trim reaches past the last page"     # trimming is only allowed in the last page
    struct.pack_into("<q", last, 6, end)
    page_fix_crc(last)
    with open(path, "wb") as f:
        for p in pages:
            f.write(p)


def encode_opus(x, path, kbps, wrapped_head=0, length=0):
    ch = x.shape[1]
    run(["ffmpeg", "-v", "error", "-y", "-f", "f32le", "-ar", str(SR), "-ac", str(ch), "-i", "-",
         "-c:a", "libopus", "-b:a", f"{kbps}k", "-vbr", "on", "-compression_level", "10",
         "-application", "audio", "-frame_duration", "20", "-map_metadata", "-1", "-fflags", "+bitexact",
         "-flags:a", "+bitexact", path], data=np.ascontiguousarray(x, dtype=np.float32).tobytes())
    if wrapped_head:
        unwrap_opus(path, wrapped_head, length)


# ---- measures -------------------------------------------------------------------------------
def band_edges():
    f, e = 50.0, []
    while f < 16000:
        e.append(f)
        f *= 2 ** (1 / 3)
    return np.array(e + [16000.0])


EDGES = band_edges()


def band_levels(x):
    m = x.mean(axis=1)
    N, H = 2048, 2048
    if len(m) < N:
        m = np.pad(m, (0, N - len(m)))
    w = np.hanning(N)
    frames = np.lib.stride_tricks.sliding_window_view(m, N)[::H] * w
    spec = np.abs(np.fft.rfft(frames, axis=1)) ** 2
    freqs = np.fft.rfftfreq(N, 1 / SR)
    idx = np.searchsorted(freqs, EDGES)
    bands = np.stack([spec[:, idx[i]:max(idx[i + 1], idx[i] + 1)].sum(axis=1) for i in range(len(EDGES) - 1)], axis=1)
    return 10 * np.log10(bands + 1e-12)


def band_diff(a, b):
    n = min(len(a), len(b))
    la, lb = band_levels(a[:n]), band_levels(b[:n])
    live = la > (la.max(axis=1, keepdims=True) - 40)
    live &= la > -100
    if not live.any():
        return 0.0, 0.0
    d = np.abs(la - lb)[live]
    return float(d.mean()), float(np.percentile(d, 95))


def seam(x, w=256):
    """A loop's click: the high-frequency energy across its seam (end into start) against the median of
    the same measure over the rest of the file. About 1 for a seamless loop; a click is many times it."""
    m = x.mean(axis=1)
    if len(m) < 8 * w:
        return 0.0
    def hf(seg):
        d = np.diff(seg)
        return float(np.mean(d * d))
    at = hf(np.concatenate([m[-w:], m[:w]]))
    starts = np.linspace(w, len(m) - 3 * w, 200).astype(int)
    usual = np.median([hf(m[s:s + 2 * w]) for s in starts]) + 1e-20
    return at / usual


# ---- what loops --------------------------------------------------------------------------------
def loop_clips(cues):
    out = set()
    clips = cues.get("clips", {})

    def add(name):
        if name in clips:
            out.update(clips[name].get("variants", []) or [name])
        elif name:
            out.add(name)
    for ev in cues.get("events", {}).values():
        if isinstance(ev, dict) and ev.get("loop") and not ev.get("stop"):
            for v in ev.get("variants", []):
                out.add(v)
    for room in cues.get("rooms", {}).values():
        if not isinstance(room, dict):
            continue
        for l in room.get("layers", []):
            add(l.get("clip"))
        for b in (room.get("beds") or {}).values():
            if isinstance(b, dict):
                for v in b.values():
                    if isinstance(v, str):
                        add(v)
    return out


def family(name):
    return name.split("_", 1)[0]


def plan(name, ch, loops, mono, rates=OPUS_KBPS):
    fam = family(name)
    if fam == "ir" or fam not in ("mus", "amb", "stg", "sfx", "ui"):
        return {"copy": True}
    loop = name in loops or fam in ("mus", "amb")
    out_ch = 1 if (ch == 1 or fam in ("sfx", "ui") or name in mono) else 2
    kbps = rates["mus_mono"] if (fam == "mus" and out_ch == 1) else rates[fam]
    return {"kbps": kbps, "ch": out_ch, "loop": loop}


def side_db(x):
    if x.shape[1] < 2:
        return -200.0
    m = (x[:, 0] + x[:, 1]) / 2
    s = (x[:, 0] - x[:, 1]) / 2
    return float(10 * np.log10((np.mean(s * s) + 1e-20) / (np.mean(m * m) + 1e-20)))


def sha1(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()


def build(out_dir, only=None, force=False, lean=False):
    cues = json.load(open(CUES, encoding="utf-8"))
    loops = loop_clips(cues)
    os.makedirs(out_dir, exist_ok=True)
    man_path = os.path.join(out_dir, "ship_audio.json")
    man = json.load(open(man_path, encoding="utf-8")) if os.path.exists(man_path) else {}
    files = sorted(f for f in os.listdir(MASTERS) if f.endswith(".ogg"))
    if only:
        files = [f for f in files if f[:-4] in only or f in only]
    rates = LEAN_KBPS if lean else OPUS_KBPS
    profile = json.dumps([rates, None if lean else LADDER, WRAP, MONO_SIDE_DB, LIMITS, CLICK_LIMIT])
    fails = []
    for k, f in enumerate(files):
        src = os.path.join(MASTERS, f)
        dst = os.path.join(out_dir, f)
        h = sha1(src)
        prev = man.get(f)
        if not force and prev and prev.get("src") == h and prev.get("profile") == profile and os.path.exists(dst):
            continue
        name = f[:-4]
        ch = channels_of(src)
        x = pcm(src, ch)
        mono = {name} if family(name) == "mus" and ch == 2 and side_db(x) < MONO_SIDE_DB else set()
        p = plan(name, ch, loops, mono, rates)
        if p.get("copy"):
            shutil.copyfile(src, dst)
            man[f] = {"src": h, "profile": profile, "copy": True, "bytes": os.path.getsize(dst),
                      "master_bytes": os.path.getsize(src)}
            continue
        y = x if p["ch"] == ch else x.mean(axis=1, keepdims=True)
        for step in ((0,) if lean else LADDER):       # the lowest bitrate that keeps it within the limits
            kbps = p["kbps"] + step
            if p["loop"] and len(y) > 4 * WRAP:
                wrapped = np.concatenate([y[-WRAP:], y, y[:WRAP]])
                encode_opus(wrapped, dst, kbps, WRAP, len(y))
            else:
                encode_opus(y, dst, kbps)
            r = measure(src, dst, ch, p["ch"], p["loop"], family(name), lean)
            if not r["fail"] or "band" not in r["fail"]:
                break
        r.update({"src": h, "profile": profile, "kbps": kbps, "ch": p["ch"], "loop": p["loop"],
                  "bytes": os.path.getsize(dst), "master_bytes": os.path.getsize(src)})
        man[f] = r
        if r["fail"]:
            fails.append((f, r["fail"]))
        if (k + 1) % 50 == 0:
            print(f"  {k + 1}/{len(files)}", flush=True)
            json.dump(man, open(man_path, "w", encoding="utf-8"), indent=1)
    for f in list(man):                               # a master that went away
        if f not in set(os.listdir(MASTERS)):
            man.pop(f)
            if os.path.exists(os.path.join(out_dir, f)):
                os.remove(os.path.join(out_dir, f))
    json.dump(man, open(man_path, "w", encoding="utf-8"), indent=1)
    return man, fails


def measure(src, dst, ch_master, ch_ship, loop, fam="", lean=False):
    a = pcm(src, ch_master)
    if ch_ship == 1 and ch_master == 2:
        a = a.mean(axis=1, keepdims=True)
    b = pcm(dst, ch_ship)
    mean, p95 = band_diff(a, b)
    r = {"len_master": len(a), "len": len(b), "band_db": round(mean, 3), "band_db_p95": round(p95, 3), "fail": ""}
    if loop:
        sa, sb = seam(a), seam(b)
        r.update({"seam_master": round(sa, 3), "seam": round(sb, 3)})
        if len(a) != len(b):
            r["fail"] = f"loop length {len(a)} -> {len(b)}"
        elif sb > CLICK_LIMIT and sb > 2 * sa:
            r["fail"] = f"seam {sa:.2f} -> {sb:.2f}"
    lim_mean, lim_p95 = LIMITS.get(fam, LIMITS["default"])
    if mean > lim_mean or p95 > lim_p95:
        if not lean:
            r["fail"] = (r["fail"] + "; " if r["fail"] else "") + f"band {mean:.2f} / p95 {p95:.2f} dB"
    return r


def summary(man):
    fam = {}
    for f, r in man.items():
        a = fam.setdefault(family(f[:-4]), [0, 0, 0, 0.0, 0.0])
        a[0] += 1
        a[1] += r.get("master_bytes", 0)
        a[2] += r.get("bytes", 0)
        if not r.get("copy"):
            a[3] = max(a[3], r.get("band_db", 0))
            a[4] = max(a[4], r.get("band_db_p95", 0))
    tot_m = sum(a[1] for a in fam.values())
    tot_s = sum(a[2] for a in fam.values())
    lines = [f"{'family':8} {'files':>5} {'masters MB':>11} {'ship MB':>8} {'ratio':>6} {'worst band dB':>14} {'worst p95':>9}"]
    for k in sorted(fam):
        a = fam[k]
        lines.append(f"{k:8} {a[0]:5d} {a[1] / 1e6:11.1f} {a[2] / 1e6:8.1f} {a[2] / max(a[1], 1):6.2f} {a[3]:14.2f} {a[4]:9.2f}")
    lines.append(f"{'all':8} {len(man):5d} {tot_m / 1e6:11.1f} {tot_s / 1e6:8.1f} {tot_s / max(tot_m, 1):6.2f}")
    return "\n".join(lines)


def project_out(dest, audio_dir):
    """A project for the export: the real one by junctions and hard links, its assets/audio the ship set."""
    src = os.path.join(ROOT, "project")
    if os.path.lexists(dest):
        clear_shadow(dest)
    os.makedirs(dest)

    def link_dir(a, b):
        if os.name == "nt":
            run(["cmd", "/c", "mklink", "/J", b, a])
        else:
            os.symlink(a, b)

    def mirror(s, d, skip):
        for e in os.listdir(s):
            ps, pd = os.path.join(s, e), os.path.join(d, e)
            if e == skip:
                continue
            if os.path.isdir(ps):
                link_dir(ps, pd)
            else:
                try:
                    os.link(ps, pd)
                except OSError:
                    shutil.copyfile(ps, pd)
    mirror(src, dest, "assets")
    os.makedirs(os.path.join(dest, "assets"))
    mirror(os.path.join(src, "assets"), os.path.join(dest, "assets"), "audio")
    link_dir(os.path.abspath(audio_dir), os.path.join(dest, "assets", "audio"))


def clear_shadow(dest):
    """Remove a shadow project WITHOUT following its junctions into the real project."""
    base = os.path.realpath(dest)

    def inside(p):     # a path reached through a link would resolve outside the shadow: never touch it
        r = os.path.realpath(p)
        if not (r == base or r.startswith(base + os.sep)):
            raise RuntimeError(f"refusing to delete {p}: it resolves to {r}, outside {base}")
    for dirpath, dirnames, filenames in os.walk(dest, topdown=True):
        inside(dirpath)
        keep = []
        for d in dirnames:
            p = os.path.join(dirpath, d)
            if os.path.islink(p) or (os.name == "nt" and os.path.isjunction(p)):
                os.rmdir(p) if os.name == "nt" else os.unlink(p)
            else:
                keep.append(d)
        dirnames[:] = keep
        for f in filenames:
            os.unlink(os.path.join(dirpath, f))
    for dirpath, dirnames, _ in sorted(os.walk(dest), key=lambda t: -len(t[0])):
        os.rmdir(dirpath)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--only", nargs="*")
    ap.add_argument("--force", action="store_true", help="re-encode everything")
    ap.add_argument("--check", action="store_true", help="re-measure every encode (re-encodes nothing)")
    ap.add_argument("--project-out", help="also write a project for the export whose assets/audio is --out")
    ap.add_argument("--lean", action="store_true", help="the smaller set: LEAN_KBPS, no ladder (measured, never failed)")
    a = ap.parse_args()
    if a.check:
        man = json.load(open(os.path.join(a.out, "ship_audio.json"), encoding="utf-8"))
        fails = [(f, r["fail"]) for f, r in man.items() if r.get("fail")]
    else:
        man, fails = build(a.out, a.only, a.force, a.lean)
    print(summary(man))
    if a.project_out:
        project_out(os.path.abspath(a.project_out), a.out)
        print("project for the export:", a.project_out)
    if fails:
        print(f"{len(fails)} over the limits:")
        for f, why in fails[:40]:
            print("  ", f, why)
        sys.exit(1)


if __name__ == "__main__":
    main()
