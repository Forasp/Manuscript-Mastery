// THE LIBRARY'S SYSTEMS (simulation, once per tick after the components):
//
//   1. reveals   puzzle-shown/hidden objects keep the visibility the save says
//   2. slots     each HomeSlot's verdict: empty, correct, wrong — by its rule
//   3. runs      ordered rows: a correct book out of order is MISORDERED
//   4. rooms     restoration %, milestones (renown), darkness, unlock conditions (+ their cost)
//   5. lamps     lit and not snuffed -> a Light on the object follows
//   6. puzzles   the condition graph over all of the above; effects on solve
//   7. curses    per-body timers run down
//
// Puzzle and flag state is kept BY NAME HASH, not by index, so a save survives the data
// gaining, losing or reordering puzzles.
#include "mm_world.h"
#include "mm_physics.h"

#include "../bliss/game/game_registry.h"
#include "../bliss/game/world_api.h"
#include "../bliss/engine/core/prof.h"   // (the tick split by system: the engine profiler's zones, read by the slice)

#include <cstdio>
#include <cstring>
#include <vector>
#include <unordered_map>

namespace mm {

namespace {

int g_library_e = -1;

// ---- runs, rebuilt each tick ----
// VOLUME ROOMS (2026-11-27): a stratum's run of one form goes through several cases (two hundred places and more), and
// the house has well over a hundred runs; a slot past either cap is not judged at all, so the slice test checks none is
// (no cap since 2026-12-03, the gate on e2a0e89e: 14 runs hold more than 512 places, the largest 1,069, and their 3,275
// places past 512 went unjudged once their rooms were resident; one flat table now, sized to the slots there are)
struct Run {
    int name = -1;
    int n = 0;
    int off = 0;                         // where its places start in g_run_slot_e / g_run_order
    uint8_t state = 0;
};
std::vector<Run> g_runs;
int g_run_count = 0;
std::vector<int> g_run_slot_e;           // every run's places, run after run, each in shelf order
std::vector<i32> g_run_order;
std::vector<int> g_slot_run;             // per slot instance: its run (-1 none), this tick
// A SLOT'S VERDICT ON WHAT IT HOLDS, KEPT (round 41's tick split: step 2 asked slot_rule_accepts -- item_destination -- of
// every occupied slot every tick, 4 -> 85 ms a tick over the slice as the house filled): the verdict is the rule's and the
// book's alone, so it is asked again only when the slot's occupant, the occupant's catalogue entry or the rule changes.
// Derived from the sim's state only (every peer agrees); cleared with a new scene
struct SlotVerdict { int occ = -1; int cat = -1; int rule = -1; bool ok = false; };
std::vector<SlotVerdict> g_slot_verdict;
std::vector<ShelfKey> g_run_keys;        // the judging's scratch, as long as the longest run
std::vector<char> g_run_in;
int g_run_overflow = 0;                  // slots this tick that no run could take (a cap above)
int g_thresholds[128];                   // the portals' threshold rings ("Portal Threshold"), -1 until looked up
int g_threshold_n = -1;

// ---- ITEM_SHELVED'S INDEX (the boot CPU profile on 36e5c4c1: item_shelved scanned every MMItem for every condition
//      that asked it, 1.3 s of the first 4 s after game_ready and 2.6 s of the next 40): one pass over the items gives
//      every name's "a copy of it was shelved" and every book's volumes shelved / in all. Built when first asked after a
//      sim tick, a claim (item_flags_changed), an item's catalogue entry set, a new scene, or a change in the item count;
//      the sim's own state only, so every peer agrees ----
struct ShelvedIndex {
    bool valid = false;
    u64 tick = 0; u32 count = 0;
    std::unordered_map<int, char> claimed;                    // name id -> a copy of it was shelved
    std::unordered_map<u32, std::pair<int, int>> book;        // book hash -> (volumes, volumes shelved)
    int books_found = 0, books_shelved = 0;                   // books taken up at least once / shelved right at least once
};
ShelvedIndex g_shelved;
const ShelvedIndex& shelved_index() {
    auto& comps = game::W_comps();
    const u32 n = T.item >= 0 ? comps.instance_count(u32(T.item)) : 0;
    const LibraryState* lib = library();
    const u64 tick = lib ? u64(lib->tick_count) : 0;
    if (g_shelved.valid && g_shelved.tick == tick && g_shelved.count == n) return g_shelved;
    BootScope bs(BP_SHELVED_INDEX);
    g_shelved.claimed.clear();
    g_shelved.book.clear();
    g_shelved.books_found = g_shelved.books_shelved = 0;
    const Catalog& cat = catalog();
    for (u32 i = 0; i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat < 0) continue;
        const ItemDef& d = cat.items[it->cat];
        const bool on = (it->flags & IF_SHELVE_CLAIMED) != 0;
        if (on) g_shelved.claimed[d.name_id] = 1;
        if (d.is_book) { g_shelved.books_found += (it->flags & IF_FOUND) ? 1 : 0; g_shelved.books_shelved += on ? 1 : 0; }
        if (d.book_hash) { auto& vb = g_shelved.book[d.book_hash]; ++vb.first; if (on) ++vb.second; }
    }
    g_shelved.valid = true; g_shelved.tick = tick; g_shelved.count = n;
    return g_shelved;
}

// ---- a name -> entity cache for conditions (validated on use) ----
int g_name_ent[NameTable::CAP];
bool g_name_cache_ready = false;
int entity_named(int name_idx) {
    if (name_idx < 0 || name_idx >= NameTable::CAP) return -1;
    if (!g_name_cache_ready) { for (int& v : g_name_ent) v = -2; g_name_cache_ready = true; }
    const char* nm = catalog().names.at(name_idx);
    int e = g_name_ent[name_idx];
    if (e >= 0 && game::W_entities().is_object(e) && !std::strcmp(object_name(e), nm)) return e;
    if (e == -1) return -1;          // known absent this scene
    e = find_object(nm);
    g_name_ent[name_idx] = e;
    return e;
}

bool has_hash(const i32* arr, int cap, u32 h) {
    for (int i = 0; i < cap; ++i) if (u32(arr[i]) == h) return true;
    return false;
}
bool add_hash(i32* arr, int cap, u32 h) {
    if (!h || has_hash(arr, cap, h)) return false;
    for (int i = 0; i < cap; ++i) if (arr[i] == 0) { arr[i] = i32(h); return true; }
    return false;
}

} // namespace
RoomState* room_state_idx(int room_idx) {
    if (room_idx < 0 || T.room < 0) return nullptr;
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        auto* r = static_cast<RoomState*>(comps.instance_state(u32(T.room), i));
        if (r->room_idx == room_idx) return r;
    }
    return nullptr;
}
int room_entity_idx(int room_idx) {
    if (room_idx < 0 || T.room < 0) return -1;
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i)
        if (static_cast<const RoomState*>(comps.instance_state(u32(T.room), i))->room_idx == room_idx) return comps.instance_entity(u32(T.room), i);
    return -1;
}
namespace {

struct WorldFacts final : Facts {
    int body = -1;                 // >= 0: "knows" asks this body only (a margin note shows to its reader)
    int season() const override { return clock_now_world().season; }
    int day() const override { return clock_now_world().day; }
    int hour() const override { return clock_now_world().hour; }
    int slot_state(int name) const override {
        const SlotState* s = state_of<SlotState>(T.slot, entity_named(name));
        return s ? s->status : -1;
    }
    bool item_in_slot(int item, int slot) const override {
        const SlotState* s = state_of<SlotState>(T.slot, entity_named(slot));
        if (!s || s->occupant < 0) return false;
        const ItemState* it = state_of<ItemState>(T.item, s->occupant);
        return it && it->cat >= 0 && catalog().items[it->cat].name_id == item;
    }
    int run_state(int run) const override {
        for (int i = 0; i < g_run_count; ++i) if (g_runs[i].name == run) return g_runs[i].state;
        return 0;
    }
    bool light_on(int lamp) const override {
        const LampState* l = state_of<LampState>(T.lamp, entity_named(lamp));
        return l && l->effective;
    }
    // (A BONUS ROOM, Reaction Mass, 2026-12-20: off the porter's alcove, the author's own novel still being written; it keeps its
    //  own % but is in neither sum below, so it never holds up the ending or a threshold)
// THE LIBRARY COMPLETE: every room of the index at 100 % (and unlocked), the Lodestone Stack included (design ruling,
    // 2026-11-27, writing #14: always required; nothing is optional); test rooms never. A room the scene has no MMRoom for is not complete (the slice is not the house).
    // THE HOUSE SO FAR (design ruling, 2026-11-27): every room of the index (test rooms never), its places put right / its places
    int library_pct() const override {
        const Catalog& cat = catalog();
        i64 right = 0, total = 0;
        for (int i = 0; i < cat.room_count; ++i) {
            if (cat.rooms[i].test || cat.rooms[i].bonus) continue;   // (a bonus room counts for itself alone)
            if (const RoomState* rs = room_state_idx(i)) { right += rs->slots_correct; total += rs->slots_total; }
        }
        return total > 0 ? int(right * 100 / total) : 0;
    }
    bool library_complete() const override {
        const Catalog& cat = catalog();
        int counted = 0;
        for (int i = 0; i < cat.room_count; ++i) {
            const RoomDef& r = cat.rooms[i];
            if (r.test || r.bonus) continue;
            const RoomState* rs = room_state_idx(i);
            if (!rs || !rs->unlocked || rs->restoration < 100) return false;
            ++counted;
        }
        return counted > 0;
    }
    int rung_tail(int group, int32_t* out, int cap) const override {
        const LibraryState* lib = library();
        if (!lib) return 0;
        int n = 0;
        for (int i = 0; i < lib->rung_n && i < 16; ++i)
            if (lib->rung_group[i] == group && n < cap) out[n++] = lib->rung_bell[i];
        return n;
    }
    // every word wheel of the group shows its answer face (a group no wheel belongs to: false)
    bool wheels_set(int group) const override {
        auto& comps = game::W_comps();
        if (T.use < 0) return false;
        int seen = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.use)); i < n; ++i) {
            const auto* u = static_cast<const UseState*>(comps.instance_state(u32(T.use), i));
            if (u->kind != UK_WHEEL || u->group != group) continue;
            const int faces = u->faces / 1000 > 0 ? u->faces / 1000 : 1;
            if (u->face % faces != (u->answer / 1000) % faces) return false;
            ++seen;
        }
        return seen > 0;
    }
    int room_restoration(int room) const override {
        const RoomState* r = room_state_idx(catalog().find_room_name(room));
        return r ? r->restoration : 0;
    }
    bool room_unlocked(int room) const override {
        const RoomState* r = room_state_idx(catalog().find_room_name(room));
        return r && r->unlocked;
    }
    bool puzzle_solved(int puzzle) const override {
        const int i = catalog().find_puzzle_name(puzzle);
        const LibraryState* lib = library();
        return i >= 0 && lib && has_hash(lib->solved, MM_SOLVED_CAP, name_hash(catalog().puzzles[i].id));
    }
    bool flag(int name) const override {
        const LibraryState* lib = library();
        return lib && has_hash(lib->flags, MM_FLAG_CAP, name_hash(catalog().names.at(name)));
    }
    int32_t ledger(int key) const override { return ledger_balance(key); }
    bool holding(int item) const override {
        auto& comps = game::W_comps();
        const uint32_t book = item >= 0 ? fact_hash(catalog().names.at(item)) : 0;   // or any volume of that book
        for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
            const auto* p = static_cast<const PlayerState*>(comps.instance_state(u32(T.player), i));
            const ItemState* it = state_of<ItemState>(T.item, p->held);
            if (!it || it->cat < 0) continue;
            const ItemDef& d = catalog().items[it->cat];
            if (d.name_id == item || (d.book_hash && d.book_hash == book)) return true;
        }
        return false;
    }
    bool knows(uint32_t h) const override {
        auto& comps = game::W_comps();
        if (body >= 0) {
            PlayerState* p = state_of<PlayerState>(T.player, body);
            if (!p) return false;
            SpellView sv = spell_view(p);
            return knowledge_knows(knowledge_view(body), h) || spells_knows(sv, h) || spells_knows_part(sv, h);
        }
        for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
            auto* p = static_cast<PlayerState*>(comps.instance_state(u32(T.player), i));
            SpellView sv = spell_view(p);
            if (knowledge_knows(knowledge_view(comps.instance_entity(u32(T.player), i)), h) || spells_knows(sv, h) || spells_knows_part(sv, h)) return true;
        }
        return false;
    }
    bool item_shelved(int item) const override {
        // a book cut into VOLUMES is shelved when every one of its volumes has been (the series, together)
        BootScope bs(BP_ITEM_SHELVED);
        const ShelvedIndex& ix = shelved_index();
        if (ix.claimed.count(item)) return true;
        const auto b = ix.book.find(fact_hash(catalog().names.at(item)));
        return b != ix.book.end() && b->second.first > 0 && b->second.second == b->second.first;
    }
    bool beam(int window, int target, const Facts::BeamParams& bp) const override {
        const int we = entity_named(window), te = entity_named(target);
        if (we < 0 || te < 0) return false;
        // the hour, in milli hours (0..24000), and the band (wrapping past midnight)
        const i32 mh = clock_now_world().time_milli * 24;
        const i32 a = bp.milli_hour_from, b = bp.milli_hour_to;
        const bool in = a <= b ? (mh >= a && mh < b) : (mh >= a || mh < b);
        if (!in) return false;
        const i32 span = a <= b ? b - a : 24000 - a + b;
        const i32 into = mh >= a ? mh - a : mh + 24000 - a;
        // the light's direction: the window's forward (+Z), level, swept across the band
        Vec3fp fwd = bliss::q_rotate(game::W_entities().local(we).rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(1) });
        fwd.y = fp::from_int(0);
        if (fwd.x.raw == 0 && fwd.z.raw == 0) return false;
        fwd = bliss::fp_normalize(fwd);
        const i64 frac_milli = i64(into) * 1000 / (span > 0 ? span : 1);                  // 0..1000 through the band
        const i64 deg_milli = i64(bp.sweep_deg) * (frac_milli - 500);                        // -sweep/2 .. +sweep/2
        const u32 turn = u32(deg_milli * 11930464LL / 1000);                                 // degrees -> bam (2^32 / 360)
        const fp c = bliss::fp_cos(turn), s = bliss::fp_sin(turn);
        const Vec3fp dir = { fwd.x * c + fwd.z * s, fp::from_int(0), fwd.z * c - fwd.x * s };
        Vec3fp d = world_pos(te) - world_pos(we);
        d.y = fp::from_int(0);
        const fp along = d.x * dir.x + d.z * dir.z;
        const fp aside = bliss::fp_abs(d.x * dir.z - d.z * dir.x);
        return along.raw > 0 && along <= milli_fp(UM(bp.reach_mm)) && aside <= milli_fp(UM(bp.width_mm / 2));
    }
    // THE OBJECTIVES' COUNTS (design ruling, 2026-12-13): books, not documents (the letter in hand at a new game is no first book)
    int books_found() const override { return shelved_index().books_found; }
    int books_shelved() const override { return shelved_index().books_shelved; }
    bool room_seen(int room) const override { return mm::room_seen(catalog().find_room_name(room)); }
    bool door_open(int door) const override {
        const Catalog& cat = catalog();
        const int di = cat.find_door_hash(fact_hash(cat.names.at(door)));
        if (di < 0) return false;
        const DoorDef& dd = cat.doors[di];
        return dd.lock < 0 || cond_eval(cat.conds, dd.lock, *this);
    }
    int musings_found() const override { return musings_found_count(); }
    int musings_total() const override { return catalog().musings_total; }
    uint32_t ending() const override { const LibraryState* lib = library(); return lib ? u32(lib->ending) : 0u; }
    bool all_rooms_restored() const override {
        auto& comps = game::W_comps();
        int n = 0;
        for (u32 i = 0, m = comps.instance_count(u32(T.room)); i < m; ++i) {
            const auto* rs = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
            if (rs->slots_total <= 0) continue;
            if (rs->restoration < 100) return false;
            ++n;
        }
        return n > 0;
    }
    bool item_read(int item) const override {
        BLISS_PROF_SCOPE("mm.item_read");                 // (nested in mm.cond: every item scanned per read condition)
        // a book cut into VOLUMES (its id names the book): read once any of its volumes has been
        auto& comps = game::W_comps();
        const uint32_t book = item >= 0 ? fact_hash(catalog().names.at(item)) : 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->cat < 0 || !(it->flags & IF_READ)) continue;
            const ItemDef& d = catalog().items[it->cat];
            if (d.name_id == item || (d.book_hash && d.book_hash == book)) return true;
        }
        return false;
    }
};

