"""Writes project/data/captions.json: a caption for every audio event (the source of the captions).

    python -I audio/tools/make_captions.py project/data/audio_cues.json project/data/captions.json

A new event in audio_cues.json fails here until it has a caption (or "none"); mm_tests checks the same.
"""
import json
import re
import sys

# words that tell what a sound means, not how it sounds: what happened, or the game's own nouns for it (mm_tests checks
# the same list, tests/test_audio.cpp)
MEANING = r"\b(you|your|held|place|right|wrong|home|learned|given|found|will not|not yet|boon|curse|cursed|spell|renown|teja|pamor|unlock|unlocked|granted|grant|restored|solved|puzzle|working|reward|gain|gained|clue|hint|keeper)s?\b"

K, D = "key", "detail"
E = {}


def put(kind, text, *ids, **kw):
    for i in ids:
        e = {"kind": kind, "text": text}
        e.update(kw)
        E[i] = e


# ---- KEY: what tells the player something they might not see -------------------------------
# a held book (possession, curses): only ever the held book (curses act only while it is held)
put(K, "[a string lurches, pages riffle]", "possession.start")
put(K, "[a low throbbing drone]", "possession.loop", hold=True)
put(K, "[a taut string slackens]", "possession.end", ends="possession.loop")
put(K, "[a low swell, then a hiss]", "curse.trigger")
put(K, "[breathy whispers over a hum]", "curse.active", hold=True)
put(K, "[leather skitters, pages flutter]", "curse.flee")
put(K, "[a low throb pushes outward]", "curse.repel")
put(K, "[a deep warble draws inward]", "curse.attract")
put(K, "[a gust; books thud down]", "curse.scatter")
put(K, "[a binding creaks and groans]", "curse.heavy")
put(K, "[a breathy hush]", "curse.whisper")
put(K, "[flames gutter and hiss out]", "curse.darken")
# the Closed Stacks
put(K, "[a sharp hiss]", "closed.ash.too_hot")
put(K, "[wood scorches, hissing]", "closed.ash.scorch")
put(K, "[embers crackle and hiss]", "closed.ash.held", hold=True)   # carried, or lying loose and hot
put(K, "[a hiss dies away]", "closed.ash.cool")
put(K, "[metal groans, a deep thud]", "closed.lead.strain")
put(K, "[a heavy scrape on stone]", "closed.lead.drag")
put(K, "[floorboards groan, then settle]", "closed.lead.floor")
put(K, "[a reversed whoosh and chime]", "closed.loop.return")
put(K, "[silk ties, a still chime]", "closed.loop.ribbon")
put(K, "[a low magnetic hum]", "closed.lodestone.hum", hold=True)
put(K, "[a soft magnetic tug]", "closed.lodestone.lean")
put(K, "[a slow throb, filings stream]", "closed.lodestone.walk")
put(K, "[a magnetic snap, a book falls]", "closed.lodestone.seize")
# shelving
put(K, "[a book slides in snugly]", "item.place_correct")
put(K, "[a hollow clunk]", "item.place_wrong")
put(K, "[a book slides in and settles]", "shelve.right_slot")
put(K, "[a short slide, a muffled touch]", "shelve.right_row")
# the bells (a puzzle: the pitch is the point)
put(K, "[a bell]", "bell.ring")
put(K, "[a bell, lowest]", "bell.ring.0")
put(K, "[a bell, low]", "bell.ring.1")
put(K, "[a bell, high]", "bell.ring.2")
put(K, "[a bell, highest]", "bell.ring.3")
# discoveries
put(K, "[a rising harp chord]", "puzzle.solved")
put(K, "[a low, unresolved chord]", "mystery.beat")
put(K, "[a paper slip crinkles]", "musing.found")
put(K, "[a click, a glass shimmer]", "working.discover")
put(K, "[a warm glass chime]", "boon.grant")
put(D, "[a faint gong fades]", "teja.gain")
put(D, "[a singing bowl tightens]", "teja.refine")
put(D, "[a warm bronze bell]", "renown.gain")
put(K, "[a shimmer settles to a chime]", "spell.upgrade")
# doors and ways
put(K, "[a lock turns]", "lock.open")
put(K, "[a door opens]", "door.open")
put(K, "[an iron latch rattles, stuck]", "door.locked")
put(K, "[a catch clicks, wood scrapes]", "portal.hidden.open")
put(K, "[wood scrapes, a catch clicks]", "portal.hidden.close")
put(K, "[a deep papery whoosh]", "portal.fold")
put(K, "[a gilt harp, bowed bronze]", "portal.stratum.1")
put(K, "[a warbling, out-of-tune chime]", "portal.stratum.2")
put(K, "[clockwork, a glassy tone]", "portal.stratum.3")
put(K, "[a deep pressure, crackling]", "portal.stratum.4")
# time
put(K, "[a slow harp figure circles]", "turning")
put(K, "[a dry swirl of paper]", "season.autumn")
put(K, "[frost crackles on glass]", "season.winter")
put(K, "[drips and a bright chime]", "season.spring")
put(K, "[a warm, low swell]", "season.summer")
put(K, "[a soft descending celesta]", "sleep.start")
put(K, "[a low cello, rising harp]", "sleep.wake")
# the cat
put(K, "[the cat meows]", "pet.meow")
put(K, "[a rising meow]", "pet.ask")
put(K, "[the cat chirps]", "pet.chirp")
# the rooms: what changed, and what happens by itself
put(K, "[a drawer jams]", "map-gallery.drawer_stuck")
put(K, "[a small iron door creaks]", "chronicle-stacks.cage_open")
put(K, "[castors roll, a wooden clunk]", "catalogue-hall.case_seat")
put(K, "[rope rasps, then drops]", "music-room.ropes_untie")
put(K, "[a heavy case scrapes upright]", "long-stair.case_upright")
put(K, "[wax cracks]", "chandlery.wax_free")
put(K, "[the clocks strike]", "automaton-workshop.clocks_strike")
put(K, "[a bronze bell tolls]", "music-room.hour_bells")
put(K, "[a deep bronze hum]", "music-room.frame_hum")
put(K, "[a slow fiddle air]", "music-room.quiet_tune")
put(K, "[a tuning fork hums]", "chapel-of-rites.fork_hum")
put(K, "[scenery drops from the flies]", "little-theatre.fly_in")
put(K, "[a clock ticks on the stage]", "little-theatre.stage_clock", hold=True)
put(K, "[a key clinks into a dish]", "keepers-quarters.key_drop")
put(K, "[a kettle rumbles and rattles]", "keepers-quarters.kettle_boil")
put(K, "[water gurgles away]", "cellar-archive.drain", hold=True)

