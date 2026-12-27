// THE HANDS (simulation): pick up, carry, rotate, place, drop, read — every verb a game command
// applied at the tick boundary, every motion through the physics adapter.
//
// Placement is never refused for being WRONG (PLAN §4.11: wrong guesses are allowed, yield less
// and may provoke curses); it is refused only when the slot is taken or out of reach. Curses and
// boons fire from here on their triggers: carry, open, shelve, misshelve. Forbidden books
// (Stratum IV, §4.10) resist until their room is unlocked: too heavy to lift, too hot to hold,
// or recursive (set down anywhere but home, they return to where they were picked up).
#include "mm_world.h"
#include "mm_physics.h"
#include "logic/keepers_order.h"
#include "logic/next_rooms.h"

#include "../bliss/game/world_api.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "logic/hold.h"

namespace mm {

namespace {

ItemState* item_of(int e) { return state_of<ItemState>(T.item, e); }
const ItemDef* def_of(const ItemState* it) {
    return (it && it->cat >= 0 && it->cat < catalog().item_count) ? &catalog().items[it->cat] : nullptr;
}

// Is the Forbidden room this book belongs to unlocked? (non-Forbidden books: always)
// the room's ward, for this body (catalog.h RoomDef::has_ward): a room without one asks nothing more
bool ward_holds(const RoomDef& r, const PlayerState* p) {
    if (!r.has_ward) return true;
    if (!p) return false;
    if (r.ward_carry[0] && !body_carries(p, r.ward_carry)) return false;
    if (r.ward_levitate && p->levitate <= 0) return false;
    return world_cond(r.ward_when);
}

bool forbidden_unlocked(const ItemDef* d, int* room_out = nullptr, const PlayerState* p = nullptr, const ItemState* it = nullptr) {
    if (!d || d->forbidden == FB_NONE) return true;
    // the book's own Forbidden room when the data names one (the Ash, Lead, Loop or Lodestone Stack): rule 1's
    // "first Forbidden room" would be whichever loads first (the graybox's test vault, in the live catalogue)
    if (d->home_room >= 0 && (catalog().rooms[d->home_room].roles & ROLE_FORBIDDEN)) {
        if (room_out) *room_out = d->home_room;
        if (!room_unlocked_idx(d->home_room)) return false;           // its Stack found first
        // THE CLOSED STACKS (design ruling, 2026-11-27): a stray is handled once its Stack is found AND the keeper has the spell
        // that handles it (writing's `ends: counter:<spell>`), or carries the thing it names; else its Stack's ward
        if (d->handled_by[0]) {
            const uint32_t h = fact_hash(d->handled_by);
            // A HOT STRAY IS COOLED PER WORK (2026-11-28: Douse once per work, like Quell and Fasten): Douse
            // cast on it, or on any volume of its work, cools them all for good (IF_DISPELLED); knowing Douse is not it
            if (d->forbidden == FB_HOT && catalog().spellbook.find_spell_hash(h) >= 0) return it && (it->flags & IF_DISPELLED);
            if (catalog().spellbook.find_spell_hash(h) >= 0) {
                if (!p) return false;
                SpellView sv = spell_view(const_cast<PlayerState*>(p));
                return spells_knows(sv, h);
            }
            if (catalog().find_item(d->handled_by) >= 0) return p && body_carries(p, d->handled_by);
        }
        return ward_holds(catalog().rooms[d->home_room], p);
    }
    LayoutRoom rooms[Catalog::ROOM_CAP];
    const int n = catalog().layout(rooms, Catalog::ROOM_CAP);
    const Destination dst = call_destination(d->call, rooms, n);
    if (room_out) *room_out = dst.room;
    return dst.room >= 0 && room_unlocked_idx(dst.room);
}

// a body carrying an extends-reach boon (the lamplighter's pole) reaches a metre further
i32 reach_bonus(const PlayerState* p) {
    PlayerState* q = const_cast<PlayerState*>(p);
    const CurseView cv{ q->curse_def, q->curse_src, q->curse_ticks };
    return curse_has_kind(cv, catalog().curses, catalog().curse_count, CK_EXTEND_REACH) ? UM(1000) : 0;
}

bool in_reach(const PlayerState* p, int pe, int target, i32 extra_milli) {
    const fp d = bliss::fp_length(world_pos(target) - player_eye(p, pe));
    return d <= milli_fp(p->reach + extra_milli + reach_bonus(p));
}

// an ITEM is in reach by the nearest of it, not only by its origin (one end of a book lying down): what the hands' ray
// offers within reach (mm_physics_simple.cpp raycast, its box) is never then refused
bool item_in_reach(const PlayerState* p, int pe, int target, const ItemState* it) {
    return in_reach(p, pe, target, it->radius) || item_box_distance(target, player_eye(p, pe)) <= milli_fp(p->reach + reach_bonus(p));
}

void every_body_drop_source(int item) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
        auto* q = static_cast<PlayerState*>(comps.instance_state(u32(T.player), i));
        CurseView cv{ q->curse_def, q->curse_src, q->curse_ticks };
        curse_remove_source(cv, item);
    }
}

void claim(const Amounts& a, int32_t scale_milli, const char* what) {
    Amounts got;
    for (int i = 0; i < a.n; ++i) {
        const int32_t v = ledger_scaled(a.amount[i], scale_milli);
        if (v > 0) got.add(a.key[i], v);
    }
    if (!got.n) return;
    ledger_grant(got);
    clock_progress();                                        // reading and shelving are the work that moves the day
    // (what has a counter on the screen says it there, "+1"; a line only for what has none)
    char line[160];
    int len = 0;
    for (int i = 0; i < got.n && len < int(sizeof(line)) - 40; ++i)
        if (resource_counter(got.key[i]) < 0)
            len += std::snprintf(line + len, sizeof(line) - size_t(len), "%s+%d %s", len ? ", " : "", got.amount[i],
                                 catalog().ledger.name[got.key[i]]);
    if (len) message(MSG_GAIN, "%s: %s", what, line);
}

void light_room_lamps(int room_idx) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.lamp)); i < n; ++i) {
        auto* l = static_cast<LampState*>(comps.instance_state(u32(T.lamp), i));
        if (l->room_idx == room_idx) l->lit = 1;
    }
}

// A BOOK'S OWN PLACE (design ruling, 2026-11-27: "highlight the shelf row ... a gentle sound ... right shelf but wrong slot,
// and a more substantial sound of the book sliding into the right place"): a place named for it (an id rule: the
// Register Case), else its rank among every book its run takes, in the Keeper's Order, is its slot in the run's
// order. Deterministic (the sim's sound and the frame's lit row ask the same), -1 when nothing takes it.
} // namespace

static int shelf_home_slot_uncached(int item);
// A BOOK'S PLACE IS FIXED (2026-11-28, house-size profiling): it is a function of the catalogue and
// of the slots as authored (rules, runs, orders), never of who sits where. The HUD asks every frame
// a book is held (the edge hint) and the scan is slots x slots: 8-14 ms a frame in a 5000-slot
// house. Remembered per item for as long as the slot and item pools are the ones it was found in.
// EVERY BOOK'S PLACE, ONCE (round 40's targeted slice, 3b29725c: a place into a slot cost 210 ms in Debug, nearly all of it
// this ask for a book met for the first time -- every slot, then every item with its rule checked, per book): the whole
// house's answer from shelf_home_slots_all's one pass, kept while the slot and item pools are the ones it was found in;
// the item's own instance reads it (the per-item scan stays as shelf_home_slot_one, for the slice's cross-check)
// the game's last whole-house home pass: how long it took (ms) and how many times it has run
static double g_home_pass_ms = -1;
static int g_home_pass_n = 0;
double home_pass_last_ms() { return g_home_pass_ms; }
int home_pass_count() { return g_home_pass_n; }
int shelf_home_slot(int item) {
    static std::vector<int> all;
    static u32 cns = ~0u, cni = ~0u;
    static int cfs = -2, cls = -2;
    auto& comps = game::W_comps();
    if (T.slot < 0 || T.item < 0 || !item_of(item)) return shelf_home_slot_uncached(item);
    const u32 ns = comps.instance_count(u32(T.slot)), ni = comps.instance_count(u32(T.item));
    const int fs = ns ? comps.instance_entity(u32(T.slot), 0) : -1, ls = ns ? comps.instance_entity(u32(T.slot), ns - 1) : -1;
    if (ns != cns || ni != cni || fs != cfs || ls != cls) {
        cns = ns; cni = ni; cfs = fs; cls = ls;
        // (timed: 2026-12-10: is this a hitch a player meets? mm_debug_home_pass_ms in the web build, e2e_hands)
        const auto t0 = std::chrono::steady_clock::now();
        shelf_home_slots_all(all);
        g_home_pass_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (boot_window_open()) boot_phase_add(BP_HOME_PASS, g_home_pass_ms);
        ++g_home_pass_n;
    }
    const i32 k = comps.instance_index(u32(T.item), item);
    return k >= 0 && size_t(k) < all.size() ? all[size_t(k)] : shelf_home_slot_uncached(item);
}
int shelf_home_slot_one(int item) {
    struct Memo { int item = -1, cat = -1, slot = -1; u32 nslots = 0, nitems = 0; int first_slot = -1, last_slot = -1; };
    static Memo memo[16];
    static unsigned next = 0;
    auto& comps = game::W_comps();
    const ItemState* it = item_of(item);
    if (!it || T.slot < 0 || T.item < 0) return shelf_home_slot_uncached(item);
    const u32 ns = comps.instance_count(u32(T.slot)), ni = comps.instance_count(u32(T.item));
    const int fs = ns ? comps.instance_entity(u32(T.slot), 0) : -1, ls = ns ? comps.instance_entity(u32(T.slot), ns - 1) : -1;
    for (const Memo& m : memo)
        if (m.item == item && m.cat == it->cat && m.nslots == ns && m.nitems == ni && m.first_slot == fs && m.last_slot == ls) return m.slot;
    Memo& m = memo[next++ % 16];
    m = Memo{ item, it->cat, shelf_home_slot_uncached(item), ns, ni, fs, ls };
    return m.slot;
}
// EACH BOOK'S OWN RUN (engine audit, 2026-11-28: "shelf_home_slot ranks a book among every book its run's rule takes,
// including books homed elsewhere (a named place or another run)", 8 of 121 sampled differed from the test's home_of):
// a book's home run is that of the first run slot (in slot order) whose rule takes it, unless a place is named for it
// (-2). Fixed as the slots are, so remembered per item instance until the slot or item pool changes; the rules are
// looked at once per distinct rule, in the order their first run slot comes
static i32 home_run_of(u32 item_inst) {
    static std::vector<std::pair<i32, i32>> rules;          // (rule, run of its first run slot; -2 a named place)
    static std::vector<i32> memo;                           // per item instance: -3 not yet, -2 named, -1 none, else run
    static u32 cns = ~0u, cni = ~0u;
    static int cfs = -2, cls = -2;
    auto& comps = game::W_comps();
    const u32 ns = comps.instance_count(u32(T.slot)), ni = comps.instance_count(u32(T.item));
    const int fs = ns ? comps.instance_entity(u32(T.slot), 0) : -1, ls = ns ? comps.instance_entity(u32(T.slot), ns - 1) : -1;
    if (ns != cns || ni != cni || fs != cfs || ls != cls) {
        cns = ns; cni = ni; cfs = fs; cls = ls;
        rules.clear();
        memo.assign(ni, -3);
        std::vector<char> seen;
        for (u32 i = 0; i < ns; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            const int ri = s->rule_idx;
            const SlotRule* r = slot_rule(ri);
            if (!r || ri < 0) continue;
            if (size_t(ri) >= seen.size()) seen.resize(size_t(ri) + 1, 0);
            if (r->kind == RULE_ID) {                       // -2 a named place that counts toward a room, -4 one that does not
                const i32 v = s->room_idx >= 0 ? -2 : -4;
                if (!seen[size_t(ri)]) { seen[size_t(ri)] = 1; rules.push_back({ ri, v }); }
                else if (v == -2) for (auto& rr : rules) if (rr.first == ri) rr.second = -2;   // (a later place of it counts)
                continue;
            }
            if (seen[size_t(ri)]) continue;
            if (s->run_name < 0) continue;                  // (a lone slot: the rule's first run slot may come later)
            seen[size_t(ri)] = 1;
            rules.push_back({ ri, s->run_name });
        }
    }
    if (item_inst >= memo.size()) return -1;
    i32& m = memo[item_inst];
    if (m != -3) return m;
    const ItemDef* od = def_of(static_cast<const ItemState*>(comps.instance_state(u32(T.item), item_inst)));
    m = -1;
    if (!od) return m;
    // A PLACE NAMED FOR IT THAT COUNTS TOWARD NO ROOM (the Return Rite's lip in the Returns, Adele Rochat's second diary's
    // place) does not take it out of its shelf run (round 41's re-gate: the Loop Stack's 1064 slots hold its 1064 books, those
    // two among them; left out, the other 1062 were each homed one or two places early, and the run's last two had no book)
    bool named_uncounted = false;
    for (const auto& rr : rules) {
        const SlotRule* r = slot_rule(rr.first);
        if (!r || !slot_rule_accepts(*r, catalog(), *od)) continue;
        if (rr.second == -2) { m = -2; break; }             // a place named for it wins, wherever it comes
        if (rr.second == -4) { named_uncounted = true; continue; }
        if (m == -1) m = rr.second;                         // (the first run's; go on looking for a named place)
    }
    if (m == -1 && named_uncounted) m = -2;                 // no run: its place is the named one
    return m;
}
// EVERY BOOK'S PLACE AT ONCE (round 39's gate: the slice's "every book has a home" called shelf_home_slot for each of the
// house's 32,631 items, and each call ranks the book among all the items -- ~10^9 rule checks, 20 minutes silent): the
// same answer as shelf_home_slot, per item instance, from one pass. A book's home rule is the first rule (by its first
// run slot, in slot order) that takes it; the books of one rule in shelf order (ties by entity) take its run's slots in
// order (by order, then instance), the k-th the k-th, none where two slots share an order; a named place: as before
void shelf_home_slots_all(std::vector<int>& out, int only_room) {
    auto& comps = game::W_comps();
    const u32 ns = comps.instance_count(u32(T.slot)), ni = comps.instance_count(u32(T.item));
    out.assign(ni, -1);
    struct Rule { i32 rule, run; bool named, counted; };
    std::vector<Rule> rules;
    std::vector<char> seen;
    for (u32 i = 0; i < ns; ++i) {
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        const int ri = s->rule_idx;
        const SlotRule* r = slot_rule(ri);
        if (!r || ri < 0) continue;
        if (size_t(ri) >= seen.size()) seen.resize(size_t(ri) + 1, 0);
        if (r->kind == RULE_ID) {                           // a named place; counted when any place of it counts toward a room
            if (!seen[size_t(ri)]) { seen[size_t(ri)] = 1; rules.push_back({ ri, -2, true, s->room_idx >= 0 }); }
            else if (s->room_idx >= 0) for (Rule& rr : rules) if (rr.rule == ri) rr.counted = true;
            continue;
        }
        if (seen[size_t(ri)]) continue;
        if (s->run_name < 0) continue;
        // ONE ROOM'S RUNS ONLY (the slice's shelve_room, design ruling 2026-12-10): the named places stay (whether a book is named
        // decides that it takes no run home), the runs are this room's
        if (only_room >= 0 && s->room_idx != only_room) continue;
        seen[size_t(ri)] = 1;
        rules.push_back({ ri, s->run_name, false, true });
    }
    // THE RULES THAT COULD TAKE AN ITEM, FOUND BY INDEX (2026-12-10; the slice's timing: this pass was ~130 s at -O0,
    // 32,631 items against 1,405 rules, each shelf rule working out the item's destination again only to find another
    // room). A shelf rule takes only items whose destination is its room, and a named place only the item of its id
    // (slot_rules.cpp), so each item is offered the rules of its destination's room, the named places of its own id, and
    // every rule of any other kind -- in the rules' own order, each still asked slot_rule_accepts: the same answer
    std::unordered_map<i32, std::vector<u32>> shelf_by_room;
    std::unordered_map<std::string, std::vector<u32>> named_by_id;
    std::vector<u32> other_rules;
    for (u32 k = 0; k < u32(rules.size()); ++k) {
        const SlotRule* r = slot_rule(rules[k].rule);
        if (!r) continue;
        if (r->kind == RULE_SHELF) shelf_by_room[r->room].push_back(k);
        else if (r->kind == RULE_ID) named_by_id[std::string(r->text)].push_back(k);
        else other_rules.push_back(k);
    }
    static const std::vector<u32> none;
    // each item's home rule (index into rules), or a named place. A place named for it that counts toward no room keeps it
    // in its shelf run (as home_run_of: the Loop Stack's Return Rite and Adele Rochat's second diary, round 41's re-gate)
    std::vector<i32> home(ni, -1);
    std::vector<char> named(ni, 0);
    std::vector<u32> cand;
    // (a boot profile, 2026-12-11: this loop was most of the first game frame's 614 ms in the web build -- the
    //  rooms laid out again for every item's destination, and the destination worked out again by every shelf rule asked.
    //  Laid out once here, worked out once per item: the same answers)
    LayoutRoom lay[Catalog::ROOM_CAP];
    const int nlay = catalog().layout(lay, Catalog::ROOM_CAP);
    for (u32 i = 0; i < ni; ++i) {
        const ItemDef* d = def_of(static_cast<const ItemState*>(comps.instance_state(u32(T.item), i)));
        if (!d) continue;
        const std::vector<u32>* by_room = &none;
        Destination dest{};
        if (d->has_call) {
            dest = item_destination(catalog(), *d, lay, nlay);
            if (dest.kind != DEST_UNKNOWN) { auto f = shelf_by_room.find(dest.room); if (f != shelf_by_room.end()) by_room = &f->second; }
        }
        const auto fn = named_by_id.find(std::string(d->id));
        const std::vector<u32>& by_id = fn != named_by_id.end() ? fn->second : none;
        cand.clear();
        cand.insert(cand.end(), by_room->begin(), by_room->end());
        cand.insert(cand.end(), by_id.begin(), by_id.end());
        cand.insert(cand.end(), other_rules.begin(), other_rules.end());
        std::sort(cand.begin(), cand.end());               // the rules' own order
        bool named_uncounted = false;
        for (const u32 k : cand) {
            const SlotRule* r = slot_rule(rules[k].rule);
            if (!r || !slot_rule_accepts(*r, catalog(), *d, dest)) continue;
            if (rules[k].named && rules[k].counted) { named[i] = 1; break; }
            if (rules[k].named) { named_uncounted = true; continue; }
            if (home[i] < 0) home[i] = i32(k);
        }
        if (!named[i] && named_uncounted && home[i] < 0) named[i] = 1;   // no run: its place is the named one
    }
    // a run's slots, in order
    std::unordered_map<i32, std::vector<std::pair<i32, u32>>> run_slots;
    for (u32 i = 0; i < ns; ++i) {
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->run_name >= 0 && (only_room < 0 || s->room_idx == only_room)) run_slots[s->run_name].push_back({ s->order, i });
    }
    for (auto& kv : run_slots) std::sort(kv.second.begin(), kv.second.end());
    auto key = [](const ItemDef* x) { ShelfKey k{}; k.call = x->call; k.has_div = x->has_div; k.div_year = x->div_year; k.set_index = x->set_index; return k; };
    std::vector<std::vector<u32>> members(rules.size());
    for (u32 i = 0; i < ni; ++i) if (!named[i] && home[i] >= 0) members[size_t(home[i])].push_back(i);
    for (size_t k = 0; k < rules.size(); ++k) {
        auto& m = members[k];
        if (m.empty()) continue;
        std::vector<std::pair<ShelfKey, u32>> keyed;
        keyed.reserve(m.size());
        for (u32 i : m) keyed.push_back({ key(def_of(static_cast<const ItemState*>(comps.instance_state(u32(T.item), i)))), i });
        std::sort(keyed.begin(), keyed.end(), [&](const auto& a, const auto& b) {
            const int c = shelf_order_cmp(a.first, b.first);
            if (c) return c < 0;
            return comps.instance_entity(u32(T.item), a.second) < comps.instance_entity(u32(T.item), b.second);
        });
        const auto it = run_slots.find(rules[k].run);
        if (it == run_slots.end()) continue;
        const auto& run = it->second;
        for (size_t rank = 0; rank < keyed.size() && rank < run.size(); ++rank) {
            if (rank > 0 && run[rank].first == run[rank - 1].first) continue;
            out[keyed[rank].second] = comps.instance_entity(u32(T.slot), run[rank].second);
        }
    }
    // a named place (or one that counts toward no room, when there is no other home): as shelf_home_slot finds it (not in a
    // one-room pass: its caller walks a named book home_of's way)
    // BY INDEX TOO (2026-12-10: the fast slice's whole-house pass took 31.8 s in RelWithDebInfo, and the game runs
    // it on the first held book after a load and whenever an item comes or goes): shelf_home_slot_uncached scanned all
    // ~32,600 slots for each of ~1,240 named books. Its answer for a named book with a place that counts toward a room is
    // the first such slot in slot order whose rule takes it; those slots are found here by the book's id. A book whose
    // named place counts toward no room (two in the house) still asks the uncached way
    if (only_room < 0) {
        std::unordered_map<i32, std::vector<u32>> counted_slots;   // a named rule: its slots that count toward a room, in order
        for (u32 i = 0; i < ns; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            const SlotRule* r = slot_rule(s->rule_idx);
            if (r && r->kind == RULE_ID && s->room_idx >= 0) counted_slots[s->rule_idx].push_back(i);
        }
        for (u32 i = 0; i < ni; ++i) {
            if (!named[i]) continue;
            const ItemDef* d = def_of(static_cast<const ItemState*>(comps.instance_state(u32(T.item), i)));
            u32 first = ~0u;
            if (d) {
                const auto fn = named_by_id.find(std::string(d->id));
                if (fn != named_by_id.end())
                    for (const u32 k : fn->second) {
                        const SlotRule* r = slot_rule(rules[k].rule);
                        if (!r || !slot_rule_accepts(*r, catalog(), *d)) continue;
                        const auto cs = counted_slots.find(rules[k].rule);
                        if (cs != counted_slots.end() && !cs->second.empty() && cs->second.front() < first) first = cs->second.front();
                    }
            }
            out[i] = first != ~0u ? comps.instance_entity(u32(T.slot), first)
                                  : shelf_home_slot_uncached(comps.instance_entity(u32(T.item), i));
        }
    }
}
static int shelf_home_slot_uncached(int item) {
    const ItemDef* d = def_of(item_of(item));
    if (!d) return -1;
    auto& comps = game::W_comps();
    int s0 = -1, named_uncounted = -1;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.slot), i);
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        const SlotRule* r = slot_rule(s->rule_idx);
        if (!r || !slot_rule_accepts(*r, catalog(), *d)) continue;
        // named for it: the place that counts toward a room is its home; one that counts toward none (the oilskin's peg in
        // the Keepers' Study, a puzzle's moment: engine audit's completability bot, 2026-11-28) only when there is no other
        // home at all, named or a run
        if (r->kind == RULE_ID) { if (s->room_idx >= 0) return e; if (named_uncounted < 0) named_uncounted = e; continue; }
        if (s->run_name >= 0 && s0 < 0) s0 = e;
    }
    // (its shelf run before an uncounted place: the Catalogue's volumes are the hall's, not the lectern's; engine audit, round 29)
    if (s0 < 0) return named_uncounted;
    const SlotState* run0 = state_of<SlotState>(T.slot, s0);
    const SlotRule* r0 = slot_rule(run0->rule_idx);
    int best = -1, best_order = 0x7fffffff, rank = 0, run_len = 0;
    // its rank: the books the run takes that come before it in shelf order (ties by entity: stable)
    auto key = [&](const ItemDef* x) { ShelfKey k{}; k.call = x->call; k.has_div = x->has_div; k.div_year = x->div_year; k.set_index = x->set_index; return k; };
    const ShelfKey mine = key(d);
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int ie = comps.instance_entity(u32(T.item), i);
        if (ie == item) continue;
        const ItemDef* od = def_of(static_cast<const ItemState*>(comps.instance_state(u32(T.item), i)));
        if (!od || !slot_rule_accepts(*r0, catalog(), *od)) continue;
        if (home_run_of(i) != run0->run_name) continue;     // homed elsewhere: a named place, or another run first
        const int c = shelf_order_cmp(key(od), mine);
        if (c < 0 || (c == 0 && ie < item)) ++rank;
    }
    // the run's slots in order (by order, then instance: stable): the rank-th, when it is the first of its order (as the
    // old count-below did: rank slots strictly below it). Once a pass over the run, not the run times the house's slots
    std::vector<std::pair<i32, u32>> run;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->run_name == run0->run_name) run.push_back({ s->order, i });
    }
    run_len = int(run.size());
    if (rank >= run_len) return -1;
    std::sort(run.begin(), run.end());
    if (rank > 0 && run[size_t(rank)].first == run[size_t(rank) - 1].first) return -1;
    best = comps.instance_entity(u32(T.slot), run[size_t(rank)].second);
    (void)best_order;
    return best;
}

