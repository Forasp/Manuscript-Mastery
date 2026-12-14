// KNOWLEDGE, DIFFICULTY AND RUNS (docs/GDD.md §4.12, §4.13 — ruled).
//
// DIFFICULTY CHANGES HINTS ONLY. Every hintable piece of information is a FACT with an id
// ("order:tell-divergent", "place:<book id>", "<room>:<puzzle step>"). Books declare the facts
// they TEACH; puzzles, placements, curse remedies and recipes declare the facts that HINT them.
//
//   Easy    every hint is available
//   Normal  a hint is available once a book teaching one of its facts has been read
//   Hard    no hints
//
// Two records, kept apart on purpose (ruled):
//   KNOWN    what was read. Reading records a book's facts at every difficulty. This is what
//            Normal's hints ask, and what carries into NG+.
//   JOURNAL  the Commonplace Book. Easy and Normal write a book's facts into it on reading;
//            on Hard it starts blank and records only the passages the player PINS.
// Difficulty switches freely, both ways; the save keeps the LOWEST difficulty ever used.
//
// Both records are sets of fact-id hashes in fixed arrays, so they live in component state
// (saved, hashed, carried to every peer in a join) and survive the data gaining or reordering
// facts. KnowledgeView points at a component's columns.
#pragma once

#include <cstdint>

namespace mm {

struct Catalog;

enum Difficulty : int32_t { DIFF_EASY = 0, DIFF_NORMAL = 1, DIFF_HARD = 2 };
const char* difficulty_name(int d);

enum FactKind : uint8_t { FK_PLACEMENT = 0, FK_STRATUM_TELL, FK_PUZZLE, FK_CURSE_REMEDY, FK_RECIPE, FK_OTHER };
bool fact_kind_parse(const char* s, FactKind* out);

uint32_t fact_hash(const char* id);    // FNV-1a, never 0

struct KnowledgeView {
    int32_t* known; int known_cap;
    int32_t* journal; int journal_cap;
};
bool knowledge_knows(const KnowledgeView& k, uint32_t fact);
bool knowledge_in_journal(const KnowledgeView& k, uint32_t fact);
// Reading: record `facts` as known; on Easy/Normal also write them into the journal.
// Returns how many were new to KNOWN. (Full sets drop the extra and say so by returning less.)
int knowledge_read(KnowledgeView& k, const uint32_t* facts, int n, int difficulty);
// Hard's own notes: pin one passage (fact) into the journal. Any difficulty may pin.
bool knowledge_pin(KnowledgeView& k, uint32_t fact);
int knowledge_count(const int32_t* set, int cap);

// THE HINT QUERY: which of `facts` (the facts that would hint something) may be shown?
// Returns its index in `facts`, or -1 for no hint. Easy: the first; Normal: the first known;
// Hard: never.
int hint_pick(const KnowledgeView& k, const uint32_t* facts, int n, int difficulty);

// Difficulty state as a save keeps it.
struct DifficultyState { int32_t current = DIFF_NORMAL; int32_t lowest = DIFF_NORMAL; };
void difficulty_set(DifficultyState& s, int d);      // any time, either way; lowest = min

// ---- runs (NG+, speedruns) -------------------------------------------------------------------
// What NG+ carries (ruled): knowledge (known facts and the journal), spells/abilities, the bag
// of holding. NOT currency or renown. A run's difficulty record starts fresh at the difficulty
// it begins on.
struct CarryState {
    int32_t* known; int known_cap;
    int32_t* journal; int journal_cap;
    int32_t* abilities; int abilities_cap;
    int32_t* bag;                    // 1 = has the bag of holding
    int32_t* ledger; int ledger_keys;
};
void ngplus_carry(const CarryState& from, CarryState& to);

// THE TIMER counts SIM TICKS, never wall time: frames without ticks (loading, a held sim) do not
// count, and a run replays to the same splits. Splits are recorded once per room (by its id
// hash) when it is first fully restored, and a final one at the ending.
struct SplitView { int32_t* room; int32_t* tick; int cap; };
bool split_record(SplitView& s, uint32_t room_hash, int32_t tick);   // false if already recorded or full
int32_t split_of(const SplitView& s, uint32_t room_hash);           // -1 none
// "mm:ss.t" for a tick count at `hz`
int run_time_format(int64_t ticks, int hz, char* out, int cap);

// ---- seeded mess -----------------------------------------------------------------------------
// A run's mess is generated from its SEED through the deterministic sim (GDD §4.13). One
// stream per room: the room's id hash mixed into the seed, so adding a room does not reshuffle
// the others. Positions are milli units inside the room's scatter box.
struct MessRng { uint64_t state, inc; };
void mess_seed(MessRng& r, uint32_t run_seed, uint32_t room_hash);
uint32_t mess_next(MessRng& r);
int32_t mess_range(MessRng& r, int32_t lo, int32_t hi);     // inclusive, uniform enough for a scatter

// ---- the coverage rule (content QA) ------------------------------------------------------------
// Every fact that a puzzle, a placement, a curse remedy or a recipe depends on must be taught by
// at least one book whose room opens no later than the room where the fact is NEEDED (room
// order = data order). Returns the number of problems; writes up to `cap` lines into `report`
// (each up to 160 chars). The finer rule (a book locked inside the puzzle it teaches) is the
// continuity pass's (facts' `not_from`).
int coverage_check(const Catalog& cat, char (*report)[160], int cap);

// ---- the edge hint (design ruling, playtest 2026-11-27b) -------------------------------------------------
// While a book is held, on Easy and Medium (never Hard), a subtle cue at the edge of the screen nearest its shelf
// when the shelf is out of view. right_deg: the shelf's bearing to the right of the view's line (-180..180); up_deg:
// its elevation above it. Behind, the nearer side. EDGE_NONE in view, or on Hard.
enum EdgeHint : int32_t { EDGE_NONE = 0, EDGE_LEFT = 1, EDGE_RIGHT = 2, EDGE_UP = 3, EDGE_DOWN = 4 };
EdgeHint edge_hint(float right_deg, float up_deg, int32_t difficulty, float half_fov_x = 40.f, float half_fov_y = 28.f);

} // namespace mm
