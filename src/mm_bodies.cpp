// BODIES: what each body has of its own, and what it does with it (simulation).
//
// CO-OP: NOTHING SHARED (docs/GDD.md §4.9, ruled). Each body — the EXEMPLAR (the host) and each
// FAIR COPY (a joiner) — has its own knowledge, hands and bag, and its own spells. A fair copy
// begins as a copy of the exemplar's knowledge and spells (it is a fair copy), with empty hands
// and an empty bag of the same size, carrying the exemplar's curses. When it leaves it COLLATES
// back into the exemplar: what it learned, the spells it found, the curses it carries and what is
// in its bag. Difficulty and the ledger are the house's (the library's).
//
//   the bag of holding (§4.4)    OP_BAG_PUT / OP_BAG_TAKE: books and small items, never bulky ones
//   spells (§4.4)                OP_COMPOSE a verb and an object into a spell (a discovery),
//                                OP_CAST it (the fourteen of writing/spells.md), OP_UPGRADE along its tree
#include "mm_world.h"
#include "mm_physics.h"

#include "../bliss/game/world_api.h"

#include <cstdio>
#include <cstring>

namespace mm {

SpellView spell_view(PlayerState* p) {
    if (!p) return SpellView{ nullptr, 0, nullptr, 0, nullptr, 0 };
    return SpellView{ p->parts, MM_PART_CAP, p->spells, MM_SPELL_CAP, p->upgrades, MM_UPGRADE_CAP };
}

BagView bag_view(PlayerState* p) {
    static i32 none_items[1] = { -1 };
    static i32 none_slots = 0;
    if (!p) return BagView{ none_items, 0, &none_slots };
    return BagView{ p->bag_items, MM_BAG_CAP, &p->bag_slots };
}

namespace {

bool set_add(i32* s, int cap, u32 h) {
    if (!h) return false;
    for (int i = 0; i < cap; ++i) if (u32(s[i]) == h) return false;
    for (int i = 0; i < cap; ++i) if (!s[i]) { s[i] = i32(h); return true; }
    return false;
}

const SpellDef* spell_of(u32 hash) {
    const int i = catalog().spellbook.find_spell_hash(hash);
    return i >= 0 ? &catalog().spellbook.spells[i] : nullptr;
}

ItemState* item_of(int e) { return state_of<ItemState>(T.item, e); }

// ---- the bag ----
void bag_put_held(PlayerState* p, int pe) {
    const int item = p->held;
    ItemState* it = item_of(item);
    if (!it) return;
    const ItemDef* d = it->cat >= 0 ? &catalog().items[it->cat] : nullptr;
    BagView bv = bag_view(p);
    if (p->bag_slots <= 0) { say(MSG_WARN, "bag_panel.no_bag", "You have no bag yet."); return; }
    if (d && d->bulky) { say(MSG_WARN, "bag_panel.too_big", "{thing} will not go in a bag.", "{thing}", d->name); return; }
    if (!item_can_bag(item, pe)) {
        // writing's lines (look-texts.yaml messages; "{book}": the held volume's short title, its numeral dropped)
        const bool flees = d && d->curse >= 0 && catalog().curses[d->curse].kind == CK_FLEE;
        const char* line = flees ? catalog().message_text("bag_refuses_flees", "{book} won't go in the bag.")
                                 : catalog().message_text("bag_refuses_recursive", "{book} won't go in the bag.");
        char title[160];
        std::snprintf(title, sizeof(title), "%s", d ? d->name : "It");
        if (d && d->book_hash) if (char* cut = std::strrchr(title, ',')) *cut = 0;    // "<title>, II" -> "<title>"
        char out[320];
        const char* at = std::strstr(line, "{book}");
        if (at) std::snprintf(out, sizeof(out), "%.*s%s%s", int(at - line), line, title, at + 6);
        else std::snprintf(out, sizeof(out), "%s", line);
        message(MSG_WARN, "%s", out);
        return;
    }
    if (!bag_has_room(bv)) {
        char sl[12];
        std::snprintf(sl, sizeof(sl), "%d", int(p->bag_slots));
        say(MSG_WARN, "bag_panel.full", "The bag is full ({slots}).", "{slots}", sl);
        return;
    }
    item_release_from(item, pe, true);                    // the bag counts as held: its curses go on
    bag_put(bv, item);
    audio_stop("closed.ash.held", item);                  // (a hot book's heat does not sound from the bag)
    it->mode = IM_BAGGED;
    it->holder = pe;
    it->vel_x = it->vel_y = it->vel_z = 0;
    {
        char a1[12], a2[12];
        std::snprintf(a1, sizeof(a1), "%d", bag_count(bv));
        std::snprintf(a2, sizeof(a2), "%d", int(p->bag_slots));
        say_kv(MSG_INFO, "bag_panel.put", "Into the bag: {thing} ({n} of {slots}).",
               { "{thing}", d ? d->name : object_name(item), "{n}", a1, "{slots}", a2 });
    }
}

void bag_take_into_hands(PlayerState* p, int pe, int index) {
    if (p->held >= 0) { say(MSG_WARN, "hands_full", "Your hands are full."); return; }
    BagView bv = bag_view(p);
    if (index < 0) {                                       // the last one put in
        index = -1;
        for (int i = MM_BAG_CAP - 1; i >= 0; --i) if (p->bag_items[i] >= 0) { index = i; break; }
    }
    const int item = bag_take(bv, index);
    ItemState* it = item_of(item);
    if (!it) return;
    item_to_room_of(item, pe);                             // (into this room before it is shown)
    game::W_entities().set_active(item, true);
    it->mode = IM_FALLING;                                 // hands_take wants it in the world
    game::W_entities().local(item).pos = world_pos(pe) + Vec3fp{ fp::from_int(0), milli_fp(p->eye_cur), fp::from_int(0) };
    hands_take(p, pe, item, true);
}

// ---- spells ----
// Recall's half: an identified item to an empty correct slot (false if there is none).
bool recall_one(int pe, int item) {
    ItemState* it = state_of<ItemState>(T.item, item);
    const ItemDef* d = it && it->cat >= 0 ? &catalog().items[it->cat] : nullptr;
    if (!d || it->mode == IM_HELD || it->mode == IM_BAGGED) return false;
    if (it->mode == IM_SLOTTED) {
        const SlotState* cur = state_of<SlotState>(T.slot, it->slot);
        if (cur && cur->status == SLOT_CORRECT) return false;
    }
    auto& comps = game::W_comps();
    const int here = room_idx_at(world_pos(pe));           // (the caster's room first: physics residency, docs/game-core.md)
    for (int pass = 0; pass < 2; ++pass)
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const int se = comps.instance_entity(u32(T.slot), i);
            const auto* ss = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            if (pass == 0 && (here < 0 || ss->room_idx != here)) continue;
            const SlotRule* rule = slot_rule(ss->rule_idx);
            if (ss->occupant < 0 && rule && slot_rule_accepts(*rule, catalog(), *d) && in_world(se)) {
                hands_shelve(pe, item, se);
                return true;
            }
        }
    return false;
}

const ItemDef* def_of_item(const ItemState* it) { return it && it->cat >= 0 ? &catalog().items[it->cat] : nullptr; }

// Every item (or lamp) within reach of the eye, nearest first, at most `count`.
template <class Pred> int nearby(int pe, const PlayerState* p, fp range, int type, Pred pred, int* out, int count) {
    auto& comps = game::W_comps();
    int n = 0;
    fp dist[64];
    for (u32 i = 0, m = comps.instance_count(u32(type)); i < m; ++i) {
        const int e = comps.instance_entity(u32(type), i);
        if (!in_world(e) || !pred(e)) continue;
        const fp dd = bliss::fp_length(world_pos(e) - player_eye(p, pe));
        if (dd > range) continue;
        int k = n < 64 ? n++ : 63;                         // insertion, nearest first (ties: entity order)
        if (k == 63 && dd >= dist[63]) continue;
        while (k > 0 && dist[k - 1] > dd) { dist[k] = dist[k - 1]; out[k] = out[k - 1]; --k; }
        dist[k] = dd; out[k] = e;
    }
    return n < count ? n : count;
}

int count_of(const SpellParams& pr) { const int c = pr.count / 1000; return c < 1 ? 1 : c > 64 ? 64 : c; }

bool g_cast_paid = false;                 // set when a cast pays (and so happens): its FX puff
bool spend_cast(const Amounts& a) {
    if (!ledger_try_spend(a)) return false;
    g_cast_paid = true;
    return true;
}

bool pay(const SpellDef* s, const SpellParams& pr) {
    if (spend_cast(pr.cost)) return true;
    message(MSG_WARN, "%s needs more%s%s.", s->name, pr.cost.n ? " " : "", pr.cost.n ? catalog().ledger.name[pr.cost.key[0]] : "");
    return false;
}

void drop_at_feet(PlayerState* p, int pe, int item, int k) {
    ItemState* it = item_of(item);
    if (!it) return;
    item_to_room_of(item, pe);                             // (bagged in another room: into this one before it is shown)
    game::W_entities().set_active(item, true);
    it->mode = IM_FALLING;
    it->holder = -1;
    it->vel_x = it->vel_y = it->vel_z = 0;
    const u32 y = u32(p->yaw) + u32(k) * 0x20000000u;        // a little heap, round the keeper's feet
    const Vec3fp off = { bliss::fp_sin(y) * milli_fp(UM(400)), milli_fp(UM(300)), bliss::fp_cos(y) * milli_fp(UM(400)) };
    game::W_entities().local(item).pos = world_pos(pe) + off;
    // set down: a bag counts as held (design ruling, 2026-11-27), so its curses on this body end here, as from the hand
    if (it->cat >= 0 && catalog().items[it->cat].curse >= 0) {
        CurseView cv{ p->curse_def, p->curse_src, p->curse_ticks };
        curse_remove_source(cv, item, catalog().items[it->cat].curse);
    }
}

void cast_effect(PlayerState* p, int pe, const SpellDef* s, int target);

void cast(PlayerState* p, int pe, u32 spell_hash, int target) {
    const SpellDef* s = spell_of(spell_hash);
    SpellView sv = spell_view(p);
    if (!s || !spells_knows(sv, spell_hash)) { message(MSG_WARN, "You do not know that spell."); return; }
    g_cast_paid = false;
    cast_effect(p, pe, s, target);
    if (g_cast_paid) {                                                  // it was cast: a puff at the hand, and at the target
        fx_burst(pe, 24);
        fx_burst(target, 16);
        // EACH SPELL ITS OWN (audio-coverage: Douse, Fasten, Ward, Quell ... all fell back to the Levitate cast): audio's
        // spell.<id> when it has one, else the effect's
        char ev[48];
        std::snprintf(ev, sizeof(ev), "spell.%s", s->id);
        if (catalog().audio.event(fact_hash(ev))) sfx_event(ev, target >= 0 ? target : -1);
        else {
            const bool kindle = s->effect == SE_KINDLE, beckon = s->effect == SE_BECKON, mend = s->effect == SE_MEND;
            sfx(kindle ? SFX_SPELL_KINDLE : beckon ? SFX_SPELL_BECKON : mend ? SFX_SPELL_MEND : SFX_SPELL_OTHER);
        }
    }
}

void cast_effect(PlayerState* p, int pe, const SpellDef* s, int target) {
    SpellView sv = spell_view(p);
    const SpellParams pr = spells_params(*s, sv);
    const fp range = milli_fp(UM(pr.range));
    auto within = [&](int e) { return bliss::fp_length(world_pos(e) - player_eye(p, pe)) <= range; };
    switch (s->effect) {
    case SE_BECKON: {                                      // a book from afar into the hands
        ItemState* it = item_of(target);
        if (!it || it->mode == IM_HELD || it->mode == IM_BAGGED || p->held >= 0 || !within(target)) {
            message(MSG_WARN, "Beckon finds nothing to draw."); return;
        }
        if (!spend_cast(pr.cost)) { message(MSG_WARN, "Beckon needs more %s.", catalog().ledger.name[pr.cost.key[0]]); return; }
        if (hands_take(p, pe, target, true)) message(MSG_INFO, "It comes to your hand.");
        return;
    }
    case SE_LEVITATE: {                                    // heavy things weigh nothing for a while
        if (!spend_cast(pr.cost)) { message(MSG_WARN, "Levitate needs more."); return; }
        if (p->levitate <= 0) sfx_event("spell.levitate.loop");   // the hum under it, until spell.levitate.end
        p->levitate = T10(pr.duration > 0 ? pr.duration : 300);
        message(MSG_BOON, "What you carry weighs nothing (%ds).", int(p->levitate / 10));
        return;
    }
    case SE_RECALL: {                                      // an identified book to its home slot
        if (count_of(pr) > 1 || pr.major) {                // the major: every identified thing in reach
            int hit[64];
            const int n = nearby(pe, p, range, T.item, [](int e) {
                const ItemState* i = state_of<ItemState>(T.item, e);
                return i && (i->flags & IF_IDENTIFIED) && (i->mode == IM_LOOSE || i->mode == IM_SLOTTED);
            }, hit, pr.major ? 64 : count_of(pr));
            if (!n || !pay(s, pr)) { if (!n) message(MSG_WARN, "Recall finds nothing to send."); return; }
            int sent = 0;
            for (int k = 0; k < n; ++k) sent += recall_one(pe, hit[k]) ? 1 : 0;
            message(MSG_INFO, "%d go%s home.", sent, sent == 1 ? "es" : "");
            return;
        }
        ItemState* it = item_of(target);
        if (!it || it->mode == IM_HELD || it->mode == IM_BAGGED || !within(target)) { message(MSG_WARN, "Recall finds nothing to send."); return; }
        if (!(it->flags & IF_IDENTIFIED)) { message(MSG_WARN, "You must know a book before you can send it home."); return; }
        const ItemDef* d = it->cat >= 0 ? &catalog().items[it->cat] : nullptr;
        auto& comps = game::W_comps();
        int home = -1;
        const int here = room_idx_at(world_pos(pe));       // (the caster's room first)
        for (int pass = 0; pass < 2 && home < 0; ++pass)
            for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n && home < 0; ++i) {
                const int se = comps.instance_entity(u32(T.slot), i);
                const auto* ss = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
                if (pass == 0 && (here < 0 || ss->room_idx != here)) continue;
                const SlotRule* rule = slot_rule(ss->rule_idx);
                if (ss->occupant < 0 && d && rule && slot_rule_accepts(*rule, catalog(), *d) && in_world(se) && slot_fits(se, target)) home = se;
            }
        if (home < 0) { message(MSG_WARN, "It has no empty place to go home to."); return; }
        if (!spend_cast(pr.cost)) { message(MSG_WARN, "Recall needs more %s.", pr.cost.n ? catalog().ledger.name[pr.cost.key[0]] : ""); return; }
        hands_shelve(pe, target, home);
        message(MSG_INFO, "%s goes home.", d ? d->name : "It");
        return;
    }
    case SE_KINDLE: {                                      // light (or snuff) a lamp; the major: every lamp in reach
        int lamps[64];
        int n = 0;
        // a holder lit by its own use (the candle tree's: a candle of its wax) is not the spell's to light
        auto spell_lights = [](int e) {
            const LampState* l = state_of<LampState>(T.lamp, e);
            return l && std::strcmp(game::W_table().get_str(u32(l->fuel)), "use") != 0;
        };
        if (count_of(pr) > 1 || pr.major) n = nearby(pe, p, range, T.lamp, spell_lights, lamps, pr.major ? 64 : count_of(pr));
        else if (state_of<LampState>(T.lamp, target) && within(target) && spell_lights(target)) { lamps[0] = target; n = 1; }
        if (!n) { message(MSG_WARN, "Kindle finds no lamp."); return; }
        if (!pay(s, pr)) return;
        const bool light = !state_of<LampState>(T.lamp, lamps[0])->lit || n > 1;
        for (int k = 0; k < n; ++k) state_of<LampState>(T.lamp, lamps[k])->lit = light ? 1 : 0;
        message(MSG_INFO, n > 1 ? "Every lamp in reach catches." : light ? "The lamp catches without a coal." : "The flame folds itself away.");
        return;
    }
    case SE_MEND: {                                        // the book in the hand (or the one you look at) is whole
        const int item = p->held >= 0 ? p->held : target;
        ItemState* it = item_of(item);
        if (!it || it->mode == IM_BAGGED || (item != p->held && !within(item))) { message(MSG_WARN, "Mend finds nothing torn."); return; }
        if (!pay(s, pr)) return;
        item_mended(item);
        item_quiet(item, 0);
        message(MSG_BOON, "%s knits itself whole.", def_of_item(it) ? def_of_item(it)->name : "It");
        return;
    }
    case SE_FASTEN: case SE_WARD: case SE_DOUSE: {         // one thing (the major: every thing in reach)
        int hit[64];
        int n = 0;
        if (s->effect == SE_DOUSE && state_of<LampState>(T.lamp, target) && within(target)) {
            if (!pay(s, pr)) return;
            state_of<LampState>(T.lamp, target)->lit = 0;
            message(MSG_INFO, "The flame goes out.");
            return;
        }
        // DOUSE COOLS A HOT STRAY'S WORK FOR GOOD (the lead, 2026-11-28; writing d3525626: once per work, like Quell
        // and Fasten): the one cast on (breadth: three, the major: every one in reach) and every volume of its work
        if (s->effect == SE_DOUSE) {
            auto hot = [](int e) {
                const ItemState* i = state_of<ItemState>(T.item, e);
                const ItemDef* dd = i ? def_of_item(i) : nullptr;
                return dd && dd->forbidden == FB_HOT && !(i->flags & IF_DISPELLED) && i->mode != IM_BAGGED;
            };
            int hn = 0;
            if (count_of(pr) > 1 || pr.major) hn = nearby(pe, p, range, T.item, hot, hit, pr.major ? 64 : count_of(pr));
            else if (hot(target) && (target == p->held || within(target))) { hit[0] = target; hn = 1; }
            if (hn) {
                if (!pay(s, pr)) return;
                auto& comps = game::W_comps();
                for (int k = 0; k < hn; ++k) {
                    ItemState* it = item_of(hit[k]);
                    const ItemDef* d = def_of_item(it);
                    if (!it || !d || (it->flags & IF_DISPELLED)) continue;
                    it->flags |= IF_DISPELLED;
                    if (d->book_hash)
                        for (u32 j = 0, m = comps.instance_count(u32(T.item)); j < m; ++j) {
                            auto* ot = static_cast<ItemState*>(comps.instance_state(u32(T.item), j));
                            const ItemDef* od = def_of_item(ot);
                            if (od && od->book_hash == d->book_hash) ot->flags |= IF_DISPELLED;
                        }
                    char work[160];
                    std::snprintf(work, sizeof(work), "%s", d->name);
                    if (d->book_hash) if (char* cut = std::strrchr(work, ',')) *cut = 0;
                    message(MSG_BOON, "%s cools, for good.", work);
                }
                return;
            }
        }
        if (count_of(pr) > 1 || pr.major)
            n = nearby(pe, p, range, T.item, [](int e) { const ItemState* i = state_of<ItemState>(T.item, e); return i && i->mode != IM_BAGGED; },
                       hit, pr.major ? 64 : count_of(pr));
        else if (ItemState* it = item_of(target); it && it->mode != IM_BAGGED && (target == p->held || within(target))) { hit[0] = target; n = 1; }
        if (!n) { message(MSG_WARN, "%s finds nothing to hold.", s->name); return; }
        if (!pay(s, pr)) return;
        const int ticks = T10(pr.duration > 0 ? pr.duration : 600);
        for (int k = 0; k < n; ++k) {
            ItemState* it = item_of(hit[k]);
            if (s->effect == SE_FASTEN) {
                if (it->mode == IM_HELD) continue;
                it->flags |= IF_PINNED;
                it->vel_x = it->vel_y = it->vel_z = 0;
                if (it->still < ticks) it->still = ticks;
            } else item_quiet(hit[k], ticks);
            // DISPELLED (the director's #17, 2026-11-27: no dead chain): a book whose curse names THIS spell as its counter
            // (writing's `ends: counter:quell`) is dispelled for the rest of the turn, not just quieted
            if (const ItemDef* d = def_of_item(it); d && d->curse >= 0 && !std::strcmp(catalog().curses[d->curse].counter, s->id) &&
                                                     !(it->flags & IF_DISPELLED)) {
                it->flags |= IF_DISPELLED;
                item_quiet(hit[k], 0);                     // its hold on every body ends now
                // ONCE PER WORK (writing, 2026-11-28: the Lodestone Stack's 49 works in ~223 volumes): the work's every
                // volume, wherever it lies, is quiet for good with the one it was cast on
                if (d->book_hash) {
                    auto& comps = game::W_comps();
                    for (u32 j = 0, m = comps.instance_count(u32(T.item)); j < m; ++j) {
                        auto* ot = static_cast<ItemState*>(comps.instance_state(u32(T.item), j));
                        const ItemDef* od = def_of_item(ot);
                        if (!od || od->book_hash != d->book_hash || (ot->flags & IF_DISPELLED)) continue;
                        ot->flags |= IF_DISPELLED;
                        item_quiet(comps.instance_entity(u32(T.item), j), 0);
                    }
                }
                char work[160];                            // the work's title ("<title>, II" -> "<title>")
                std::snprintf(work, sizeof(work), "%s", d->name);
                if (d->book_hash) if (char* cut = std::strrchr(work, ',')) *cut = 0;
                message(MSG_BOON, "%s is quiet for good.", work);
            }
        }
        message(MSG_BOON, s->effect == SE_FASTEN ? "It is fastened where it lies (%ds)." : s->effect == SE_WARD ? "The curse sleeps under your ward (%ds)." : "It cools (%ds).",
                ticks / game::world_sim_hz());
        return;
    }
    case SE_SETTLE: {                                      // every restless book in reach is calm for a while
        int hit[64];
        const int n = nearby(pe, p, range, T.item, [](int e) { const ItemState* i = state_of<ItemState>(T.item, e); return i && i->mode != IM_BAGGED; }, hit, 64);
        if (!pay(s, pr)) return;
        const int ticks = T10(pr.duration > 0 ? pr.duration : 600);
        for (int k = 0; k < n; ++k) item_quiet(hit[k], ticks);
        message(MSG_BOON, "The room settles (%ds).", ticks / game::world_sim_hz());
        return;
    }
    case SE_GLEAM: {                                       // a faint glow, to find it again
        ItemState* it = item_of(target);
        if (!it || !within(target)) { message(MSG_WARN, "Gleam finds nothing."); return; }
        if (!pay(s, pr)) return;
        it->flags ^= IF_GLEAM;
        message(MSG_INFO, (it->flags & IF_GLEAM) ? "It glows faintly." : "The glow fades.");
        return;
    }
    case SE_UNVEIL: {                                      // hidden or faded writing shows
        ItemState* it = item_of(target);
        if (!it || (target != p->held && !within(target))) { message(MSG_WARN, "Unveil finds no writing."); return; }
        if (!pay(s, pr)) return;
        it->flags |= IF_UNVEILED;
        if (const ItemDef* d = def_of_item(it)) {
            char f[80];
            std::snprintf(f, sizeof(f), "unveiled:%s", d->id);
            library_set_flag(f);
        }
        message(MSG_BOON, "Faded writing rises to the surface.");
        return;
    }
    case SE_SIFT: {                                        // what is out of place shimmers
        int hit[64];
        const int n = nearby(pe, p, range, T.item, [](int e) {
            const ItemState* i = state_of<ItemState>(T.item, e);
            if (!i || i->cat < 0 || i->mode == IM_BAGGED || i->mode == IM_HELD) return false;
            if (i->mode != IM_SLOTTED) return true;
            const SlotState* ss = state_of<SlotState>(T.slot, i->slot);
            return !ss || ss->status != SLOT_CORRECT;
        }, hit, 64);
        if (!pay(s, pr)) return;
        p->sift = T10(pr.duration > 0 ? pr.duration : 300);
        message(MSG_INFO, n ? "%d thing%s here %s out of place." : "Everything here is where it belongs.", n, n == 1 ? "" : "s", n == 1 ? "is" : "are");
        return;
    }
    case SE_GATHER: {                                      // small loose things in reach, to a heap at your feet
        int hit[64];
        const int n = nearby(pe, p, range, T.item, [](int e) {
            const ItemState* i = state_of<ItemState>(T.item, e);
            const ItemDef* d = i ? def_of_item(i) : nullptr;
            return i && i->mode == IM_LOOSE && !(i->flags & IF_PINNED) && !(d && d->bulky);
        }, hit, count_of(pr) > 1 ? count_of(pr) : 64);
        if (!n) { message(MSG_WARN, "Gather finds nothing loose."); return; }
        if (!pay(s, pr)) return;
        for (int k = 0; k < n; ++k) drop_at_feet(p, pe, hit[k], k);
        message(MSG_INFO, "%d thing%s gather%s at your feet.", n, n == 1 ? "" : "s", n == 1 ? "s" : "");
        return;
    }
    case SE_MARK: {                                        // MARK SHELF (design ruling, 2026-12-13): one shelf at a time; again on it, unmarked
        // the shelf: the slot aimed at, the slot of a shelved book aimed at, else the slot nearest the aim within reach
        int slot = -1;
        if (state_of<SlotState>(T.slot, target)) slot = target;
        else if (const ItemState* it = item_of(target); it && it->mode == IM_SLOTTED) slot = it->slot;
        if (slot < 0) slot = slot_on_aim(player_eye(p, pe), forward_of(u32(p->yaw), u32(p->pitch)), range);
        if (slot < 0 || !in_world(slot) || !within(slot)) { message(MSG_WARN, "Mark Shelf finds no shelf."); return; }
        // (a case with a place for each thing, the Register Case's numbered slots: its order is the puzzle's to find, so nothing is marked)
        if (const SlotRule* r = slot_rule(state_of<SlotState>(T.slot, slot)->rule_idx); !r || r->kind != RULE_SHELF) {
            say(MSG_WARN, "mark_not_a_shelf", "Each place here is kept for one thing. Mark Shelf works on the library's shelves.");
            return;
        }
        const int next = mark_next(p, slot);
        if (next == MARK_OFF) {
            message(MSG_INFO, p->mark_what == MARK_CASE ? "The mark fades from the bookcase." : "The mark fades from the shelf.");
            p->mark_slot = -1;
            p->mark_what = MARK_OLD;
            g_cast_paid = true;                            // (the hands cast it; taking a mark off is free)
            return;
        }
        if (next == MARK_CASE) {                           // (the shelf's own mark, widened: nothing more to pay)
            p->mark_what = MARK_CASE;
            g_cast_paid = true;
            message(MSG_INFO, "The whole bookcase is marked.");
            return;
        }
        if (!pay(s, pr)) return;
        g_cast_paid = true;
        p->mark_slot = slot;
        p->mark_what = MARK_SHELF;
        library_set_flag("marked-a-shelf");                // (the tutorial's "Mark a shelf.": objectives.json)
        message(MSG_INFO, "The shelf is marked. Its books stand outlined as you near them.");
        return;
    }
    case SE_NOVEL: case SE_FETCH: case SE_NOSE: case SE_MOUSE: case SE_CHANGE:   // Novel's tricks (mm_pet.cpp)
        if (pet_cast(p, pe, *s, pr, target)) g_cast_paid = true;
        return;
    case SE_HOIST: {                                       // books float at the shoulder: carry more (with the bag)
        if (p->hoist > 0) { message(MSG_INFO, "Your books already float."); return; }
        if (!pay(s, pr)) return;
        int extra = count_of(pr);
        if (p->bag_slots + extra > MM_BAG_CAP) extra = MM_BAG_CAP - p->bag_slots;
        p->hoist_slots = extra;
        p->bag_slots += extra;
        p->hoist = T10(pr.duration > 0 ? pr.duration : 1200);
        message(MSG_BOON, "Room for %d more, floating at your shoulder (%ds).", extra, int(p->hoist / game::world_sim_hz()));
        return;
    }
    default: return;
    }
}

} // namespace


