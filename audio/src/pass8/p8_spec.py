"""Pass 8 specs: Part A (the director's cheaper version) and Part C (stems, 8 rooms). Writes p8_spec.json."""
import io, json

END_SFX = ""
NOV = " Instrumental only: no vocals, no voice, no choir, no humming, no spoken word."


def sfx(name, sec, prompt, takes=2, infl=0.5, loop=False, batch="A1"):
    return {"label": name, "model_id": "eleven_text_to_sound_v3", "takes": takes, "batch": batch,
            "model_parameters": {"duration_seconds": sec, "prompt_influence": infl, "loop": loop}, "prompt": prompt}


def bed(name, prompt, batch):
    return sfx(name, 30, prompt, takes=1, infl=0.4, loop=True, batch=batch)


Q = "close-mic, quiet room"
A = [
    # ---- the Music Room
    sfx("sfx_bell_drowned", 8, "One single stroke of a large old bronze bell hanging in an oak frame, green with age, struck once "
        "by its clapper: a deep clear strike note, then a long warm humming ring-out that slowly fades, heard from across a "
        "high wooden room. One stroke only, no other bells, no music.", takes=3),
    sfx("sfx_bell_frame_hum", 10, "The deep low resonant hum left hanging in an oak frame of four bronze bells just after they "
        "were rung: a steady humming drone of bronze slowly fading away, faint slow beating between the bells, no new "
        "strikes, no music."),
    sfx("amb_music_room_hum", 30, "A very soft, sustained, warm resonant hum of a quiet room, as if old instrument strings and "
        "bronze bells were faintly sounding one gentle chord on their own, steady and continuous, no melody, no rhythm, no "
        "notes played, no voices.", takes=1, infl=0.4, loop=True),
    sfx("sfx_needle_crackle", 10, "The soft continuous surface crackle and hiss of an old shellac 78 rpm record spinning on a "
        "wind-up gramophone, no music, steady and even.", takes=1, loop=True),
    sfx("sfx_gramophone_wind", 4, "Winding the crank handle of an old wooden wind-up cabinet gramophone: a steady ratcheting "
        "spring-winding sound for several turns, then a small click, " + Q),
    sfx("sfx_needle_drop", 3, "The steel needle of an old wind-up gramophone lowered onto a spinning shellac record: a soft "
        "thump, then crackling hiss beginning, " + Q),
    # ---- the Automaton Workshop, the Little Theatre, the Keepers' Study, the Returns
    sfx("sfx_clocks_strike", 8, "Five old wall clocks striking together at once in a clockmaker's workshop, each with its own "
        "chime: a deep coiled-wire gong, a bright small bell, a soft wooden-cased chime, a tinny carriage-clock ting and a "
        "low bronze gong, all ringing out together, then fading into silence. No music."),
    sfx("sfx_glass_bell_lift", 2, "A glass bell cloche lifted off a wooden base: a faint glassy ring and a soft scrape of glass "
        "on wood, " + Q),
    sfx("sfx_stage_clock_tick", 10, "A small old mantel clock ticking steadily and clearly, an even tick-tock at one tick a "
        "second, close, in a quiet empty theatre. Steady, no chime.", loop=True),
    sfx("sfx_backcloth_fly_in", 5, "A large painted canvas backcloth flying in from the flies of a small old theatre: hemp "
        "ropes running through wooden pulleys, the cloth unfurling and falling straight, a soft whump as its bottom batten "
        "settles, then still."),
    sfx("sfx_key_into_dish", 2, "A small iron key dropping into a glazed ceramic dish: one bright clink and a short rattle as "
        "it settles, " + Q),
    sfx("sfx_kettle_boil", 15, "A black iron kettle on an old kitchen range coming to the boil by itself: a low rumble rising, "
        "water beginning to bubble, the lid starting to rattle and a soft rising hiss of steam, in a small quiet cottage "
        "kitchen. No whistle."),
    sfx("sfx_tea_pour", 4, "Tea poured from a brown teapot into a china cup standing on a tin tray: a gentle steady pour and a "
        "faint clink of the cup, in a bare, quiet room."),
    sfx("sfx_step_iron", 10, "Slow footsteps climbing an old cast-iron spiral staircase: each step a soft ringing clank of an "
        "iron tread under a leather shoe, evenly spaced, about one step a second, in a tall quiet wooden room."),
    # ---- props for game core's rooms 23-31
    sfx("sfx_hand_pump", 6, "An old iron hand pump being worked in a vaulted stone cellar: a lever handle pumped up and down, "
        "iron creaking, a sucking gurgle and water gushing out in rhythmic spurts."),
    sfx("sfx_aisle_drain", 10, "Standing water draining slowly away down an iron sump grate in a stone cellar floor: a "
        "continuous gurgling, trickling swirl, echoing under a vault.", takes=1, loop=True),
    sfx("sfx_crowbar_prise", 3, "Prising open a nailed wooden tea chest with an iron crowbar: nails squealing out of the wood, "
        "the lid splintering free and clattering, close, in a cellar."),
    sfx("sfx_chest_set_down", 2, "A heavy empty wooden tea chest set down on top of another: a hollow wooden thump and a creak, "
        "close, in a cellar."),
    sfx("sfx_tray_level", 3, "A heavy wooden tray of clay tablets on a trestle settling level: a slow wooden creak, a soft "
        "knock as it comes to rest, faint grit of clay shifting, close, in a stone vault."),
    sfx("sfx_returns_counterweight", 6, "A heavy door's counterweight mechanism releasing: a latch clicks, a large wooden drum "
        "turns as a rope runs out, a heavy iron counterweight drops and swings the door slowly open with a deep wooden "
        "groan, then a soft thud."),
    sfx("sfx_lamp_lens_turn", 8, "A great lighthouse lamp lens beginning to turn on its clockwork: a heavy brass clockwork "
        "engaging, the smooth low rumble of a massive glass lens rotating on its bearing, a steady soft whirr, then the "
        "lamp catching with a faint warm whoosh."),
]
W = "heard from the middle of the room: wide and spacious with a long soft reverb."
A += [
    bed("amb_music_room_ruined", "Room tone of a large, high wood-panelled music room with a ribbed ceiling, " + W + " A cold "
        "draught at the high windows, glass-fronted instrument cases left open and knocking faintly, loose sheets of music "
        "stirring over the floorboards, a faint metallic shiver from old bells hanging still at the far end. No music, no "
        "notes played.", "A2"),
    bed("amb_music_room_restored", "Room tone of a large, high wood-panelled music room with a ribbed ceiling at rest, " + W +
        " Still warm air, a faint sympathetic ring from instrument strings, a slow clock far off, the old boards settling. "
        "Calm. No music, no notes played.", "A2"),
    bed("amb_cellar_archive_ruined", "Room tone of a vast, low, vaulted brick undercroft, heard from the middle: black "
        "standing water lapping faintly in a flooded aisle, slow echoing drips, damp straw and old tea chests creaking, a far "
        "draught down a stone stair. A long hard stone reverb, dark and hollow.", "A2"),
    bed("amb_cellar_archive_restored", "Room tone of a vast, low, vaulted brick undercroft, drained and at rest, heard from "
        "the middle: a few slow drips far off, cool still air, lamps on chains creaking faintly, a long soft stone reverb. "
        "Calm.", "A2"),
    bed("amb_tablet_vault_ruined", "Room tone of a low, cool, dry stone vault of shallow wooden trays on trestles: a tray "
        "hanging crooked creaking under its load now and then, a clay tablet shifting, grit trickling, still air, a close "
        "stone reverb.", "A2"),
    bed("amb_tablet_vault_restored", "Room tone of a low, cool, dry stone vault of shallow wooden trays on trestles, at rest: "
        "deep cool stillness, the trestles silent, a faint breath of dry air, a close stone reverb. Almost silent.", "A2"),
    bed("amb_returns_ruined", "Room tone of a long, bare, empty room of pale boards and plaster with almost nothing in it: a "
        "very faint papery hush in the air, undisturbed dust, one far-off creak of an old house. Nearly silent, hollow and "
        "spacious.", "A2"),
    bed("amb_returns_restored", "Room tone of a long, bare, empty room of pale boards and plaster, held still, like a page "
        "waiting for a hand: the faintest high papery air, nothing moving. Nearly silent and calm.", "A2"),
    bed("amb_own_timeline_wing_ruined", "Room tone of a long, high marble library gallery under clerestory windows, " + W +
        " Ordinary rain on the high windows, the faint far hiss of a wet street outside, empty shelves ticking, an echoing "
        "hall.", "A2"),
    bed("amb_own_timeline_wing_restored", "Room tone of a long, high marble library gallery under clerestory windows, at rest, "
        + W + " Soft steady rain on the clerestory, warm still air inside, a lamp hissing, a distant clock.", "A2"),
]
TUNE = {"label": "mus_quiet_tune", "model_id": "eleven_music_v2_5", "takes": 1, "batch": "A3",
        "model_parameters": {"duration_seconds": 90, "instrumental": True, "lyrics_type": "instrumental"},
        "prompt": "A slow Scottish island fiddle air, solo fiddle only, in C minor, using only C, D, E-flat, F, G, A-flat and "
                  "B-flat: one complete slow air played once through, tender and unhurried, with ornaments and breaths "
                  "between phrases, a gentle start and a long held final note. Recorded in 1928 in a small hotel room, a "
                  "little distant and warm. No accompaniment, no percussion, no piano, no guitar, no drone." + NOV}

