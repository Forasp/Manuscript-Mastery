// THE CONDITION GRAPH (PLAN §4.8): what puzzles, room unlocks and silent reveals are made of.
//
// A condition is a small tree authored in JSON, over slots, items, lights and room state:
//
//   {"all": [ {"run": "alchemy_shelf", "is": "complete"},
//             {"light": "Reading Lamp", "is": "on"},
//             {"not": {"slot": "Plinth", "is": "empty"}} ]}
//
// Leaves name things by STRING (an object's name in the scene, a run id, a room id, a puzzle
// id, a ledger key); the strings are interned into a NameTable and the host answers questions
// about them through Facts. So the graph knows nothing about the engine and is tested with a
// fake world (tests/test_logic.cpp), and a designer adds a puzzle without new C++.
#pragma once

#include <cstdint>

namespace mm {

struct JDoc;
struct JVal;
struct LedgerNames;

// ---- interned names --------------------------------------------------------------------------
struct NameTable {
    // (an open-addressed index beside the names, boot-time's profile 2026-11-28: interning N names was N^2/2 strncmp's,
    //  about 40 ms of a cold boot; the insertion order, so every index, is unchanged on every peer)
    // (1,000+ volumes a room, design ruling 2026-11-28: ~35k item names besides the house's own: 65,536, an int32 index)
    // LEN 80 (was 48, the lead 2026-12-07: writing's volume ids run to 62 -- "letters-of-a-leipzig-publisher-and-an-antwerp-
    // bookseller-1.v10" -- and a name is compared over LEN-1 bytes, so 2,088 volumes in 113 runs of one work shared one name
    // id with their siblings; flags add a prefix: "unveiled:<id>" runs to 71). `truncated` counts names cut to fit
    static constexpr int CAP = 65536, LEN = 80, SLOTS = 131072;   // SLOTS: a power of two, >= 2 * CAP
    char names[CAP][LEN] = {};
    int32_t slot[SLOTS] = {};            // name index + 1; 0 = empty
    int count = 0;
    int truncated = 0;                   // names interned that did not fit LEN-1 (mm_tests: none in the shipped data)
    int intern(const char* s);           // -1 when full or empty
    int find(const char* s) const;       // -1 when absent
    void clear();                        // count 0 and the index empty (what a reload does)
    const char* at(int i) const { return (i >= 0 && i < count) ? names[i] : ""; }
};

enum CondOp : uint8_t {
    C_TRUE = 0, C_FALSE,
    C_ALL, C_ANY, C_NOT, C_COUNT,         // COUNT: at least `a` of the children
    C_SLOT,            // a = slot name, b = SlotQuery
    C_ITEM_IN,         // a = item id, b = slot name
    C_RUN,             // a = run id, b = RUN_* bits required
    C_LIGHT,           // a = lamp name, b = 1 on / 0 off
    C_ROOM_RESTORED,   // a = room id, b = percent
    C_ROOM_UNLOCKED,   // a = room id
    C_PUZZLE,          // a = puzzle id
    C_FLAG,            // a = flag name
    C_LEDGER,          // a = ledger key, b = at least
    C_HOLDING,         // a = item id (anyone holding it)
    C_READ,            // a = item id (read/opened at least once)
    C_SEASON,          // a = Season (logic/calendar.h)
    C_DAY,             // a = at least this many days since the first dawn
    C_HOUR,            // a..b = the hour is in [a, b) (wrapping past midnight when a > b)
    C_KNOWS,           // a = fact_hash of an ability, spell, spell part or fact: some body knows it
    C_SHELVED,         // a = item id: it has been shelved correctly at least once
    C_MUSINGS,         // a = at least this many musings found; -1 = every one (GDD §6.1)
    C_ALL_ROOMS,       // every room with slots fully restored
    C_ENDING,          // a = an ending's id hash, or 0 for any ending reached
    C_BEAM,            // a = window object, b = target object; kids[first_kid..+5] = BeamParams
    C_WHEELS,          // a = a word-wheel group (name): every wheel in it shows its answer face
    C_LIBRARY,         // the library complete (writing #14): every room of the index at 100 %, the Lodestone Stack too
    C_LIBRARY_PCT,     // a = a percent: the whole house so far, at least that restored (design ruling, 2026-11-27: later doors
                       //   gate on the library's overall completion, not only the room they join)
    C_RUNG,            // a = a bell group (name), b = length; kids[first_kid..+b] = the bells, oldest first: the group's
                       //   last b rings were exactly these (the Music Room's peal)
    // THE OBJECTIVES (design ruling, 2026-12-13: project/data/objectives.json): what a keeper has done, counted across the house
    C_ROOM_SEEN,       // a = room id: some body has stood in it ({"room": id, "is": "seen"})
    C_BOOKS_FOUND,     // a = at least this many books taken up at least once ({"books_found": n})
    C_BOOKS_SHELVED,   // a = at least this many books shelved correctly at least once ({"books_shelved": n})
    C_DOOR_OPEN,       // a = door id (name): its lock holds, the way through is open ({"door": id, "is": "open"})
};
enum SlotQuery : uint8_t { SQ_EMPTY = 0, SQ_FILLED, SQ_CORRECT, SQ_WRONG };

// What the world answers. Every name is a NameTable index.
struct Facts {
    virtual ~Facts() = default;
    virtual int  slot_state(int slot) const = 0;        // SlotStatus (slots.h): 0 empty 1 correct 2 wrong 3 misordered, -1 no such slot
    virtual bool item_in_slot(int item, int slot) const = 0;
    virtual int  run_state(int run) const = 0;          // RUN_* bits (keepers_order.h)
    virtual bool light_on(int lamp) const = 0;
    virtual int  room_restoration(int room) const = 0;  // percent 0..100
    virtual bool room_unlocked(int room) const = 0;
    virtual bool puzzle_solved(int puzzle) const = 0;
    virtual bool flag(int name) const = 0;
    virtual int32_t ledger(int key) const = 0;
    virtual bool holding(int item) const = 0;
    virtual bool item_read(int item) const = 0;
    virtual int  season() const { return 0; }
    virtual int  day() const { return 0; }
    virtual int  hour() const { return 12; }
    virtual bool knows(uint32_t) const { return false; }
    virtual bool item_shelved(int) const { return false; }
    virtual bool wheels_set(int) const { return false; }
    virtual bool library_complete() const { return false; }
    virtual int  library_pct() const { return 0; }        // every room of the index: its places put right, in percent
    // the group's most recent rings, oldest first, at most cap; returns how many
    virtual int  rung_tail(int, int32_t*, int) const { return 0; }
    virtual int  musings_found() const { return 0; }
    virtual int  musings_total() const { return 0; }
    virtual bool all_rooms_restored() const { return false; }
    virtual bool room_seen(int) const { return false; }
    virtual int  books_found() const { return 0; }
    virtual int  books_shelved() const { return 0; }
    virtual bool door_open(int) const { return false; }
    virtual uint32_t ending() const { return 0; }
    // THE BEAM (a dusk-beam puzzle, decided in the sim from clock and geometry, never pixels):
    // between the hours, sunlight comes through `window` along its forward axis, swept across
    // `sweep_deg` through the band; is `target` inside it (within reach, half the width aside)?
    struct BeamParams { int32_t milli_hour_from, milli_hour_to, reach_mm, width_mm, sweep_deg; };
    virtual bool beam(int, int, const BeamParams&) const { return false; }
};

struct CondNode {
    CondOp op = C_TRUE;
    int32_t a = 0, b = 0;
    int32_t first_kid = -1;    // into CondPool::kids
    int32_t kid_count = 0;
};

struct CondPool {
    static constexpr int NODE_CAP = 8192, KID_CAP = 16384;
    CondNode nodes[NODE_CAP];
    int32_t kids[KID_CAP] = {};
    int node_count = 0, kid_count = 0;
};

// Compile a JSON condition into the pool. Returns the root node index, or -1 with `err` set
// (a fixed buffer of at least 128 chars). A missing condition (nullptr) compiles to TRUE.
int cond_compile(CondPool& pool, NameTable& names, const LedgerNames& ledger,
                 const JDoc& doc, const JVal* v, char* err);
bool cond_eval(const CondPool& pool, int root, const Facts& f);

} // namespace mm