// Spells that last: Hoist's floating books settle back into the bag when it ends; what the bag
// cannot hold is set down at your feet.
void body_spells_tick(PlayerState* p, int pe) {
    if (p->sift > 0) --p->sift;
    if (p->hoist <= 0 || --p->hoist > 0) return;
    p->bag_slots -= p->hoist_slots;
    if (p->bag_slots < 0) p->bag_slots = 0;
    p->hoist_slots = 0;
    BagView bv = bag_view(p);
    int k = 0;
    while (bag_count(bv) > p->bag_slots) {
        int last = -1;
        for (int i = MM_BAG_CAP - 1; i >= 0 && last < 0; --i) if (p->bag_items[i] >= 0) last = i;
        const int item = bag_take(bv, last);
        drop_at_feet(p, pe, item, k++);
    }
    message(MSG_INFO, k ? "Your floating books come down (%d at your feet)." : "Your floating books settle into the bag.", k);
}

// POSSESSION (GDD §4.10, ruled; the fourth Closed Stack): "a curse may drive the body". While a
// body carries a CK_POSSESS curse, every `period` ticks a FIT of `fit` ticks takes it: the player's
// walk and look are replaced by the curse's (a slow forced walk and turn), the player's own
// commands wait, and every `every` ticks it does the fit's act: GRAB the nearest loose book, DROP
// what it holds, UNSHELVE the nearest correctly placed book, or THROW what it holds (or something
// near). All of it is in on_tick, seeded by the run seed, the body and the tick: every peer sees
// the same fit. A ward (the Ward spell) or letting go of the book ends it, like any carried curse.
namespace {
u32 possess_rng(const PlayerState* p, int pe, u32 salt) {
    const LibraryState* lib = library();
    u32 h = u32(lib ? lib->run_seed : 0) * 0x9E3779B9u ^ u32(pe) * 0x85EBCA6Bu ^ u32(p->possess_t) * 0xC2B2AE35u ^ salt;
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
    return h;
}

int nearest_item(const PlayerState* p, int pe, fp reach, int want_mode, bool want_correct) {
    auto& comps = game::W_comps();
    int best = -1;
    fp bd = reach;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (e == p->held || it->mode != want_mode || !in_world(e) || (it->flags & IF_PINNED)) continue;
        if (want_correct) {
            const SlotState* ss = state_of<SlotState>(T.slot, it->slot);
            if (!ss || ss->status != SLOT_CORRECT) continue;
        }
        const ItemDef* d = it->cat >= 0 ? &catalog().items[it->cat] : nullptr;
        if (d && d->bulky) continue;
        const fp dd = bliss::fp_length(world_pos(e) - player_eye(p, pe));
        if (dd < bd) { bd = dd; best = e; }
    }
    return best;
}

