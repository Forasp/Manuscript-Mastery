// THE CATALOGUE: every item, book, curse, room and puzzle the game knows, loaded from data
// files (project/data/*.json, format in docs/game-core.md). Fixed capacity, no allocation, so
// two peers that load the same files hold byte-identical catalogues.
//
// Scene objects refer to catalogue entries BY ID (an Item's `item_id`, a HomeSlot's rule, a
// Room's `room_id`); the catalogue is build data, never saved — a save keeps only what play
// changed.
#pragma once

#include "conditions.h"
#include "curses.h"
#include "keepers_order.h"
#include "calendar.h"
#include "knowledge.h"
#include "ledger.h"
#include "narration.h"
#include "spells.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace mm {

enum ForbidKind : uint8_t { FB_NONE = 0, FB_HOT, FB_HEAVY, FB_RECURSIVE };

// Room roles (PLAN §4.1); most rooms mix them.
enum : uint8_t { ROLE_STORAGE = 1, ROLE_CATALOGUE = 2, ROLE_STUDY = 4, ROLE_WORKSHOP = 8, ROLE_STORY = 16, ROLE_FORBIDDEN = 32 };

// A note in a book's margin (writing/books/SCHEMA.md "marginalia"), by a known hand. It shows in
// the reader after its paragraph while its condition holds. A note in a MUSING hand (the beloved
// previous keeper's pencil, GDD §6.1) is a collectible: found when read while it shows.
struct MarginNote {
    int32_t item = -1;                 // catalogue item index
    char hand[16] = {};
    int32_t after = 0;                 // 1-based paragraph of the item's text it follows (0: before all)
    int32_t text = -1;                 // offset into Catalog::text
    int32_t when = -1;                 // condition root (appears_when), -1 always
    bool musing = false;
    uint32_t hash = 0;                 // fact_hash("<item id>#<k>"): what "found" records
    int32_t clues[4] = { -1, -1, -1, -1 };   // flags "clue:C-nn" set when it shows (NameTable)
};

// The endings (GDD §6.1, ruled): an "end_run" effect names one.
struct EndingDef {
    char id[32] = {};
    char name[96] = {};
    uint32_t hash = 0;
    bool hidden = false;
};

// THE ITEM'S STRINGS ARE POINTERS into the catalogue's interned string arena (item_str: stable, never freed, the same text
// shared), not fixed arrays: 1,000+ volumes a room (design ruling, 2026-11-28) takes ~40k defs, and nine fixed fields were 800 bytes
// of each def's 1,084. Nothing is cut short any more
struct ItemDef {
    const char* id = "";            // writing's ids run long (narrative-of-the-life-of-frederick-douglass: 43)
    const char* kind = "";          // "book", "candlestick", "key", "note" ...
    const char* name = "";         // shown on the HUD ("title" for a book; writing's longest runs 153 bytes)
    int32_t name_id = -1;        // the id interned in the catalogue's NameTable
    // ---- books ----
    bool is_book = false;
    bool musing = false;               // a loose page in a musing hand: a collectible on its own
    int32_t note_first = -1, note_count = 0;   // its marginalia (Catalog::notes)
    const char* author = "";
    const char* era = "";                // (32 cut "kept in the Margin; before the counting of years": the director's playtest 27d; the longest 136)
    const char* language = "";
    CallNumber call;
    bool has_call = false;
    bool has_div = false;
    int32_t div_year = 0;
    int32_t text = -1;           // offset into Catalog::text (NUL-terminated), -1 none
    int32_t text_len = 0;
    Amounts read_yield;          // first reading
    Amounts shelve_yield;        // first correct shelving (a wrong first shelving yields a quarter)
    int32_t curse = -1;          // index into Catalog::curses
    int32_t boon = -1;
    ForbidKind forbidden = FB_NONE;
    bool needs_identify = true;  // the stratum is unknown until read (cataloguing puzzle)
    const char* mystery = "";       // a mystery-graph link, carried for the writing pipeline
    int32_t weight_milli = 1000; // 1000 = an ordinary book
    uint8_t hold = 0;            // a HoldKind it states itself (data "hold": a HOLD_NAMES), 0: by its size (logic/hold.h)
    // ---- knowledge (GDD §4.12) ----
    static constexpr int TEACH_CAP = 12;
    int32_t teaches[TEACH_CAP] = {};   // fact indices its text teaches
    int teach_count = 0;
    int32_t implicit_place = -1;       // books: the fact "place:<id>" when the book itself teaches it
    int32_t place_fact = -1;           // books: the fact that hints where it shelves (implicit or registered)
    int32_t home_room = -1;            // catalogue room index (data "room"), -1 unknown
    int32_t found_room = -1;           // where it spawns in the mess (data "found_in"), -1 = home_room
    int32_t set_index = 0;             // a volume in a set (data "set": {index}); a volume: set index * 100 + part
    // VOLUMES (writing/volumes.md): a book cut into volumes is one item per volume. `book_hash` is its book's id
    // (fact_hash), so a condition, rule or puzzle naming the book finds its PRIMARY volume (find_item); 0 = not a volume
    uint32_t book_hash = 0;
    bool primary = false;
    // data "unwritten" (writing SCHEMA `unwritten`: Reaction Mass's chapters not yet written): a volume with no text; the
    // reading view shows shifting symbols in its place
    bool unwritten = false;
    uint32_t set_id = 0;               // which set (fact_hash of data "set": {id}), 0 none: Novel fetches the next
    bool secret = false;               // data "secret": a hidden thing Novel's nose finds (musings are, always)
    // data "turned" (writing SCHEMA): what it is in a turn begun at a Turning (flag turned): the letter in the rack is
    // the house's own card. Its title and text replace the item's; its cover is art's (a cover variant)
    const char* turned_title = "";
    int32_t turned_text = -1, turned_text_len = 0;
    // THE LABEL OF A BOOK KEPT IN A CASE (case_labels.json, generated by art/tools/case_labels.py): its tile of the case's
    // titles (from 1) and of its numerals; -1 none
    int32_t label_title = -1, label_numeral = -1;
    bool bulky = false;                // furniture-sized: never in the bag of holding
    uint8_t seasons = 0;               // bits: it is in the world only in these seasons (0 = always)
    int32_t arrive = -1;               // condition root: out of the world until it first holds (-1 = from the start)
    bool no_title = false;             // writing's `show_title: false`: it opens on its words alone, no heading (an engraved plate)
    bool fixed = false;                // writing's `fixed: true`: never taken; F looks at it close where it is (an engraving)
    bool no_drop_cap = false;          // writing's `drop_cap: false`: its text opens without one (a letter, a card)
    bool torn = false;                 // writing's `physical.condition: torn`: a station (or Mend) mends it
    // THE CLOSED STACKS (design ruling, 2026-11-27): what handles a Severed book (writing's `ends: counter:<id>`): a spell the
    // keeper must have learned (douse, levitate, fasten, quell), or a thing to carry; "" = its Stack's ward
    const char* handled_by = "";
};