// A LAMP IN A LINE (writing's gap 10b): "the desk lamp", not "Desk Lamp" bare; a name with its owner's ("Flett's
// Lamp") stands as it is
void lamp_name(int e, char* out, size_t n) {
    const char* nm = object_name(e);
    if (std::strchr(nm, '\'') || !std::strncmp(nm, "The ", 4)) { std::snprintf(out, n, "%s", nm); return; }
    // A ROOM'S PLAIN LAMPS ARE NUMBERED FOR THE SAVE, NOT THE PLAYER (art's unique names, 2026-12-11: "Lamp" -> "Lamp 1",
    // "Lamp 2" ...): "Lamp <digits>" reads "the lamp"; a lamp named for what it is (Reading Lamp 1) reads as before
    size_t len = std::strlen(nm);
    if (!std::strncmp(nm, "Lamp ", 5) && len > 5 && std::strspn(nm + 5, "0123456789") == len - 5) len = 4;
    size_t o = size_t(std::snprintf(out, n, "the "));
    for (size_t k = 0; k < len && o + 1 < n; ++k) { const char c = nm[k]; out[o++] = (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c; }
    out[o] = 0;
}
// a consumable's name as writing gives it (panel-texts consumables), in lower case: "lamp oil", "candle"
void consumable_name(const char* id, char* out, size_t n) {
    char key[64];
    std::snprintf(key, sizeof(key), "consumables.%s.name", id);
    const char* nm = catalog().message_text(key, id);
    size_t o = 0;
    for (const char* c = nm; *c && o + 1 < n; ++c) out[o++] = (*c >= 'A' && *c <= 'Z') ? char(*c - 'A' + 'a') : (*c == '_' ? ' ' : *c);
    out[o] = 0;
}

namespace {

// the two shelving sounds (audio's events; stand-ins until its clips land)
void shelve_sound(bool right_slot, int slot_e) {
    const char* id = right_slot ? "shelve.right_slot" : "shelve.right_row";
    if (catalog().audio.event(fact_hash(id))) sfx_event(id, slot_e);
    else if (right_slot) sfx(SFX_PLACE_OK, slot_e);           // stand-in: the substantial one
    else sfx(SFX_PAGE, slot_e);                                // stand-in: the gentle one
}

} // namespace

// WHAT SHELVING THIS HERE COMES TO: the shelving itself asks this, and so does the slot's colour, so they cannot disagree.
// *returns: a recursive Forbidden book, which goes back where it was found unless this is its room
PlaceOutcome place_outcome(const PlayerState* p, int item, int slot_e, bool* returns) {
    const ItemState* it = item_of(item);
    const SlotState* s = state_of<SlotState>(T.slot, slot_e);
    const ItemDef* d = def_of(it);
    if (returns) *returns = false;
    if (!s || !d) return PLACE_WRONG;
    int froom = -1;
    const bool unlocked = forbidden_unlocked(d, &froom, p, it);
    const bool back = forbidden_returns(d->forbidden, unlocked, s->room_idx == froom && froom >= 0);
    if (returns) *returns = back;
    const SlotRule* rule = slot_rule(s->rule_idx);
    if (back || !rule || !slot_rule_accepts(*rule, catalog(), *d)) return PLACE_WRONG;
    return shelf_home_slot(item) == slot_e ? PLACE_HOME : PLACE_ROW;
}

namespace {

void place_in_slot(PlayerState* p, int pe, int item, int slot_e) {
    ItemState* it = item_of(item);
    SlotState* s = state_of<SlotState>(T.slot, slot_e);
    const ItemDef* d = def_of(it);
    if (!it || !s) return;
    bool returns = false;
    const PlaceOutcome outcome = place_outcome(p, item, slot_e, &returns);
    if (returns) {
        item_release_from(item, pe);
        const Vec3fp home = { milli_fp(it->home_x), milli_fp(it->home_y), milli_fp(it->home_z) };
        const Quatfp hq = { milli_fp(it->home_qx), milli_fp(it->home_qy), milli_fp(it->home_qz), milli_fp(it->home_qw) };
        item_to_room_at(item, home);                       // (into the room it goes back to, first)
        physics().teleport(item, home, bliss::q_normalize(hq));
        sfx_event("closed.loop.return", item);             // the ribbon's snap, where it lands again
        message(MSG_CURSE, "The book suddenly disappears.");
        return;
    }
    item_release_from(item, pe);
    const bliss::Transform& w = game::W_entities().world(slot_e);
    item_to_room_at(item, w.pos);                          // (a slot in another room -- Recall's: the item goes with it)
    physics().place(item, w.pos, w.rot);
    it->mode = IM_SLOTTED;
    it->slot = slot_e;
    s->occupant = item;
    if (!d) return;
    if (d->forbidden == FB_HOT) sfx_event("closed.ash.held_end", item);            // shelved: the heat settles
    else if (d->forbidden == FB_HEAVY) sfx_event("closed.lead.set_down", slot_e);
    const bool correct = outcome != PLACE_WRONG, own = outcome == PLACE_HOME;
    if (LibraryState* lib = library()) {
        lib->last_place_slot = slot_e;
        lib->last_place_body = pe;
        lib->last_place_outcome = d->is_book ? outcome : PLACE_DOC;
        ++lib->place_serial;
    }
    if (correct) shelve_sound(own, slot_e);           // right row: gentle; its own slot: the slide
    else sfx(SFX_PLACE_WRONG, slot_e);
    if (correct && !(it->flags & IF_SHELVE_CLAIMED)) sfx(SFX_TEJA, -1, 150);
    if (correct) {
        // the yield of a first correct shelving, less what a wrong guess already paid
        if (!(it->flags & IF_SHELVE_CLAIMED)) {
            it->flags |= IF_SHELVE_CLAIMED;
            item_flags_changed();                      // (item_shelved's index)
            claim(d->shelve_yield, (it->flags & IF_WRONG_CLAIMED) ? 750 : 1000, d->name);
        }
        // remedy: correct placement breaks a shelve-remedied curse
        if (d->curse >= 0 && it->curse_active && catalog().curses[d->curse].remedy == RM_SHELVE) {
            it->curse_active = 0;
            every_body_drop_source(item);
            message(MSG_BOON, "The book goes still.");
            sfx(SFX_BOON);
        }
        item_apply_curse_trigger(item, pe, TR_SHELVE);
    } else {
        if (!(it->flags & (IF_WRONG_CLAIMED | IF_SHELVE_CLAIMED))) {
            it->flags |= IF_WRONG_CLAIMED;
            claim(d->shelve_yield, 250, "A guess");
        }
        item_apply_curse_trigger(item, pe, TR_MISSHELVE);
    }
    (void)p;
}

// A CARD, A BOARD, A SHEET (made standing, its face to -Z, thin) let go lies on its back, its face up and its top away from the
// keeper: let go as it was held, it stood balanced on its edge. The pose it is let go in, its middle where it was
bool laid_flat(int item, u32 yaw, Vec3fp* at, Quatfp* rot) {
    const ItemDef* d = def_of(item_of(item));
    auto& ents = game::W_entities();
    auto& comps = game::W_comps();
    const int body = ents.first_child(item);
    if (!d || d->is_book || body < 0 || T.collider < 0 || !comps.has(u32(T.collider), body)) return false;
    const i32 hx = comps.get_field(u32(T.collider), body, 3), hy = comps.get_field(u32(T.collider), body, 4), hz = comps.get_field(u32(T.collider), body, 5);
    if (hz > UM(10) || hy < hz * 2 || hx < hz * 2) return false;
    const Vec3fp mid = ents.local(body).pos;
    const Vec3fp c = *at + bliss::q_rotate(*rot, mid);
    const Quatfp turn = bliss::q_from_axis_angle(Vec3fp{ fp::from_int(0), fp::from_int(1), fp::from_int(0) }, yaw);
    const Quatfp back = bliss::q_from_axis_angle(Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) }, 1u << 30);   // (a quarter turn)
    *rot = bliss::q_normalize(bliss::q_mul(turn, back));
    *at = c - bliss::q_rotate(*rot, mid);
    return true;
}