void possess_act(PlayerState* p, int pe, const CurseDef& c) {
    const fp reach = milli_fp(UM(c.radius));
    const u32 y = u32(p->yaw);
    const Vec3fp fwd = { bliss::fp_sin(y), fp::from_int(0), bliss::fp_cos(y) };
    const fp speed = milli_fp(UM(c.magnitude));
    switch (p->drive_act) {
    case POSSESS_GRAB:
        if (p->held < 0) {
            const int e = nearest_item(p, pe, reach, IM_LOOSE, false);
            if (e >= 0 && hands_take(p, pe, e, true)) message(MSG_CURSE, "Your hand closes on a book you did not choose.");
        }
        break;
    case POSSESS_DROP:
        if (p->held >= 0) { item_release_from(p->held, pe); message(MSG_CURSE, "Your fingers open by themselves."); }
        break;
    case POSSESS_UNSHELVE: {
        const int e = nearest_item(p, pe, reach, IM_SLOTTED, true);
        ItemState* it = state_of<ItemState>(T.item, e);
        if (!it) break;
        if (SlotState* s = state_of<SlotState>(T.slot, it->slot)) s->occupant = -1;
        it->slot = -1;
        it->glow = T10(300);                                    // easy to put back: it glows a while
        // the Directed Order's place for it: an empty slot near by that is not its own (no misshelve)
        const ItemDef* d = it->cat >= 0 ? &catalog().items[it->cat] : nullptr;
        auto& comps = game::W_comps();
        int best = -1;
        fp bd = reach;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const int se = comps.instance_entity(u32(T.slot), i);
            const auto* ss = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            const SlotRule* rule = slot_rule(ss->rule_idx);
            if (ss->occupant >= 0 || !in_world(se) || (d && rule && slot_rule_accepts(*rule, catalog(), *d))) continue;
            const fp dd = bliss::fp_length(world_pos(se) - world_pos(e));
            if (dd < bd) { bd = dd; best = se; }
        }
        if (best >= 0) {
            const bliss::Transform& w = game::W_entities().world(best);
            physics().place(e, w.pos, w.rot);
            it->slot = best;
            state_of<SlotState>(T.slot, best)->occupant = e;
            message(MSG_CURSE, "Your hands move a shelved book to another shelf, neatly, and wrongly.");
        } else {
            it->mode = IM_FALLING;
            physics().unplace(e);
            physics().impulse(e, fwd * -milli_fp(UM(1500)) + Vec3fp{ fp::from_int(0), milli_fp(UM(1000)), fp::from_int(0) });
            message(MSG_CURSE, "You pull a shelved book down without meaning to.");
        }
        break;
    }
    case POSSESS_THROW: {
        int e = p->held;
        if (e >= 0) item_release_from(e, pe);
        else e = nearest_item(p, pe, reach, IM_LOOSE, false);
        ItemState* it = state_of<ItemState>(T.item, e);
        if (!it) break;
        if (it->cat >= 0 && catalog().items[it->cat].weight_milli > 1000 && e != p->held) break;   // only light things (1 kg)
        it->glow = T10(300);
        it->mode = IM_FALLING;
        physics().throw_body(e, fwd * speed + Vec3fp{ fp::from_int(0), speed / fp::from_int(3), fp::from_int(0) });   // capped: MM_THROW_MAX_MMS
        fx_burst(e, 16);
        message(MSG_CURSE, "Your arm throws it across the room.");
        break;
    }
    default: break;
    }
}
} // namespace

