#!/usr/bin/env python3
"""THE NARRATION'S CLIPS AND CAPTIONS: the recorded lines, encoded for the game, and the data that times their words.

    python audio/tools/voice_lines.py --src <the recording folder>       # only what changed
    python audio/tools/voice_lines.py --src <...> --only vo_flett_opening_1
    python audio/tools/voice_lines.py --check                            # the data against the clips and the rules (no source)

The recording folder (or $MM_VOICE_SRC) holds audio/manifest.yaml, the takes it keeps and the texts. It writes:

  project/assets/audio/<line id>.ogg   Ogg Opus, mono, KBPS, levelled to LUFS: one encode from the kept take. A line whose
                                       take is gone, or whose clip was edited by hand since, comes from the clip instead
  project/data/voice_lines.json        each line's clip, length and captions (timed), and the works that speak
  audio/tools/voice_report.json        each line's source hash and levels: a line is encoded again only when it changes

WHEN a line plays is project/data/voice_rules.json, by hand. Every line must be reached by exactly one rule there or by its
work, and a trigger in the manifest this tool does not know, with no rule of its own, stops it: nothing is dropped quietly.

CAPTIONS: the text in phrases of at most PHRASE characters, each starting where its speech does. The phrases are laid on
the clip's silences, so that each has its share of the voiced time (characters), long silences first.
Needs ffmpeg (libopus), numpy and PyYAML.
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

import numpy as np

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
CLIPS = os.path.join(ROOT, "project", "assets", "audio")
LINES = os.path.join(ROOT, "project", "data", "voice_lines.json")
RULES = os.path.join(ROOT, "project", "data", "voice_rules.json")
REPORT = os.path.join(ROOT, "audio", "tools", "voice_report.json")
VOLUMES = os.path.join(ROOT, "writing", "works", "volumes.json")
KBPS = 32
LUFS = -20.0
PHRASE, PHRASE_BYTES = 110, 150          # the engine's caption holds 160 bytes
SETTINGS = f"opus {KBPS}k mono {LUFS} LUFS, phrases {PHRASE}, 1"
TEXTS = ("act1/act1.yaml", "act2/act2.yaml", "act3/act3.yaml", "act4/act4.yaml", "second/second.yaml", "rm/rm.yaml")
# A compressed clip is random bytes, and now and then they spell a word that tools/prepush_scan.py refuses. It is encoded
# again a hair louder or softer (dB, far under what can be heard), which gives it other bytes
NUDGE_DB = {"vo_flett_chandlery_4": 0.1}
PLAIN, OPEN = "A volume of it is closed.", "A volume of it is closed, once this room is open."


def ff(*a):
    p = subprocess.run(["ffmpeg", "-nostdin", "-hide_banner", *a], capture_output=True)
    if p.returncode:
        raise RuntimeError(p.stderr.decode(errors="replace")[-400:])
    return p


def seconds(path):
    p = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", path],
                       capture_output=True, text=True)
    return float(p.stdout.strip() or 0)


def phrases(text):
    """The text in phrases: sentences packed together up to PHRASE, a long one broken at its own stops."""
    out = []

    def fits(s):
        return len(s) <= PHRASE and len(s.encode()) <= PHRASE_BYTES

    def pack(parts):
        cur = ""
        for p in parts:
            if cur and not fits(cur + " " + p):
                out.append(cur)
                cur = p
            else:
                cur = (cur + " " + p).strip()
        if cur:
            out.append(cur)

    for para in re.split(r"\n\s*\n", text.strip()):
        parts = []
        for s in re.split(r"(?<=[.?!…])\s+", " ".join(para.split())):
            todo = [s]
            for stop in (r"(?<=[;:—])\s+", r"(?<=,)\s+", r"\s+"):
                todo = [q for t in todo for q in ([t] if fits(t) else re.split(stop, t))]
            if len(todo) > 1:                       # a broken sentence: its pieces put back together while they fit
                glued = [todo[0]]
                for q in todo[1:]:
                    if fits(glued[-1] + " " + q):
                        glued[-1] += " " + q
                    else:
                        glued.append(q)
                todo = glued
            parts += todo
        pack(parts)
    return out


def cues(clip, parts):
    """When each phrase starts (ms): the phrases' boundaries put on the clip's silences."""
    x = np.frombuffer(ff("-v", "error", "-i", clip, "-ac", "1", "-ar", "16000", "-f", "f32le", "-").stdout, np.float32)
    hop = 160                                       # 10 ms
    n = len(x) // hop
    db = 20 * np.log10(np.sqrt((x[:n * hop].reshape(n, hop) ** 2).mean(1)) + 1e-6)
    loud = db > np.percentile(db, 80) - 26
    idx = np.flatnonzero(loud)
    a0, a1 = int(idx[0]), int(idx[-1]) + 1
    gaps = [(int(p) + 1, int(q)) for p, q in zip(idx, idx[1:]) if q - p > 12]      # over 120 ms, [from, to) in hops
    voiced = np.concatenate([[0], np.cumsum(loud)])
    total = float(voiced[a1] - voiced[a0])
    w = np.array([len(p) for p in parts], float)
    want = w / w.sum() * total
    K = len(parts)
    if K == 1 or len(gaps) < K - 1:                 # no silences to lay them on: by the share of the time alone
        t = a0 + np.concatenate([[0], np.cumsum(w)[:-1]]) / w.sum() * (a1 - a0)
        return [0] + [int(v * 10) for v in t[1:]]
    G = len(gaps)
    pos = [voiced[g[0]] - voiced[a0] for g in gaps]
    cost = np.full((K - 1, G), np.inf)
    back = np.zeros((K - 1, G), int)

    def step(k, v):
        return ((v - want[k]) / (want[k] + 60)) ** 2

    def short(g):
        return 0.10 * max(0.0, 1.0 - (gaps[g][1] - gaps[g][0]) / 60.0)             # under 0.6 s: less likely a stop

    for g in range(G):
        cost[0][g] = step(0, pos[g]) + short(g)
    for k in range(1, K - 1):
        for g in range(k, G):
            c = [cost[k - 1][h] + step(k, pos[g] - pos[h]) for h in range(g)]
            h = int(np.argmin(c))
            cost[k][g], back[k][g] = c[h] + short(g), h
    last = [cost[K - 2][g] + step(K - 1, total - pos[g]) for g in range(G)]
    g = int(np.argmin(last))
    chosen = [g]
    for k in range(K - 2, 0, -1):
        g = int(back[k][g])
        chosen.append(g)
    return [0] + [max(0, gaps[g][1] * 10 - 80) for g in reversed(chosen)]


def encode(src, out, nudge=0.0):
    said = ff("-nostats", "-i", src, "-af", "ebur128", "-f", "null", "-").stderr.decode(errors="replace")
    lu = float(re.findall(r"I:\s+(-?[\d.]+) LUFS", said)[-1])
    ff("-v", "error", "-y", "-i", src, "-map_metadata", "-1", "-af",
       f"volume={LUFS - lu + nudge:.2f}dB,alimiter=limit=0.89:level=false", "-ac", "1", "-ar", "48000", "-c:a", "libopus",
       "-b:a", f"{KBPS}k", "-vbr", "on", "-application", "audio", "-fflags", "+bitexact", "-flags:a", "+bitexact", out)
    return lu


def rule_lines(rules):
    """Every line a hand rule names: {id: [where, ...]}."""
    named = {}
    for kind in ("places", "events"):
        for g in rules[kind]:
            for u in g["lines"]:
                named.setdefault(u if isinstance(u, str) else u["line"], []).append(f"{kind} {g['id']}")
    return named


def check(data, rules, clips=True):
    bad = []
    by_id = {l["id"]: l for l in data["lines"]}
    named = rule_lines(rules)
    for w in data["works"]:
        for u in w["lines"]:
            named.setdefault(u["line"], []).append("work " + w["id"])
    for i in named:
        if i not in by_id:
            bad.append(f"{i}: a rule names it, and it is not a line")
    seconds_of = {l["second"] for l in data["lines"] if "second" in l}
    for i, l in by_id.items():
        n = len(named.get(i, []))
        if i in seconds_of:
            if n:
                bad.append(f"{i}: a second version, and a rule of its own ({named[i]})")
        elif n != 1:
            bad.append(f"{i}: reached by {n} rules {named.get(i, [])}")
        t = [c[0] for c in l["captions"]]
        if t[0] != 0 or any(b <= a for a, b in zip(t, t[1:])) or t[-1] >= l["ms"]:
            bad.append(f"{i}: captions out of time {t} of {l['ms']}")
        if any(len(c[1].encode()) > 160 for c in l["captions"]):
            bad.append(f"{i}: a caption over the engine's 160 bytes")
        if clips and not os.path.exists(os.path.join(CLIPS, l["id"] + ".ogg")):
            bad.append(f"{i}: no clip")
    for i in rules.get("line_gates", {}):
        if i not in by_id:
            bad.append(f"{i}: a gate for a line that is not there")
    if clips:
        for f in os.listdir(CLIPS):
            if f.startswith("vo_") and f[:-4] not in by_id:
                bad.append(f"{f}: a clip no line plays")
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--src", default=os.environ.get("MM_VOICE_SRC"))
    ap.add_argument("--only", nargs="*", default=[])
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    rules = json.load(open(RULES, encoding="utf-8"))["voice_rules"]
    if a.check:
        data = json.load(open(LINES, encoding="utf-8"))["voice_lines"]
        bad = check(data, rules)
        print("\n".join(bad) or f"{len(data['lines'])} lines, {len(data['works'])} works: ok")
        return 1 if bad else 0
    if not a.src:
        ap.error("--src (or $MM_VOICE_SRC): the recording folder")
    import yaml
    load = lambda p: yaml.safe_load(open(os.path.join(a.src, p), encoding="utf-8"))["lines"]
    texts = {l["id"]: l["text"] for p in TEXTS for l in load(p)}
    man = load("audio/manifest.yaml")
    gates, named = rules.get("line_gates", {}), rule_lines(rules)
    unknown = [f"{l['id']}: {l['trigger']}" for l in man
               if l["trigger"] not in (PLAIN, OPEN) and l["id"] not in gates and l["id"] not in named and "alternate_of" not in l]
    if unknown:
        print("triggers with no rule in voice_rules.json:\n  " + "\n  ".join(unknown))
        return 1
    report = json.load(open(REPORT, encoding="utf-8")) if os.path.exists(REPORT) else {}
    had = {}
    if os.path.exists(LINES):
        had = {l["id"]: l for l in json.load(open(LINES, encoding="utf-8"))["voice_lines"]["lines"]}

    def one(m):
        i = m["id"]
        clip = os.path.join(a.src, "audio", *m["file"].split("/"))
        take = os.path.join(a.src, "audio", "raw", m["file"].split("/")[0], "takes",
                            f"{os.path.splitext(os.path.basename(clip))[0]}__{m['generation_id']}.mp3")
        src = take if os.path.exists(take) and abs(seconds(take) - seconds(clip)) < 0.3 else clip
        text = texts[i]
        nudge = NUDGE_DB.get(i, 0.0)
        key = hashlib.sha256(open(src, "rb").read() + text.encode() + SETTINGS.encode() + (str(nudge).encode() if nudge else b"")).hexdigest()[:24]
        out = os.path.join(CLIPS, i + ".ogg")
        new = a.force or report.get(i, {}).get("key") != key or not os.path.exists(out) or i not in had
        if a.only and i not in a.only:
            new = False
        if new:
            lu = encode(src, out, nudge)
            parts = phrases(text)
            report[i] = {"key": key, "from": "take" if src == take else "clip", "source_lufs": lu, "bytes": os.path.getsize(out)}
            line = {"id": i, "ms": int(seconds(out) * 1000), "captions": [list(c) for c in zip(cues(out, parts), parts)]}
        elif i in had:
            line = {k: had[i][k] for k in ("id", "ms", "captions")}
        else:
            return None, False
        return line, new

    with ThreadPoolExecutor(max(2, (os.cpu_count() or 4) // 2)) as pool:
        got = list(pool.map(one, man))
    lines = [g[0] for g in got if g[0]]
    by_id = {l["id"]: l for l in lines}
    for m in man:
        if "alternate_of" in m and m["alternate_of"] in by_id:
            by_id[m["alternate_of"]]["second"] = m["id"]
    books = {}
    for v in json.load(open(VOLUMES, encoding="utf-8"))["volumes"]:
        b = re.sub(r"\.v\d+$", "", v["id"])
        if b not in books.setdefault(v["work"], []):
            books[v["work"]].append(b)
    works = {}
    for m in man:
        if "work" not in m or m["id"] in named:      # (a hand rule has it: a book does not use it up first)
            continue
        w = works.setdefault(m["work"], {"id": m["work"], "room": m["room"], "books": books[m["work"]], "lines": []})
        u = {"line": m["id"]}
        if m["trigger"] == OPEN:
            u["open"] = m["room"]
        u.update(gates.get(m["id"], {}))
        w["lines"].append(u)
    data = {"_doc": "GENERATED by audio/tools/voice_lines.py: the narration's lines (clip, length, timed captions) and the works "
                    "whose volumes bring them. When they play: voice_rules.json",
            "voice_lines": {"lines": lines, "works": list(works.values())}}
    s = json.dumps(data, ensure_ascii=False, indent=1)
    s = re.sub(r"\[\n\s+(\d+),\n\s+(\"(?:[^\"\\]|\\.)*\")\n\s+\]", r"[\1, \2]", s)
    with open(LINES, "w", encoding="utf-8", newline="\n") as f:
        f.write(s + "\n")
    for i in [i for i in report if i not in {m["id"] for m in man}]:
        del report[i]
    with open(REPORT, "w", encoding="utf-8", newline="\n") as f:
        f.write(json.dumps(report, indent=0, sort_keys=True) + "\n")
    bad = check(data["voice_lines"], rules)
    print(f"{sum(g[1] for g in got)} encoded, {len(lines)} lines, "
          f"{sum(r['bytes'] for r in report.values()) / 1e6:.1f} MB, {sum(l['ms'] for l in lines) / 6e4:.1f} min")
    print("\n".join(bad) or "every line is reached by one rule")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