// `yaw`, `pitch` (not both 0): a way pointed, as a body's look. What it meets in reach is where the thing is set down; meeting
// nothing there, it is let go from the hand as ever
void drop_here(PlayerState* p, int pe, int item, u32 yaw = 0, u32 pitch = 0) {
    ItemState* it = item_of(item);
    const ItemDef* d = def_of(it);
    int froom = -1;
    const bool unlocked = forbidden_unlocked(d, &froom, p, it);
    const bool in_room = froom >= 0 && room_idx_at(world_pos(item)) == froom;
    item_release_from(item, pe);
    if (d && forbidden_returns(d->forbidden, unlocked, in_room)) {
        const Vec3fp home = { milli_fp(it->home_x), milli_fp(it->home_y), milli_fp(it->home_z) };
        const Quatfp hq = { milli_fp(it->home_qx), milli_fp(it->home_qy), milli_fp(it->home_qz), milli_fp(it->home_qw) };
        item_to_room_at(item, home);
        physics().teleport(item, home, bliss::q_normalize(hq));
        sfx_event("closed.loop.return", item);
        message(MSG_CURSE, "The book suddenly disappears.");
        return;
    }
    // LET GO CLEAR OF THE SHELF (late-join's soak A, a7f65dea: the letter, set down 0.9 m from a hearth-hall case the
    // keeper faced, was let go where the hands held it, inside the case's collider; parted from it, it went down through
    // the floor to y -25): let go inside something static, it comes back toward the keeper, an eighth of the way at a
    // time, to the first place it is clear (its base, its middle, its top along its own height; fixed-point queries)
    const bliss::Transform w = game::W_entities().world(item);
    const Vec3fp up = bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), milli_fp(UM(110)), fp::from_int(0) });
    auto inside = [&](const Vec3fp& at) {
        for (int k = 0; k < 3; ++k) {
            const Vec3fp q{ at.x + up.x * fp::from_int(k), at.y + up.y * fp::from_int(k), at.z + up.z * fp::from_int(k) };
            if (physics().overlaps_static(q, milli_fp(UM(30)))) return true;
        }
        return false;
    };
    const Vec3fp me = world_pos(pe);
    Vec3fp at = w.pos;
    // LEFT BEHIND (4949d4d4's targeted slice: a book carried through the Reading Room Doors and let go at once lay at the
    // Vestibule's hand spot, 250 m back, stored with the sleeping Vestibule): a held thing still far from its holder (the
    // door's carry not yet done) is set down from the hand, where the keeper holds it
    bool moved = false;
    if (p && bliss::fp_length(Vec3fp{ at.x - me.x, fp::from_int(0), at.z - me.z }) > fp::from_int(3)) {
        at = me + forward_of(u32(p->yaw), 0) * milli_fp(UM(600)) + Vec3fp{ fp::from_int(0), milli_fp(UM(1200)), fp::from_int(0) };
        moved = true;
    }
    if (p && (yaw || pitch)) {
        const Vec3fp eye = player_eye(p, pe), dir = forward_of(yaw, pitch);
        const fp far_ = milli_fp(p->reach + reach_bonus(p)), hit = physics().cast_static(eye, dir, far_), clear = milli_fp(UM(150));
        if (hit < far_) { at = eye + dir * (hit > clear ? hit - clear : fp::from_int(0)); moved = true; }
    }
    // THIS SIDE OF THE WALL, OVER A FLOOR (late-join's set-down trace on 541ddb57: the keeper 0.9 m from a Hearth Hall
    // slot, the hands at hold distance reached through the case and the wall: the letter was let go 0.5 m past the wall
    // plane, in open air, and fell): from the keeper's eye to the spot, the first static it meets brings the spot back to
    // 15 cm short of it; and with no floor within 3 m under the spot, it is set at the keeper's feet
    {
        const Vec3fp eye = me + Vec3fp{ fp::from_int(0), milli_fp(p ? p->eye_cur : UM(1600)), fp::from_int(0) };
        const Vec3fp to = at - eye;
        const fp len = bliss::fp_length(to);
        if (len > milli_fp(UM(10))) {
            const Vec3fp dir = bliss::fp_normalize(to);
            const fp hit = physics().cast_static(eye, dir, len);
            if (hit < len) {
                const fp back = hit > milli_fp(UM(150)) ? hit - milli_fp(UM(150)) : fp::from_int(0);
                at = eye + dir * back;
            }
        }
        const fp down = physics().cast_static(at, Vec3fp{ fp::from_int(0), fp::from_int(-1), fp::from_int(0) }, fp::from_int(3));
        if (!(down < fp::from_int(3))) at = me + Vec3fp{ fp::from_int(0), milli_fp(UM(300)), fp::from_int(0) };
    }
    const Vec3fp from = at;
    for (int k = 1; k <= 8 && inside(at); ++k)
        at = Vec3fp{ from.x + (me.x - from.x) * fp::from_ratio(k, 8), from.y, from.z + (me.z - from.z) * fp::from_ratio(k, 8) };
    // SET DOWN, NOT THROWN (late-join's soak A on 541ddb57: the letter, let go clear 2.8 m from the wall, was 6 m off and
    // beyond the wall 2 s later, falling: it left the hand with the hold's velocity -- just popped up from the stack and
    // driven to the hand -- and a thin letter at speed went through the wall): let go, it is still (teleport zeroes its
    // linear and angular velocity), wherever it is put
    // (moved only when it must be -- in a static, past a wall, over no floor: 3e45d575's gate, a book set down just
    //  through a door was not in the room after, with every set-down a teleport; else it is only stilled where it is)
    Quatfp rot = w.rot;
    const bool flat = laid_flat(item, p ? u32(p->yaw) : 0u, &at, &rot);
    if (!flat && !moved && at.x == w.pos.x && at.y == w.pos.y && at.z == w.pos.z) {
        const Vec3fp v = physics().velocity(item);
        physics().impulse(item, Vec3fp{ fp::from_int(0) - v.x, fp::from_int(0) - v.y, fp::from_int(0) - v.z });
        return;
    }
    item_to_room_at(item, at);
    physics().teleport(item, at, rot);
}

void grab_item(PlayerState* p, int pe, int target, bool ignore_reach);

} // namespace

// OLDER SAVES' BOARDS AND CARDS: a thin thing no hand has had, kept standing on its edge as an older scene laid it, is laid on
// its back where it stands (mm_save_compat.cpp, after a load). How many
int lay_boards() {
    // (by what they are, not by their boxes: a sleeping room keeps none. mm, standing: the middle's height over the foot, the
    //  foot's drop under the origin, half the thickness)
    static const struct { const char* id; i32 middle, under, half; } BOARDS[] = {
        { "memory-theatre.image-", 83, 0, 8 }, { "cipher-cabinet.card-", 38, 0, 4 }, { "map-gallery.tulls-map", 38, 0, 4 }, { "chapel-of-rites.flett-bookmark", 85, 30, 5 } };
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    const Quatfp back = bliss::q_from_axis_angle(Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) }, 1u << 30);
    int laid = 0;
    for (u32 i = 0, n = T.item >= 0 ? comps.instance_count(u32(T.item)) : 0; i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat < 0 || catalog().items[it->cat].is_book || (it->mode != IM_LOOSE && it->mode != IM_FALLING) || (it->flags & IF_FOUND)) continue;
        for (const auto& b : BOARDS) {
            if (std::strncmp(catalog().items[it->cat].id, b.id, std::strlen(b.id))) continue;
            const int e = comps.instance_entity(u32(T.item), i);
            const bool awake = in_world(e);
            const Vec3fp at = awake ? world_pos(e) : ents.local(e).pos;
            const Quatfp was = awake ? ents.world(e).rot : ents.local(e).rot;
            if (bliss::q_rotate(was, Vec3fp{ fp::from_int(0), fp::from_int(1), fp::from_int(0) }).y < milli_fp(900)) break;   // (standing straight, as it was laid)
            const Quatfp rot = bliss::q_normalize(bliss::q_mul(was, back));
            const Vec3fp off = bliss::q_rotate(rot, Vec3fp{ fp::from_int(0), milli_fp(UM(b.middle)), fp::from_int(0) });
            const Vec3fp to{ at.x - off.x, at.y - milli_fp(UM(b.under - b.half)), at.z - off.z };                              // (its middle over where it stood, on what it stood on)
            if (awake) physics().teleport(e, to, rot);
            else { ents.local(e).pos = to; ents.local(e).rot = rot; }
            ++laid;
            break;
        }
    }
    return laid;
}

// (the slice's bulk shelving: a room's thousand volumes set in their slots as a keeper's place would, without the walk)
void place_in_slot_now(int pe, int item, int slot_e) { place_in_slot(state_of<PlayerState>(T.player, pe), pe, item, slot_e); }

// THE BAG COUNTS AS HELD (design ruling, 2026-11-27): only the book in the hand goes in, and a fleeing book "never makes it into
// your bag unless you've uncursed the book with a magic spell": while its flee curse is live (not broken by shelving,
// not warded, not dispelled) the bag refuses it. A recursive (Loop) book will not go in either (writing forbidden.md:
// it would be back where it was lifted) until its handling is known (Fasten) or it is warded
bool item_can_bag(int item, int pe) {
    const ItemState* it = item_of(item);
    const ItemDef* d = def_of(it);
    if (!d || it->still > 0 || (it->flags & IF_DISPELLED)) return true;
    if (d->curse >= 0 && it->curse_active && catalog().curses[d->curse].kind == CK_FLEE) return false;
    if (d->forbidden != FB_RECURSIVE) return true;
    return forbidden_unlocked(d, nullptr, state_of<PlayerState>(T.player, pe), it);
}

// ---- MMUse ------------------------------------------------------------------------------------
void wheel_pose(int e, const UseState* u) {
    const int faces = u->faces / 1000 > 0 ? u->faces / 1000 : 1;
    const Quatfp base = bliss::q_normalize(Quatfp{ milli_fp(u->base_qx), milli_fp(u->base_qy), milli_fp(u->base_qz), milli_fp(u->base_qw) });
    // face k shows at face0 - k * 360 / faces about the wheel's X (art's SM_WordWheel_n sockets)
    const i64 milli_deg = i64(u->face0) - i64(u->face % faces) * 360000LL / faces;
    const u32 turn = u32(i64(milli_deg) * 4294967296LL / 360000LL);
    const Quatfp spin = bliss::q_from_axis_angle(Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) }, turn);
    game::W_entities().local(e).rot = bliss::q_normalize(bliss::q_mul(base, spin));
}

// A CHOICE's options are its children named "<name> Option: <what>", in order: the face shows one
// (sim state, so every peer and a loaded save show the same quilt).
static const char* option_of(int e, int c) {
    const char* nm = object_name(c);
    const char* base = object_name(e);
    const size_t bl = std::strlen(base);
    if (std::strncmp(nm, base, bl) || std::strncmp(nm + bl, " Option: ", 9)) return nullptr;
    return nm + bl + 9;
}
void choice_show(int e, const UseState* u) {
    auto& ents = game::W_entities();
    int k = 0;
    for (int c = ents.first_child(e); c > 0; c = ents.next_sibling(c)) {
        if (!option_of(e, c)) continue;
        const bool on = k++ == u->face;
        if (ents.active_self(c) != on) ents.set_active(c, on);
    }
}
const char* choice_option(int e, const UseState* u, char* out, int cap) {
    auto& ents = game::W_entities();
    int k = 0;
    out[0] = 0;
    for (int c = ents.first_child(e); c > 0; c = ents.next_sibling(c)) {
        const char* o = option_of(e, c);
        if (o && k++ == u->face) { std::snprintf(out, size_t(cap), "%s", o); break; }
    }
    return out;
}

bool station_takes(const ActionInput& in, const ItemState* it) {
    if (!it || it->cat < 0) return false;
    const ItemDef& d = catalog().items[it->cat];
    switch (in.what) {
    case IN_ITEM: return it->cat == in.item;
    case IN_KIND: return !std::strcmp(d.kind, in.kind);
    case IN_TORN: return (d.torn || (it->flags & IF_PAGE_OUT)) && !(it->flags & IF_MENDED);
    }
    return false;
}

// The loose items lying within a station's reach that some recipe of this station takes: its inputs. (ONLY THE ONES IT
// COULD USE, round 41: the first 16 loose things in reach were taken, whatever they were, and by the Hearth Hall's hob --
// the grate's layers, the festival table's, the house's mess and dressing -- the meal and the buttermilk 0.64 m off the
// girdle were not among them: "Nothing on the press makes anything yet." with the recipe read and the fire lit). No cap:
// 32 torn books by a mending press would otherwise hide another recipe's one input
static int station_inputs(int station, uint32_t station_hash, i32 radius, std::vector<int>& out) {
    auto& comps = game::W_comps();
    const Catalog& cat = catalog();
    const Vec3fp c = world_pos(station);
    out.clear();
    for (u32 i = 0, ni = comps.instance_count(u32(T.item)); i < ni; ++i) {
        const int ie = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if ((it->flags & IF_SPENT) || (it->mode != IM_LOOSE && it->mode != IM_FALLING)) continue;
        bool wanted = false;
        for (int r = 0; r < cat.action_count && !wanted; ++r) {
            const ActionDef& a = cat.actions[r];
            if (a.kind != ACT_RECIPE || a.station != station_hash) continue;
            for (int k = 0; k < a.input_count && !wanted; ++k) wanted = station_takes(a.inputs[k], it);
        }
        if (!wanted || !in_world(ie) || bliss::fp_length(world_pos(ie) - c) > milli_fp(radius)) continue;
        out.push_back(ie);
    }
    return int(out.size());
}

static bool needs_hold(const ActionDef& a) { return world_cond(a.needs); }

static void action_done(const ActionDef& a) {
    apply_effect_list(a.effects, a.effect_count);
    clock_progress();
    if (a.text[0]) message(MSG_PUZZLE, "%s", a.text);
}

