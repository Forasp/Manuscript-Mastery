// Manuscript Mastery — component STATE structs (the engine's reflection convention:
// [field_count x i32 authored fields] then the runtime half). See docs/game-core.md.
//
// Members marked SERIALIZED are what a save keeps (engine/scene/serialize.h); src/serial.json
// generates the tables from this file at build time. Everything unmarked comes back from the
// scene when a save loads. RULES FOR EDITING:
//   * the authored prefix must match the type's FieldDef table, in order;
//   * APPEND new members; a renamed SERIALIZED member gets SERIALIZED_WAS(old);
//   * these types are sim_hashed: every byte is hashed, so i32 only (no padding to go stale).
#pragma once

#include "../bliss/engine/core/bliss.h"
#include "../bliss/engine/scene/serialize.h"
#include "mm_units.h"

namespace mm {

using bliss::i32;

inline constexpr int MM_CURSE_SLOTS = 8;
// Per body (co-op: nothing shared, GDD §4.9) — knowledge, the bag, spells.
inline constexpr int MM_KNOWN_CAP = 4096;     // facts read (hashes): the house has 2,100+ facts (the scale-up, 2026-11-28)
inline constexpr int MM_JOURNAL_CAP = 4096;   // the Commonplace Book (hashes)
inline constexpr int MM_STACK_CAP = 8;       // books carried under the held one (design ruling, playtest 2026-11-27d #6; the cap in play: economy.json hand_stack)
inline constexpr int MM_BAG_CAP = 20;        // the bag's columns: 12 slots by the end of the game (GDD, ruled 8fc66ed), and Hoist's floating extra on top
inline constexpr int MM_VOICE_CAP = 320;     // narration lines heard this run (hashes): 258 lines, 11 of them second versions
inline constexpr int MM_PAIR_CAP = 64;       // pairs of words tried and not answered: 8 verbs by 7 matters, and room
inline constexpr int MM_PART_CAP = 32;       // spell parts and abilities learned (hashes)
inline constexpr int MM_SPELL_CAP = 32;      // spells discovered (hashes)
inline constexpr int MM_UPGRADE_CAP = 64;    // upgrades bought (hashes)

// ---- MMPlayer: a body the player moves — the host librarian or a simulacrum -------------
struct PlayerState {
    // ---- AUTHORED (PLAYER_FIELDS) ----
    i32 walk_speed = UM(2500);   // milli units / s (2.5 m/s, the playtest 2026-11-27; sprint is 1.8 x: 4.5 m/s)
    i32 crouch_speed = UM(700);
    i32 eye_height = UM(1600);   // milli units above the body's origin (its feet)
    i32 crouch_eye = UM(1000);
    i32 reach = UM(2600);        // how far the hands reach (pick, place)
    i32 hold_dist = UM(800);     // how far in front of the eye a carried thing floats
    i32 radius = UM(300);        // the body's collision radius
    i32 peer = 0;                // which lockstep peer drives this body (0 = the host)
    i32 is_host = 1000;          // 1000 the librarian, 0 a simulacrum
    // ---- RUNTIME ----
    SERIALIZED i32 yaw = 0;      // bam32 as i32 (full turn = 2^32), +Z at 0
    SERIALIZED i32 pitch = 0;    // bam32, positive looks down
    SERIALIZED i32 crouched = 0;
    i32 move_f = 0, move_s = 0;  // this tick's intent, -1000..1000 (forward, right)
    SERIALIZED i32 eye_cur = 0;  // milli: the eye height now (eases toward its target; saved: a held thing floats at it)
    SERIALIZED_REF i32 held = -1;        // the item in hand
    SERIALIZED i32 hold_yaw = 0;         // bam32: the carried thing's turn relative to the body
    SERIALIZED i32 hold_extra = 0;       // milli: added to hold_dist (the wheel)
    SERIALIZED i32 held_ticks = 0;       // ticks the current item has been held
    SERIALIZED_REF i32 reading = -1;     // the item open in front of us
    SERIALIZED i32 curse_def[MM_CURSE_SLOTS] = {};     // per-body curses (logic/curses.h)
    SERIALIZED_REF i32 curse_src[MM_CURSE_SLOTS] = { -1, -1, -1, -1, -1, -1, -1, -1 };   // -1 none (logic/curses.h)
    SERIALIZED i32 curse_ticks[MM_CURSE_SLOTS] = {};
    i32 speed_milli = 1000;      // derived each tick from the curses
    SERIALIZED i32 inited = 0;   // first-start setup done (never redone over a loaded save)
    // ---- this body's own (co-op: nothing shared; a fair copy collates into the exemplar) ----
    SERIALIZED i32 known[MM_KNOWN_CAP] = {};          // facts read, pinned or not (Normal's hints)
    SERIALIZED i32 journal[MM_JOURNAL_CAP] = {};      // its Commonplace Book
    SERIALIZED i32 bag_slots = 0;                     // the bag of holding: slots unlocked (0 none)
    SERIALIZED_REF i32 bag_items[MM_BAG_CAP] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };   // what is in it (-1 empty)
    SERIALIZED i32 hoist = 0, hoist_slots = 0;        // Hoist: ticks left, and the extra carry it gives
    SERIALIZED i32 sift = 0;                          // Sift: ticks the out-of-place shimmer shows
    SERIALIZED i32 reading_notes = 0;                 // which margin notes of the open book show to THIS body (bit k)
    SERIALIZED i32 gentle = 0;                        // GENTLE POSSESSION (accessibility): a fit never takes the camera or the walk
    SERIALIZED i32 travels = 0;                       // portal journeys made (the frame turns the eyes and fades on a change)
    SERIALIZED i32 vy = 0;                            // falling speed, milli units / s (the advanced model's ground follow)
    // POSSESSION (GDD §4.10): a curse that drives the body (mm_bodies.cpp possession_tick)
    SERIALIZED i32 possess_t = 0;                     // ticks into the possession (0 = not possessed)
    SERIALIZED i32 fit = 0;                           // 1 while a fit has the body
    SERIALIZED i32 drive_f = 0, drive_s = 0;          // the forced walk (milli, like move_f/move_s)
    SERIALIZED i32 drive_turn = 0;                    // bam per tick
    SERIALIZED i32 drive_act = 0;                     // the POSSESS_* act this fit does
    SERIALIZED i32 possess_next = 0, possess_end = 0; // when (in possess_t) the next episode starts / this one ends
    SERIALIZED i32 parts[MM_PART_CAP] = {};           // spell parts and abilities learned
    SERIALIZED i32 spells[MM_SPELL_CAP] = {};         // spells discovered
    SERIALIZED i32 upgrades[MM_UPGRADE_CAP] = {};     // upgrades bought
    SERIALIZED i32 levitate = 0;                      // ticks of Levitate left
    SERIALIZED i32 menu = 0;                          // a menu or the journal is open on this body's screen (OP_SETTING 1): no episode starts
    SERIALIZED i32 sprinting = 0;                     // Shift held (the intent's bit 32): 1.8 x the walk
    SERIALIZED_REF i32 stack_items[MM_STACK_CAP] = { -1, -1, -1, -1, -1, -1, -1, -1 };   // books carried under the held one, the last on top
    // ---- APPENDED: THE TEACHING (writing/teaching.yaml; onboarding.md gap 1): how often each prompt has shown this
    //      body, two bits a prompt over mm_teach.h's TeachId (OP_TAUGHT): each shows its line or two, then never again ----
    SERIALIZED i32 taught[4] = {};
    // ---- APPENDED: THE BOOK MARKED (design ruling, 2026-11-28, the hints' form B: "highlighting a book with the needed relevant
    //      information"; H): the book this body asked after, shown outlined to it until hint_until (LibraryState.run_ticks) ----
    SERIALIZED_REF i32 hint_book = -1;
    SERIALIZED i32 hint_until = 0;
    // ---- APPENDED: A POSSESSED WALK THAT IS GETTING NOWHERE (physics' curse stress: 22 of 172 fits pressed a wall for up
    //      to 3.6 s): where the feet were last tick, and how long they have made no headway ----
    SERIALIZED i32 drive_px = 0, drive_pz = 0, drive_stuck = 0;
    // ---- APPENDED: WHICH COPY THIS IS, KEPT BY A SAVE (881052dc's triage: peer and is_host are authored, so a load
    //      took them back from the Simulacrum Template and a saved copy came back as a second host, holding its book):
    //      the slot a simulacrum was summoned into (1-3), 0 for the librarian; a load restores peer and is_host from it ----
    SERIALIZED i32 copy_slot = 0;
    // ---- APPENDED: MARK SHELF (design ruling, 2026-12-13; spells.json "mark"): the shelf this body has marked, as one of its slots
    //      (the shelf is that slot's row: its case and its height), -1 none. One at a time; the books whose home it is glow
    //      near this body (presentation, mm_player.cpp mark_glow_frame) ----
    SERIALIZED_REF i32 mark_slot = -1;
    // ---- APPENDED: THE LAST PLACE WALKED FREELY (the v0.1.2 playtest: a keeper shut in by a toppled chair, and saved there):
    //      its feet, milli units, noted as it walks (player_motion); "I'm stuck" (OP_UNSTICK) goes back to it ----
    SERIALIZED i32 free_x = 0, free_y = 0, free_z = 0, free_set = 0;
    // ---- APPENDED: HOW MUCH OF IT IS MARKED: a MarkWhat. MARK_OLD in a save from before this (then the upgrade alone decided;
    //      settled on load, marks_after_load) ----
    SERIALIZED i32 mark_what = 0;
    // ---- APPENDED: THE NARRATION (docs/narration.md; save version 5): the lines this body has heard this run (fact_hash of the
    //      line's id, 0 empty: kept by id, so lines may be added or reordered), and which versions the run plays of those
    //      that have two (0 not settled, 1 the first, 2 the second). OP_HEARD writes both ----
    SERIALIZED i32 voice_heard[MM_VOICE_CAP] = {};
    SERIALIZED i32 voice_version = 0;
    // ---- APPENDED: THE PAIRS THE HOUSE DID NOT ANSWER (the crafting menu remembers them), as hashes; a save from before has none
    //      (after the narration's fields, which live saves already carry) ----
    SERIALIZED i32 failed_pairs[MM_PAIR_CAP] = {};
};