# ---- Part C: stems, one template per layer, in each room's wing key
KEYS = {
    "C minor": ("C, D, E-flat, F, G, A-flat and B-flat", "a soft C with an open fifth on G",
                "C minor, A-flat major, E-flat major and B-flat major"),
    "D minor": ("D, E, F, G, A, B-flat and C", "a soft D with an open fifth on A",
                "D minor, B-flat major, F major and C major"),
    "G minor": ("G, A, B-flat, C, D, E-flat and F", "a soft G with an open fifth on D",
                "G minor, E-flat major, B-flat major and F major"),
    "A minor": ("A, B, C, D, E, F and G", "a soft A with an open fifth on E", "A minor, F major, C major and G major"),
}


def l0(key, inst, image, mood):
    n, drone, _ = KEYS[key]
    return ("Sparse ambient drone in %s, using only %s, no tempo, no percussion: %s holding %s, %s. No melody, no piano. "
            "%s, steady unchanging energy with no intro and no ending, so it can loop." % (key, n, inst, drone, image, mood)) + NOV


def l1(key, inst, image, mood, extra="no piano"):
    n, _, _ = KEYS[key]
    return ("%s in %s, using only %s: slow single notes and quiet two-note figures with long pauses, %s, free time with no "
            "pulse and no percussion, intimate and close. No bass drone, no strings, %s. %s, steady energy with no intro "
            "and no ending, so it can loop." % (inst, key, n, image, extra, mood)) + NOV