// A hintable piece of information (writing/facts.yaml, GDD §4.12).
struct FactDef {
    char id[80] = {};                  // (was 56: "place:<volume id>" runs to 68, the lead 2026-12-07)
    FactKind kind = FK_OTHER;
    char hint[480] = {};               // what the Commonplace Book shows when the hint surfaces
    int32_t nudge = -1, nudge_normal = -1;   // writing's puzzle hints (Easy, Normal): offsets into the text pool, -1 none
    int32_t needed_in = -1;            // the earliest room that needs it (catalogue room index)
    uint32_t hash = 0;                 // fact_hash(id): what knowledge records
    bool needed = false;               // something hints with it (coverage applies)
    bool book_made = false;            // a book's own "place:" fact (load_items made it): its volumes teach it too
};

struct RoomDef {
    char id[32] = {};
    int32_t name_id = -1;
    char name[64] = {};
    uint8_t roles = 0;
    ShelfRange ranges[LayoutRoom::RANGE_CAP];   // what it holds ("classes" or "holds")
    int nranges = 0;
    uint8_t strata_mask = 0x0F;
    int32_t special_store = -1;    // the room that keeps its scrolls and tablets (writing: special_storage_for), -1 its own
    bool test = false;             // data "test" (the graybox rooms): never part of the library
    bool bonus = false;            // data "bonus" (Reaction Mass): a room of its own, with its own %, outside the house's
                                   // count: not in the house so far, the thresholds that read it, or the library complete
    int32_t unlock = -1;           // condition root; -1 = open from the start
    Amounts unlock_cost;           // spent when it unlocks (the unlock waits until affordable)
    int32_t renown_per_milestone[4] = { 1, 1, 2, 4 };   // reaching 25 / 50 / 75 / 100 %
    char unlock_text[320] = {};
    // A Forbidden room's WARD (writing/bible/forbidden.md: the ash-tongs, Levitate under the signed Release, the
    // end-ribbon): data "ward" {carry, when, levitating, refuse}. With one, the room's books ease for a body only while
    // the room is unlocked AND the body carries `ward_carry` in its bag, `ward_when` holds and (levitating) its Levitate
    // is running. Without one, unlocking the room eases them (GDD §4.10; the graybox vault).
    bool has_ward = false;
    char ward_carry[96] = {};
    int32_t ward_when = -1;
    bool ward_levitate = false;
    char ward_refuse[320] = {};    // what the keeper is told when the ward is wanting
};

enum PuzzleTier : uint8_t { TIER_EXPLICIT = 0, TIER_HINTED = 1, TIER_SILENT = 2 };

enum EffectKind : uint8_t { FX_NONE = 0, FX_ACTIVATE, FX_DEACTIVATE, FX_GRANT, FX_FLAG, FX_UNLOCK_ROOM, FX_LIGHT, FX_MESSAGE,
                            FX_END_RUN,     // target = the ending's id hash (0: unnamed)
                            FX_BAG,         // amount = grow the exemplar's bag to at least this many slots
                            FX_LEARN,       // target = a spell part / ability / spell id hash the exemplar learns
                            FX_SLEEP,       // a night's sleep: the clock jumps to the next dawn (the cot), or
                                            // `amount` hours on (the keeper's bed: eight)
                            FX_TURNING,     // THE TURNING (GDD §4.13, §6.1): the library complete, the wheel turns:
                                            // the host begins the next turn (NG+), the bridge room first
                            FX_REFINE,      // `amount` pamor folded from teja at the refine rate (the circulation desk)
                            FX_TEAR };      // target = an item id (NameTable): a page out of it, torn until mended; mended,
                                            // the flag "<item id>.sewn" is set (the Loop diary's New Year's page)
struct Effect {
    EffectKind kind = FX_NONE;
    int32_t target = -1;   // a NameTable index (object, flag, room) or a ledger key
    int32_t amount = 0;    // grant amount; light on/off
};