void set_shown(int e, bool on) {
    if (e < 0) return;
    if (RevealState* r = state_of<RevealState>(T.reveal, e)) { r->shown = on ? 1 : 0; r->inited = 1; }
    else game::W_entities().set_active(e, on);       // not save-safe: give the object an MMReveal
}

} // namespace

void object_shown_set(int e, bool on) { set_shown(e, on); }   // (a puzzle's activate / deactivate, for tests)
int runs_overflowed() { return g_run_overflow; }
int library_pct_now() { WorldFacts f; return f.library_pct(); }

void sleep_to_dawn() {
    LibraryState* lib = library();
    if (!lib) return;
    sfx(SFX_COT);
    sfx(SFX_DAWN, -1, 1500);
    lib->clock_ticks = i32(clock_next_dawn(clock_rules(), lib->clock_ticks));
    const ClockNow now = clock_now_world();
    message(MSG_PUZZLE, "You sleep, and wake at dawn: day %d.", int(now.day) + 1);
    pet_on_sleep();
}

// THE KEEPER'S BED (GDD §4.15): a proper night, eight hours on the clock (the cot in the porter's
// corner still jumps to the next dawn). A dawn slept through rings as one.
void sleep_hours(int hours) {
    LibraryState* lib = library();
    if (!lib || hours <= 0) return;
    const ClockRules r = clock_rules();
    const int64_t from = lib->clock_ticks, to = clock_after_hours(r, from, hours);
    sfx(SFX_COT);
    if (clock_dawn_between(r, from, to)) sfx(SFX_DAWN, -1, 1500);
    lib->clock_ticks = i32(to);
    const ClockNow now = clock_now_world();
    message(MSG_PUZZLE, "You sleep %d hours and wake at %02d:%02d, day %d.", hours, int(now.hour), int(now.minute), int(now.day) + 1);
    pet_on_sleep();
    pet_on_waking();
}

void apply_effects(const PuzzleDef& pz) { apply_effect_list(pz.effects, pz.effect_count); }

// the window's light through the day (minutes of the day; milli of the midday intensity; colour milli)
struct DayKey { i32 at, k, r, g, b; };
constexpr DayKey DAY[] = {
    { 0, 120, 550, 620, 1000 }, { 300, 120, 550, 620, 1000 },     // night: a cool glimmer
    { 390, 650, 1000, 780, 580 },                                 // dawn
    { 540, 1000, 1000, 960, 880 }, { 960, 1000, 1000, 960, 880 }, // the day
    { 1110, 700, 1000, 620, 380 },                                // dusk
    { 1230, 120, 550, 620, 1000 }, { 1440, 120, 550, 620, 1000 },
};
void daylight_tick() {
    if (T.point_light < 0) return;
    auto& comps = game::W_comps();
    // every daylight in the house follows the clock (art's r34 shots: the skylights' fills washed Flett's beam out at
    // night): the bedroom's window, and every room's skylight and window fills
    constexpr int CAP = 256;
    static int stamp = -1, n = 0;
    static int ents[CAP];
    static i32 base[CAP];
    const int st = int(comps.instance_count(u32(T.room))) * 100003 + int(comps.instance_count(u32(T.point_light)));
    if (st != stamp) {                                       // a scene (re)loaded: find the windows again
        stamp = st;
        n = 0;
        for (u32 i = 0, m = comps.instance_count(u32(T.point_light)); i < m && n < CAP; ++i) {
            const int e = comps.instance_entity(u32(T.point_light), i);
            const char* nm = object_name(e);
            if (std::strcmp(nm, "Window Daylight") && std::strcmp(nm, "Skylight Fill") && std::strcmp(nm, "Window Fill")) continue;
            ents[n] = e;
            base[n] = comps.get_field(u32(T.point_light), e, 1);
            ++n;
        }
    }
    if (!n) return;
    const ClockNow now = clock_now_world();
    const i32 t = i32(now.hour) * 60 + i32(now.minute);
    int k = 0;
    while (k + 2 < int(sizeof(DAY) / sizeof(DAY[0])) && DAY[k + 1].at <= t) ++k;
    const DayKey& a = DAY[k];
    const DayKey& b = DAY[k + 1];
    const i32 span = b.at > a.at ? b.at - a.at : 1, u = t - a.at;
    auto mix = [&](i32 x, i32 y) { return x + (y - x) * u / span; };
    const i32 kk = mix(a.k, b.k), r = mix(a.r, b.r), g = mix(a.g, b.g), bl = mix(a.b, b.b);
    for (int i = 0; i < n; ++i) {
        const int e = ents[i];
        if (!comps.has(u32(T.point_light), e)) continue;
        const i32 want[4] = { base[i] * kk / 1000, r, g, bl };
        for (int f = 0; f < 4; ++f)
            if (comps.get_field(u32(T.point_light), e, 1 + f) != want[f]) comps.set_field(u32(T.point_light), e, 1 + f, want[f]);
    }
}

bool world_cond_of(int root, int body) {
    WorldFacts f;
    f.body = body;
    return cond_eval(catalog().conds, root, f);
}
bool world_cond(int root) {
    if (root < 0) return true;
    BLISS_PROF_SCOPE("mm.cond");                          // (nested: the puzzles', the doors', the recipes' conditions)
    WorldFacts facts;
    return cond_eval(catalog().conds, root, facts);
}

// THE WHEEL TURNS on the ending the keeper commits to (the first tried once the house is complete): the run ends on it, the
// house goes dark (the host begins NG+ after the held beat), and the last shelf's card stands where the keeper is
static void turn_the_wheel(LibraryState* lib) {
    if (!lib || lib->turning) return;
    lib->turning = 1;
    library_set_flag("wheel-turned");
    run_finish(u32(lib->ending));
    sfx_event("turning");
    // THE LAST SHELF'S BEAT (writing's endings check G14): the card of the ending committed to stands at the last shelf
    // filled, where the keeper is, before the dark (its look: writing's words, in its hand)
    if (lib->last_place_slot >= 0 && in_world(lib->last_place_slot)) {
        const bliss::Transform& w = game::W_entities().world(lib->last_place_slot);
        for (const char* card : { "It came. (pencil, beside your page)", "turn-together.beat" }) {
            const int ce = find_object(card);
            if (ce >= 0)
                game::world_set_world_pos_milli(ce, fp_milli(w.pos.x), fp_milli(w.pos.y) + 300, fp_milli(w.pos.z));
        }
    }
    const int ei = catalog().find_ending_hash(u32(lib->ending));   // (G17: the house goes dark; no wheel turns)
    if (ei >= 0 && !std::strcmp(catalog().endings[ei].id, "turn-together"))
        say(MSG_PUZZLE, "endings.turning_together", "The last book is home. The books lift, and the light holds.");
    else
        say(MSG_PUZZLE, "endings.turning", "The last book is home. Every book leaves its shelf, and the house goes dark.");
}

void apply_effect_list(const Effect* list, int count) {
    LibraryState* lib = library();
    for (int i = 0; i < count; ++i) {
        const Effect& fx = list[i];
        switch (fx.kind) {
        case FX_ACTIVATE: sfx(SFX_UNLOCK, entity_named(fx.target)); set_shown(entity_named(fx.target), true); break;
        case FX_DEACTIVATE: sfx(SFX_DOOR, entity_named(fx.target)); set_shown(entity_named(fx.target), false); break;
        case FX_GRANT: if (lib) ledger_earn(*reinterpret_cast<Ledger*>(lib->ledger), fx.target, fx.amount); break;
        case FX_FLAG: library_set_flag(catalog().names.at(fx.target)); break;
        case FX_UNLOCK_ROOM:
            if (RoomState* r = room_state_idx(catalog().find_room_name(fx.target))) r->unlocked = 1;
            break;
        case FX_LIGHT:
            if (LampState* l = state_of<LampState>(T.lamp, entity_named(fx.target))) l->lit = fx.amount ? 1 : 0;
            break;
        case FX_END_RUN: {
            // THE ENDINGS ARE NOT EXCLUSIVE (design ruling, 2026-11-27, writing #15): each try supersedes the last; the run ends,
            // and the last one tried lands at the Turning (FX_TURNING); ending-reached opens the outer doors. The wheel is
            // lore, never a mechanism (writing's endings check G16): nothing on screen says it turns
            if (!lib || lib->run_end) break;
            lib->ending = fx.target;
            library_set_flag("ending-reached");
            if (lib->wheel_ready) { turn_the_wheel(lib); break; }      // the house complete: this one is the turn's end
            const int ei = catalog().find_ending_hash(u32(fx.target));
            if (ei >= 0) say_kv(MSG_PUZZLE, "endings.tried", "{ending}. Nothing turns until the last shelf of your wing is filled.",
                                { "{ending}", catalog().endings[ei].name });
            break;
        }
        case FX_BAG: {                                  // the exemplar's bag grows (GDD §4.4: early, small, slow)
            PlayerState* host = state_of<PlayerState>(T.player, body_for_slot(0));
            if (host) {
                BagView bv = bag_view(host);
                const i32 before = host->bag_slots;
                bag_grow(bv, fx.target == 1 ? before + fx.amount : fx.amount);
                if (host->bag_slots > before)
                    message(MSG_GAIN, before ? "Your satchel has room for %d now." : "The satchel holds: room for %d books.", int(host->bag_slots));
                if (!before && host->bag_slots > 0 && catalog().spellbook.find_spell_hash(fact_hash("satchel")) >= 0) {
                    SpellView sv = spell_view(host);           // its upgrade tree opens (U), quietly: it is no working
                    const i32 h = i32(fact_hash("satchel"));
                    bool have = false;
                    for (int k = 0; k < sv.spells_cap; ++k) have = have || sv.spells[k] == h;
                    for (int k = 0; k < sv.spells_cap && !have; ++k) if (!sv.spells[k]) { sv.spells[k] = h; have = true; }
                }
            }
            break;
        }
        case FX_LEARN:
            body_learn(state_of<PlayerState>(T.player, body_for_slot(0)), u32(fx.target), "");
            break;
        case FX_SLEEP: if (list[i].amount > 0) sleep_hours(list[i].amount); else sleep_to_dawn(); break;
        case FX_REFINE: refine_fold(list[i].amount > 0 ? list[i].amount : 1); break;
        case FX_TEAR: {                                 // a page out: the book is torn (and no longer mended) until mended again
            const int ci = catalog().find_item(catalog().names.at(fx.target));
            auto& comps = game::W_comps();
            for (u32 k = 0, m = comps.instance_count(u32(T.item)); ci >= 0 && k < m; ++k) {
                auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), k));
                if (it->cat == ci) { it->flags |= IF_PAGE_OUT; it->flags &= ~IF_MENDED; }
            }
            break;
        }
        case FX_TURNING:
            // THE HOUSE COMPLETE (design ruling, 2026-12-02): every ending is open now (hold the wheel, write back, turn together); the
            // wheel waits for the keeper to commit to one -- the next tried ends the turn (FX_END_RUN, turn_the_wheel)
            if (lib && !lib->wheel_ready && !lib->turning) {
                lib->wheel_ready = 1;
                library_set_flag("wheel-ready");
                say(MSG_PUZZLE, "endings.ready", "The last book is home. Nothing turns yet: the wheel waits on how this turn ends.");
            }
            break;
        default: break;
        }
    }
}

