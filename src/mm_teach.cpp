// THE TEACHING (mm_teach.h): writing's first-hour prompts at their moments. Presentation; what has shown is saved
// in the body's PlayerState.taught by OP_TAUGHT, so a reload never teaches twice.
#include "mm_play_text.h"
#include "mm_teach.h"
#include "mm_world.h"
#include "mm_view.h"
#include "mm_look.h"
#include "logic/knowledge.h"
#include "../bliss/game/world_api.h"

#include <cstdio>
#include <cstring>

namespace mm {

namespace {

const char* const NAMES[TEACH_COUNT] = {
    "first_look_loose", "first_hold", "first_look_row", "right_row_wrong_slot", "first_shelved",
    "wrong_row", "first_volume", "first_document", "primer_waiting", "first_progress",
    "first_steps", "first_sprint", "first_look_readable", "first_call_number", "first_pages",
    "first_noted", "first_read_hard", "first_look_lamp", "first_relight", "first_teja",
    "first_stack", "first_thing_home", "first_edge_mark", "first_curse", "first_hint",
    "first_run_panel", "key_waiting", "first_part", "first_dud", "first_working",
    "first_upgrade", "first_pamor", "first_station", "first_bag", "first_hint_normal",
};

constexpr float SHOW_MS = 6500.f;          // a line's time on screen (the next waits behind it)
constexpr int QUEUE = 6;

struct Pending { int id; char text[200]; float age_ms; };   // age_ms: since its moment was last raised
// LINES ABOUT WHAT CAN BE DONE NOW (the lead, 2026-12-11: "a player who can afford an upgrade shouldn't wait 20 s behind
// generic first-time tips"): [U] while an upgrade is ready, the fold while one wants pamor. Such a line goes ahead of the
// general tips queued, and is DROPPED when its moment has passed (not raised again for STALE_MS: the upgrade bought, the
// teja spent) rather than shown late -- and may come again when it holds again
bool urgent(int id) { return id == TEACH_first_upgrade || id == TEACH_first_pamor; }
float stale_ms(int id) {
    if (id == TEACH_first_upgrade) return 1000.f;          // (raised every frame while it holds)
    if (id == TEACH_first_pamor) return 15000.f;           // (raised every frame, or once by a locked door's line)
    return -1.f;                                           // a moment that happened: it keeps its turn
}
Pending g_q[QUEUE];
int g_qn = 0;
char g_now[200] = "";
int g_now_id = -1;
float g_now_ms = 0.f;
int g_body = -1;                            // the local body the counts are for
unsigned char g_local[TEACH_COUNT] = {};    // queued this session (the save's count arrives a tick later)
int g_seen_place = -1, g_seen_msg = -1;
bool g_moved = false;
float g_still_ms = 0.f, g_walk_ms = 0.f;
int g_rest_sum = -1;
i32 g_teja = -1;

int saved_count(int id) {
    const PlayerState* p = state_of<PlayerState>(T.player, g_body);
    return p ? int((u32(p->taught[id >> 4]) >> ((id & 15) * 2)) & 3u) : 0;
}
const char* roman(int n, char* out, size_t sz) {
    static const int V[] = { 10, 9, 5, 4, 1 };
    static const char* S[] = { "X", "IX", "V", "IV", "I" };
    size_t o = 0;
    out[0] = 0;
    for (int i = 0; i < 5; ++i)
        while (n >= V[i] && o + 3 < sz) { o += size_t(std::snprintf(out + o, sz - o, "%s", S[i])); n -= V[i]; }
    return out;
}
i32 ledger_of(const char* name) {
    const LibraryState* lib = library();
    const int k = ledger_key(catalog().ledger, name);
    return (lib && k >= 0) ? ledger_get(*reinterpret_cast<const Ledger*>(lib->ledger), k) : 0;
}

} // namespace

int teach_count(TeachId id) { return id >= 0 && id < TEACH_COUNT ? saved_count(id) : 0; }
bool g_teach_on = true;
void teach_set_enabled(bool on) { g_teach_on = on; if (!on) { g_qn = 0; g_now[0] = 0; g_now_id = -1; } }
const char* teach_state_text() {
    static char s[1024];
    int n = std::snprintf(s, sizeof(s), "on %d, body %d, now %s (%.0f of %.0f ms), queue %d:", int(g_teach_on), g_body,
                          g_now_id >= 0 && g_now_id < TEACH_COUNT ? NAMES[g_now_id] : "-", double(g_now_ms), double(SHOW_MS), g_qn);
    for (int i = 0; i < g_qn && n < int(sizeof(s)) - 40; ++i) n += std::snprintf(s + n, sizeof(s) - size_t(n), " %s", NAMES[g_q[i].id]);
    for (const TeachId id : { TEACH_first_working, TEACH_first_upgrade, TEACH_first_pamor })
        if (n < int(sizeof(s)) - 60) n += std::snprintf(s + n, sizeof(s) - size_t(n), "; %s saved %d local %d", NAMES[id], saved_count(id), int(g_local[id]));
    return s;
}

void teach(TeachId id, std::initializer_list<const char*> kv) {
    if (!g_teach_on || id < 0 || id >= TEACH_COUNT || g_body < 0) return;
    const int max = 1;                       // (once ever)
    const int n = saved_count(id) > g_local[id] ? saved_count(id) : g_local[id];
    for (int i = 0; i < g_qn; ++i) if (g_q[i].id == id) { g_q[i].age_ms = 0.f; return; }   // (still its moment)
    if (n >= max || g_now_id == id) return;
    // an urgent line finds room: the last general tip queued gives way (and may queue again later)
    if (g_qn >= QUEUE && urgent(id)) {
        for (int i = g_qn - 1; i >= 0; --i)
            if (!urgent(g_q[i].id)) {
                if (g_local[g_q[i].id]) --g_local[g_q[i].id];
                for (int k = i + 1; k < g_qn; ++k) g_q[k - 1] = g_q[k];
                --g_qn;
                break;
            }
    }
    if (g_qn >= QUEUE) return;
    char key[64];
    std::snprintf(key, sizeof(key), "teach.%s", NAMES[id]);
    Pending q;
    // (what a key line cannot say of a pad, its sticks, has words of its own: "teach.<name>_pad")
    if (game::world_input_device() == game::INPUT_PAD) {
        char pad[72];
        std::snprintf(pad, sizeof(pad), "%s_pad", key);
        if (catalog().message_text(pad, nullptr)) std::snprintf(key, sizeof(key), "teach.%s_pad", NAMES[id]);
    }
    text_of(q.text, sizeof(q.text), key, "", kv);
    if (!q.text[0]) return;                  // writing has no line for it (a build without teaching.yaml)
    q.id = id;
    q.age_ms = 0.f;
    // where it goes: an urgent line after the urgent ones already waiting, ahead of every general tip; a tip at the end
    int at = g_qn;
    if (urgent(id)) { at = 0; while (at < g_qn && urgent(g_q[at].id)) ++at; }
    for (int k = g_qn; k > at; --k) g_q[k] = g_q[k - 1];
    g_q[at] = q;
    ++g_qn;
    g_local[id] = static_cast<unsigned char>(n + 1);
}

const char* teach_line() { return g_now; }

void teach_frame(const FrameView& v, float dt_ms) {
    if (!g_teach_on) return;
    const PlayerState* p = state_of<PlayerState>(T.player, v.player);
    static int stamp = -1;
    if (v.player != g_body || stamp != hud_stamp()) {   // a new body, or a new world's under its number (a load, a new run): what it has been taught is its own
        stamp = hud_stamp();
        g_body = v.player;
        std::memset(g_local, 0, sizeof(g_local));
        g_qn = 0; g_now[0] = 0; g_now_id = -1;
        g_seen_place = -1; g_seen_msg = -1; g_moved = false; g_still_ms = g_walk_ms = 0.f; g_rest_sum = -1; g_teja = -1;
    }
    const LibraryState* lib = library();
    if (!p || !lib || !lib->started) return;
    const Catalog& cat = catalog();

    // ---- the moments ----
    const ItemState* held = state_of<ItemState>(T.item, p->held);
    const ItemDef* hd = (held && held->cat >= 0) ? &cat.items[held->cat] : nullptr;
    // walking: the first steps (a still keeper, the view captured), then hurrying (a long walk unhurried)
    const bool walking = p->move_f != 0 || p->move_s != 0;
    if (walking) g_moved = true;
    g_still_ms = walking ? 0.f : g_still_ms + dt_ms;
    if (!g_moved && g_still_ms > 4000.f && look_captured()) teach(TEACH_first_steps);
    g_walk_ms = (walking && !p->sprinting) ? g_walk_ms + dt_ms : (p->sprinting ? 0.f : g_walk_ms);
    if (g_walk_ms > 9000.f) teach(TEACH_first_sprint);
    // the hands on a loose book; a book held; its row in view
    if (!hd && v.what == Q_ITEMS && v.target >= 0) {
        const ItemState* it = state_of<ItemState>(T.item, v.target);
        const ItemDef* d = (it && it->cat >= 0) ? &cat.items[it->cat] : nullptr;
        if (d && d->is_book && it->mode == IM_LOOSE) teach(TEACH_first_look_loose);
        if (d && (d->text >= 0 || d->is_book)) teach(TEACH_first_look_readable);
    }
    if (hd && hd->is_book) {
        teach(TEACH_first_hold);
        if (v.what == Q_SLOTS && v.mark_top > -0.5f) teach(TEACH_first_look_row, { "{colours}", slot_colours_taught() });
        if (hd->set_index > 0) {
            char num[16];
            const int vol = hd->set_index >= 100 ? hd->set_index / 100 : hd->set_index;
            teach(TEACH_first_volume, { "{numeral}", roman(vol, num, sizeof(num)) });
        }
        if (v.what == Q_ITEMS && v.target >= 0) {   // another loose book in reach, while holding (the stack of four)
            const ItemState* it = state_of<ItemState>(T.item, v.target);
            if (it && it->cat >= 0 && cat.items[it->cat].is_book && it->mode == IM_LOOSE) teach(TEACH_first_stack);
        }
        if (held->curse_active) teach(TEACH_first_curse);
    } else if (hd) {
        if (hd->text >= 0) teach(TEACH_first_document);
        else if (shelf_home_slot(p->held) >= 0) teach(TEACH_first_thing_home);
    }
    // the reader: a book's call line, Hard's pin
    if (p->reading >= 0) {
        const ItemState* it = state_of<ItemState>(T.item, p->reading);
        if (it && it->cat >= 0 && cat.items[it->cat].is_book) {
            teach(TEACH_first_call_number);
            if (difficulty_now() == DIFF_HARD) teach(TEACH_first_read_hard);
        }
    }
    // a lamp: cold and never lit (its first lighting's fuel), or snuffed after one
    if (v.what == Q_LAMPS && v.target >= 0) {
        if (const LampState* l = state_of<LampState>(T.lamp, v.target); l && !l->lit) {
            const char* fuel = game::W_table().get_str(u32(l->fuel));
            if (l->kindled) teach(TEACH_first_relight);
            else if (*fuel && std::strcmp(fuel, "kindle")) {
                char nm[48], with[64];
                consumable_name(fuel, nm, sizeof(nm));
                std::snprintf(with, sizeof(with), "%s%s", std::strcmp(fuel, "candle") ? "" : "a ", nm);
                teach(TEACH_first_look_lamp, { "{fuel}", with });
            }
        }
    }
    // a station (the standing press) with nothing on it: MMUse kind 1 (a crafting station)
    if (v.target >= 0 && T.use >= 0 && v.what == Q_USE && !hd) {
        const char* nm = object_name(v.target);
        if (std::strstr(nm, "Press")) teach(TEACH_first_station);
    }
    // the Reading Room doors, tried or looked at while shut: which half of their gate waits (the key every volume, the
    // hall a quarter right: slice.json vestibule.primer-door)
    {
        const int at = v.target >= 0 ? v.target : v.looked_at;
        static int pz = -2;
        if (pz == -2) { const int nid = cat.names.find("vestibule.primer-door"); pz = nid >= 0 ? cat.find_puzzle_name(nid) : -1; }
        if (at >= 0 && pz >= 0 && !bit_get(reinterpret_cast<const uint32_t*>(lib->solved_bits), pz) &&
            !std::strcmp(object_name(at), "Reading Room Doors")) {
            const u32 key = fact_hash("a-short-key-to-the-order");
            bool key_home = true, any = false;
            auto& comps = game::W_comps();
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                const ItemState* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (it->cat < 0 || cat.items[it->cat].book_hash != key) continue;
                any = true;
                if (!(it->mode == IM_SLOTTED && (it->flags & IF_SHELVE_CLAIMED))) key_home = false;
            }
            int pct = 0;
            for (u32 i = 0, n = T.room >= 0 ? comps.instance_count(u32(T.room)) : 0; i < n; ++i) {
                const RoomState* r = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
                if (r->room_idx >= 0 && !std::strcmp(cat.rooms[r->room_idx].id, "vestibule")) pct = r->restoration;
            }
            if (any && key_home && pct < 25) teach(TEACH_primer_waiting);
            else if (pct >= 25 && !key_home) teach(TEACH_key_waiting);
        }
    }
    // the shelving's outcome, the local body's own placing
    if (lib->place_serial != g_seen_place) {
        if (g_seen_place >= 0 && lib->last_place_body == v.player) {
            // (which shelf and which place: the slot's colour says it before the book is put down)
        }
        g_seen_place = lib->place_serial;
    }
    // the sim's lines that are moments: "Noted in the Commonplace Book.", a room's milestone
    const int ms = message_serial();
    if (g_seen_msg < 0) g_seen_msg = ms;
    for (int back = ms - g_seen_msg - 1; back >= 0; --back) {
        if (back >= 8) continue;
        int kind = 0;
        const char* t = message_text(back, &kind);
        if (!std::strncmp(t, "Noted in your journal", 21)) teach(TEACH_first_noted);
        if ((kind & ~MSG_IN_MENU) == MSG_GAIN && std::strstr(t, "% restored.")) teach(TEACH_first_run_panel);
        if (!std::strcmp(t, "The house does not answer.")) teach(TEACH_first_dud);
        // A DOOR THAT ASKS PAMOR (writing/teaching.yaml 31: "an upgrade whose cost is pamor, a door that asks it"): a door
        // whose opening the keeper cannot pay says so (mm_hands.cpp try_open_door); when what it asks is pamor, the fold
        if (!std::strncmp(t, "Locked. Opening it would take ", 30) && std::strstr(t, " pamor") && cat.refine_rate > 0) {
            char rate[12];
            std::snprintf(rate, sizeof(rate), "%d", int(cat.refine_rate));
            teach(TEACH_first_pamor, { "{rate}", rate });
        }
    }
    g_seen_msg = ms;
    // the room a little more itself: restoration first rises anywhere
    {
        int sum = 0;
        auto& comps = game::W_comps();
        for (u32 i = 0, n = T.room >= 0 ? comps.instance_count(u32(T.room)) : 0; i < n; ++i)
            sum += static_cast<const RoomState*>(comps.instance_state(u32(T.room), i))->restoration;
        if (g_rest_sum >= 0 && sum > g_rest_sum) teach(TEACH_first_progress);
        g_rest_sum = sum;
    }
    // the first teja; the first part and working; the bag
    const i32 teja = ledger_of("teja");
    if (g_teja >= 0 && teja > g_teja) teach(TEACH_first_teja);
    g_teja = teja;
    {
        bool part = false;
        for (i32 x : p->parts) if (x) { part = true; break; }
        if (part) teach(TEACH_first_part);
        for (i32 x : p->spells)
            if (x && x != i32(fact_hash("satchel"))) {   // (the satchel is no working)
                char nm[64] = "it";
                for (int si = 0; si < cat.spellbook.spell_count; ++si)
                    if (cat.spellbook.spells[si].hash == u32(x)) { std::snprintf(nm, sizeof(nm), "%s", cat.spellbook.spells[si].name); break; }
                teach(TEACH_first_working, { "{spell}", nm });
                break;
            }
    }
    if (p->bag_slots > 0) teach(TEACH_first_bag);
    // [U] AND THE PAMOR FOLD (writing/teaching.yaml 30 and 31; game core 2026-12-08: both were written and never shown --
    // the [U] line was checked only inside the U panel, so it could teach the key only to someone who had pressed it):
    // once a working has been taught, the first upgrade that is ready and affordable teaches U; the first ready upgrade
    // whose cost is pamor the keeper lacks teaches the fold at the circulation desk ({rate}: economy.json's refine rate)
    {
        const Ledger& lg = *reinterpret_cast<const Ledger*>(lib->ledger);
        SpellView sv = spell_view(const_cast<PlayerState*>(p));
        const int pamor = ledger_key(cat.ledger, "pamor");
        bool ready = false, short_pamor = false;
        for (int i = 0; i < cat.spellbook.spell_count; ++i) {
            const SpellDef& s = cat.spellbook.spells[i];
            if (!spells_knows(sv, s.hash)) continue;
            for (int k = 0; k < s.upgrade_count; ++k) {
                if (spells_can_upgrade(s, sv, k) != UP_OK) continue;
                const Amounts& c = s.upgrades[k].cost;
                if (ledger_can_afford(lg, c)) ready = true;
                for (int j = 0; j < c.n; ++j)
                    if (pamor >= 0 && c.key[j] == pamor && ledger_get(lg, pamor) < c.amount[j]) short_pamor = true;
            }
        }
        const bool working = saved_count(TEACH_first_working) > 0 || g_local[TEACH_first_working] > 0;
        if (ready && working) teach(TEACH_first_upgrade);
        if (short_pamor && cat.refine_rate > 0) {
            char rate[12];
            std::snprintf(rate, sizeof(rate), "%d", int(cat.refine_rate));
            teach(TEACH_first_pamor, { "{rate}", rate });
        }
    }

