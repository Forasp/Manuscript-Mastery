// SAVES THAT LOAD IN EVERY LATER BUILD (design ruling, 2026-12-11: "Saves are not backwards compatible (this needs fixing moving
// forward)"; docs/saves-compat.md).
//
// A save is the engine's world diff (world_serialize): objects by their stable ids, fields by name, references as ids.
// Three things made a save from one build mean something else in another, and this file is where each is answered:
//   1. THE IDS OF SAME-NAMED SIBLINGS. A stable id is the path of names with a count among same-named siblings, and the
//      house has ~32,000 "Book"s and as many "Shelf Slot"s: a book added, removed or reordered in a room moved every later
//      book's saved state onto another. Now the game names their identity (mm_uid_key, world_set_uid_key_fn): a book is
//      "item:<catalogue id>", a shelf slot "slot:<run>#<order>" (a named place "slot:<rule>"). A save written before the
//      keys still finds them (the engine enters each keyed object's old id while it applies one).
//   2. WHAT IDS MEANT. A save holds name and fact HASHES (knowledge, the journal, flags, solved puzzles ...). Before
//      version 2 (72218703, 2026-12-07) long names were hashed cut short (names at 47 bytes, fact ids at 55, margin
//      notes' "<id>#<k>" at 63). MIGRATIONS run in memory after the load, from the save's version up to this build's, one
//      step a version; an older save is never refused for its age.
//   3. WHAT THE HOUSE IS. Writing and art move homes, add rooms and books, re-lay cases. RECONCILIATION after every load
//      makes the world consistent with this build's house: a slot whose occupant is not there is emptied, a book on a slot
//      that is gone or takes something else goes home if it was home (else lies loose where it was), a hand, a stack or
//      a bag holding something that is not there lets go -- each counted and logged, never a crash.
#include "mm_world.h"
#include "mm_physics.h"
#include "logic/catalog.h"
#include "logic/knowledge.h"
#include "logic/save_version.h"
#include "../bliss/game/world_api.h"
#include <algorithm>
#include <cmath>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>