namespace {

static_assert(sizeof(Ledger) == sizeof(i32) * MM_LEDGER_KEYS, "the library's ledger column is a Ledger");

// THE SEEDED MESS (GDD §4.13): the loose things on the floor of a room marked `mess` are moved to
// places drawn from the run seed and that room's own stream. A PILE MOVES WHOLE (design ruling, 2026-11-27c:
// a pile is a low heap of books lying flat, never a column of books on end): the floor's loose things
// are grouped first (each within 40 cm of another is one group: a heap, a fan, a book alone), and a
// group is moved and turned about the vertical as one, every thing keeping its own pose and its height
// above the floor (a flat book stays flat; nothing is dropped). A draw that puts any of a group inside
// static geometry (a wall, a bookcase side), on another pile, or where no keeper can get at it, is drawn again; with none found it stays put. Items are taken in attach order, so the
// layout is a pure function of the scene and the seed: every peer, every replay. What stands on
// furniture (a book on the desk, the register in the hopper, the case on the lectern) stays put.
// WHERE A KEEPER GETS TO ON A ROOM'S FLOOR: a half-metre grid, walked from inside each of its doors (or from a keeper in it) by where a body stands
// free with the floor under it, each step also clear half way. What is laid by the shuffle must lie within an arm's length
// of such a place with nothing solid between: the rooms' boxes are larger than the rooms, and what is beyond a wall or
// behind a bookcase is clear of everything too. Fixed point, the doors in attach order: the same on every peer
struct FloorWalk {
    static constexpr i32 CELL = 500, SPAN = 128;           // (mm; 64 m square about the room's middle)
    std::vector<uint8_t> at;                               // 1: walked
    std::vector<i32> walked;
    Vec3fp mid{};                                          // the room's middle, on its floor
    Vec3fp place(int i) const {
        return { mid.x + milli_fp(UM(CELL) * (i % SPAN - SPAN / 2)), mid.y, mid.z + milli_fp(UM(CELL) * (i / SPAN - SPAN / 2)) };
    }
    static bool floored(const Vec3fp& p) {                 // the room's floor is under it, within 10 cm
        const fp d = physics().cast_static(p + Vec3fp{ fp::from_int(0), milli_fp(UM(300)), fp::from_int(0) }, Vec3fp{ fp::from_int(0), fp::from_int(-1), fp::from_int(0) }, milli_fp(UM(1000)));
        return d > milli_fp(UM(200)) && d < milli_fp(UM(400));
    }
    static bool stands(const Vec3fp& p) { return physics().body_fits(p, milli_fp(UM(300))) && floored(p); }
    // `low`: the bottom of the room's box, a little under its floor; the floor itself is its doors'
    void walk(int room, const Vec3fp& low) {
        mid = low;
        bool found = false;
        at.assign(size_t(SPAN * SPAN), 0);
        walked.clear();
        auto& comps = game::W_comps();
        auto& ents = game::W_entities();
        auto take = [&](int x, int z) {
            if (x < 0 || z < 0 || x >= SPAN || z >= SPAN || at[size_t(z * SPAN + x)]) return;
            const int i = z * SPAN + x;
            if (!stands(place(i))) return;
            at[size_t(i)] = 1;
            walked.push_back(i);
        };
        auto from = [&](const Vec3fp& p) {                     // a place to start from, if it is on this room's ground floor
            const i64 dy = fp_milli(p.y - (found ? mid.y : low.y));
            // (the first: within 1.5 m of the box's bottom -- a box may reach a metre under its floor, the theatres'; a gallery's door at 3 m is not it)
            if (room_at(p) != room || dy > UM(found ? 100 : 1500) || dy < -UM(100)) return;
            if (!found) { found = true; mid.y = p.y; }
            const i32 x = i32((fp_milli(p.x - mid.x) + i64(UM(CELL)) * (SPAN / 2) + UM(CELL) / 2) / UM(CELL));
            const i32 z = i32((fp_milli(p.z - mid.z) + i64(UM(CELL)) * (SPAN / 2) + UM(CELL) / 2) / UM(CELL));
            for (int a = -1; a <= 1; ++a) for (int b = -1; b <= 1; ++b) take(x + a, z + b);
        };
        for (u32 k = 0, n = T.door >= 0 ? comps.instance_count(u32(T.door)) : 0; k < n; ++k) {
            const auto* d = static_cast<const DoorState*>(comps.instance_state(u32(T.door), k));
            const bliss::Transform& w = ents.world(comps.instance_entity(u32(T.door), k));
            const Vec3fp in = w.pos + bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) }) * milli_fp(d->spawn);
            from(Vec3fp{ in.x, w.pos.y, in.z });
        }
        for (u32 k = 0, n = walked.empty() && T.player >= 0 ? comps.instance_count(u32(T.player)) : 0; k < n; ++k)   // (no door: from a keeper in it)
            if (const int pe = comps.instance_entity(u32(T.player), k); in_world(pe)) from(world_pos(pe));
        for (size_t k = 0; k < walked.size(); ++k) {
            const int i = walked[k], x = i % SPAN, z = i / SPAN;
            static const int DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
            for (int d = 0; d < 4; ++d) {
                const Vec3fp half = place(i) + Vec3fp{ milli_fp(UM(CELL) / 2 * DX[d]), fp::from_int(0), milli_fp(UM(CELL) / 2 * DZ[d]) };
                if (physics().body_fits(half, milli_fp(UM(300)))) take(x + DX[d], z + DZ[d]);
            }
        }
    }
    bool in_reach(const Vec3fp& p) const {                 // `p` on the floor: seen from a standing eye no more than 1.3 m off
        const i32 x = i32((fp_milli(p.x - mid.x) + i64(UM(CELL)) * (SPAN / 2) + UM(CELL) / 2) / UM(CELL));
        const i32 z = i32((fp_milli(p.z - mid.z) + i64(UM(CELL)) * (SPAN / 2) + UM(CELL) / 2) / UM(CELL));
        const Vec3fp to{ p.x, mid.y + milli_fp(UM(30)), p.z };   // (a book lying there, not above it: 8 cm looked over a candle stand's base)
        for (int b = -3; b <= 3; ++b) for (int a = -3; a <= 3; ++a) {
            const int cx = x + a, cz = z + b;
            if (cx < 0 || cz < 0 || cx >= SPAN || cz >= SPAN || !at[size_t(cz * SPAN + cx)]) continue;
            const Vec3fp eye = place(cz * SPAN + cx) + Vec3fp{ fp::from_int(0), milli_fp(UM(1600)), fp::from_int(0) };
            const Vec3fp v = to - eye;
            const i64 hx = fp_milli(v.x), hz = fp_milli(v.z);
            if (hx * hx + hz * hz > i64(UM(1300)) * UM(1300)) continue;
            const fp l = bliss::fp_length(v);
            // (a hit within 1.5 cm of it is the thing's own floor; 6 cm let a candle stand's base just before it count as nothing)
            if (physics().cast_static(eye, v * (fp::from_int(1) / l), l) >= l - milli_fp(UM(15))) return true;
        }
        return false;
    }
};
constexpr int MESS_TRIES = 64;
void lay_out_mess(LibraryState* lib) {
    auto& comps = game::W_comps();
    // ROOM BY ROOM (physics residency): a room's mess is laid the first tick it is live in this run -- its physics resident,
    // its statics there to lay against; a room nobody has entered keeps its authored mess until then
    bool any = false;
    for (u32 r = 0, nr = comps.instance_count(u32(T.room)); r < nr && !any; ++r) {
        const auto* rs = static_cast<const RoomState*>(comps.instance_state(u32(T.room), r));
        const int re = comps.instance_entity(u32(T.room), r);
        any = rs->mess >= 500 && rs->mess_run != lib->run_seed && in_world(room_root(re) >= 0 ? room_root(re) : re);
    }
    lib->mess_done = 1;
    if (!any) return;
    physics().begin_tick(0);                 // the static world as it stands now
    static i32 ent[2048], grp[2048];
    static i64 px[2048], pz[2048];
    // THE STAIRS KEPT CLEAR (round 26: a pile at the Catalogue Hall's grand stair's foot held the keeper at the bottom step;
    // the ramp's foot is below the 35 cm probe, so the static test never saw it): no pile within 4.5 m of a stair's middle
    static i64 stair_x[128], stair_z[128];
    int nstairs = 0;
    for (int e = 0, hi = int(game::W_entities().high_index()); e <= hi && nstairs < 128; ++e)
        if (game::W_entities().is_object(e) && std::strstr(object_name(e), " Stair_")) {   // (the pieces, "<Room> Stair_...", a dormant room's too)
            const Vec3fp w = world_pos(e);
            stair_x[nstairs] = fp_milli(w.x); stair_z[nstairs] = fp_milli(w.z); ++nstairs;
        }
    auto near_stair = [&](const Vec3fp& p) {
        const i64 x = fp_milli(p.x), z = fp_milli(p.z), r = UM(4500);
        for (int k = 0; k < nstairs; ++k) if ((x - stair_x[k]) * (x - stair_x[k]) + (z - stair_z[k]) * (z - stair_z[k]) < r * r) return true;
        return false;
    };
    for (u32 r = 0, nr = comps.instance_count(u32(T.room)); r < nr; ++r) {
        const int re = comps.instance_entity(u32(T.room), r);
        auto* rs = static_cast<RoomState*>(comps.instance_state(u32(T.room), r));
        if (rs->mess < 500 || rs->mess_run == lib->run_seed || !in_world(room_root(re) >= 0 ? room_root(re) : re)) continue;
        rs->mess_run = lib->run_seed;
        MessRng rng;
        mess_seed(rng, u32(lib->run_seed), name_hash(game::W_table().get_str(u32(rs->room_id))));
        const Vec3fp c = room_centre(re);
        const i32 mx = rs->half_x - UM(200), mz = rs->half_z - UM(200);    // keep 20 cm off the walls
        const fp floor = c.y - milli_fp(rs->half_y);
        // THE FLOOR'S OWN HEIGHT, from its doors (the walk's): a room's box may reach well under its floor -- the theatres' went to 1 m,
        // and every book on their floor stood more than 0.6 m above the box's bottom, so none was ever shuffled (the reach's seeds, 2026-12-20)
        static FloorWalk floor_walk;
        floor_walk.walk(re, Vec3fp{ c.x, floor, c.z });
        const fp on_floor = (floor_walk.walked.empty() ? floor : floor_walk.mid.y) + milli_fp(UM(600));
        int n = 0;
        for (u32 i = 0, ni = comps.instance_count(u32(T.item)); i < ni && n < 2048; ++i) {
            const int ie = comps.instance_entity(u32(T.item), i);
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->mode == IM_HELD || it->mode == IM_SLOTTED || !in_world(ie)) continue;
            if (room_at(world_pos(ie)) != re) continue;
            if (world_pos(ie).y - milli_fp(it->half_h) > on_floor) continue;
            const Vec3fp w = world_pos(ie);
            ent[n] = ie; grp[n] = n; px[n] = fp_milli(w.x); pz[n] = fp_milli(w.z);
            ++n;
        }
        // (over the real floor: the room's box goes some way under it, and a test from there met the floor itself every time,
        //  so every pile went to the last place drawn for it, whatever was there)
        const fp probe_y = floor_walk.mid.y + milli_fp(UM(350));
        // the groups: each joined to the first thing within 40 cm of it (single linkage; the lowest index leads)
        auto root = [&](int i) { while (grp[i] != i) i = grp[i] = grp[grp[i]]; return i; };
        const i64 near2 = i64(UM(400)) * i64(UM(400));
        for (int i = 0; i < n; ++i)
            for (int j = i + 1; j < n; ++j) {
                const i64 dx = px[i] - px[j], dz = pz[i] - pz[j];
                if (dx * dx + dz * dz > near2) continue;
                const int a = root(i), b = root(j);
                if (a != b) grp[a > b ? a : b] = a < b ? a : b;
            }
        // WHAT LIES WHERE, in a quarter-metre grid over the floor: a pile let down on another is pushed apart by the physics,
        // some of it into the floor. Every pile is looked for a place clear of all the others, moved already or not yet
        static std::unordered_map<i64, std::vector<int>> lies;
        lies.clear();
        const auto cell = [](i64 x, i64 z) { const i64 q = UM(250); return ((x + (i64(1) << 40)) / q) * 4000037LL + (z + (i64(1) << 40)) / q; };
        for (int i = 0; i < n; ++i) lies[cell(px[i], pz[i])].push_back(i);
        const auto room_for = [&](int g, i64 x, i64 z) {
            for (int a = -1; a <= 1; ++a) for (int b = -1; b <= 1; ++b) {
                const auto f = lies.find(cell(x + a * UM(250), z + b * UM(250)));
                if (f == lies.end()) continue;
                for (int o : f->second)
                    if (root(o) != g && (px[o] - x) * (px[o] - x) + (pz[o] - z) * (pz[o] - z) < i64(UM(240)) * UM(240)) return false;
            }
            return true;
        };
        // the spot and four spots 12 cm round it, each a sphere of the thing's size just off the floor, and floor under each: a book rolls as it
        // settles, and one laid at the mouth of the Chapel of Rites' south alcove rolled in and fell through its open floor (the reach's seed 1)
        auto low_clear = [&](fp x, fp z, i32 r) {
            const fp y = floor_walk.mid.y + milli_fp(r + UM(10)), d = milli_fp(UM(120));
            const Vec3fp at[5] = { { x, y, z }, { x + d, y, z }, { x - d, y, z }, { x, y, z + d }, { x, y, z - d } };
            for (const Vec3fp& a : at)
                if (physics().overlaps_static(a, milli_fp(r)) || !FloorWalk::floored(Vec3fp{ a.x, floor_walk.mid.y, a.z })) return false;
            return true;
        };
        for (int g = 0; g < n; ++g) {
            if (root(g) != g) continue;
            i64 sx = 0, sz = 0;
            int m = 0;
            for (int i = g; i < n; ++i) if (root(i) == g) { sx += px[i]; sz += pz[i]; ++m; }
            const Vec3fp mid = { milli_fp(i32(sx / m)), fp::from_int(0), milli_fp(i32(sz / m)) };
            for (int tries = 0; tries < MESS_TRIES; ++tries) {
                const Vec3fp to = { c.x + milli_fp(mess_range(rng, -mx, mx)), fp::from_int(0), c.z + milli_fp(mess_range(rng, -mz, mz)) };
                const Quatfp turn = yaw_quat(u32(mess_next(rng)));
                bool clear = true;
                for (int i = g; i < n && clear; ++i) {
                    if (root(i) != g) continue;
                    const Vec3fp w = world_pos(ent[i]);
                    const Vec3fp off = bliss::q_rotate(turn, Vec3fp{ w.x - mid.x, fp::from_int(0), w.z - mid.z });
                    const auto* it = state_of<ItemState>(T.item, ent[i]);
                    // (each thing of the pile, not its middle alone, 20 cm inside the room's box: a pile drawn by a wall turned one of its
                    //  books out past the box, behind the Music Room's west wall -- the slice's reach on #236's scene)
                    const i64 ox = fp_milli(to.x + off.x - c.x), oz = fp_milli(to.z + off.z - c.z);
                    clear = ox >= -mx && ox <= mx && oz >= -mz && oz <= mz && room_for(g, fp_milli(to.x + off.x), fp_milli(to.z + off.z)) && !physics().overlaps_static(Vec3fp{ to.x + off.x, probe_y, to.z + off.z }, milli_fp(it ? it->radius : UM(150))) &&
                            // (and at its own height, just off the floor: a hearth, a lectern's feet, a candle stand's base (a centimetre off the floor) are under the probe
                            //  above, and a book laid against one was hidden behind it -- the reach's seeds, 2026-12-20). 12 cm wider than the thing: a book
                            //  rolls as it settles, and one laid 18 cm off the Bindery's candle stand rolled in behind its base, out of sight (seed 1)
                            low_clear(to.x + off.x, to.z + off.z, it ? it->radius : UM(150)) &&
                            !near_stair(Vec3fp{ to.x + off.x, probe_y, to.z + off.z }) &&
                            FloorWalk::floored(Vec3fp{ to.x + off.x, floor_walk.mid.y, to.z + off.z }) &&
                            floor_walk.in_reach(Vec3fp{ to.x + off.x, floor_walk.mid.y, to.z + off.z });
                }
                if (!clear) continue;                      // (no good place found: it stays where the scene laid it)
                for (int i = g; i < n; ++i) {
                    if (root(i) != g) continue;
                    const auto& wt = game::W_entities().world(ent[i]);
                    const Vec3fp off = bliss::q_rotate(turn, Vec3fp{ wt.pos.x - mid.x, fp::from_int(0), wt.pos.z - mid.z });
                    const Vec3fp p = { to.x + off.x, wt.pos.y, to.z + off.z };
                    const Quatfp q = bliss::q_mul(turn, wt.rot);
                    physics().teleport(ent[i], p, q);
                    auto& old = lies[cell(px[i], pz[i])];
                    old.erase(std::remove(old.begin(), old.end(), i), old.end());
                    px[i] = fp_milli(p.x); pz[i] = fp_milli(p.z);
                    lies[cell(px[i], pz[i])].push_back(i);
                    if (auto* it = state_of<ItemState>(T.item, ent[i])) {
                        it->home_x = fp_milli(p.x); it->home_y = fp_milli(p.y); it->home_z = fp_milli(p.z);
                        it->home_qx = fp_milli(q.x); it->home_qy = fp_milli(q.y); it->home_qz = fp_milli(q.z); it->home_qw = fp_milli(q.w);
                    }
                }
                break;
            }
        }
    }
    lib->mess_done = 1;
}

