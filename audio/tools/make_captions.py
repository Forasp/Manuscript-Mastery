"""Writes project/data/captions.json: a caption for every audio event (the source of the captions).

    python -I audio/tools/make_captions.py project/data/audio_cues.json project/data/captions.json

A new event in audio_cues.json fails here until it has a caption (or "none"); mm_tests checks the same.
"""
import json
import sys

K, D = "key", "detail"
E = {}


def put(kind, text, *ids, **kw):
    for i in ids:
        e = {"kind": kind, "text": text}
        e.update(kw)
        E[i] = e


# ---- KEY: what tells the player something they might not see -------------------------------
# a held book (possession, curses): only ever the held book (curses act only while it is held)
put(K, "[the held book takes hold]", "possession.start")
put(K, "[the held book draws you on]", "possession.loop", hold=True)
put(K, "[it lets you go]", "possession.end", ends="possession.loop")
put(K, "[the held book wakes]", "curse.trigger")
put(K, "[the held book hums]", "curse.active", hold=True)
put(K, "[the held book twists away]", "curse.flee")
put(K, "[the held book pushes back]", "curse.repel")
put(K, "[the held book pulls]", "curse.attract")
put(K, "[books scatter from the held one]", "curse.scatter")
put(K, "[the held book grows heavy]", "curse.heavy")
put(K, "[a hush from the held book]", "curse.whisper")
put(K, "[the light dims round the held book]", "curse.darken")
# the Closed Stacks
put(K, "[too hot to hold]", "closed.ash.too_hot")
put(K, "[a scorch]", "closed.ash.scorch")
put(K, "[the hot book smoulders]", "closed.ash.held", hold=True)   # carried, or lying loose and hot
put(K, "[it cools]", "closed.ash.cool")
put(K, "[the book will not lift]", "closed.lead.strain")
put(K, "[the book will not be moved]", "closed.lead.drag")
put(K, "[it drops to the floor, hard]", "closed.lead.floor")
put(K, "[the book is back in its place]", "closed.loop.return")
put(K, "[it stays where it is put]", "closed.loop.ribbon")
put(K, "[a low hum, pulling]", "closed.lodestone.hum", hold=True)
put(K, "[the held book leans you on]", "closed.lodestone.lean")
put(K, "[the held book walks you on]", "closed.lodestone.walk")
put(K, "[a book comes down off its shelf]", "closed.lodestone.seize")
# shelving
put(K, "[it slides into place]", "item.place_correct")
put(K, "[a dull note: not here]", "item.place_wrong")
put(K, "[it settles in its place]", "shelve.right_slot")
put(K, "[the right shelf, not yet the slot]", "shelve.right_row")
# the bells (a puzzle: the pitch is the point)
put(K, "[a bell]", "bell.ring")
put(K, "[a bell, lowest]", "bell.ring.0")
put(K, "[a bell, low]", "bell.ring.1")
put(K, "[a bell, high]", "bell.ring.2")
put(K, "[a bell, highest]", "bell.ring.3")
# discoveries
put(K, "[something gives way]", "puzzle.solved")
put(K, "[a page you have not read]", "mystery.beat")
put(K, "[a pencil note, found]", "musing.found")
put(K, "[a working, learned]", "working.discover")
put(K, "[a boon, given]", "boon.grant")
put(D, "[teja gathers]", "teja.gain")
put(D, "[teja, refined]", "teja.refine")
put(D, "[renown grows]", "renown.gain")
put(K, "[a spell grows stronger]", "spell.upgrade")
# doors and ways
put(K, "[a lock turns]", "lock.open")
put(K, "[a door opens]", "door.open")
put(K, "[locked]", "door.locked")
put(K, "[a hidden door opens]", "portal.hidden.open")
put(K, "[a hidden door closes]", "portal.hidden.close")
put(K, "[the way folds]", "portal.fold")
put(K, "[into the Legendary]", "portal.stratum.1")
put(K, "[into the Divergent]", "portal.stratum.2")
put(K, "[into the Projected]", "portal.stratum.3")
put(K, "[into the Severed]", "portal.stratum.4")
# time
put(K, "[every book lifts from its shelf]", "turning")
put(K, "[autumn comes to the house]", "season.autumn")
put(K, "[winter comes to the house]", "season.winter")
put(K, "[spring comes to the house]", "season.spring")
put(K, "[summer comes to the house]", "season.summer")
put(K, "[sleep]", "sleep.start")
put(K, "[you wake]", "sleep.wake")
# the cat
put(K, "[the cat meows]", "pet.meow")
put(K, "[the cat asks to follow]", "pet.ask")
put(K, "[the cat chirps]", "pet.chirp")
# the rooms: what changed, and what happens by itself
put(K, "[a drawer, stuck fast]", "map-gallery.drawer_stuck")
put(K, "[the cage opens]", "chronicle-stacks.cage_open")
put(K, "[the case settles into place]", "catalogue-hall.case_seat")
put(K, "[the ropes come loose]", "music-room.ropes_untie")
put(K, "[the case stands upright]", "long-stair.case_upright")
put(K, "[the spares come free of the wax]", "chandlery.wax_free")
put(K, "[the clocks strike]", "automaton-workshop.clocks_strike")
put(K, "[bells mark the hour]", "music-room.hour_bells")
put(K, "[the frame hums]", "music-room.frame_hum")
put(K, "[a record plays, quietly]", "music-room.quiet_tune")
put(K, "[a tuning fork hums]", "chapel-of-rites.fork_hum")
put(K, "[scenery drops from the flies]", "little-theatre.fly_in")
put(K, "[a clock ticks on the stage]", "little-theatre.stage_clock", hold=True)
put(K, "[a key falls]", "keepers-quarters.key_drop")
put(K, "[the kettle boils]", "keepers-quarters.kettle_boil")
put(K, "[water drains away]", "cellar-archive.drain", hold=True)

