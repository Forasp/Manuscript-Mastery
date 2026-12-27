// THE PLAYTHROUGH HELPERS: what the headless playthroughs share (mm_slice, mm_complete).
//
// Copies of tests/test_slice.cpp's helpers as inline functions over one
// global, g_pl (the keeper's body), so a test includes this header instead of keeping its own. Plus
// the boot both use: the project's caps and heaps, the slice scene read once and loaded on demand.
//
// Two kinds of helper live here, and a test should know which it calls:
//   * PLAYING: game commands a player's input sends (OP_INTENT, OP_GRAB, OP_PLACE, OP_READ, OP_CAST,
//     OP_GOTO): use, place, through, read_book, kindle, turn_to, walk ...
//   * SCRIPTING: shortcuts a player has not got, for tests that check one thing at a time: put_player3
//     and go_to (set the body's position), fetch (a body teleported into the hand), set_down_at_feet
//     and set_by (teleports), learn (OP_CARRY: a spell or part taught outright) and grant (teja put in
//     the ledger). mm_complete, which proves the game can be finished, calls none of them.
#pragma once

#include "../no_dialogs.h"     // never a dialog: a failure prints and exits
#include "mm_world.h"
#include "mm_physics.h"
#include "logic/slot_rules.h"
#include "logic/calendar.h"
#include "logic/keepers_order.h"
#include "logic/knowledge.h"
#include "logic/json.h"

#include "../../bliss/game/game_registry.h"
#include "../../bliss/game/world_api.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

extern "C" {
unsigned char* bliss_bsb_buffer();
int bliss_bsb_load_as(int byte_len, const char* id);
int bliss_init();
int bliss_init_config(int persist_mb, int sim_mb, int asset_mb, int frame_mb, int debug_mb);
double bliss_physics_heap_bytes();
void bliss_set_sim_hz(int hz);
int bliss_sim_hz();
void bliss_set_physics_model(int m);
int bliss_set_cap(const char* name, int value);
int bliss_object_count();
void bliss_frame(double dt_ms);
int bliss_serialize();
const unsigned char* bliss_serialized();
int bliss_deserialize_now(const unsigned char* data, int len);
unsigned bliss_state_hash_lo();
unsigned bliss_state_hash_hi();
int bliss_snapshot_write();
unsigned char* bliss_snapshot_buffer();
int bliss_snapshot_restore(int byte_len);
unsigned bliss_current_tick();
}

using namespace mm;

// THE SCENE'S CAPS (project.json caps.strings and caps.colliders, per project since engine mm/scene-capacity)
inline constexpr int SCENE_STRINGS = 24576, SCENE_COLLIDERS = 24576, SCENE_OBJECTS = 65536, SCENE_ITEMS = 8192;