struct PuzzleDef {
    char id[40] = {};
    int32_t name_id = -1;
    PuzzleTier tier = TIER_EXPLICIT;
    int32_t when = -1;                 // condition root
    int32_t prompt_object = -1;        // explicit/hinted: the object whose look shows the prompt
    int32_t prompt_within = 0;         // mm: how near that object the crosshair counts, when it is a place with nothing solid (0: a hand's breadth)
    char prompt[400] = {};             // explicit: shown from the start; hinted: on the hint object
    char solved_text[400] = {};        // shown when it solves (never for silent)
    Effect effects[8];
    int effect_count = 0;
    // data "again": effects applied each later time its `when` holds afresh (false, then true again), once it is
    // solved: an ending tried again (design ruling, 2026-11-27, writing #15: the endings are not exclusive)
    Effect again[4];
    int again_count = 0;
    int32_t room = -1;                 // the room it belongs to (a NameTable index), -1 none
    int32_t hints[4] = { -1, -1, -1, -1 };   // facts that hint it (catalogue fact indices)
    int hint_count = 0;
    // THE NEXT STEPS (writing/facts.yaml `puzzles:`, fccbeffc; design ruling 2026-11-28, the hints' form A): explicit instructions,
    // given one at a time into the room's section of the Commonplace Book once the facts each `needs` are read (or a book
    // teaching them shelved). `done` is writing's note of when a step is done (read:<item>, book_shelved:<item>,
    // flag:<name>, ability:<spell>, joined by & or |; anything else is never done of itself); text-pool offsets
    static constexpr int STEP_CAP = 6;
    int32_t step_line[STEP_CAP] = { -1, -1, -1, -1, -1, -1 };
    int32_t step_done[STEP_CAP] = { -1, -1, -1, -1, -1, -1 };
    int32_t step_needs[STEP_CAP][3] = {};    // fact indices, -1 none
    int32_t step_books[STEP_CAP][6] = {};    // the books that teach them (writing's `books`: what H lights), item indices, -1 none
    int step_count = 0;
};

// THE OBJECTIVES (design ruling, 2026-12-13: "an objective system for player progression ... a light tutorial to the new player";
// project/data/objectives.json): one at a time, in the file's order, each done when its condition holds (the condition
// graph, conditions.h). The house's, shared by every body (LibraryState.objectives_done); each pays its effects once
enum ObjectiveProgress : uint8_t { OP_NONE = 0, OP_BOOKS_FOUND = 1, OP_BOOKS_SHELVED = 2 };
struct ObjectiveDef {
    char id[40] = {};
    uint32_t hash = 0;                 // fact_hash(id): what a save keeps
    char text[160] = {};               // the HUD's line ("Shelve ten books where they belong")
    char done_text[160] = {};          // the note as it completes ("" : the HUD says the line, done)
    int32_t when = -1;                 // condition root
    bool tutorial = false;             // the first lessons (a save from before the objectives skips past what it has done)
    ObjectiveProgress progress = OP_NONE;   // a count the HUD shows beside the line ("3 / 10"), with `goal`
    int32_t goal = 0;
    Effect effects[4];                 // paid once, as it completes (as a puzzle's)
    int effect_count = 0;
};

// THINGS YOU USE (data "uses") and RECIPES AT A STATION (data "recipes"): what happens when a
// keeper uses an MMUse object. A use is the object's own (the cot, a thread drawer, the glue-pot);
// a recipe belongs to a station (the bindery press) and wants inputs lying on it.
enum ActionKind : uint8_t { ACT_USE = 0, ACT_RECIPE = 1 };
enum InputKind : uint8_t { IN_ITEM = 0, IN_KIND = 1, IN_TORN = 2 };
struct ActionInput {
    InputKind what = IN_ITEM;
    int32_t item = -1;                 // IN_ITEM: catalogue item index
    char kind[24] = {};                // IN_KIND: ItemDef::kind
};
struct ActionDef {
    char id[40] = {};
    uint32_t hash = 0;                 // fact_hash(id): what an MMUse names
    ActionKind kind = ACT_USE;
    char name[64] = {};                // recipes: what it makes, as the crafting menu lists it
    uint32_t station = 0;              // recipes: fact_hash of the station's id
    int32_t needs = -1;                // condition root that must hold (-1 none)
    char text[400] = {};               // said when it happens
    char refuse[400] = {};             // said when `needs` does not hold
    int32_t limit = 0;                 // uses: how many times it gives (0 = always)
    Amounts cost;                      // spent (all or nothing)
    ActionInput inputs[4];
    int input_count = 0;
    bool mend = false;                 // recipes: torn inputs come out mended
    bool consume = false;              // recipes: the inputs are used up (taken out of the world)
    Effect effects[8];
    int effect_count = 0;
};

// THE DOOR GRAPH (writing/rooms.md, imported: doors.json; GDD §4.1): rooms are separate, distant
// places joined by PORTAL doors; going through one end puts you at the other.
enum DoorKind : uint8_t { DK_PORTAL = 0, DK_ONE_WAY = 1, DK_SEALED = 2 };
struct DoorDef {
    char id[40] = {};
    uint32_t hash = 0;                 // fact_hash(id): what an MMDoor names
    DoorKind kind = DK_PORTAL;
    int32_t room[2] = { -1, -1 };      // the rooms of end a and end b (catalogue indices)
    char at[2][32] = {};               // where each end sits in its room
    int32_t lock = -1;                 // condition root; -1 = always open
};