// Carries the curse's counter item (writing's "ends: counter:<item>", the dead chain) in its bag.
bool body_carries(const PlayerState* p, const char* item_id) {
    if (!item_id[0]) return false;
    for (int k = 0; k < MM_BAG_CAP; ++k) {
        const ItemState* it = state_of<ItemState>(T.item, p->bag_items[k]);
        if (it && it->cat >= 0 && !std::strcmp(catalog().items[it->cat].id, item_id)) return true;
    }
    return false;
}

bool possessed_by(const PlayerState* p, int item) {
    for (int i = 0; i < CURSE_SLOTS; ++i) {
        const int d = p->curse_def[i] - 1;
        if (d >= 0 && d < catalog().curse_count && catalog().curses[d].kind == CK_POSSESS && p->curse_src[i] == item) return true;
    }
    return false;
}

void possession_end(PlayerState* p, bool say) {
    if (p->fit && say) { message(MSG_INFO, "You are yourself again."); sfx(SFX_RELEASE); }   // (its "stop" ends possession.loop)
    else if (p->fit) audio_stop("possession.loop");
    p->fit = 0; p->drive_f = p->drive_s = p->drive_turn = p->drive_act = 0;
}

// SAFE GROUND (writing/bible/forbidden.md): the ground a step out, in each of four directions round
// the body (or one), against where it stands. A drop of more than a stair's rise there is a gallery's
// edge, a stairwell's lip or the stairs themselves (a ladder's top is a gallery's edge: the keeper
// never climbs one). Nothing under a probe at all is not a drop (the graybox's open edges).
namespace {
bool drop_along(int pe, const Vec3fp& dir) {          // dir: unit, level
    const Vec3fp at = world_pos(pe);
    const fp out = milli_fp(UM(700)), up = milli_fp(UM(500));
    const Vec3fp o{ at.x + dir.x * out, at.y + up, at.z + dir.z * out };
    const fp max = milli_fp(UM(12000));
    const fp t = physics().cast_static(o, Vec3fp{ fp::from_int(0), fp::from_int(-1), fp::from_int(0) }, max);
    return t < max && t > up + milli_fp(UM(300));
}
} // namespace

