// TIME, THE BAG, AND THE RUN RECORD (docs/GDD.md §4.14, §4.4, §4.13 — ruled).
//
// TIME: days and seasons advance with progress — sim ticks, never the wall clock, so a seeded
// run is reproducible. The clock runs with play, and restoring a room jumps it to the next
// dawn (a night's work done). A season is some days; a year is four seasons. Seasonal books,
// visitors and puzzles read the season; lighting reads the time of day. No fail state: a missed
// season comes round again.
//
// THE BAG OF HOLDING: early and small (4 slots by room 3, slow growth); books and small items,
// never furniture (a "bulky" item). Per body: each body has its own (co-op: nothing shared).
//
// THE RUN RECORD: what classifies a speedrun at launch — Any%, All Books (100% catalogued),
// All Rooms and per-ending, each split by the lowest difficulty used and set vs random seed.
#pragma once

#include <cstdint>

namespace mm {

// ---- the clock -----------------------------------------------------------------------------
enum Season : int32_t { SPRING = 0, SUMMER, AUTUMN, WINTER };
const char* season_name(int s);      // for the player: "Spring" (the HUD's almanac)
const char* season_key(int s);       // for data and names: "spring" (season.<key> events, "Tone ruined <key>"), "?" out of range
bool season_parse(const char* s, int* out);

struct ClockRules {
    int32_t day_ticks = 12000;        // a day of play in 10 Hz ticks (tenths of a second): 20 minutes; the game scales it
    int32_t days_per_season = 7;
    int32_t dawn_milli = 250;         // where in the day dawn falls (06:00)
    int32_t start_day = 0;            // the calendar day the game opens on, counted from spring's first
                                      // (writing/seasons.md, ruled: late autumn)
    int32_t step_ticks = 0;           // 0: the clock runs with play; else it moves only with work, this
                                      // much per step (data "steps_per_day"; writing/seasons.md)
};
struct ClockNow {
    int32_t day = 0;                  // days since the first dawn (the game's own day count)
    int32_t day_of_season = 0;        // 0 .. days_per_season - 1
    int32_t season = SPRING;
    int32_t year = 0;
    int32_t time_milli = 0;           // 0..999 through the day, from midnight
    int32_t hour = 0, minute = 0;
};
// The clock starts at the first dawn (clock_start) and counts ticks from there; the calendar it
// reads is offset by ClockRules::start_day (the game opens in late autumn).
int64_t clock_start(const ClockRules& r);
ClockNow clock_now(const ClockRules& r, int64_t clock_ticks);
// Progress: the clock jumps to the NEXT dawn (never backwards).
int64_t clock_next_dawn(const ClockRules& r, int64_t clock_ticks);
// A sleep of `hours` (the keeper's bed: eight): the clock that many hours on. Whether a dawn falls in
// (from, to]: the dawn's sting, the seasonal things that arrive with a day.
int64_t clock_after_hours(const ClockRules& r, int64_t clock_ticks, int hours);
bool clock_dawn_between(const ClockRules& r, int64_t from, int64_t to);

// ---- the bag of holding (a body's columns) ----------------------------------------------------
struct BagView {
    int32_t* items;                   // entity ids (SERIALIZED_REF); -1 empty
    int cap;                          // the array's size
    int32_t* slots;                   // how many are unlocked (0 = no bag yet)
};
int bag_count(const BagView& b);
bool bag_has_room(const BagView& b);
bool bag_put(BagView& b, int32_t item);             // false when no bag, full, or already in
int32_t bag_take(BagView& b, int index);             // the item, -1; the bag closes up the gap
int32_t bag_last(const BagView& b);                  // the most recently put, -1
void bag_grow(BagView& b, int32_t slots);           // unlock/grow to at least `slots` (never shrinks)
// COLLATION: a leaving fair copy's bag empties into the exemplar's while there is room; what
// does not fit is returned in `overflow` (the game sets it down at the exemplar's feet).
int bag_collate(BagView& into, BagView& from, int32_t* overflow, int cap);

// ---- the run record ---------------------------------------------------------------------------
struct RunRecord {
    uint32_t seed = 0;
    bool set_seed = false;            // a set-seed category (everyone the same library) vs random
    int32_t lowest_difficulty = 1;
    bool ngplus = false;
    int32_t books_total = 0, books_catalogued = 0;
    int32_t rooms_total = 0, rooms_restored = 0;
    uint32_t ending = 0;              // which ending (its id hash), 0 none yet
    int32_t musings_found = 0, musings_total = 0;   // the beloved keeper's musings (GDD §6.1)
    int64_t ticks = 0;
    bool finished = false;
};
enum : uint32_t { CAT_ANY = 1, CAT_ALL_BOOKS = 2, CAT_ALL_ROOMS = 4, CAT_ENDING = 8 };
uint32_t run_categories(const RunRecord& r);
// "All Books · Normal · set seed · NG+" for one category bit
int run_category_label(const RunRecord& r, uint32_t cat, const char* ending_name, char* out, int cap);

} // namespace mm
