// Manuscript Mastery — what the game's engine-facing files share: component type ids, the
// catalogue, the game command ops, name lookup and the message ring the HUD reads.
#pragma once

#include <initializer_list>
#include <vector>
#include "mm_types.h"
#include "logic/catalog.h"
#include "logic/slot_rules.h"
#include "logic/save_version.h"

#include "../bliss/engine/fpmath/fp.h"
#include "../bliss/engine/fpmath/quat.h"

namespace bliss { class InputSystem; }

namespace mm {

using bliss::fp;
using bliss::Quatfp;
using bliss::u32;
using bliss::u64;
using bliss::u8;
using bliss::i64;
using bliss::Vec3fp;

// World scale: UNITS_PER_METRE and UM() live in mm_units.h (the one switch).

// ---- component type ids (registration order is part of the save contract: APPEND) ---------
struct Types {
    int player = -1, item = -1, slot = -1, room = -1, lamp = -1, reveal = -1, library = -1, hud = -1;
    int collider = -1, mesh = -1, light = -1, environment = -1;
    int emitter = -1;          // ParticleEmitter (engine mm/atmosphere; the Advanced model draws it)
    int use = -1;              // MMUse (the cot, a station, a word wheel)
    int door = -1;             // MMDoor (a portal end)
    int rigid = -1;            // RigidBody (advanced physics): an item that is a real body
    int point_light = -1;      // PointLight (advanced lighting): a lamp's own light
    int spot_light = -1;       // SpotLight: a lamp's beam ("<lamp> Beam", Flett's lamp-room lamp)
    int atmosphere = -1;       // Atmosphere: when the scene has one, it owns the sky (no Environment writes)
    int pet = -1;              // MMPet (Novel, GDD §4.15)
};
extern Types T;

// ---- game command ops: one byte on the lockstep wire, claimed range [100, 119] -----------
enum : int {
    OP_FIRST = 100,
    OP_INTENT = 100,     // e = player; a = packed move/crouch; b = yaw bam; c = pitch bam
    OP_GRAB = 101,       // e = player; a = target (an item to pick up, a lamp to kindle)
    OP_PLACE = 102,      // e = player; a = slot (-1: set it down where it floats)
    OP_ROTATE = 103,     // e = player; a = steps (+-), 15 degrees each
    OP_READ = 104,       // e = player; a = item (-1: the held one); toggles reading; b = 1: along the shelf (the next book on
                         //   the row of the one read, opened in its place; never closes)
    OP_HOLD_DIST = 105,  // e = player; a = milli units to add to the hold distance
    OP_PIN = 106,        // e = player; a = item being read; b = which of its facts (-1: the next unpinned)
    OP_DIFFICULTY = 107, // e = host; a = Difficulty
    OP_NEW_RUN = 108,    // e = host; a = run seed; b = 1 for NG+ (keep knowledge, abilities, the bag)
    OP_CARRY = 109,      // e = host; a = what (0 known, 1 journal, 2 part, 3 spell, 4 upgrade, 6 bag size, 7 turned, 8 works catalogued by id, 9 works catalogued: b a word index, c d its two 32-bit words of catalogue indices); b, c, d = hashes / value
    OP_SUMMON = 110,     // e = host; a fair copy joins (the debug door; peers use the hook)
    OP_DISMISS = 111,    // e = fair copy; it leaves (collation into the exemplar)
    OP_BAG_PUT = 112,    // e = body; the held item into its bag
    OP_BAG_TAKE = 113,   // e = body; a = bag index (-1: the last put) into the hands
    OP_REFINE = 114,     // e = host; a = pamor to make (teja refines into pamor)
    OP_COMPOSE = 115,    // e = body; a = verb hash; b = object hash
    OP_CAST = 116,       // e = body; a = spell hash; b = target (-1: self)
    OP_UPGRADE = 117,    // e = body; a = spell hash; b = upgrade index
    OP_SLEEP = 118,      // e = body; a night's sleep (the cot): the clock jumps to the next dawn
    OP_SETTING = 119,    // e = body; a = which (0 gentle possession, 1 a menu open: safe ground), b = the value
    OP_GOTO = 120,       // e = body; a, b, c = a world point (milli metres): the debug door's teleport, in the
                         //   tick (lockstep-safe: tests and co-op sessions move bodies with it, never set_pos)
    OP_PAUSE = 122,      // e = body; a = 1 pause, 0 resume: the clock and the run timer stand still (the HUD's pause card)
    OP_DEBUG_SHELVE = 121, // e = body; b = a percent: the room it stands in shelved (its books home) until at least
                           //   that restored: the debug door for the e2e (the restoration gates, design ruling 2026-11-27)
    OP_HINT = 123,       // e = body; a = catalogue puzzle index: on Normal, buy its next hint (5, 10, 20 teja)
    OP_TAUGHT = 124,     // e = body; a = mm_teach.h TeachId: that prompt has shown once more (PlayerState.taught, saved)
    OP_UNSTICK = 125,    // e = body; "I'm stuck" (the pause card): this body to the nearest place it can stand and walk
    OP_HEARD = 126,      // e = body; a = a narration line's hash, b = the version it is of (0 it has one): heard this run.
                         //   b = HEARD_SAY (co-op, docs/multiplayer.md): body e's page has begun that line, and every other
                         //   page says it too (presentation; nothing is recorded: the sayer marks the house's body when heard)
    OP_LAST = OP_HEARD, // the engine hands the game ops FIRST..LAST only: a new op past it never arrives (OP_PAUSE did not)
};
constexpr int HEARD_SAY = 0x100;
static_assert(OP_PAUSE <= OP_LAST && OP_DEBUG_SHELVE <= OP_LAST && OP_HINT <= OP_LAST && OP_TAUGHT <= OP_LAST && OP_UNSTICK <= OP_LAST && OP_HEARD <= OP_LAST,
              "every game op is inside the range registered with the engine");
int hints_bought(int puzzle);
int hint_price(int bought);                         // Normal's next step: 5, 10, 20 teja
bool hint_step_ready(int puzzle, int body);         // its next step's fact read by the body, or its book sorted away
int hint_book_fact(int puzzle, int body);           // the fact form B lights a book for (-1 none left unread)
int next_step(int puzzle, int body);                // the next step to give (writing's facts.yaml `puzzles:`), -1 none
bool step_done(int puzzle, int step, int body);     // writing's `done` note holds (the clauses the game reads)
bool puzzle_found(int puzzle, int body);            // a silent one: a step done, or a fact it needs read
int steps_paid(int puzzle);
bool fact_shelved(int fact_idx);
bool room_seen(int room_idx);
int hint_puzzle_in(int room_idx, int body);         // the puzzle the hints are for in a room (presentation: the one worked last)                       // a body has stood in it (LibraryState.rooms_seen)
bool at_circulation_desk(int body);                 // within 3 m of the Circulation Desk (refining)
void refine_fold(int pamor);
void item_mended(int item);                         // IF_MENDED; a page torn out ("tear") back in: "<id>.sewn" set                       // Normal's bought hints of a puzzle (LibraryState, 4 bits a puzzle)
int hint_price(int bought);                         // the next one's teja: 5, 10, 20 (then 20)
const char* fact_source(u32 fact);                  // the book a fact is read in: one read first, "" none (mm_hud.cpp)
int hud_prompt_puzzle();                            // presentation: the puzzle whose prompt object the crosshair is on, -1
// the walk intent: forward/back, strafe, crouch (16) and SPRINT (32: Shift held, design ruling 2026-11-27; a command bit, so
// every peer moves the body alike)
inline int pack_intent(int f, int s, bool crouch, bool sprint = false) { return (f + 1) * 3 + (s + 1) + (crouch ? 16 : 0) + (sprint ? 32 : 0); }
inline bool intent_sprint(int v) { return (v & 32) != 0; }
inline void unpack_intent(int v, int* f, int* s, bool* crouch) {
    *crouch = (v & 16) != 0;
    const int m = v & 15;
    *f = m / 3 - 1;
    *s = m % 3 - 1;
}

// ---- the catalogue (build data, loaded once at boot from the embedded data files) ----------
Catalog& catalog();
bool catalog_ok();
const char* catalog_error();
// The slot-rule table, rebuilt when a scene starts (index = SlotState::rule_idx).
const SlotRule* slot_rule(int idx);
int slot_rule_cache_count();                  // distinct rule texts parsed so far (test_slice's budget)
int slot_rule_intern(const char* text, char* err);

// ---- small world helpers -------------------------------------------------------------------
const char* object_name(int e);
int debug_page_next();         // (e2e_hands: the held reader's PageNext; 1 when a page turned)
extern bool g_hands_turn;      // a page of the book being read turned: the hands play read_turn (its width's) once (mm_player hands_frame)
extern int g_hands_scene_gen;  // bumped on every scene load (mm_scene_new): the hands' and bodies' one-shot memory adopts the new world (FP bug 1)
extern int g_reading_spread;  // the held book's layout as opened (mm_hud): 2 heading left / text right, 1 flowed, 0 not a two-page book
extern int g_reading_pages;   // ...and its pages
int find_object(const char* name);                // first object with this name, -1
int read_close_look(const PlayerState* p);        // mm_player.cpp: a fixed thing read where it is (the camera goes to it), or -1
template <class S> S* state_of(int type, int e);
fp milli_fp(i32 m);
i32 fp_milli(fp v);
Vec3fp world_pos(int e);
inline Vec3fp v3(fp x, fp y, fp z) { return Vec3fp{ x, y, z }; }
Quatfp yaw_quat(u32 yaw_bam);
Vec3fp forward_of(u32 yaw_bam, u32 pitch_bam);      // unit, matches the engine camera
// A SHELF ROW (Mark Shelf, mm_hands.cpp): two slots on one shelf (the same case, the same height within 3 cm); the slot
// nearest a ray (within 35 cm of it, out to `range`), -1 none
bool same_shelf_row(int slot_a, int slot_b);
// IN A SHELF ROW (Shelf IDs, 2026-12-21: any book in any spot of a row, "<run>#<order>"): a slot with a run, of any rule kind (a
// call-number shelf, or a named book's own place in a laid row), that is not a puzzle fixture's row of things that are not books (row_puzzle). Mark Shelf
// and the hover's "Shelf" go by this, not by the rule's kind
bool slot_in_row(int slot);
int mark_row_slot(int slot);                                   // the row Mark Shelf takes at a slot, -1 none
const char* mark_offer_at(const PlayerState* p, int slot);     // (tests) the hover's Mark Shelf words at a slot, "" none
// the book next to `item` along its shelf row (dir +1 right, -1 left, as one faces the case), passing empty places and
// things that are not books; -1 at the row's end or when `item` stands in no slot (reading along the shelf, mm_hands.cpp)
int shelf_row_step(int item, int dir);
// (mm_hud.cpp) the page keys past the end of a book read off a shelf: OP_READ along to the next book of the row; false: none
// (the row's end, a held book). g_open_last: the item that opens at its last page (going back)
bool read_along(const PlayerState* p, int pe, int dir);
// THE READING VIEW'S KEYS (mm_play_text's plate along the bottom while a book is held open): what Z and X do now -- a page while there is
// a spread that way (page: the shown left page, step: 2 a spread, else 1), else the book before/after along the row, else nothing --
// then [F] close, and [P] pin on Hard. Returns its length
int reading_keys_line(char* out, int cap, int page, int pages, int step, bool prev_book, bool next_book, bool hard);
extern int g_open_last;
bool use_spent(const UseState* u);                             // a thing used as often as it gives: a drawer open, a jar empty
bool same_bookcase(int slot_a, int slot_b);
bool knows_mark_case(const PlayerState* p);                    // Mark Shelf's last upgrade
int  mark_next(const PlayerState* p, int slot);                // what Mark Shelf cast at this slot would do: a MarkWhat
void marks_after_load();                                       // an older save's mark: the shelf, or with the upgrade the case, as it was
int slot_on_aim(const Vec3fp& eye, const Vec3fp& fwd, fp range);
Vec3fp right_of(u32 yaw_bam);
u32 name_hash(const char* s);                        // FNV-1a, never 0

// the room (MMRoom entity) whose bounds contain a point, -1
int room_at(const Vec3fp& p);
// a room's (MMRoom entity's) box middle: its authored centre, else its object's place (a scene from before, the "Room:" marker)
Vec3fp room_centre(int room);
// a room's subtree, dormant while empty: its root field, else the room's own object (MMRoom on the room's group), else -1 (a marker)
int room_root(int room);
void rooms_start_unstarted();          // (the library's tick: a room whose Region object the engine has not started yet)
// the catalogue room index of an entity's position, -1
int room_idx_at(const Vec3fp& p);

// ---- the library's view (mm_library.cpp) ----------------------------------------------------
LibraryState* library();                             // nullptr when the scene has none
bool room_unlocked_idx(int room_idx);
// a door as the keeper finds it now: open; locked; or it opens for a price (*price: what it takes), paid on the press
enum DoorShut : int { DOOR_OPEN = 0, DOOR_LOCKED, DOOR_PRICED };
DoorShut door_shut(int door, const Amounts** price = nullptr);
const char* door_reason(int door, char* out, size_t cap);   // why it is locked
int renown_short(int cond_root);                            // the renown a condition still wants (0: met, or not asked)
// THE AUTOSAVE (mm_player.cpp; the director, 2026-12-26): the quick save, made on a room change, the upgrade tree closed after a step
// was bought, and a milestone. g_upgrades_bought counts steps bought (mm_bodies.cpp, OP_UPGRADE). autosave_enable: on by default
// (the native slice turns it off but for its own section); autosave_count: autosaves made since the program began
extern int g_upgrades_bought;
void autosave_enable(bool on);
int autosave_count();
const char* autosave_state();                // (tests) what it is watching, in a line
extern int g_saves_made;                     // every quick save written (the player's own, Save and quit's, the autosave's)
void save_and_quit(int body);                // the pause card's Save and quit
// the room's unlock rule tried now (and its cost paid): true when it is, or now is, unlocked -- every door into it asks
bool room_try_unlock(int room_idx);
// a ledger key's balance
i32 ledger_balance(int key);
bool ledger_try_spend(const Amounts& a);
void ledger_grant(const Amounts& a);
int  resource_counter(int key);                      // which of the screen's five counters shows a ledger key, -1 none
void hud_gains_forget();                             // a world loaded: what it holds is no gain
const char* hud_gain_text(int counter);              // what stands beside a counter just now ("+3"), "" nothing
void library_set_flag(const char* name);
bool library_flag(const char* name);                // a flag set (the sim's own)

// ---- knowledge (mm_library.cpp) --------------------------------------------------------------
KnowledgeView knowledge_view(int body);              // that body's columns (null arrays without one)
int difficulty_now();
SpellView spell_view(PlayerState* p);
BagView bag_view(PlayerState* p);
// learn an ability / spell part / spell by id hash (a book's "grants", a puzzle's "learn")
void body_learn(PlayerState* p, uint32_t hash, const char* why);
// collation: a leaving fair copy folds into the exemplar (knowledge, spells, curses, bag)
void collate_into(PlayerState* exemplar, int exemplar_e, PlayerState* copy, int copy_e);
// the clock now, and the time of day (0..999 from midnight) lighting reads
// TIME IN DATA IS IN TENTHS OF A SECOND (the "*_ticks" fields were written at 10 Hz; GDD: this
// game runs at sim_hz 30). T10 turns tenths into this project's sim ticks; the clock's rules
// come scaled the same way.
i32 T10(i32 tenths);
ClockRules clock_rules();
ClockNow clock_now_world();
// FX (engine mm/atmosphere; presentation only, the Advanced lighting model draws them): an
// object's own "<name> FX" emitter puffs. A spell cast, a curse taking hold, a throw.
void fx_burst(int entity, int count);
// effects (puzzles, uses, recipes): mm_library.cpp
void apply_effect_list(const Effect* list, int count);
void sleep_to_dawn();
void sleep_hours(int hours);                        // the keeper's bed: the clock `hours` on
bool world_cond_of(int root, int body);              // the same, what is known asked of this body only
struct ActionInput;
bool station_takes(const ActionInput& in, const ItemState* it);   // would this do for a recipe's input
const char* display_name(int e);                     // a thing's name to a player (mm_hud.cpp)
bool world_cond(int root);
int room_entity_idx(int room_idx);                     // a catalogue room's MMRoom entity in this scene, or -1
RoomState* room_state_idx(int room_idx);               // a catalogue room's MMRoom in this scene, or null
// THE OBJECTIVES (mm_library.cpp; project/data/objectives.json): the current one (a catalogue index, -1 all done), its
// count now (books found or shelved, for "3 / 10"), and a step over them (quiet: no HUD note -- a save caught up on load).
// objective_serial counts completions; objective_last is the last one done (an index, -1 none)
int objective_current();
int objective_progress(int i);
int objectives_step(bool quiet);
int objective_serial();
int objective_last();

// AUDIO (mm_audio.cpp, docs/audio-events.md): the sim names a cue, the frame plays it. Presentation:
// nothing is read back. entity -1 (or a 2D cue) is heard everywhere.
enum SfxId : int {
    SFX_PICKUP = 0, SFX_PLACE_OK, SFX_PLACE_WRONG, SFX_OPEN, SFX_CLOSE, SFX_PAGE, SFX_KINDLE_LAMP, SFX_SNUFF,
    SFX_SPELL_KINDLE, SFX_SPELL_BECKON, SFX_SPELL_MEND, SFX_SPELL_OTHER, SFX_CURSE, SFX_BOON, SFX_UNLOCK, SFX_DOOR,
    SFX_TEJA, SFX_MUSING, SFX_PUZZLE, SFX_DISCOVER, SFX_COT, SFX_POSSESS, SFX_RELEASE, SFX_SHELF, SFX_MUSING_STING,
    SFX_DAWN, SFX_SEASON, SFX_MYSTERY,
    SFX_PORTAL_OPEN, SFX_PORTAL_THROUGH, SFX_PORTAL_CLOSE,       // audio_cues.json "portals": the sequence through a door
    SFX_PET_PURR, SFX_PET_MEOW, SFX_PET_WAKE, SFX_PET_CHIRP,     // Novel (GDD §4.15)
    SFX_COUNT
};
void sfx(int id, int entity = -1, int delay_ms = 0);
void sfx_book(bool open, char form);               // a book opened or closed: a folio's is lower (logic/keepers_order.h FORM_*)
void sfx_event(const char* event_id, int entity = -1, int delay_ms = 0);   // audio's event by its id (a door class's)
// A loop event (audio_cues.json "loop": curse.active, possession.loop, ...) runs from its sfx_event until the event
// whose "stop" names it plays, or until audio_stop(its id, the same entity; -1 any).
void audio_stop(const char* event_id, int entity = -1);
// A HELD MIX STATE (audio_cues.json "mix_states": "reading" while the reading panel is open, "pause" while the
// pause card is up): on, its buses duck until it goes off. False for a state the data does not have.
bool audio_mix_state(const char* name, bool on);
// A puzzle solved: its props' sounds and its stinger (audio_cues.json rooms.<room>.puzzles), staggered.
// false when audio has nothing for this puzzle id: play the fallback (SFX_PUZZLE / SFX_MYSTERY).
bool audio_puzzle_solved(const char* puzzle_id, int entity = -1);
// PORTAL DOOR CLASSES (audio_cues.json portals.classes; art's door kinds): a door's class, "oak" by default
const char* door_class(const DoorState* d);
void audio_frame(int listener, float dt_ms);
void audio_scene_reset();                            // a catalogue condition against the world (-1: true)
// MMUse: the cot, a station, a word wheel (mm_hands.cpp). True when target was one.
bool use_object(PlayerState* p, int pe, int target);
void wheel_pose(int e, const UseState* u);           // a word wheel's turn from its face
// PORTAL DOORS (mm_hands.cpp): through a door to its other end. True when target was a door.
bool use_door(PlayerState* p, int pe, int target);
// the rooms behind this room's doors, fetched before the keeper gets there (mm_hands.cpp): presentation, each frame
void next_rooms_frame(int pe, double now_ms, int epoch, bool on);
// an item belongs to the room its holder is in (a dormant room's subtree takes it out of the world)
void item_to_room_of(int item, int body);
// PHYSICS RESIDENCY (docs/game-core.md): an item goes into its room BEFORE it is moved or shown there, never after
void item_to_room_at(int item, const Vec3fp& at);      // into the room at a point (a slot, a home pose)
bool same_room(int a, int b);                          // both in one room (not "in the world": a room nobody is in is too)
// IN THE WORLD: active, and not in a dormant room (engine regions freeze a sleeping room's
// subtree without deactivating it; game systems skip what is frozen, as the engine does)
bool in_world(int e);
// every component instance has its start-up caches (a room that has not woken since a load has
// not run its on_start): cheap when they all have, called at the top of each tick
void ensure_started();
// after a body has moved between rooms: what it holds goes to its hand, in its new room
void bring_held_along(PlayerState* p, int pe);
void set_at_feet(PlayerState* p, int pe, int item, int k);   // a loose thing let down by the body's feet, the k-th of a few
void place_in_slot_now(int pe, int item, int slot_e);   // a place into this slot, no walk and no reach (the slice's bulk shelving)
void notes_refresh(int item, int body);    // which margin notes show to this body now; musings and clues found
int musings_found_count();
int runs_overflowed();                     // slots the last tick's run table could not take (0: every run judged)
int library_pct_now();                     // the house so far: every room's places put right, in percent
bool upgrade_panel_set_open(bool on);      // tests: as U leaves it
bool upgrade_panel_open();                 // the upgrade panel (U) is open on this screen (presentation)
bool pause_card_open();                    // the pause card (Esc): presentation
bool any_menu_open();                      // anything that takes the keys or the pointer: the title, a card, a panel, the journal, a text field
// THE NARRATION (mm_voice.cpp; docs/narration.md): presentation, but for OP_HEARD
void voice_frame(float dt_ms, bool message_up);
void voice_scene_reset();
bool voice_speaking();                     // a line of the narration is being said
bool voice_on();                           // the player's switch (Settings; kept in the browser)
void voice_set_on(bool on);
bool voice_holds_turning();                // an ending's line is still to be said: the Turning holds its dark
void voice_set_enabled(bool on);           // tests: a native build has no speakers, and says nothing unless asked to
void voice_house_says(int sayer, uint32_t line_hash);   // OP_HEARD + HEARD_SAY, from the tick: body `sayer`'s page began that line
int voice_house_heard_count();             // tests: lines the house has heard (its host body's record)
const char* voice_state_text();            // tests: what it says, what waits, its clocks
void voice_debug_clock(float since_ms, float quiet_ms);
bool voice_debug_offer(const char* group, int item);
bool voice_at_place(const char* group);     // tests: the keeper is at this place now, as the narration reads it
int voice_places_found(const char** missing);   // tests: the rules' places with something to stand by in this scene
bool menu_holds_screen();                  // a menu or a panel holds the screen (not a page, the journal or a prompt)
int hold_kind(int item);       // how a thing that is no book is held (logic/hold.h HoldKind); 0 a book
int hold_stated(int item);     // the hold the item's own data gives it, 0 none
bool hold_ready(int kind);      // the hands have that hold (its socket, its clip); without it a thing keeps a book's
bool stacks_in_hands(int item);   // a book or a sheet: another book goes on top of it
void held_size(int item, float* thick_m, float* tall_m);   // the size a book is drawn at in the hands (tests)
bool title_open();                         // the title and main menu is up (presentation; once a page load)
// WHICH HUD THIS IS: changes when a scene is loaded (a save, a new run), whose HUD is the authored one again: what was set
// on its nodes as the game ran (which take the mouse, the rows and buttons made) is to be done again. The number of HUDs
// alone does not tell: a reloaded scene has one too, with the same node numbers, and no menu took a click after a load
int hud_stamp();
bool high_contrast();                      // Settings > High contrast (this player's own, kept in the browser)
bool dev_mode();                           // the debug keys answer (native builds; a browser with the pref mm.dev=1; never in an MM_PUBLIC_BUILD)
int title_sel();                           // its chosen row (0 Continue .. 6 Quit)
int title_card();                          // the difficulty card's chosen option (0 Easy .. 2 Hard), -1 shut
const char* title_load_failed();           // the last save asked from it did not load: why, in a word or two (nullptr: it did)
bool title_loading();                      // a save asked from it is on its way, or the room of a new game: the row pressed says so
int title_loading_row();                   // that row; -1 when it is not loading
int title_loading_percent();               // how much of the room is in, 0 to 99; -1 not known yet
bool title_credits();                      // the credits are open over it
bool title_notice();                       // the first-visit notice is up over it
int title_notice_button();                 // the notice's Continue (a UI node), -1 none
bool title_row_enabled(int row);           // a row that can be chosen now
// THE BOOK DROP'S HOPPER (the drop room): its lid is shut over what has come in, and opens at a press, for good
int  open_container(int e);                // `e` is (a part of) the open Book Drop hopper or the opened Glass Case: which; else -1
int  drop_hopper();                        // the hopper, or -1
bool drop_lid_shut(int e);                 // `e` is the hopper or its lid (or a part of either), and the lid is shut
bool drop_hopper_part(int e);              // `e` is the hopper, its lid, or a part of either
int  whole_of(int e);                      // the Glass Case, for a part of its lid (an object of its own); else `e`
void chair_drawer_tick(LibraryState* lib); // the reading chair's drawer, slid out once it has been opened
void glass_lid_tick(LibraryState* lib);    // the Glass Case's lid, thrown back once its puzzle opens it
void drop_lid_tick(LibraryState* lib);     // the swing, and its place after a load
bool controls_open();                      // Pause > Controls
// CO-OP BY ROOM CODE (mm_coop.cpp): the title's Join co-op panel and the pause card's host line (presentation)
// CO-OP OFFERED AT ALL (the public-build review): not on the public site until it has a signalling server and co-op command
// validation -- the title's Join row and the pause card's host line are hidden there, so no one meets a dead end
bool coop_offered();
bool coop_join_open();
void coop_join_set_open(bool on);
bool coop_join_frame(const bliss::InputSystem& in, bool back, bool* admitted);   // true while it has the keys
void coop_pause_frame(const bliss::InputSystem& in, bool card_open);
void moments_frame(float dt_ms);           // the endings' grade and the Turning's lamps (mm_moments.cpp; presentation)
int pause_card_sel();                      // its chosen button (0 Resume .. 3 Save and quit, 4 Export, 5 Import)
int pause_row_count();                     // 6 when the scene has the Export and Import rows (hud_ops.py), else 4
bool bag_panel_open();                     // the bag panel (B)
const char* item_bag_icon(const ItemDef& d, const ItemState& it);   // a thing's symbol: its curse's or boon's, else its kind's (mm_player.cpp)
const char* item_title_of(const ItemDef& d);                       // its name to a player, the turned one after a Turning (mm_hud.cpp)
int call_text_of(const ItemDef& d, const ItemState& it, char* out, int cap);   // what its spine says; "?" for a stratum not yet known
bool craft_panel_open();                   // the crafting panel (Y)
enum { MROW_NONE = 0, MROW_TITLE, MROW_TITLE_OPTION, MROW_PAUSE, MROW_CARD };
int hud_menu_row_at(int ui_node, int* row); // mm_hud.cpp: which menu row a UI node is (a title row, a card option, a pause button)
int hud_medallion_at(int ui_node);         // mm_hud.cpp: which HUD medallion a UI node is (0 Pause .. 5 Crafting), else -1
int row_frame_shown();                     // the row outline frame drawn now (presentation), -1 none
// THE SHELF GLOW (FP-5/7): a warm light inside the compartment of a set of slots, `radius` m; a key per user (n = 0: off)
constexpr int SHELF_GLOW_KEYS = 4;
constexpr int SHELF_GLOW_HOME = 0;                 // the held book's home (light_row)
constexpr int SHELF_GLOW_MARK = 1;                 // free for Mark Shelf
void shelf_glow(int key, const int* slots, int n, float radius, float gain = 1.f);   // gain: x the glow's own strength
int row_frame_kind(int slot);
void stack_pop_into_hands(PlayerState* p, int pe);   // the top of the hands' stack into empty hands (mm_hands.cpp)              // the outline frame a slot's row takes (o q f t s R L F: 0-7), -1 none
void clock_progress();                     // a step of work: moves the clock when it runs on work
int time_of_day_milli();
// the run record for classifying a speedrun
RunRecord run_record();
// the facts an item's text teaches, its implicit place fact first; returns the count
int item_facts(int cat_item, uint32_t* out, int cap);
// the run: a seeded mess, the timer, splits
void run_begin(int seed, bool ngplus, bool set_seed = false);
void run_finish(uint32_t ending = 0);

// ---- simulacra and peers (mm_player.cpp, mm_peers.cpp) ----------------------------------------
int simulacrum_join(int slot);                       // a body for this peer slot, host curses split into it; -1
void simulacrum_leave(int slot);
void object_shown_set(int e, bool on);               // a puzzle's activate / deactivate effect on an object (tests drive it)                     // its curses merge back into the host, the body goes
int body_for_slot(int slot);
void copies_restore();                         // after a load, at its first tick: each saved copy's peer and is_host from copy_slot
void quick_save_now();                          // the host's quick save to mm/quick.sav (+ mm/quick.scene)
void quick_save_key();                            // the 5 key, anywhere: saves, or says why it cannot
void quick_load_key();                            // the 9 key, anywhere: the developer's load; a player is told where it is
const char* hands_debug_line();                   // the hands' own state line (the browser's mm_debug_hands_text)
int quick_save_version_now();                     // mm/quick.ver as a version (logic/save_version.h; 0 none)
const char* quick_load_refused();                 // why quick_load would refuse the save (nullptr: it loads)
int quick_save_bytes(const unsigned char** data); // mm/quick.sav read whole (sized to it), as quick_load reads it: its bytes, 0 none
void absent_copies_leave();                    // the first tick after a load out of a session: a saved copy leaves                         // the active MMPlayer driven by that slot, -1
int net_local_slot();                                // this peer's slot (0 solo, or before the engine has sessions)
bool net_is_host();
int net_present_count();                   // peers in the session as of this tick (1 alone)

// ---- hands (mm_hands.cpp) --------------------------------------------------------------------
void hands_cmd(int op, int player, int a, int b, int c, int d);
void hands_motion(PlayerState* p, int pe);           // drive the held item this tick
void hands_tick(PlayerState* p, int pe);             // Forbidden: too hot
bool hands_take(PlayerState* p, int pe, int item, bool ignore_reach);   // into the hands (Beckon: from afar)
bool hands_shelve(int pe, int item, int slot);       // into a slot from anywhere (Recall)
// FP-11 (the playtest, 2026-12-13: an oversize book was offered and shelved on a row too short for it): does the item
// fit the slot's clear space -- its height, width and depth? A slot without authored sizes (0) takes anything. The aim,
// the home marker, the row glow and the shelving all ask it: a book that does not fit is never offered, never placed
bool slot_fits(int slot, int item);
bool book_fit_size(int item, i32* h, i32* d, i32* w);   // a book's height, depth and thickness, mm, by its mesh (the shelves' table); false: not one
bool book_fit_size(int item, i32* h, i32* d, i32* w);   // its height, depth and thickness, mm (false: not measured)
// the holder lets go (keeps the item where it is); into_bag: into the holder's bag, which counts as held (design ruling,
// 2026-11-27): its curses go on working on that body
void item_release_from(int item, int player, bool into_bag = false);
bool item_can_bag(int item, int pe);                  // false: a recursive book, not yet handled or warded  // out of the bag at the carrier's feet (its curses there end)
void item_quiet(int item, int ticks);                // Ward / Settle: its curse lets go of every body, and sleeps
void body_spells_tick(PlayerState* p, int pe);      // spells that last (Hoist)
void possession_tick(PlayerState* p, int pe);       // a curse that drives the body (before it walks)
void possession_end(PlayerState* p, bool say);       // the fit lets go (the possession itself goes on)
bool possessed_by(const PlayerState* p, int item);
void hands_take(int pe, int item);
void pet_wake_carried(int species);                  // NG+: Novel awake from the start, its kind (OP_CARRY 10)                  // into a body's empty hands, wherever it lies (the sim's own)
PlaceOutcome place_outcome(const PlayerState* p, int item, int slot_e, bool* returns = nullptr);   // what shelving it there would come to
int slot_colour(const PlayerState* p, int item, int slot_e);   // the colour the aimed slot takes: a PlaceOutcome, -1 none
int slot_colour_shown();                                       // and the one drawn now
const char* slot_colours_taught();                             // the teaching's sentence on the colours, "" while none is drawn (Hard)
int shelf_home_slot(int item);                       // a book's own slot (its run, its rank in the Keeper's Order), -1
int shelf_home_slot_one(int item);                   // the same, asked for this one book alone (the slice's cross-check)
void shelf_home_slots_all(std::vector<int>& out, int only_room = -1);   // every item instance's shelf_home_slot, one pass
// SAVES THAT LOAD IN EVERY LATER BUILD (mm_save_compat.cpp): after a load is applied, the migrations from its version up
// to this build's and the reconciliation with this build's house; what each did
struct SaveLoadReport { int from = 0, hashes_renamed = 0, slots_emptied = 0, rehomed = 0, loosened = 0, hands_cleared = 0, reseated = 0, objectives_caught_up = 0, reshelved = 0, shelved_before = 0, shelved_after = 0, correct_before = 0, correct_after = 0; bool layout_changed = false; };
SaveLoadReport save_after_load(int file_version);
// THINGS NOBODY COULD GET AT (mm_save_compat.cpp): those the scene lays behind a case, past a wall or on a landing no stair
// climbs to are brought to a place a keeper walks, if they still lie where they were laid. At a game's start and after a load
int  lay_boards();                         // after a load: thin things an older scene left standing on an edge, laid flat
int  follow_moved_furniture();             // after a load: what lay on a piece moved since goes with it; a keeper standing where it is now steps clear
int off_old_landing();                   // a keeper saved on the Reading Room's old 6 m landing, at the gallery door
bool step_clear(int body);                // a body that does not fit where it stands, put at the nearest place it does (true: it moved)
int  reseat_wheels();                      // after a load: a turned wheel whose stand has moved since, put where it is now
int  bring_out_strays();
// THE OLD SHUFFLE'S THROWN THINGS (mm_library.cpp): where the scene lays each loose thing is remembered as a game starts; a
// seeded run from before the shuffle kept within reach has what it moved marked on loading, and what is out of reach sent home
void remember_authored();
int  mark_thrown();
i32 save_layout_hash();                               // the house's shelf slots as this build lays them (key, rule, place)
void save_reconcile(SaveLoadReport& r);
void item_flags_changed();     // an item's shelved flag or catalogue entry changed (item_shelved's index is built again)
double home_pass_last_ms();     // the game's last whole-house home pass, ms (-1: not yet)
int home_pass_count();
                                                    // (only_room >= 0: that room's runs only, named places left -1: the slice)
void lamp_name(int e, char* out, size_t n);         // "the desk lamp" (an owner's lamp as named)
void consumable_name(const char* id, char* out, size_t n);   // writing's name in lower case: "lamp oil"
float footstep_level();                              // the footsteps' own level (settings menu; kept in the browser)
void footstep_set_level(float level);
bool possession_safe_ground(const PlayerState* p, int pe);
// REPLAY FILES (mm_replay.cpp): a run's command stream, recorded from its scene load and played back
void replay_arm_record();                            // the next scene load is a run's: record it
void replay_stop_recording();                        // a quick load: the recorded world is gone
bool replay_on_cmd(int op, int e, int a, int b, int c, int d);   // the command hook asks; false drops it
void replay_scene_loaded();
void replay_motion();                                // the start of the game's motion pass
void replay_tick_end(unsigned long long tick);       // the end of the game's sim pass
void replay_frame();                                 // presentation: a finished run's replay to its file
bool replay_save(const char* path);
bool replay_play(const char* path, bool load_scene); // load_scene false: the caller loads it (tests)
bool replay_playing();
bool replay_recording();
int replay_recorded();                               // commands recorded so far
int replay_checkpoints();   // no episode starts on stairs, an edge, a page or a menu   // this body's possession curse comes from this item
bool body_carries(const PlayerState* p, const char* item_id);   // the item is in this body's bag
Vec3fp player_eye(const PlayerState* p, int pe);
void item_apply_curse_trigger(int item, int player, int trigger);   // CurseTrigger

// ---- Novel (mm_pet.cpp, GDD §4.15) -------------------------------------------------------------
void pet_on_start(int e, PetState* s);
void pet_sim_tick(u64 tick);                         // after the bodies have walked
const char* pet_fetch_log();                        // the fetch trace (mm_pet.cpp): what Novel chose, took and set down
int pet_entity();                                    // the scene's cat, -1
void pet_audio_frame();                              // presentation: Novel's paws and the fetched book's bump
bool pet_touch(PlayerState* p, int pe, int target);  // a grab on it: pet it (true when target was the cat)
// a trick (SE_NOVEL, SE_FETCH, SE_NOSE, SE_MOUSE, SE_CHANGE) cast by a body: true when it happened (and paid)
bool pet_cast(PlayerState* p, int pe, const SpellDef& spell, const SpellParams& pr, int target);
const char* pet_clip(int e);                         // the clip the cat's state asks for now (tests; presentation)
void pet_on_sleep();                                 // the keeper slept: what the cat did
void pet_on_waking();                                // ...and woke: a line by the hour, the season and the cat
void daylight_tick();                                // a "Window Daylight" light follows the clock (mm_library.cpp)
// THE TITLE'S NEW GAME PLUS (the public-build review): chosen, the quick save loads (false: refused, and said why); once it has
// landed, NG+ begins from it if its run has finished (1: asked for, carrying the save's keeper), else it says so and
// changes nothing (0); -1 when no such load was waited on. _arm: the choice without the load (tests lay the save themselves)
bool run_finished(const LibraryState* lb);              // an ending tried, a Turning, or the run's end
bool title_ngplus_choose();
void title_ngplus_arm();
int  title_ngplus_landed(double now_ms);
bool run_pending_carries_exemplar();                    // tests: the run asked for carries the exemplar's knowledge, spells, bag
bool run_ngplus_pending();                           // the host has asked for NG+ (the Turning) and the scene not yet reloaded
int run_pending_turned();                            // ...and the ending it carries into the bridge (OP_CARRY 7)
void run_pending_drop();                             // tests: set a requested run aside
void pet_follow_through(int body);                   // the body went through a door: its followers come beside it
// A CHOICE (UK_CHOICE, the bedroom's quilt ...): show the option its face says (mm_hands.cpp)
void choice_show(int e, const UseState* u);
const char* choice_option(int e, const UseState* u, char* out, int cap);   // "Indigo"

// ---- messages: what the sim tells the HUD (presentation; never read back by the sim) ------------
enum MsgKind : int { MSG_INFO = 0, MSG_CURSE, MSG_BOON, MSG_PUZZLE, MSG_WARN, MSG_GAIN,
                     MSG_IN_MENU = 64 /* with a kind: what a full-screen menu shows by itself (a pair composed, an upgrade, refining, the bag). With one up it is not said */ };
// the KIND of a message says its look (mm_play_text.cpp): MSG_GAIN found, MSG_INFO noted, MSG_PUZZLE story, MSG_WARN and MSG_CURSE a warning,
// MSG_BOON a boon found. Its text may open with "\x01<icon id>\x02", and a second line follows a line end
void message(int kind, const char* fmt, ...);
void data_fault(const char* fmt, ...);              // wrong data: the console, never the screen
// writing's line by key (catalog messages), else the fallback; its one {token} (e.g. "{n}", "{book}") filled with value
void say(int kind, const char* key, const char* fallback, const char* token = nullptr, const char* value = nullptr);
const char* text_of(char* out, size_t n, const char* key, const char* fallback, std::initializer_list<const char*> kv = {});
void say_kv(int kind, const char* key, const char* fallback, std::initializer_list<const char*> kv);
int message_serial();                                // bumps on every message
const char* message_text(int back, int* kind);       // back = 0 the newest

// THE FIRST FRAMES, BY PHASE (mm_components.cpp): open from each new scene to the end of its first sim ticks
enum BootPhase {
    BP_CATALOG, BP_SCENE_NEW, BP_START_PLAYER, BP_START_ITEM, BP_START_SLOT, BP_SLOT_RULE, BP_SLOT_ROOM, BP_SLOT_GRID_BUILD,
    BP_SLOT_GRID_FIND, BP_SLOT_PLACE, BP_START_ROOM, BP_START_LAMP, BP_START_REVEAL, BP_START_USE, BP_START_DOOR, BP_START_PET,
    BP_MOTION, BP_ENSURE_STARTED, BP_LIBRARY, BP_LAYOUT_HASH, BP_LAY_OUT_MESS, BP_SIM_OTHER, BP_HUD, BP_HOME_PASS, BP_ITEM_SHELVED, BP_SHELVED_INDEX, BP_COUNT
};
bool boot_window_open();
void boot_phase_add(int phase, double ms);
struct BootScope {                                   // times its scope into a phase while the window is open
    int phase;
    double t0;
    explicit BootScope(int p);
    void end();
    ~BootScope();
};
const char* boot_phases_text();
// a lap by name in the window (a function by section: library_sim_tick's MM_LAP zones, hud_frame's); "~name" in the line
void boot_lap_add(const char* name, double ms);
double boot_clock_ms();
struct BootLap {
    double t;
    BootLap() : t(boot_window_open() ? boot_clock_ms() : -1) {}
    void mark(const char* name) {
        if (!boot_window_open()) return;
        const double n = boot_clock_ms();
        if (t >= 0) boot_lap_add(name, n - t);
        t = n;
    }
};                      // the last window's line ("" before any)

} // namespace mm