bool use_object(PlayerState* p, int pe, int target) {
    UseState* u = state_of<UseState>(T.use, target);
    if (!u) return false;
    if (!in_reach(p, pe, target, u->radius)) return true;
    const Catalog& cat = catalog();
    if (u->kind == UK_WHEEL) {                                  // a word wheel: one face on
        const int faces = u->faces / 1000 > 0 ? u->faces / 1000 : 1;
        u->face = (u->face + 1) % faces;
        wheel_pose(target, u);
        sfx_event("dial.click", target);                    // (audio-coverage: wheels and dials were silent)
        return true;
    }
    if (u->kind == UK_BELL) {                                   // a bell: rung (its group's peal records it)
        if (u->act >= 0 && !needs_hold(cat.actions[u->act])) {  // the gate (the ropes still knotted)
            if (cat.actions[u->act].refuse[0]) message(MSG_WARN, "%s", cat.actions[u->act].refuse);
            return true;
        }
        if (LibraryState* lib = library()) {
            if (lib->rung_n >= 16) {
                for (int i = 1; i < 16; ++i) { lib->rung_group[i - 1] = lib->rung_group[i]; lib->rung_bell[i - 1] = lib->rung_bell[i]; }
                lib->rung_n = 15;
            }
            lib->rung_group[lib->rung_n] = u->group;
            lib->rung_bell[lib->rung_n] = u->answer / 1000;
            ++lib->rung_n;
        }
        ++u->count;
        {                                                 // each bell its own note (audio: bell.ring.<answer>), else the one
            char ev[24];
            std::snprintf(ev, sizeof(ev), "bell.ring.%d", int(u->answer / 1000));
            sfx_event(catalog().audio.event(fact_hash(ev)) ? ev : "bell.ring", target);
        }
        return true;
    }
    if (u->kind == UK_CHOICE) {                                 // the quilt, the curtains: the next option
        const int faces = u->faces / 1000 > 0 ? u->faces / 1000 : 1;
        u->face = (u->face + 1) % faces;
        choice_show(target, u);
        sfx_event("use.choice", target);                    // cloth and leather (the quilt, the curtains)
        return true;
    }
    if (u->kind == UK_USE) {                                    // the cot, a drawer, the glue-pot
        if (u->act < 0) return true;
        const ActionDef& a = cat.actions[u->act];
        if (use_spent(u)) return true;                 // (the prompt no longer offers it)
        if (!needs_hold(a)) { if (a.refuse[0]) message(MSG_WARN, "%s", a.refuse); return true; }
        if (!ledger_try_spend(a.cost)) { message(MSG_WARN, "You do not have what that takes."); return true; }
        ++u->count;
        action_done(a);
        if (const AudioCues::UseSound* us = cat.audio.use_sound(a.hash))   // audio's "uses": a drawer, the ropes, a push
            for (int k = 0; k < us->n; ++k) sfx_event(cat.audio.str(us->event[k]), target, us->delay_ms[k]);
        return true;
    }
    // a STATION: the first recipe whose inputs lie on it, whose needs hold and that you can afford
    const uint32_t station = fact_hash(game::W_table().get_str(u32(u->use)));
    std::vector<int> lying;                                // (no cap: what a recipe could use, all of it in reach)
    const int nl = station_inputs(target, station, u->radius, lying);
    const char* refused = nullptr;
    for (int r = 0; r < cat.action_count; ++r) {
        const ActionDef& a = cat.actions[r];
        if (a.kind != ACT_RECIPE || a.station != station) continue;
        int took[4] = { -1, -1, -1, -1 };
        bool all = true;
        for (int k = 0; k < a.input_count && all; ++k) {
            all = false;
            for (int j = 0; j < nl; ++j) {
                bool used = false;
                for (int q = 0; q < k; ++q) used |= took[q] == lying[j];
                if (used || !station_takes(a.inputs[k], state_of<ItemState>(T.item, lying[j]))) continue;
                took[k] = lying[j];
                all = true;
                break;
            }
        }
        if (!all) continue;
        if (!needs_hold(a)) { if (!refused && a.refuse[0]) refused = a.refuse; continue; }
        if (!ledger_try_spend(a.cost)) { if (!refused) refused = "You do not have the materials for that."; continue; }
        for (int k = 0; k < a.input_count; ++k) {
            ItemState* it = state_of<ItemState>(T.item, took[k]);
            if (!it) continue;
            if (a.mend && it->cat >= 0 && (cat.items[it->cat].torn || (it->flags & IF_PAGE_OUT))) item_mended(took[k]);
            if (a.consume) it->flags |= IF_SPENT;
        }
        fx_burst(target, 24);
        if (a.mend) sfx(SFX_SPELL_MEND, target);
        else sfx_event("craft.make", target);             // the press, the bench: its own take (was the shelving thud)
        action_done(a);
        return true;
    }
    message(MSG_INFO, "%s", refused ? refused : "Nothing on the press makes anything yet.");
    return true;
}

namespace {

} // namespace

// ---- PORTAL DOORS (GDD §4.1, ruled): rooms are separate places; a door puts you at its twin ----
void item_to_room_of(int item, int body) {
    if (body < 0) return;
    item_to_room_at(item, world_pos(body));
}
void item_to_room_at(int item, const Vec3fp& at) {
    const RoomState* rs = state_of<RoomState>(T.room, room_at(at));
    if (!rs || item < 0) return;
    const int root = room_root(room_at(at));
    if (root < 0) return;
    if (game::W_entities().parent(item) != root) game::world_reparent_keep_world(item, root);
}

// (A LOOKUP, NOT A CACHE: it was written into DoorState.partner the first time it was asked, and the HUD's hover asks it (door_shut) from
//  on_frame -- every byte of a door's state is hashed, so a frame moved the sim hash, and in co-op a peer that had hovered a door hashed
//  differently from one that had not: the slice's "FATAL DESIGN ERROR: an on_frame callback moved the sim hash", MMHud's on_frame moving
//  MMDoor. A walk of the doors, about a hundred, when it is asked)
static int door_partner(int e, const DoorState* d) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.door)); i < n; ++i) {
        const int oe = comps.instance_entity(u32(T.door), i);
        const auto* o = static_cast<const DoorState*>(comps.instance_state(u32(T.door), i));
        if (oe != e && o->def == d->def && o->def >= 0 && (o->end > 500) != (d->end > 500)) return oe;
    }
    return -1;
}

// IS THIS DOOR SHUT TO THE KEEPER, and how: what the hover offers and what a press says both ask this. Nothing is spent or opened here
DoorShut door_shut(int target, const Amounts** price) {
    if (price) *price = nullptr;
    DoorState* d = state_of<DoorState>(T.door, target);
    if (!d || d->def < 0) return DOOR_OPEN;
    const Catalog& cat = catalog();
    const DoorDef& dd = cat.doors[d->def];
    if (dd.kind == DK_SEALED && (dd.lock < 0 || !world_cond(dd.lock))) return DOOR_LOCKED;
    if (dd.kind == DK_ONE_WAY && d->end > 500) return DOOR_LOCKED;
    if (!world_cond(dd.lock)) {
        char id[48];
        std::snprintf(id, sizeof(id), "open:%s", dd.id);
        const int ai = cat.find_action_hash(fact_hash(id));
        if (ai < 0 || !needs_hold(cat.actions[ai])) return DOOR_LOCKED;
        if (price) *price = &cat.actions[ai].cost;
        return DOOR_PRICED;
    }
    const int other = door_partner(target, d);
    const DoorState* od = other >= 0 ? state_of<DoorState>(T.door, other) : nullptr;
    const int far_room = od ? dd.room[od->end > 500 ? 1 : 0] : -1;
    if (far_room >= 0 && T.room >= 0 && !room_unlocked_idx(far_room)) {
        const RoomDef& rd = cat.rooms[far_room];
        if (rd.unlock < 0 || !world_cond(rd.unlock)) return DOOR_LOCKED;
    }
    return DOOR_OPEN;
}
// the book a condition wants shelved (every volume of it), -1 none
static int wants_shelved(int root) {
    const CondPool& pool = catalog().conds;
    if (root < 0 || root >= pool.node_count) return -1;
    const CondNode& n = pool.nodes[root];
    if (n.op == C_SHELVED) return n.a;
    if (n.op != C_ALL) return -1;
    for (int k = 0; k < n.kid_count; ++k) if (const int a = wants_shelved(pool.kids[n.first_kid + k]); a >= 0) return a;
    return -1;
}
// WHY IT IS SHUT ("Locked." told nobody anything), the first of: writing's own line for the door (messages `door.<id>`); what opening it
// wants (the action's refusal); the puzzle whose place the door itself is -- with, off Hard, how many volumes of the book it waits for are
// still missing. "Locked." only where nothing is written
// THE RENOWN STILL WANTING (the director, 2026-12-26: a locked renown door says "Need [X] more Renown to open.", none of "it does
// not know you yet"): what its condition asks of renown, at its root or under an all-of, less what the house has; 0 when that is met
int renown_short(int root) {
    const CondPool& P = catalog().conds;
    if (root < 0 || root >= P.node_count) return 0;
    const CondNode& n = P.nodes[root];
    if (n.op == C_LEDGER && n.a == LK_RENOWN) return std::max(0, int(n.b - ledger_balance(LK_RENOWN)));
    if (n.op != C_ALL) return 0;
    int most = 0;
    for (int k = 0; k < n.kid_count; ++k) most = std::max(most, renown_short(P.kids[n.first_kid + k]));
    return most;
}
const char* door_reason(int target, char* out, size_t cap) {
    out[0] = 0;
    DoorState* d = state_of<DoorState>(T.door, target);
    if (!d || d->def < 0) return out;
    const Catalog& cat = catalog();
    const DoorDef& dd = cat.doors[d->def];
    if (dd.kind == DK_SEALED) { std::snprintf(out, cap, "The doors are barred."); return out; }
    if (dd.kind == DK_ONE_WAY && d->end > 500) { std::snprintf(out, cap, "It will not open from this side."); return out; }
    char id[64];
    std::snprintf(id, sizeof(id), "door.%s", dd.id);
    if (const char* own = cat.message_text(id, ""); *own) { std::snprintf(out, cap, "%s", own); return out; }
    std::snprintf(id, sizeof(id), "open:%s", dd.id);
    const int ai = cat.find_action_hash(fact_hash(id));
    if (ai >= 0 && !needs_hold(cat.actions[ai])) {
        if (const int x = renown_short(cat.actions[ai].needs); x > 0) {
            std::snprintf(out, cap, "Need %d more Renown to open.", x);   // (the director's words)
            return out;
        }
        if (cat.actions[ai].refuse[0]) { std::snprintf(out, cap, "%s", cat.actions[ai].refuse); return out; }
    }
    const LibraryState* lib = library();
    for (int i = 0; i < cat.puzzle_count; ++i) {
        const PuzzleDef& pz = cat.puzzles[i];
        if (pz.prompt_object < 0 || std::strcmp(cat.names.at(pz.prompt_object), object_name(target))) continue;
        if (lib && (u32(lib->solved_bits[i >> 5]) >> (i & 31) & 1u)) continue;
        const Catalog::Look* L = cat.look_of(0, i);
        std::snprintf(out, cap, "%s", L && L->examine[0] ? L->examine : pz.prompt);
        const int book = wants_shelved(pz.when);
        if (book < 0) return out;
        int volumes = 0, home = 0;
        const u32 h = fact_hash(cat.names.at(book));
        auto& comps = game::W_comps();
        for (u32 k = 0, n = comps.instance_count(u32(T.item)); k < n; ++k) {
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), k));
            if (it->cat < 0 || cat.items[it->cat].book_hash != h) continue;
            ++volumes;
            home += (it->flags & IF_SHELVE_CLAIMED) != 0;     // (put right once counts, wherever it is now: the lock's own rule)
        }
        if (!volumes) return out;
        const int missing = volumes - home;
        if (!missing) {                                       // the book is all there: the room is what it waits for
            if (const char* t = cat.message_text("teach.primer_waiting", ""); *t) std::snprintf(out, cap, "%s", t);
            return out;
        }
        const RoomState* rs = state_of<RoomState>(T.room, room_at(world_pos(target)));
        if (const char* t = cat.message_text("teach.key_waiting", ""); rs && rs->restoration >= 25 && *t) std::snprintf(out, cap, "%s", t);
        if (difficulty_now() == DIFF_HARD) return out;
        char nb[8], more[160];
        std::snprintf(nb, sizeof(nb), "%d", missing);
        text_of(more, sizeof(more), missing == 1 ? "door_volume_missing" : "door_volumes_missing",
                missing == 1 ? "1 volume of A Short Key is not home yet." : "{n} volumes of A Short Key are not home yet.", { "{n}", nb });
        const size_t len = std::strlen(out);
        std::snprintf(out + len, cap - len, " %s", more);
        return out;
    }
    std::snprintf(out, cap, "Locked.");
    return out;
}

// A LOCKED DOOR'S OPENING (writing/rooms.md: "each flag:*-open is set when its unlock condition is met
// and paid"): the data's use "open:<door id>" says what it needs and what it costs; taking the door
// pays it and runs its effects (which set the door's flag). True when the door is now open.
static bool open_door(const DoorDef& dd, int target) {
    char why[480];
    char id[48];
    std::snprintf(id, sizeof(id), "open:%s", dd.id);
    const Catalog& cat = catalog();
    const int ai = cat.find_action_hash(fact_hash(id));
    if (ai < 0) { message(MSG_WARN, "%s", door_reason(target, why, sizeof(why))); return false; }
    const ActionDef& a = cat.actions[ai];
    if (!needs_hold(a)) { message(MSG_WARN, "%s", door_reason(target, why, sizeof(why))); return false; }
    if (!ledger_try_spend(a.cost)) {
        char line[96];
        int len = 0;
        for (int i = 0; i < a.cost.n && len < int(sizeof(line)) - 32; ++i)
            len += std::snprintf(line + len, sizeof(line) - size_t(len), "%s%d %s", i ? " and " : "", a.cost.amount[i],
                                 cat.ledger.name[a.cost.key[i]]);
        message(MSG_WARN, "Locked. It takes %s.", line);
        return false;
    }
    action_done(a);
    sfx(SFX_UNLOCK, -1);
    if (!world_cond(dd.lock)) { message(MSG_WARN, "%s", door_reason(target, why, sizeof(why))); return false; }
    return true;
}

bool use_door(PlayerState* p, int pe, int target) {
    DoorState* d = state_of<DoorState>(T.door, target);
    if (!d) return false;
    if (!in_reach(p, pe, target, d->radius) || d->def < 0) return true;
    const DoorDef& dd = catalog().doors[d->def];
    // a SEALED door opens only once its lock holds (the outer doors: after the ending, on your timeline's wing)
    if (dd.kind == DK_SEALED && (dd.lock < 0 || !world_cond(dd.lock))) { message(MSG_INFO, "The doors are barred."); return true; }
    if (dd.kind == DK_ONE_WAY && d->end > 500) { message(MSG_INFO, "It will not open from this side."); return true; }
    const int other = door_partner(target, d);
    if (other < 0) { message(MSG_INFO, "It opens onto somewhere unfinished."); return true; }
    if (!world_cond(dd.lock) && !open_door(dd, target)) { sfx_event("door.locked", target); return true; }   // the handle rattles and will not give
    // THE ROOM BEYOND KEEPS ITS OWN RULE (2026-12-03: the Undercroft's lock was flag:bag, the Cellar Archive's
    // rule the bag AND the house at 45 %; the bot walked in at 28 %): no door lets a keeper into a room still locked
    {
        const DoorState* od0 = state_of<DoorState>(T.door, other);
        const int far_room = (od0 && od0->end > 500) ? dd.room[1] : (od0 ? dd.room[0] : -1);
        if (far_room >= 0 && !room_try_unlock(far_room)) {
            char why[480];                                 // (writing's line for the door, else whose room it is)
            if (std::strcmp(door_reason(target, why, sizeof(why)), "Locked.")) message(MSG_WARN, "%s", why);
            else message(MSG_WARN, "It will not open yet.");
            sfx_event("door.locked", target);
            return true;
        }
    }
    // THROUGH: to the other end's threshold, facing into its room (a deterministic command; the
    // fade is the frame's)
    const DoorState* od = state_of<DoorState>(T.door, other);
    const bliss::Transform& w = game::W_entities().world(other);
    const Vec3fp back = bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) });
    Vec3fp at = w.pos + back * milli_fp(od ? od->spawn : UM(1200));
    at.y = w.pos.y;
    const u32 yaw = u32(i64(od ? od->face : 0) * 4294967296LL / 360000LL);
#if MM_HAVE_REGIONS
    game::world_teleport(pe, -1, at, game::W_entities().world(pe).rot, false);
#else
    game::W_entities().local(pe).pos = at;
#endif
    p->yaw = i32(yaw);
    p->vy = 0;
    ++p->travels;
    bring_held_along(p, pe);                                  // what you carry comes with you
    pet_follow_through(pe);                                   // and who follows you (Novel: its Follower)
    // audio's portal sequence (audio_cues.json "portals", 900 ms, ruled): the near door opens by its CLASS
    // (heard here: the room left is already asleep), the passage (the fold for an impossible door) with the
    // stratum's sting for a single-stratum wing, and the far door closing behind the keeper by its own class
    char ev[40];
    std::snprintf(ev, sizeof(ev), "portal.%s.open", door_class(d));
    sfx_event(ev, -1);
    sfx_event(d->impossible > 500 ? "portal.fold" : "portal.through", -1, 350);
    if (d->stratum / 1000 >= 1 && d->stratum / 1000 <= 4) {
        std::snprintf(ev, sizeof(ev), "portal.stratum.%d", int(d->stratum / 1000));
        sfx_event(ev, -1, 350);
    }
    std::snprintf(ev, sizeof(ev), "portal.%s.close", door_class(od));
    sfx_event(ev, other, 900);
    return true;
}