// WHERE THE SCENE LAYS EACH THING, by its place in the catalogue: noted as a game starts (the title's own house, at the least),
// before any shuffle; the same on every page of this build
struct Authored { Vec3fp pos{}; Quatfp rot{}; bool known = false; };
std::vector<Authored> g_authored;

// THE THINGS THE OLD SHUFFLE MOVED, marked by mark_thrown, as their room wakes: what a keeper can reach stays where it is; what
// none can goes where its scene laid it (its home_*, set by mark_thrown). From the sim's own state, so a save, a replay and
// every peer agree
void mend_thrown() {
    static std::vector<int> due;
    static std::unordered_map<int, std::vector<int>> by_room;
    auto& comps = game::W_comps();
    due.clear(); by_room.clear();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if ((it->flags & IF_THROWN) && in_world(comps.instance_entity(u32(T.item), i))) due.push_back(comps.instance_entity(u32(T.item), i));
    }
    if (due.empty()) return;
    physics().begin_tick(0);
    for (u32 r = 0, nr = comps.instance_count(u32(T.room)); r < nr; ++r) {
        const int re = comps.instance_entity(u32(T.room), r);
        const auto* rs = static_cast<const RoomState*>(comps.instance_state(u32(T.room), r));
        static FloorWalk walk;
        bool walked = false;
        for (int e : due) {
            auto* it = state_of<ItemState>(T.item, e);
            const Vec3fp home{ milli_fp(it->home_x), milli_fp(it->home_y), milli_fp(it->home_z) };
            if (!(it->flags & IF_THROWN) || room_at(home) != re) continue;
            if (!walked) { const Vec3fp c = room_centre(re); walk.walk(re, Vec3fp{ c.x, c.y - milli_fp(rs->half_y), c.z }); walked = true; }
            it->flags &= ~IF_THROWN;
            if (it->mode != IM_LOOSE && it->mode != IM_FALLING) continue;
            const Vec3fp w = world_pos(e);
            const i64 dy = fp_milli(w.y - walk.mid.y);
            const bool in_solid = physics().overlaps_static(w + Vec3fp{ fp::from_int(0), milli_fp(UM(15)), fp::from_int(0) }, milli_fp(UM(5)));
            if (dy > -UM(5) && !in_solid && walk.in_reach(w)) { it->flags |= IF_SETTLING; continue; }        // (under the floor's level at all: pressed into it, a wall or a chest)
            physics().teleport(e, home + Vec3fp{ fp::from_int(0), milli_fp(UM(20)), fp::from_int(0) },
                               Quatfp{ milli_fp(it->home_qx), milli_fp(it->home_qy), milli_fp(it->home_qz), milli_fp(it->home_qw) });
        }
    }
}

} // namespace

void remember_authored() {
    auto& comps = game::W_comps();
    g_authored.assign(size_t(catalog().item_count), Authored{});
    for (u32 i = 0, n = T.item >= 0 ? comps.instance_count(u32(T.item)) : 0; i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat < 0 || (it->mode != IM_LOOSE && it->mode != IM_FALLING)) continue;
        const bliss::Transform& w = game::W_entities().world(comps.instance_entity(u32(T.item), i));
        g_authored[size_t(it->cat)] = { w.pos, w.rot, true };
    }
}
int mark_thrown() {
    LibraryState* lib = library();
    if (!lib || lib->mess_sound || !lib->run_seed) { if (lib) lib->mess_sound = 1; return 0; }
    if (g_authored.size() != size_t(catalog().item_count)) return 0;   // (no house of this build's has started here: next time)
    lib->mess_sound = 1;
    auto& comps = game::W_comps();
    int marked = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
        // (never in a hand since the scene laid it: what the player has moved, slotted or holds is theirs)
        if (it->cat < 0 || (it->mode != IM_LOOSE && it->mode != IM_FALLING) || (it->flags & (IF_FOUND | IF_SPENT))) continue;
        // (nor what has not come yet: no shuffle moves it, and a later scene may lay it elsewhere)
        if (!game::W_entities().active_self(comps.instance_entity(u32(T.item), i))) continue;
        const Authored& a = g_authored[size_t(it->cat)];
        const RoomState* rs = a.known ? state_of<RoomState>(T.room, room_at(a.pos)) : nullptr;
        if (!rs || rs->mess < 500 || rs->mess_run != lib->run_seed) continue;        // (a room this run has not laid: laid by the new way)
        const Vec3fp d = world_pos(comps.instance_entity(u32(T.item), i)) - a.pos;
        if (bliss::fp_abs(d.x) < milli_fp(UM(300)) && bliss::fp_abs(d.z) < milli_fp(UM(300)) && bliss::fp_abs(d.y) < milli_fp(UM(1000))) continue;
        it->home_x = fp_milli(a.pos.x); it->home_y = fp_milli(a.pos.y); it->home_z = fp_milli(a.pos.z);
        it->home_qx = fp_milli(a.rot.x); it->home_qy = fp_milli(a.rot.y); it->home_qz = fp_milli(a.rot.z); it->home_qw = fp_milli(a.rot.w);
        it->flags |= IF_THROWN;
        ++marked;
    }
    return marked;
}

// ---- knowledge ---------------------------------------------------------------------------------
KnowledgeView knowledge_view(int body) {
    PlayerState* p = state_of<PlayerState>(T.player, body);
    if (!p) return KnowledgeView{ nullptr, 0, nullptr, 0 };
    return KnowledgeView{ p->known, MM_KNOWN_CAP, p->journal, MM_JOURNAL_CAP };
}

ClockRules clock_rules() {
    ClockRules r = catalog().clock;
    r.day_ticks = T10(r.day_ticks);
    r.step_ticks = T10(r.step_ticks);
    return r;
}

ClockNow clock_now_world() {
    const LibraryState* lib = library();
    return clock_now(clock_rules(), lib ? lib->clock_ticks : clock_start(clock_rules()));
}
int musings_found_count() {
    const LibraryState* lib = library();
    if (!lib) return 0;
    int n = 0;
    for (int i = 0; i < MM_MUSING_CAP; ++i) if (lib->musings[i]) ++n;
    return n;
}

// Which of a book's margin notes show to this body now (their conditions, with "knows" asking the
// reader's own knowledge: nothing is shared), the musings among them found, and their clues.
void notes_refresh(int item, int body) {
    ItemState* it = state_of<ItemState>(T.item, item);
    PlayerState* p = state_of<PlayerState>(T.player, body);
    LibraryState* lib = library();
    if (!it || it->cat < 0 || !lib || !p) return;
    const Catalog& cat = catalog();
    const ItemDef& d = cat.items[it->cat];
    WorldFacts f;
    f.body = body;
    u32 mask = 0;
    int fresh = 0;
    // a turn begun at a Turning: the margins are wiped but for the green (mystery.md, After the Turning); after Turn
    // together the two hands went round together, and the pencil stands beside the green
    const bool green_only = lib->turned && u32(lib->turned) != fact_hash("turn-together");
    for (int k = 0; k < d.note_count && k < 32; ++k) {
        const MarginNote& nt = cat.notes[d.note_first + k];
        if (nt.when >= 0 && !cond_eval(cat.conds, nt.when, f)) continue;
        if (green_only && nt.musing) continue;
        mask |= 1u << k;
        if (nt.musing && add_hash(lib->musings, MM_MUSING_CAP, nt.hash)) ++fresh;
        for (int c : nt.clues) if (c >= 0) add_hash(lib->flags, MM_FLAG_CAP, name_hash(cat.names.at(c)));   // shown: its clues are found
    }
    if (d.musing && add_hash(lib->musings, MM_MUSING_CAP, fact_hash(d.id))) ++fresh;
    p->reading_notes = i32(mask);
    if (fresh) { message(MSG_GAIN, "A pencilled musing (%d of %d found).", musings_found_count(), cat.musings_total); sfx(SFX_MUSING); sfx(SFX_MUSING_STING, -1, 400); }
}

// An object's own particle emitter: its child named "<anything> FX" that has one. A child, never a
// scene-wide name search: book objects share a name (the scene's string table is finite).
int fx_child(int entity) {
    if (T.emitter < 0 || entity < 0) return -1;
    auto& ents = game::W_entities();
    for (int c = ents.first_child(entity); c >= 0 && ents.is_object(c); c = ents.next_sibling(c)) {
        const char* n = object_name(c);
        const size_t len = std::strlen(n);
        if (len >= 2 && !std::strcmp(n + len - 2, "FX") && game::W_comps().has(u32(T.emitter), c)) return c;
    }
    return -1;
}

void fx_burst(int entity, int count) {
#if MM_HAVE_ATMOSPHERE
    const int fe = fx_child(entity);
    if (fe >= 0) game::world_particles_burst(fe, count);
#else
    (void)entity; (void)count;
#endif
}

void clock_progress() {
    LibraryState* lib = library();
    if (lib && clock_rules().step_ticks > 0) lib->clock_ticks += clock_rules().step_ticks;
}
int time_of_day_milli() { return clock_now_world().time_milli; }

RunRecord run_record() {
    RunRecord r;
    const LibraryState* lib = library();
    if (!lib) return r;
    r.seed = u32(lib->run_seed);
    r.set_seed = lib->set_seed != 0;
    r.lowest_difficulty = lib->lowest_difficulty;
    r.ngplus = lib->ngplus != 0;
    r.ending = u32(lib->ending);
    r.ticks = lib->run_end ? lib->run_end : lib->run_ticks;
    r.finished = lib->run_end != 0;
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat < 0 || !catalog().items[it->cat].is_book) continue;
        ++r.books_total;
        if (it->flags & IF_SHELVE_CLAIMED) ++r.books_catalogued;
    }
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        const auto* rs = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
        if (rs->slots_total <= 0) continue;
        ++r.rooms_total;
        if (rs->restoration >= 100) ++r.rooms_restored;
    }
    r.musings_found = musings_found_count();
    r.musings_total = catalog().musings_total;
    return r;
}
int difficulty_now() {
    const LibraryState* lib = library();
    return lib ? lib->difficulty : DIFF_NORMAL;
}
int item_facts(int ci, uint32_t* out, int cap) {
    if (ci < 0 || ci >= catalog().item_count) return 0;
    const ItemDef& d = catalog().items[ci];
    int n = 0;
    if (d.implicit_place >= 0 && n < cap) out[n++] = catalog().facts[d.implicit_place].hash;
    for (int t = 0; t < d.teach_count && n < cap; ++t) out[n++] = catalog().facts[d.teaches[t]].hash;
    return n;
}

// ---- the run -------------------------------------------------------------------------------------
void run_begin(int seed, bool ngplus, bool set_seed) {
    LibraryState* lib = library();
    if (!lib) return;
    lib->run_seed = seed;
    lib->ngplus = ngplus ? 1 : 0;
    lib->set_seed = set_seed ? 1 : 0;
    lib->run_ticks = 0;
    lib->run_end = 0;
    lib->ending = 0;
    lib->clock_ticks = i32(clock_start(clock_rules()));     // the first dawn of spring
    for (int i = 0; i < MM_SPLIT_CAP; ++i) { lib->split_room[i] = 0; lib->split_tick[i] = 0; }
    lib->lowest_difficulty = lib->difficulty;          // a run's record starts at the difficulty it starts on
    // currency and renown never carry (ruled); NG+ keeps knowledge, abilities and the bag
    for (int k = 0; k < MM_LEDGER_KEYS; ++k) lib->ledger[k] = 0;
    lib->started = 0;                                  // the new-game ledger is granted again next tick
    if (!ngplus) {
        if (PlayerState* h = state_of<PlayerState>(T.player, body_for_slot(0))) {
            for (i32& v : h->known) v = 0;
            for (i32& v : h->journal) v = 0;
            for (i32& v : h->parts) v = 0;
            for (i32& v : h->spells) v = 0;
            for (i32& v : h->upgrades) v = 0;
            h->bag_slots = 0;
        }
    }
    lib->mess_done = seed ? 0 : 1;                     // laid out at the end of this tick
}

void run_finish(uint32_t ending) {
    LibraryState* lib = library();
    if (!lib || lib->run_end) return;
    lib->run_end = lib->run_ticks > 0 ? lib->run_ticks : 1;
    lib->ending = i32(ending);
    SplitView sv{ lib->split_room, lib->split_tick, MM_SPLIT_CAP };
    split_record(sv, name_hash("(ending)"), lib->run_ticks);
    char t[32];
    run_time_format(lib->run_ticks, game::world_sim_hz(), t, sizeof(t));
    const RunRecord rr = run_record();
    const uint32_t cats = run_categories(rr);
    char lab[96] = "";
    run_category_label(rr, (cats & CAT_ALL_BOOKS) ? CAT_ALL_BOOKS : (cats & CAT_ALL_ROOMS) ? CAT_ALL_ROOMS : CAT_ANY, "", lab, sizeof(lab));
    const int ei = catalog().find_ending_hash(ending);
    if (ei >= 0) say_kv(MSG_PUZZLE, "endings.finished", "{ending}. {time}  ({category})",
                        { "{ending}", catalog().endings[ei].name, "{time}", t, "{category}", lab });
    else say_kv(MSG_PUZZLE, "endings.finished_none", "The library is complete. {time}  ({category})", { "{time}", t, "{category}", lab });
}

// A BOOK MENDED (Mend, or a press's mending recipe): a page torn out goes back in, and "<item id>.sewn" is set
void item_mended(int item) {
    ItemState* it = state_of<ItemState>(T.item, item);
    if (!it) return;
    it->flags |= IF_MENDED;
    if ((it->flags & IF_PAGE_OUT) && it->cat >= 0) {
        it->flags &= ~IF_PAGE_OUT;
        char f[96];
        std::snprintf(f, sizeof(f), "%s.sewn", catalog().items[it->cat].id);
        library_set_flag(f);
    }
}
bool at_circulation_desk(int body) {
    const int desk = find_object("Circulation Desk");
    return desk < 0 || !in_world(body) || bliss::fp_length(world_pos(desk) - world_pos(body)) <= milli_fp(UM(3000));
}
bool room_seen(int room_idx) {
    const LibraryState* lib = library();
    return lib && room_idx >= 0 && room_idx < 128 && (u32(lib->rooms_seen[room_idx >> 5]) >> (room_idx & 31) & 1u);
}
// TEJA INTO PAMOR (GDD §4.5; the director, 2026-11-28: at the circulation desk only, at 10): the desk's use, and Y's Enter there
void refine_fold(int a) {
    const Catalog& cat = catalog();
    LibraryState* lib = library();
    if (!lib || cat.refine_rate <= 0 || a <= 0) return;
    Amounts cost;
    cost.add(cat.refine_from, a * cat.refine_rate);
    if (!ledger_try_spend(cost)) {
        message(MSG_WARN | MSG_IN_MENU, "Refining %d %s takes %d %s.", a, cat.ledger.name[cat.refine_to], a * cat.refine_rate, cat.ledger.name[cat.refine_from]);
        return;
    }
    ledger_earn(*reinterpret_cast<Ledger*>(lib->ledger), cat.refine_to, a);
    sfx_event("teja.refine");                         // the teja's bronze, lower (its own take, pass 9)
}