// ---- MMItem: anything that can be picked up (a book, a key, a candlestick) --------------
enum ItemMode : i32 { IM_LOOSE = 0, IM_HELD = 1, IM_SLOTTED = 2, IM_FALLING = 3, IM_BAGGED = 4 };
enum ItemFlag : i32 { IF_READ = 1, IF_SHELVE_CLAIMED = 2, IF_IDENTIFIED = 4, IF_BOON_USED = 8, IF_WRONG_CLAIMED = 16,
                      IF_HOME_SET = 32, IF_ARRIVED = 64, IF_GLEAM = 128, IF_MENDED = 256, IF_UNVEILED = 512,
                      IF_PINNED = 1024, IF_SPENT = 2048 /* used up at a station: out of the world */,
                      IF_FOUND = 4096 /* picked up at least once: a secret (Novel's nose) is found */,
                      IF_OPENED_HELD = 8192 /* opened in a hand once: its open-curse has fired (curses act only while held) */,
                      IF_DISPELLED = 16384 /* its curse's own spell was cast on it (Quell on a Lodestone book): gone until the ending */,
                      IF_PAGE_OUT = 32768 /* a page torn out of it (data effect "tear"): torn until mended (Mend, a press) */,
                      IF_THROWN = 65536 /* moved by the old shuffle (mess_sound): looked at as its room next wakes */,
                      IF_SETTLING = 131072 /* ...looked at, and left where it was: until it lies still a fall of 35 cm sends it home */ };