// AUDIO CUES (audio's project/data/audio_cues.json, recognised by its schema: "events", "clips",
// "buses"): what each game event plays. Presentation data: the sim never reads it.
enum AudioWhere : uint8_t { AW_LISTENER = 0, AW_POSITION = 1, AW_ATTACHED = 2 };
struct AudioDuck { int8_t mixer = -1; int16_t gain_milli = 1000; int32_t ramp_ms = 0, hold_ms = 0, release_ms = 0; };
struct AudioEventDef {
    uint32_t hash = 0;                 // fact_hash of its id ("item.grab")
    uint8_t bus = 0;                   // play_clip bus (0 sfx, 1 music, 2 ui, 3 voice, 4 ambience)
    AudioWhere where = AW_LISTENER;
    int16_t volume = 1000, pitch = 1000;
    bool tuned = false;                // a pitched note (a bell, the tuning fork, a tune, any music-bus stinger): never jittered
    int32_t ref_mm = 1000, max_mm = 50000, rolloff = 1000;    // the preset, milli-METRES
    int32_t var[16] = {};              // variant clip names (offsets into AudioCues::text)
    int nvar = 0;
    int32_t then_clip = -1, then_delay_ms = 0, then_volume = 1000;   // a follow-up (the teja after a correct place)
    AudioDuck duck[2];
    int nduck = 0;
    int32_t cooldown_ms = 0;           // it does not play again within this (per event: Novel's meows, a locked door)
    // LOOPS (where "attached", "loop": {...}): it runs until the event whose `stop` names it
    bool loop = false;
    int32_t fade_in_ms = 0;
    int32_t loop_for_ms = 0;           // a loop that ends by itself ("loop": {"for_ms"}): its stop event plays this long after
    int32_t name = -1;                 // its id (an offset into AudioCues::text): a loop queued by hash finds "Loop: <id>" by it
    uint32_t stop = 0;                 // a STOP event: the hash of the loop it ends ("curse.end" -> "curse.active")
    int32_t fade_out_ms = 0;
};
// A room's SCATTER (audio_cues.json rooms.<id>.scatter[]): far detail played every interval at a random
// point that far from the listener, that high above the floor, while the room's state matches.
struct AudioScatter {
    uint32_t event = 0;                // a far.* event (its clip, bus, volume and preset)
    int32_t every_ms[2] = {}, dist_mm[2] = {}, height_mm[2] = {};   // [min, max], milli-metres
    int8_t state = 0;                  // 0 any, 1 ruined (< 50 %), 2 restored (>= 50 %)
};
// A FLOOR ZONE (audio_cues.json rooms.<id>.zones[] with a footstep_event): a part of the room whose steps are its
// own floor -- the iron spiral stairs, a gallery's boards, a stone corridor. Its rects are in engine world
// milli-metres (world_rects_m, baked by build_audio_cues.py); y_mm, when set, is the band of body heights it holds
// (a gallery over the main floor).
struct AudioZone {
    static constexpr int RECT_CAP = 12;
    uint32_t footstep = 0;
    int32_t rect_mm[RECT_CAP][4] = {};   // x0, z0, x1, z1
    int nrect = 0;
    bool has_y = false;
    int32_t y_mm[2] = {};
    // the area (square metres) of the rect holding the point, or -1: the smallest zone holding it wins (the iron stair
    // stands inside a gallery's rect)
    int64_t holds(int32_t x_mm, int32_t y_mm_, int32_t z_mm) const {
        if (has_y && (y_mm_ < y_mm[0] || y_mm_ > y_mm[1])) return -1;
        for (int i = 0; i < nrect; ++i)
            if (x_mm >= rect_mm[i][0] && x_mm <= rect_mm[i][2] && z_mm >= rect_mm[i][1] && z_mm <= rect_mm[i][3])
                return (int64_t(rect_mm[i][2] - rect_mm[i][0]) / 1000) * (int64_t(rect_mm[i][3] - rect_mm[i][1]) / 1000);
        return -1;
    }
};
struct AudioRoomDef {
    static constexpr int SCATTER_CAP = 8, ZONE_CAP = 4;
    AudioZone zones[ZONE_CAP];
    int nzone = 0;
    // the floor a body at (x, y, z) world milli-metres steps on: its zone's, else the room's (0: none)
    uint32_t footstep_at(int32_t x_mm, int32_t y_mm, int32_t z_mm) const {
        uint32_t best = footstep;
        int64_t best_area = -1;
        for (int i = 0; i < nzone; ++i) {
            const int64_t ar = zones[i].holds(x_mm, y_mm, z_mm);
            if (ar >= 0 && (best_area < 0 || ar < best_area)) { best_area = ar; best = zones[i].footstep; }
        }
        return best;
    }
    AudioScatter scatter[SCATTER_CAP];
    int nscatter = 0;
    uint32_t room = 0;                 // fact_hash of the room id
    uint32_t footstep = 0;             // the event a stride plays (a floor zone's own wins: footstep_at)
    uint32_t key = 0;                  // fact_hash of its music's key ("C minor"): a wing change when it differs
    int32_t layer_clip[4] = { -1, -1, -1, -1 }, layer_at[4] = {}, layer_loop_ms[4] = {};
    int32_t bed[4][2] = { { -1, -1 }, { -1, -1 }, { -1, -1 }, { -1, -1 } };   // [Season][ruined, restored]
};
// A HELD MIX STATE (audio_cues.json "mix_states": the reading panel, the pause card): while it is
// on, each mixer bus is ducked to gain_milli (1000 = untouched); in over ramp_ms, out over release_ms.
struct AudioMixState {
    uint32_t hash = 0;                 // fact_hash of its name ("reading", "pause")
    int16_t gain_milli[6] = { 1000, 1000, 1000, 1000, 1000, 1000 };   // per mixer bus (the engine's BUS_*)
    int32_t ramp_ms = 400, release_ms = 600;
    uint32_t on_event[2] = {}, off_event[2] = {};   // the events that turn it on / off ("book.open" / "book.close")
};
// A PUZZLE's sounds (audio_cues.json rooms.<room>.puzzles.<puzzle id>): at the solve its stinger, then
// its props' events, staggered. Every hash is an event's (AudioCues::event); 0 is none. A puzzle with
// its own stinger (a clip, variants, a duck: the solo-room ones) has it read as the event
// "<puzzle id>.stinger".
struct AudioPuzzleDef {
    uint32_t puzzle = 0;               // fact_hash of the puzzle id ("vestibule.drop-wakes")
    uint32_t room = 0;                 // fact_hash of the room it is in
    uint32_t stinger = 0;              // "puzzle.solved", "mystery.beat", "<puzzle id>.stinger", or 0
    uint32_t sfx[4] = {};              // "item.land", "lock.open", ...
    int nsfx = 0;
    int32_t skip_ms = 0;               // no stinger if another puzzle's played this recently (0: always)
};
// A sound event's CAPTION (project/data/captions.json "captions.events", audio's): kind 0 KEY (shown by
// default: world_caption CAPTION_KEY), 1 DETAIL (only with "every sound"), -1 none. A held caption is a
// loop's (keep it up while the loop sounds); `ends` names the loop whose caption this event ends.
struct AudioCaption {
    uint32_t event = 0;                // fact_hash of the event id
    int32_t text = -1;                 // "[breathy whispers over a hum]" (an offset into AudioCues::text)
    int8_t kind = -1;
    bool hold = false;
    uint32_t ends = 0;
};
// The room music's fades (audio_cues.json "restoration"), with the defaults it ships with.
struct AudioRestoration {
    int32_t enter_fade_ms = 3000, layer_fade_in_ms = 4000, leave_fade_ms = 3000, wing_change_leave_fade_ms = 1200;
};
struct AudioCues {
    // events: audio's 184 (the coverage audit, 2026-11-28) and the puzzles' own 14 stingers, with room to grow;
    // clips: pass 8 and the audit need 391
    // puzzles: 75 across the rooms (2026-11-28)
    static constexpr int EVENT_CAP = 384, ROOM_CAP = 48, CLIP_CAP = 512, MIX_STATE_CAP = 8, PUZZLE_CAP = 160,
                         CAPTION_CAP = EVENT_CAP;   // one per event at most
    AudioEventDef events[EVENT_CAP];
    int event_count = 0;
    AudioRoomDef rooms[ROOM_CAP];
    int room_count = 0;
    struct Clip { int32_t name = -1; int32_t var[16] = {}; int32_t dur_ms[16] = {}; int nvar = 0; } clips[CLIP_CAP];
    int clip_count = 0;
    AudioMixState mix_states[MIX_STATE_CAP];
    int mix_state_count = 0;
    AudioPuzzleDef puzzles[PUZZLE_CAP];
    int puzzle_count = 0;
    AudioCaption captions[CAPTION_CAP];
    int caption_count = 0;
    // A USE's sound (audio_cues.json "uses": {"<use id>": "<event id>"}): a prop used (an MMUse's UK_USE action:
    // a drawer, the bell ropes) plays its event at the prop. Audio's own map; the uses' data is writing's.
    // A use may play up to three, each after its delay (a drag loop, then its stop).
    static constexpr int USE_CAP = 64;
    struct UseSound { uint32_t use = 0; int32_t event[3] = { -1, -1, -1 }; int32_t delay_ms[3] = {}; int n = 0; } uses[USE_CAP];
    int use_count = 0;
    const UseSound* use_sound(uint32_t h) const { for (int i = 0; i < use_count; ++i) if (uses[i].use == h) return &uses[i]; return nullptr; }
    const char* use_event(uint32_t h) const { const UseSound* u = use_sound(h); return u && u->n ? str(u->event[0]) : ""; }
    // A prop that sounds when a body steps on it ("step_on": the loose seventh step), and an event at the hour in a
    // restored room ("on_the_hour": the Music Room's bells)
    static constexpr int STEP_ON_CAP = 8, HOURLY_CAP = 8;
    struct StepOn { uint32_t event = 0; int32_t object = -1; int32_t radius_mm = 600; bool until_used = false; } step_on[STEP_ON_CAP];
    int step_on_count = 0;
    struct Hourly { uint32_t event = 0; uint32_t room = 0; int32_t restoration = 0; } hourly[HOURLY_CAP];
    int hourly_count = 0;
    // A loop held on while the listener is in a room and a flag holds ("while_flag": the Music Room's hum, from the key
    // rack on): started on entering, stopped on leaving, back after a load
    static constexpr int WHILE_FLAG_CAP = 8;
    struct WhileFlag { int32_t event = -1; uint32_t room = 0; int32_t flag = -1; } while_flag[WHILE_FLAG_CAP];
    int while_flag_count = 0;
    int32_t caption_ms[3] = { 3500, 2000, 600000 };   // key, detail, held (captions.json "default_ms")
    AudioRestoration restoration;
    std::vector<char> text;
    const char* str(int32_t off) const { return (off >= 0 && off < int32_t(text.size())) ? text.data() + off : ""; }
    const AudioEventDef* event(uint32_t h) const { for (int i = 0; i < event_count; ++i) if (events[i].hash == h) return &events[i]; return nullptr; }
    const AudioRoomDef* room(uint32_t h) const { for (int i = 0; i < room_count; ++i) if (rooms[i].room == h) return &rooms[i]; return nullptr; }
    const Clip* clip(const char* name) const;
    const AudioMixState* mix_state(uint32_t h) const { for (int i = 0; i < mix_state_count; ++i) if (mix_states[i].hash == h) return &mix_states[i]; return nullptr; }
    const AudioCaption* caption(uint32_t h) const { for (int i = 0; i < caption_count; ++i) if (captions[i].event == h) return &captions[i]; return nullptr; }
    const AudioPuzzleDef* puzzle(uint32_t h) const { for (int i = 0; i < puzzle_count; ++i) if (puzzles[i].puzzle == h) return &puzzles[i]; return nullptr; }
    int32_t clip_duration_ms(const char* variant) const;   // a variant's length ("sfx_curse_loop_01"), 0 if unknown
};