// Would this door let the keeper through if it were tried now? As use_door decides it, changing nothing
static bool door_would_open(const DoorDef& dd, int far_room) {
    const Catalog& cat = catalog();
    const LibraryState* lib = library();
    if (!lib) return false;
    const Ledger& purse = *reinterpret_cast<const Ledger*>(lib->ledger);
    if (!world_cond(dd.lock)) {
        char id[48];
        std::snprintf(id, sizeof(id), "open:%s", dd.id);
        const int ai = dd.kind == DK_SEALED ? -1 : cat.find_action_hash(fact_hash(id));
        if (ai < 0 || !needs_hold(cat.actions[ai]) || !ledger_can_afford(purse, cat.actions[ai].cost)) return false;
    }
    const RoomState* r = room_state_idx(far_room);
    if (!r || r->unlocked) return true;
    const RoomDef& rd = cat.rooms[far_room];
    return rd.unlock >= 0 && world_cond(rd.unlock) && ledger_can_afford(purse, rd.unlock_cost);
}

// THE ROOMS BEHIND THIS ROOM'S DOORS, FETCHED BEFORE THE KEEPER GETS THERE (logic/next_rooms.h): the engine is told which, at once
// when the keeper comes into another room and twice a second while there. Until 2026-12-17 nobody told it, and a room began to load when the keeper was in it. epoch: which world this is (a
// load's entities are others, and the engine has forgotten the rooms it was told). on: off under the title, where the first
// load is still coming. Presentation only, for this screen's own player
void next_rooms_frame(int pe, double now_ms, int epoch, bool on) {
#if MM_HAVE_REGIONS
    static NextRooms named;
    static int told[NextRooms::CAP] = {}, told_n = 0, told_epoch = -1, told_in = -1;
    static double next_ms = 0.0;
    if (epoch != told_epoch) { told_epoch = epoch; told_n = 0; told_in = -1; named = NextRooms{}; next_ms = 0.0; }
    if (!on || pe < 0 || T.door < 0) return;
    const Vec3fp at = world_pos(pe);
    const RoomState* here = state_of<RoomState>(T.room, room_at(at));
    if (!here || here->room_idx < 0) return;                  // (between rooms: as it was)
    if (here->room_idx == told_in && now_ms < next_ms) return;
    told_in = here->room_idx;
    next_ms = now_ms + 500.0;
    const Catalog& cat = catalog();
    auto& comps = game::W_comps();
    DoorAhead d[64];
    int n = 0;
    for (u32 i = 0, m = comps.instance_count(u32(T.door)); i < m && n < 64; ++i) {
        const auto* o = static_cast<const DoorState*>(comps.instance_state(u32(T.door), i));
        if (o->def < 0) continue;
        const DoorDef& dd = cat.doors[o->def];
        const int end = o->end > 500 ? 1 : 0, far_room = dd.room[1 - end];
        if (dd.room[end] != here->room_idx || far_room < 0 || far_room == here->room_idx) continue;
        if (dd.kind == DK_ONE_WAY && end == 1) continue;      // (opens from the other side only)
        if (dd.kind == DK_SEALED && !world_cond(dd.lock)) continue;
        const Vec3fp to = world_pos(comps.instance_entity(u32(T.door), i)) - at;
        const float x = to.x.to_float_presentation_only(), z = to.z.to_float_presentation_only();
        d[n].room = far_room;
        d[n].opens = door_would_open(dd, far_room);
        d[n++].dist = std::sqrt(x * x + z * z) / float(UNITS_PER_METRE);
    }
    const NextRooms want = next_rooms(d, n, named);
    if (want.same(named)) return;
    named = want;
    for (int k = 0; k < told_n; ++k) game::world_render_prefetch_region(told[k], false);
    told_n = 0;
    for (int k = 0; k < want.n; ++k) {
        const int re = room_entity_idx(want.room[k]);
        if (re < 0) continue;
        if (room_root(re) < 0) continue;
        game::world_render_prefetch_region(room_root(re), true);
        told[told_n++] = room_root(re);
    }
#else
    (void)pe; (void)now_ms; (void)epoch; (void)on;
#endif
}

const char* door_class(const DoorState* d) {
    static const char* const K[] = { "oak", "hidden", "iron", "curtain", "trapdoor" };
    const char* s = d ? game::W_table().get_str(u32(d->audio_class)) : "";
    for (const char* k : K) if (s && !std::strcmp(s, k)) return k;
    return "oak";
}

// A HELD THING'S HAND: a heavy thing lags (its stiffness, and the force cap with it, by its weight); a thing of a
// book's weight or less is held gently, 30 N at most and damped at 20/s (physics, 2026-12-03: the engine's 150 N
// yanked a 250 g book off a heap at 14-26 m/s and shoved its neighbours at ~4 m/s). 30 N still lifts it at ~110 m/s^2.
HoldParams hold_params_for_weight(i32 weight_milli) {
    HoldParams hp;
    if (weight_milli > 1000) hp.stiffness_milli = i32(1000 * 1000 / weight_milli);
    else { hp.max_force_milli = 30000; hp.damping_milli = 20000; }
    return hp;
}

void bring_held_along(PlayerState* p, int pe) {
    if (!p) return;
    for (int k = 0; k < MM_BAG_CAP; ++k) if (p->bag_items[k] >= 0) item_to_room_of(p->bag_items[k], pe);
    for (int k = 0; k < MM_STACK_CAP; ++k) if (p->stack_items[k] >= 0) item_to_room_of(p->stack_items[k], pe);
    if (p->held < 0) return;
    const int held = p->held;
    ItemState* it = item_of(held);
    const Vec3fp hand = world_pos(pe) + forward_of(u32(p->yaw), 0) * milli_fp(UM(600)) +
                        Vec3fp{ fp::from_int(0), milli_fp(UM(1200)), fp::from_int(0) };
    const i32 mode = it ? it->mode : IM_HELD;
#if MM_HAVE_REGIONS
    // the engine carries the hold across (world_teleport): into the room the holder is in
    const int hr = room_at(world_pos(pe));
    game::world_teleport(held, hr >= 0 && room_root(hr) >= 0 ? room_root(hr) : game::W_entities().parent(held), hand,
                         game::W_entities().world(held).rot, false);
    if (it) { it->mode = mode; it->holder = pe; }
    if (!(T.rigid >= 0 && game::world_physics_model() == 1 && game::W_comps().has(u32(T.rigid), held)))
        physics().hold_begin(held, hold_params_for_weight(it && it->cat >= 0 ? catalog().items[it->cat].weight_milli : 1000));
#else
    item_to_room_of(held, pe);
    physics().teleport(held, hand, game::W_entities().world(held).rot);
    if (it) { it->mode = mode; it->holder = pe; }
    physics().hold_begin(held, hold_params_for_weight(it && it->cat >= 0 ? catalog().items[it->cat].weight_milli : 1000));
#endif
}

int hold_kind(int item) {
    const ItemState* it = state_of<ItemState>(T.item, item);
    if (!it || it->cat < 0 || catalog().items[it->cat].is_book) return HOLD_AUTO;
    const ItemDef& d = catalog().items[it->cat];
    if (d.hold) return d.hold;
    ItemBox b;
    if (!item_box(item, &b)) return d.bulky ? HOLD_WIDE : HOLD_SMALL;
    const auto mm = [](fp v) { return int(fp_milli(v)) * 2; };
    return hold_of_size(mm(b.half.x), mm(b.half.y), mm(b.half.z), d.bulky);
}
int hold_stated(int item) {
    const ItemState* it = state_of<ItemState>(T.item, item);
    return it && it->cat >= 0 && !catalog().items[it->cat].is_book ? int(catalog().items[it->cat].hold) : 0;
}
// (a book, or a document: the letter you start with goes under the first book you take up. A teapot has words to read too, and does not)
bool stacks_in_hands(int item) {
    const ItemState* it = state_of<ItemState>(T.item, item);
    if (!it || it->cat < 0) return false;
    const ItemDef& d = catalog().items[it->cat];
    return d.is_book ? !d.bulky : d.text >= 0 && hold_kind(item) == HOLD_FLAT;
}
namespace {

// CARRY A STACK (design ruling, playtest 2026-11-27d #6: "I cannot hold a stack of books in my hand... they should stack into my
// hands"): taking a book while holding one tucks the held one under it, as many as economy.json's hand_stack (the held one
// too); setting the top one down (on a shelf, on the floor, in the bag) brings the next up into the hands. The tucked books
// are kept as the bag keeps its own (IM_BAGGED, out of the world, the body their holder): THE STACK COUNTS AS HELD, so a
// cursed book in it goes on cursing (the director's rule, as for the bag); drawn at the lower right (src/mm_hud.cpp)
int stack_count(const PlayerState* p) {
    int n = 0;
    for (i32 v : p->stack_items) n += v >= 0 ? 1 : 0;
    return n;
}
bool stack_push_held(PlayerState* p, int pe) {
    const int item = p->held;
    ItemState* it = item_of(item);
    const ItemDef* d = def_of(it);
    if (!it || !d || !stacks_in_hands(item)) return false;
    const int cap = catalog().hand_stack < MM_STACK_CAP + 1 ? catalog().hand_stack : MM_STACK_CAP + 1;
    if (stack_count(p) + 1 >= cap) { char nb[8]; std::snprintf(nb, sizeof(nb), "%d", cap); say(MSG_WARN, "hands_stack_full", "You can carry {n} books at once.", "{n}", nb); return false; }
    int k = 0;
    while (k < MM_STACK_CAP && p->stack_items[k] >= 0) ++k;
    if (k >= MM_STACK_CAP) return false;
    item_release_from(item, pe, true);                    // still held, as the bag holds: its curses go on
    p->stack_items[k] = item;
    it->mode = IM_BAGGED;
    it->holder = pe;
    it->vel_x = it->vel_y = it->vel_z = 0;
    game::W_entities().set_active(item, false);
    return true;
}

// THE BOOK DROP'S LID: a thing of its own in the scene, its origin on its hinge, shut over the hopper's mouth. One press on it
// or on the hopper swings it back 110 degrees, its collider with it, and it stays so; what lies on it (the Loop diary) comes
// down by the keeper's feet. Its shut turn is the hopper's own: the two stand square to each other
bool open_drop_lid(PlayerState* p, int pe, int target) {
    LibraryState* lib = library();
    if (!lib || !drop_lid_shut(target)) return false;
    if (!in_reach(p, pe, drop_hopper(), UM(1000))) return true;
    const int lid = find_object("Hopper Lid");
    const bliss::Transform& w = game::W_entities().world(lid);
    auto& comps = game::W_comps();
    std::vector<int> on;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if ((it->mode != IM_LOOSE && it->mode != IM_FALLING) || !in_world(e)) continue;
        const Vec3fp l = bliss::q_rotate(bliss::q_conjugate(w.rot), world_pos(e) - w.pos);   // (the lid: 0.79 wide, 0.59 from its hinge)
        if (bliss::fp_abs(l.x) < milli_fp(UM(500)) && l.z < milli_fp(UM(100)) && l.z > -milli_fp(UM(700)) && l.y > -milli_fp(UM(20)) && l.y < milli_fp(UM(800)))
            on.push_back(e);
    }
    for (size_t k = 0; k < on.size(); ++k) set_at_feet(p, pe, on[k], int(k));
    lib->drop_lid = 1;
    sfx_event("furniture.drawer", lid);
    return true;
}
void grab(PlayerState* p, int pe, int target) {
    if (open_drop_lid(p, pe, target)) return;
    if (p->held >= 0 && target >= 0 && state_of<DoorState>(T.door, target)) { use_door(p, pe, target); return; }
    if (p->held >= 0 && target >= 0 && in_world(target)) {              // a book onto the stack in the hands
        const ItemState* tt = item_of(target);
        const ItemDef* td = def_of(tt);
        if (!tt || !td || !td->is_book || tt->mode == IM_HELD || tt->mode == IM_BAGGED || !item_in_reach(p, pe, target, tt)) return;
        if (!stack_push_held(p, pe)) return;
        grab_item(p, pe, target, false);
        if (p->held < 0) stack_pop_into_hands(p, pe);    // it would not come: the one tucked under comes back up
        return;
    }
    if (p->held >= 0 || target < 0 || !in_world(target)) return;
    if (use_door(p, pe, target)) return;
    if (use_object(p, pe, target)) return;
    if (pet_touch(p, pe, target)) return;                  // Novel: pet it
    // a lamp: kindle or snuff
    if (LampState* l = state_of<LampState>(T.lamp, target)) {
        if (!in_reach(p, pe, target, l->radius)) return;
        char lamp[96];
        lamp_name(target, lamp, sizeof(lamp));
        if (l->lit) { l->lit = 0; sfx(SFX_SNUFF, target); return; }
        const char* fuel = game::W_table().get_str(u32(l->fuel));
        if (!std::strcmp(fuel, "kindle")) {                   // a hearth, a brazier under a vat: only the spell lights it
            message(MSG_INFO, "%s%s will not take a match.", lamp[0] == 't' ? "T" : "", lamp[0] == 't' ? lamp + 1 : lamp);
            return;
        }
        const int key = *fuel ? ledger_key(catalog().ledger, fuel) : LK_NONE;
        Amounts cost;
        // THE FIRST LIGHTING COSTS (design ruling, 2026-11-27); after it a lamp is snuffed and re-lit free, as often as you like
        if (key >= 0 && l->cost > 0 && !l->kindled) cost.add(key, l->cost / 1000 > 0 ? l->cost / 1000 : 1);
        // A CANDLE LIGHTS AN OIL LAMP (writing's onboarding gap 10a; spells.md 4: a first lighting takes oil or a candle):
        // with no oil, a lamp-oil lamp takes one candle instead (the starting candle lights the first lamp)
        const char* used = fuel;
        if (cost.n && !std::strcmp(fuel, "lamp_oil") && library() &&
            !ledger_can_afford(*reinterpret_cast<const Ledger*>(library()->ledger), cost)) {
            const int ck = ledger_key(catalog().ledger, "candle");
            Amounts alt;
            if (ck >= 0 && alt.add(ck, 1) && ledger_can_afford(*reinterpret_cast<const Ledger*>(library()->ledger), alt)) {
                cost = alt;
                used = "candle";
            }
        }
        char fname[48];
        consumable_name(used, fname, sizeof(fname));
        if (!ledger_try_spend(cost)) {
            char a1[12];
            std::snprintf(a1, sizeof(a1), "%d", int(cost.amount[0]));
            say_kv(MSG_WARN, "lamp_needs_fuel", "Kindling {lamp} takes {n} {fuel}, and you have none.",
                   { "{lamp}", lamp, "{n}", a1, "{fuel}", fname });
            return;
        }
        const bool again = l->kindled != 0;               // a re-light (free): the flame catching without the strike
        l->lit = 1;
        l->kindled = 1;
        if (again && catalog().audio.event(fact_hash("lamp.relight"))) sfx_event("lamp.relight", target);
        else sfx(SFX_KINDLE_LAMP, target);
        // (nothing said: the lamp is seen to light, and what it took stands beside its counter)
        return;
    }
    grab_item(p, pe, target, false);
}

