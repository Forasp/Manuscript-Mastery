// THE KEEPER'S ORDER (docs/PLAN.md §4.11): call numbers, the shelving rules, slot order.
//
//   Stratum · Class.Division · Mark · Form        e.g.  II · 6.42 · ALX · f
//
// Pure logic: no engine, no floats, no allocation. Everything here is deterministic and
// unit-tested (tests/test_logic.cpp), because a slot's verdict feeds restoration, renown and
// puzzles, all of which are simulation.
#pragma once

#include <cstdint>

namespace mm {

enum : int8_t { STRATUM_0 = 0, STRATUM_I = 1, STRATUM_II = 2, STRATUM_III = 3, STRATUM_IV = 4 };

// Form letters. Octavo is the absence of a letter.
enum : char { FORM_OCTAVO = 0, FORM_QUARTO = 'q', FORM_FOLIO = 'f', FORM_SCROLL = 's',
              FORM_TABLET = 't', FORM_CODEX_CASE = 'c' };

struct CallNumber {
    int8_t stratum = 0;      // 0..4 (0 Attested, I Legendary, II Divergent, III Projected, IV Severed)
    int8_t klass = 0;        // 0..9
    int16_t division = 0;    // 0..99 (".42" -> 42, ".4" -> 40)
    char mark[4] = {};       // three letters, upper case
    char form = FORM_OCTAVO;
};

// Parse "II · 6.42 · ALX · f". Separators may be the middle dot (U+00B7), '|', '/', ';' or
// plain whitespace; the stratum is 0 or a Roman numeral I..IV; the form is optional. False
// (and *out untouched) for anything malformed. `err` gets a reason when given.
bool call_parse(const char* s, CallNumber* out, const char** err = nullptr);
// Canonical text: "II · 6.42 · ALX · f" (no form field for octavo). Returns chars written.
int call_format(const CallNumber& c, char* out, int cap);
// The same in ASCII ("II.6.42.ALX.f") for places that cannot draw the middle dot.
int call_format_ascii(const CallNumber& c, char* out, int cap);
const char* stratum_roman(int stratum);       // "0", "I", ... "IV"
const char* stratum_name(int stratum);        // "Attested", "Legendary", ...
const char* class_name(int klass);            // "Catalogues & Keys", ...

inline bool call_is_oversize(const CallNumber& c) {          // rule 2 forms
    return c.form == FORM_FOLIO || c.form == FORM_SCROLL || c.form == FORM_TABLET;
}
inline bool stratum_has_divergence(int stratum) { return stratum == STRATUM_II || stratum == STRATUM_III; }

// SLOT ORDER within a bay (rule 5): division, then divergence year (Strata II and III — earliest
// first; a book with no year sorts before one with), then mark, then volume. Stratum and class
// come first so the comparison is total across a mixed run (writing/books/SCHEMA.md sort key).
// <0, 0, >0.
// `has_div`/`div_year` are the book's divergence year (data, not part of the call number).
struct ShelfKey {
    CallNumber call;
    bool has_div = false;
    int32_t div_year = 0;
    int32_t set_index = 0;       // a volume in a set (v.3): after the mark, as real libraries do
};
int shelf_order_cmp(const ShelfKey& a, const ShelfKey& b);

// ---- where a book belongs (rules 1-4) ------------------------------------------------------
// The library's layout as the rules need it: which call numbers each room HOLDS (ranges of
// class.division, writing/rooms.md: "6.70-6.79"), which strata it shelves, and whether it is a
// Forbidden room. A room that holds whole classes has one range per class (k.00-k.99).
struct ShelfRange {
    int8_t klass = 0;
    int16_t div_lo = 0, div_hi = 99;
};
struct LayoutRoom {
    static constexpr int RANGE_CAP = 16;
    int32_t room = -1;           // the caller's room id (an index or a name id)
    ShelfRange ranges[RANGE_CAP];
    int nranges = 0;
    uint8_t strata_mask = 0x0F;  // bit s = stratum s shelves here (IV goes to Forbidden rooms anyway)
    bool forbidden = false;      // a Forbidden room (Stratum IV)
    int32_t special_store = -1;  // rule 2's special storage: the room (the caller's id) its scrolls and tablets go to
    bool holds(const CallNumber& c) const;
};
// Parse "6.70-6.79", "8.00-8.99" or a whole class "6". False when malformed.
bool shelf_range_parse(const char* s, ShelfRange* out);
// A range that may cross classes ("0.00-9.99": the epilogue wing holds a whole stratum): one
// ShelfRange per class touched. Returns how many it wrote, 0 when malformed or out of room.
int shelf_ranges_parse(const char* s, ShelfRange* out, int cap);
enum DestKind : uint8_t { DEST_UNKNOWN = 0, DEST_FORBIDDEN, DEST_OVERSIZE, DEST_SHELF };
// A bay: a stratum 0..4, or one of these
enum : int8_t { BAY_OVERSIZE = 10, BAY_FORBIDDEN = 11, BAY_ANY = -1 };
struct Destination {
    DestKind kind = DEST_UNKNOWN;
    int32_t room = -1;           // LayoutRoom::room, -1 when no room takes it
    int8_t bay = BAY_ANY;        // stratum bay, BAY_OVERSIZE or BAY_FORBIDDEN
};
// Rule 1: Stratum IV goes to the (first) Forbidden room, nothing else matters.
// Rule 2: forms f/s/t go to the oversize storage of the room their class picks; scrolls and
//         tablets (s/t) go to that room's special storage when it has one (the Tablet Vault).
// Rule 3: class (and division) picks the room: the first room whose ranges hold it and whose
//         strata include its stratum.
// Rule 4: stratum picks the bay.
Destination call_destination(const CallNumber& c, const LayoutRoom* rooms, int nrooms);
// Does room `room` (the caller's id) keep this call number: its own ranges hold it, or it is the
// special storage of a room whose ranges hold it and the call is a scroll or a tablet (rule 2)?
bool room_keeps(const LayoutRoom* rooms, int nrooms, int32_t room, const CallNumber& c);

// Parse a bay token: "0", "I".."IV", "oversize", "forbidden", "*" (any). False when bad.
bool bay_parse(const char* s, int8_t* out);

// ---- runs: a shelf's slots in order ------------------------------------------------------
// A RUN is an ordered row of slots (positions 0..n-1). `present[i]` says whether slot i holds a
// book and keys[i] is that book's key. A run is ORDERED when every occupied slot sorts at or
// after every occupied slot before it (gaps are allowed); COMPLETE when it is ordered, every
// slot is filled and every slot's book is in the right section (`section_ok[i]`).
enum : uint8_t { RUN_ORDERED = 1, RUN_FULL = 2, RUN_COMPLETE = 4 };
uint8_t run_state(const ShelfKey* keys, const bool* present, const bool* section_ok, int n);
// Is the book in slot i in order with its nearest occupied neighbours?
bool run_slot_in_order(const ShelfKey* keys, const bool* present, int n, int i);

} // namespace mm