bool possession_safe_ground(const PlayerState* p, int pe) {
    if (p->menu || p->reading >= 0 || p->vy != 0) return false;   // a menu, a page, or falling
    for (u32 k = 0; k < 4; ++k)
        if (drop_along(pe, Vec3fp{ bliss::fp_sin(u32(p->yaw) + k * 0x40000000u), fp::from_int(0), bliss::fp_cos(u32(p->yaw) + k * 0x40000000u) })) return false;
    return true;
}

void possession_tick(PlayerState* p, int pe) {
    CurseView cv{ p->curse_def, p->curse_src, p->curse_ticks };
    const CurseDef* c = nullptr;
    int src = -1;
    for (int i = 0; i < CURSE_SLOTS && !c; ++i) {
        const int d = cv.def[i] - 1;
        if (d >= 0 && d < catalog().curse_count && catalog().curses[d].kind == CK_POSSESS) { c = &catalog().curses[d]; src = cv.src[i]; }
    }
    const ItemState* si = state_of<ItemState>(T.item, src);
    if (!c || body_carries(p, c->counter) || (si && (si->still > 0 || (si->flags & IF_DISPELLED)))) {    // gone, countered, quelled, dispelled
        possession_end(p, true);
        if (!c) { p->possess_t = 0; p->possess_next = p->possess_end = 0; }
        return;
    }
    ++p->possess_t;
    if (!p->fit) {
        if (!p->possess_next)                                       // the grace after it is picked up
            p->possess_next = c->grace ? T10(c->grace) : (c->period ? T10(c->period - c->fit) : T10(100));
        if (p->possess_t < p->possess_next) return;
        if (!possession_safe_ground(p, pe)) { p->possess_next = p->possess_t + 1; return; }   // a page, a menu, an edge: it waits
        // AN EPISODE: its length and the next one, seeded (or the data's own numbers)
        const int period = c->period ? T10(c->period) : T10(250 + i32(possess_rng(p, pe, 4) % 151u));
        int fit = c->fit ? T10(c->fit) : T10(20 + i32(possess_rng(p, pe, 5) % 21u));
        if (c->phased && fit > period * 15 / 100) fit = period * 15 / 100;     // never more than 15% of the time
        p->possess_end = p->possess_t + fit;
        p->possess_next = p->possess_t + period;
        p->fit = 1;
        // the act: by how long it has been held (writing's phases), or one of the data's
        if (c->phased) {
            const u32 r = possess_rng(p, pe, 1);
            if (p->possess_t < T10(300)) p->drive_act = POSSESS_WALK;                               // LEAN
            else if (p->possess_t < T10(900)) p->drive_act = (r & 1) ? POSSESS_DROP : POSSESS_GRAB; // WALK
            else p->drive_act = (r & 1) ? POSSESS_UNSHELVE : POSSESS_THROW;                         // SEIZE
        } else {
            u8 acts[5];
            int na = 0;
            for (u8 bit = 1; bit <= POSSESS_THROW; bit <<= 1) if ((c->acts & bit) && bit != POSSESS_WALK) acts[na++] = bit;
            p->drive_act = na ? acts[possess_rng(p, pe, 1) % u32(na)] : 0;
        }
        const bool walk = (c->acts & POSSESS_WALK) != 0;
        p->drive_f = walk ? (c->phased && p->drive_act == POSSESS_WALK ? 400 : 700) : 0;
        p->drive_s = walk && !c->toward[0] ? i32(possess_rng(p, pe, 2) % 1001u) - 500 : 0;
        p->drive_turn = walk ? i32(possess_rng(p, pe, 3) % 0x02000000u) - 0x01000000 : 0;
        if (p->gentle) { p->drive_f = p->drive_s = p->drive_turn = 0; message(MSG_CURSE, "The book tugs in your hand."); }
        else message(MSG_CURSE, "The book walks you off on an errand of its own.");   // (writing 7cf9d16f: the book's, not yours)
        sfx(SFX_POSSESS);
        sfx_event("possession.loop");                    // held under the episode; possession.end stops it
        if (c->phased)                                   // the Lodestone's own flavour of the phase (audio_cues closed.lodestone.*)
            sfx_event(p->possess_t < T10(300) ? "closed.lodestone.lean" : p->possess_t < T10(900) ? "closed.lodestone.walk" : "closed.lodestone.seize",
                      p->possess_t < T10(900) ? -1 : src);
    }
    // the drive: a slow turn, or toward what the book wants
    if (c->toward[0] && !p->gentle) {
        const int te = find_object(c->toward);
        if (te >= 0) {
            Vec3fp d = world_pos(te) - world_pos(pe);
            d.y = fp::from_int(0);
            if (d.x.raw || d.z.raw) {
                d = bliss::fp_normalize(d);
                const u32 y = u32(p->yaw);
                const fp fx = bliss::fp_sin(y), fz = bliss::fp_cos(y);
                const fp cross = fz * d.x - fx * d.z, dot = fx * d.x + fz * d.z;   // > 0: it lies to the right (yaw grows)
                const i32 lim = 0x01000000;
                p->drive_turn = (dot.raw > 0 && bliss::fp_abs(cross) < fp::from_ratio(1, 20)) ? 0 : (cross.raw >= 0 ? lim : -lim);
            }
        }
    }
    p->yaw = i32(u32(p->yaw) + u32(p->drive_turn));
    // NO HALF-MINUTE AGAINST A WALL (physics' curse stress, 2026-11-28): walking and no headway for half a second, it turns
    // you away (a half turn), as a body would
    if (p->fit && p->drive_f && !p->gentle) {
        const Vec3fp at = world_pos(pe);
        const i64 dx = i64(fp_milli(at.x)) - p->drive_px, dz = i64(fp_milli(at.z)) - p->drive_pz;
        p->drive_px = fp_milli(at.x); p->drive_pz = fp_milli(at.z);
        const i64 step = i64(UM(5));                               // (5 mm a tick: standing, not walking)
        if (dx * dx + dz * dz < step * step) {
            if (++p->drive_stuck >= T10(5)) { p->yaw = i32(u32(p->yaw) + 0x80000000u); p->drive_turn = -p->drive_turn; p->drive_stuck = 0; }
        } else p->drive_stuck = 0;
    } else p->drive_stuck = 0;
    // it never walks you off an edge or down the stairs: at a drop ahead the feet stop (the turn goes on)
    if ((p->drive_f || p->drive_s) && !p->gentle) {
        const u32 y = u32(p->yaw);
        Vec3fp d = Vec3fp{ bliss::fp_sin(y), fp::from_int(0), bliss::fp_cos(y) } * milli_fp(p->drive_f) + right_of(y) * milli_fp(p->drive_s);
        if ((d.x.raw || d.z.raw) && drop_along(pe, bliss::fp_normalize(d))) p->drive_f = p->drive_s = 0;
    }
    if (!c->phased) {
        const int every = T10(c->every) > 0 ? T10(c->every) : 1;
        const int into = p->possess_t - (p->possess_end - (c->fit ? T10(c->fit) : 0));
        if (into % every == every - 1) possess_act(p, pe, *c);
    }
    if (p->possess_t >= p->possess_end) {                         // the episode ends: the phased act, then you
        if (c->phased && p->drive_act != POSSESS_WALK) possess_act(p, pe, *c);
        possession_end(p, true);
    }
}