void grab_item(PlayerState* p, int pe, int target, bool ignore_reach) {
    ItemState* it = item_of(target);
    if (!it || p->held >= 0) return;
    if (const ItemDef* fd = def_of(it); fd && fd->fixed) return;   // (writing's `fixed`: never taken, F looks at it close)
    // CO-OP (writing/bible/forbidden.md): another fair copy can take a book out of the hands it has
    // hold of, mid-episode, and that ends the episode (a natural two-person carry). Never otherwise.
    if (it->mode == IM_HELD) {
        PlayerState* hp = state_of<PlayerState>(T.player, it->holder);
        if (it->holder == pe || !hp || !hp->fit || !possessed_by(hp, target)) return;
        if (!ignore_reach && !item_in_reach(p, pe, target, it)) return;
        possession_end(hp, true);
        item_release_from(target, it->holder);
        it->mode = IM_LOOSE;
    }
    if (it->mode == IM_HELD || it->mode == IM_BAGGED) return;
    if (!ignore_reach && !item_in_reach(p, pe, target, it)) return;
    const ItemDef* d = def_of(it);
    // Forbidden: impossibly heavy — it can only be dragged an inch toward you
    if (d && forbidden_grab(d->forbidden, forbidden_unlocked(d, nullptr, p, it)) == GRAB_REFUSED_HEAVY) {
        sfx_event("closed.lead.strain", target);            // the Lead Stack's weight: an inch, and the strain
        sfx_event("closed.lead.drag", target, 120);         // and the ledger's scrape along the boards
        Vec3fp toward = player_eye(p, pe) - world_pos(target);
        toward.y = fp::from_int(0);
        toward = bliss::fp_normalize(toward);
        bliss::Transform& t = game::W_entities().local(target);
        t.pos = physics().move_character(target, t.pos, toward * milli_fp(FORBIDDEN_DRAG_MILLI * UNITS_PER_METRE), milli_fp(it->radius));
        message(MSG_CURSE, "It barely moves.");          // (what is seen; the ward's own line is not spelt out: design ruling, 2026-12-20)
        return;
    }
    // out of its slot: a rigid body again
    if (it->mode == IM_SLOTTED && it->slot >= 0) {
        if (SlotState* s = state_of<SlotState>(T.slot, it->slot)) s->occupant = -1;
        it->slot = -1;
        physics().unplace(target);
    }
    // where it was picked up (recursive books return here)
    const bliss::Transform& w = game::W_entities().world(target);
    it->home_x = fp_milli(w.pos.x); it->home_y = fp_milli(w.pos.y); it->home_z = fp_milli(w.pos.z);
    it->home_qx = fp_milli(w.rot.x); it->home_qy = fp_milli(w.rot.y); it->home_qz = fp_milli(w.rot.z); it->home_qw = fp_milli(w.rot.w);
    it->mode = IM_HELD;
    it->holder = pe;
    it->flags |= IF_FOUND;                                 // a secret (Novel's nose) is found once it is in a hand
    p->held = target;
    p->held_ticks = 0;
    item_to_room_of(target, pe);                            // it is in the room its holder is in
    sfx(SFX_PICKUP);
    p->hold_yaw = 0;
    HoldParams hp = hold_params_for_weight(d ? d->weight_milli : 1000);
    if (d && d->curse >= 0 && catalog().curses[d->curse].kind == CK_HEAVY && hp.stiffness_milli > catalog().curses[d->curse].magnitude)
        hp.stiffness_milli = catalog().curses[d->curse].magnitude;
    if (p->levitate > 0) hp.stiffness_milli = 1000;          // Levitate: nothing drags
    // IN THE HAND AT ONCE: pulled there by the hold's spring, a box under a heap threw what lay on it over a metre
    {
        const Vec3fp eye = player_eye(p, pe), fwd = forward_of(u32(p->yaw), u32(p->pitch));
        fp dist = milli_fp(p->hold_dist + p->hold_extra);
        const fp limit = physics().cast_static(eye, fwd, dist + milli_fp(it->radius)) - milli_fp(it->radius);
        if (limit < dist) dist = bliss::fp_max(limit, milli_fp(UM(150)));
        const Vec3fp was = game::W_entities().world(target).pos;
        physics().hold_jump(target, eye + fwd * dist, yaw_quat(u32(p->yaw)), hp);
        // (what lay on it, and round it, is at rest on nothing now: woken, it comes down where it is)
        auto& comps = game::W_comps();
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const auto* o = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (o->mode != IM_LOOSE) continue;
            const int oe = comps.instance_entity(u32(T.item), i);
            const Vec3fp d = world_pos(oe) - was;
            if (oe != target && bliss::fp_abs(d.x) < milli_fp(UM(600)) && bliss::fp_abs(d.z) < milli_fp(UM(600)) && bliss::fp_abs(d.y) < milli_fp(UM(600)) && in_world(oe))
                physics().rouse(oe);
        }
    }
    item_apply_curse_trigger(target, pe, TR_CARRY);
    if (d && d->forbidden == FB_HOT && !forbidden_unlocked(d, nullptr, p, item_of(target))) { message(MSG_CURSE, "Hot to the touch."); sfx_event("closed.ash.too_hot", target); }
    if (d && d->forbidden == FB_HOT && !(it->flags & IF_DISPELLED)) sfx_event("closed.ash.held", target);   // the heat, carried with it until shelved
    if (d && d->curse >= 0 && catalog().curses[d->curse].kind == CK_HEAVY) sfx_event("curse.heavy", target);   // carried: the strain
}

// A WHISPERS curse at work near this book: another item IN A HAND (design ruling: curses act only while held), whose
// whisper is active and within its radius.
bool hushed(int book) {
    const Catalog& cat = catalog();
    auto& comps = game::W_comps();
    const Vec3fp at = world_pos(book);
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int oe = comps.instance_entity(u32(T.item), i);
        const auto* ot = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (oe == book || !ot->curse_active || ot->still > 0) continue;
        const bool bagged = ot->mode == IM_BAGGED && ot->holder >= 0 && in_world(ot->holder);   // a bag counts as held
        if (ot->mode != IM_HELD && !bagged) continue;
        const ItemDef* od = def_of(ot);
        if (!od || od->curse < 0 || cat.curses[od->curse].kind != CK_WHISPER || (!bagged && !in_world(oe))) continue;
        if (bliss::fp_length((bagged ? world_pos(ot->holder) : world_pos(oe)) - at) <= milli_fp(UM(cat.curses[od->curse].radius))) return true;
    }
    return false;
}

// SCATTERS, opened: the loose things near it are flung away (an instant; the physics does the rest)
void scatter_from(int item, const CurseDef& c) {
    auto& comps = game::W_comps();
    const Vec3fp me = world_pos(item);
    const fp radius = milli_fp(UM(c.radius));
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int oe = comps.instance_entity(u32(T.item), i);
        const auto* ot = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (oe == item || (ot->mode != IM_LOOSE && ot->mode != IM_FALLING) || !in_world(oe)) continue;
        Vec3fp dlt = world_pos(oe) - me;
        dlt.y = fp::from_int(0);
        const fp len = bliss::fp_length(dlt);
        if (len >= radius) continue;
        const Vec3fp dir = len.raw ? bliss::fp_normalize(dlt) : Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) };
        physics().impulse(oe, dir * milli_fp(UM(c.magnitude)) + Vec3fp{ fp::from_int(0), milli_fp(UM(c.magnitude / 2)), fp::from_int(0) });
    }
}

// AUTO-SORT, shelved: the books beside it in its run (count/2 each side) that belong to the run are
// set in shelf order among the slots they hold (Emma Blane's dictionary tidies its neighbours).
void auto_sort_around(int item, int count) {
    ItemState* it = item_of(item);
    const SlotState* s0 = it ? state_of<SlotState>(T.slot, it->slot) : nullptr;
    if (!s0 || s0->run_name < 0 || count <= 0) return;
    auto& comps = game::W_comps();
    // EVERY SLOT OF ITS RUN (round 41's re-gate: the first 64 of the run's slots in instance order were kept, and the
    // Scriptorium's run is longer; the dictionary's own slot was not among them and the sort never ran -- two of its
    // neighbours stayed swapped, one place left empty at the room's restore)
    std::vector<std::pair<int, int>> run;                   // (order, slot)
    for (u32 i = 0, m = comps.instance_count(u32(T.slot)); i < m; ++i) {
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->run_name == s0->run_name) run.push_back({ int(s->order), comps.instance_entity(u32(T.slot), i) });
    }
    std::stable_sort(run.begin(), run.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const int n = int(run.size());
    int k = 0;
    while (k < n && run[size_t(k)].second != it->slot) ++k;
    if (k >= n) return;
    const int lo = k - count / 2 < 0 ? 0 : k - count / 2;
    const int hi = k + (count - count / 2) >= n ? n - 1 : k + (count - count / 2);
    int held_slots[64], books[64], nb = 0;                  // (count + 1 at most: the window)
    for (int j = lo; j <= hi && nb < 64; ++j) {
        const SlotState* s = state_of<SlotState>(T.slot, run[size_t(j)].second);
        const ItemState* o = s ? item_of(s->occupant) : nullptr;
        const ItemDef* od = def_of(o);
        const SlotRule* r = s ? slot_rule(s->rule_idx) : nullptr;
        if (!od || !od->has_call || !r || !slot_rule_accepts(*r, catalog(), *od)) continue;   // a wrong book stays put
        held_slots[nb] = run[size_t(j)].second;
        books[nb++] = s->occupant;
    }
    auto key = [&](int e) {
        ShelfKey sk{};
        if (const ItemDef* d = def_of(item_of(e))) { sk.call = d->call; sk.has_div = d->has_div; sk.div_year = d->div_year; sk.set_index = d->set_index; }
        return sk;
    };
    for (int a = 1; a < nb; ++a)                              // insertion sort: stable, deterministic
        for (int b = a; b > 0; --b) {
            const int c = shelf_order_cmp(key(books[b - 1]), key(books[b]));
            if (c < 0 || (c == 0 && books[b - 1] < books[b])) break;
            const int t = books[b - 1]; books[b - 1] = books[b]; books[b] = t;
        }
    int moved = 0;
    for (int j = 0; j < nb; ++j) {
        SlotState* s = state_of<SlotState>(T.slot, held_slots[j]);
        ItemState* o = item_of(books[j]);
        if (!s || !o) continue;
        if (o->slot != held_slots[j]) ++moved;
        s->occupant = books[j];
        o->slot = held_slots[j];
        const bliss::Transform& w = game::W_entities().world(held_slots[j]);
        physics().place(books[j], w.pos, w.rot);
    }
}

// (audio 47d1f9a3: a scroll's own open and close; the "reading" duck comes and goes with either pair by itself)
static char form_of(int item) {
    const ItemState* it = item_of(item);
    const ItemDef* d = it ? def_of(it) : nullptr;
    return d && d->has_call ? d->call.form : char(FORM_OCTAVO);
}
static bool is_scroll(int item) { return form_of(item) == FORM_SCROLL; }
void read(PlayerState* p, int pe, int a, bool along) {
    // ALONG (OP_READ b = 1, the reader's page keys past the last page): the book next to the one read, on the same row; it opens
    // in place of it (the shelf book stays where it stands). Never a close: a second press that arrives late finds it open already
    if (along) {
        const ItemState* now = item_of(p->reading);
        const ItemState* to = item_of(a);
        if (a == p->reading || !now || !to || p->reading == p->held || now->slot < 0 || to->slot < 0 ||
            !same_shelf_row(now->slot, to->slot))
            return;
    }
    if (p->reading >= 0 && (a < 0 || a == p->reading)) {                                                   // close
        if (is_scroll(p->reading)) sfx_event("read.scroll.close");
        else sfx_book(false, form_of(p->reading));
        p->reading = -1;
        return;
    }
    const int item = a >= 0 ? a : p->held;
    ItemState* it = item_of(item);
    if (!it) return;
    if (item != p->held && !item_in_reach(p, pe, item, it)) return;
    p->reading = item;
    if (is_scroll(item)) sfx_event("read.scroll.open");
    else sfx_book(true, form_of(item));
    const ItemDef* d = def_of(it);
    if (!d) return;
    if (hushed(item)) {                                      // a whispering grammar nearby: nothing holds still
        message(MSG_CURSE, "The words blur and slide about.");
        return;
    }
    // KNOWLEDGE (GDD §4.12): reading records what the text teaches. Known at every difficulty
    // (Normal's hints ask it); written into the Commonplace Book on Easy and Normal only — on Hard
    // the book is the player's own, filled by pinning.
    uint32_t facts[ItemDef::TEACH_CAP + 1];
    const int nf = item_facts(it->cat, facts, ItemDef::TEACH_CAP + 1);
    KnowledgeView kv = knowledge_view(pe);                  // this body's own knowledge (co-op: nothing shared)
    if (kv.known && nf) {
        const int fresh = knowledge_read(kv, facts, nf, difficulty_now());
        if (fresh && difficulty_now() != DIFF_HARD) message(MSG_INFO, "Noted in your journal.");
    }
    notes_refresh(item, pe);                                 // the margins that show to this reader; musings, clues
    if (d->mystery[0]) {                                     // a book's own clue (writing's clues: C-26 opens Flett's shelves,
        char cf[48];                                         // C-29 brings your register): found when it is read
        std::snprintf(cf, sizeof(cf), "clue:%s", d->mystery);
        library_set_flag(cf);
    }
    // CURSES ACT ONLY WHILE HELD (design ruling, 2026-11-27): an open-curse fires the first time the book is opened in hand;
    // read where it lies (in reach), it does nothing
    if (!(it->flags & IF_OPENED_HELD) && it->mode == IM_HELD && it->holder == pe) {
        it->flags |= IF_OPENED_HELD;
        item_apply_curse_trigger(item, pe, TR_OPEN);
    }
    if (it->flags & IF_READ) return;
    it->flags |= IF_READ | IF_IDENTIFIED;
    if (d->is_book) claim(d->read_yield, 1000, d->name);
    item_apply_curse_trigger(item, pe, TR_READ_COMPLETE);      // pages are not turned yet: opening is reading through
}

// HARD's journal: the player pins a passage (one of the open book's facts) into the
// Commonplace Book. Allowed at any difficulty; it is the only way anything gets in on Hard.
void pin(PlayerState* p, int pe, int a, int which) {
    const int item = a >= 0 ? a : p->reading;
    if (item < 0 || item != p->reading) return;              // only what is open in front of you
    const ItemState* it = item_of(item);
    if (!it) return;
    uint32_t facts[ItemDef::TEACH_CAP + 1];
    const int nf = item_facts(it->cat, facts, ItemDef::TEACH_CAP + 1);
    KnowledgeView kv = knowledge_view(pe);
    if (!kv.journal || !nf) return;
    int k = which;
    if (k < 0) { k = 0; while (k < nf && knowledge_in_journal(kv, facts[k])) ++k; }
    if (k >= nf) { message(MSG_INFO, "All of it is already in your journal."); return; }
    if (knowledge_pin(kv, facts[k])) {
        sfx_event("book.pin", pe);
        const int fi = catalog().find_fact_hash(facts[k]);
        message(MSG_INFO, "Pinned: %s", fi >= 0 && catalog().facts[fi].hint[0] ? catalog().facts[fi].hint : "a passage");
    }
}

} // namespace

bool hands_take(PlayerState* p, int pe, int item, bool ignore_reach) {
    grab_item(p, pe, item, ignore_reach);
    return p->held == item;
}

// the top of the stack up into empty hands (the one tucked last), as the bag gives one back
void stack_pop_into_hands(PlayerState* p, int pe) {
    if (!p || p->held >= 0) return;
    int k = MM_STACK_CAP - 1;
    while (k >= 0 && p->stack_items[k] < 0) --k;
    if (k < 0) return;
    const int item = p->stack_items[k];
    p->stack_items[k] = -1;
    ItemState* it = item_of(item);
    if (!it) return;
    item_to_room_of(item, pe);                             // (into this room before it is shown: docs/game-core.md residency)
    game::W_entities().set_active(item, true);
    it->mode = IM_FALLING;                                 // hands_take wants it in the world
    game::W_entities().local(item).pos = world_pos(pe) + Vec3fp{ fp::from_int(0), milli_fp(p->eye_cur), fp::from_int(0) };
    hands_take(p, pe, item, true);
}

bool hands_shelve(int pe, int item, int slot) {
    PlayerState* p = state_of<PlayerState>(T.player, pe);
    ItemState* it = item_of(item);
    if (!p || !it || !state_of<SlotState>(T.slot, slot)) return false;
    if (it->mode == IM_SLOTTED && it->slot >= 0)
        if (SlotState* s = state_of<SlotState>(T.slot, it->slot)) { s->occupant = -1; it->slot = -1; }
    place_in_slot(p, pe, item, slot);
    return it->slot == slot;
}

Vec3fp player_eye(const PlayerState* p, int pe) {
    Vec3fp e = world_pos(pe);
    e.y = e.y + milli_fp(p->eye_cur);
    return e;
}