struct ItemState {
    // ---- AUTHORED (ITEM_FIELDS) ----
    i32 item_id = 0;             // FIELD_STRING: the catalogue id (project/data)
    i32 radius = UM(150);        // milli units: how big it is to a pick and to a push
    i32 half_h = UM(120);        // milli units: half its height (it rests this far above a surface)
    // the identified cover's layer + 1, milli (0 none): a cover book is authored on its rubbed layer (cover_variants.json
    // unid_variant) and shows this once identified (art-bible §2); cleared once shown
    i32 cover = 0;
    // ---- RUNTIME ----
    SERIALIZED i32 mode = IM_LOOSE;
    SERIALIZED_REF i32 holder = -1;
    SERIALIZED_REF i32 slot = -1;
    SERIALIZED i32 home_x = 0, home_y = 0, home_z = 0;            // where it was last picked up (milli)
    SERIALIZED i32 home_qx = 0, home_qy = 0, home_qz = 0, home_qw = 1000;
    SERIALIZED i32 vel_x = 0, vel_y = 0, vel_z = 0;               // milli units / s (Simple physics)
    SERIALIZED i32 curse_active = 0;     // 1000 while its item-level curse holds
    SERIALIZED i32 flags = 0;            // ItemFlag
    SERIALIZED i32 still = 0;            // ticks its curse is quieted (Ward, Settle, Fasten, Douse)
    SERIALIZED i32 glow = 0;             // ticks it glows after Possession moved it ("cheap undo")
    i32 cat = -1;                // catalogue index (resolved at start; build data)
    i32 hold_lag = 1000;         // milli: how stiffly it follows the hand (Simple hold joint)
    SERIALIZED i32 inited = 0;
    i32 fx = -2;                 // its "<name> FX" ParticleEmitter child (-1 none, -2 not looked up)
};