// Learn by id hash: a spell id (discovered at once), a spell part, or another ability.
void body_learn(PlayerState* p, uint32_t h, const char* why) {
    if (!p || !h) return;
    SpellView sv = spell_view(p);
    const SpellBook& b = catalog().spellbook;
    const int si = b.find_spell_hash(h);
    if (si >= 0) {
        if (set_add(sv.spells, sv.spells_cap, h)) message(MSG_BOON, "%sYou know %s.", why, b.spells[si].name);
        return;
    }
    const int pi = b.find_part_hash(h);
    if (spells_learn_part(sv, h))
        message(MSG_BOON, "%sYou learn a %s: %s.", why, pi >= 0 && b.parts[pi].kind == PART_OBJECT ? "matter" : "verb",
                pi >= 0 ? b.parts[pi].name : "an ability");
}

void collate_into(PlayerState* ex, int ex_e, PlayerState* copy, int copy_e) {
    if (!ex || !copy) return;
    // knowledge and the Commonplace Book: a union
    KnowledgeView into = knowledge_view(ex_e), from = knowledge_view(copy_e);
    int learned = 0;
    for (int i = 0; i < MM_KNOWN_CAP; ++i)
        if (from.known[i] && knowledge_read(into, reinterpret_cast<const uint32_t*>(&from.known[i]), 1, DIFF_HARD)) ++learned;
    for (int i = 0; i < MM_JOURNAL_CAP; ++i) if (from.journal[i]) knowledge_pin(into, u32(from.journal[i]));
    // spells
    SpellView a = spell_view(ex), b = spell_view(copy);
    spells_collate(a, b);
    // (curses: none to bring home; a curse is its book's: the director, 2026-11-28)
    // the bag: into the exemplar's while there is room; the rest is set down at its feet
    BagView eb = bag_view(ex), cb = bag_view(copy);
    i32 over[MM_BAG_CAP];
    const int n_over = bag_collate(eb, cb, over, MM_BAG_CAP);
    for (int i = 0; i < MM_BAG_CAP; ++i) {
        const int item = ex->bag_items[i];
        if (ItemState* it = item_of(item)) { it->holder = ex_e; it->mode = IM_BAGGED; }
    }
    for (int i = 0; i < n_over; ++i) {
        if (ItemState* it = item_of(over[i])) {
            item_to_room_of(over[i], ex_e);
            game::W_entities().set_active(over[i], true);
            it->holder = -1;
            physics().teleport(over[i], world_pos(ex_e) + Vec3fp{ milli_fp(UM(300)) * fp::from_int(i % 3 - 1), milli_fp(UM(500)), milli_fp(UM(400)) },
                               bliss::Quatfp::identity());
        }
    }
    {                                                     // writing's pieces: ": what it read, its variants, curses and all, and ..."
        const Catalog& cat = catalog();
        char gains[320] = "";
        int g = 0;
        const char* parts[2] = { learned ? cat.message_text("copy_gain_learned", "what it learned") : nullptr,
                                 n_over ? cat.message_text("copy_gain_spilled", "and what your bag could not hold, at your feet") : nullptr };
        for (const char* part : parts)
            if (part) g += std::snprintf(gains + g, sizeof(gains) - size_t(g), "%s%s", g ? ", " : ": ", part);
        say(MSG_INFO, "copy_collated", "The fair copy is collated into you{gains}.", "{gains}", gains);
    }
}