# ---- DETAIL: only with "every sound" -----------------------------------------------------------
put(D, "[steps on stone]", "footstep.stone")
put(D, "[steps on iron]", "footstep.iron")
put(D, "[steps on boards]", "footstep.wood")
put(D, "[steps on carpet]", "footstep.carpet")
put(D, "[steps on brick]", "footstep.brick")
put(D, "[soft paws]", "pet.step.stone", "pet.step.wood", "pet.step.carpet", "pet.step.brick")
put(K, "[a stone step rocks]", "long-stair.step_rock")   # the seventh step's clue (its puzzle's prompt)
put(D, "[a stone lifts]", "long-stair.step_lift")
put(D, "[a shelf creaks, far off]", "far.shelf_creak")
put(D, "[steps in the gallery]", "far.steps_gallery")
put(D, "[steps, somewhere]", "far.steps_stone")
put(D, "[a book settles, far off]", "far.book_settle")
put(D, "[pages flutter, far off]", "far.page_flutter")
put(D, "[old timber ticks]", "far.timber_tick")
put(D, "[a latch, far off]", "far.latch")
put(D, "[water drips]", "far.drip")
put(D, "[a ladder creaks, far off]", "far.ladder_creak")
put(D, "[wind at a window]", "far.window_gust")
put(D, "[a scuff, leather creaks]", "item.grab")
put(D, "[a rustle]", "item.carry")
put(D, "[a soft clunk]", "item.land")
put(D, "[a book opens]", "book.open")
put(D, "[a book closes]", "book.close")
put(D, "[a page turns]", "book.page_turn")
put(D, "[a heavy page turns]", "book.page_turn_folio")
put(D, "[a scroll unrolls]", "read.scroll.open")
put(D, "[a scroll rolls up]", "read.scroll.close")
put(D, "[a roller creaks]", "read.scroll.creak")
put(D, "[a tiny click]", "book.pin")
put(D, "[leather rustles, a muffled thump]", "bag.put")
put(D, "[a quill scratches]", "quill.write")
put(D, "[a drawer slides]", "furniture.drawer")
put(D, "[cloth rustles]", "use.choice")
put(D, "[a press thumps]", "craft.make")
put(D, "[something heavy scrapes]", "furniture.drag.start", hold=True)
put(D, "[the ladder rolls]", "ladder.roll")
put(D, "[a scratch, a soft whoosh]", "lamp.kindle")
put(D, "[a small puff]", "lamp.snuff")
put(D, "[a flame flares]", "lamp.relight")
put(D, "[an airy whoosh, a crackle]", "spell.kindle")
put(D, "[a rising whoosh]", "spell.beckon")
put(D, "[paper rustles, knitting]", "spell.mend")
put(D, "[a falling shimmer, a hush]", "spell.quell")
put(D, "[a reversed whoosh, a far click]", "spell.recall")
put(D, "[thread cinches tight]", "spell.fasten")
put(D, "[a steady glassy ring]", "spell.ward")
put(D, "[a tiny bright sparkle]", "spell.gleam")
put(D, "[silk drawn aside]", "spell.unveil")
put(D, "[pages riffle through air]", "spell.sift")
put(D, "[air swirls inward]", "spell.gather")
put(D, "[a deep rising swell]", "spell.hoist")
put(D, "[a cool hiss settles]", "spell.douse")
put(D, "[a low hum swells upward]", "spell.levitate.cast")
put(D, "[a soft hovering hum]", "spell.levitate.loop", hold=True)
put(D, "[an oak door opens]", "portal.oak.open")
put(D, "[an oak door closes]", "portal.oak.close")
put(D, "[an iron door opens]", "portal.iron.open")
put(D, "[an iron door closes]", "portal.iron.close")
put(D, "[a curtain drawn back]", "portal.curtain.open")
put(D, "[a curtain falls closed]", "portal.curtain.close")
put(D, "[a trapdoor lifts]", "portal.trapdoor.open")
put(D, "[a trapdoor drops shut]", "portal.trapdoor.close")
put(D, "[a soft muffled whoomp]", "portal.through")
put(D, "[a deep thud, a dull ring]", "closed.lead.set_down")
put(D, "[a bed creaks, a quilt settles]", "bed.sleep")
put(D, "[the cat purrs]", "pet.purr")
put(D, "[the cat purrs]", "pet.purr.loop", hold=True)
put(D, "[the cat pounces]", "pet.pounce")
put(D, "[the cat lands]", "pet.land")
put(D, "[soft thumps on the floor]", "pet.fetch")
put(D, "[a shimmer, a tiny bell]", "pet.wake")
put(D, "[the globe spins]", "map-gallery.globe_spin")
put(D, "[paper on an iron hook]", "map-gallery.chart_hang")
put(D, "[a wick, dipped]", "chandlery.dip")
put(D, "[ink poured]", "scriptorium.ink")
put(D, "[string slides loose]", "chronicle-stacks.untie")
put(D, "[a faint glassy ring]", "automaton-workshop.bell_lift")
put(D, "[a crank ratchets]", "music-room.gramophone_wind")
put(D, "[a soft thump, crackle]", "music-room.needle_drop")
put(D, "[iron creaks, water gurgles]", "cellar-archive.pump")
put(D, "[nails squeal, wood splinters]", "cellar-archive.prise")
put(D, "[a hollow wooden thump]", "cellar-archive.chest_set")
put(D, "[wood creaks, a soft knock]", "tablet-vault.tray_level")
put(D, "[a rope runs out, a thud]", "returns.counterweight")
put(D, "[tea pours, a cup clinks]", "returns.tea_pour")
put(D, "[clockwork engages, a rumble]", "flett-shelves.lens_turn")