// ---- MMSlot: a HomeSlot — the place an item belongs -------------------------------------
struct SlotState {
    // ---- AUTHORED (SLOT_FIELDS) ----
    i32 rule = 0;                // FIELD_STRING: "shelf:<room>/<bay>", "call:...", "id:...", "kind:...", "any"
    i32 run = 0;                 // FIELD_STRING: the ordered run this slot is part of ("" none)
    i32 order = 0;               // position in the run (0, 1, 2 ...)
    i32 room = 0;                // FIELD_STRING: the room id it counts toward ("" = the room it stands in)
    i32 radius = UM(200);        // milli units: how close the hands must point
    // THE SPACE IT HAS (FP-11, the playtest 2026-12-13: a folio was offered an octavo row): milli units, its row's clear
    // height above the board, its depth from the front edge, and (a cubby) its width; 0 = no limit (a named place). Written
    // by tools/author_slice.py from the case's rows; slot_fits (mm_hands.cpp) compares a book with them
    i32 clear_h = 0, clear_w = 0, clear_d = 0;
    // (APPENDED) 0/1000: A ROW WHOSE ORDER IS A PUZZLE (the Register Case's numbered compartments, Wen's five threads): no Mark
    // Shelf there. Its outline shows and it is read along, as any row's. Every other slot with a run is in a shelf row, whatever its rule (slot_in_row)
    i32 row_puzzle = 0;
    // ---- RUNTIME ----
    SERIALIZED_REF i32 occupant = -1;
    i32 status = 0;              // SlotStatus (logic/slot_rules.h)
    i32 rule_idx = -1;           // parsed rule (a table rebuilt at scene start)
    i32 room_idx = -1;           // catalogue room index
    i32 run_name = -1;           // NameTable index of `run`
    SERIALIZED i32 inited = 0;   // the authored occupant (an item placed on it) has been taken up
};

// ---- MMRoom: a room — its bounds, restoration and lock ------------------------------------
struct RoomState {
    // ---- AUTHORED (ROOM_FIELDS) ----
    i32 room_id = 0;             // FIELD_STRING: the catalogue room id
    i32 half_x = UM(4000), half_y = UM(2000), half_z = UM(4000);   // milli units: the room's extent
    i32 mess = 0;                // 0/1000: a seeded run scatters the loose items in this room (GDD §4.13)
    i32 root = -1;               // FIELD_ENTITY: the room's subtree (walls, props, lights, items), dormant while empty; -1: the room's own
                                 // object is its subtree (room_root)
    // THE ROOM IS ITS OWN GROUP (the director, 2026-12-20: "We should make them one object, it's easier for a human to navigate the scene
    // in editor"): MMRoom sits on the room's group, whose origin is the world's, so its box's middle is authored (centred 1000); a scene
    // from before, its "Room: <title>" marker standing at the middle, has none, and the object's place is the middle (room_centre)
    i32 centred = 0;             // 0/1000
    i32 centre_x = 0, centre_y = 0, centre_z = 0;    // milli units
    // ---- RUNTIME ----
    SERIALIZED i32 unlocked = 0;
    SERIALIZED i32 milestones = 0;       // bits: 25 / 50 / 75 / 100 %
    // the run seed this room's mess was laid for (PHYSICS RESIDENCY, docs/game-core.md: a room is laid the first tick it is
    // live in a seeded run, not the whole house at once -- a stored room has no physics to lay against)
    SERIALIZED i32 mess_run = 0;
    i32 restoration = 0;         // percent
    i32 slots_total = 0, slots_correct = 0;
    i32 dark = 0;                // a darken curse holds the room
    i32 room_idx = -1;
    i32 inited = 0;
    i32 occupied = 0;            // a body is in it this tick: it simulates and renders (GDD §4.1, ruled)
    i32 pad_ = 0;
};