// ---- THE HINTS (design ruling, 2026-11-28: "No hints on hard ... Hints are free on easy. Hints come in multiple
//      forms, cost resources on Normal. Hints are an explicit instruction on the next step to solving the puzzle, and can
//      only be given if the required knowledge has been read or sorted away. Or, hints can also be highlighting a book
//      with the needed relevant information"). Form A, the next step: written into the room's section of the Commonplace
//      Book (5, 10, 20 teja a puzzle on Normal). Form B, the book: the one holding what is needed, outlined (3 teja) ----
// a book that teaches the fact stands sorted away (in its own place)
bool fact_shelved(int fi) {
    const Catalog& cat = catalog();
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat < 0 || it->mode != IM_SLOTTED) continue;
        const ItemDef& d = cat.items[it->cat];
        bool t = d.implicit_place == fi;
        for (int k = 0; k < d.teach_count && !t; ++k) t = d.teaches[k] == fi;
        if (!t) continue;
        const SlotState* s = state_of<SlotState>(T.slot, it->slot);
        if (s && s->status == SLOT_CORRECT) return true;
    }
    return false;
}
// WRITING'S `done` NOTE, READ (facts.yaml `puzzles:` steps[].done): read:<item>, book_shelved:<item>, flag:<name>,
// ability:<spell>, joined by " & " (all) or " | " (any); a remark in brackets is passed over, and a clause the game does
// not read is never done of itself (the step then waits to be asked for)
static bool done_clause(const char* s, size_t n, int body) {
    while (n && (*s == ' ')) { ++s; --n; }
    auto starts = [&](const char* pre) { const size_t l = std::strlen(pre); return n > l && !std::strncmp(s, pre, l); };
    char arg[64];
    auto take = [&](size_t from) {
        size_t o = 0;
        for (size_t i = from; i < n && o + 1 < sizeof(arg); ++i) {
            const char c = s[i];
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == ':')) break;
            arg[o++] = c;
        }
        arg[o] = 0;
        return o > 0;
    };
    const Catalog& cat = catalog();
    auto& comps = game::W_comps();
    if (starts("read:") || starts("book_shelved:")) {
        const bool rd = starts("read:");
        if (!take(rd ? 5 : 13)) return false;
        const int ci = cat.find_item(arg);
        if (ci < 0) return false;
        for (u32 i = 0, m = comps.instance_count(u32(T.item)); i < m; ++i) {
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->cat != ci) continue;
            if (rd && (it->flags & IF_READ)) return true;
            if (!rd && it->mode == IM_SLOTTED) {
                const SlotState* ss = state_of<SlotState>(T.slot, it->slot);
                if (ss && ss->status == SLOT_CORRECT) return true;
            }
        }
        return false;
    }
    if (starts("flag:")) return take(5) && library_flag(arg);
    if (starts("ability:")) {
        if (!take(8)) return false;
        const PlayerState* p = state_of<PlayerState>(T.player, body);
        if (!p) return false;
        const i32 h = i32(fact_hash(arg));
        for (i32 x : p->spells) if (x == h) return true;
        return false;
    }
    return false;
}
bool step_done(int puzzle, int k, int body) {
    const Catalog& cat = catalog();
    if (puzzle < 0 || puzzle >= cat.puzzle_count) return false;
    const PuzzleDef& pz = cat.puzzles[puzzle];
    if (k < 0 || k >= pz.step_count || pz.step_done[k] < 0) return false;
    char buf[400];
    {   // (the remarks in brackets out)
        const char* src = cat.text.data() + pz.step_done[k];
        size_t o = 0;
        int depth = 0;
        for (const char* c = src; *c && o + 1 < sizeof(buf); ++c) {
            if (*c == '(') ++depth;
            else if (*c == ')') { if (depth) --depth; }
            else if (!depth) buf[o++] = *c;
        }
        buf[o] = 0;
    }
    const bool any = std::strstr(buf, " | ") != nullptr;
    bool all = true, one = false;
    const char* c = buf;
    while (*c) {
        const char* amp = std::strstr(c, any ? " | " : " & ");
        const size_t n = amp ? size_t(amp - c) : std::strlen(c);
        const bool ok = done_clause(c, n, body);
        all = all && ok;
        one = one || ok;
        if (!amp) break;
        c = amp + 3;
    }
    return any ? one : all;
}
// A SILENT PUZZLE IS FOUND (writing: "a silent puzzle offers no step until its found_by is met"; found_by is writing's
// note, so the game reads it this way): once a step of it is done, or the body has read a fact a step needs that is not
// the Order's own
bool puzzle_found(int puzzle, int body) {
    const Catalog& cat = catalog();
    if (puzzle < 0 || puzzle >= cat.puzzle_count) return false;
    const PuzzleDef& pz = cat.puzzles[puzzle];
    if (pz.tier != TIER_SILENT) return true;
    const KnowledgeView kv = knowledge_view(body);
    for (int k = 0; k < pz.step_count; ++k) {
        if (step_done(puzzle, k, body)) return true;
        for (int q = 0; q < 3; ++q) {
            const int f = pz.step_needs[k][q];
            if (f >= 0 && std::strncmp(cat.facts[f].id, "order:", 6) && kv.known && knowledge_knows(kv, cat.facts[f].hash)) return true;
        }
    }
    return false;
}
// the next step to give: the first after those given that is not done of itself; -1 none (or a silent one not found)
int next_step(int puzzle, int body) {
    const Catalog& cat = catalog();
    if (puzzle < 0 || puzzle >= cat.puzzle_count) return -1;
    const PuzzleDef& pz = cat.puzzles[puzzle];
    if (!pz.step_count || !puzzle_found(puzzle, body)) return -1;
    for (int k = hints_bought(puzzle); k < pz.step_count; ++k) if (!step_done(puzzle, k, body)) return k;
    return -1;
}
// the next step may be given to this body: every fact it needs read, or a book teaching it sorted away
bool hint_step_ready(int puzzle, int body) {
    const Catalog& cat = catalog();
    const int k = next_step(puzzle, body);
    if (k < 0) return false;
    const KnowledgeView kv = knowledge_view(body);
    for (int q = 0; q < 3; ++q) {
        const int f = cat.puzzles[puzzle].step_needs[k][q];
        if (f < 0) continue;
        if (!((kv.known && knowledge_knows(kv, cat.facts[f].hash)) || fact_shelved(f))) return false;
    }
    return true;
}
// the fact form B lights a book for: the first the next step needs that this body has not read (-1 none)
int hint_book_fact(int puzzle, int body) {
    const Catalog& cat = catalog();
    const int k = next_step(puzzle, body);
    if (k < 0) return -1;
    const KnowledgeView kv = knowledge_view(body);
    for (int q = 0; q < 3; ++q) {
        const int f = cat.puzzles[puzzle].step_needs[k][q];
        if (f >= 0 && !(kv.known && knowledge_knows(kv, cat.facts[f].hash))) return f;
    }
    return -1;
}
int steps_paid(int puzzle) {
    const LibraryState* lib = library();
    if (!lib || puzzle < 0 || puzzle >= 256) return 0;
    return int((u32(lib->steps_paid[puzzle >> 3]) >> ((puzzle & 7) * 4)) & 15u);
}
namespace {
void set_nibble(i32* arr, int i, int v) {
    arr[i >> 3] = i32((u32(arr[i >> 3]) & ~(15u << ((i & 7) * 4))) | (u32(v > 15 ? 15 : v) << ((i & 7) * 4)));
}
// the book in an open room nearest the body that teaches the fact and is not yet read (-1 none)
int book_teaching(int fi, int body) {
    const Catalog& cat = catalog();
    auto& comps = game::W_comps();
    int best = -1;
    auto best_d = milli_fp(UM(0));
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat < 0 || (it->flags & IF_READ)) continue;
        const ItemDef& d = cat.items[it->cat];
        bool t = d.implicit_place == fi;
        for (int k = 0; k < d.teach_count && !t; ++k) t = d.teaches[k] == fi;
        if (!t) continue;
        const int ie = comps.instance_entity(u32(T.item), i);
        if (!in_world(ie)) continue;
        const int ri = room_idx_at(world_pos(ie));
        if (ri >= 0 && !room_unlocked_idx(ri)) continue;      // (in any open room)
        const auto dd = bliss::fp_length(world_pos(ie) - world_pos(body));
        if (best < 0 || dd < best_d) { best = ie; best_d = dd; }
    }
    return best;
}
void hint_cmd(int e, int a, int b) {
    const Catalog& cat = catalog();
    LibraryState* lib = library();
    PlayerState* p = state_of<PlayerState>(T.player, e);
    if (!lib || !p) return;
    const bool easy = lib->difficulty == DIFF_EASY;
    const int teja = ledger_key(cat.ledger, "teja");
    char num[12];
    if (b == 0) {                                       // FORM A, THE NEXT STEP (asked in the Commonplace Book)
        if (lib->difficulty == DIFF_HARD) { say(MSG_INFO, "journal.hint.hard", "No hints on Hard."); return; }
        const int k = next_step(a, e);
        if (k < 0) { say(MSG_INFO, "journal.hint.none", "Nothing more to note for this one."); return; }
        if (!hint_step_ready(a, e)) { say(MSG_INFO, "journal.hint.read_first", "The next step rests on an unread book.\n[H] marks it."); return; }
        if (!easy) {
            const int price = hint_price(steps_paid(a));
            Amounts cost;
            cost.add(teja, price);
            std::snprintf(num, sizeof(num), "%d", price);
            if (!ledger_try_spend(cost)) { say_kv(MSG_WARN, "journal.hint.cost", "The next step costs {n} teja.", { "{n}", num }); return; }
            set_nibble(lib->steps_paid, a, steps_paid(a) + 1);
        }
        set_nibble(lib->hints_bought, a, k + 1);
        say(MSG_INFO, "journal.hint.noted", "The next step is noted in your journal.");
        sfx_event("ui.click");
        return;
    }
    // FORM B, THE BOOK THAT KNOWS (H)
    if (lib->difficulty == DIFF_HARD) { say(MSG_INFO, "journal.hint.hard", "No hints on Hard."); return; }
    if (next_step(a, e) < 0) { say(MSG_INFO, "journal.hint.nothing", "Nothing here waits on a hint."); return; }
    const int fi = hint_book_fact(a, e);
    if (fi < 0) { say(MSG_INFO, "journal.hint.all_read", "You have read all it rests on.\nIts next step can be noted."); return; }
    int book = -1;
    {   // (writing 1cf7e036: each step names its books, the ones that teach what it needs: those are what H lights)
        const int k = next_step(a, e);
        auto& comps = game::W_comps();
        auto best_d = milli_fp(UM(0));
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); k >= 0 && i < n; ++i) {
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->cat < 0 || (it->flags & IF_READ)) continue;
            bool named = false;
            for (int q = 0; q < 6 && !named; ++q) named = cat.puzzles[a].step_books[k][q] == it->cat;
            if (!named) continue;
            const int ie = comps.instance_entity(u32(T.item), i);
            if (!in_world(ie)) continue;
            const int ri = room_idx_at(world_pos(ie));
            if (ri >= 0 && !room_unlocked_idx(ri)) continue;
            const auto dd = bliss::fp_length(world_pos(ie) - world_pos(e));
            if (book < 0 || dd < best_d) { book = ie; best_d = dd; }
        }
    }
    if (book < 0) book = book_teaching(fi, e);
    if (book < 0) { say(MSG_INFO, "journal.hint.no_book", "No book here holds what it needs, yet."); return; }
    if (!easy) {
        Amounts cost;
        cost.add(teja, 3);
        if (!ledger_try_spend(cost)) { say_kv(MSG_WARN, "journal.hint.cost_book", "Marking the book costs {n} teja.", { "{n}", "3" }); return; }
    }
    p->hint_book = book;
    p->hint_until = lib->run_ticks + T10(900);
    const int ri = room_idx_at(world_pos(book));
    {
        const ItemState* bit = state_of<ItemState>(T.item, book);
        say_kv(MSG_INFO, "journal.hint.marked", "Marked: {book}, in {room}.",
               { "{book}", bit && bit->cat >= 0 ? cat.items[bit->cat].name : "a book", "{room}", ri >= 0 ? cat.rooms[ri].name : "the house" });
    }
    sfx_event("ui.click");
}
}  // namespace

