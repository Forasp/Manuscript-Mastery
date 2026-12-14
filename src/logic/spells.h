// SPELLS: DISCOVERED COMBINATIONS, AND EACH ONE'S UPGRADE TREE (docs/GDD.md §4.4, ruled).
//
// Spells are not bought from a list. The keeper learns PARTS from books and study rooms — a VERB
// (draw, lift, send ...) and an OBJECT or aspect (book, flame, dust ...) — and composes them.
// A pair the data names is a spell, and finding it is a discovery. Each spell (or ability) has
// its own UPGRADE TREE bought with currency (teja, or pamor for the major steps): an upgrade
// needs its prerequisites and overrides some of the spell's parameters (range, carry count,
// duration, cost).
//
// The grammar is data (project/data/spells.json, from writing/spells.md, ruled): a WORKING is a
// VERB + a MATTER. A pair the data names is a spell; finding one teaches its fact "spell:<id>"
// and pays its reward (more for the ones no book suggests, "found"); a "dud" pair answers with its
// own line; any other pair: "The house does not answer." This file is the pure half: who may compose what, what a spell
// costs and does at the upgrades bought, whether an upgrade can be bought. All of it works on
// hash sets (a body's parts, discovered spells, upgrades), so it lives in component state.
#pragma once

#include "ledger.h"

#include <cstdint>

namespace mm {

enum PartKind : uint8_t { PART_VERB = 0, PART_OBJECT = 1 };   // a matter is an object part

struct SpellPart {
    char id[32] = {};
    char name[96] = {};
    PartKind kind = PART_VERB;
    uint32_t hash = 0;
};

// What a spell does is the game's (mm_spells.cpp); the data picks one and its parameters.
enum SpellEffect : uint8_t { SE_NONE = 0, SE_BECKON, SE_LEVITATE, SE_RECALL, SE_KINDLE,
                             SE_MEND, SE_FASTEN, SE_GLEAM, SE_SIFT, SE_GATHER, SE_HOIST, SE_SETTLE,
                             SE_DOUSE, SE_UNVEIL, SE_WARD,
                             // NOVEL (GDD §4.15): the cat's own tree. "novel" calls it to you; the others are
                             // what its upgrades teach it; "change" is the late working that changes its kind
                             SE_NOVEL, SE_FETCH, SE_NOSE, SE_MOUSE, SE_CHANGE,
                             // THE SATCHEL (writing d3525626, rooms.md 3): not cast; its upgrades in U each add a slot (9-12)
                             SE_SATCHEL,
                             // MARK SHELF (design ruling, 2026-12-13): taught by the tenth book shelved; one shelf at a time is
                             // marked, and the books whose home it is glow near the keeper ("count": the glow's reach in
                             // metres; "major": the whole room)
                             SE_MARK };
bool spell_effect_parse(const char* s, SpellEffect* out);

// Parameters, all milli (lengths in milli-METRES, durations in ticks, counts plain x1000).
struct SpellParams {
    int32_t range = 6000;          // how far it reaches
    int32_t duration = 0;          // ticks it lasts (levitate)
    int32_t count = 1000;          // how many things at once
    int32_t speed = 1000;          // multiplier
    int32_t major = 0;             // 1 once the major (pamor) upgrade is bought: the qualitative change
    Amounts cost;                  // per cast
};

struct SpellUpgrade {
    char id[40] = {};
    char name[96] = {};
    uint32_t hash = 0;
    int32_t needs[3] = { -1, -1, -1 };    // upgrade indices within the spell
    Amounts cost;
    // the parameters it sets (a field set to -1 leaves the spell's value)
    int32_t range = -1, duration = -1, count = -1, speed = -1, major = -1;
    bool has_cast_cost = false;
    Amounts cast_cost;
    uint32_t teaches = 0;                 // fact_hash of a spell id buying it teaches (Novel's tricks), 0 none
};

struct SpellDef {
    char id[32] = {};
    char name[96] = {};
    uint32_t hash = 0;
    int32_t verb = -1, object = -1;          // part indices (both -1: an ABILITY, never composed: taught)
    SpellEffect effect = SE_NONE;
    SpellParams base;
    bool found = false;                      // no book suggests it: found only by experiment
    Amounts reward;                          // paid once, on discovery
    uint32_t fact = 0;                       // fact_hash("spell:<id>"): learned on discovery
    static constexpr int UPGRADE_CAP = 8;
    SpellUpgrade upgrades[UPGRADE_CAP];
    int upgrade_count = 0;
};

// A pair that is deliberately nothing, with its own answer (writing/spells.md: draw + name).
struct SpellDud {
    int32_t verb = -1, object = -1;
    char text[400] = {};
};

struct SpellBook {
    static constexpr int PART_CAP = 48, SPELL_CAP = 32, DUD_CAP = 8;
    SpellDud duds[DUD_CAP];
    int dud_count = 0;
    int find_dud(uint32_t verb, uint32_t object) const;     // -1
    SpellPart parts[PART_CAP];
    int part_count = 0;
    SpellDef spells[SPELL_CAP];
    int spell_count = 0;
    int find_part(const char* id) const;
    int find_part_hash(uint32_t h) const;
    int find_spell(const char* id) const;
    int find_spell_hash(uint32_t h) const;
};

// A body's sets (hash columns in its component state).
struct SpellView {
    int32_t* parts; int parts_cap;
    int32_t* spells; int spells_cap;
    int32_t* upgrades; int upgrades_cap;
};

bool spells_knows_part(const SpellView& v, uint32_t part);
bool spells_learn_part(SpellView& v, uint32_t part);        // false when known or full
bool spells_knows(const SpellView& v, uint32_t spell);
// COMPOSE: both parts must be known; a pair the book names is a spell. Returns the spell index
// and records it as discovered (new_out says whether it was new), or -1 for a pair that does
// nothing (or parts not known).
int spells_compose(const SpellBook& b, SpellView& v, uint32_t verb, uint32_t object, bool* new_out);
// A spell's parameters with the upgrades this body bought applied, in tree order.
SpellParams spells_params(const SpellDef& s, const SpellView& v);
enum UpgradeVerdict : uint8_t { UP_OK = 0, UP_UNKNOWN_SPELL, UP_OWNED, UP_NEEDS, UP_NO_SUCH };
UpgradeVerdict spells_can_upgrade(const SpellDef& s, const SpellView& v, int upgrade);
bool spells_record_upgrade(SpellView& v, const SpellUpgrade& u);
// COLLATION: a fair copy's parts, spells and upgrades fold into the exemplar's (a union).
void spells_collate(SpellView& into, const SpellView& from);

} // namespace mm