namespace mm {

// ---- 1. THE KEYS ------------------------------------------------------------------------------------------------------
namespace {
const char* mm_uid_key(int e) {
    static char buf[200];
    auto& comps = game::W_comps();
    if (T.item >= 0 && comps.has(u32(T.item), e)) {
        const auto* it = state_of<ItemState>(T.item, e);
        const char* id = it ? game::W_table().get_str(u32(it->item_id)) : nullptr;
        if (!id || !*id) return nullptr;
        std::snprintf(buf, sizeof(buf), "item:%s", id);
        return buf;
    }
    if (T.slot >= 0 && comps.has(u32(T.slot), e)) {
        const auto* s = state_of<SlotState>(T.slot, e);
        if (!s) return nullptr;
        const char* run = game::W_table().get_str(u32(s->run));
        if (run && *run) { std::snprintf(buf, sizeof(buf), "slot:%s#%d", run, int(s->order)); return buf; }
        const char* rule = game::W_table().get_str(u32(s->rule));
        if (rule && *rule) { std::snprintf(buf, sizeof(buf), "slot:%s", rule); return buf; }
    }
    return nullptr;
}
}  // namespace
bool g_hook_uid_key = (game::world_set_uid_key_fn(&mm_uid_key), true);

// THE RENAMES, ONCE (world_set_uid_alias_fn; art's unique names, 2026-12-11, docs/handoffs/save-rename-map-2026-12-11.md):
// every room's plain "Lamp"s became "Lamp 1".."Lamp N" in scene order -- "Lamp"#k is "Lamp k+1" -- so a save from before
// finds each by its old name and count. (The Lens Room's "Quist's Ribbon"#0 kept its name; #1 is gone, and its saved state
// with it.) A later rename adds its line here
namespace {
const char* mm_uid_alias(int e, int* old_count) {
    if (T.lamp < 0 || !game::W_comps().has(u32(T.lamp), e)) return nullptr;
    const char* nm = object_name(e);
    if (std::strncmp(nm, "Lamp ", 5) || !nm[5]) return nullptr;
    for (const char* c = nm + 5; *c; ++c) if (*c < '0' || *c > '9') return nullptr;
    const int n = std::atoi(nm + 5);
    if (n < 1) return nullptr;
    *old_count = n - 1;
    return "Lamp";
}
}  // namespace
bool g_hook_uid_alias = (game::world_set_uid_alias_fn(&mm_uid_alias), true);
// A ROOM IS ITS OWN GROUP (2026-12-21): its MMRoom stood on a "Room: <title>" marker beside the group, and a save from then has the room's
// state (unlocked, milestones, mess_run) on that marker's id. The group took it over (not a rename: the marker's own place is not the
// group's). Without this it is lost: the milestones are paid again (renown 267 -> 508 on the after-ending fixture) and a New Game Plus's
// rooms are shuffled a second time, some of it through their floors
namespace {
const char* mm_uid_takeover(int e, int* old_count) {
    const RoomState* r = T.room >= 0 ? state_of<RoomState>(T.room, e) : nullptr;
    if (!r || !r->centred) return nullptr;
    static char was[160];
    std::snprintf(was, sizeof(was), "Room: %s", object_name(e));
    *old_count = 0;
    return was;
}
}  // namespace
bool g_hook_uid_takeover = (game::world_set_uid_takeover_fn(&mm_uid_takeover), true);

// ---- 2. MIGRATIONS ----------------------------------------------------------------------------------------------------
namespace {
// v0/v1 -> v2: every hash a save holds that a cut name gave -> the whole name's hash (72218703). Built from this build's
// catalogue: its names (cut at 47), its fact ids (at 55; a margin note's "<id>#<k>" at 63). Where two names share a cut
// prefix, the first in the catalogue's order takes it -- as the old build's lookups found the first sibling
using HashMap = std::unordered_map<uint32_t, uint32_t>;
void add_cut(HashMap& m, const char* s, int cut) {
    const int n = int(std::strlen(s));
    if (n <= cut) return;
    char p[128];
    std::memcpy(p, s, size_t(cut));
    p[cut] = 0;
    const uint32_t from = fact_hash(p), to = fact_hash(s);
    if (from != to) m.emplace(from, to);
}
const HashMap& v2_renames() {
    static HashMap m;
    static bool built = false;
    if (built) return m;
    built = true;
    const Catalog& cat = catalog();
    for (int i = 0; i < cat.names.count; ++i) add_cut(m, cat.names.at(i), 47);
    for (int i = 0; i < cat.fact_count; ++i) { add_cut(m, cat.facts[i].id, 55); add_cut(m, cat.facts[i].id, 63); }
    return m;
}
int remap(i32* a, int n, const HashMap& m) {
    int changed = 0;
    for (int i = 0; i < n; ++i) {
        if (!a[i]) continue;
        const auto f = m.find(uint32_t(a[i]));
        if (f != m.end()) { a[i] = i32(f->second); ++changed; }
    }
    return changed;
}
template <size_t N> int remap(i32 (&a)[N], const HashMap& m) { return remap(a, int(N), m); }
int migrate_to_v2(SaveLoadReport& r) {
    const HashMap& m = v2_renames();
    int changed = 0;
    if (LibraryState* lib = library()) {
        changed += remap(lib->solved, m) + remap(lib->flags, m) + remap(lib->split_room, m) + remap(lib->musings, m);
        changed += remap(&lib->ending, 1, m) + remap(&lib->turned, 1, m);
    }
    auto& comps = game::W_comps();
    for (u32 i = 0, n = T.player >= 0 ? comps.instance_count(u32(T.player)) : 0; i < n; ++i) {
        auto* p = static_cast<PlayerState*>(comps.instance_state(u32(T.player), i));
        changed += remap(p->known, m) + remap(p->journal, m) + remap(p->parts, m) + remap(p->spells, m);
    }
    r.hashes_renamed += changed;
    return changed;
}
}  // namespace

// ---- 3. RECONCILIATION ------------------------------------------------------------------------------------------------
namespace {
void seat_quiet(int item, int slot_e) {           // place_in_slot's seat, without its rewards, sounds or messages
    auto* it = state_of<ItemState>(T.item, item);
    auto* s = state_of<SlotState>(T.slot, slot_e);
    if (!it || !s) return;
    const bliss::Transform& w = game::W_entities().world(slot_e);
    item_to_room_at(item, w.pos);
    physics().place(item, w.pos, w.rot);
    it->mode = IM_SLOTTED;
    it->slot = slot_e;
    it->holder = -1;
    s->occupant = item;
}
void loose_here(int item) {                       // out of any slot, a body again where it lies
    auto* it = state_of<ItemState>(T.item, item);
    if (!it) return;
    physics().unplace(item);
    it->mode = IM_LOOSE;
    it->slot = -1;
    it->holder = -1;
}
bool is_item(int e) { return e >= 0 && T.item >= 0 && game::W_comps().has(u32(T.item), e); }
// THE BOOKS A LOAD DISPLACED (the lead, 2026-12-14: "a player's correctly shelved books must stay shelved after an update"):
// those whose saved slot is gone or holds another, waiting for settle_displaced
std::vector<int> g_displaced;
// A BOOK PUT RIGHT (the player's progress, the lead 2026-12-14): on a slot whose rule takes it. Before the reconciliation a
// book whose saved slot is gone or holds another counts as put right when it had been shelved right (IF_SHELVE_CLAIMED):
// the slot it was on in the old house took it
int count_put_right(bool before) {
    auto& comps = game::W_comps();
    int n = 0;
    for (u32 i = 0, m = T.item >= 0 ? comps.instance_count(u32(T.item)) : 0; i < m; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->mode != IM_SLOTTED || it->cat < 0 || it->cat >= catalog().item_count) continue;
        const int ie = comps.instance_entity(u32(T.item), i);
        const auto* s = it->slot >= 0 && comps.has(u32(T.slot), it->slot) ? state_of<SlotState>(T.slot, it->slot) : nullptr;
        if (!s || (s->occupant >= 0 && s->occupant != ie)) { n += before && (it->flags & IF_SHELVE_CLAIMED) ? 1 : 0; continue; }
        const SlotRule* rule = slot_rule(s->rule_idx);
        n += rule && slot_rule_accepts(*rule, catalog(), catalog().items[it->cat]) ? 1 : 0;
    }
    return n;
}
}  // namespace

