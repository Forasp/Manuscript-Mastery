"""Pass 9 specs (the director's approval 2026-11-28, "350 + seasonal tones" and new shelving takes). Writes p9_spec.json.

B: the takes the sound-coverage audit's stand-ins deserve (docs/audio-coverage.md section 4), about 350.
S: fresh shelving slides (shelve.right_slot), about 15.
T: seasonal room tones for rooms 14-18: winter, spring and summer, ruined and restored (30 beds, about 3,000);
   each room's pass 6 season-neutral pair stays as its autumn.
"""
import io
import json
import os

Q = "close-mic, quiet room"
SPELL = ", with a faint glassy shimmer, soft and airy, no voice, no music"


def sfx(name, sec, prompt, takes=2, infl=0.5, loop=False, batch="B"):
    return {"label": name, "model_id": "eleven_text_to_sound_v3", "takes": takes, "batch": batch,
            "model_parameters": {"duration_seconds": sec, "prompt_influence": infl, "loop": loop}, "prompt": prompt}


B = [
    sfx("sfx_craft_make", 2.5, "A small wooden bench press screwed down on a finished piece of bookbinding: a wooden screw "
        "turned twice, a soft firm press thump, a brush of paper and thread, then a faint warm glassy shimmer as it is made, "
        + Q),
    sfx("sfx_spell_douse", 1.5, "Magic spell quenching heat: a soft descending hush like cool water poured over embers, a "
        "gentle hiss that settles into stillness" + SPELL),
    sfx("sfx_spell_fasten", 1.5, "Magic spell binding something in place: a quick soft cinching of thread drawn tight and a "
        "small firm settle, like a knot pulled snug" + SPELL),
    sfx("sfx_spell_ward", 1.5, "Magic protective spell: a low soft bloom of warm air rising into a still, steady glassy ring "
        "that holds, like a bell's hum held under a hand" + SPELL),
    sfx("sfx_spell_recall", 1.5, "Magic spell calling a book back to where it belongs: a soft reversed whoosh drawing away "
        "into the distance, ending in a faint far click" + SPELL),
    sfx("sfx_spell_gleam", 1.5, "Magic spell making a small light glint: a bright tiny sparkle that rises and twinkles once, "
        "delicate and clear" + SPELL),
    sfx("sfx_spell_unveil", 1.5, "Magic spell revealing something hidden: a soft drawing-back like a thin veil of silk pulled "
        "aside, opening into a clear quiet shimmer" + SPELL),
    sfx("sfx_spell_sift", 1.5, "Magic spell searching through pages: a soft quick riffle of many paper leaves fanned through "
        "the air, sorting, settling" + SPELL),
    sfx("sfx_spell_gather", 1.5, "Magic spell drawing several books together: a soft swirling inward rush of air converging "
        "into one gentle settle" + SPELL),
    sfx("sfx_spell_hoist", 1.5, "Magic spell lifting something very heavy: a deep low rising swell of effort that lifts and "
        "holds, slow and strong" + SPELL),
    sfx("sfx_spell_levitate_cast", 1.5, "Magic levitation spell cast: a soft low glassy hum swelling gently upward, lifting, "
        "with a light airy shimmer at the top" + SPELL),
    sfx("sfx_curse_flee_loop", 4, "An old cursed leather book twitching and skittering restlessly in the hand, trying to get "
        "away: small rapid scrabbling of leather and fluttering paper edges, continuous, close, no voice", loop=True),
    sfx("sfx_curse_attract_loop", 4, "A low steady magnetic pull from an old cursed book held in the hand: a soft deep warble "
        "drawing inward, faint leather straining forward, continuous, close, no voice", loop=True),
    sfx("sfx_curse_repel_loop", 4, "A soft steady pushing pressure from an old cursed book held in the hand: a low airy throb "
        "pulsing outward against resistance, faint leather creaking, continuous, close, no voice", loop=True),
    sfx("sfx_curse_heavy_loop", 4, "A heavy old leather-bound book held in the hand groaning under its own sudden weight: "
        "deep slow creaks of strained binding and a low dull strain, continuous, close, no voice", loop=True),
    sfx("sfx_curse_whisper", 4, "A soft breathy hush rising from an old book's pages: an airy whispering texture like breath "
        "drawn through paper, no words, no voice, no speech, close, quiet room"),
    sfx("sfx_ui_menu_open", 1, "A small brass medallion case opening: a soft precise brass click and a tiny bright ring of "
        "metal, close, clean"),
    sfx("sfx_ui_menu_close", 1, "A small brass medallion case snapping shut: a soft firm brass click, close, clean"),
    sfx("sfx_ui_pause", 1, "A soft muted brass clock tick held still, then a gentle hush, like time stopping, close, clean"),
    sfx("sfx_renown_gain", 3, "A warm low bronze bell bloom with a soft swelling shimmer, gentle and proud, a single "
        "resonance slowly fading, no melody, no music"),
    sfx("sfx_teja_refine", 2, "A small bronze singing bowl rubbed into a pure tone that tightens and brightens as it is "
        "refined, a soft metallic shimmer, then fading, no music"),
    sfx("sfx_spell_upgrade", 2, "A spell growing stronger: a soft rising glassy shimmer that settles into one warm bright "
        "chime" + SPELL),
    sfx("sfx_door_locked", 1.2, "An old iron door handle tried and refusing: a heavy latch rattling and clunking against a "
        "locked bolt, the handle springing back, close, in a quiet stone room"),
    sfx("sfx_cloth_quilt", 1.2, "A heavy wool patchwork quilt lifted and smoothed flat over a bed: a soft thick rustle of "
        "cloth, " + Q),
    sfx("sfx_cloth_curtain", 1.2, "Heavy velvet curtains drawn along a brass rail: brass rings sliding and the soft swish of "
        "thick velvet, " + Q),
]