// What Novel's lines are for (data "pet": "lines": {"pet": [...], ...}).
enum PetLine : int { PL_STUFFED = 0, PL_WAKE, PL_PET, PL_NOSE, PL_NOSE_FAR, PL_FETCH, PL_FETCH_NONE, PL_REFUSE, PL_MOUSE,
                     PL_LAP, PL_SLEEP, PL_CALL, PL_CHANGE,
                     PL_WAKING,          // the keeper waking from the bed (writing/novel.md): rain (autumn), snow-light (winter),
                                         // before the house (before six), dusk (from five), and any morning; in that order
                     PL_WAKING_NOVEL,    // ...with Novel awake (one by the day)
                     // ITS OWN MIND (design ruling, 2026-11-28; writing 7cf9d16f): wandering off, following (the keeper / another body),
                     // a nap or a groom, and a line at each Stack's doorway place
                     PL_WANDER, PL_FOLLOW, PL_FOLLOW_OTHER, PL_NAP,
                     PL_DOOR_ASH, PL_DOOR_LOOP, PL_DOOR_LODESTONE, PL_DOOR_RETURNS, PL_DOOR_HOLD,
                     PL_COUNT };
const char* pet_line_key(int kind);           // "stuffed", "wake", "pet", ...

struct Catalog {
    // Generous on purpose: the book list is open (the epilogue wing of public-domain works, GDD
    // §6.1, is just more rooms and data). Texts grow as loaded, up to TEXT_CAP.
    static constexpr int ITEM_CAP = 40960,   /* 1,000+ volumes a room (design ruling 2026-11-28): ~35k; was 8192 */   /* the scene's MMItem pool (project.json); 4096 overflowed with the Chapel's volumes, 6144 is short of the director's "every room 200+" */ CURSE_CAP = 128, ROOM_CAP = 96, PUZZLE_CAP = 256, FACT_CAP = 8192,
                         TEXT_CAP = 64 * 1024 * 1024;
    ItemDef items[ITEM_CAP];
    int item_count = 0;
    CurseDef curses[CURSE_CAP];
    int curse_count = 0;
    RoomDef rooms[ROOM_CAP];
    int room_count = 0;
    PuzzleDef puzzles[PUZZLE_CAP];
    int puzzle_count = 0;
    AudioCues audio;                           // audio_cues.json (presentation)
    static constexpr int DOOR_CAP = 96;
    DoorDef doors[DOOR_CAP];
    int door_count = 0;
    int find_door_hash(uint32_t h) const { for (int i = 0; i < door_count; ++i) if (doors[i].hash == h) return i; return -1; }
    static constexpr int OBJECTIVE_CAP = 96;
    ObjectiveDef objectives[OBJECTIVE_CAP];
    int objective_count = 0;
    int find_objective_hash(uint32_t h) const { for (int i = 0; i < objective_count; ++i) if (objectives[i].hash == h) return i; return -1; }
    static constexpr int ACTION_CAP = 128;
    ActionDef actions[ACTION_CAP];
    int action_count = 0;
    int find_action_hash(uint32_t h) const;
    FactDef facts[FACT_CAP];
    int fact_count = 0;
    std::vector<char> text;                    // every item text, NUL-separated (grows as loaded)
    static constexpr int NOTE_CAP = 8192, ENDING_CAP = 8, HAND_CAP = 24;
    MarginNote notes[NOTE_CAP];
    int note_count = 0;
    EndingDef endings[ENDING_CAP];
    int ending_count = 0;
    // LOOK TEXTS (writing/look-texts.yaml, the playtest ruling 2026-11-27): an object's hover NAME and its EXAMINE
    // line (F), keyed by puzzle id (its prompt object) or item id. Data "looks": {"puzzles": {id: {name, examine}},
    // "items": {...}}; an id the data does not have is skipped (counted in looks_skipped)
    static constexpr int LOOK_CAP = 1024;                 // puzzles, items, and writing's props (137) and room props
    struct Look { uint8_t kind; int32_t index; char name[160]; char examine[480]; char done[240]; };   // kind 0 puzzle, 1 item; done: examined once it is solved ("": examine still holds)
    Look looks[LOOK_CAP];
    int look_count = 0, looks_skipped = 0;
    int32_t label_blank[2] = { -1, -1 };       // case_labels.json "blank": a clean label, for a case with no row
    int label_count = 0;
    // NAMES THE LOADER COULD NOT RESOLVE AND DROPPED (the lead, 2026-12-03, after the re-cut split works into volumes): a
    // puzzle step's `needs` fact or `books` item that names nothing; the slice lists them (its triage fails on any)
    static constexpr int UNRESOLVED_CAP = 64;
    char unresolved[UNRESOLVED_CAP][120] = {};
    int unresolved_count = 0;
    // writing's lines for the game's own messages (look-texts.yaml `messages`: key -> text, "{book}" the book's title)
    static constexpr int MESSAGE_CAP = 1024;             // writing's messages, panel-texts and teaching (547 at bf0c4e04)
    struct Message { char key[64]; char text[480]; };
    Message messages[MESSAGE_CAP];
    int message_count = 0;
    const char* message_text(const char* key, const char* fallback) const {
        for (int i = 0; i < message_count; ++i) if (!std::strcmp(messages[i].key, key)) return messages[i].text;
        return fallback;
    }
    // a PROP's look (kind 2: by its mesh, kind 3: a room's own, "room/mesh"): index is the key's fact_hash
    const Look* look_of_prop(const char* room, const char* mesh) const {
        char k[96];
        std::snprintf(k, sizeof(k), "%s/%s", room ? room : "", mesh);
        if (room && *room) if (const Look* L = look_of(3, int32_t(fact_hash(k)))) return L;
        return look_of(2, int32_t(fact_hash(mesh)));
    }
    const Look* look_of(int kind, int index) const {
        for (int i = 0; i < look_count; ++i) if (looks[i].kind == kind && looks[i].index == index) return &looks[i];
        return nullptr;
    }
    char musing_hands[4][16] = {};             // data "wheel": "musing_hands" (the beloved keeper's pencil)
    // How the reader writes each hand: its label in the plain reader, and the font family and
    // colour of its paragraphs in the rich one ("green" is the player's own hand: the
    // Commonplace Book is written in it too).
    struct Hand { char id[16]; char label[40]; char font[48]; char color[8]; } hands[HAND_CAP] = {};
    int hand_count = 0;
    int musings_total = 0;                     // musing notes + musing pages
    // NOVEL (GDD §4.15; data "pet", writing's text): the kinds the late working turns it into, and
    // what it "says" (the HUD's lines) for each thing it does, a few each, taken in turn
    static constexpr int PET_SPECIES_CAP = 8, PET_LINE_CAP = 8;
    struct PetSpecies { char id[24]; char name[40]; } pet_species[PET_SPECIES_CAP] = {};
    int pet_species_count = 0;
    char pet_lines[PL_COUNT][PET_LINE_CAP][400] = {};
    int pet_line_count[PL_COUNT] = {};
    // A KIND'S OWN LINES (writing e15de30e, pet.by_species: the Boston terrier snorts where the cat purrs): while Novel is
    // that species, its lines of a kind stand in for the general ones
    static constexpr int PET_SPECIES_LINE_CAP = 48;
    struct PetSpeciesLine { int8_t species, kind; char text[400]; } pet_species_lines[PET_SPECIES_LINE_CAP] = {};
    int pet_species_line_count = 0;
    const char* pet_line_for(int species, int kind, int k) const {
        int n = 0;
        for (int i = 0; i < pet_species_line_count; ++i) if (pet_species_lines[i].species == species && pet_species_lines[i].kind == kind) ++n;
        if (n) {
            int want = (k < 0 ? 0 : k) % n;
            for (int i = 0; i < pet_species_line_count; ++i)
                if (pet_species_lines[i].species == species && pet_species_lines[i].kind == kind && want-- == 0) return pet_species_lines[i].text;
        }
        return pet_line(kind, k);
    }
    const char* pet_line(int kind, int k) const {
        if (kind < 0 || kind >= PL_COUNT || !pet_line_count[kind]) return "";
        return pet_lines[kind][(k < 0 ? 0 : k) % pet_line_count[kind]];
    }
    const char* note_text(int i) const { return (i >= 0 && i < note_count && notes[i].text >= 0) ? text.data() + notes[i].text : ""; }
    const char* hand_label(const char* hand) const;
    const Hand* hand_of(const char* hand) const;
    bool is_musing_hand(const char* hand) const;
    int find_ending_hash(uint32_t h) const;
    int text_used = 0;
    VoiceData voice;                           // the narration: its lines, and when they play (data "voice_lines", "voice_rules")
    NameTable names;
    CondPool conds;
    LedgerNames ledger;
    Amounts start;                             // the ledger a new game starts with
    // refining (GDD §4.5): `rate` of `from` (teja) make one `to` (pamor)
    int32_t refine_from = -1, refine_to = -1, refine_rate = 0;
    bool slot_colours[3] = { true, true, false };   // easy, normal, hard: the aimed slot says what shelving there would come to
    int32_t hand_stack = 4;      // books the hands carry at once, the held one too (economy.json hand_stack; design ruling: "fixed at 4")
    ClockRules clock;                          // days and seasons (data "calendar")
    SpellBook spellbook;                       // spell parts and spells (data "spell_parts", "spells")
    uint32_t spell_start[16] = {};             // what the keeper knows at the start (data "spell_start")
    uint32_t run_set_seed = 1925;              // the set-seed category's seed (data "runs": {"set_seed"})
    int spell_start_count = 0;
    int files_loaded = 0;