int hints_bought(int puzzle) {
    const LibraryState* lib = library();
    if (!lib || puzzle < 0 || puzzle >= 256) return 0;
    return int((u32(lib->hints_bought[puzzle >> 3]) >> ((puzzle & 7) * 4)) & 15u);
}
int hint_price(int bought) { return bought <= 0 ? 5 : bought == 1 ? 10 : 20; }
void library_cmd(int op, int e, int a, int b, int c, int d) {
    LibraryState* lib = library();
    const PlayerState* p = state_of<PlayerState>(T.player, e);
    if (op == OP_HINT) { if (lib && p) hint_cmd(e, a, b); return; }   // (any body's: its own knowledge, the house's teja)
    if (!lib || !p || p->is_host < 500) return;       // the host's library: only the host's body decides
    switch (op) {
    case OP_DIFFICULTY: {
        DifficultyState ds{ lib->difficulty, lib->lowest_difficulty };
        difficulty_set(ds, a);
        lib->difficulty = ds.current;
        lib->lowest_difficulty = ds.lowest;
        // (no toast: the difficulty is chosen on the title's card, which says what it means; fixed at New Game, design ruling 2026-11-28)
        break;
    }
    case OP_PAUSE:                                     // the HUD's pause card: the clock and the run timer stand still
        // (the librarian's alone, late-join's co-op rules: a joiner's pause card is its own overlay; every peer's PAUSED
        //  chip reads this flag, the same on all of them)
        // CO-OP NEVER PAUSES (design ruling, 2026-11-28: "hosts pause menu pauses no-one ... Only pause the game properly if the
        // player is alone"): with anyone else present the pause card is that player's own overlay, the house runs on
        if (e == body_for_slot(0) && net_present_count() <= 1) lib->paused = a ? 1 : 0;
        break;
    case OP_NEW_RUN:                                   // b: bit 0 NG+, bit 1 a set seed
        run_begin(a, (b & 1) != 0, (b & 2) != 0);
        break;
    case OP_CARRY: {                                   // NG+ carry-over into the exemplar
        PlayerState* h = state_of<PlayerState>(T.player, e);
        const u32 v[3] = { u32(b), u32(c), u32(d) };
        if (a == 6) { BagView bv = bag_view(h); bag_grow(bv, b); break; }   // the bag of holding (its size)
        if (a == 7) { lib->turned = b ? b : 1; library_set_flag("turned"); break; }   // this turn began at a Turning: the bridge
        if (a == 10) { pet_wake_carried(b - 1); break; }   // Novel, awake into NG+ (design ruling, 2026-11-28), its kind
        if (a == 9) {                                  // remembered call numbers: catalogue indices 32b.. (c) and 32(b+1).. (d)
            const u32 lo = u32(c), hi = u32(d);
            auto& comps = game::W_comps();
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
                const int w = it->cat >= 0 ? (it->cat >> 5) - b : -1;
                if ((w == 0 && (lo >> (it->cat & 31) & 1u)) || (w == 1 && (hi >> (it->cat & 31) & 1u))) it->flags |= IF_IDENTIFIED;
            }
            break;
        }
        if (a == 8) {                                  // remembered call numbers: works catalogued last turn show theirs whole
            auto& comps = game::W_comps();
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
                if (it->cat < 0) continue;
                const u32 h = name_hash(catalog().items[it->cat].id);
                if (h == v[0] || h == v[1] || h == v[2]) it->flags |= IF_IDENTIFIED;
            }
            break;
        }
        for (int k = 0; k < 3; ++k) {
            if (!v[k]) continue;
            KnowledgeView kv = knowledge_view(e);
            SpellView sp = spell_view(h);
            if (a == 0) knowledge_read(kv, &v[k], 1, DIFF_HARD);
            else if (a == 1) knowledge_pin(kv, v[k]);
            else if (a == 2) spells_learn_part(sp, v[k]);
            else if (a == 3) add_hash(sp.spells, sp.spells_cap, v[k]);
            else if (a == 4) add_hash(sp.upgrades, sp.upgrades_cap, v[k]);
        }
        break;
    }
    case OP_REFINE: {                                  // teja refines into pamor (GDD §4.5)
        if (catalog().refine_rate <= 0 || a <= 0) break;
        if (!at_circulation_desk(e)) {   // AT THE CIRCULATION DESK ONLY (design ruling, 2026-11-28): there it is the desk's use, or Y's Enter
            say(MSG_INFO | MSG_IN_MENU, "crafting_panel.refine_away", "Teja is refined at the Vestibule's desk.");
            break;
        }
        refine_fold(a);
        break;
    }
    case OP_SLEEP: sfx_event("sleep.start"); sleep_to_dawn(); sfx_event("sleep.wake", -1, 1500); break;           // the cot (writing/seasons.md): to the next dawn
    default: break;
    }
}

// ---- the library's view ----------------------------------------------------------------------
LibraryState* library() {
    if (T.library < 0) return nullptr;
    auto& comps = game::W_comps();
    if (g_library_e < 0 || !comps.has(u32(T.library), g_library_e)) g_library_e = comps.first_entity_with(u32(T.library));
    return g_library_e >= 0 ? state_of<LibraryState>(T.library, g_library_e) : nullptr;
}

// THE ORRERY AS THE SEASON DIAL (writing's proposal #5, approved 2026-11-26; rooms.md orrery.turning): once the
// orrery has turned by itself, its outer ring ("Orrery Season Ring", a child of The Orrery) shows the house's
// season: a quarter turn a season, sweeping through each season's days. Simulation (the clock is), so every
// peer and a loaded save show the same ring. The seasons themselves only come and go, like day and night.
static int g_season_ring = -2;
static int g_ring_puzzle = -2;
static void season_ring_tick(const LibraryState* lib) {
    if (g_season_ring == -2) g_season_ring = find_object("Orrery Season Ring");
    if (g_ring_puzzle == -2) g_ring_puzzle = catalog().find_puzzle_name(catalog().names.find("orrery.turning"));
    if (g_season_ring < 0 || g_ring_puzzle < 0) return;
    if (!bit_get(reinterpret_cast<const uint32_t*>(lib->solved_bits), g_ring_puzzle)) return;
    const ClockRules r = clock_rules();
    const ClockNow now = clock_now(r, lib->clock_ticks);
    const int days = r.days_per_season > 0 ? r.days_per_season : 1;
    // the year in milli-turns: spring at 0, summer a quarter on ...
    const i64 day_milli = i64(now.season) * days * 1000 + i64(now.day_of_season) * 1000 + now.time_milli;
    const u32 turn = u32(day_milli * 4294967296LL / (i64(4) * days * 1000));
    game::W_entities().local(g_season_ring).rot = yaw_quat(turn);
}

void item_flags_changed() { g_shelved.valid = false; }

void library_on_scene_new() {
    g_slot_verdict.clear();
    g_shelved.valid = false;
    g_season_ring = -2;
    g_ring_puzzle = -2;
    g_library_e = -1;
    g_name_cache_ready = false;
    g_run_count = 0;
    g_threshold_n = -1;
}

bool room_unlocked_idx(int room_idx) {
    const RoomState* r = room_state_idx(room_idx);
    return r && r->unlocked;
}

// A ROOM'S LOCK, TRIED NOW: its unlock rule holds and its cost is paid, so it opens (the tick's pass, and a door taken
// into it: 2026-12-03, the bot walked into the Cellar Archive at 28 % because its door's lock was flag:bag
// alone, while the room's rule is the bag AND the house at 45 %). True when the room is (now) unlocked.
bool room_try_unlock(int room_idx) {
    RoomState* r = room_state_idx(room_idx);
    if (!r) return true;                                       // a room with no state in this scene: nothing to keep shut
    if (r->unlocked) return true;
    LibraryState* lib = library();
    const Catalog& cat = catalog();
    if (!lib || room_idx < 0 || room_idx >= cat.room_count) return false;
    const RoomDef& rd = cat.rooms[room_idx];
    WorldFacts facts;
    if (rd.unlock < 0 || !cond_eval(cat.conds, rd.unlock, facts) || !ledger_spend(*reinterpret_cast<Ledger*>(lib->ledger), rd.unlock_cost))
        return false;
    r->unlocked = 1;
    sfx(SFX_UNLOCK);
    message(MSG_PUZZLE, "%s", rd.unlock_text[0] ? rd.unlock_text : rd.name);
    return true;
}

i32 ledger_balance(int key) {
    const LibraryState* lib = library();
    return (lib && key >= 0 && key < MM_LEDGER_KEYS) ? lib->ledger[key] : 0;
}
bool ledger_try_spend(const Amounts& a) {
    LibraryState* lib = library();
    if (!lib) return a.n == 0;
    return ledger_spend(*reinterpret_cast<Ledger*>(lib->ledger), a);
}
void ledger_grant(const Amounts& a) {
    if (LibraryState* lib = library()) ledger_earn_all(*reinterpret_cast<Ledger*>(lib->ledger), a);
}
void library_set_flag(const char* name) {
    if (LibraryState* lib = library()) add_hash(lib->flags, MM_FLAG_CAP, name_hash(name));
}
bool library_flag(const char* name) {
    const LibraryState* lib = library();
    return lib && has_hash(lib->flags, MM_FLAG_CAP, name_hash(name));
}

// The day of its season a seasonal book arrives: fixed by the run's seed (writing/seasons.md:
// "speedrun seeds fix the arrival order of seasonal books"); a later day than the clock shows
// keeps it out of the world a little longer.
int seasonal_arrival_day(const LibraryState* lib, const ItemDef& d) {
    const int per = clock_rules().days_per_season > 0 ? clock_rules().days_per_season : 1;
    u32 h = u32(lib->run_seed ? lib->run_seed : lib->seed) ^ fact_hash(d.id);
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
    return int(h % u32(per));
}

// THE TICK SPLIT BY SYSTEM (round 41: a tick grew 28 -> 243 ms over the slice): library_sim_tick's steps, each
// the time since the last mark, as engine profiler zones (only while profiling is on)
namespace {
struct ProfLap {
    bool on;
    double t;
    BootLap boot;                                         // (and the boot-phases line's "~mm.lib.*" laps, in the first ticks' window)
    ProfLap() : on(bliss::Profiler::instance().enabled), t(on ? bliss::prof_now_ms() : 0.0) {}
    void mark(const char* name, bliss::u32& id) {
        boot.mark(name);
        if (!on) return;
        if (id == ~0u) id = bliss::Profiler::instance().register_zone(name);
        const double n = bliss::prof_now_ms();
        bliss::Profiler::instance().zone_add(id, n - t);
        t = n;
    }
};
}   // namespace
#define MM_LAP(lap, name) do { static bliss::u32 mm_lap_zone_ = ~0u; (lap).mark(name, mm_lap_zone_); } while (0)

// ---- THE OBJECTIVES (design ruling, 2026-12-13: "an objective system for player progression ... a light tutorial to the new player";
//      project/data/objectives.json). The house's, shared by every body: the first not done, in the data's order, is the
//      current one; when its condition holds it is done -- recorded by hash, its effects paid, and the HUD's note follows
//      objective_serial. A chain already met completes in one step (at most 8 at a time, all of them when caught up) ----
int objective_current() {
    const LibraryState* lib = library();
    const Catalog& cat = catalog();
    return lib ? objective_first_open(cat, lib->objectives_done, int(sizeof(lib->objectives_done) / sizeof(i32))) : -1;
}
int objective_progress(int i) {
    const Catalog& cat = catalog();
    if (i < 0 || i >= cat.objective_count) return 0;
    const ShelvedIndex& ix = shelved_index();
    switch (cat.objectives[i].progress) {
    case OP_BOOKS_FOUND: return ix.books_found;
    case OP_BOOKS_SHELVED: return ix.books_shelved;
    default: return 0;
    }
}
int objectives_step(bool quiet) {
    LibraryState* lib = library();
    const Catalog& cat = catalog();
    if (!lib) return 0;
    WorldFacts facts;
    int fresh[Catalog::OBJECTIVE_CAP];
    const int n = objectives_advance(cat, facts, lib->objectives_done, int(sizeof(lib->objectives_done) / sizeof(i32)), fresh,
                                     quiet ? Catalog::OBJECTIVE_CAP : 8);
    for (int j = 0; j < n; ++j) {
        const ObjectiveDef& o = cat.objectives[fresh[j]];
        apply_effect_list(o.effects, o.effect_count);
        // WHAT IT TEACHES, EVERY BODY (co-op: both keepers see the objectives; a learn effect is the exemplar's, as a
        // puzzle's, and each simulacrum present learns it too)
        auto& comps = game::W_comps();
        for (int k = 0; k < o.effect_count; ++k) {
            if (o.effects[k].kind != FX_LEARN) continue;
            for (u32 b = 0, n = comps.instance_count(u32(T.player)); b < n; ++b) {
                // (a body in the world: the scene's template, which joiners are made from, is none -- it learned too, and said
                //  so: "You know Mark Shelf." twice. A joiner made from it later is taught below)
                if (!in_world(comps.instance_entity(u32(T.player), b))) continue;
                body_learn(static_cast<PlayerState*>(comps.instance_state(u32(T.player), b)), u32(o.effects[k].target), "");
            }
        }
        if (!quiet) { ++lib->objective_serial; lib->objective_last = i32(o.hash); }
    }
    // WHAT A DONE OBJECTIVE TAUGHT, EVERY KEEPER (design ruling, 2026-12-13: "including ones who join or are summoned later"): a
    // keeper that came after it learns it now (Mark Shelf for a late simulacrum or joiner)
    auto& comps = game::W_comps();
    for (int i = 0; i < cat.objective_count; ++i) {
        const ObjectiveDef& o = cat.objectives[i];
        bool any = false;
        for (int k = 0; k < o.effect_count; ++k) any = any || o.effects[k].kind == FX_LEARN;
        if (!any || !has_hash(lib->objectives_done, int(sizeof(lib->objectives_done) / sizeof(i32)), o.hash)) continue;
        for (int k = 0; k < o.effect_count; ++k) {
            if (o.effects[k].kind != FX_LEARN) continue;
            for (u32 b = 0, nb = comps.instance_count(u32(T.player)); b < nb; ++b) {
                if (!in_world(comps.instance_entity(u32(T.player), b))) continue;
                auto* bp = static_cast<PlayerState*>(comps.instance_state(u32(T.player), b));
                SpellView sv = spell_view(bp);
                if (!spells_knows(sv, u32(o.effects[k].target)) && !spells_knows_part(sv, u32(o.effects[k].target)))
                    body_learn(bp, u32(o.effects[k].target), "");
            }
        }
    }
    return n;
}
int objective_serial() { const LibraryState* lib = library(); return lib ? lib->objective_serial : 0; }
int objective_last() {
    const LibraryState* lib = library();
    return lib ? catalog().find_objective_hash(u32(lib->objective_last)) : -1;
}

