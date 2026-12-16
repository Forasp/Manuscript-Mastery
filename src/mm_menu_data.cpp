// WHAT THE MENUS SHOW (mm_menu_data.h)
#include "mm_menu_data.h"

#include <cstdio>
#include <cstring>

#include "../bliss/game/world_api.h"
#include "mm_view.h"

namespace mm {

// ---- compose ----
static u32 pair_hash(u32 verb, u32 object) {
    const u32 h = verb * 16777619u ^ (object << 7 | object >> 25);
    return h ? h : 1u;                                         // (0 is an empty place)
}
static bool pair_in(const PlayerState* p, u32 h) {
    for (i32 x : p->failed_pairs) if (u32(x) == h) return true;
    return false;
}
static void pair_add(PlayerState* p, u32 h) {
    if (!h || pair_in(p, h)) return;
    for (i32& x : p->failed_pairs) if (!x) { x = i32(h); return; }
}
void pair_tried(PlayerState* p, u32 verb, u32 object) { if (p) pair_add(p, pair_hash(verb, object)); }
void failed_pairs_collate(PlayerState* into, const PlayerState* from) {
    if (into && from) for (i32 x : from->failed_pairs) pair_add(into, u32(x));
}
int pair_state(const PlayerState* p, int verb_part, int object_part) {
    const SpellBook& b = catalog().spellbook;
    if (!p || verb_part < 0 || object_part < 0 || verb_part >= b.part_count || object_part >= b.part_count) return PAIR_UNKNOWN;
    const SpellView sv = spell_view(const_cast<PlayerState*>(p));
    const u32 v = b.parts[verb_part].hash, o = b.parts[object_part].hash;
    if (!spells_knows_part(sv, v) || !spells_knows_part(sv, o)) return PAIR_UNKNOWN;
    for (int i = 0; i < b.spell_count; ++i)
        if (b.spells[i].verb == verb_part && b.spells[i].object == object_part && spells_knows(sv, b.spells[i].hash)) return PAIR_FOUND;
    return pair_in(p, pair_hash(v, o)) ? PAIR_FAILED : PAIR_UNTRIED;
}

// ---- materials ----
const char* material_name(int key) {
    if (key < 0 || key >= LEDGER_KEYS) return "";
    const char* id = catalog().ledger.name[key];
    char k[64];
    std::snprintf(k, sizeof(k), "consumables.%s.name", id);
    return catalog().message_text(k, id);
}
int material_keys(int* out, int cap) {
    int n = 0;
    for (int k = LK_CONSUMABLE0; k < LK_RENOWN && n < cap; ++k) if (catalog().ledger.name[k][0]) out[n++] = k;
    return n;
}

// ---- recipes ----
// the part of a condition that is KNOWLEDGE (a thing known, a book read): the rest counts as met. *any: it asks for some
static bool knowledge_met(int root, int body, bool* any) {
    const CondPool& c = catalog().conds;
    if (root < 0 || root >= c.node_count) return true;
    const CondNode& n = c.nodes[root];
    switch (n.op) {
    case C_KNOWS: case C_READ: *any = true; return world_cond_of(root, body);
    case C_ALL: {
        bool met = true;
        for (int k = 0; k < n.kid_count; ++k) met = knowledge_met(c.kids[n.first_kid + k], body, any) && met;
        return met;
    }
    case C_ANY: {
        bool met = false, asked = false;
        for (int k = 0; k < n.kid_count; ++k) {
            bool one = false;
            const bool m = knowledge_met(c.kids[n.first_kid + k], body, &one);
            asked = asked || one;
            met = met || (one && m);
        }
        *any = *any || asked;
        return met || !asked;
    }
    default: return true;
    }
}
// a recipe that makes its thing once waits on a flag NOT being set: set, it is done
static bool made_already(int root) {
    const CondPool& c = catalog().conds;
    if (root < 0 || root >= c.node_count) return false;
    const CondNode& n = c.nodes[root];
    if (n.op == C_NOT && n.kid_count == 1 && c.nodes[c.kids[n.first_kid]].op == C_FLAG) return !world_cond(root);
    if (n.op != C_ALL) return false;
    for (int k = 0; k < n.kid_count; ++k) if (made_already(c.kids[n.first_kid + k])) return true;
    return false;
}

// its hover's name, without the word that marks an unseen spot over a vat or a desk ("Wax Vat Station")
static const char* station_name(int e) {
    const char* nm = display_name(e);
    static char kept[16][64];
    static int n = 0;
    const size_t len = std::strlen(nm);
    if (len < 9 || len >= sizeof(kept[0]) || std::strcmp(nm + len - 8, " Station")) return nm;
    for (int i = 0; i < n; ++i) if (std::strlen(kept[i]) == len - 8 && !std::strncmp(kept[i], nm, len - 8)) return kept[i];
    if (n >= 16) return nm;
    std::snprintf(kept[n], sizeof(kept[n]), "%.*s", int(len - 8), nm);
    return kept[n++];
}
int recipe_rows(const PlayerState* p, int pe, RecipeRow* out, int cap, int* unlearned) {
    const Catalog& cat = catalog();
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    int n = 0, not_yet = 0;
    for (int a = 0; p && a < cat.action_count; ++a) {
        const ActionDef& d = cat.actions[a];
        if (d.kind != ACT_RECIPE) continue;
        RecipeRow r;
        r.action = a;
        r.name = d.name;
        // the things it takes: the first in the house that will do, found and not used up
        bool found_any = false, things = true, used_up = false;       // used_up: it takes a thing for good, and has taken the last
        for (int k = 0; k < d.input_count; ++k) {
            const ActionInput& in = d.inputs[k];
            RecipeNeed q;
            q.thing = true;
            q.need = 1;
            bool spent = false;
            q.name = in.what == IN_TORN ? "a torn book" : in.what == IN_ITEM && in.item >= 0 ? cat.items[in.item].name : "";
            for (u32 i = 0, m = T.item >= 0 ? comps.instance_count(u32(T.item)) : 0; i < m && !q.have; ++i) {
                const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (!(it->flags & IF_FOUND) || !station_takes(in, it)) continue;
                found_any = true;
                if (in.what == IN_KIND) q.name = cat.items[it->cat].name;
                if (!(it->flags & IF_SPENT)) q.have = 1;
                else spent = true;
            }
            things = things && q.have;
            used_up = used_up || (d.consume && spent && !q.have);
            if (r.need_count < int(std::size(r.needs))) r.needs[r.need_count++] = q;
        }
        // learned: what it asks to be known is known; one that asks for nothing known, once a thing it takes has been found
        bool asks = false;
        if (!knowledge_met(d.needs, pe, &asks) || (!asks && d.input_count && !found_any)) { ++not_yet; continue; }
        bool paid = true;
        for (int k = 0; k < d.cost.n; ++k) {
            RecipeNeed q;
            q.name = material_name(d.cost.key[k]);
            q.need = d.cost.amount[k];
            q.have = ledger_balance(d.cost.key[k]);
            paid = paid && q.have >= q.need;
            if (r.need_count < int(std::size(r.needs))) r.needs[r.need_count++] = q;
        }
        for (u32 i = 0, m = T.use >= 0 ? comps.instance_count(u32(T.use)) : 0; i < m && r.room < 0; ++i) {
            const auto* u = static_cast<const UseState*>(comps.instance_state(u32(T.use), i));
            const int e = comps.instance_entity(u32(T.use), i);
            if (u->kind != UK_STATION || fact_hash(game::W_table().get_str(u32(u->use))) != d.station) continue;
            if (!ents.active_self(e) && r.station[0]) continue;       // (the press before it is moved, and after: the one that stands)
            r.station = station_name(e);
            if (ents.active_self(e)) r.room = room_idx_at(world_pos(e));
        }
        r.done = made_already(d.needs) || used_up;
        const bool holds = world_cond(d.needs);
        r.ready = !r.done && things && paid && holds;
        if (!r.done && !holds) r.waits = d.refuse;
        if (n < cap) out[n] = r;
        ++n;
    }
    if (unlearned) *unlearned = not_yet;
    return n < cap ? n : cap;
}

}  // namespace mm