void set_at_feet(PlayerState* p, int pe, int item, int k) { drop_at_feet(p, pe, item, k); }   // (mm_hands.cpp: what lay on the Book Drop's lid)
void body_cmd(int op, int pe, int a, int b) {
    PlayerState* p = state_of<PlayerState>(T.player, pe);
    if (!p || !in_world(pe)) return;
    if (p->fit && !p->gentle && op != OP_COMPOSE && op != OP_UPGRADE && op != OP_SETTING) { say(MSG_CURSE, "hands_not_your_own", "Your hands are not your own."); return; }
    switch (op) {
    case OP_BAG_PUT: if (p->held >= 0) { bag_put_held(p, pe); sfx_event("bag.put", pe); stack_pop_into_hands(p, pe); } break;
    case OP_BAG_TAKE: bag_take_into_hands(p, pe, a); break;
    case OP_COMPOSE: {
        SpellView sv = spell_view(p);
        bool fresh = false;
        const SpellBook& book = catalog().spellbook;
        const int si = spells_compose(book, sv, u32(a), u32(b), &fresh);
        if (si < 0) {
            const int dud = spells_knows_part(sv, u32(a)) && spells_knows_part(sv, u32(b)) ? book.find_dud(u32(a), u32(b)) : -1;
            message(MSG_INFO, "%s", dud >= 0 ? book.duds[dud].text : "The house does not answer.");
        } else if (fresh) {
            const SpellDef& s = book.spells[si];
            message(MSG_BOON, s.found ? "A working no book taught you: %s." : "A working: %s.", s.name);
    sfx(SFX_DISCOVER);
            KnowledgeView kv = knowledge_view(pe);          // its fact "spell:<id>": the Commonplace Book notes it
            if (kv.known) knowledge_read(kv, &s.fact, 1, difficulty_now());
            if (s.reward.n) ledger_grant(s.reward);
            clock_progress();                              // a discovery is work
        } else message(MSG_INFO, "You already know %s.", book.spells[si].name);
        break;
    }
    case OP_CAST: cast(p, pe, u32(a), b); break;
    case OP_SETTING:
        if (a == 0) {
            p->gentle = b ? 1 : 0;
            message(MSG_INFO, p->gentle ? "Gentle possession: a book tugs, but never takes your eyes or your feet." : "Possession as written: a book may take you over for a moment.");
        } else if (a == 1) p->menu = b ? 1 : 0;           // the client: a menu or the journal is open (safe ground)
        break;
    case OP_TAUGHT:                                    // a teaching prompt shown once more (two bits a prompt, at most 3)
        if (a >= 0 && a < 64) {
            i32& w = p->taught[a >> 4];
            const int sh = (a & 15) * 2;
            const int n = (w >> sh) & 3;
            if (n < 3) w = i32((u32(w) & ~(3u << sh)) | (u32(n + 1) << sh));
        }
        break;
    case OP_HEARD: {                                   // a line of the narration heard this run
        int at = -1;
        for (int i = MM_VOICE_CAP - 1; i >= 0; --i) {
            if (p->voice_heard[i] == a) { at = -1; break; }
            if (!p->voice_heard[i]) at = i;
        }
        if (a && at >= 0) p->voice_heard[at] = a;
        if ((b == 1 || b == 2) && !p->voice_version) p->voice_version = b;
        break;
    }
    case OP_UPGRADE: {
        const SpellDef* s = spell_of(u32(a));
        if (!s) return;
        SpellView sv = spell_view(p);
        const UpgradeVerdict v = spells_can_upgrade(*s, sv, b);
        if (v != UP_OK) {
            message(MSG_WARN, v == UP_NEEDS ? "That needs an earlier step of the tree." : v == UP_OWNED ? "Already yours." : "Not possible.");
            return;
        }
        const SpellUpgrade& u = s->upgrades[b];
        if (!ledger_try_spend(u.cost)) { message(MSG_WARN, "%s costs more than you have.", u.name); return; }
        spells_record_upgrade(sv, u);
        message(MSG_GAIN, "%s: %s.", s->name, u.name);
        if (s->effect == SE_SATCHEL) {                // the satchel's own tree: each step one more slot (9-12)
            BagView bv = bag_view(p);
            bag_grow(bv, p->bag_slots + 1);
        }
        sfx_event("spell.upgrade");
        if (u.teaches) body_learn(p, u.teaches, "");       // a trick it teaches (Novel's tree): known at once
        break;
    }
    default: break;
    }
}

} // namespace mm