void item_release_from(int item, int pe, bool into_bag) {
    ItemState* it = item_of(item);
    if (!it) return;
    if (PlayerState* p = state_of<PlayerState>(T.player, pe)) {
        if (p->held == item) { p->held = -1; p->held_ticks = 0; }
        // CURSES ACT ONLY WHILE HELD (design ruling, 2026-11-27): let go, and every curse this book put on this body ends with it
        // (a carry curse, and an open-curse's timed effect: the dark room of a darkening book). The BAG COUNTS AS HELD
        // (design ruling, 2026-11-27): into the bag, its curses go on; taken out and set down, they end as from the hand
        CurseView cv{ p->curse_def, p->curse_src, p->curse_ticks };
        if (into_bag) {
            if (it->mode == IM_HELD) { it->holder = -1; physics().hold_end(item); }
            return;
        }
        const ItemDef* d = def_of(it);
        if (d && d->curse >= 0) curse_remove_source(cv, item, d->curse);
        // and a carried boon that works on the body (the lamplighter's reach) is set down with it
        if (d && d->boon >= 0 && catalog().curses[d->boon].trigger == TR_CARRY && catalog().curses[d->boon].kind == CK_EXTEND_REACH)
            curse_remove_source(cv, item, d->boon);
    }
    if (it->mode == IM_HELD) {
        it->holder = -1;
        physics().hold_end(item);
        // LET GO, IT IS THE ROOM'S IT LIES IN (late-join's residency soak, 2026-12-03: 7 books through floors, each within
        // seconds of a drop): a held book is reparented when its holder goes through a door, not when the keeper is moved
        // any other way (a GOTO, a teleport, a possession); let go, it belongs to the room where it is, so its floor is
        // that room's and it sleeps with it
        item_to_room_at(item, world_pos(item));
    }
}

void item_quiet(int item, int ticks) {
    ItemState* it = item_of(item);
    if (!it) return;
    if (it->still < ticks) it->still = ticks;
    it->curse_active = 0;
    every_body_drop_source(item);
}

void item_apply_curse_trigger(int item, int pe, int trigger) {
    ItemState* it = item_of(item);
    const ItemDef* d = def_of(it);
    PlayerState* p = state_of<PlayerState>(T.player, pe);
    if (!d || !p) return;
    for (int which = 0; which < 2; ++which) {
        const int ci = which ? d->boon : d->curse;
        if (ci < 0) continue;
        const CurseDef& c = catalog().curses[ci];
        if (c.trigger != trigger) continue;
        if (!which && (it->still > 0 || (it->flags & IF_DISPELLED))) continue;   // warded, settled, dispelled: its curse sleeps
        if (!which && (trigger == TR_OPEN || trigger == TR_READ_COMPLETE) && !(it->mode == IM_HELD && it->holder == pe))
            continue;                                      // a curse acts only in the hand that holds it
        if (!which && body_carries(p, c.counter)) continue; // its counter item is in this body's bag
        if (which && (it->flags & IF_BOON_USED) && c.kind == CK_LIGHT_ROOM) continue;
        CurseView cv{ p->curse_def, p->curse_src, p->curse_ticks };
        // ITS OWN SOUND AS IT TAKES HOLD (audio-coverage: every kind was silent): once, here (the per-tick pulls would
        // repeat it every tick; the cues have no cooldown)
        {
            static const struct { int kind; const char* ev; } KIND_SFX[] = { { CK_DARKEN, "curse.darken" }, { CK_SCATTER, "curse.scatter" },
                { CK_ATTRACT, "curse.attract" }, { CK_REPEL, "curse.repel" }, { CK_WHISPER, "curse.whisper" } };
            for (const auto& ks : KIND_SFX) if (ks.kind == c.kind) sfx_event(ks.ev, item);
        }
        switch (c.kind) {
        case CK_HEAVY:
        case CK_DARKEN:
        case CK_LIGHTEN:
        case CK_POSSESS:
        case CK_EXTEND_REACH:
            curse_add(cv, ci, item, T10(c.duration_ticks));
            break;
        case CK_SCATTER:
            scatter_from(item, c);
            break;
        case CK_ATTRACT:
        case CK_WHISPER:
            it->curse_active = 1000;
            break;
        case CK_AUTO_SORT:
            auto_sort_around(item, c.count);
            break;
        case CK_REVEAL_SLOT:                              // the hatch, the drawer it has been describing
            if (c.target[0] && !(it->flags & IF_BOON_USED)) {
                const Effect fx{ FX_ACTIVATE, catalog().names.find(c.target), 0 };
                if (fx.target >= 0) apply_effect_list(&fx, 1);
            }
            it->flags |= IF_BOON_USED;
            break;
        case CK_LIGHT_ROOM: {
            const SlotState* s = state_of<SlotState>(T.slot, it->slot);
            light_room_lamps(s && s->room_idx >= 0 ? s->room_idx : room_idx_at(world_pos(item)));
            it->flags |= IF_BOON_USED;
            break;
        }
        case CK_FLEE:
        case CK_REPEL:
            it->curse_active = 1000;
            break;
        case CK_GRANTS:                                   // an ability and/or spell parts, to the reader
            if (c.ability[0]) body_learn(p, fact_hash(c.ability), "");
            for (const auto& part : c.parts) if (part[0]) body_learn(p, fact_hash(part), "");
            it->flags |= IF_BOON_USED;
            break;
        default: break;
        }
        if (c.text[0]) message(c.boon ? MSG_BOON : MSG_CURSE, "%s", c.text);
        fx_burst(item, c.boon ? 12 : 24);                 // a curse (or boon) taking hold
        sfx(c.boon ? SFX_BOON : SFX_CURSE, item);
    }
}

// a thing put into a body's hands by the sim, wherever it lies (the letter at New Game)
void hands_take(int pe, int item) {
    PlayerState* p = state_of<PlayerState>(T.player, pe);
    if (p && p->held < 0) grab_item(p, pe, item, true);
}

void hands_cmd(int op, int pe, int a, int b, int c, int d) {
    PlayerState* p = state_of<PlayerState>(T.player, pe);
    if (!p || !in_world(pe)) return;
    if (p->fit && !p->gentle && !(op == OP_PLACE && a < 0 && b == 1)) {   // possessed: the hands are not yours,
        if (op == OP_PLACE && a < 0) say(MSG_CURSE, "hands_hold_to_drop", "Hold Drop to let go.");   // but holding Drop a second always lets go
        else if (op == OP_GRAB || op == OP_PLACE) say(MSG_CURSE, "hands_not_your_own", "Your hands are not your own.");
        return;
    }
    switch (op) {
    case OP_GRAB: grab(p, pe, a); break;
    case OP_PLACE: {
        const int item = p->held;
        if (item < 0) return;
        if (a < 0) {
            drop_here(p, pe, item, u32(c), u32(d)); sfx_event("item.land", item, 250);
            {   // set down loose and still hot: it scorches where it lands (an Ash book; the Ash Stack's shelves take it)
                const ItemState* di = item_of(item);
                const ItemDef* dd = def_of(di);
                if (dd && dd->forbidden == FB_HOT && !(di->flags & IF_DISPELLED)) sfx_event("closed.ash.scorch", item, 250);
                else if (dd && dd->forbidden == FB_HEAVY) sfx_event("closed.lead.set_down", item, 200);
            }
            stack_pop_into_hands(p, pe); return;
        }
        SlotState* s = state_of<SlotState>(T.slot, a);
        if (!s || !in_world(a)) return;
        if (!in_reach(p, pe, a, s->radius)) return;
        if (s->occupant >= 0 && s->occupant != item) { say(MSG_WARN, "hands_place_taken", "That place is taken."); return; }
        // TOO BIG FOR IT (FP-11): never offered by the aim; a command for it anyway (a peer's, an old build's) is refused
        if (!slot_fits(a, item)) { say(MSG_WARN, "hands_place_too_big", "It will not fit there."); return; }
        place_in_slot(p, pe, item, a);
        stack_pop_into_hands(p, pe);                      // the next of the stack up into the hands
        break;
    }
    case OP_ROTATE:
        if (p->held >= 0) p->hold_yaw += i32(u32(a) * (0x100000000ull / 24));
        break;
    case OP_READ: read(p, pe, a, b == 1); break;
    case OP_PIN: pin(p, pe, a, b); break;
    case OP_HOLD_DIST: {
        i32 v = p->hold_extra + a;
        const i32 lo = UM(150) - p->hold_dist, hi = UM(1400);
        p->hold_extra = v < lo ? lo : (v > hi ? hi : v);
        break;
    }
    default: break;
    }
}

// A BOOK'S SIZE ON A SHELF (FP-11): its height, its depth front to back standing spine out (a scroll lies front to back)
// and its thickness across, in millimetres, by its mesh -- SM_Vol_<Form>_<mm> (the thickness its suffix), the SM_Book_*
// blanks by their form. The same table as tools/author_slice.py FORM_SIZE. false: not a book the shelves measure (a sheet,
// a key, a thing with no form): it fits anywhere it is taken
bool book_fit_size(int item, i32* h, i32* d, i32* w) {
    auto& comps = game::W_comps();
    static int f_mesh = -2;
    if (f_mesh == -2 && T.mesh >= 0) {
        f_mesh = -1;
        const bliss::ComponentTypeDef& td = comps.type(u32(T.mesh));
        for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, "mesh")) f_mesh = int(i);
    }
    if (T.mesh < 0 || f_mesh < 0 || item < 0 || !comps.has(u32(T.mesh), item)) return false;
    const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), item, u32(f_mesh))));
    if (!m || !*m || !std::strncmp(m, "SM_Doc_", 7)) return false;
    // REACTION MASS'S VOLUMES (art's SM_Vol_X_<Style>_<mm>: Plated, Strapped, Cased, FieldManual): one form, 300 mm tall and 220 deep,
    // each as thick as its name's last number says, whatever it is
    if (!std::strncmp(m, "SM_Vol_X_", 9)) {                 // (SM_Vol_X_<Style>_<cm>_<mm>: its height in cm, its thickness in mm)
        *h = 300; *d = 220; *w = 40;
        if (const char* u = std::strrchr(m, '_')) {
            const int mm = std::atoi(u + 1);
            if (mm > 0 && mm < 400) *w = mm;
            const char* v = u;
            while (v > m && v[-1] != '_') --v;
            if (v > m + 9 && v[0] >= '0' && v[0] <= '9') { const int cm = std::atoi(v); if (cm >= 15 && cm <= 60) *h = cm * 10; }
        }
        return true;
    }
    static const struct { const char* form; i32 h, d, w; } FORMS[] = {
        { "Duodecimo", 170, 110, 28 }, { "Octavo", 230, 150, 40 }, { "Quarto", 300, 235, 50 }, { "Folio", 420, 290, 65 },
        { "Tablet", 200, 140, 30 }, { "Scroll", 67, 365, 67 }, { "CaseBox", 320, 240, 100 }, { "CaseRound", 348, 148, 148 } };
    for (const auto& f : FORMS) {
        if (!std::strstr(m, f.form)) continue;
        *h = f.h; *d = f.d; *w = f.w;
        if (!std::strncmp(m, "SM_Vol_", 7))
            if (const char* u = std::strrchr(m, '_')) { const int mm = std::atoi(u + 1); if (mm > 0 && mm < 200) *w = mm; }
        return true;
    }
    return false;
}

int drop_hopper() { return find_object("Hopper"); }
bool drop_lid_shut(int e) {
    const LibraryState* lib = library();
    return lib && lib->drop_lid <= 0 && drop_hopper_part(e);
}
bool drop_hopper_part(int e) {
    if (e < 0) return false;
    const int hopper = drop_hopper(), lid = find_object("Hopper Lid");
    if (hopper < 0 || lid < 0) return false;
    auto& ents = game::W_entities();
    for (int k = e; k > 0 && ents.is_object(k); k = ents.parent(k)) if (k == hopper || k == lid) return true;
    return false;
}
static bool glass_case_open(const LibraryState* lib) {
    static const u32 open = name_hash("case-open");             // (dream-gallery.sleeping-lock)
    for (int f = 0; f < MM_FLAG_CAP; ++f) if (u32(lib->flags[f]) == open) return true;
    return false;
}
// the Glass Case, for a part of it or of its lid (an object of its own, so that it swings); else the thing itself
int whole_of(int e) {
    const int lid = find_object("Glass Case Lid");
    auto& ents = game::W_entities();
    for (int k = e, up = 0; lid >= 0 && k > 0 && ents.is_object(k) && up < 3; k = ents.parent(k), ++up)
        if (k == lid) return find_object("The Glass Case");
    return e;
}
// THE READING CHAIR'S DRAWER (the Chronicle Stacks): slid out to its mark, the empty object beside it, once it has been opened
// (its use sets the flag "chair-drawer", saved; a save with it opened finds it out)
void chair_drawer_tick(LibraryState* lib) {
    static const u32 flag = name_hash("chair-drawer");
    bool opened = false;
    for (int f = 0; f < MM_FLAG_CAP && !opened; ++f) opened = u32(lib->flags[f]) == flag;
    if (!opened) return;
    const int drawer = find_object("chronicle-stacks.chair-drawer"), out = find_object("Chair Drawer (out)");
    if (drawer < 0 || out < 0) return;
    auto& ents = game::W_entities();
    const Vec3fp d = ents.local(out).pos - ents.local(drawer).pos;
    const i32 hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 10;
    const i64 dx = fp_milli(d.x), dy = fp_milli(d.y), dz = fp_milli(d.z), step = UM(240) / hz;      // (24 cm a second)
    if (!dx && !dy && !dz) return;
    if (dx * dx + dy * dy + dz * dz <= step * step) { ents.local(drawer).pos = ents.local(out).pos; return; }
    const i64 most = std::max(std::max(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy), dz < 0 ? -dz : dz);
    ents.local(drawer).pos = ents.local(drawer).pos + Vec3fp{ milli_fp(i32(dx * step / most)), milli_fp(i32(dy * step / most)), milli_fp(i32(dz * step / most)) };
}
int open_container(int e) {
    const LibraryState* lib = library();
    if (!lib || e < 0) return -1;
    if (lib->drop_lid > 0 && drop_hopper_part(e)) return drop_hopper();
    const int glass = find_object("The Glass Case"), lid = find_object("Glass Case Lid");
    auto& ents = game::W_entities();
    for (int k = e; glass >= 0 && k > 0 && ents.is_object(k); k = ents.parent(k))
        if (k == glass || k == lid) return glass_case_open(lib) ? glass : -1;
    return -1;
}
// THE GLASS CASE'S LID (the Dream Gallery; a thing of its own, its origin on its hinge): thrown back 100 degrees about the
// hinge, its collider with it, once the night is slept (the flag "case-open", saved). Nobody is there to see it swing, so
// it is simply found open, and after a load too
void glass_lid_tick(LibraryState* lib) {
    const int lid = find_object("Glass Case Lid"), glass = find_object("The Glass Case");
    if (lid < 0 || glass < 0 || !glass_case_open(lib)) return;
    const u32 half = u32(i64(50) * 4294967296LL / 360LL);       // half of 100 degrees
    const bliss::Quatfp want = bliss::q_mul(game::W_entities().local(glass).rot, bliss::Quatfp{ bliss::fp_sin(half), fp::from_int(0), fp::from_int(0), bliss::fp_cos(half) });
    bliss::Quatfp& at = game::W_entities().local(lid).rot;
    if (at.x.raw != want.x.raw || at.y.raw != want.y.raw || at.z.raw != want.z.raw || at.w.raw != want.w.raw) at = want;
}
void drop_lid_tick(LibraryState* lib) {
    if (lib->drop_lid <= 0) return;
    const int hopper = drop_hopper(), lid = find_object("Hopper Lid");
    if (hopper < 0 || lid < 0) return;
    const int hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 10;
    if (lib->drop_lid < 1000) { lib->drop_lid += 1000 / (hz * 7 / 10 > 0 ? hz * 7 / 10 : 1) + 1; if (lib->drop_lid > 1000) lib->drop_lid = 1000; }   // (0.7 s)
    const i64 half = i64(110000) * lib->drop_lid / 1000 * 4294967296LL / 720000LL;      // half the turn about its hinge (its X)
    const bliss::Quatfp swing{ bliss::fp_sin(u32(half)), fp::from_int(0), fp::from_int(0), bliss::fp_cos(u32(half)) };
    auto& ents = game::W_entities();
    const bliss::Quatfp want = bliss::q_mul(ents.local(hopper).rot, swing);
    bliss::Quatfp& at = ents.local(lid).rot;
    if (at.x.raw != want.x.raw || at.y.raw != want.y.raw || at.z.raw != want.z.raw || at.w.raw != want.w.raw) at = want;
}

