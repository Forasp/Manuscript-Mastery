// CURSES AND BOONS (PLAN §4.3) and the per-body curse state the simulacra need (§4.9).
//
// A curse or boon DEFINITION is data (curses.json): what it does (kind), what sets it off
// (trigger), how long it lasts and how strong it is. An ITEM carries at most one curse and one
// boon by id. When a trigger fires, the effect lands either on the ITEM itself (it flees, it
// repels) or on the BODY handling it (it is heavy to carry, the room goes dark around you).
//
// BODY STATE is per body (ruled): the host and each simulacrum have their own. It is three
// parallel arrays so a component can mark the source column SERIALIZED_REF (an object id) and
// the rest SERIALIZED: a CurseView points at them. Rules:
//   * split (a simulacrum is summoned): every curse on the host is copied into the new body;
//   * merge (a simulacrum leaves): its curses flow back into the host; a curse the host
//     already carries from the same source is not duplicated, it keeps the longer remainder.
#pragma once

#include <cstdint>

namespace mm {

enum CurseKind : uint8_t {
    CK_NONE = 0,
    // curses (friction)
    CK_FLEE,          // the item moves away from anyone who comes near (item effect)
    CK_HEAVY,         // carrying it slows its holder; it lags in the hand (body effect)
    CK_DARKEN,        // the room's lamps go dark for a while (body effect, room-wide)
    CK_REPEL,         // pushes other loose items away from itself (item effect)
    // boons
    CK_LIGHTEN,       // its holder moves faster and carries heavy things lightly (body effect)
    CK_LIGHT_ROOM,    // every lamp in its room is lit (instant room effect)
    // in the writing stream's vocabulary (writing/books/SCHEMA.md) but not built yet: the data
    // loads and is carried, the runtime does nothing with it (kind_name says which)
    CK_UNIMPLEMENTED,
    CK_GRANTS,        // a boon that grants an ability or a spell part (`ability`), on reading
    CK_POSSESS,       // the fourth Closed Stack (GDD §4.10): it periodically DRIVES its body (below)
    // rooms 4-8 (writing/books/SCHEMA.md)
    CK_SCATTER,       // opened: the loose things within `radius` are flung away from it (an instant)
    CK_ATTRACT,       // carried: loose books within `radius` are drawn toward it (item effect)
    CK_WHISPER,       // open or carried: books read within `radius` of it go soft and teach nothing
    CK_AUTO_SORT,     // shelved (a boon): sets up to `count` neighbours in its run into shelf order
    CK_EXTEND_REACH,  // carried (a boon): the hands and the spells reach a metre further (body effect)
    CK_REVEAL_SLOT,   // shelved (a boon): shows the object named `target` (writing's params.slot)
    CK_KIND_COUNT
};
enum CurseTrigger : uint8_t {
    TR_NONE = 0,
    TR_OPEN,          // reading/opening it
    TR_CARRY,         // while it is carried (ends when let go)
    TR_MISSHELVE,     // shelving it in a wrong slot
    TR_SHELVE,        // shelving it correctly (boons)
    TR_ALWAYS,        // active from the start until remedied (a book that flees on sight)
    TR_READ_COMPLETE, // reading it through (the writing schema's trigger; today = opening it)
};
enum CurseRemedy : uint8_t {
    RM_NONE = 0,      // runs its course (a duration) or lasts while its trigger holds
    RM_SHELVE,        // correct placement breaks it
    RM_WARD,          // a counter breaks it (a spell, or a thing carried in the bag: CurseDef::counter); there are no crafted wards
                      // (the director, 2026-12-26). "ward" and "mend" in the data read as this
};

struct CurseDef {
    char id[32] = {};
    CurseKind kind = CK_NONE;
    CurseTrigger trigger = TR_NONE;
    CurseRemedy remedy = RM_NONE;
    bool boon = false;
    int32_t duration_ticks = 0;   // body effects: 0 = while the trigger holds (carry) / until removed
    int32_t magnitude = 1000;     // milli: speed multiplier for heavy/lighten; push speed (m/s) for flee/repel
    int32_t radius = 0;           // milli-METRES, for flee/repel (the game scales to units)
    char text[320] = {};          // what the HUD says when it takes hold (96 cut writing's lines: the director's playtest 27d)
    char kind_name[24] = {};      // the data's own name for the kind ("flees", "auto-sort" ...)
    char ability[32] = {};        // CK_GRANTS: the ability, spell part or spell id it grants
    char parts[4][24] = {};       // CK_GRANTS: spell parts it grants as well (writing: params.parts)
    // CK_POSSESS: every `period` ticks a FIT of `fit` ticks takes the body: it walks and turns,
    // and does one of `acts` (POSSESS_* bits) each `every` ticks. magnitude = how hard it throws
    // (m/s); radius = how far it reaches for books (m). Writing designs the pacing.
    // Unset (0), the pacing is writing's (writing/bible/forbidden.md section 4): a 10 s grace, an
    // episode every 25-40 s (seeded) lasting 2-4 s and never more than 15% of the time, and the
    // act by how long the book has been held: LEAN (< 30 s: a few steps), WALK (< 90 s: walk,
    // then drop it or pick up one more), SEIZE (unshelve one placed book into a wrong slot nearby,
    // neatly, or toss something light). "actions" given: those, every `every` ticks instead.
    int32_t period = 0, fit = 0, every = 10, grace = 0;
    uint8_t acts = 0;
    bool phased = true;
    char toward[96] = {};         // an object it leans the keeper toward (a needle finding north)
    char counter[96] = {};        // "ends: counter:<item>": carried in the bag, the item stops it
    char target[96] = {};         // CK_REVEAL_SLOT: the object it shows (writing's params.slot)
    int32_t count = 6;            // CK_AUTO_SORT: how many neighbours it sets in order
    int32_t hints[4] = { -1, -1, -1, -1 };   // facts that hint its remedy (catalogue fact indices)
    int hint_count = 0;
};

bool curse_kind_parse(const char* s, CurseKind* out);
bool curse_trigger_parse(const char* s, CurseTrigger* out);
bool curse_remedy_parse(const char* s, CurseRemedy* out);
inline bool curse_is_body_effect(CurseKind k) {
    return k == CK_HEAVY || k == CK_DARKEN || k == CK_LIGHTEN || k == CK_POSSESS || k == CK_EXTEND_REACH;
}
enum : uint8_t { POSSESS_WALK = 1, POSSESS_GRAB = 2, POSSESS_DROP = 4, POSSESS_UNSHELVE = 8, POSSESS_THROW = 16 };
bool possess_act_parse(const char* s, uint8_t* bit);

enum : int { CURSE_SLOTS = 8 };
// A body's curse state, viewed over a component's three columns.
//   def[i]   = 1 + index into the definitions (0 = empty slot)
//   src[i]   = the object that caused it (an entity id; -1 none)
//   ticks[i] = ticks left; 0 = no time limit (lasts until removed)
struct CurseView {
    int32_t* def;
    int32_t* src;
    int32_t* ticks;
};

int curse_count(const CurseView& b);
// Add (or refresh: same def from the same source keeps the longer remainder). False when full.
bool curse_add(CurseView& b, int def_index, int32_t src, int32_t ticks);
// Remove every entry from this source (src >= 0), optionally only of one def (def_index >= 0).
int curse_remove_source(CurseView& b, int32_t src, int def_index = -1);
bool curse_has_kind(const CurseView& b, const CurseDef* defs, int ndefs, CurseKind k);
// One tick: timed entries count down and expire. Returns how many expired.
int curse_tick(CurseView& b);
// The holder's walk-speed multiplier, milli: heavy curses multiply in, lighten boons cancel
// heavy and add their own bonus. Never below 100 (cozy: a curse slows, it never stops you).
int32_t curse_speed_milli(const CurseView& b, const CurseDef* defs, int ndefs);
// SIMULACRA: copy the host's curses into a fresh body (split), and back (merge).
void curse_split(const CurseView& host, CurseView& sim);
void curse_merge(CurseView& host, CurseView& sim);   // sim is emptied

} // namespace mm