inline std::vector<unsigned char> g_bsb;
inline bool load_scene() {
    std::memcpy(bliss_bsb_buffer(), g_bsb.data(), g_bsb.size());
    return bliss_bsb_load_as(int(g_bsb.size()), "slice") != 0;
}
inline void ticks(int n) { for (int i = 0; i < n; ++i) bliss_frame(100.0); }   // tenths of a second
inline u64 hash() { return (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo(); }
inline void run_to(unsigned t) {
    const double dt = 1000.0 / double(bliss_sim_hz() > 0 ? bliss_sim_hz() : 30);
    for (int guard = 0; bliss_current_tick() < t && guard < 100000; ++guard) bliss_frame(dt);
}

// per hashed component type: a digest of every instance's state (what differs when a joiner's hash does not agree)
inline std::vector<std::vector<u64>> state_digests() {
    auto& comps = game::W_comps();
    std::vector<std::vector<u64>> out(comps.type_count());
    for (u32 t = 0; t < comps.type_count(); ++t) {
        const auto& def = comps.type(t);
        if (!def.sim_hashed) continue;
        for (u32 i = 0, n = comps.instance_count(t); i < n; ++i) {
            const unsigned char* b = static_cast<const unsigned char*>(comps.instance_state(t, i));
            u64 h = 1469598103934665603ull;
            for (u32 k = 0; k < def.state_size; ++k) { h ^= b[k]; h *= 1099511628211ull; }
            out[t].push_back(h);
        }
    }
    return out;
}
inline void digests_compare(const std::vector<std::vector<u64>>& a, const std::vector<std::vector<u64>>& b) {
    auto& comps = game::W_comps();
    int shown = 0;
    for (u32 t = 0; t < a.size() && t < b.size(); ++t) {
        if (a[t].size() != b[t].size()) { std::printf("  (diverged: %s count %d vs %d)\n", comps.type(t).name, int(a[t].size()), int(b[t].size())); continue; }
        for (size_t i = 0; i < a[t].size() && shown < 12; ++i)
            if (a[t][i] != b[t][i]) {
                ++shown;
                std::printf("  (diverged: %s instance %d, object %s)\n", comps.type(t).name, int(i), object_name(comps.instance_entity(t, u32(i))));
            }
    }
}

inline bool snapshot_agrees(int ahead, const char* when) {
    const int n = bliss_snapshot_write();
    if (n <= 0) { std::printf("  (snapshot %s: write failed)\n", when); return false; }
    const std::vector<unsigned char> snap(bliss_snapshot_buffer(), bliss_snapshot_buffer() + n);
    const unsigned t0 = bliss_current_tick();
    run_to(t0 + unsigned(ahead));
    const u64 host = hash();
    const auto host_states = state_digests();
    load_scene();                                            // the joiner's process: caches empty
    std::memcpy(bliss_snapshot_buffer(), snap.data(), snap.size());
    if (!bliss_snapshot_restore(n)) { std::printf("  (snapshot %s: restore refused)\n", when); return false; }
    run_to(t0 + unsigned(ahead));
    if (hash() != host) {
        std::printf("  (snapshot %s: the joiner's hash %016llx at tick %u, the host's %016llx)\n", when,
                    (unsigned long long)hash(), t0 + unsigned(ahead), (unsigned long long)host);
        digests_compare(host_states, state_digests());          // which component differs
    }
    return hash() == host;
}

inline int E(const char* name) {
    const int e = find_object(name);
    if (e < 0) std::printf("  (no object \"%s\")\n", name);
    return e;
}
inline PlayerState* P(int e) { return state_of<PlayerState>(T.player, e); }
inline ItemState* I(int e) { return state_of<ItemState>(T.item, e); }
inline SlotState* S(int e) { return state_of<SlotState>(T.slot, e); }
inline UseState* U(int e) { return state_of<UseState>(T.use, e); }
inline LampState* L(int e) { return state_of<LampState>(T.lamp, e); }
// METRES (the slice is authored in them; the world scale is mm_units.h's)
inline float X(int e, int axis) { return game::world_get_world_pos_milli(e, axis) / 1000.f / float(UNITS_PER_METRE); }
inline int mu(float metres) { return int(metres * float(UNITS_PER_METRE) * 1000.f + (metres >= 0 ? 0.5f : -0.5f)); }
inline bool active(int e) { return e >= 0 && game::W_entities().active_world(e); }
inline i32 bal(const char* key) { return ledger_balance(ledger_key(catalog().ledger, key)); }
inline bool flag(const char* f) {
    const u32 h = name_hash(f);
    for (int i = 0; i < MM_FLAG_CAP; ++i) if (u32(library()->flags[i]) == h) return true;
    return false;
}

inline int g_pl = -1;
namespace mm { void look_set(int yaw_milli, int pitch_milli); }
inline void put_player3(float x, float y, float z, float yaw_deg = 0) {
    game::world_set_pos_milli(g_pl, mu(x), mu(y), mu(z));
    P(g_pl)->vy = 0;
    const u32 yaw = u32(double(yaw_deg) / 360.0 * 4294967296.0);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), int(yaw), 0, 0);
    ticks(1);
}
inline void put_player(float x, float z, float yaw_deg = 0) { put_player3(x, 0, z, yaw_deg); }
inline int room_of(int e) { return room_at(world_pos(e)); }
// a room nobody is in sleeps (engine regions, or the active flag without them)
inline bool dormant(const char* room_id) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        const auto* r = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
        if (r->room_idx >= 0 && !std::strcmp(catalog().rooms[r->room_idx].id, room_id)) return !r->occupied;
    }
    return false;
}
inline void walk(int f, int s, float yaw_deg, int n) {
    const u32 yaw = u32(double(yaw_deg) / 360.0 * 4294967296.0);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(f, s, false), int(yaw), 0, 0);
    ticks(n);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), int(yaw), 0, 0);
    ticks(1);
}
// stand beside a thing (so it is within reach): a step from it toward the middle of its room, on its
// floor (the gallery's, the loft's, or the ground)
inline void go_to(int e) {
    const int re = room_of(e);
    const float ex = X(e, 0), ez = X(e, 2);
    float dx = (re >= 0 ? X(re, 0) : ex) - ex, dz = (re >= 0 ? X(re, 2) : ez) - ez;
    const float len = std::sqrt(dx * dx + dz * dz);
    if (len > 0.01f) { dx /= len; dz /= len; } else { dz = -1; }
    // its floor: the storey (3 m each: a gallery, a loft, a landing of the Long Stair) it stands on
    const float y = X(e, 1) > 2.6f ? 3.0f * std::floor((X(e, 1) + 0.4f) / 3.0f) : 0.0f;
    put_player3(ex + dx * 0.9f, y, ez + dz * 0.9f);
}
inline void use(int e) { go_to(e); game::world_cmd_game(OP_GRAB, g_pl, e, 0, 0, 0); ticks(1); }
// a dropped thing set on the floor at the keeper's feet: where a drop lands depends on what the room has near the hand
// (the Vestibule's volumes and cases), and Novel's fetch is about the fetch, not about climbing a case top
inline void set_down_at_feet(int item) {
    const Vec3fp at = world_pos(g_pl) + Vec3fp{ fp::from_int(0), milli_fp(mu(0.05f)), fp::from_int(0) };
    physics().teleport(item, at, game::W_entities().world(item).rot);
    ticks(10);
}
inline void fetch(int item) {
    if (P(g_pl)->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(1); }
    ItemState* it = I(item);
    if (it->mode == IM_SLOTTED) { go_to(item); game::world_cmd_game(OP_GRAB, g_pl, item, 0, 0, 0); ticks(1); return; }
    // brought to the keeper's hand (a body: teleported, then taken)
    const Vec3fp hand = world_pos(g_pl) + Vec3fp{ fp::from_int(0), milli_fp(mu(1.0f)), milli_fp(mu(0.4f)) };
    item_to_room_of(item, g_pl);
    physics().teleport(item, hand, game::W_entities().world(item).rot);
    ticks(1);
    game::world_cmd_game(OP_GRAB, g_pl, item, 0, 0, 0);
    ticks(1);
    if (P(g_pl)->held != item && it->mode == IM_FALLING) {     // knocked off the hand by furniture it landed in: once more
        physics().teleport(item, hand + Vec3fp{ fp::from_int(0), milli_fp(mu(0.3f)), fp::from_int(0) }, game::W_entities().world(item).rot);
        game::world_cmd_game(OP_GRAB, g_pl, item, 0, 0, 0);
        ticks(1);
    }
    if (P(g_pl)->held != item)
        std::printf("  (fetch: %s not taken: at %.2f %.2f %.2f active %d parent %d (keeper's room root %d), keeper at %.2f %.2f %.2f, mode %d)\n",
                    object_name(item), X(item, 0), X(item, 1), X(item, 2), active(item) ? 1 : 0,
                    game::W_entities().parent(item), state_of<RoomState>(T.room, room_of(g_pl)) ? state_of<RoomState>(T.room, room_of(g_pl))->root : -9,
                    X(g_pl, 0), X(g_pl, 1), X(g_pl, 2), int(it->mode));
}
inline void place(int slot) {
    go_to(slot);                                             // before the slot, hand on it
    bring_held_along(P(g_pl), g_pl);                         // (the test walks between rooms without a door)
    ticks(1);
    game::world_cmd_game(OP_PLACE, g_pl, slot, 0, 0, 0);
    ticks(1);
}
inline void through(const char* door) { use(E(door)); ticks(2); }
// every item in the scene by catalogue id
inline int item_named(const char* id) {
    // a book cut into VOLUMES: its id names its primary volume (catalogue find_item)
    const int ci = catalog().find_item(id);
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat >= 0 && it->cat == ci) return comps.instance_entity(u32(T.item), i);
    }
    std::printf("  (no item \"%s\")\n", id);
    return -1;
}
// every volume of a book (writing/works/volumes.json), in series order; a whole book is its own one volume
inline std::vector<int> volumes_of(const char* id) {
    std::vector<std::pair<int, int>> v;
    const uint32_t h = fact_hash(id);
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat < 0) continue;
        const ItemDef& d = catalog().items[it->cat];
        if (d.book_hash == h || (!d.book_hash && !std::strcmp(d.id, id))) v.push_back({ d.set_index, comps.instance_entity(u32(T.item), i) });
    }
    std::sort(v.begin(), v.end());
    std::vector<int> out;
    for (auto& x : v) out.push_back(x.second);
    return out;
}
inline ShelfKey key_of(int item) {
    ShelfKey k{};
    const ItemState* it = I(item);
    if (it && it->cat >= 0) {
        const ItemDef& d = catalog().items[it->cat];
        k.call = d.call; k.has_div = d.has_div; k.div_year = d.div_year; k.set_index = d.set_index;
    }
    return k;
}
inline bool takes(const SlotState* s, int item) {
    const ItemState* it = I(item);
    const SlotRule* r = slot_rule(s->rule_idx);
    return r && it && it->cat >= 0 && slot_rule_accepts(*r, catalog(), catalog().items[it->cat]);
}
// its HOME: a slot whose rule takes it, at its place in the run (the Keeper's Order: the books the
// run takes, in shelf order, fill its slots left to right), -1
inline int home_of(int item, bool shelf_only = false) {
    auto& comps = game::W_comps();
    int first = -1;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int se = comps.instance_entity(u32(T.slot), i);
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (!takes(s, item)) continue;
        const SlotRule* r = slot_rule(s->rule_idx);
        if (r && r->kind == RULE_ID) {                        // a hook, a well, a cage place: named for this one
            if (!shelf_only) return se;
            continue;                                         // asked for its shelf (the Catalogue's volumes, off the lectern)
        }
        if (s->run_name < 0) { if (s->occupant < 0 || s->occupant == item) return se; continue; }
        if (first < 0) first = se;
    }
    if (first < 0) return -1;
    const SlotState* s0 = S(first);
    std::vector<std::pair<int, int>> run;                 // (order, slot) of the run
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->run_name == s0->run_name) run.push_back({ s->order, comps.instance_entity(u32(T.slot), i) });
    }
    std::sort(run.begin(), run.end());
    std::vector<int> books;                               // what the run takes, in shelf order
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int ie = comps.instance_entity(u32(T.item), i);
        const ItemState* it = I(ie);
        const SlotState* at = (it && it->mode == IM_SLOTTED && ie != item) ? S(it->slot) : nullptr;
        if (at && at->run_name != s0->run_name && at->status == SLOT_CORRECT) continue;   // home elsewhere (Wen's shelf)
        if (!takes(s0, ie)) continue;
        bool named_home = false;                          // a place named for it (the Register Case): not this run's
        for (u32 k = 0, m = comps.instance_count(u32(T.slot)); k < m && !named_home && !shelf_only; ++k) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), k));
            const SlotRule* r = slot_rule(s->rule_idx);
            named_home = r && r->kind == RULE_ID && takes(s, ie);
        }
        if (!named_home || ie == item) books.push_back(ie);
    }
    std::sort(books.begin(), books.end(), [](int a, int b) {
        const int c = shelf_order_cmp(key_of(a), key_of(b));
        return c != 0 ? c < 0 : a < b;
    });
    const size_t rank = size_t(std::find(books.begin(), books.end(), item) - books.begin());
    return rank < run.size() ? run[rank].second : first;
}
inline bool shelve_one(const char* id, bool shelf_only);
// SHELVE a book: every one of its volumes, each to its home (a whole book is one)
inline bool shelve(const char* id, bool shelf_only = false) {
    const std::vector<int> vols = volumes_of(id);
    if (vols.size() <= 1) return shelve_one(id, shelf_only);
    bool ok = true;
    for (int e : vols) ok = shelve_one(catalog().items[I(e)->cat].id, shelf_only) && ok;
    return ok;
}
inline bool shelve_one(const char* id, bool shelf_only) {
    const int b = item_named(id);
    const int h = home_of(b, shelf_only);
    if (b < 0 || h < 0) { std::printf("  (no home for %s)\n", id); return false; }
    if (I(b)->mode == IM_SLOTTED && I(b)->slot == h) return true;
    fetch(b);
    const bool held = P(g_pl)->held == b;
    place(h);
    ticks(2);
    const bool ok = I(b)->mode == IM_SLOTTED && I(b)->slot == h;
    if (!ok) {
        int kind = 0;
        const SlotState* hs = S(h);
        const int occ = hs ? hs->occupant : -1;
        std::printf("  (shelving %s failed: held after fetch %d, mode %d, active %d, slot %s at %.1f %.1f %.1f, keeper at %.1f %.1f %.1f; "
                    "the slot holds %s; the last word: \"%s\")\n",
                    id, held ? 1 : 0, int(I(b)->mode), active(b) ? 1 : 0, object_name(h), X(h, 0), X(h, 1), X(h, 2),
                    X(g_pl, 0), X(g_pl, 1), X(g_pl, 2), occ >= 0 && I(occ) && I(occ)->cat >= 0 ? catalog().items[I(occ)->cat].id : "nothing",
                    message_text(0, &kind));
    }
    return ok;
}
inline int room_pct(const char* id) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        const auto* r = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
        if (r->room_idx >= 0 && !std::strcmp(catalog().rooms[r->room_idx].id, id)) return r->restoration;
    }
    return -1;
}
inline bool room_open(const char* id) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        const auto* r = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
        if (r->room_idx >= 0 && !std::strcmp(catalog().rooms[r->room_idx].id, id)) return r->unlocked != 0;
    }
    return false;
}
inline bool solved(const char* puzzle) {
    const int i = catalog().find_puzzle_name(catalog().names.find(puzzle));
    return i >= 0 && bit_get(reinterpret_cast<const uint32_t*>(library()->solved_bits), i);
}
inline void learn(const char* spell_or_fact, int how) {    // how: 0 knowledge, 2 spell part, 3 spell
    game::world_cmd_game(OP_CARRY, g_pl, how, int(fact_hash(spell_or_fact)), 0, 0);
    ticks(1);
}