# ---- DETAIL: only with "every sound" -----------------------------------------------------------
put(D, "[steps on stone]", "footstep.stone")
put(D, "[steps on iron]", "footstep.iron")
put(D, "[steps on boards]", "footstep.wood")
put(D, "[steps on carpet]", "footstep.carpet")
put(D, "[steps on brick]", "footstep.brick")
put(D, "[soft paws]", "pet.step.stone", "pet.step.wood", "pet.step.carpet", "pet.step.brick")
put(K, "[a loose step rocks underfoot]", "long-stair.step_rock")   # the seventh step's clue (its puzzle's prompt)
put(D, "[a step lifts]", "long-stair.step_lift")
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
put(D, "[taken up]", "item.grab")
put(D, "[a rustle]", "item.carry")
put(D, "[set down]", "item.land")
put(D, "[a book opens]", "book.open")
put(D, "[a book closes]", "book.close")
put(D, "[a page turns]", "book.page_turn")
put(D, "[a heavy page turns]", "book.page_turn_folio")
put(D, "[a scroll unrolls]", "read.scroll.open")
put(D, "[a scroll rolls up]", "read.scroll.close")
put(D, "[a roller creaks]", "read.scroll.creak")
put(D, "[a page, pinned]", "book.pin")
put(D, "[into the bag]", "bag.put")
put(D, "[a quill scratches]", "quill.write")
put(D, "[a drawer slides]", "furniture.drawer")
put(D, "[a rustle of cloth]", "use.choice")
put(D, "[work at the bench]", "craft.make")
put(D, "[something heavy scrapes]", "furniture.drag.start", hold=True)
put(D, "[the ladder rolls]", "ladder.roll")
put(D, "[a lamp catches]", "lamp.kindle")
put(D, "[a lamp goes out]", "lamp.snuff")
put(D, "[the flame catches again]", "lamp.relight")
for s in ["kindle", "beckon", "mend", "quell", "recall", "fasten", "ward", "gleam", "unveil", "sift", "gather",
          "hoist", "douse"]:
    put(D, f"[a spell: {s}]", f"spell.{s}")
put(D, "[a spell: levitate]", "spell.levitate.cast")
put(D, "[it floats]", "spell.levitate.loop", hold=True)
put(D, "[an oak door opens]", "portal.oak.open")
put(D, "[an oak door closes]", "portal.oak.close")
put(D, "[an iron door opens]", "portal.iron.open")
put(D, "[an iron door closes]", "portal.iron.close")
put(D, "[a curtain drawn back]", "portal.curtain.open")
put(D, "[a curtain falls closed]", "portal.curtain.close")
put(D, "[a trapdoor lifts]", "portal.trapdoor.open")
put(D, "[a trapdoor drops shut]", "portal.trapdoor.close")
put(D, "[through the doorway]", "portal.through")
put(D, "[a heavy book, set down]", "closed.lead.set_down")
put(D, "[into bed]", "bed.sleep")
put(D, "[the cat purrs]", "pet.purr")
put(D, "[the cat purrs]", "pet.purr.loop", hold=True)
put(D, "[the cat pounces]", "pet.pounce")
put(D, "[the cat lands]", "pet.land")
put(D, "[the cat brings you something]", "pet.fetch")
put(D, "[the cat stirs]", "pet.wake")
put(D, "[the globe spins]", "map-gallery.globe_spin")
put(D, "[a chart, hung]", "map-gallery.chart_hang")
put(D, "[a wick, dipped]", "chandlery.dip")
put(D, "[ink poured]", "scriptorium.ink")
put(D, "[a knot comes loose]", "chronicle-stacks.untie")
put(D, "[a bell, lifted]", "automaton-workshop.bell_lift")
put(D, "[the gramophone, wound]", "music-room.gramophone_wind")
put(D, "[the needle drops]", "music-room.needle_drop")
put(D, "[the pump works]", "cellar-archive.pump")
put(D, "[a lid, prised up]", "cellar-archive.prise")
put(D, "[a chest, set down]", "cellar-archive.chest_set")
put(D, "[the tray comes level]", "tablet-vault.tray_level")
put(D, "[a counterweight drops]", "returns.counterweight")
put(D, "[tea poured]", "returns.tea_pour")
put(D, "[a lens turns]", "flett-shelves.lens_turn")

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