S = [
    sfx("sfx_shelve_slide", 1.5, "A leather-bound book slid along a wooden library shelf into its gap: a smooth soft slide "
        "of leather over wood, then settling gently against its neighbours with a soft muted touch, close, quiet library",
        takes=3, batch="S"),
]

# ---- T: the seasons for rooms 14-18 (pass 6's prompts, a season's detail before the room's close)
ROOMS = {
    "counting_house": {
        "ruined": "Room tone of a vast two-storey counting house of slanted wooden clerks' desks round a great brass beam "
                  "scale, left in disorder, heard from the middle: wide, airy and spacious with a long soft wooden reverb, "
                  "a draught riffling splayed ledger pages far off, the tipped scale beam creaking slowly as it sways",
        "restored": "Room tone of a vast two-storey counting house of slanted wooden clerks' desks round a great brass "
                    "beam scale, kept and tended, heard from the middle: wide, airy and spacious with a long soft wooden "
                    "reverb, calm and still, the great scale hanging level and silent, a clock ticking softly far off",
        "fire": "a small iron stove ticking and crackling warmly far off",
    },
    "hearth_hall": {
        "ruined": "Room tone of a vast stone great hall round one huge cold hearth, a long bare table down the middle, "
                  "left in disorder, heard from the middle: wide, airy and spacious with a long soft stone reverb, ash "
                  "stirring in the empty hearth, a chair creaking somewhere distant",
        "restored": "Room tone of a vast stone great hall round one huge hearth, a long festival table down the middle, "
                    "kept and tended, heard from the middle: wide, airy and spacious with a long soft stone reverb",
        "fire": "a big log fire roaring warmly in the hearth across the hall",
        "summer": "the hearth banked low, embers glowing and ticking softly",
    },
    "lens_room": {
        "ruined": "Room tone of a large high lens-grinder's workshop with a long wooden grinding bench under a tall north "
                  "window, left in disorder, heard from the middle: spacious and airy with a soft wooden reverb, a cracked "
                  "glass lens tinkling once far off as the bench settles",
        "restored": "Room tone of a large high lens-grinder's workshop with a long wooden grinding bench under a tall "
                    "north window, kept and tended, heard from the middle: spacious and airy with a soft wooden reverb, "
                    "calm and very still, the soft slow circular hiss of a polishing lap far off",
        "fire": "a small brazier crackling quietly by the bench",
    },
    "automaton_workshop": {
        "ruined": "Room tone of a vast two-storey clockmaker's workshop with a gear gallery overhead and a wall of stopped "
                  "clocks, left in disorder, heard from the middle: wide, airy and spacious with a soft wooden reverb, "
                  "almost silent, a loose spring buzzing faintly far off as the floor settles",
        "restored": "Room tone of a vast two-storey clockmaker's workshop with a gear gallery overhead and a wall of "
                    "twelve clocks, kept and tended, heard from the middle: wide, airy and spacious with a soft wooden "
                    "reverb, the twelve clocks ticking softly together across the room, each at its own pace",
        "fire": "a small iron stove ticking and crackling warmly far off",
    },
    "chapel_of_rites": {
        "ruined": "Room tone of a vast high stone nave lined with tall bookshelves and side alcoves, left in disorder, "
                  "heard from the middle: wide, airy and spacious with a long stone reverb, a snapped candle rolling on "
                  "stone far off",
        "restored": "Room tone of a vast high stone nave lined with tall bookshelves and side alcoves, kept and tended, "
                    "heard from the middle: wide, airy and spacious with a long stone reverb, deep calm quiet, many small "
                    "candle flames fluttering softly",
        "fire": None,
        "tail": ", no voices, no bells, no music",
    },
}
SEASON = {
    "winter": {"ruined": "winter outside: bitter wind gusting at the high windows, frost ticking on cold glass, a hard "
                         "cold stillness",
               "restored": "winter outside: a muffled wind far off beyond thick walls, frost on the windows"},
    "spring": {"ruined": "spring outside: soft rain pattering on the high windows, thaw water dripping somewhere far off",
               "restored": "spring outside: a gentle rain on the tall windows, a slow drip far off, fresh calm air"},
    "summer": {"ruined": "summer: warm drowsy stillness, a fly buzzing at a window far off, old timbers ticking in the "
                         "heat",
               "restored": "summer: warm drowsy stillness, the windows open to soft warm air, a fly far off, no fire"},
}
T = []
for room, r in ROOMS.items():
    for season, sd in SEASON.items():
        for state in ("ruined", "restored"):
            detail = sd[state]
            if state == "restored" and season == "winter" and r["fire"]:
                detail += ", " + r["fire"]
            if state == "restored" and season == "summer" and r.get("tail"):     # the nave keeps its candles
                detail = detail.replace(", no fire", "")
            if state == "restored" and season == "summer" and r.get("summer"):
                detail = detail.replace(", no fire", "") + ", " + r["summer"]
            prompt = r[state] + ", " + detail + r.get("tail", "") + "."
            T.append(sfx(f"amb_{room}_{state}_{season}", 30, prompt, takes=1, infl=0.4, loop=True, batch="T"))

ALL = B + S + T
if __name__ == "__main__":
    est = sum(s["takes"] * s["model_parameters"]["duration_seconds"] * 3.3 for s in ALL)
    print(len(ALL), "nodes,", sum(s["takes"] for s in ALL), "takes, about", round(est), "credits at 3.3/s")
    for k in ("B", "S", "T"):
        print(" ", k, round(sum(s["takes"] * s["model_parameters"]["duration_seconds"] * 3.3 for s in ALL if s["batch"] == k)))
    # p9_spec.json also carries each node's id on the pass 9 flow (G8ZuL2LwBZVsAGah82Le): keep them
    path = os.path.join(os.path.dirname(__file__), "p9_spec.json")
    ids = {s["label"]: s.get("node_id") for s in json.load(io.open(path, encoding="utf-8"))} if os.path.exists(path) else {}
    for s in ALL:
        if ids.get(s["label"]):
            s["node_id"] = ids[s["label"]]
    with io.open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(ALL, f, ensure_ascii=False, indent=1)