    // ---- the queue: one line at a time, each its seconds; the save learns it has shown ----
    // (a line whose moment has passed is dropped, not shown late: its session count goes back, so it may queue again)
    for (int i = 0; i < g_qn;) {
        g_q[i].age_ms += dt_ms;
        const float st = stale_ms(g_q[i].id);
        if (st > 0.f && g_q[i].age_ms > st) {
            if (g_local[g_q[i].id]) --g_local[g_q[i].id];
            for (int k = i + 1; k < g_qn; ++k) g_q[k - 1] = g_q[k];
            --g_qn;
        } else ++i;
    }
    // (a tip is a card by itself: it waits for a message, a speech, a puzzle looked at, and stands aside for one)
    const bool waits = play::tip_waits();
    if (g_now_id >= 0 && !waits) {
        g_now_ms += dt_ms;
        if (g_now_ms >= SHOW_MS) { g_now[0] = 0; g_now_id = -1; }
    }
    if (g_now_id < 0 && g_qn > 0 && !waits) {
        g_now_id = g_q[0].id;
        std::snprintf(g_now, sizeof(g_now), "%s", g_q[0].text);
        g_now_ms = 0.f;
        for (int i = 1; i < g_qn; ++i) g_q[i - 1] = g_q[i];
        --g_qn;
        game::world_cmd_game(OP_TAUGHT, v.player, g_now_id, 0, 0, 0);
    }
}

} // namespace mm

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#if !defined(MM_PUBLIC_BUILD)   // (the test hooks: never on the public site, docs/hosting.md)
// THE TEACHING LINE UP NOW, whether or not the HUD shows it (e2e_novel: under the no-lock stub the view is never captured,
// so the status box says "Click to look around." in its place, mm_hud.cpp): "" when none
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_teach_line() { return mm::teach_line(); }
// THE TEACHING'S STATE, FOR A TEST THAT MISSED A LINE (the bisect of 2026-12-11: the [U] line and the pamor fold never
// showed on 5c6a792d and did on 737ea0c8): on or off, the body, the line up now and for how long, the queue, and for the
// working / upgrade / pamor lines the save's count and this session's
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_teach_state() { return mm::teach_state_text(); }
// THE FIRST FRAMES, BY PHASE (the boot probe's 24-29 s task, 2026-12-11): the last new scene's window, mm_components.cpp
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_boot_phases() { return mm::boot_phases_text(); }
#endif  // !MM_PUBLIC_BUILD
#endif