void save_reconcile(SaveLoadReport& r) {
    auto& comps = game::W_comps();
    if (T.slot < 0 || T.item < 0) return;
    // a slot holds only what is on it
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        auto* s = static_cast<SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->occupant < 0) continue;
        const int se = comps.instance_entity(u32(T.slot), i);
        const auto* it = is_item(s->occupant) ? state_of<ItemState>(T.item, s->occupant) : nullptr;
        if (!it || it->mode != IM_SLOTTED || it->slot != se) { s->occupant = -1; ++r.slots_emptied; }
    }
    // a book on a slot is on one that is there, takes it and holds it; else home if it was home, else loose where it is
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->mode != IM_SLOTTED) continue;
        const int ie = comps.instance_entity(u32(T.item), i);
        auto* s = it->slot >= 0 && game::W_comps().has(u32(T.slot), it->slot) ? state_of<SlotState>(T.slot, it->slot) : nullptr;
        const ItemDef* d = it->cat >= 0 && it->cat < catalog().item_count ? &catalog().items[it->cat] : nullptr;
        // (a book shelved WRONG on a slot that is there stays so: the game allows it, and the player put it there)
        if (s && (s->occupant == ie || s->occupant < 0)) {
            if (s->occupant < 0) s->occupant = ie;     // (its side of the pair, lost with a slot's id)
            continue;
        }
        // its slot is gone, or holds another: home, where it was shelved right before (IF_SHELVE_CLAIMED) and home is free;
        // else it waits for the layout's chains to settle (settle_displaced), never set loose before a place is looked for
        const int home = d ? shelf_home_slot(ie) : -1;
        const auto* hs = home >= 0 ? state_of<SlotState>(T.slot, home) : nullptr;
        if ((it->flags & IF_SHELVE_CLAIMED) && hs && hs->occupant < 0) { seat_quiet(ie, home); ++r.rehomed; }
        else { loose_here(ie); g_displaced.push_back(ie); }
    }
    // hands, stacks and bags hold what is there
    for (u32 i = 0, n = T.player >= 0 ? comps.instance_count(u32(T.player)) : 0; i < n; ++i) {
        auto* p = static_cast<PlayerState*>(comps.instance_state(u32(T.player), i));
        const int pe = comps.instance_entity(u32(T.player), i);
        auto held_ok = [&](int e, i32 mode) {
            const auto* it = is_item(e) ? state_of<ItemState>(T.item, e) : nullptr;
            return it && it->mode == mode && (mode != IM_HELD || it->holder == pe);
        };
        if (p->held >= 0 && !held_ok(p->held, IM_HELD)) { p->held = -1; p->held_ticks = 0; ++r.hands_cleared; }
        if (p->reading >= 0 && !is_item(p->reading)) { p->reading = -1; ++r.hands_cleared; }
        for (int k = 0; k < MM_STACK_CAP; ++k)
            if (p->stack_items[k] >= 0 && !is_item(p->stack_items[k])) { p->stack_items[k] = -1; ++r.hands_cleared; }
        for (int k = 0; k < MM_BAG_CAP; ++k)
            if (p->bag_items[k] >= 0 && !held_ok(p->bag_items[k], IM_BAGGED)) { p->bag_items[k] = -1; ++r.hands_cleared; }
        // (the stack, packed: what is left keeps its order)
        int w = 0;
        for (int k = 0; k < MM_STACK_CAP; ++k) if (p->stack_items[k] >= 0) p->stack_items[w++] = p->stack_items[k];
        for (; w < MM_STACK_CAP; ++w) p->stack_items[w] = -1;
    }
}