    Catalog() { clear(); }
    void clear();                              // empty, with the default ledger names
    int find_item(const char* id) const;       // -1
    // (an open-addressed index over the items, by id and by book: built as items are added, never stale; the catalogue
    //  only ever appends items, or starts again from none)
    static constexpr int ITEM_SLOTS = 131072;
    mutable int32_t item_by_id[ITEM_SLOTS] = {}, item_by_book[ITEM_SLOTS] = {};
    mutable int items_indexed = 0;
    void index_items() const;
    int find_item_name(int name_id) const;     // by NameTable index
    int find_curse(const char* id) const;
    int find_room(const char* id) const;
    int find_room_name(int name_id) const;
    int find_puzzle_name(int name_id) const;
    int find_fact(const char* id) const;
    // (an open-addressed index over the facts by hash, as items': the boot CPU profile on 36e5c4c1 had load_items at
    //  1078 ms, every book asking find_fact's strcmp of every fact so far; the facts are only appended, or cleared)
    static constexpr int FACT_SLOTS = 16384;
    mutable int32_t fact_by_hash[FACT_SLOTS] = {};
    mutable int facts_indexed = 0;
    void index_facts() const;
    int find_fact_hash(uint32_t h) const;
    const char* item_text(int i) const { return (i >= 0 && i < item_count && items[i].text >= 0) ? text.data() + items[i].text : ""; }
    // The layout the shelving rules need (keepers_order.h), with LayoutRoom::room = room index.
    int layout(LayoutRoom* out, int cap) const;
};