# ---- the stops: no sound of their own; each ends its loop's caption --------------------------
STOPS = {"curse.end": "curse.active", "closed.ash.held_end": "closed.ash.held",
         "closed.lodestone.hum_end": "closed.lodestone.hum", "furniture.drag.stop": "furniture.drag.start",
         "spell.levitate.end": "spell.levitate.loop", "pet.purr.stop": "pet.purr.loop",
         "little-theatre.stage_clock.stop": "little-theatre.stage_clock", "cellar-archive.drain.stop": "cellar-archive.drain"}
for s, l in STOPS.items():
    E[s] = {"kind": "none", "ends": l}
# ---- retired mechanics (writing's review, 2026-11-28): the loop's tear (Fasten holds it for good), the
# Lodestone's chain (cut, #17: Quell dispels), the ash-tongs (cut: Douse), the cot (retired, GDD 4.14: sleep
# is in the bedroom). Their events stay in the cue file until game core stops calling them; never captioned.
for i in ["closed.loop.tear", "closed.lodestone.chain", "closed.ash.tongs", "cot.sleep", "cot.wake"]:
    E[i] = {"kind": "none", "retired": True}
# ---- none: the interface, and the beds and music
for i in ["ui.click", "ui.menu.open", "ui.menu.close", "ui.pause", "ui.resume", "dial.click", "music-room.hum"]:
    E[i] = {"kind": "none"}