// THE HOUSE'S LAYOUT (LibraryState.layout_hash): every shelf slot's key, rule and place (to the centimetre), summed so the
// order the scene holds them in does not count. A save whose layout differs from this build's was made in a house where a
// run was re-laid or a case moved: "slot:<run>#<order>" may name another place now
// (and what hung in the air where the scene laid it, set down on what holds it now. Only a thing never in a hand: what the player
// has put down, however near, is theirs)
int bring_out_strays() {
    struct Stray { const char* id; i32 x, y, z, to_x, to_y, to_z; };          // mm: where the scene lays it, and where it goes
    static const Stray STRAYS[] = {
        { "shelf-list-2.v3",                 -10698,   20, -1722,  -8900,   20, -1750 },   // behind the Vestibule's west cases
        { "shelf-list-3.v14",                -10640,   20, -1080,  -8900,   20, -1050 },
        { "novel-collar",                    753200, 3070,  6400, 750500, 3070,  3000 },   // the Long Stair's first landing: the half the stair reaches
        { "gales-of-the-winter-1930-31.v16", 7242660,  20,  7290, 7244590,  20,  5380 },   // outside Flett's round wall
        { "heimskringla.v1",                 7257320,  20, -7120, 7255450,  20, -5300 },
        { "heimskringla.v6",                 7257280,  20,  7250, 7255390,  20,  5370 },
        { "letter-of-appointment",               -50, 1035,  -250,     -50, 1022, -1040 },   // over the middle of the horseshoe desk
        { "vestibule.bindery-key",               250, 1030,  -550,     420, 1036,  -950 },
        { "flett-letters-1",                 1748500,  670, 10400, 1748500,  522, 10400 },   // 15 cm over the reading chair's seat
        { "memory-theatre.image-lamp",       2999200, 1050,     0, 2998971,    2,   516 },   // a metre over the pit (then laid flat, lay_boards)
        { "memory-theatre.image-key",        2998748, 1050,   938, 2998202,    2,  1081 },
        { "memory-theatre.image-ship",       2997733, 1050,  1170, 2997280,    2,   832 },
        { "memory-theatre.image-bell",       2996919, 1050,   521, 2996901,    2,   -44 },
        { "memory-theatre.image-thread",     2996919, 1050,  -521, 2997349,    2,  -887 },
        { "memory-theatre.image-gate",       2997733, 1050, -1170, 2998287,    2, -1062 },
        { "memory-theatre.image-hand",       2998748, 1050,  -938, 2999009,    2,  -437 },
    };
    auto& comps = game::W_comps();
    int cat[std::size(STRAYS)], moved = 0;
    for (size_t k = 0; k < std::size(STRAYS); ++k) cat[k] = catalog().find_item(STRAYS[k].id);
    for (u32 i = 0, n = T.item >= 0 ? comps.instance_count(u32(T.item)) : 0; i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat < 0 || (it->mode != IM_LOOSE && it->mode != IM_FALLING) || (it->flags & IF_FOUND)) continue;   // (a new game's things are still settling)
        for (size_t k = 0; k < std::size(STRAYS); ++k) {
            if (it->cat != cat[k]) continue;
            const int e = comps.instance_entity(u32(T.item), i);
            const Stray& s = STRAYS[k];
            const Vec3fp at = in_world(e) ? world_pos(e) : game::W_entities().local(e).pos;   // (asleep or not come yet: its world place is not kept up)
            const auto off = [](fp a, i32 b) { const i64 d = fp_milli(a) - UM(b); return d < 0 ? -d : d; };
            if (off(at.x, s.x) > UM(200) || off(at.y, s.y) > UM(200) || off(at.z, s.z) > UM(200)) continue;
            if (off(at.x, s.to_x) <= UM(20) && off(at.y, s.to_y) <= UM(20) && off(at.z, s.to_z) <= UM(20)) continue;   // (there already)
            const Vec3fp to{ milli_fp(UM(s.to_x)), milli_fp(UM(s.to_y)), milli_fp(UM(s.to_z)) };
            if (in_world(e)) physics().teleport(e, to, game::W_entities().local(e).rot);
            else game::W_entities().local(e).pos = to;         // (its room asleep: it wakes there)
            ++moved;
        }
    }
    return moved;
}
// FURNITURE MOVED SINCE THE SAVE: a piece is the scene's and stands in its new place by itself; what the keeper had laid on it is the
// save's, and would hang in the air where it was. It goes the same way. And nobody is left standing in the piece
int follow_moved_furniture() {
    struct Moved { i32 x0, x1, y0, y1, z0, z1, dx, dz; };                     // mm: the room on its top, where it stood; how far it went
    static const Moved MOVED[] = {
        { 235000, 239000, 700, 1500, -1000, 200, 0, -2400 },                   // the Reading Room's table before the stair to the gallery
    };
    auto& comps = game::W_comps();
    int went = 0;
    for (u32 i = 0, n = T.item >= 0 ? comps.instance_count(u32(T.item)) : 0; i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->mode != IM_LOOSE && it->mode != IM_FALLING) continue;           // (one still settling when saved is falling)
        const int e = comps.instance_entity(u32(T.item), i);
        const Vec3fp at = in_world(e) ? world_pos(e) : game::W_entities().local(e).pos;
        for (const Moved& m : MOVED) {
            if (at.x < milli_fp(UM(m.x0)) || at.x > milli_fp(UM(m.x1)) || at.y < milli_fp(UM(m.y0)) || at.y > milli_fp(UM(m.y1)) || at.z < milli_fp(UM(m.z0)) || at.z > milli_fp(UM(m.z1))) continue;
            const Vec3fp to{ at.x + milli_fp(UM(m.dx)), at.y, at.z + milli_fp(UM(m.dz)) };
            if (in_world(e)) physics().teleport(e, to, game::W_entities().local(e).rot);
            else game::W_entities().local(e).pos = to;
            ++went;
            break;
        }
    }
    for (u32 i = 0, n = T.player >= 0 ? comps.instance_count(u32(T.player)) : 0; i < n; ++i) {
        const int e = comps.instance_entity(u32(T.player), i);
        if (!in_world(e)) continue;
        const Vec3fp at = world_pos(e);
        for (const Moved& m : MOVED)                                           // (a metre round where it is now: its chairs stand there)
            if (at.x > milli_fp(UM(m.x0 + m.dx - 1000)) && at.x < milli_fp(UM(m.x1 + m.dx + 1000)) && at.z > milli_fp(UM(m.z0 + m.dz - 1000)) && at.z < milli_fp(UM(m.z1 + m.dz + 1000)) &&
                at.y < milli_fp(UM(m.y1)) && step_clear(e)) { ++went; break; }
    }
    return went;
}
// A WHEEL A KEEPER HAS TURNED KEEPS ITS OLD PLACE IN A SAVE (its turn is its transform): where its stand or wall was put right
// since, it goes where this build has it, its face as it was left. The rest take the build's place by themselves
int reseat_wheels() {
    struct Moved { const char* use; i32 x, y, z, to_x, to_y, to_z; };         // mm
    static const Moved MOVED[] = {
        { "cipher-cabinet.wheel", 2509600,  800, -1000, 2509600,  762, -1000 },
        { "lens-room.lenses",     3752400,  780, -2000, 3752400,  760, -2000 },
        { "lens-room.lenses",     3750000,  780, -2000, 3750000,  760, -2000 },
        { "little-theatre.clock", 4746000, 2400,  8400, 4746000, 2400,  8583 },
    };
    auto& comps = game::W_comps();
    int moved = 0;
    for (u32 i = 0, n = T.use >= 0 ? comps.instance_count(u32(T.use)) : 0; i < n; ++i) {
        const auto* u = static_cast<const UseState*>(comps.instance_state(u32(T.use), i));
        if (u->kind != UK_WHEEL) continue;
        const char* use = game::W_table().get_str(u32(u->use));
        if (!use) continue;
        Vec3fp& at = game::W_entities().local(comps.instance_entity(u32(T.use), i)).pos;
        for (const Moved& m : MOVED) {
            const auto off = [](fp a, i32 b) { const i64 d = fp_milli(a) - UM(b); return d < 0 ? -d : d; };
            if (std::strcmp(use, m.use) || off(at.x, m.x) > UM(5) || off(at.y, m.y) > UM(5) || off(at.z, m.z) > UM(5)) continue;
            at = Vec3fp{ milli_fp(UM(m.to_x)), milli_fp(UM(m.to_y)), milli_fp(UM(m.to_z)) };
            ++moved;
            break;
        }
    }
    return moved;
}
i32 save_layout_hash() {
    auto& comps = game::W_comps();
    if (T.slot < 0) return 0;
    uint32_t sum = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int se = comps.instance_entity(u32(T.slot), i);
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        char b[256];
        const Vec3fp w = world_pos(se);
        std::snprintf(b, sizeof(b), "%s|%s#%d|%d %d %d", game::W_table().get_str(u32(s->rule)), game::W_table().get_str(u32(s->run)),
                      int(s->order), int(fp_milli(w.x) / 10), int(fp_milli(w.y) / 10), int(fp_milli(w.z) / 10));
        sum += fact_hash(b);
    }
    return i32(sum ? sum : 1);
}