// ---- MMLamp: a light the player can kindle (and a curse can snuff) ------------------------
struct LampState {
    // ---- AUTHORED (LAMP_FIELDS) ----
    i32 room = 0;                // FIELD_STRING: room id ("" = the room it stands in)
    i32 fuel = 0;                // FIELD_STRING: the consumable kindling costs ("" = free)
    i32 cost = 1;                // how many
    i32 lit_at_start = 0;        // 0/1000
    i32 intensity = 1000;        // milli: a Light on this object gets this when lit ...
    i32 dim = 150;               // ... and this when dark
    i32 radius = UM(250);        // milli units: pick radius
    // ---- RUNTIME ----
    SERIALIZED i32 lit = 0;
    i32 effective = 0;           // lit and not snuffed by a curse
    i32 room_idx = -1;
    SERIALIZED i32 inited = 0;
    i32 flame = -2;              // the "<name> Flame" mesh shown while lit (-2 = not looked up yet, -1 none)
    SERIALIZED i32 kindled = 0;  // lit once (design ruling 2026-11-27): only the first lighting costs; after it, snuff and re-light free
    i32 beam = -2;               // a "<name> Beam" SpotLight that sweeps round while lit (Flett's lamp-room lamp), -1 none
};

// ---- MMReveal: an object a puzzle shows or hides (save-safe visibility) -------------------
struct RevealState {
    // ---- AUTHORED (REVEAL_FIELDS) ----
    i32 shown_at_start = 1000;   // 0/1000
    // ---- RUNTIME ----
    SERIALIZED i32 shown = 0;
    SERIALIZED i32 inited = 0;
    i32 pad_ = 0;
};

// ---- MMUse: something a keeper uses (the cot, a thread drawer), a crafting STATION (the bindery
//      press: recipes take what lies on it), a WORD WHEEL (turns one face per use), or a CHOICE (the
//      bedroom's quilt, curtains, rug: each use shows the next of its "<name> Option: <what>" children)
enum UseKind : i32 { UK_USE = 0, UK_STATION = 1000, UK_WHEEL = 2000, UK_CHOICE = 3000,
                     UK_BELL = 4000 /* a bell: each ring (its `answer`) is recorded for its group (`use`): a peal */ };
struct UseState {
    // ---- AUTHORED (USE_FIELDS) ----
    i32 use = 0;                 // FIELD_STRING: a "uses" id; a station id; a wheel group
    i32 kind = UK_USE;
    i32 faces = 8000;            // wheel: faces (milli)
    i32 answer = 0;              // wheel: the face that answers (milli)
    i32 start = 0;               // wheel: the face it starts on (milli)
    i32 radius = UM(600);        // pick radius; a station's: what lies within it is its input
    i32 face0 = 0;               // wheel: the turn about its X axis that shows face 0, milli-degrees
                                 // (art: face k shows at face0 - k * 360 / faces)
    // ---- RUNTIME ----
    SERIALIZED i32 count = 0;    // times it has given
    SERIALIZED i32 face = 0;     // wheel
    SERIALIZED i32 base_qx = 0, base_qy = 0, base_qz = 0, base_qw = 1000;   // wheel: its authored turn (milli)
    SERIALIZED i32 inited = 0;
    i32 group = -1;              // wheel: the group's NameTable index
    i32 act = -1;                // use: the catalogue action
};

// ---- MMDoor: one end of a PORTAL door (GDD §4.1): going through puts you at the other end ---------
struct DoorState {
    // ---- AUTHORED (DOOR_FIELDS) ----
    i32 door = 0;                // FIELD_STRING: the door graph's id ("vestibule-reading")
    i32 end = 0;                 // 0 = end a, 1000 = end b
    i32 spawn = UM(1200);        // how far in front of this end a traveller arrives (milli units, along its -Z)
    i32 radius = UM(900);        // pick radius
    i32 face = 0;                // the yaw a traveller arriving here faces, milli-degrees (into the room)
    i32 audio_class = 0;         // FIELD_STRING (APPENDED): oak | hidden | iron | curtain | trapdoor ("" oak), its
                                 //   sounds (audio_cues.json portals.classes) and art's door kind
    i32 stratum = 0;             // APPENDED: the stratum of the wing it opens into, only for a SINGLE-STRATUM wing (the
                                 //   Closed Stacks: IV): its colour and its sting; 0 for every other door (design ruling, 2026-11-26)
    i32 impossible = 0;          // APPENDED 0/1000: a door the Margin's geometry cannot hold (the fold, not the through)
    // ---- RUNTIME ----
    i32 def = -1;                // catalogue door
    i32 partner = -2;            // the other end in this scene (-2 not looked up, -1 none)
    SERIALIZED i32 inited = 0;
    i32 pad_ = 0;
};