inline void grant(const char* key, int n) {
    Amounts a;
    a.add(ledger_key(catalog().ledger, key), n);
    ledger_grant(a);
}
// every book (writing's "room") of a room, in the scene
inline std::vector<int> books_of(const char* room) {
    std::vector<int> v;
    const int ri = catalog().find_room(room);
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat >= 0 && catalog().items[it->cat].home_room == ri && ri >= 0) v.push_back(comps.instance_entity(u32(T.item), i));
    }
    return v;
}
// take it up, open it (reading it through), close it and set it down
inline void read_book(int item) {
    fetch(item);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    ticks(1);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
    ticks(2);
}
inline void kindle(int lamp) {
    go_to(lamp);
    game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("kindle")), lamp, 0, 0);
    ticks(2);
}
inline bool body_has(CurseKind k) {
    PlayerState* p = P(g_pl);
    const CurseView cv{ p->curse_def, p->curse_src, p->curse_ticks };
    return curse_has_kind(cv, catalog().curses, catalog().curse_count, k);
}
inline void turn_to(const char* wheel, int face) {
    const int w = E(wheel);
    for (int k = 0; k < 30 && U(w) && U(w)->face != face; ++k) use(w);
}
inline float dist(int a, int b) {
    const float dx = X(a, 0) - X(b, 0), dy = X(a, 1) - X(b, 1), dz = X(a, 2) - X(b, 2);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
// set a thing down on a station (a recipe's inputs are the loose things lying within its reach)
inline void set_by(int station, int item) {
    fetch(item);
    game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
    ticks(1);
    physics().teleport(item, world_pos(station) + Vec3fp{ fp::from_int(0), milli_fp(mu(0.1f)), fp::from_int(0) }, game::W_entities().world(item).rot);
    ticks(10);
}
inline int flags_set() {
    int n = 0;
    for (int i = 0; i < MM_FLAG_CAP; ++i) n += library()->flags[i] != 0;
    return n;
}
inline int shelve_room(const char* room) {
    int missing = 0;
    for (int b : books_of(room)) {
        const ItemState* it = I(b);
        if (it->mode == IM_SLOTTED && S(it->slot) && S(it->slot)->status == SLOT_CORRECT) continue;
        const ItemDef& d = catalog().items[it->cat];
        if (d.found_room >= 0 && d.found_room != d.home_room && !room_unlocked_idx(d.found_room)) continue;   // waits (rooms.md rule)
        // its shelf when it has one (the Return Rite's id place is the Returns' slot lip: an ending, not its home)
        if (!shelve(d.id, d.has_call && home_of(b, true) >= 0)) ++missing;
    }
    ticks(3);
    return missing;
}

// a room short of 100 %: which of its slots are not correct, and what is in them (a diagnosis line per slot)
inline void report_room(const char* room) {
    const int ri = catalog().find_room(room);
    auto& comps = game::W_comps();
    int shown = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n && shown < 12; ++i) {
        const int se = comps.instance_entity(u32(T.slot), i);
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->room_idx != ri || s->status == SLOT_CORRECT) continue;
        const ItemState* it = s->occupant >= 0 ? I(s->occupant) : nullptr;
        std::printf("    (%s: slot %s run %s order %d status %d, holds %s)\n", room, game::W_table().get_str(u32(s->rule)),
                    game::W_table().get_str(u32(s->run)), int(s->order), int(s->status),
                    it && it->cat >= 0 ? catalog().items[it->cat].id : "nothing");
        ++shown;
    }
}