namespace {
// THE SLOTS RE-LAID (the lead, 2026-12-11: "a re-laid run never leaves a book recorded 'in' a slot key that now names a
// different place: reconciliation must win over the stale slot record"): only when the save's layout is not this build's,
// every book shelved right before (IF_SHELVE_CLAIMED) that is not on its home now -- on another slot, or set loose by the load --
// goes home, all at once: each leaves its slot first, so a chain of books each on the next one's home, or two on each other's,
// settles whatever its length (#250: a save from before the slot keys finds its slots by their place among the case's
// "Shelf Slot"s, and a re-laid case moved thousands of books onto others' homes; three passes left 28 and 139 loose). A book
// on that home that was not put right there gives way, and is shelved again after (settle_displaced)
void relaid_rehome(SaveLoadReport& r) {
    auto& comps = game::W_comps();
    std::vector<std::pair<int, int>> mv;                       // (book, its home)
    std::vector<char> moving;
    const auto mark = [&](int ie) { if (ie >= int(moving.size())) moving.resize(size_t(ie) + 1, 0); moving[size_t(ie)] = 1; };
    const auto is_moving = [&](int ie) { return ie >= 0 && ie < int(moving.size()) && moving[size_t(ie)]; };
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (!(it->flags & IF_SHELVE_CLAIMED)) continue;
        const int ie = comps.instance_entity(u32(T.item), i);
        const bool loose = it->mode != IM_SLOTTED && std::find(g_displaced.begin(), g_displaced.end(), ie) != g_displaced.end();
        if (it->mode != IM_SLOTTED && !loose) continue;
        const int home = shelf_home_slot(ie);
        if (home < 0 || home == it->slot || !state_of<SlotState>(T.slot, home) || !slot_fits(home, ie)) continue;
        mv.push_back({ ie, home });
        mark(ie);
    }
    for (const auto& [ie, home] : mv) {                         // each leaves where it stands
        auto* it = state_of<ItemState>(T.item, ie);
        if (auto* old = it->slot >= 0 ? state_of<SlotState>(T.slot, it->slot) : nullptr; old && old->occupant == ie) old->occupant = -1;
    }
    for (const auto& [ie, home] : mv) {
        auto* hs = state_of<SlotState>(T.slot, home);
        if (const int occ = hs->occupant; occ >= 0 && !is_moving(occ)) {
            const auto* oi = state_of<ItemState>(T.item, occ);
            if (oi && (oi->flags & IF_SHELVE_CLAIMED) && shelf_home_slot(occ) == home) {   // (its home too: two books, one home)
                loose_here(ie);
                g_displaced.push_back(ie);
                continue;
            }
            hs->occupant = -1;                                  // not put right there: it gives way
            loose_here(occ);
            g_displaced.push_back(occ);
        }
        seat_quiet(ie, home);
        ++r.rehomed;
    }
    // (a book moved home that the load had set loose is no longer displaced)
    g_displaced.erase(std::remove_if(g_displaced.begin(), g_displaced.end(), [&](int ie) {
        const auto* it = state_of<ItemState>(T.item, ie);
        return !it || it->mode == IM_SLOTTED;
    }), g_displaced.end());
}
// THE DISPLACED SHELVED AGAIN (the lead, 2026-12-14: after an update a player's shelved books stay shelved; fp-tests on
// e2007d8a: two old saves set 39 books loose, FP-15's bare arched row and FP-11's moved folios). Once the re-laid runs have
// settled, each book a load displaced takes, in turn: its own home, if free; else a free slot of its room whose rule takes
// it and that it fits (it still counts as put right: its row); else, one that was shelved wrong, a free slot of its room it
// fits (shelved, as the player left it); else it is loose where it stood. Nearest first
void settle_displaced(SaveLoadReport& r) {
    auto& comps = game::W_comps();
    for (int ie : g_displaced) {
        auto* it = is_item(ie) ? state_of<ItemState>(T.item, ie) : nullptr;
        if (!it || it->mode == IM_SLOTTED) continue;
        const ItemDef* d = it->cat >= 0 && it->cat < catalog().item_count ? &catalog().items[it->cat] : nullptr;
        const int home = d ? shelf_home_slot(ie) : -1;
        if (const auto* hs = home >= 0 ? state_of<SlotState>(T.slot, home) : nullptr; hs && hs->occupant < 0 && slot_fits(home, ie)) {
            seat_quiet(ie, home); ++r.rehomed; continue;
        }
        const Vec3fp at = world_pos(ie);
        const int room = room_idx_at(at);
        int best_ok = -1, best_any = -1;
        i64 d_ok = 0, d_any = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            const int se = comps.instance_entity(u32(T.slot), i);
            if (s->occupant >= 0 || s->room_idx < 0 || room_idx_at(world_pos(se)) != room || !slot_fits(se, ie)) continue;
            const Vec3fp v = world_pos(se) - at;
            const i64 dx = fp_milli(v.x), dy = fp_milli(v.y), dz = fp_milli(v.z), dd = dx * dx + dy * dy + dz * dz;
            const SlotRule* rule = slot_rule(s->rule_idx);
            if (d && rule && slot_rule_accepts(*rule, catalog(), *d)) { if (best_ok < 0 || dd < d_ok) { best_ok = se; d_ok = dd; } }
            else if (best_any < 0 || dd < d_any) { best_any = se; d_any = dd; }
        }
        const bool was_right = (it->flags & IF_SHELVE_CLAIMED) != 0;
        const int to = best_ok >= 0 ? best_ok : (!was_right ? best_any : -1);
        if (to >= 0) { seat_quiet(ie, to); ++r.reshelved; }
        else ++r.loosened;
    }
    g_displaced.clear();
}
// A BOOK STANDS WHERE ITS SLOT IS, TURNED AS IT IS (a case moved: the save's pose of a shelved book is the old case's): re-seated, quietly
void reseat_shelved(SaveLoadReport& r) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->mode != IM_SLOTTED || it->slot < 0 || !comps.has(u32(T.slot), it->slot)) continue;
        const int ie = comps.instance_entity(u32(T.item), i);
        const Vec3fp d = world_pos(ie) - world_pos(it->slot);
        const i64 mx = fp_milli(d.x), my = fp_milli(d.y), mz = fp_milli(d.z);
        // (or turned: a slot put right where it is, its book a quarter round across its bay: |q.q'| < cos 5, a turn of some 10 degrees)
        const auto& q = game::W_entities().world(ie).rot;
        const auto& w = game::W_entities().world(it->slot).rot;
        const i64 dot = (i64(fp_milli(q.x)) * fp_milli(w.x) + i64(fp_milli(q.y)) * fp_milli(w.y) + i64(fp_milli(q.z)) * fp_milli(w.z) +
                         i64(fp_milli(q.w)) * fp_milli(w.w)) / 1000;
        // (to the quaternions' own lengths: a pose the scene keeps to thousandths is not quite of length 1 -- the toppled case's,
        //  (0.049, 0.049, 0.705, 0.705), dotted with itself is 0.996 -- and a book on it is not turned for that)
        const i64 len = i64(std::sqrt(double(i64(fp_milli(q.x)) * fp_milli(q.x) + i64(fp_milli(q.y)) * fp_milli(q.y) + i64(fp_milli(q.z)) * fp_milli(q.z) + i64(fp_milli(q.w)) * fp_milli(q.w)) *
                                      double(i64(fp_milli(w.x)) * fp_milli(w.x) + i64(fp_milli(w.y)) * fp_milli(w.y) + i64(fp_milli(w.z)) * fp_milli(w.z) + i64(fp_milli(w.w)) * fp_milli(w.w))) / 1000.0);
        const bool turned = dot * 1000 < 996 * len && dot * 1000 > -996 * len;
        if (mx * mx + my * my + mz * mz > 30 * 30 || turned) { seat_quiet(ie, it->slot); ++r.reseated; }
    }
}
}  // namespace