// ---- MMLibrary: the one manager — ledger, puzzles, flags ------------------------------------
inline constexpr int MM_LEDGER_KEYS = 21;
inline constexpr int MM_SOLVED_CAP = 256;
inline constexpr int MM_FLAG_CAP = 384;            // rooms 1-27 set ~120; the Act IV/V rooms and NG+ more
inline constexpr int MM_SPLIT_CAP = 96;
inline constexpr int MM_MUSING_CAP = 256;
struct LibraryState {
    // ---- AUTHORED (LIBRARY_FIELDS) ----
    i32 debug = 0;               // 0/1000: the HUD's debug line
    i32 seed = 0;                // a run seed for the level as authored (0 = the authored mess)
    // ---- RUNTIME ----
    SERIALIZED i32 started = 0;                       // the new-game ledger has been granted
    SERIALIZED i32 ledger[MM_LEDGER_KEYS] = {};       // logic/ledger.h key space
    SERIALIZED i32 solved[MM_SOLVED_CAP] = {};        // ids of solved puzzles (name hashes; 0 empty)
    SERIALIZED i32 flags[MM_FLAG_CAP] = {};           // set flags (name hashes; 0 empty)
    i32 solved_bits[8] = {};  // Catalog::PUZZLE_CAP / 32     // the same as catalogue bits (rebuilt from `solved`)
    SERIALIZED i32 tick_count = 0;   // saved: what runs every N ticks keeps its phase across a load
    i32 pad_ = 0;
    // ---- difficulty (GDD §4.12): the host's. Knowledge is per body (MMPlayer) ----
    SERIALIZED i32 difficulty = 1;                    // logic/knowledge.h Difficulty (Normal)
    SERIALIZED i32 lowest_difficulty = 1;             // the lowest ever used (achievements, categories)
    // ---- the run (GDD §4.13): seed, NG+, timer in sim ticks, splits ----
    SERIALIZED i32 run_seed = 0;
    SERIALIZED i32 ngplus = 0;
    SERIALIZED i32 run_ticks = 0;                     // sim ticks since the run began (loads do not tick)
    SERIALIZED i32 run_end = 0;                       // the tick the ending was reached, 0 still running
    SERIALIZED i32 split_room[MM_SPLIT_CAP] = {};     // room id hashes, in the order completed
    SERIALIZED i32 split_tick[MM_SPLIT_CAP] = {};
    SERIALIZED i32 mess_done = 0;                     // the run's seeded mess has been laid out
    SERIALIZED i32 set_seed = 0;                      // a set-seed category (vs random)
    SERIALIZED i32 ending = 0;                        // the ending reached (id hash), 0 none
    // ---- time (GDD §4.14): days and seasons from progress, never the wall clock ----
    SERIALIZED i32 clock_ticks = 0;                   // logic/calendar.h clock
    SERIALIZED i32 musings[MM_MUSING_CAP] = {};       // the beloved keeper's musings found (hashes; GDD §6.1)
    i32 pad2_ = 0;
    // ---- APPENDED: THE BELLS (UK_BELL): the last rings, per group, oldest first (the Music Room's peal) ----
    SERIALIZED i32 rung_group[16] = {}, rung_bell[16] = {};
    SERIALIZED i32 rung_n = 0;
    i32 pad3_ = 0;
    // ---- APPENDED: THE TURNING (GDD §4.13, §6.1) ----
    SERIALIZED i32 turning = 0;                       // 1: the library is complete and the wheel turns (the host begins NG+)
    SERIALIZED i32 turned = 0;                        // this turn began at a Turning: the ending's id hash (1 none): the bridge
    // THE WHEEL WAITS (design ruling, 2026-12-02: the endings are not exclusive, tried in turn before the wheel turns; completing the
    // house ends nothing by itself): 1 once the library is complete; the next ending tried then commits -- the run ends on
    // it and the wheel turns (lib->turning)
    SERIALIZED i32 wheel_ready = 0;
    // ---- APPENDED: ENDINGS TRIED AGAIN (design ruling, 2026-11-27, writing #15): a solved puzzle with "again" effects whose
    //      `when` held last step (bits over catalogue puzzle indices); they fire as it holds afresh ----
    SERIALIZED i32 again_held[8] = {};
    // ---- APPENDED: THE PAUSE (the director's HUD, docs/ui/library-hud): the game clock and the run timer stand still ----
    SERIALIZED i32 paused = 0;
    // ---- APPENDED: HINTS BOUGHT ON NORMAL (2026-11-28: nudge_normal at 5/10/20 teja): how many of each
    //      puzzle's hints have been bought, four bits a puzzle over catalogue puzzle indices (Catalog::PUZZLE_CAP 256) ----
    SERIALIZED i32 hints_bought[32] = {};
    // ---- APPENDED: THE LAST PLACING (the teaching's shelving lines; the Turning's beat stands at the last shelf filled):
    //      which slot, by whom, and how it went (PLACE_*) ----
    SERIALIZED_REF i32 last_place_slot = -1;
    SERIALIZED_REF i32 last_place_body = -1;
    SERIALIZED i32 last_place_outcome = 0;
    SERIALIZED i32 place_serial = 0;
    // ---- APPENDED: THE LETTER IN HAND (design ruling, 2026-11-28: "In your hands"): a new game puts the letter of appointment
    //      in the keeper's hands once, a few ticks in ----
    SERIALIZED i32 letter_given = 0;
    // ---- APPENDED: THE ROOMS ENTERED (the journal's sections, writing/journal.yaml `details`: noted on first entering a
    //      room): a bit a catalogue room (Catalog::ROOM_CAP 96), set when any body stands in it ----
    SERIALIZED i32 rooms_seen[4] = {};
    // ---- APPENDED: THE STEPS PAID FOR (Normal: 5, 10, 20 teja a further step on the same puzzle): four bits a puzzle;
    //      hints_bought is how far each puzzle's steps have been given (a step done of itself is passed over, unpaid) ----
    SERIALIZED i32 steps_paid[32] = {};
    // ---- APPENDED: THE SAVE'S VERSION (logic/save_version.h, 2026-12-07): MM_SAVE_VERSION, set as a game starts.
    //      A co-op world carries it to a joiner, who leaves when it is not its own (two builds whose ids mean different
    //      things); a save keeps it too (beside mm/quick.ver, which quick_load reads before loading anything) ----
    SERIALIZED i32 save_version = 0;
    // ---- APPENDED: THE HOUSE'S LAYOUT AS THIS WORLD KNEW IT (mm_save_compat.cpp save_layout_hash, 2026-12-11):
    //      set as a game starts and after every load; a save whose layout differs from the build's (a run re-laid, a case
    //      moved) has its books' slots checked against their homes as they are now. 0 in every save before it ----
    SERIALIZED i32 layout_hash = 0;
    // ---- APPENDED: THE OBJECTIVES (design ruling, 2026-12-13; project/data/objectives.json, mm_library.cpp objectives_tick): the
    //      house's, shared by every body. Those done (id hashes, 0 empty), how many have completed (the HUD's note follows
    //      it) and the last one's hash. A save from before them (version < 4) is caught up quietly on load ----
    SERIALIZED i32 objectives_done[96] = {};
    SERIALIZED i32 objective_serial = 0;
    SERIALIZED i32 objective_last = 0;
    // ---- APPENDED: THE BOOK DROP'S LID (a playtest: the Seventh's register lay under it and nothing opened it):
    //      how far it stands open, 0 shut .. 1000 (mm_hands.cpp drop_lid_tick); it stays open. 0 in every save before it ----
    SERIALIZED i32 drop_lid = 0;
    // ---- APPENDED: THE SHUFFLE LAYS ONLY WITHIN REACH: 1 when this run's floors were laid by it. 0 in every save before it: a
    //      run from a seed then has things thrown out of the house, and mend_thrown brings them home ----
    SERIALIZED i32 mess_sound = 0;
};
enum MarkWhat : i32 { MARK_OLD = 0, MARK_SHELF = 1, MARK_CASE = 2, MARK_OFF = 3 };   // PlayerState.mark_what (MARK_OFF: only what a cast would do)
enum PlaceOutcome : i32 { PLACE_WRONG = 0, PLACE_ROW = 1, PLACE_HOME = 2, PLACE_DOC = 3 };   // LibraryState.last_place_outcome