def l2(key, inst, image, mood):
    n, _, ch = KEYS[key]
    return ("%s in %s, using only %s: slow sustained chords %s, changing every eight seconds or so, free time with no pulse "
            "and no percussion, %s. No melody, no piano. %s, steady energy with no intro and no ending, so it can loop."
            % (inst, key, n, ch, image, mood)) + NOV


def l3(key, inst, counter, image, mood):
    n, _, _ = KEYS[key]
    return ("A slow, tender solo %s melody in %s, using only %s, with %s, free time with no pulse and no percussion, long "
            "held notes and breaths between phrases, %s. No bass, no chords, no piano. %s, steady energy with no intro and "
            "no ending, so it can loop." % (inst, key, n, counter, image, mood)) + NOV


ROOMS = [  # room, key, batch, [(suffix, prompt)]
    ("music_room", "C minor", "C1", [
        ("l0_serpent", l0("C minor", "a soft low serpent and bowed cellos", "warm and woody like a high panelled music room "
                          "with old bells hanging still", "Quiet and patient")),
        ("l1_armonica", l1("C minor", "Sparse solo glass armonica", "like wet glass bowls sounding one at a time in a "
                           "quiet instrument store", "Delicate and luminous")),
        ("l2_viols", l2("C minor", "A soft consort of viols", "like old instruments answering each other across a "
                        "recital floor", "Warm and patient")),
        ("l3_viola_damore", l3("C minor", "viola d'amore, its sympathetic strings ringing", "a faint harp counter-line",
                               "like strings that sound when no one plays them", "Tender and a little wistful")),
    ]),
    ("little_theatre", "C minor", "C1", [
        ("l0_ground", l0("C minor", "a bowed double bass and a soft bass clarinet", "hushed like a small darkened "
                         "theatre of red plush before the curtain", "Quiet and expectant")),
        ("l1_pizzicato", l1("C minor", "Sparse solo violin played pizzicato", "like footlights being lit one by one",
                            "Gentle and a little playful")),
        ("l2_pit", l2("C minor", "A small theatre pit band of muted strings, clarinet and a soft horn", "like the "
                      "overture to a quiet play in a horseshoe auditorium", "Warm and fond")),
        ("l3_pipes", l3("C minor", "uilleann pipes, played softly without drones", "a faint harp counter-line",
                        "like a lament at a stage wake by lamplight", "Tender and a little sad")),
    ]),
    ("catalogue_hall", "D minor", "C1", [
        ("l0_ground", l0("D minor", "low strings and a soft contrabass clarinet", "wide and still like the largest hall "
                         "in a house of books, three floors of galleries round a well", "Calm and vast")),
        ("l1_kantele", l1("D minor", "Sparse solo plucked kantele", "like index cards flicked one by one in a long brass "
                          "drawer", "Precise and gentle")),
        ("l2_orchestra", l2("D minor", "A large, very soft string orchestra with low horns", "broad and spacious like "
                            "galleries of card catalogues rising round a lectern", "Grand but hushed")),
        ("l3_alto_flute", l3("D minor", "alto flute", "a faint celesta counter-line", "like a name half remembered and "
                             "looked up again", "Tender and searching")),
    ]),
    ("keepers_quarters", "G minor", "C1", [
        ("l0_ground", l0("G minor", "a soft low concertina and a bowed cello", "close and warm like a lighthouse keeper's "
                         "rooms with the kettle on the range", "Quiet and homely")),
        ("l1_clarsach", l1("G minor", "Sparse solo wire-strung clarsach harp", "like a lamp trimmed on a sill at dusk",
                           "Gentle and plain")),
        ("l2_quartet", l2("G minor", "A soft string quartet", "like a small study with a window seat over the sea",
                          "Warm and kind")),
        ("l3_fiddle", l3("G minor", "fiddle, in the Scottish island style", "a faint concertina counter-line",
                         "like the tune you play when the house is too quiet", "Tender and plain")),
    ]),
    ("flett_shelves", "G minor", "C2", [
        ("l0_ground", l0("G minor", "low cellos and a soft bowed glass tone", "slow and turning like a great lighthouse "
                         "lens under a glass dome", "Calm and patient")),
        ("l1_guitar", l1("G minor", "Sparse solo steel-string guitar harmonics", "like a beam of light passing across "
                         "shelves one by one", "Clear and gentle")),
        ("l2_winds", l2("G minor", "Soft low woodwinds and strings", "like shelves spiralling up a round tower by the sea",
                        "Warm and steady")),
        ("l3_horn", l3("G minor", "French horn, distant", "a faint harp counter-line", "like a light seen far out at sea",
                       "Tender and steadfast")),
    ]),
    ("cellar_archive", "A minor", "C2", [
        ("l0_ground", l0("A minor", "low bowed double basses and a soft bowed tam-tam shimmer", "deep and damp like a "
                         "vaulted brick undercroft lit by lamps on chains", "Dark but calm")),
        ("l1_marimba", l1("A minor", "Sparse solo low marimba with soft mallets", "like slow drops falling into still "
                          "water under a vault", "Hushed and patient")),
        ("l2_low_winds", l2("A minor", "Soft low brass and bassoons", "like stacked tea chests rising to a high window",
                            "Heavy but warm")),
        ("l3_cello", l3("A minor", "cello", "a faint bowed glass counter-line", "like an old inventory read by lamplight",
                        "Tender and grave")),
    ]),
    ("tablet_vault", "A minor", "C2", [
        ("l0_ground", l0("A minor", "a bowed double bass and a soft low ancient lyre", "cool and dry like a low stone "
                         "vault of clay tablets on wooden trays", "Still and ancient")),
        ("l1_lyre", l1("A minor", "Sparse solo plucked ancient lyre", "like knots counted one by one on a coloured cord",
                       "Old and gentle")),
        ("l2_strings", l2("A minor", "Soft low strings", "like trays coming level on their trestles one by one",
                          "Calm and patient")),
        ("l3_ney", l3("A minor", "ney (an end-blown reed flute)", "a faint sustained viola", "like the first keeper's "
                      "count, read again after a long time", "Tender and old")),
    ]),
    ("own_timeline_wing", "D minor", "C2", [
        ("l0_ground", l0("D minor", "a soft string orchestra", "open and light like a new gallery of shelves still being "
                         "set out", "Calm and hopeful")),
        ("l1_felt_piano", l1("D minor", "Sparse solo felt piano, very soft", "like rain on a high window in your own "
                             "time", "Intimate and warm", extra="no other instruments")),
        ("l2_strings", l2("D minor", "A soft modern string orchestra", "like a long marble gallery in ordinary daylight",
                          "Warm and open")),
        ("l3_cello", l3("D minor", "cello", "a faint felt piano counter-line", "like coming home to somewhere you have "
                        "never been", "Tender and hopeful")),
    ]),
]
C = []
for room, key, batch, layers in ROOMS:
    for suffix, prompt in layers:
        C.append({"label": "mus_%s_%s" % (room, suffix), "model_id": "eleven_music_v2_5", "takes": 1, "batch": batch,
                  "key": key, "model_parameters": {"duration_seconds": 64, "instrumental": True,
                                                   "lyrics_type": "instrumental"}, "prompt": prompt})