// ---- after every load ---------------------------------------------------------------------------------------------------
SaveLoadReport save_after_load(int file_version) {
    SaveLoadReport r;
    g_displaced.clear();
    {   // (the shelved count as the save has it: kept by the end, but for books with no place left -- printed below)
        auto& comps = game::W_comps();
        for (u32 i = 0, n = T.item >= 0 ? comps.instance_count(u32(T.item)) : 0; i < n; ++i)
            r.shelved_before += static_cast<const ItemState*>(comps.instance_state(u32(T.item), i))->mode == IM_SLOTTED ? 1 : 0;
    }
    // (the runtime half first: each item's catalogue index, each slot's rule and room -- what the home pass reads. A load
    //  applied straight after a build reaches here before any tick has started them: mm_slice's old saves, 2026-12-11)
    ensure_started();
    r.correct_before = count_put_right(true);          // (the player's progress as the save has it; kept to the end)
    LibraryState* lib = library();
    // the save's own version: the world's (LibraryState.save_version, set as its game began) or the file's beside it,
    // whichever is known; 0 is every save before versions (2026-12-07)
    r.from = lib && lib->save_version > 0 ? lib->save_version : file_version;
    if (r.from < 2) migrate_to_v2(r);
    // (each later version adds its step here: if (r.from < 4) migrate_to_v4(r); ...)
    if (lib) lib->save_version = MM_SAVE_VERSION;
    save_reconcile(r);
    const i32 now = save_layout_hash();
    r.layout_changed = !lib || lib->layout_hash != now;
    if (r.layout_changed) relaid_rehome(r);
    settle_displaced(r);
    reseat_shelved(r);
    {
        auto& comps = game::W_comps();
        for (u32 i = 0, n = T.item >= 0 ? comps.instance_count(u32(T.item)) : 0; i < n; ++i)
            r.shelved_after += static_cast<const ItemState*>(comps.instance_state(u32(T.item), i))->mode == IM_SLOTTED ? 1 : 0;
    }
    r.correct_after = count_put_right(false);
    if (lib) lib->layout_hash = now;
    hud_gains_forget();
    bring_out_strays();
    follow_moved_furniture();
    if (off_old_landing()) std::printf("[saves] the keeper stood on the Reading Room's old back-stair landing: at the gallery door now\n");
    marks_after_load();
    lay_boards();
    reseat_wheels();
    if (const int t = mark_thrown()) std::printf("[saves] a floor laid by the old shuffle: %d things to look at as their rooms wake\n", t);
    // v3 -> v4: THE OBJECTIVES (design ruling, 2026-12-13). A save from before them has none done: every one whose condition already
    // holds is marked done now, in order and quietly (no HUD note), its effects paid -- a keeper past the tutorial is past
    // it here too, and knows Mark Shelf. After the reconciliation: it reads the house as this build has it
    if (r.from < 4) { item_flags_changed(); r.objectives_caught_up = objectives_step(true); }
    // v4 -> v5: THE NARRATION. Nothing in an older save says what its keeper has heard: every line is still to come
    // (the letter's, the endings' and the mornings' wait for their moment to come again, so none speaks because of the load)
    if (r.from < 5) {
        auto& comps = game::W_comps();
        for (u32 i = 0, n = T.player >= 0 ? comps.instance_count(u32(T.player)) : 0; i < n; ++i) {
            auto* p = static_cast<PlayerState*>(comps.instance_state(u32(T.player), i));
            std::memset(p->voice_heard, 0, sizeof(p->voice_heard));
            p->voice_version = 0;
        }
    }
    std::printf("[saves] loaded a version %d save into version %d (the layout %s): %d hashes renamed; %d slots emptied, "
                "%d books re-homed, %d re-seated, %d set loose, %d hand/stack/bag entries let go; %d objectives caught up; %d shelved again elsewhere in their room; shelved %d -> %d, put right %d -> %d\n", r.from, MM_SAVE_VERSION,
                r.layout_changed ? "changed since" : "the same", r.hashes_renamed, r.slots_emptied, r.rehomed, r.reseated, r.loosened,
                r.hands_cleared, r.objectives_caught_up, r.reshelved, r.shelved_before, r.shelved_after,
                r.correct_before, r.correct_after);
    return r;
}

}  // namespace mm
