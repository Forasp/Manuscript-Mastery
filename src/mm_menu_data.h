#pragma once
// WHAT THE MENUS SHOW (docs/ui; the drawing is mm_menus.*): read from the world and the catalogue, no layout and no UI here. Every
// string is the catalogue's or the string table's: good until the next load. Commands go the usual way (world_cmd_game)
#include "mm_world.h"

namespace mm {

// ---- CRAFTING: compose ----
enum PairState : int {
    PAIR_UNKNOWN = 0,    // one of the two is not learned: nothing to say
    PAIR_UNTRIED,        // both learned, never tried together. Says nothing of whether they work
    PAIR_FAILED,         // tried, and the house did not answer
    PAIR_FOUND,          // a working this keeper knows
};
int pair_state(const PlayerState* p, int verb_part, int object_part);      // indices into catalog().spellbook.parts
void failed_pairs_collate(PlayerState* into, const PlayerState* from);     // a copy's, brought home
void pair_tried(PlayerState* p, u32 verb, u32 object);                     // (OP_COMPOSE: a pair that did nothing)

// ---- CRAFTING: materials ----
const char* material_name(int key);                                        // a ledger key, as writing names it: "Binding thread"
int material_keys(int* out, int cap);                                      // every material, in the economy's order (ledger_balance: how many)

// ---- CRAFTING: recipes ----
struct RecipeNeed {
    const char* name = "";       // "Wax", or a thing's own name; "a torn book"
    int have = 0, need = 0;      // a thing: 1 once this house has found it and it is not used up
    bool thing = false;          // a thing laid on the station, not a material
};
struct RecipeRow {
    int action = -1;             // catalog().actions
    const char* name = "";
    const char* station = "";    // as its hover names it, "" while the house has none
    int room = -1;               // catalog().rooms: where that station is
    RecipeNeed needs[8];
    int need_count = 0;
    bool done = false;           // made, and only ever made once
    bool ready = false;          // everything in hand and the station as it must be (its fire lit)
    const char* waits = "";      // not ready for another reason than `needs`: what it says at the station
};
// the recipes this keeper has learned, in the catalogue's order; *unlearned: how many it has not
int recipe_rows(const PlayerState* p, int pe, RecipeRow* out, int cap, int* unlearned);

}  // namespace mm