// ---- THE BOOT: the slice scene read, the project's settings (its sim rate, or MM_SIM_HZ; the ADVANCED physics
//      model; the caps; the heaps), the engine up and the scene loaded. False, with the reason printed ----
inline bool playthrough_boot(const char* bsb_path) {
    {
        FILE* f = std::fopen(bsb_path, "rb");
        if (!f) { std::printf("no %s: author it with tools/author_slice.py\n", bsb_path); return false; }
        unsigned char buf[65536];
        size_t n;
        g_bsb.clear();
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) g_bsb.insert(g_bsb.end(), buf, buf + n);
        std::fclose(f);
    }
    int hz = 30;
    if (const char* env = std::getenv("MM_SIM_HZ")) hz = std::atoi(env);
    bliss_set_sim_hz(hz > 0 ? hz : 30);
    bliss_set_physics_model(1);
    const struct { const char* k; int v; } caps[] = { { "entities", SCENE_OBJECTS }, { "colliders", SCENE_COLLIDERS }, { "collider_pairs", 49152 },
        { "strings", SCENE_STRINGS }, { "strings_kb", 1536 }, { "scene_kb", 12288 }, { "save_kb", 98304 },
        { "physics_bodies", 8192 }, { "physics_colliders", 16384 }, { "physics_pairs", 32768 },
        { "component:MMRoom", 64 },
        { "scene_roots", 4096 }, { "renders", 24000 }, { "component:MMItem", SCENE_ITEMS }, { "component:MMSlot", SCENE_ITEMS },
        { "component:MMUse", 256 }, { "component:MMDoor", 160 }, { "component:MMLamp", 384 }, { "component:MMReveal", 256 },
        { "component:AudioSource", 384 }, { "component:PointLight", 768 },
        { "component:ConvexHull", 512 } };
    for (const auto& c : caps) if (!bliss_set_cap(c.k, c.v)) { std::printf("the cap %s was refused\n", c.k); return false; }
    // THE PROJECT'S OWN CAPS AND HEAPS (project.json "caps", "heaps": what the shell boots the game with) over the list
    // above, so a scene that outgrows a cap here (once: 1,021 convex hulls past a pool of 512, silently
    // solid boxes) is not played under the wrong ones
    int heaps[5] = { 8, 192, 32, 4, 8 };
