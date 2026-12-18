#!/usr/bin/env python3
"""Build project/data/audio_cues.json: every audio cue as data, for game core.

    python audio/tools/build_audio_cues.py          # build and check
    python audio/tools/build_audio_cues.py --check  # check only (exit 1 on a problem)

Inputs (all in audio/tools/):
  events.json      hand-authored: events, rooms (layers, puzzles, room events), wings
  cues.json        every clip and how it was made (kind, bus, room)
  report.json      what process_audio.py measured: variants, length, loudness, loop points

The output adds each clip's variants, length, bus numbers, loop points and load group,
expands rooms (layers by restoration, room tones by season and state), and resolves
every puzzle to its stinger and SFX. It fails if anything points at a clip or event that
does not exist, and warns about a game-ready clip that nothing uses.
"""
import argparse
import fnmatch
import glob
import io
import json
import math
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(ROOT, "project", "data", "audio_cues.json")

BUSES = {  # logical bus -> AudioSource field, world_audio_play_clip bus, mixer enum (index)
    "sfx":      {"source_bus": 0,    "play_clip_bus": 0, "mixer": "BUS_SFX",      "mixer_index": 2},
    "music":    {"source_bus": 1000, "play_clip_bus": 1, "mixer": "BUS_MUSIC",    "mixer_index": 1},
    "ui":       {"source_bus": 2000, "play_clip_bus": 2, "mixer": "BUS_UI",       "mixer_index": 4},
    "voice":    {"source_bus": 3000, "play_clip_bus": 3, "mixer": "BUS_VOICE",    "mixer_index": 3},
    "ambience": {"source_bus": 4000, "play_clip_bus": 4, "mixer": "BUS_AMBIENCE", "mixer_index": 5},
}
PRESETS = {  # metres; play_clip takes milli world units and the world is 1 unit = 1 m
    "near": {"ref_m": 1.0, "max_m": 30.0, "rolloff": 1000, "use": "books landing, a shelf slide, a candle, small props"},
    "body": {"ref_m": 1.5, "max_m": 25.0, "rolloff": 1000, "use": "another body's footsteps, handling and casts"},
    "room": {"ref_m": 3.0, "max_m": 60.0, "rolloff": 1000, "use": "doors, locks, the ladder, furniture, big props"},
    "far":  {"ref_m": 6.0, "max_m": 60.0, "rolloff": 1000, "use": "room scatter: distant detail placed 10-25 m away"},
}
SEASONS = ["autumn", "winter", "spring", "summer"]
THRESHOLDS = [0, 33, 66, 100]
WING_ROOMS = {"closed-stacks"}
# The game's loader (src/logic/catalog.h, AudioCues::CLIP_CAP / EVENT_CAP / ROOM_CAP) silently drops
# whatever is past its caps, so the build refuses to go past them. A cue, event or portal class marked
# "hold": true is made and processed but kept out of audio_cues.json until the cap is raised.
# An EVENT marked "hold" is also how a sound that has no take yet is declared (its id fixed for game
# core, its planned clip named): it is left out, and a puzzle that lists it plays without it.
GAME_CAPS = {"clips": 320, "events": 192, "rooms": 48}


def game_caps():
    """The caps as src/logic/catalog.h has them now (AudioCues), so raising CLIP_CAP there is enough:
    every cue marked "hold": "clip-cap" ships as soon as they all fit."""
    caps = dict(GAME_CAPS)
    h = os.path.join(ROOT, "src", "logic", "catalog.h")
    if os.path.exists(h):
        t = io.open(h, encoding="utf-8").read()
        m = re.search(r"EVENT_CAP = (\d+), ROOM_CAP = (\d+), CLIP_CAP = (\d+)", t)
        if m:
            caps = {"events": int(m.group(1)), "rooms": int(m.group(2)), "clips": int(m.group(3))}
    return caps


def load(name):
    with open(os.path.join(HERE, name), encoding="utf-8") as f:
        return json.load(f)