// ---- MMHud: presentation only — which UI nodes say what -------------------------------------
struct HudState {
    // ---- AUTHORED (HUD_FIELDS) ----
    i32 crosshair = -1;          // FIELD_ENTITY: UiText nodes ...
    i32 target = -1;
    i32 status = -1;
    i32 ledger = -1;
    i32 room = -1;
    i32 message = -1;
    i32 reader = -1;             // a panel shown while reading
    i32 reader_text = -1;
    i32 help = -1;
    i32 timer = -1;              // the run timer, difficulty and the last split
    i32 reader_rich = -1;        // a UiRichText page (engine rich text); the line nodes are the fallback
    i32 hint = -1;               // the Green Hand's note (a hint, in green ink)
    i32 spell = -1;              // the spell line (selected spell, compose, upgrade)
    i32 fade = -1;               // a full-screen panel: black after a portal journey, fading up
    i32 edge_l = -1, edge_r = -1, edge_u = -1, edge_d = -1;   // the edge hint's four marks (design ruling 27b): one shows, or none
    // ---- RUNTIME (presentation) ----
    i32 last_msg_serial = 0;
    float msg_ms = 0.f;
    i32 pad_ = 0;
};

// ---- MMPet: NOVEL (GDD §4.15) — a stuffed animal the enchanted collar wakes, then a companion ----------
// The cat is SIMULATION: where it is, what it is doing and every cooldown are fixed point in this state,
// stepped in the sim tick after the bodies walk, so every peer sees the same cat (a fair copy too). It
// follows the EXEMPLAR (the host's body) along the keeper's own trail (positions the keeper walked, so
// never through a wall), and goes through a portal door when the trail does. No collider, no physics.
enum PetMode : i32 { PM_STUFFED = 0, PM_FOLLOW = 1, PM_SIT = 2, PM_FETCH = 3, PM_RETURN = 4, PM_NOSE = 5, PM_POUNCE = 6,
                     PM_PETTED = 7, PM_AWAY = 8, PM_COME = 9,
                     // A CAT'S OWN MIND (design ruling, 2026-11-28): it wanders, grooms and sleeps as it pleases (the sim's seeded roll)
                     PM_WANDER = 10, PM_SLEEP = 11, PM_GROOM = 12 };