void library_sim_tick(u64) {
    LibraryState* lib = library();
    if (!lib) return;
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    Catalog& cat = catalog();
    ++lib->tick_count;
    ProfLap lap;
    season_ring_tick(lib);
    drop_lid_tick(lib);
    glass_lid_tick(lib);
    chair_drawer_tick(lib);
    MM_LAP(lap, "mm.lib.season_ring");
    if (!lib->started) {
        ledger_earn_all(*reinterpret_cast<Ledger*>(lib->ledger), cat.start);
        if (!lib->clock_ticks) lib->clock_ticks = i32(clock_start(clock_rules()));
        // the keeper's first spell parts (data "spell_start")
        if (PlayerState* h = state_of<PlayerState>(T.player, body_for_slot(0)))
            for (int k = 0; k < cat.spell_start_count; ++k) { SpellView sv = spell_view(h); spells_learn_part(sv, cat.spell_start[k]); }
        if (lib->seed && !lib->run_seed && !lib->run_ticks) { lib->run_seed = lib->seed; lib->mess_done = 0; }
        lib->started = 1;
        { BootScope bs(BP_LAYOUT_HASH); lib->layout_hash = save_layout_hash(); }   // the house's slots as this build lays them (mm_save_compat.cpp)
        bring_out_strays();
        remember_authored();
        lib->mess_sound = 1;
        lib->save_version = MM_SAVE_VERSION;           // this build's ids, set once as the game starts (never rewritten: a
    }                                                  // joiner keeps the host's, and leaves when it is not its own)
    // THE TIMER: sim ticks, so loading (no ticks) never counts and a replay splits identically
    if (!lib->run_end && !lib->paused) ++lib->run_ticks;
    // THE CLOCK (GDD §4.14): it runs with play (or, with "steps_per_day", only with work:
    // clock_progress); a restored room or a night's sleep jumps it to the next dawn
    if (!clock_rules().step_ticks && !lib->paused) ++lib->clock_ticks;
    if (lib->run_seed) { BootScope bs(BP_LAY_OUT_MESS); lay_out_mess(lib); mend_thrown(); }   // (room by room, as each is first live: physics residency)
    // margins that show while a body reads (a condition may come true under its eyes)
    for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
        const auto* p = static_cast<const PlayerState*>(comps.instance_state(u32(T.player), i));
        if (p->reading >= 0 && (lib->tick_count % T10(5)) == 0) notes_refresh(p->reading, comps.instance_entity(u32(T.player), i));
    }

    // 0'. THE LETTER IN YOUR HANDS AT NEW GAME (design ruling, 2026-11-28): F reads it, and its rack by the desk is the first "own
    //     place" lesson. Not in a turn begun at a Turning (the rack holds the house's own card then)
    if (!lib->letter_given && lib->tick_count >= 3) {
        lib->letter_given = 1;
        const int li = cat.find_item("letter-of-appointment");
        const int he = body_for_slot(0);
        PlayerState* h = state_of<PlayerState>(T.player, he);
        if (li >= 0 && h && h->held < 0 && !lib->turned)
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (it->cat != li || it->mode == IM_SLOTTED) continue;
                hands_take(he, comps.instance_entity(u32(T.item), i));
                break;
            }
    }
    // 0''. THE ROOMS ENTERED (the journal's sections): twice a second, the room each body stands in
    if ((lib->tick_count % T10(5)) == 0)
        for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
            const int ri = room_idx_at(world_pos(comps.instance_entity(u32(T.player), i)));
            if (ri >= 0 && ri < 128) lib->rooms_seen[ri >> 5] |= i32(1u << (ri & 31));
        }
    // 0. a pause held alone ends when another player joins: co-op never pauses (design ruling, 2026-11-28)
    if (lib->paused && net_present_count() > 1) lib->paused = 0;

    // 0a. NO BOOK IN A HAND THAT IS GONE (late-join's soak, 2026-11-28: a save made mid-session, loaded solo, left a
    //     simulacrum's book 300 m off and under the floor): a book held or bagged by a body that is no more is set down
    //     at the librarian's feet, as a leave sets them down. Twice a second; the sim's own state only, so every peer agrees
    if ((lib->tick_count % T10(5)) == 0) {
        const int he = body_for_slot(0);
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
            if (!(it->mode == IM_HELD || it->mode == IM_BAGGED)) continue;
            if (it->holder >= 0 && (state_of<PlayerState>(T.player, it->holder) || state_of<PetState>(T.pet, it->holder))) continue;   // (Novel's mouth too)
            const int e = comps.instance_entity(u32(T.item), i);
            if (he < 0) continue;
            item_to_room_of(e, he);                        // (into the librarian's room before it is shown)
            game::W_entities().set_active(e, true);
            it->holder = -1;
            it->mode = IM_FALLING;
            physics().teleport(e, world_pos(he) + Vec3fp{ milli_fp(UM(300)), milli_fp(UM(400)), fp::from_int(0) }, bliss::Quatfp::identity());
        }
    }

    // 1. reveals
    for (u32 i = 0, n = comps.instance_count(u32(T.reveal)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.reveal), i);
        auto* r = static_cast<RevealState*>(comps.instance_state(u32(T.reveal), i));
        if (!r->inited) { r->shown = r->shown_at_start > 500 ? 1 : 0; r->inited = 1; }
        if (ents.active_self(e) != (r->shown != 0)) ents.set_active(e, r->shown != 0);
    }

    // 1a. THE THRESHOLDS' BRASS RINGS (the playtest 2026-11-27b #10): a marker, shown only with the debug line on
    //     (LibraryState.debug: the sim's own, so every peer agrees)
    {
        auto& te = game::W_entities();
        if (g_threshold_n < 0) {
            g_threshold_n = 0;
            for (int e = 1, hi = int(te.high_index()); e < hi && g_threshold_n < 128; ++e)
                if (te.is_object(e) && !std::strcmp(object_name(e), "Portal Threshold")) g_thresholds[g_threshold_n++] = e;
        }
        const bool want = lib->debug > 500;
        for (int k = 0; k < g_threshold_n; ++k)
            if (te.is_object(g_thresholds[k]) && te.active_self(g_thresholds[k]) != want) te.set_active(g_thresholds[k], want);
    }

    MM_LAP(lap, "mm.lib.0_start_letter_rooms_reveals");
    // 1b. items that are not in the world right now: in a bag, or out of season (a seasonal book
    //     that nobody has handled yet waits for its season; a missed one comes round next year)
    {
        const ClockNow now = clock_now(clock_rules(), lib->clock_ticks);
        const int season = now.season;
        WorldFacts arrivals;
        // THE STRATUM BAND, ONCE KNOWN (art-bible §2 "rubbed until identified", keepers-order §1; art 2026-11-30): a
        // volume's band (MeshRenderer.variant2 in bind_bands: 0 rubbed, 1 still, 2 + stratum) reads rubbed until the book is
        // identified, then its stratum's (III and IV glow). In the tick (MeshRenderer is the sim's: every peer flips it at
        // once); -1 a work with no band, never touched
        static int f_band = -2, f_cover = -2;
        if (f_band == -2) {
            f_band = f_cover = -1;
            if (T.mesh >= 0) {
                const bliss::ComponentTypeDef& td = comps.type(u32(T.mesh));
                for (u32 f = 0; f < td.field_count; ++f) {
                    if (td.fields[f].name && !std::strcmp(td.fields[f].name, "variant2")) f_band = int(f);
                    if (td.fields[f].name && !std::strcmp(td.fields[f].name, "variant")) f_cover = int(f);
                }
            }
        }
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
            if (f_band >= 0 && (it->flags & IF_IDENTIFIED) && it->cat >= 0 && cat.items[it->cat].has_call &&
                comps.has(u32(T.mesh), e) && comps.get_field(u32(T.mesh), e, u32(f_band)) == 0)
                comps.set_field(u32(T.mesh), e, u32(f_band), (2 + cat.items[it->cat].call.stratum) * 1000);
            // ...and a cover book's own cover for its rubbed one (art 2026-11-30: the same moment): its MeshRenderer, or its
            // "~0" child's (a mesh turned off the book convention)
            if (f_cover >= 0 && it->cover > 0 && (it->flags & IF_IDENTIFIED)) {
                int me = comps.has(u32(T.mesh), e) ? e : -1;
                if (me < 0) { const int c = game::W_entities().first_child(e); if (c >= 0 && comps.has(u32(T.mesh), c)) me = c; }
                if (me >= 0) comps.set_field(u32(T.mesh), me, u32(f_cover), it->cover - 1000);
                it->cover = 0;
            }
            // NOTHING IS LOST UNDER THE HOUSE: a thing squeezed through a floor (a heap settling on it) falls for ever, and a
            // room one book short is never whole. 30 m under where it last lay, it is put back there
            if ((it->flags & IF_SETTLING) && it->mode != IM_FALLING && in_world(e)) it->flags &= ~IF_SETTLING;
            if ((it->mode == IM_LOOSE || it->mode == IM_FALLING) && (it->flags & IF_HOME_SET) && in_world(e) &&
                fp_milli(world_pos(e).y) < i64(it->home_y) - ((it->flags & IF_SETTLING) ? UM(350) : UM(30000)))
                physics().teleport(e, Vec3fp{ milli_fp(it->home_x), milli_fp(it->home_y + UM(50)), milli_fp(it->home_z) },
                                   Quatfp{ milli_fp(it->home_qx), milli_fp(it->home_qy), milli_fp(it->home_qz), milli_fp(it->home_qw) });
            bool shown = it->mode != IM_BAGGED && !(it->flags & IF_SPENT);
            // a book that ARRIVES (writing's arrives_when): out of the world until its condition first holds
            if (it->cat >= 0 && cat.items[it->cat].arrive >= 0 && !(it->flags & IF_ARRIVED)) {
                if (cond_eval(cat.conds, cat.items[it->cat].arrive, arrivals)) {
                    it->flags |= IF_ARRIVED;
                    if (cat.items[it->cat].is_book) message(MSG_INFO, "Something came through the Book Drop.");
                } else if (it->mode == IM_LOOSE) shown = false;
            }
            if (shown && it->cat >= 0 && cat.items[it->cat].seasons && it->mode == IM_LOOSE && !(it->flags & IF_READ) &&
                (!(cat.items[it->cat].seasons >> season & 1u) ||
                 now.day_of_season < seasonal_arrival_day(lib, cat.items[it->cat])))
                shown = false;
            // an item a puzzle gives (an MMReveal on it: the spyglass in the globe's stand, the letters in
            // the cage) is out of the world until the puzzle shows it
            if (const RevealState* rv = state_of<RevealState>(T.reveal, e)) shown = shown && rv->shown != 0;
            if (ents.active_self(e) != shown) ents.set_active(e, shown);
        }
    }

    MM_LAP(lap, "mm.lib.1b_unworld_seasons");
    // 2. slots
    g_run_count = 0;
    g_run_overflow = 0;                                   // (no cap now: always 0)
    const u32 nslots = comps.instance_count(u32(T.slot));
    if (g_slot_run.size() < nslots) g_slot_run.resize(nslots);
    int last_run = -1;
    for (u32 i = 0; i < nslots; ++i) {
        const int e = comps.instance_entity(u32(T.slot), i);
        auto* s = static_cast<SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->occupant >= 0) {
            const ItemState* it = state_of<ItemState>(T.item, s->occupant);
            if (!it || it->slot != e || it->mode != IM_SLOTTED) s->occupant = -1;    // it left
        }
        if (s->occupant < 0) s->status = SLOT_EMPTY;
        else {
            const ItemState* it = state_of<ItemState>(T.item, s->occupant);
            if (g_slot_verdict.size() < nslots) g_slot_verdict.resize(nslots);
            SlotVerdict& v = g_slot_verdict[i];
            const int icat = it ? it->cat : -1;
            if (v.occ != s->occupant || v.cat != icat || v.rule != s->rule_idx) {
                const SlotRule* rule = slot_rule(s->rule_idx);
                v.ok = it && icat >= 0 && rule && slot_rule_accepts(*rule, cat, cat.items[icat]);
                v.occ = s->occupant; v.cat = icat; v.rule = s->rule_idx;
            }
            s->status = v.ok ? SLOT_CORRECT : SLOT_WRONG;
        }
        // its run (counted here, filed below)
        g_slot_run[i] = -1;
        if (s->run_name >= 0) {
            int k = (last_run >= 0 && g_runs[size_t(last_run)].name == s->run_name) ? last_run : -1;   // runs come in streaks
            for (int q = 0; k < 0 && q < g_run_count; ++q) if (g_runs[size_t(q)].name == s->run_name) k = q;
            if (k < 0) {
                if (size_t(g_run_count) >= g_runs.size()) g_runs.resize(size_t(g_run_count) + 64);
                k = g_run_count++;
                g_runs[size_t(k)] = Run{};
                g_runs[size_t(k)].name = s->run_name;
            }
            last_run = k;
            ++g_runs[size_t(k)].n;
            g_slot_run[i] = k;
        }
    }
    {                                                     // file each place under its run, in shelf order
        int total = 0, longest = 0;
        for (int k = 0; k < g_run_count; ++k) { g_runs[size_t(k)].off = total; total += g_runs[size_t(k)].n; if (g_runs[size_t(k)].n > longest) longest = g_runs[size_t(k)].n; g_runs[size_t(k)].n = 0; }
        if (g_run_slot_e.size() < size_t(total)) { g_run_slot_e.resize(size_t(total)); g_run_order.resize(size_t(total)); }
        if (g_run_keys.size() < size_t(longest)) { g_run_keys.resize(size_t(longest)); g_run_in.resize(size_t(longest)); }
        for (u32 i = 0; i < nslots; ++i) {
            const int k = g_slot_run[i];
            if (k < 0) continue;
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            Run& run = g_runs[size_t(k)];
            int* se = g_run_slot_e.data() + run.off;
            i32* ord = g_run_order.data() + run.off;
            // insertion by order (stable: equal orders keep attach order)
            int at = run.n;
            while (at > 0 && ord[at - 1] > s->order) { ord[at] = ord[at - 1]; se[at] = se[at - 1]; --at; }
            ord[at] = s->order;
            se[at] = comps.instance_entity(u32(T.slot), i);
            ++run.n;
        }
    }

    MM_LAP(lap, "mm.lib.2_slots");
    // 3. runs: order, fullness, completeness; correct-but-out-of-order books are misordered
    for (int k = 0; k < g_run_count; ++k) {
        Run& run = g_runs[size_t(k)];
        const int* se = g_run_slot_e.data() + run.off;
        // ORDER is judged among the books that are in the right section: a wrong book is
        // already wrong and does not make its neighbours out of order.
        ShelfKey* keys = g_run_keys.data();
        bool* ordered_in = reinterpret_cast<bool*>(g_run_in.data());
        bool full = run.n > 0, all_right = run.n > 0;
        for (int j = 0; j < run.n; ++j) {
            const SlotState* s = state_of<SlotState>(T.slot, se[j]);
            const ItemState* it = s ? state_of<ItemState>(T.item, s->occupant) : nullptr;
            const ItemDef* d = (it && it->cat >= 0) ? &cat.items[it->cat] : nullptr;
            keys[j] = ShelfKey{};
            if (d) { keys[j].call = d->call; keys[j].has_div = d->has_div; keys[j].div_year = d->div_year; keys[j].set_index = d->set_index; }
            // A ROW OF NAMED PLACES (Shelf IDs, the director 2026-12-21: "manually specify which book goes into which spot"): each slot
            // names its own book, so a book in its own place is in order by being there -- the call numbers are not asked (Flett's rows
            // go by year, then call: the last of one series beside the first of the next read as out of order)
            const SlotRule* sr = s ? slot_rule(s->rule_idx) : nullptr;
            const bool by_call = !sr || sr->kind == RULE_SHELF;
            ordered_in[j] = by_call && d && d->has_call && s->status == SLOT_CORRECT;
            if (!s || s->occupant < 0) full = false;
            if (by_call ? !ordered_in[j] : !(d && s->status == SLOT_CORRECT)) all_right = false;
        }
        const bool ordered = (run_state(keys, ordered_in, nullptr, run.n) & RUN_ORDERED) != 0;
        run.state = uint8_t((ordered ? RUN_ORDERED : 0) | (full ? RUN_FULL : 0) | (ordered && full && all_right ? RUN_COMPLETE : 0));
        for (int j = 0; j < run.n; ++j) {
            auto* s = state_of<SlotState>(T.slot, se[j]);
            if (s && ordered_in[j] && !run_slot_in_order(keys, ordered_in, run.n, j)) s->status = SLOT_MISORDERED;
        }
    }

    MM_LAP(lap, "mm.lib.3_runs");
    rooms_start_unstarted();                              // (a dormant room's own object: started here, mm_components.cpp)
    // 4. rooms
    // THE RESTORATION RULE (writing/rooms.md): a room never counts a book whose found_in room is not open yet (the
    // letter that came back lies in the Ash Stack; the Chronicle Stacks reach 100% without it until the Stack opens)
    i32 pending[Catalog::ROOM_CAP] = {};
    for (u32 k = 0, m = comps.instance_count(u32(T.item)); k < m; ++k) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), k));
        if (it->cat < 0) continue;
        const ItemDef& d = cat.items[it->cat];
        if (d.found_room < 0 || d.home_room < 0 || d.found_room == d.home_room || room_unlocked_idx(d.found_room)) continue;
        const SlotState* s = (it->mode == IM_SLOTTED && it->slot >= 0) ? state_of<SlotState>(T.slot, it->slot) : nullptr;
        if (s && s->status == SLOT_CORRECT) continue;            // shelved after all: it counts
        ++pending[d.home_room];
    }
    // every room's slots counted in ONE pass (2026-11-28: rooms x slots was 180k visits a tick at house size)
    i32 room_total[Catalog::ROOM_CAP] = {}, room_correct[Catalog::ROOM_CAP] = {};
    for (u32 k = 0, m = comps.instance_count(u32(T.slot)); k < m; ++k) {
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), k));
        if (s->room_idx < 0 || s->room_idx >= Catalog::ROOM_CAP) continue;
        ++room_total[s->room_idx];
        if (s->status == SLOT_CORRECT) ++room_correct[s->room_idx];
    }
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        const int re = comps.instance_entity(u32(T.room), i);
        auto* r = static_cast<RoomState*>(comps.instance_state(u32(T.room), i));
        // OCCUPANCY (GDD §4.1, ruled): a room with a body in it simulates and renders; one without is
        // dormant (its subtree inactive: no physics, drawing, lights, particles or sound) and keeps
        // its state. In co-op every room holding a body is awake.
        r->occupied = 0;