bool slot_fits(int slot, int item) {
    const SlotState* s = state_of<SlotState>(T.slot, slot);
    if (!s) return false;
    if (!s->clear_h && !s->clear_d && !s->clear_w) return true;           // a named place, or a scene from before
    i32 h = 0, d = 0, w = 0;
    if (!book_fit_size(item, &h, &d, &w)) return true;
    return (!s->clear_h || UM(h) <= s->clear_h) && (!s->clear_d || UM(d) <= s->clear_d) && (!s->clear_w || UM(w) <= s->clear_w);
}

bool slot_in_row(int slot) {
    const SlotState* s = state_of<SlotState>(T.slot, slot);
    if (!s || s->row_puzzle >= 500) return false;
    const char* run = game::W_table().get_str(u32(s->run));
    if (run && *run) return true;
    const SlotRule* r = slot_rule(s->rule_idx);
    return r && r->kind == RULE_SHELF;                    // (a shelf with no run: a scene from before the runs)
}
// THE ROW MARK SHELF TAKES at a slot: the slot itself in a row, else a row's slot on the same shelf (a book's place in no run of its
// own -- the Counting House's lead -- is marked with its shelf), else -1 (no shelf: a puzzle fixture of things that are not books)
int mark_row_slot(int slot) {
    if (slot < 0 || !state_of<SlotState>(T.slot, slot)) return -1;
    if (slot_in_row(slot)) return slot;
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.slot), i);
        if (e != slot && same_shelf_row(e, slot) && slot_in_row(e)) return e;
    }
    return -1;
}
bool same_shelf_row(int a, int b) {
    if (!state_of<SlotState>(T.slot, a) || !state_of<SlotState>(T.slot, b)) return false;
    auto& ents = game::W_entities();
    if (a == b) return true;
    if (ents.parent(a) != ents.parent(b) || ents.parent(a) <= 0) return false;
    const i64 dy = fp_milli(ents.local(a).pos.y - ents.local(b).pos.y);
    return dy > -UM(30) && dy < UM(30);
}

// READING ALONG THE SHELF (the director, 2026-12-19: "the next page/previous page hotkeys ... will also navigate to the next and
// previous book on the shelf if there are no more pages to turn in that direction"): the book standing next to `item` along its
// shelf row, `dir` +1 to the right as one faces the case, -1 to the left, passing empty places and anything that is not a book;
// -1 at the row's end, or when `item` is not standing in a slot. The row is same_shelf_row's (one case, one board); its order
// left to right is the run's where two of its places share a run, else the case's -X (a case faces -Z: its right as one faces it)
int shelf_row_step(int item, int dir) {
    const ItemState* it = item_of(item);
    if (!it || it->slot < 0 || !dir) return -1;
    const SlotState* here = state_of<SlotState>(T.slot, it->slot);
    if (!here || here->occupant != item) return -1;
    auto& ents = game::W_entities();
    const int cs = ents.parent(it->slot);
    if (cs <= 0) return -1;
    int row[256], n = 0;
    for (int c = ents.first_child(cs); c >= 0 && ents.is_object(c) && n < 256; c = ents.next_sibling(c))
        if (state_of<SlotState>(T.slot, c) && same_shelf_row(it->slot, c)) row[n++] = c;
    const auto x_of = [&](int e) { return fp_milli(ents.local(e).pos.x); };
    // the run's order, where it says: does it climb with x or against it?
    int with = 0;
    for (int a = 0; a < n; ++a)
        for (int b = a + 1; b < n; ++b) {
            const SlotState* sa = state_of<SlotState>(T.slot, row[a]);
            const SlotState* sb = state_of<SlotState>(T.slot, row[b]);
            const char* ra = game::W_table().get_str(u32(sa->run));
            if (!ra || !*ra || sa->run_name != sb->run_name || sa->order == sb->order || x_of(row[a]) == x_of(row[b])) continue;
            with += ((sa->order < sb->order) == (x_of(row[a]) < x_of(row[b]))) ? 1 : -1;
        }
    const bool right_is_up = with > 0;                       // (no run says: the case's right is its -X)
    for (int a = 1; a < n; ++a)                              // left to right, as one faces the case
        for (int b = a; b > 0; --b) {
            const i64 xa = x_of(row[b - 1]), xb = x_of(row[b]);
            if (right_is_up ? xa <= xb : xa >= xb) break;
            const int t = row[b - 1]; row[b - 1] = row[b]; row[b] = t;
        }
    int at = -1;
    for (int k = 0; k < n; ++k) if (row[k] == it->slot) at = k;
    if (at < 0) return -1;
    for (int k = at + (dir > 0 ? 1 : -1); k >= 0 && k < n; k += dir > 0 ? 1 : -1) {
        const SlotState* s = state_of<SlotState>(T.slot, row[k]);
        const ItemState* o = s ? item_of(s->occupant) : nullptr;
        const ItemDef* od = o ? def_of(o) : nullptr;
        if (!od || !od->is_book || o->slot != row[k] || o->mode == IM_HELD) continue;
        return s->occupant;
    }
    return -1;
}

bool use_spent(const UseState* u) {
    if (!u || u->kind != UK_USE || u->act < 0) return false;
    const ActionDef& a = catalog().actions[u->act];
    return a.limit > 0 && u->count >= a.limit;
}
bool same_bookcase(int a, int b) {
    if (!state_of<SlotState>(T.slot, a) || !state_of<SlotState>(T.slot, b)) return false;
    auto& ents = game::W_entities();
    return same_shelf_row(a, b) || (ents.parent(a) == ents.parent(b) && ents.parent(a) > 0);
}
bool knows_mark_case(const PlayerState* p) {
    static const u32 id = fact_hash("mark.case");
    if (p) for (i32 u : p->upgrades) if (u32(u) == id) return true;
    return false;
}
// MARK SHELF, STEP BY STEP: a shelf; with the upgrade, again at the same shelf, its whole bookcase; again, nothing. With a case marked any
// shelf of it takes the mark off; a shelf elsewhere always starts there with that one shelf. The cast and the hover line both ask this
int mark_next(const PlayerState* p, int slot) {
    if (!p || p->mark_slot < 0 || !state_of<SlotState>(T.slot, p->mark_slot)) return MARK_SHELF;
    if (p->mark_what == MARK_CASE) return same_bookcase(p->mark_slot, slot) ? MARK_OFF : MARK_SHELF;
    if (!same_shelf_row(p->mark_slot, slot)) return MARK_SHELF;
    if (!knows_mark_case(p)) return MARK_OFF;
    auto& comps = game::W_comps();                             // (a case of one shelf has nothing more to mark)
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.slot), i);
        if (same_bookcase(slot, e) && !same_shelf_row(slot, e)) return MARK_CASE;
    }
    return MARK_OFF;
}
void marks_after_load() {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = T.player >= 0 ? comps.instance_count(u32(T.player)) : 0; i < n; ++i) {
        auto* p = static_cast<PlayerState*>(comps.instance_state(u32(T.player), i));
        if (p->mark_slot >= 0 && p->mark_what == MARK_OLD) p->mark_what = knows_mark_case(p) ? MARK_CASE : MARK_SHELF;
    }
}
int slot_on_aim(const Vec3fp& eye, const Vec3fp& fwd, fp range) {
    auto& comps = game::W_comps();
    if (T.slot < 0) return -1;
    int best = -1;
    fp best_off = milli_fp(UM(350)), best_t = range;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int se = comps.instance_entity(u32(T.slot), i);
        if (!in_world(se)) continue;
        const Vec3fp d = world_pos(se) - eye;
        const fp t = d.x * fwd.x + d.y * fwd.y + d.z * fwd.z;
        if (t.raw <= 0 || t > range) continue;
        const fp off = bliss::fp_length(d - fwd * t);
        if (off < best_off || (off == best_off && t < best_t)) { best = se; best_off = off; best_t = t; }
    }
    return best;
}

void hands_motion(PlayerState* p, int pe) {
    if (p->held < 0) return;
    ItemState* it = item_of(p->held);
    if (!it || it->mode != IM_HELD || it->holder != pe) { p->held = -1; return; }
    ++p->held_ticks;
    const Vec3fp eye = player_eye(p, pe);
    const Vec3fp fwd = forward_of(u32(p->yaw), u32(p->pitch));
    fp dist = milli_fp(p->hold_dist + p->hold_extra);
    // never through a wall: stop short of the first static surface
    const fp wall = physics().cast_static(eye, fwd, dist + milli_fp(it->radius));
    const fp limit = wall - milli_fp(it->radius);
    if (limit < dist) dist = bliss::fp_max(limit, milli_fp(UM(150)));
    physics().hold_drive(p->held, eye + fwd * dist, yaw_quat(u32(p->yaw) + u32(p->hold_yaw)));
    // Forbidden: too hot to hold
    const ItemDef* d = def_of(it);
    if (d && it->still <= 0 && forbidden_hot_drops(d->forbidden, forbidden_unlocked(d, nullptr, p, it), p->held_ticks, game::world_sim_hz())) {
        const int item = p->held;
        item_release_from(item, pe);
        message(MSG_CURSE, "It burns. You drop it.");
    }
    if (p->reading >= 0 && p->reading != p->held) {
        // a book read from the shelf closes when you walk away from it
        if (!in_reach(p, pe, p->reading, UM(400))) p->reading = -1;
    }
}

void hands_tick(PlayerState*, int) {}

// ---- item-level curses: flee and repel (simulation) ---------------------------------------------
void item_tick_curses(u64) {
    auto& comps = game::W_comps();
    if (T.item < 0) return;
    const Catalog& cat = catalog();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->glow > 0) --it->glow;
        if (it->still > 0) {                                // a spell holds it: count down, and stay quiet
            if (--it->still == 0) it->flags &= ~IF_PINNED;
            continue;
        }
        // THE BAG COUNTS AS HELD (design ruling, 2026-11-27): a book in a bag works its curse from whoever carries the bag
        const bool bagged = it->mode == IM_BAGGED && it->holder >= 0 && in_world(it->holder);
        if (!it->curse_active || (!bagged && !in_world(e))) continue;
        const ItemDef* d = def_of(it);
        if (!d || d->curse < 0) continue;
        const CurseDef& c = cat.curses[d->curse];
        const Vec3fp me = bagged ? world_pos(it->holder) : world_pos(e);
        const fp radius = milli_fp(UM(c.radius));          // data speaks metres
        // CURSES ACT ONLY WHILE HELD (design ruling, 2026-11-27): nothing here moves anything from the floor or the shelf
        if (it->mode != IM_HELD && !bagged) continue;
        if (c.kind == CK_FLEE) {
            // (never in a bag: the bag refuses a fleeing book while its curse is live, item_can_bag)
            // it will not be held: two seconds in a hand and it twists free (shelve it fast, or settle it)
            PlayerState* hp = state_of<PlayerState>(T.player, it->holder);
            if (hp && hp->held == e && hp->held_ticks > T10(20)) {
                item_release_from(e, it->holder);
                physics().impulse(e, Vec3fp{ fp::from_int(0), milli_fp(UM(c.magnitude > 0 ? c.magnitude : 800)), fp::from_int(0) });
                say(MSG_CURSE, "hands_book_twists", "It twists out of your hands.", "{book}", d->name);
                sfx_event("curse.flee", e);
            }
        } else if (c.kind == CK_ATTRACT) {
            // carried, it draws the loose books near it in, as a city its people at the gate. THE NEAREST DOZEN only (physics'
            // packed sweep, 2026-11-30: in a room of 1,200 loose books the pull kept whole heaps sliding, hundreds still
            // restless at 30 s): the twelve loose books nearest the carrier, the nearest first, ties by entity (the same on
            // every peer)
            constexpr int NEAR = 12;
            int near_e[NEAR];
            fp near_d[NEAR];
            Vec3fp near_v[NEAR];
            int nn = 0;
            for (u32 k = 0; k < n; ++k) {
                if (k == i) continue;
                const int oe = comps.instance_entity(u32(T.item), k);
                auto* ot = static_cast<ItemState*>(comps.instance_state(u32(T.item), k));
                const ItemDef* od = def_of(ot);
                if ((ot->mode != IM_LOOSE && ot->mode != IM_FALLING) || !od || !od->is_book || !in_world(oe)) continue;
                Vec3fp dlt = me - world_pos(oe);
                dlt.y = fp::from_int(0);
                const fp len = bliss::fp_length(dlt);
                if (len >= radius || len < milli_fp(UM(500))) continue;   // in, but not into the hand
                int at = nn < NEAR ? nn : NEAR;                           // insertion by (distance, entity)
                while (at > 0 && (len < near_d[at - 1] || (len == near_d[at - 1] && oe < near_e[at - 1]))) --at;
                if (at >= NEAR) continue;
                for (int q = (nn < NEAR ? nn : NEAR - 1); q > at; --q) { near_e[q] = near_e[q - 1]; near_d[q] = near_d[q - 1]; near_v[q] = near_v[q - 1]; }
                near_e[at] = oe; near_d[at] = len; near_v[at] = dlt;
                if (nn < NEAR) ++nn;
            }
            for (int q0 = 0; q0 < nn; ++q0) {
                const int oe = near_e[q0];
                const Vec3fp dlt = near_v[q0];
                {   // NOTHING SOLID BETWEEN (physics' curse stress: books drawn under low furniture whose proxy reaches the
                    // floor ended buried in it): three points along the way, just above the floor, fixed-point queries
                    const Vec3fp from = world_pos(oe);
                    bool blocked = false;
                    for (int q = 1; q <= 3 && !blocked; ++q) {
                        const Vec3fp at = Vec3fp{ from.x + dlt.x * fp::from_ratio(q, 4), from.y + milli_fp(UM(120)), from.z + dlt.z * fp::from_ratio(q, 4) };
                        blocked = physics().overlaps_static(at, milli_fp(UM(40)));
                    }
                    if (blocked) continue;
                }
                // a steady pull (magnitude x 40 per second², well past a floor's friction): this tick's share,
                // up to a terminal speed toward the carrier (MM_ATTRACT_MAX_MMS: a book slides to your feet,
                // it is not fired at them)
                const int hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 10;
                const Vec3fp dir = bliss::fp_normalize(dlt);
                const fp toward = bliss::fp_dot(physics().velocity(oe), dir);
                const fp room = milli_fp(UM(MM_ATTRACT_MAX_MMS)) - toward;
                if (room.raw <= 0) continue;
                const fp pull = milli_fp(UM(c.magnitude * 40 / hz));
                physics().impulse(oe, dir * (pull < room ? pull : room));
            }
        } else if (c.kind == CK_REPEL) {
            for (u32 k = 0; k < n; ++k) {
                if (k == i) continue;
                const int oe = comps.instance_entity(u32(T.item), k);
                auto* ot = static_cast<ItemState*>(comps.instance_state(u32(T.item), k));
                if (ot->mode != IM_LOOSE || !in_world(oe)) continue;
                Vec3fp dlt = world_pos(oe) - me;
                dlt.y = fp::from_int(0);
                const fp len = bliss::fp_length(dlt);
                if (len >= radius || len.raw == 0) continue;
                // away at its magnitude: topped up to it, never added again on top of what it has
                const Vec3fp dir = bliss::fp_normalize(dlt);
                const fp away = bliss::fp_dot(physics().velocity(oe), dir);
                const fp room = milli_fp(UM(c.magnitude)) - away;
                if (room.raw > 0) physics().impulse(oe, dir * room);
            }
        }
    }
}

} // namespace mm

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#if !defined(MM_PUBLIC_BUILD)   // (the test hooks: never on the public site, docs/hosting.md)
extern "C" EMSCRIPTEN_KEEPALIVE double mm_debug_home_pass_ms() { return mm::home_pass_last_ms(); }   // (e2e_hands: the hitch)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_home_pass_count() { return mm::home_pass_count(); }
#endif  // !MM_PUBLIC_BUILD
#endif