inline constexpr int MM_TRAIL = 16;
struct PetState {
    // ---- AUTHORED (PET_FIELDS) ----
    i32 collar = 0;              // FIELD_STRING: the item that wakes it ("novel-collar"), worn in its "<name> Collar Slot"
    i32 speed = UM(2400);        // milli units / s: its trot (the keeper walks 1.4 m/s)
    i32 keep = UM(1300);         // milli units: how far behind the keeper it keeps
    i32 radius = UM(450);        // pick radius (pet it)
    // ---- RUNTIME ----
    SERIALIZED i32 mode = PM_STUFFED;
    SERIALIZED i32 x = 0, y = 0, z = 0;                // milli units: where it is (the entity follows the sim)
    SERIALIZED i32 face_x = 0, face_z = -1000;         // milli: the way it faces, level (its meshes look down local -Z)
    SERIALIZED_REF i32 serving = -1;                   // the body it fetches for, comes to, pounces for
    SERIALIZED_REF i32 target = -1;                    // the item it goes to (fetch, nose, pounce)
    SERIALIZED_REF i32 carrying = -1;                  // the book in its mouth
    SERIALIZED i32 mode_t = 0;                         // ticks in this mode
    SERIALIZED i32 idle_t = 0;                         // ticks the keeper has stood within `keep`
    SERIALIZED i32 trail_x[MM_TRAIL] = {}, trail_y[MM_TRAIL] = {}, trail_z[MM_TRAIL] = {};
    SERIALIZED i32 trail_head = 0, trail_n = 0;        // the ring: the oldest point is head, n points
    SERIALIZED i32 cool_fetch = 0, cool_nose = 0, cool_mouse = 0, cool_lap = 0;   // ticks until it will again
    SERIALIZED i32 species = 0;                        // its kind (catalogue pet species; 0 the calico cat)
    SERIALIZED i32 pets = 0;                           // times petted (which line it answers with)
    SERIALIZED i32 shown = -1;                         // the look the sim last set (stuffed, species, mouthful)
    SERIALIZED i32 inited = 0;
    SERIALIZED i32 pose = -1;                          // APPENDED: the pose shown (PetPose; mm_pet.cpp), -1 none yet
    SERIALIZED i32 moved = 0;                          // APPENDED: it stepped this tick (it walks, or stands)
    // APPENDED: THE MOUSER AS A FINDER (2026-11-28): it has reached its stray (sits by it), and the strays it
    // has sat by this outing (Terror of the stacks goes on to the next)
    SERIALIZED i32 found_at = 0;
    SERIALIZED_REF i32 mouse_seen[4] = { -1, -1, -1, -1 };
    // APPENDED: A CAT'S OWN MIND (design ruling, 2026-11-28: "Novel is a cat, and will wander, follow you, sleep, etc. seemingly at
    // random"; in co-op it follows the host or any simulacrum): its roll (xorshift, seeded), the body it follows now and
    // until when, when it next makes up its mind, and where a wander goes
    SERIALIZED i32 rng = 0x2545F491;
    SERIALIZED_REF i32 leader = -1;
    SERIALIZED i32 lead_t = 0, decide_t = 0;
    SERIALIZED i32 goal_x = 0, goal_y = 0, goal_z = 0;
};

} // namespace mm