COST = {"sfx": lambda n: round(3.3 * n["model_parameters"]["duration_seconds"] * n["takes"]),
        "bed": lambda n: 100 * n["takes"], "music": lambda n: 15 * n["model_parameters"]["duration_seconds"] * n["takes"]}
for n in A + [TUNE] + C:
    kind = "music" if n["model_id"].startswith("eleven_music") else ("bed" if n["label"].startswith("amb_") and n["model_parameters"]["duration_seconds"] == 30 else "sfx")
    n["credits"] = COST[kind](n)
spec = {"A": A + [TUNE], "C": C}
# batches: at most 20 generations queued at once (429 past about 20), Part A before Part C
for part, tag, cap in (("A", "A", 20), ("C", "C", 16)):
    k, used = 1, 0
    for n in spec[part]:
        if used + n["takes"] > cap:
            k, used = k + 1, 0
        n["batch"] = "%s%d" % (tag, k)
        used += n["takes"]
io.open("p8_spec.json", "w", encoding="utf-8").write(json.dumps(spec, indent=1, ensure_ascii=False))
by = {}
for part in ("A", "C"):
    for n in spec[part]:
        b = by.setdefault(n["batch"], [0, 0, 0])
        b[0] += 1; b[1] += n["takes"]; b[2] += n["credits"]
for b, (nodes, gens, cr) in sorted(by.items()):
    print(b, nodes, "nodes", gens, "generations", cr, "credits")
print("A", sum(n["credits"] for n in spec["A"]), "C", sum(n["credits"] for n in spec["C"]))