#if MM_HAVE_REGIONS
        // the engine's regions decide (a Region on the room's root, a RegionOccupant on every body,
        // at the region boundary): the game reads the answer
        const int region = room_root(re) >= 0 ? game::world_region_of(room_root(re)) : -1;
        if (region >= 0) r->occupied = game::world_region_awake(region) ? 1 : 0;
        else
#endif
        {
            for (u32 q = 0, np = comps.instance_count(u32(T.player)); q < np && !r->occupied; ++q) {
                const int pe = comps.instance_entity(u32(T.player), q);
                if (in_world(pe) && room_at(world_pos(pe)) == re) r->occupied = 1;
            }
            if (const int root = room_root(re); r->root >= 0 && ents.is_object(root) && ents.active_self(root) != (r->occupied != 0))
                ents.set_active(root, r->occupied != 0);   // (never the room's own object: its MMRoom keeps counting)
        }
        r->slots_total = r->slots_correct = 0;
        if (r->room_idx >= 0 && r->room_idx < Catalog::ROOM_CAP) { r->slots_total = room_total[r->room_idx]; r->slots_correct = room_correct[r->room_idx]; }
        if (r->room_idx >= 0 && pending[r->room_idx] > 0) { const i32 t = r->slots_total - pending[r->room_idx]; r->slots_total = t > r->slots_correct ? t : r->slots_correct; }
        const i32 before = r->restoration;
        r->restoration = room_restoration_pct(r->slots_correct, r->slots_total);
        if (r->room_idx >= 0 && r->unlocked && r->restoration >= 100 && r->slots_total > 0) {
            SplitView sv{ lib->split_room, lib->split_tick, MM_SPLIT_CAP };     // a split per room restored
            if (split_record(sv, name_hash(cat.rooms[r->room_idx].id), lib->run_ticks)) {
            }
        }
        if (r->room_idx >= 0 && r->unlocked) {
            const uint32_t fresh = room_milestones_reached(uint32_t(r->milestones), r->restoration);
            if (fresh) {
                r->milestones |= i32(fresh);
                const i32 renown = room_milestone_renown(cat.rooms[r->room_idx], fresh);
                ledger_earn(*reinterpret_cast<Ledger*>(lib->ledger), LK_RENOWN, renown);
                if (r->restoration < 100)              // (at 100 the room's own moment says it: mm_play_moments.cpp)
                    message(MSG_GAIN, "%s is %d%% restored.", cat.rooms[r->room_idx].name, int(r->restoration));
                sfx_event("renown.gain");
            }
        }
        (void)before;
        // darkness: a body standing in the room carries a darken curse
        r->dark = 0;
        for (u32 k = 0, m = comps.instance_count(u32(T.player)); k < m; ++k) {
            const int pe = comps.instance_entity(u32(T.player), k);
            if (!in_world(pe) || room_at(world_pos(pe)) != re) continue;
            auto* p = static_cast<PlayerState*>(comps.instance_state(u32(T.player), k));
            CurseView cv{ p->curse_def, p->curse_src, p->curse_ticks };
            if (curse_has_kind(cv, cat.curses, cat.curse_count, CK_DARKEN)) r->dark = 1;
        }
        // the lock
        if (!r->unlocked && r->room_idx >= 0) room_try_unlock(r->room_idx);
    }

    // the season turns: a cue (presentation; a static, so a load does not chime)
    {
        static int last_season = -1;
        const int season = clock_now(clock_rules(), lib->clock_ticks).season;
        if (last_season >= 0 && season != last_season) sfx(SFX_SEASON);
        last_season = season;
    }

    MM_LAP(lap, "mm.lib.4_rooms_restoration");
    // 4b. TIME OF DAY on the sky (Simple lighting: the Environment's colour; the Advanced model's
    //     windows read time_of_day_milli). Written from the sim so every peer agrees, when it changes.
#if MM_HAVE_ATMOSPHERE
    // 4a. THE ATMOSPHERE (engine mm/atmosphere): the scene is drawn at the sim clock's hour and
    //     season (the look comes from its authored Atmosphere keys). Presentation: a value handed
    //     over, nothing read back.
    {
        const ClockNow now = clock_now(clock_rules(), lib->clock_ticks);
        const int per = clock_rules().days_per_season > 0 ? clock_rules().days_per_season : 1;
        // the hour at the clock's full precision (the playtest: the sun shafts stepped about once a second, because
        // time_milli is a thousandth of a day, 21.6 ticks of a 36-minute day): milli hours from the tick itself; the
        // season's blend from the same tick (it stepped with time_milli too: lighting's note, 2026-11-28)
        const int64_t dt = clock_rules().day_ticks > 0 ? clock_rules().day_ticks : 12000;
        const int64_t into = (lib->clock_ticks > 0 ? int64_t(lib->clock_ticks) : 0) % dt;
        const int season_milli = ((now.season + 1) % 4) * 1000 + int((int64_t(now.day_of_season) * dt + into) * 1000 / (dt * per));   // 0 winter .. 3000 autumn
        game::world_atmosphere_set(int(into * 24000 / dt), season_milli);
    }
#endif
    const bool atmosphere_owns_sky = T.atmosphere >= 0 && comps.first_entity_with(u32(T.atmosphere)) >= 0;
    if (T.environment >= 0 && !atmosphere_owns_sky && (lib->tick_count % T10(10)) == 0) {
        const int env = comps.first_entity_with(u32(T.environment));
        if (env >= 0) {
            const int tm = clock_now(clock_rules(), lib->clock_ticks).time_milli;
            int lightness = 1000 - (tm > 500 ? tm - 500 : 500 - tm) * 2;      // noon 1000, dawn/dusk 500, midnight 0
            if (lightness < 0) lightness = 0;
            const int night[3] = { 25, 28, 55 }, day[3] = { 170, 160, 140 };
            for (int k = 0; k < 3; ++k) {
                const int want = night[k] + (day[k] - night[k]) * lightness / 1000;
                if (comps.get_field(u32(T.environment), env, u32(k)) != want) comps.set_field(u32(T.environment), env, u32(k), want);
            }
        }
    }

    // 4c. FX: an item's "<name> FX" emitter (authored when the engine has particles) is on while
    //     its curse holds, while a hot Forbidden book is unsettled, or while it gleams. Written
    //     from the sim like a lamp's Light, so every peer agrees; presentation draws it.
    if (T.emitter >= 0) {
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->fx == -2) it->fx = fx_child(e);
            if (it->fx < 0) continue;
            const ItemDef* d = it->cat >= 0 ? &cat.items[it->cat] : nullptr;
            const bool hot = d && d->forbidden == FB_HOT && !(it->mode == IM_SLOTTED) && !(it->flags & IF_DISPELLED);
            const i32 want = ((it->curse_active || hot) && it->still <= 0) || (it->flags & IF_GLEAM) || it->glow > 0 ? (in_world(e) ? 1000 : 0) : 0;
            if (comps.get_field(u32(T.emitter), it->fx, 0) != want) comps.set_field(u32(T.emitter), it->fx, 0, want);
        }
    }

    // 5a. DAYLIGHT through a window (the keeper's bedroom): a "Window Daylight" PointLight follows the clock, written
    //     from the sim like a lamp's light so every peer agrees: full at midday, warm at dawn and dusk, a cool glimmer
    //     at night. Its authored intensity is the midday one.
    daylight_tick();

    MM_LAP(lap, "mm.lib.4abc5a_sky_atmos_fx_daylight");
    // 5. lamps
    for (u32 i = 0, n = comps.instance_count(u32(T.lamp)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.lamp), i);
        auto* l = static_cast<LampState*>(comps.instance_state(u32(T.lamp), i));
        const RoomState* r = room_state_idx(l->room_idx);
        l->effective = (l->lit && !(r && r->dark)) ? 1 : 0;
        if (l->lit) l->kindled = 1;                       // however it came to be lit: from now on it relights free
        // a Light on the same object follows (presentation type; written from the sim so every
        // peer agrees, and only when it changes)
        if (T.light >= 0 && comps.has(u32(T.light), e)) {
            const i32 want = l->effective ? l->intensity : l->dim;
            if (comps.get_field(u32(T.light), e, 1) != want) comps.set_field(u32(T.light), e, 1, want);
        }
        // ...or a PointLight (a candle, a bracket lamp): off when dark unless it keeps a dim glow
        if (T.point_light >= 0 && comps.has(u32(T.point_light), e)) {
            const i32 want = l->effective ? l->intensity : l->dim;
            const i32 on = want > 0 ? 1000 : 0;
            if (comps.get_field(u32(T.point_light), e, 0) != on) comps.set_field(u32(T.point_light), e, 0, on);
            if (want > 0 && comps.get_field(u32(T.point_light), e, 1) != want) comps.set_field(u32(T.point_light), e, 1, want);
        }
        // the flame itself ("<lamp> Flame": a mesh shown while lit)
        if (l->flame == -2) {
            char nm[96];
            std::snprintf(nm, sizeof(nm), "%s Flame", object_name(e));
            l->flame = find_object(nm);
        }
        if (l->flame >= 0 && T.mesh >= 0 && comps.has(u32(T.mesh), l->flame)) game::world_mesh_shown(l->flame, l->effective != 0);
        // THE BEAM ("<lamp> Beam": a SpotLight child; writing rooms.md 30, the great lens turns and the beam sweeps the
        // room): on while the lamp burns, turned round by the sim (run_ticks: saved, the same on every peer) once in
        // twelve seconds, its tilt the authored one
        if (l->beam == -2) {
            char nm[96];
            std::snprintf(nm, sizeof(nm), "%s Beam", object_name(e));
            l->beam = find_object(nm);
            if (l->beam >= 0 && !(T.spot_light >= 0 && comps.has(u32(T.spot_light), l->beam))) l->beam = -1;
        }
        if (l->beam >= 0) {
            const i32 on = l->effective ? 1000 : 0;
            if (comps.get_field(u32(T.spot_light), l->beam, 0) != on) comps.set_field(u32(T.spot_light), l->beam, 0, on);
            if (l->effective) {
                const i32 hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 10;
                const i32 per = 12 * hz;
                const uint64_t turn = uint64_t(u32(lib->run_ticks) % u32(per)) * 0x100000000ull / uint64_t(per);
                const Quatfp tilt = bliss::q_from_axis_angle(Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) }, bliss::bam32(0xF5555555u));
                game::world_set_local_rot(l->beam, bliss::q_mul(yaw_quat(u32(turn)), tilt));   // 15 degrees down
            }
        }
    }

    MM_LAP(lap, "mm.lib.5_lamps");
    // 6. puzzles
    {
        constexpr int W = Catalog::PUZZLE_CAP / 32;
        uint32_t bits[W] = {};
        for (int i = 0; i < cat.puzzle_count; ++i)
            if (has_hash(lib->solved, MM_SOLVED_CAP, name_hash(cat.puzzles[i].id))) bit_set(bits, i);
        WorldFacts facts;
        int fresh[16];
        const int n = puzzles_step(cat, facts, bits, W, fresh, 16);
        for (int k = 0; k < n && k < 16; ++k) {
            const PuzzleDef& pz = cat.puzzles[fresh[k]];
            add_hash(lib->solved, MM_SOLVED_CAP, name_hash(pz.id));
            apply_effects(pz);
            clock_progress();
            // ITS OWN SOUNDS (audio d2b0eaff: the props' events staggered, its stinger unless another just played), at its
            // prompt object; else the general solve
            const int at = pz.prompt_object >= 0 ? find_object(cat.names.at(pz.prompt_object)) : -1;
            if (!audio_puzzle_solved(pz.id, at)) sfx(pz.tier == TIER_SILENT ? SFX_MYSTERY : SFX_PUZZLE);
            if (pz.tier != TIER_SILENT && pz.solved_text[0]) message(MSG_PUZZLE, "%s", pz.solved_text);
        }
        for (int w = 0; w < W; ++w) lib->solved_bits[w] = i32(bits[w]);
        // AGAIN (writing #15): a solved puzzle's "again" effects each time its condition holds afresh
        uint32_t* held = reinterpret_cast<uint32_t*>(lib->again_held);
        for (int i = 0; i < cat.puzzle_count; ++i) {
            const PuzzleDef& pz = cat.puzzles[i];
            if (!pz.again_count || !bit_get(bits, i)) continue;
            const bool now = cond_eval(cat.conds, pz.when, facts);
            bool fresh_now = false;
            for (int k = 0; k < n && k < 16; ++k) fresh_now = fresh_now || fresh[k] == i;
            if (now && !bit_get(held, i) && !fresh_now) apply_effect_list(pz.again, pz.again_count);
            if (now) bit_set(held, i);
            else held[i >> 5] &= ~(1u << (i & 31));
        }
    }

    MM_LAP(lap, "mm.lib.6_puzzles");
    // 6'. THE OBJECTIVES: twice a second (the counts are one pass over the items, kept for the tick)
    if ((lib->tick_count % T10(5)) == 0) objectives_step(false);
    MM_LAP(lap, "mm.lib.6_objectives");
    // 7. curse timers
    for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
        auto* p = static_cast<PlayerState*>(comps.instance_state(u32(T.player), i));
        CurseView cv{ p->curse_def, p->curse_src, p->curse_ticks };
        curse_tick(cv);                                    // (no line: nothing lingers on a body, the book's curse ends with it)
    }
    MM_LAP(lap, "mm.lib.7_curse_timers");
}

} // namespace mm