// Where this item belongs: the Keeper's Order destination (rules 1-4) — except that a book's
// declared home room (data "room", which the writing validator checks against the room's
// ranges) names the room when the ranges alone would be ambiguous across libraries.
Destination item_destination(const Catalog& cat, const ItemDef& it);
// the same, over a layout the caller built once (cat.layout): a pass over every item lays the rooms out once, not per item
Destination item_destination(const Catalog& cat, const ItemDef& it, const LayoutRoom* rooms, int n);

// Load one data file (any mix of "economy", "curses", "items", "books", "rooms", "puzzles"
// arrays; see docs/game-core.md). Curses and economy must come before what references them —
// load_all handles the order. False with `err` (>= 256 chars) on the first problem.
bool catalog_load_json(Catalog& cat, const char* text, int32_t len, char* err);

// Load a set of files in dependency order: every file's economy and curses first, then the rest.
struct DataFile { const char* name; const char* text; int32_t len; };
bool catalog_load_all(Catalog& cat, const DataFile* files, int n, char* err);

// ---- puzzles ----------------------------------------------------------------------------
// One evaluation pass: every unsolved puzzle whose condition holds becomes solved (latched;
// a solved puzzle never unsolves). Puzzles may depend on each other, so the pass repeats until
// nothing changes (bounded). `solved` is a bitset over puzzle indices. Returns how many solved
// this call; their indices go to `out` (up to cap).
int puzzles_step(const Catalog& cat, const Facts& f, uint32_t* solved_bits, int words, int* out, int cap);
// THE OBJECTIVES: the first not done (`done`: id hashes, 0 empty), -1 all done; and the step: while the first not done
// holds, it is recorded done (its index into out), at most `max` -- a chain already met completes at once
int objective_first_open(const Catalog& cat, const int32_t* done, int cap);
int objectives_advance(const Catalog& cat, const Facts& f, int32_t* done, int cap, int* out, int max);
inline bool bit_get(const uint32_t* b, int i) { return (b[i >> 5] >> (i & 31)) & 1u; }
inline void bit_set(uint32_t* b, int i) { b[i >> 5] |= 1u << (i & 31); }