#ifdef MM_PROJECT_DIR
    if (FILE* f = std::fopen(MM_PROJECT_DIR "/project.json", "rb")) {
        std::vector<char> t;
        char buf[65536];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) t.insert(t.end(), buf, buf + n);
        std::fclose(f);
        size_t at = t.size() >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB && (unsigned char)t[2] == 0xBF ? 3 : 0;
        int32_t nv = 0, ns = 0;
        json_measure(t.data() + at, int32_t(t.size() - at), &nv, &ns);
        std::vector<JVal> vals(size_t(nv) + 8);
        std::vector<char> strs(size_t(ns) + 8);
        JDoc d;
        d.vals = vals.data(); d.cap = nv + 8; d.strs = strs.data(); d.str_cap = ns + 8;
        if (json_parse(d, t.data() + at, int32_t(t.size() - at))) {
            const JVal* root = d.at(d.root);
            int set = 0;
            for (const JVal* c = d.first(d.get(root, "caps")); c; c = d.next(c)) {
                if (c->type == J_NUM) set += bliss_set_cap(c->key, int(jint(c))) ? 1 : 0;
                else if (c->type == J_OBJ && !std::strcmp(c->key, "components"))
                    for (const JVal* k = d.first(c); k; k = d.next(k)) {
                        char nm[96];
                        std::snprintf(nm, sizeof(nm), "component:%s", k->key);
                        set += bliss_set_cap(nm, int(jint(k))) ? 1 : 0;
                    }
            }
            if (const JVal* h = d.get(root, "heaps")) {
                heaps[0] = int(d.num(h, "persistent", heaps[0])); heaps[1] = int(d.num(h, "sim", heaps[1]));
                heaps[2] = int(d.num(h, "asset", heaps[2]));      heaps[3] = int(d.num(h, "frame", heaps[3]));
                heaps[4] = int(d.num(h, "debug", heaps[4]));
            }
            std::printf("playthrough: %d caps and the heaps from project.json\n", set);
        }
    }
#endif
    // the project's heaps (MB): the advanced model's solver buffers come from the sim heap
    if (!bliss_init_config(heaps[0], heaps[1], heaps[2], heaps[3], heaps[4]) || !bliss_init()) { std::printf("the engine did not start\n"); return false; }
    if (!catalog_ok()) { std::printf("catalogue: %s\n", catalog_error()); return false; }
    if (!load_scene()) { std::printf("the scene did not load\n"); return false; }
    ticks(3);
    g_pl = find_object("Librarian");
    if (g_pl < 0 || !library() || !library()->started) { std::printf("no keeper, or the game did not start\n"); return false; }
    return true;
}