# the puzzles' own stingers (audio_cues.json rooms.<room>.puzzles.<id>.stinger -> event "<id>.stinger"):
# a silent puzzle's big one is its mystery beat, the rest are a solve
cues = json.load(open(sys.argv[1], encoding="utf-8"))
SILENT = {"long-stair.stair-of-argument", "map-gallery.one-coast", "chandlery.four-flames", "scriptorium.four-inks",
          "chronicle-stacks.letters-in-order", "chronicle-stacks.the-bundle"}
stingers = {}
for room in cues["rooms"].values():
    if not isinstance(room, dict):
        continue
    for pid, p in room.get("puzzles", {}).items():
        if isinstance(p, dict) and p.get("stinger") and p.get("variants") and not p.get("stinger_event"):
            src = E["mystery.beat"] if pid in SILENT else E["puzzle.solved"]
            stingers[pid + ".stinger"] = {"kind": K, "text": src["text"]}

missing = [e for e in cues["events"] if e not in E]
extra = [e for e in E if e not in cues["events"]]
assert not missing and not extra, (missing, extra)
for i, e in list(E.items()) + list(stingers.items()):
    t = e.get("text", "")
    assert e["kind"] == "none" or (t.startswith("[") and t.endswith("]") and len(t.encode()) <= 48), (i, t)
    assert "green" not in t and "hand" not in t, (i, t)
    # A CAPTION SAYS THE SOUND, not what it means (design ruling, 2026-12-20): what it means is the note's to say
    assert not re.search(MEANING, t), (i, t)
E.update(stingers)

doc = {
    "_doc": [
        "CAPTIONS for audio's sound events, keyed by event id (project/data/audio_cues.json events, and each "
        "solo-room puzzle's own stinger, '<puzzle id>.stinger'). Written by audio, 2026-11-28; the KEY/DETAIL "
        "split is engine-shell-gaps' accessibility list (mm/accessibility), extended to every event.",
        "kind: key (world_caption CAPTION_KEY: shown by default), detail (CAPTION_DETAIL: only with 'every sound'), "
        "none (not captioned: the interface, beds and music).",
        "source: pass the event's entity (or -1), so the caption is marked left / right / behind.",
        "hold: a loop; caption it for as long as it sounds (a long ms) and end it (world_caption_end) on the stop. "
        "ends: this event stops that loop, so end that loop's caption.",
        "No caption names who is behind the curses; a curse is the held book's, and only while it is held.",
    ],
    "captions": {"default_ms": {"key": 3500, "detail": 2000, "hold": 600000}, "events": E},
}
out = sys.argv[2]
with open(out, "w", encoding="utf-8", newline="\n") as f:
    json.dump(doc, f, ensure_ascii=False, indent=1)
    f.write("\n")
print(len(E), "entries;", sum(1 for e in E.values() if e["kind"] == K), "key,",
      sum(1 for e in E.values() if e["kind"] == D), "detail,", len(stingers), "puzzle stingers")