def build():
    src, cues, report = load("events.json"), load("cues.json"), load("report.json")
    errors, warnings = [], []

    # ---- clips: one entry per cue, with its game-ready variants
    by_cue = {}
    names = {c["out"] for c in cues["cues"]}
    for r in report:
        cue = r["name"] if r["name"] in names else re.sub(r"_\d\d$", "", r["name"])
        if cue not in names:
            errors.append("report.json has %s, which no cue makes" % r["name"])
            continue
        by_cue.setdefault(cue, []).append(r)
    boot = set(load("audio_boot.json"))
    clips = {}
    caps = game_caps()
    # "hold": "clip-cap" cues ship together once the loader's clip cap holds them all (the 4 IRs count)
    n_irs = len(load("reverb.json")["presets"])
    base = [c for c in cues["cues"] if not c.get("hold")]
    capped = [c for c in cues["cues"] if c.get("hold") == "clip-cap"]
    cap_ok = len(base) + len(capped) + n_irs <= caps["clips"]

    def is_held(c):
        return bool(c.get("hold")) and not (c.get("hold") == "clip-cap" and cap_ok)
    held = sorted(c["out"] for c in cues["cues"] if is_held(c))
    held_cues = {c["out"]: c for c in cues["cues"] if is_held(c)}
    for c in cues["cues"]:
        if is_held(c):
            continue
        rs = sorted(by_cue.get(c["out"], []), key=lambda r: r["name"])
        if not rs:
            errors.append("cue %s has no processed file (run process_audio.py)" % c["out"])
            continue
        kind = c["kind"]
        e = {"kind": kind, "bus": rs[0]["bus"], "variants": [r["name"] for r in rs],
             "duration_ms": [int(round(r["seconds"] * 1000)) for r in rs],
             "kb": round(sum(r["size_kb"] for r in rs), 1)}
        if kind in ("loop", "bed", "stem"):
            e["loop"] = True
            e["loop_start_ms"] = [r.get("loop_start_ms", 0) for r in rs]
        # STREAM (design ruling, 2026-12-08): music stems and the long ambience beds stream; short effects stay decoded.
        # A bed or a stem, or anything longer than 30 s (the gramophone's record); the engine side is fp-memory's
        if kind in ("bed", "stem") or max(r["seconds"] for r in rs) > 30.0:
            e["stream"] = True
        room = c.get("room")
        if c.get("load") == "shared":
            e["load"] = "shared"
        elif all(r["name"] in boot for r in rs):
            e["load"] = "boot"
        elif room in WING_ROOMS:
            e["load"] = "wing:" + room
        elif room:
            e["load"] = "room:" + room
        elif kind in ("bed", "stem"):
            m = re.match(r"(?:amb|mus)_(.+?)_(?:ruined|restored|l\d)", c["out"])
            e["load"] = "room:" + m.group(1).replace("_", "-") if m else "on_demand"
        else:
            e["load"] = "on_demand"
        clips[c["out"]] = e

    # ---- reverb: presets and their impulse responses (audio/tools/make_irs.py)
    rv = load("reverb.json")
    for name, pr in rv["presets"].items():
        clips[pr["ir"]] = {"kind": "ir", "bus": None, "variants": [pr["ir"]],
                           "duration_ms": [int(round(pr["seconds"] * 1000))], "kb": pr["kb"], "load": "shared"}

    used = {pr["ir"] for pr in rv["presets"].values()}
    events = {}

    def use_clip(cid, where):
        if cid not in clips:
            errors.append("%s: no clip %r" % (where, cid))
        used.add(cid)

    def add_event(ev, where):
        if ev["id"] in events:
            errors.append("duplicate event %s" % ev["id"])
        events[ev["id"]] = ev

    held_events = []

    def resolve(ev, rid=None):
        """An event plays its own clip once it ships. "hold": "until_clip" waits for it; meanwhile a
        "stand_in" ({clip, pitch, volume}) plays instead, or, with none, the event is held."""
        ev = dict(ev)
        hold = ev.get("hold")
        if hold == "until_clip" and (ev.get("clip") or ev.get("clip_wait")) in clips:
            hold = None
        if hold and ev.get("stand_in"):
            planned = ev["clip"]
            ev.update(ev.pop("stand_in"))
            ev["stand_in_for"] = planned
            hold = None
        if hold:
            h = {"id": ev["id"], "planned_clip": ev.get("clip"), "why": ev.get("hold_why", "")}
            if rid:
                h["room"] = rid
            held_events.append(h)
            return None
        for k in ("hold", "hold_why", "stand_in", "clip_wait"):
            ev.pop(k, None)
        return ev

    for ev in src["events"]:
        ev = resolve(ev)
        if ev:
            add_event(ev, "events")
    room_live_events = {}
    for rid, room in src["rooms"].items():
        room_live_events[rid] = []
        for ev in room.get("events", []):
            ev = resolve(ev, rid)
            if not ev:
                continue
            ev["room"] = rid
            room_live_events[rid].append(ev["id"])
            add_event(ev, rid)
    held_ids = {h["id"] for h in held_events}

    for eid, ev in events.items():
        if "clip" in ev:
            use_clip(ev["clip"], eid)
            ev.setdefault("volume", 1000)
            ev["variants"] = clips.get(ev["clip"], {}).get("variants", [])
            if ev.get("where") == "position" and ev.get("preset") not in PRESETS:
                errors.append("%s: position needs a preset" % eid)
        elif "stop" not in ev:
            errors.append("%s: neither clip nor stop" % eid)
        if "stop" in ev and ev["stop"] not in events:
            errors.append("%s: stops unknown event %s" % (eid, ev["stop"]))
        for t in ev.get("then", []):
            if "clip" in t:
                use_clip(t["clip"], eid + " then")
            elif t.get("event") not in events:
                errors.append("%s: then -> unknown event %s" % (eid, t.get("event")))
        for d in ev.get("duck", []):
            if d["bus"] not in BUSES:
                errors.append("%s: duck bus %s" % (eid, d["bus"]))

    # ---- LEVELS: each event held to its group's limit (levels.json), from its clips' measured loudness (loudness.json).
    # Its authored volume is the most it plays at. What was used is written out, for mm_tests (tests/test_audio.cpp)
    lv, loud = load("levels.json"), load("loudness.json")

    def group_of(eid):
        return next((g for g, d in lv["groups"].items() if any(fnmatch.fnmatchcase(eid, p) for p in d["events"])), None)

    def hold(eid, e, group, variants, bus, where, preset):
        """e["volume"] down to the group's limit; e["group"] and e["clip_loud"] say why."""
        if group is None:
            errors.append("%s: in no group of levels.json: say how loud it may be" % eid)
            return
        missing = [v for v in variants if v not in loud]
        if missing or not variants:
            errors.append("%s: %s not measured (run audio/tools/loudness.py)" % (eid, missing or "no clip"))
            return
        at = sum(loud[v]["loud"] for v in variants) / len(variants)
        there = at + lv["bus_db"][bus]
        if where != "listener":              # placed: heard as from its usual distance, and panned (3 dB less than at both ears)
            p = PRESETS[preset or "near"]
            far = max(0.0, lv["usual_distance_m"][preset or "near"] - p["ref_m"]) * p["rolloff"] / 1000.0
            there += 20 * math.log10(p["ref_m"] / (p["ref_m"] + far)) - 10 * math.log10(2)
        most = 1000 * 10 ** ((lv["groups"][group]["limit"] - there) / 20)
        e["volume"] = max(1, min(int(e.get("volume", 1000)), int(most)))
        e["group"] = group
        e["clip_loud"] = round(at, 1)
        e["full_loud"] = round(there, 1)

    for eid, ev in events.items():
        if "clip" not in ev:
            continue
        hold(eid, ev, group_of(eid), ev["variants"], ev["bus"], ev.get("where", "listener"), ev.get("preset"))
        for t in ev.get("then", []):         # (the game plays a follow-up clip at the listener, on the effects)
            if "clip" in t:
                hold(eid + " then", t, group_of(eid), clips.get(t["clip"], {}).get("variants", []), "sfx", "listener", None)

    # ---- rooms: layers by restoration, room tones by season, puzzles
    rooms = {}
    for rid, room in src["rooms"].items():
        key = rid.replace("-", "_")
        out = {"floor": room["floor"], "footstep_event": "footstep." + room["floor"]}
        if out["footstep_event"] not in events:
            errors.append("%s: no event %s" % (rid, out["footstep_event"]))
        out["layers"] = []
        held_layers = [c for c in room.get("layers", []) if c in held_cues]
        if held_layers:                  # made, waiting on the clip cap: the room plays no music meanwhile
            out["held_layers"] = held_layers
        for i, cid in enumerate(room.get("layers", [])):
            if held_layers:
                break
            use_clip(cid, rid + " layers")
            ls = clips.get(cid, {}).get("loop_start_ms", [0])[0]
            out["layers"].append({"layer": i, "clip": cid, "enter_at_restoration": THRESHOLDS[i], "loop_start_ms": ls})
        # A room either has a bed per season x state (amb_<room>_<state>_<season>),
        # or names one bed per state in events.json ("beds": {"ruined", "restored"})
        # that every season shares (out["seasonal_beds"] = False). A named bed with
        # "{season}" in it borrows another room's seasonal set (amb_still_room_ruined_{season}).
        fixed = room.get("beds")
        beds = {}
        for s in SEASONS:
            beds[s] = {}
            for st in ("ruined", "restored"):
                cid = fixed[st].format(season=s) if fixed else "amb_%s_%s_%s" % (key, st, s)
                if not fixed and cid not in clips and "amb_%s_%s" % (key, st) in clips:
                    cid = "amb_%s_%s" % (key, st)   # no take for this season: the room's season-neutral bed
                if cid in held_cues and room.get("beds_stand_in"):   # its own take waits on the clip cap
                    out.setdefault("held_beds", sorted({fixed[x] for x in fixed if fixed[x] in held_cues}))
                    cid = room["beds_stand_in"][st].format(season=s)
                use_clip(cid, rid + " beds")
                beds[s][st] = cid
        out["beds"] = beds
        out["seasonal_beds"] = len({b["ruined"] for b in beds.values()}) > 1
        mine = "amb_%s_" % key
        borrowed = sorted({c for b in beds.values() for c in b.values() if not c.startswith(mine)})
        if borrowed:                     # another room's beds stand in (load them with this room too)
            out["borrowed_beds"] = borrowed
            if room.get("beds_note"):
                out["beds_note"] = room["beds_note"]
        fb = {st: "amb_%s_%s" % (key, st) for st in ("ruined", "restored")}
        if all(v in clips for v in fb.values()):
            out["fallback_beds"] = fb
            used.update(fb.values())
        out["events"] = room_live_events[rid]
        if room.get("wing"):                     # a key per wing (audio-bible section 1): its music's key
            w = src.get("music_wings", {}).get(room["wing"])
            if not w:
                errors.append("%s: no music_wings.%s" % (rid, room["wing"]))
            else:
                out["wing"] = room["wing"]
                out["key"] = w["key"]
        out["reverb"] = room["reverb"]
        if out["reverb"] not in rv["presets"]:
            errors.append("%s: no reverb preset %s" % (rid, out["reverb"]))
        out["scatter"] = room.get("scatter", [])
        for sc in out["scatter"]:
            if sc["event"] not in events:
                errors.append("%s: scatter event %s" % (rid, sc["event"]))
        # zones: a part of the room with its own reverb (zone_kinds.<kind>) or floor (footstep.<floor>)
        zones = []
        for z in room.get("zones", []):
            z = dict(z)
            if "kind" in z and z["kind"] not in src["reverb_zone_kinds"]:
                errors.append("%s zone %s: no reverb zone kind %s" % (rid, z.get("at"), z["kind"]))
            if "kind" in z:
                z["reverb"] = src["reverb_zone_kinds"].get(z["kind"])
            if "floor" in z:
                z["footstep_event"] = "footstep." + z["floor"]
                if z["footstep_event"] not in events:
                    errors.append("%s zone %s: no event %s" % (rid, z.get("at"), z["footstep_event"]))
            if "kind" not in z and "floor" not in z:
                errors.append("%s zone %s: neither kind nor floor" % (rid, z.get("at")))
            # the same rects in ENGINE WORLD metres, for the game: a block-out point (x, y) of room n is engine
            # (250 (n - 1) - x, z = y) (tools/author_slice.py Room.E); [x0, z0, x1, z1], low corner first
            if rid not in ROOM_X:
                errors.append("%s zone %s: the room is not in author_slice.py's ROOM_ORDER" % (rid, z.get("at")))
            else:
                ox = ROOM_X[rid]
                z["world_rects_m"] = [[round(min(ox - r[0], ox - r[2]), 3), min(r[1], r[3]),
                                       round(max(ox - r[0], ox - r[2]), 3), max(r[1], r[3])] for r in z["rect_m"]]
            zones.append(z)
        if zones:
            out["zones"] = zones
        puzzles = {}
        for pid, p in room.get("puzzles", {}).items():
            st = p["stinger"]
            if st in held_ids:
                errors.append("%s: its stinger %s is held" % (pid, st))
            if st in events:
                q = {"stinger_event": st}
            else:
                use_clip(st, pid)
                q = {"stinger": st, "bus": "music", "where": "listener",
                     "duck": [{"bus": "music", "gain": p.get("duck_music", 0.5), "ramp_ms": 300,
                               "hold_ms": p.get("hold_ms", 5000), "release_ms": 1500}],
                     "skip_if_stinger_within_ms": 3000,
                     "variants": clips.get(st, {}).get("variants", [])}
                hold(pid + ".stinger", q, group_of(pid + ".stinger"), q["variants"], "music", "listener", None)
            q["sfx_events"] = [s for s in p.get("sfx", []) if s not in held_ids]
            held_here = [s for s in p.get("sfx", []) if s in held_ids]
            if held_here:                # declared, no take yet: plays without them until they ship
                q["held_sfx"] = held_here
            for s in q["sfx_events"]:
                if s not in events:
                    errors.append("%s: unknown sfx event %s" % (pid, s))
            if "notes" in p:
                q["notes"] = p["notes"]
            puzzles[pid] = q
        out["puzzles"] = puzzles
        loads = sorted({c for c, e in clips.items() if e["load"] == "room:" + rid})
        out["load"] = loads
        out["load_kb"] = round(sum(clips[c]["kb"] for c in loads), 1)
        rooms[rid] = out

    portals = dict(src["portals"])
    portals["classes"] = {k: v for k, v in portals["classes"].items() if not v.get("hold")}
    names_in = [v for c in portals["classes"].values() for v in c.values()] + \
        [portals["through"], portals["fold"]] + list(portals["stratum"].values())
    for eid in names_in:
        if eid not in events:
            errors.append("portals: unknown event %s" % eid)
    for kind, pr in src["reverb_zone_kinds"].items():
        if pr not in rv["presets"]:
            errors.append("reverb_zone_kinds %s: no preset %s" % (kind, pr))

    # a prop's use -> its event (the game's UK_USE plays it at the prop): every use must be writing's, every event ours
    use_ids = set()
    for f in glob.glob(os.path.join(ROOT, "project", "data", "rooms", "*.json")):
        with open(f, encoding="utf-8") as fh:
            use_ids |= {u.get("id") for u in json.load(fh).get("uses", [])}
    uses = {k: v for k, v in src.get("uses", {}).items()}
    for uid, eids in uses.items():
        if uid.startswith("_"):
            continue
        for e in (eids if isinstance(eids, list) else [eids]):
            eid = e[0] if isinstance(e, list) else e
            if eid not in events:
                errors.append("uses %s: unknown event %s" % (uid, eid))
        if uid not in use_ids:
            errors.append("uses %s: no such use in project/data/rooms" % uid)
    step_on = dict(src.get("step_on", {}))
    on_the_hour = dict(src.get("on_the_hour", {}))
    while_flag = dict(src.get("while_flag", {}))
    for eid, w in while_flag.items():
        if not eid.startswith("_") and (w["room"] not in rooms or not events.get(eid, {}).get("loop")):
            errors.append("while_flag %s: needs a loop event and a known room" % eid)
    for what, m in (("step_on", step_on), ("on_the_hour", on_the_hour), ("while_flag", while_flag)):
        for eid in m:
            if not eid.startswith("_") and eid not in events:
                errors.append("%s: unknown event %s" % (what, eid))
    for eid, h in on_the_hour.items():
        if not eid.startswith("_") and h["room"] not in rooms:
            errors.append("on_the_hour %s: no room %s" % (eid, h["room"]))

    wings = {}
    for wid, w in src.get("wings", {}).items():
        for sc in w.get("scatter", []):
            if sc["event"] not in events:
                errors.append("%s: scatter event %s" % (wid, sc["event"]))
        loads = sorted(c for c, e in clips.items() if e["load"] == "wing:" + wid)
        wings[wid] = dict(w, load=loads, load_kb=round(sum(clips[c]["kb"] for c in loads), 1))

    for cid in clips:
        if cid not in used:
            warnings.append("clip %s is not used by any event or room" % cid)
    for what, n in (("clips", len(clips)), ("events", len(events)), ("rooms", len(rooms))):
        if n > caps[what]:
            errors.append("%d %s: over the game loader's cap of %d (src/logic/catalog.h), which drops the rest "
                          "silently; mark some \"hold\" or raise the cap" % (n, what, caps[what]))

    doc = {
        "_doc": ("Every audio cue as data (generated by audio/tools/build_audio_cues.py from "
                 "audio/tools/events.json + the processed files; do not edit by hand). Clip files are "
                 "project/assets/audio/<variant>.ogg. To play an event: pick one of its variants with a "
                 "presentation RNG (never the sim RNG; avoid the last pick), then play_clip at the event's "
                 "point with the preset (where=position), play_clip_2d (where=listener), or start the "
                 "looping AudioSource on the named object (where=attached; stop it with the event whose "
                 "'stop' names it). Rules and the driving code: docs/audio-events.md."),
        "version": 3,
        "schema": "docs/audio-events.md section 6 (stable: keys are only ever added)",
        "units": {"distance": "metres; pass x1000 as milli world units (1 world unit = 1 m)",
                  "volume": "0..1000", "pitch": "1000 = unchanged", "time": "ms"},
        "buses": BUSES,
        "presets": PRESETS,
        "levels": {g: d["limit"] for g, d in lv["groups"].items()},
        "restoration": {"layer_thresholds": THRESHOLDS,
                        "bed_mix": "equal power: ruined gain cos(r*pi/200), restored gain sin(r*pi/200), r = restoration %",
                        "bed_ramp_ms": 2000, "enter_fade_ms": 3000, "layer_fade_in_ms": 4000, "leave_fade_ms": 3000,
                        "start_group": "layers already unlocked on entering start together with world_audio_play_group",
                        "late_layer": ("start all four layers together on entering (world_audio_play_group), the locked "
                                       "ones at volume 0, and raise a layer's volume over layer_fade_in_ms when its "
                                       "threshold is crossed: a layer started later from its beginning plays out of "
                                       "phase with the others"),
                        "wing_change_leave_fade_ms": 1200,
                        "wing_change": ("leaving for a room in another key (rooms.<id>.key differs: another music wing), "
                                        "the old room's layers fade out over wing_change_leave_fade_ms while the new "
                                        "room's come in over enter_fade_ms, so two keys never sound together at full; "
                                        "within one wing leave_fade_ms")},
        "mix_states": src.get("mix_states", {}),
        "seasons": {"order": SEASONS, "default": "autumn", "crossfade_ms": 20000,
                    "change_event": "season.<season>"},
        "events": events,
        "rooms": rooms,
        "wings": wings,
        "music_wings": src.get("music_wings", {}),
        "portals": portals,
        "uses": uses,
        "step_on": step_on,
        "on_the_hour": on_the_hour,
        "while_flag": while_flag,
        "reverb": {"sends": rv["sends"], "presets": rv["presets"], "zone_kinds": src["reverb_zone_kinds"],
                   "rule": "a room's reverb is rooms.<id>.reverb; a zone inside it (an alcove, a vault, a gallery) "
                           "uses zone_kinds.<kind>. Only the listener's room or zone reverberates."},
        "clips": clips,
        "boot": sorted(b for b in boot if any(b in c["variants"] for c in clips.values())),   # shipped clips only
        "held": {"cues": held, "why": "made and processed, kept out until the game's audio caps are raised",
                 "events": held_events,
                 "events_why": "declared with their ids so game core can hook them; no take yet (the pass 8 plan, "
                               "docs/audio-pipeline.md), or waiting on the clip cap",
                 "caps": caps,
                 "clip_cap_cues": {"count": len(capped), "ship_when_clip_cap_at_least": len(base) + len(capped) + n_irs,
                                   "shipped": cap_ok}},
    }
    return doc, errors, warnings