// ---- rooms ------------------------------------------------------------------------------
// Restoration in percent (rounded down): correct slots / slots. A room with no slots is 100.
int32_t room_restoration_pct(int correct, int total);
int catalog_truncations(const char** first);   // strings the catalogue cut to fit a fixed field (0: none); the first named
// Milestones 25/50/75/100 as bits 0..3. The bits newly reached at `pct` given `had`.
uint32_t room_milestones_reached(uint32_t had, int32_t pct);
// Renown granted for the given new milestone bits.
int32_t room_milestone_renown(const RoomDef& r, uint32_t new_bits);

// ---- Forbidden handling (§4.10) ----------------------------------------------------------
// Until its Forbidden room is unlocked a Stratum IV book resists handling.
enum GrabVerdict : uint8_t { GRAB_OK = 0, GRAB_REFUSED_HEAVY };
GrabVerdict forbidden_grab(ForbidKind k, bool room_unlocked);
// Too hot: dropped once it has been held this many ticks (at `hz`).
bool forbidden_hot_drops(ForbidKind k, bool room_unlocked, int32_t held_ticks, int32_t hz);
// Recursive: set down anywhere but its Forbidden room, it returns to where it was picked up.
bool forbidden_returns(ForbidKind k, bool room_unlocked, bool placed_in_its_room);
inline constexpr int32_t FORBIDDEN_HOT_MS = 1500;
inline constexpr int32_t FORBIDDEN_DRAG_MILLI = 25;   // "dragged an inch": 2.5 cm a tug (in metres*1000)
bool forbid_parse(const char* s, ForbidKind* out);

} // namespace mm