def _room_x():
    """Each room's engine x, as tools/author_slice.py places it (ROOM_ORDER: room n at 250 (n - 1)); read without
    importing it (it pulls in the authoring tools)."""
    import ast
    with open(os.path.join(ROOT, "tools", "author_slice.py"), encoding="utf-8") as f:
        tree = ast.parse(f.read())
    for node in tree.body:
        if isinstance(node, ast.Assign) and any(getattr(t, "id", "") == "ROOM_ORDER" for t in node.targets):
            return {rid: 250.0 * i for i, rid in enumerate(ast.literal_eval(node.value))}
    raise SystemExit("tools/author_slice.py: no ROOM_ORDER")


ROOM_X = _room_x()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    doc, errors, warnings = build()
    for w in warnings:
        print("warning:", w)
    for e in errors:
        print("ERROR:", e)
    n_var = sum(len(c["variants"]) for c in doc["clips"].values())
    print("%d events, %d rooms, %d clips (%d files), boot %d files" %
          (len(doc["events"]), len(doc["rooms"]), len(doc["clips"]), n_var, len(doc["boot"])))
    if errors:
        sys.exit(1)
    if a.check:
        with open(OUT, encoding="utf-8") as f:
            if json.load(f) != doc:
                print("ERROR: project/data/audio_cues.json is stale; rebuild it")
                sys.exit(1)
        return
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with io.open(OUT, "w", encoding="utf-8", newline="\n") as f:
        json.dump(doc, f, indent=1, ensure_ascii=False)
        f.write("\n")
    print("wrote", os.path.relpath(OUT, ROOT))


if __name__ == "__main__":
    main()
