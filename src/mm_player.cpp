// THE FIRST-PERSON CONTROLLER.
//
// Presentation (the frame hook, floats): read the keys and the look adapter, turn the camera at
// once, aim the hands (a raycast through the physics adapter), highlight what they would take,
// and send what the player MEANS as game commands — an intent (move keys, crouch, where we
// look) when it changes, and a verb (grab, place, read...) when pressed.
//
// Simulation (the motion hook, fixed point): apply the intent — walk or crouch-walk along the
// yaw, collide-and-slide through the adapter, ease the eye height — then drive the held item.
// Bodies are root objects; their transforms are the sim state the engine hashes and saves.
#include "../bliss/engine/ui/ui.h"
#include "mm_world.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include "mm_look.h"
#include "mm_metrics.h"
#include "mm_physics.h"
#include "logic/keepers_book.h"
#include "mm_menu_data.h"
#include "mm_play_text.h"
#include "mm_touch.h"
#include "mm_view.h"
#include "mm_menu_frame.h"
#include "mm_teach.h"
#include "logic/hold.h"
#include "logic/hold_art.h"
#include "logic/spine_art.h"
#include "logic/title_hold.h"
#include "logic/passage_fade.h"

#include "../bliss/game/game_actions.h"
#include "../bliss/game/game_registry.h"
#include "../bliss/game/player.h"
#include "../bliss/game/world_api.h"

#include <algorithm>
#include <string>
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mm {

bool sound_panel_frame(const bliss::InputSystem& in, float dt_ms);   // mm_settings.cpp: true while it has the keys
bool learned_popup_open();                                            // mm_settings.cpp: the "learned" card is up
bool learned_popup_frame(const bliss::InputSystem& in, int body, bool blocked);
bool sound_panel_open();
void sound_panel_set_open(bool on);
bool sound_panel_open();


namespace {

constexpr float PI_F = 3.14159265f;
constexpr double BAM_PER_RAD = 4294967296.0 / (2.0 * 3.14159265358979);
constexpr float PITCH_LIMIT = 1.45f;     // ~83 degrees

// ---- actions (project.json "actions") ----
struct Actions {
    unsigned short fwd = 0xFFFF, back, left, right, crouch, grab, drop, rotate, rotate_back, read, hold_wheel,
        save, load, summon, dismiss, debug, pin, difficulty, new_run, new_plus, new_set, bag, refine, cast, spell_next,
        verb_next, object_next, compose, upgrade, journal, gentle, run_panel, replay, sprint, menu_up, menu_down, confirm, pause, hint,
        export_save, import_save;
};
Actions A;
void action_ids() {
    if (A.fwd != 0xFFFF) return;
    A.fwd = game::game_action_id("Forward");
    A.back = game::game_action_id("Back");
    A.left = game::game_action_id("StrafeLeft");
    A.right = game::game_action_id("StrafeRight");
    A.crouch = game::game_action_id("Crouch");
    A.grab = game::game_action_id("Grab");
    A.drop = game::game_action_id("Drop");
    A.rotate = game::game_action_id("Rotate");
    A.rotate_back = game::game_action_id("RotateBack");
    A.read = game::game_action_id("Read");
    A.hold_wheel = game::game_action_id("HoldDistance");
    A.save = game::game_action_id("QuickSave");
    A.load = game::game_action_id("QuickLoad");
    A.summon = game::game_action_id("Summon");
    A.dismiss = game::game_action_id("Dismiss");
    A.debug = game::game_action_id("DebugHud");
    A.pin = game::game_action_id("Pin");
    A.new_run = game::game_action_id("NewRun");
    A.new_plus = game::game_action_id("NewGamePlus");
    A.new_set = game::game_action_id("NewRunSetSeed");
    A.bag = game::game_action_id("Bag");
    A.refine = game::game_action_id("Refine");
    A.cast = game::game_action_id("Cast");
    A.spell_next = game::game_action_id("NextSpell");
    A.verb_next = game::game_action_id("NextVerb");
    A.object_next = game::game_action_id("NextObject");
    A.compose = game::game_action_id("Compose");
    A.upgrade = game::game_action_id("Upgrade");
    A.journal = game::game_action_id("Journal");
    A.gentle = game::game_action_id("GentlePossession");
    A.run_panel = game::game_action_id("RunPanel");
    A.replay = game::game_action_id("Replay");
    A.sprint = game::game_action_id("Sprint");
    A.menu_up = game::game_action_id("LookUp");
    A.menu_down = game::game_action_id("LookDown");
    A.confirm = game::game_action_id("SkipText");
    A.pause = game::game_action_id("Pause");
    A.hint = game::game_action_id("Hint");
    A.export_save = game::game_action_id("ExportSave");
    A.import_save = game::game_action_id("ImportSave");
}

// ---- the local view ----
struct Local {
    int player = -1;             // the body this peer drives
    float yaw = 0, pitch = 0;    // radians, what the camera shows now
    bool synced = false;
    int last_packed = -1;
    u32 last_yaw = 0, last_pitch = 0;
    double last_send_ms = -1e9;
    int highlighted = -1;
    double menu_ms = -1e9;       // when the menu flag was last sent (safe ground), and what it said
    int menu_sent = -1;
};
Local L;
FrameView g_view;
bool g_debug = false;
bool g_journal = false;
bool g_run_panel = false;      // the run panel (L)
bool g_click_resumed = false;  // a click on the pause card resumed play this frame
// A PRESS ON A HUD MEDALLION (the pointer free): 0 Pause .. 5 Crafting, -1 none, -2 a press already answered (spent). It is that menu's key this frame, and
// never a click in the world (no pointer lock taken, nothing grabbed, the pause card not resumed by it)
int g_med_click = -1;
// THE MENU PANELS' ICONS (art/ui/icons.json, its "map"): what a line of the bag or the upgrades shows at its start
// (mm_hud.cpp set_lines: a line that begins "\x01<icon id>\x02")
const char* item_icon(const ItemDef& d) {
    if (d.is_book) {
        switch (d.has_call ? d.call.form : 0) {
        case 'f': return "form.folio";
        case 's': return "form.scroll";
        case 't': return "form.tablet";
        case 'c': return "form.case";
        default: return "form.codex";   // octavo, quarto, duodecimo
        }
    }
    static const char* const KINDS[] = { "key", "note", "document", "card", "candlestick" };
    for (const char* k : KINDS) if (!std::strcmp(d.kind, k)) return k;
    return "item";
}
// a bag row: a book that carries a curse or a boon shows that kind's icon (art's curse.* / boon.*), else its form's
const char* bag_icon(const ItemDef& d, const ItemState& it) {
    if (d.curse >= 0 && d.curse < catalog().curse_count && !(it.flags & IF_DISPELLED)) {
        static const char* const KIND[CK_KIND_COUNT] = {
            nullptr, "curse.flee", "curse.heavy", "curse.darken", "curse.repel", "boon.lighten", "boon.light_room", nullptr,
            "boon.grants", "curse.possess", "curse.scatter", "curse.attract", "curse.whisper", "boon.auto_sort", "boon.extend_reach",
            "boon.reveal_slot" };
        const int k = int(catalog().curses[d.curse].kind);
        if (k > 0 && k < int(CK_KIND_COUNT) && KIND[k]) return KIND[k];
    }
    return item_icon(d);
}
bool g_lock_lost_now = false;  // the pointer let go this frame (read once: an edge)
bool g_upgrade_open = false;   // the upgrade panel (U)
bool g_pause_open = false, g_controls_open = false;   // the pause card (Esc), Pause > Controls
// THE TITLE (art's docs/ui/title-and-menus.md 1; writing's panel-texts title_menu): shown once a page load, before play
int g_title = -1;                    // -1 not yet decided, 0 gone, 1 up
int g_title_sel = 1, g_title_card_sel = 1;
bool g_title_card = false, g_title_credits = false;
// THE NOTICE over the title on a first visit (the director, 2026-12-23): remembered in the browser's storage (mm.notice.seen),
// never in the save; where storage can't be read it shows each visit. Only ever over the title, decided when the title is
bool g_title_notice = false;
int g_pause_sel = 0;
bool g_bag_open = false, g_craft_open = false;        // the bag (B) and crafting (Y) panels
// ANY MENU, PANEL, CARD OR TEXT FIELD UP ON THIS SCREEN: while one is, the mouse is the UI's (design ruling, 2026-12-10)
static bool menu_open_now() {
    return g_title == 1 || g_title_card || g_title_credits || g_pause_open || g_controls_open || sound_panel_open() || coop_join_open() ||
           learned_popup_open() ||
           g_bag_open || g_craft_open || g_upgrade_open || g_run_panel || g_journal || game::world_ui_focus() >= 0;
}
// THE PANELS ON A PAD (First Playable, fp-engine 2026-12-08): while the bag, crafting or upgrade panel is open the engine's
// nav layer is on (set in the frame, with the menus'), so the D-pad / left stick choose, A takes, B closes, and LB / RB
// step between the three panels (the only way a pad reaches crafting and the upgrades: D-pad Right opens the bag)
bool nav_now(int verb) { return game::world_nav_active() && game::world_nav_pressed(verb); }
bool pad_in_use() { return game::world_input_device() == game::INPUT_PAD; }
void panel_tab(int step) {                       // 0 bag, 1 crafting, 2 upgrades, 3 the run (L), 4 the journal, round
    const int cur = g_bag_open ? 0 : g_craft_open ? 1 : g_upgrade_open ? 2 : g_run_panel ? 3 : 4;
    const int to = (cur + 5 + step) % 5;
    g_bag_open = to == 0; g_craft_open = to == 1; g_upgrade_open = to == 2; g_run_panel = to == 3; g_journal = to == 4;
    sfx_event("ui.click");
}
float g_frame_fade = 0.f;      // a portal journey's fade (presentation)
PassageFade g_passage;         // ...and what it waits for: the room arrived in
int g_sel_spell = -1, g_sel_verb = -1, g_sel_object = -1;     // presentation: what the keys compose / cast
int g_spell_pick_serial = 0;                                   // presentation: N pressed (the HUD's spell line flashes)
bool pressed(const bliss::InputSystem& in, unsigned short a);

// SPELLS from the keys: N picks the next spell you know, Q casts it at what you look at (or on
// yourself), 7 / 8 pick the verb / object among the parts you know, 6 composes them, U buys the
// next upgrade of the picked spell you can.
bool g_page_is_held = false;                       // the held thing is being read, and not drawn in the hands (mm_debug_page_is_held)
char g_hands_dbg[192] = "";                       // (the hands' own state, for e2e_hands: mm_debug_hands_text)
bool g_hands_cast = false;                        // set by Q: the keeper's hands' cast plays once (hands_frame)
int nearest_item(const float* eye, const float* fwd, float reach_m, float static_dist, int held, float finger = 0.f);   // the forgiving pick (below)
void spell_keys(const bliss::InputSystem& in, int pe, PlayerState* p, int target, const float* eye, const float* fwd) {
    const SpellBook& b = catalog().spellbook;
    SpellView sv = spell_view(p);
    auto cycle = [&](int from, int n, auto ok) {
        for (int k = 1; k <= n; ++k) { const int i = (from + k + n) % n; if (ok(i)) return i; }
        return -1;
    };
    auto castable = [&](int i) {                      // (the satchel, and Novel's tree and tricks, are not cast: design ruling 2026-11-28)
        const SpellEffect fx = b.spells[i].effect;
        return spells_knows(sv, b.spells[i].hash) && fx != SE_SATCHEL && fx != SE_NOVEL && fx != SE_FETCH && fx != SE_NOSE && fx != SE_MOUSE;
    };
    if (g_sel_spell >= 0 && (g_sel_spell >= b.spell_count || !castable(g_sel_spell))) g_sel_spell = -1;
    if (g_sel_spell < 0 && b.spell_count) g_sel_spell = cycle(-1, b.spell_count, castable);
    if (pressed(in, A.spell_next) && b.spell_count) {
        g_sel_spell = cycle(g_sel_spell < 0 ? -1 : g_sel_spell, b.spell_count, castable);
        ++g_spell_pick_serial;                                 // (the HUD's spell line flashes, the same spell or not)
    }
    if (pressed(in, A.verb_next) && b.part_count)
        g_sel_verb = cycle(g_sel_verb, b.part_count, [&](int i) { return b.parts[i].kind == PART_VERB && spells_knows_part(sv, b.parts[i].hash); });
    if (pressed(in, A.object_next) && b.part_count)
        g_sel_object = cycle(g_sel_object, b.part_count, [&](int i) { return b.parts[i].kind == PART_OBJECT && spells_knows_part(sv, b.parts[i].hash); });
    if (pressed(in, A.compose) && g_sel_verb >= 0 && g_sel_object >= 0)
        game::world_cmd_game(OP_COMPOSE, pe, int(b.parts[g_sel_verb].hash), int(b.parts[g_sel_object].hash), 0, 0);
    // RIGHT CLICK CASTS (Q and 1 stay): under the pointer lock a right press; with the
    // pointer free a right CLICK -- released within a few pixels of where it was pressed -- since a right DRAG there is
    // the look (LookDrag, mm_look.cpp)
    bool right_cast = false;
    {
        static bool r_down = false;
        static float r_moved = 0.f;
        if (game::world_pointer_locked()) { right_cast = in.button_pressed(2); r_down = false; }
        else {
            if (in.button_pressed(2)) { r_down = true; r_moved = 0.f; }
            if (r_down) r_moved += std::fabs(in.cursor_dx()) + std::fabs(in.cursor_dy());
            if (r_down && in.button_released(2)) { r_down = false; right_cast = r_moved < 6.f; }
        }
    }
    if ((pressed(in, A.cast) || right_cast) && g_sel_spell >= 0) {
        g_hands_cast = true;                                   // (the hands' cast plays once: hands_frame)
        // a spell reaches as far as it reaches (Beckon a book down from the gallery), not as far
        // as the hands: the cast's own ray, out to its range, finds the target the hands cannot
        if (target < 0) {
            const SpellParams pr = spells_params(b.spells[g_sel_spell], sv);
            RayHit hit;
            const float range = pr.range / 1000.f * float(UNITS_PER_METRE);
            const bool any = physics().raycast(eye, fwd, range, Q_ITEMS | Q_LAMPS | Q_STATIC, p->held, &hit);
            if (any && hit.what != Q_STATIC) target = hit.entity;
            else target = nearest_item(eye, fwd, range, any ? hit.dist : 0.f, -1);   // (metres off, a book is a thin mark to hit)
        }
        game::world_cmd_game(OP_CAST, pe, int(b.spells[g_sel_spell].hash), target, 0, 0);
    }
    if (pressed(in, A.upgrade) || g_med_click == 4) { g_bag_open = g_craft_open = g_run_panel = g_journal = false; }
    // THE UPGRADES MENU (U): the whole screen, and its own (mm_menu_upgrades.cpp); it is put away in full_menu_keys
    if (pressed(in, A.upgrade) || g_med_click == 4) g_upgrade_open = true;
}

bool pressed(const bliss::InputSystem& in, unsigned short a) {
    if (a == 0xFFFF) return false;
    for (u32 i = 0; i < in.event_count(); ++i)
        if (in.events()[i].action == a && in.events()[i].type == bliss::EV_PRESSED) return true;
    return false;
}
// THE FULL-SCREEN MENUS (mm_menu_frame.h): while one is up the world takes no key. Its own key puts it away, another menu's
// opens that one instead, and on a pad, where LB and RB turn the menu's own pages, X and Y go round the menus
bool full_menu_open() { return g_upgrade_open || g_craft_open || g_bag_open || g_run_panel || g_journal; }
void full_menu_close() { g_upgrade_open = g_craft_open = g_bag_open = g_run_panel = g_journal = false; }
void full_menu_keys(const bliss::InputSystem& in) {
    if (nav_now(game::NAV_ALT1_V)) { panel_tab(-1); return; }
    if (nav_now(game::NAV_ALT2_V)) { panel_tab(1); return; }
    if ((g_bag_open || g_run_panel || g_journal) && (nav_now(game::NAV_TAB_PREV_V) || nav_now(game::NAV_TAB_NEXT_V))) {   // (these have no pages: LB and RB go round the menus too)
        panel_tab(nav_now(game::NAV_TAB_PREV_V) ? -1 : 1);
        return;
    }
    bool* const to = pressed(in, A.bag) ? &g_bag_open : pressed(in, A.refine) ? &g_craft_open : pressed(in, A.upgrade) ? &g_upgrade_open
                   : pressed(in, A.run_panel) ? &g_run_panel : pressed(in, A.journal) ? &g_journal : nullptr;
    if (!to) return;
    const bool own = *to;
    full_menu_close();
    *to = !own;
}
float wheel_of(const bliss::InputSystem& in, unsigned short a) {
    float v = 0;
    for (u32 i = 0; i < in.event_count(); ++i)
        if (in.events()[i].action == a && in.events()[i].type == bliss::EV_PRESSED) v += in.events()[i].value;
    return v;
}

// The body THIS peer drives: the host's for slot 0, a simulacrum's for a joiner (mm_peers.cpp
// answers the slot). A joiner with no body yet (not admitted) gets the plain viewer.
int local_player() { return body_for_slot(net_local_slot()); }

u32 rad_to_bam(float r) {
    double v = double(r) * BAM_PER_RAD;
    v = std::fmod(v, 4294967296.0);
    if (v < 0) v += 4294967296.0;
    return u32(v);
}
float bam_to_rad(u32 b) { return float(double(i32(b)) / BAM_PER_RAD); }

// SHELVING, SHOWN (the playtest, 2026-11-27: he could not find how to put a book on a shelf). A slot is a point a
// few centimetres wide inside a bookcase, and the case's own collider stood in front of it, so the ray almost never
// found one. While a book is held the hands now take the FREE SLOT NEAREST THE CROSSHAIR (within reach, a hand's
// width of the line of sight, not behind a wall), and the "Shelf Marker" (a pale book, authored at the scene root)
// stands in that gap. Presentation only: what is placed is still OP_PLACE with that slot.
// A STEADY TARGET (design ruling, playtest 2026-11-27d #5: "it will briefly show the highlight for the next slot and then snap to
// another"): the slot aimed at last stays the target, with 4 cm more leeway, until another is 2.5 cm nearer the line of
// sight; neighbours a few centimetres apart no longer trade places with every twitch of the mouse
// THE HOME PULLS (EASY, NORMAL) AND THE TARGET DWELLS (design ruling, playtest 2026-12-10: "Shelving placement is really finnicky and often as I
// mouse around rapidly switches between slots, sometimes the designated slot can't actually be used because it's too hard
// to slot the book there"). Off Hard: the held book's own home, free and in reach, is
// taken within 22 cm of the line of sight (the others 12) and counts 5 cm nearer than it is, so it wins over its
// neighbours; and another slot becomes the target only once it has been the best for 3 frames running, clearly nearer --
// never on one frame. (The view pick no longer lets a shelved neighbour or a slot's pick sphere on the ray take the
// target while a book is held: they come here)
int g_aim_slot = -1;
int g_aim_pending = -1, g_aim_pending_n = 0;
constexpr int AIM_DWELL_FRAMES = 3;
void aim_reset() { g_aim_slot = g_aim_pending = -1; g_aim_pending_n = 0; }      // the aim jumped (a finger came down, or lifted)
int nearest_slot(const float* eye, const float* fwd, float reach_m, float static_dist, int held) {
    auto& comps = game::W_comps();
    if (T.slot < 0) return -1;
    // (on Hard the home pulls nothing: a reach toward where the book goes would be a hint by another name, and Hard has
    //  none -- the lead, 2026-12-10. The dwell stays on every difficulty)
    const int home = held >= 0 && difficulty_now() != DIFF_HARD ? shelf_home_slot(held) : -1;
    int best = -1;
    float best_d = 1e9f;                                    // (each slot's own reach: below)
    float prev_d = 1e9f;                                    // the last target's, while it is still a target at all
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.slot), i);
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if ((s->occupant >= 0 && s->occupant != held) || !in_world(e)) continue;
        if (held >= 0 && !slot_fits(e, held)) continue;    // FP-11: a book too big for it is never offered it
        const float* w = game::world_render_pos(e);
        const float dx = w[0] - eye[0], dy = w[1] - eye[1], dz = w[2] - eye[2];
        const float t = dx * fwd[0] + dy * fwd[1] + dz * fwd[2];
        if (t < 0.2f || t > reach_m + 0.3f) continue;
        if (static_dist > 0.f && static_dist < t - 0.45f) continue;      // a wall or a case well in front of it
        const float px = dx - fwd[0] * t, py = dy - fwd[1] * t, pz = dz - fwd[2] * t;
        const float raw = std::sqrt(px * px + py * py + pz * pz);
        const bool is_home = e == home;
        if (raw > (is_home ? 0.22f : 0.12f)) {              // a hand's width off the line of sight at most (the home: more)
            if (e == g_aim_slot && raw < 0.16f) prev_d = raw - (is_home ? 0.05f : 0.f);
            continue;
        }
        const float d = raw - (is_home ? 0.05f : 0.f);      // the home wins its ties
        if (e == g_aim_slot) prev_d = d;
        if (d < best_d) { best_d = d; best = e; }
    }
    // THE DWELL: the current target stays while it is still a target and nothing is clearly nearer; a challenger takes it
    // only after AIM_DWELL_FRAMES frames in a row as the clear best (a target that is gone altogether is let go at once)
    const bool have_prev = g_aim_slot >= 0 && prev_d < 1e8f;
    if (!have_prev) { g_aim_slot = best; g_aim_pending = -1; g_aim_pending_n = 0; return best; }
    if (best < 0 || best == g_aim_slot || !(best_d < prev_d - 0.025f)) { g_aim_pending = -1; g_aim_pending_n = 0; return g_aim_slot; }
    if (best != g_aim_pending) { g_aim_pending = best; g_aim_pending_n = 0; }
    if (++g_aim_pending_n >= AIM_DWELL_FRAMES) { g_aim_slot = best; g_aim_pending = -1; g_aim_pending_n = 0; }
    return g_aim_slot;
}
// A FORGIVING PICK (design ruling, playtest 2026-11-27d #1: "some books can only be picked up when looking at just the correct
// angle"): a book lying flat on the floor is a few centimetres tall, and the ray grazed past it. Only when the ray meets no
// item's own box, the hands take the one whose box is NEAREST THE LINE OF SIGHT, inside reach, not behind a wall: a loose
// one within 8 cm of it, a small thing in a place of its own (a tag on its hook) too, a shelved book within 4 (its
// neighbours stand close). Holding a book, only a loose BOOK to stack, within 5 (a click on the floor beside one sets down)
// A BOOK STILL MOVING IS TAKEN LIKE ANY OTHER: lifting one out of a pile wakes all round it, and a pile rests only once every book in it has
// been still for half a second, so the next one aimed at was nearly always on the move, and full hands were offered nothing.
// But not one these hands have just let go, while it falls: a second quick press sets the next one down, it does not take that back
struct LetGo { int item = -1; float ms = 0.f; } g_let_go[4];
void watch_let_go(int held, float dt_ms) {
    static int was = -1;
    for (LetGo& l : g_let_go) if (l.item >= 0 && (l.ms += dt_ms) > 1000.f) l.item = -1;
    if (was >= 0 && was != held)
        if (const ItemState* it = state_of<ItemState>(T.item, was); it && it->mode == IM_FALLING) {
            LetGo* at = &g_let_go[0];
            for (LetGo& l : g_let_go) if (l.item < 0 || (at->item >= 0 && l.ms > at->ms)) at = &l;
            *at = { was, 0.f };
        }
    was = held;
}
bool lies_free(int e, const ItemState* it) {
    if (it->mode == IM_LOOSE) return true;
    if (it->mode != IM_FALLING) return false;
    for (const LetGo& l : g_let_go) if (l.item == e) return false;
    return true;
}
// `finger`: what a fingertip covers a metre away, in metres (touch_finger; 0: none). It covers more the farther off a thing is, so
// it takes the larger of the two, at most 15 cm, a book to stack 8, a shelved one 6
int nearest_item(const float* eye, const float* fwd, float reach_m, float static_dist, int held, float finger) {
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    if (T.item < 0) return -1;
    int best = -1;
    float best_d = 1e9f;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (e == held || (!lies_free(e, it) && (it->mode != IM_SLOTTED || held >= 0)) || !in_world(e) || !ents.active_world(e)) continue;
        const float* o = game::world_render_pos(e);
        constexpr float BOUND = 2.5f;                       // (as the ray's: no box reaches further from its origin)
        const float ox = o[0] - eye[0], oy = o[1] - eye[1], oz = o[2] - eye[2], along = ox * fwd[0] + oy * fwd[1] + oz * fwd[2];
        if (along < -BOUND || along > reach_m + BOUND || ox * ox + oy * oy + oz * oz - along * along > BOUND * BOUND) continue;
        const bool book = it->cat >= 0 && catalog().items[it->cat].is_book;
        if (held >= 0 && !book) continue;
        ItemBox b;
        if (!item_box(e, &b)) continue;
        const float* c = game::world_render_pos(b.body);
        const float h[3] = { b.half.x.to_float_presentation_only(), b.half.y.to_float_presentation_only(), b.half.z.to_float_presentation_only() };
        const float cx = c[0] - eye[0], cy = c[1] - eye[1], cz = c[2] - eye[2];
        float t = cx * fwd[0] + cy * fwd[1] + cz * fwd[2];
        const bool shelved = held < 0 && it->mode == IM_SLOTTED && book;
        const float most = held >= 0 ? 0.08f : shelved ? 0.06f : 0.15f;
        const float limit = std::fmax(held >= 0 ? 0.05f : shelved ? 0.04f : 0.08f, std::fmin(finger * t, most));
        const float room = std::sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]) + limit;
        if (cx * cx + cy * cy + cz * cz - t * t > room * room) continue;
        // the nearest the line of sight comes to the box: back and forth between the two, three times (both are convex)
        const bliss::Transform& w = ents.world(b.body);
        const Vec3fp ax[3] = { bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) }),
                               bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), fp::from_int(1), fp::from_int(0) }),
                               bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(1) }) };
        float d = 1e9f;
        for (int k = 0; k < 3; ++k) {
            if (t < 0.2f) t = 0.2f;
            const float q[3] = { fwd[0] * t - cx, fwd[1] * t - cy, fwd[2] * t - cz };
            float n3[3] = { cx, cy, cz };
            for (int j = 0; j < 3; ++j) {
                const float a[3] = { ax[j].x.to_float_presentation_only(), ax[j].y.to_float_presentation_only(), ax[j].z.to_float_presentation_only() };
                float m = q[0] * a[0] + q[1] * a[1] + q[2] * a[2];
                m = m > h[j] ? h[j] : m < -h[j] ? -h[j] : m;
                for (int x = 0; x < 3; ++x) n3[x] += a[x] * m;
            }
            const float dx = n3[0] - fwd[0] * t, dy = n3[1] - fwd[1] * t, dz = n3[2] - fwd[2] * t;
            d = std::sqrt(dx * dx + dy * dy + dz * dz);
            t = n3[0] * fwd[0] + n3[1] * fwd[1] + n3[2] * fwd[2];
        }
        if (d > limit || t < 0.2f || t > reach_m) continue;
        if (static_dist > 0.f && static_dist < t - 0.2f) continue;            // a wall or a case in front of it
        if (d < best_d) { best_d = d; best = e; }
    }
    return best;
}
// THE MARKER IN THE HELD BOOK'S OWN FORM (design ruling, playtest 2026-11-27d #3: a held scroll showed an upright octavo): one
// pale marker a form, authored at the scene root ("Shelf Marker <Form>": art's blanks, the volumes' octavo), the one for
// the held item's mesh shown at the slot's own pose ("Shelf Marker" alone: the octavo, for a scene before them)
const char* const MARKER_FORMS[7] = { "Octavo", "Quarto", "Folio", "Scroll", "Tablet", "CaseBox", "CaseRound" };
int g_markers[7] = { -2, -2, -2, -2, -2, -2, -2 }, g_marker_stamp = -1, g_marker_at = -1, g_marker_form = -1;
int marker_form_of(int item) {
    auto& comps = game::W_comps();
    const char* mesh = (item >= 0 && T.mesh >= 0 && comps.has(u32(T.mesh), item)) ? game::W_table().get_str(u32(comps.get_field(u32(T.mesh), item, 0))) : nullptr;
    if (!mesh) return 0;
    for (int k = 1; k < 7; ++k)
        if (std::strstr(mesh, MARKER_FORMS[k])) return k;
    return 0;                                                // an octavo, a duodecimo, a volume of either
}
// THE AIMED SLOT SAYS WHAT SHELVING THERE WOULD COME TO, before the book is put down: green, its own place; yellow, the right
// shelf but not the place; red, another shelf. The same see-through marker for all three, only its hue changed. Books only, and not on
// a puzzle's own places (a slot with room "-"); which difficulties show it: economy.json slot_colours
int g_slot_colour = -1;
bool g_marker_dressed = true;                               // (false: its colour's own material is still on its way)
} // namespace
int slot_colour(const PlayerState* p, int item, int slot_e) {
    const ItemState* it = state_of<ItemState>(T.item, item);
    const SlotState* s = state_of<SlotState>(T.slot, slot_e);
    const int diff = difficulty_now();
    if (!it || it->cat < 0 || !catalog().items[it->cat].is_book || !s || s->room_idx < 0 || diff < 0 || diff > 2 || !catalog().slot_colours[diff]) return -1;
    return place_outcome(p, item, slot_e);
}
int slot_colour_shown() { return g_slot_colour; }
const char* slot_colours_taught() { return g_slot_colour >= 0 ? catalog().message_text("teach.slot_colours", "") : ""; }
namespace {
void colour_marker(int e, int colour) {
    auto& comps = game::W_comps();
    if (e < 0 || T.mesh < 0 || !comps.has(u32(T.mesh), e)) return;
    // A GHOST OF A BOOK: see-through, matt and without an outline (its materials, opacity under 1). A colour is the mesh's tint, which is
    // all the plain renderer draws, with a material of its own, made for that tint, whose faint light of its own has the colour too
    static const struct { int tint[3]; const char* material; } LOOK[3] = {
        { { 700, 90, 70 }, "shelf_marker_wrong" },           // PLACE_WRONG
        { { 1900, 1650, 300 }, "shelf_marker_row" },         // PLACE_ROW
        { { 250, 1350, 500 }, "shelf_marker_home" } };       // PLACE_HOME
    const int b[3] = { comps.get_field(u32(T.mesh), e, 1), comps.get_field(u32(T.mesh), e, 2), comps.get_field(u32(T.mesh), e, 3) };
    g_marker_dressed = true;
    if (colour < 0 || colour > 2) {
        game::world_mesh_tint(e, b[0], b[1], b[2]);
        game::world_mesh_material(e, "");
        return;
    }
    const auto& k = LOOK[colour];
    for (const auto& l : LOOK) game::world_material_prefetch(l.material);      // (all three, so the next is at hand)
    g_marker_dressed = game::world_material_ready(k.material);
    const int* t = g_marker_dressed ? k.tint : b;             // (until it has streamed: the plain ghost)
    game::world_mesh_tint(e, b[0] * t[0] / 1000, b[1] * t[1] / 1000, b[2] * t[2] / 1000);
    game::world_mesh_material(e, g_marker_dressed ? k.material : "");
}
float g_marker_h = 0.30f;                                   // the shown marker's height, metres (the prompt clears it)
void show_marker(int slot, int held = -1, int colour = -1) {
    const int stamp = int(game::W_comps().instance_count(u32(T.slot)));
    if (g_markers[0] == -2 || stamp != g_marker_stamp) {
        for (int k = 0; k < 7; ++k) {
            char nm[40];
            std::snprintf(nm, sizeof(nm), "Shelf Marker %s", MARKER_FORMS[k]);
            g_markers[k] = find_object(nm);
        }
        if (g_markers[0] < 0) g_markers[0] = find_object("Shelf Marker");
        g_marker_stamp = stamp; g_marker_at = -2; g_marker_form = -1;
    }
    int form = slot >= 0 ? marker_form_of(held) : -1;
    if (form >= 0 && g_markers[form] < 0) form = 0;
    static int g_marker_held = -2, g_marker_gen = -1;
    if (slot == g_marker_at && form == g_marker_form && held == g_marker_held && colour == g_slot_colour &&
        (colour < 0 || form < 0 || (g_marker_dressed && g_marker_gen == g_hands_scene_gen))) return;      // (a load takes its colour with it)
    g_marker_gen = g_hands_scene_gen;
    if (form != g_marker_form && g_marker_form >= 0 && g_slot_colour >= 0) colour_marker(g_markers[g_marker_form], -1);   // (the one it leaves)
    g_marker_held = held;
    g_slot_colour = form >= 0 ? colour : -1;
    g_marker_at = slot;
    g_marker_form = form;
    for (int k = 0; k < 7; ++k)
        if (g_markers[k] >= 0 && k != form) game::world_mesh_shown(g_markers[k], false);
    if (form < 0 || g_markers[form] < 0) return;
    const bliss::Transform& w = game::W_entities().world(slot);
    game::world_set_world_pos_milli(g_markers[form], fp_milli(w.pos.x), fp_milli(w.pos.y), fp_milli(w.pos.z));
    game::world_set_local_rot(g_markers[form], w.rot);
    // THE HELD BOOK'S OWN SIZE (design ruling, playtest 2026-11-27d #3: "the highlight does not match the size"): the form's marker
    // stretched along its own axes to the held book's body (its collider's half sizes), where the engine has per-axis
    // mesh scale (MeshRenderer scale_x/y/z, mm/mesh-axis-scale; presentation only). Art's markers (b3f1ab3e), in metres:
    // thickness x, height y, depth z. The round forms (a scroll, a round case) keep their blank's size
    {
        auto& comps = game::W_comps();
        static int col_t = -2, f_sx = -1, f_hx = -1;
        auto field_of = [&](int t, const char* nm) {
            if (t < 0) return -1;
            const bliss::ComponentTypeDef& td = comps.type(u32(t));
            for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, nm)) return int(i);
            return -1;
        };
        if (col_t == -2) { col_t = comps.find_type("Collider"); f_sx = field_of(T.mesh, "scale_x"); f_hx = field_of(col_t, "half_x"); }
        static const float EXT[7][3] = { { 0.028f, 0.23f, 0.154f }, { 0.028f, 0.23f, 0.154f }, { 0.045f, 0.42f, 0.294f },
                                         { 0, 0, 0 }, { 0.03f, 0.20f, 0.14f }, { 0.10f, 0.32f, 0.24f }, { 0, 0, 0 } };
        if (f_sx >= 0 && f_hx >= 0 && T.mesh >= 0 && comps.has(u32(T.mesh), g_markers[form])) {
            int body = -1;
            for (int c = game::W_entities().first_child(held); c >= 0 && body < 0; c = game::W_entities().next_sibling(c))
                if (comps.has(u32(col_t), c)) body = c;
            const float* ext = EXT[form];
            for (int a = 0; a < 3; ++a) {
                int v = 1000;
                if (body >= 0 && ext[0] > 0) {
                    const float half_m = float(comps.get_field(u32(col_t), body, u32(f_hx + a))) / (1000.f * float(UNITS_PER_METRE));
                    v = int(2.f * half_m / ext[a] * 1000.f + 0.5f);
                    if (v < 200) v = 200;
                    if (v > 5000) v = 5000;
                }
                comps.set_field(u32(T.mesh), g_markers[form], u32(f_sx + a), v);
                if (a == 1) g_marker_h = ext[1] > 0 ? ext[1] * float(v) / 1000.f : 0.30f;   // (the prompt clears its top)
            }
        }
    }
    colour_marker(g_markers[form], g_slot_colour);
    game::world_mesh_shown(g_markers[form], true);
}
bool g_ever_shelved = false;                                // presentation: the holding line teaches until one is

// THE ROW OUTLINE (design ruling, playtest 2026-11-27b: "an outline around the shelf row itself, not a light in the area"; 27c: "this
// highlight seems wrong" (a thick bright frame floating in front of the Register Case), "some of the books don't seem to
// highlight any shelves"): while a book is held, art's frame for its row (5a3ba098: 3 mm bars tracing the row's opening)
// stands on that row of the case its own slot is on, at the case's turn. Which frame and where, by the case (art's sizes):
//   a standard case: o (its octavo rows) or q (its two quarto rows, the lowest), at (0, the row's top, -0.36)
//   an oversize case: f, t or s by the row's form, at (0, the row's top, -0.50)
//   the Register Case (and the Dream Gallery's glass case, the same piece): its slot row, at (0, 0.645, -0.21)
//   the Lead Stack's bowed ledger bay: its shelf's, at the shelf's socket + (0, 0, -0.23)
// A slot on anything else (a hook, a well, the cage, a plate) has no frame. Presentation.
namespace {
const char ROW_FORMS[9] = { 'o', 'q', 'f', 't', 's', 'R', 'L', 'F', 'r' };
// the frame for a slot (an index into ROW_FORMS, or -1) and its place in its case (the case: *case_out)
int row_frame_at(int slot, Vec3fp* local, int* case_out) {
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    const SlotState* hs = state_of<SlotState>(T.slot, slot);
    if (!hs) return -1;
    const int cs = ents.parent(slot);
    if (cs <= 0 || T.mesh < 0 || !comps.has(u32(T.mesh), cs)) return -1;
    const char* mesh = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), cs, 0)));
    if (!mesh) return -1;
    const Vec3fp sp = ents.local(slot).pos;
    const char* run = game::W_table().get_str(u32(hs->run));
    const size_t rl = run ? std::strlen(run) : 0;
    const char f = rl ? run[rl - 1] : 0;
    auto at = [&](fp y, int z_mm) { *local = Vec3fp{ fp::from_int(0), y, milli_fp(UM(z_mm)) }; };
    int k = -1;
    // art fd0fd78e: two rows, I-V on the middle shelf (0.645), VI-XI on the lower (0.125): the row by the slot's height
    if (std::strstr(mesh, "RegisterCase")) { const bool low = sp.y < milli_fp(UM(400)); k = low ? 8 : 5; at(milli_fp(UM(low ? 125 : 645)), -210); }
    else if (std::strstr(mesh, "FiveSlotShelf")) { k = 7; at(milli_fp(UM(20)), -240); }      // art 3979ab5a: the Bindery's
    else if (std::strstr(mesh, "LedgerBay")) { k = 6; *local = Vec3fp{ fp::from_int(0), sp.y - milli_fp(UM(10)), sp.z - milli_fp(UM(230)) }; }
    else if (std::strstr(mesh, "Bookcase_Oversize")) { k = f == 't' ? 3 : f == 's' ? 4 : 2; at(sp.y, -500); }
    else if (std::strstr(mesh, "Bookcase")) {
        // its form: the run's last letter; a run named otherwise, the row's height (the two quarto rows are the lowest)
        k = f == 'q' ? 1 : f == 'o' ? 0 : (sp.y < milli_fp(UM(800)) ? 1 : 0);
        at(sp.y, -360);
    }
    if (k >= 0 && case_out) *case_out = cs;
    return k;
}
}  // namespace

// ---- THE KEEPER'S HANDS AND BODIES (the director approved art's Tripo keeper, 2026-11-30; docs/hands-spec.md,
//      docs/simulacra-spec.md: every player is the keeper) -- presentation only: the hands at the eye of the local player,
//      their clip by what is held and what was just done; every other player's body by its own pace; the local body hidden
// (g_hands_cast, above spell_keys: Q sets it, the hands' cast plays once)
namespace {
int child_named(int e, const char* name) {
    auto& ents = game::W_entities();
    for (int c = ents.first_child(e); c >= 0 && ents.is_object(c); c = ents.next_sibling(c))
        if (!std::strcmp(object_name(c), name)) return c;
    return -1;
}
// A HELD THING'S DRAWN PARTS (round 43's letter probe: the Letter of Appointment is two meshes, SM_Doc_LetterOfAppointment
// on the item and its part "-1" on a child "~1"; world_attach moves only the item's own drawn instance, so the sheet kept
// drawing at the sim's hold point, 0.80 m out, tilted, while the hands held the rest on SOCKET_Letter): the thing and
// every "~N" part child, each attached, offset and detached alike (the parts share the item's origin)
template <class F> void each_drawn_part(int e, F f) {
    if (e < 0) return;
    f(e);
    auto& ents = game::W_entities();
    for (int c = ents.first_child(e); c >= 0 && ents.is_object(c); c = ents.next_sibling(c))
        if (object_name(c)[0] == '~') f(c);
}
// EVERY HELD FORM GRIPPED (FP-14, the playtest 2026-12-13: a scroll stood on end between open palms; art fb51cb3c): the
// hold a thing takes, by its mesh -- 'd' duodecimo, 's' octavo, 'q' quarto (and a case), 'f' folio, 't' tablet, 'r' a
// scroll; 0 a sheet or nothing. The stack's bottom book picks the hold (docs/hands-spec.md)
// A THING THAT IS NO BOOK: art's row for its mesh, else its own word or its size (hold_kind); 0 a book, or while the hands lack that hold (it
// keeps the book's hold it always had, never left hanging in the air)
uint32_t g_holds = 0;                                        // the holds the hands have, a bit a HoldKind
HoldKind thing_hold(int e, const char* mesh) {
    const HoldRow* row = hold_stated(e) ? nullptr : hold_row(mesh);
    const int k = row && (row->kind || row->form) ? int(row->kind) : hold_kind(e);
    return k && (g_holds >> k & 1u) ? HoldKind(k) : HOLD_AUTO;
}
char hold_form(int e) {
    auto& comps = game::W_comps();
    static int f_mesh = -2;
    if (f_mesh == -2 && T.mesh >= 0) {
        f_mesh = -1;
        const bliss::ComponentTypeDef& td = comps.type(u32(T.mesh));
        for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, "mesh")) f_mesh = int(i);
    }
    if (T.mesh < 0 || f_mesh < 0 || e < 0 || !comps.has(u32(T.mesh), e)) return 0;
    const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, u32(f_mesh))));
    if (m) if (const HoldRow* row = hold_stated(e) ? nullptr : hold_row(m); row && row->form) return row->form;
    if (thing_hold(e, m)) return 0;                          // (no book, and the hands have its hold)
    if (!m || !std::strncmp(m, "SM_Doc_", 7)) return 0;
    if (std::strstr(m, "Scroll")) return 'r';
    if (std::strstr(m, "Duodecimo")) return 'd';
    if (std::strstr(m, "Folio")) return 'f';
    if (std::strstr(m, "Tablet")) return 't';
    if (std::strstr(m, "Quarto") || std::strstr(m, "Case") || !std::strncmp(m, "SM_Vol_X_", 9)) return 'q';   // (Reaction Mass's volumes: 300 mm)
    return 's';
}
// the socket each hold carries its stack on (one pointer per socket: the stand-ins compare them)
const char* hold_socket(char form, bool lone_scroll) {
    if (lone_scroll) return "SOCKET_Scroll";
    switch (form) {
    case 'd': return "SOCKET_Stack_D";
    case 'q': return "SOCKET_Stack_Q";
    case 'f': return "SOCKET_Stack_F";
    case 't': return "SOCKET_Stack_T";
    default: return "SOCKET_Stack";
    }
}
// A HELD THING'S SIZE, BY ITS MESH (art's held-item contract, 2026-11-30): SM_Vol_<Form>_<mm> is a book <mm> thick and its
// form's height tall (origin at the base centre); SM_Doc_* a sheet (origin at its centre).
// A BOOK'S SIZE IS ITS OWN BOX'S (item_box): the number in its mesh's name was read for its thickness, and one with none
// (SM_Book_CaseBox, 100 mm thick and 320 tall) was taken for an octavo of 28, so a stack of them stood inside itself
// A THING THAT IS NO BOOK is held by its own size and kind (logic/hold.h): `kind`, and where it sits on its socket
struct Held { float t, h; bool doc; bool across = false; HoldKind kind = HOLD_AUTO; Seat seat = {}; };   // across: its spine art reads upright turned about the stack's across
Held held_of(int e) {
    Held r{ 0.028f, 0.23f, false, false };
    auto& comps = game::W_comps();
    static int f_mesh = -2;
    if (f_mesh == -2 && T.mesh >= 0) {
        f_mesh = -1;
        const bliss::ComponentTypeDef& td = comps.type(u32(T.mesh));
        for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, "mesh")) f_mesh = int(i);
    }
    if (T.mesh < 0 || f_mesh < 0 || e < 0 || !comps.has(u32(T.mesh), e)) return r;
    const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, u32(f_mesh))));
    if (!m) return r;
    const HoldRow* row = hold_row(m);
    if (!std::strncmp(m, "SM_Doc_", 7) && !(row && row->form)) { r.doc = true; return r; }       // (its origin is its own middle)
    r.kind = thing_hold(e, m);
    if (r.kind) {
        r.doc = r.kind == HOLD_FLAT;
        ItemBox b;
        if (row && row->kind == r.kind) r.seat = row->seat;
        else if (item_box(e, &b)) r.seat = hold_seat(r.kind, 2.f * b.half.x.to_float_presentation_only(), 2.f * b.half.y.to_float_presentation_only(), 2.f * b.half.z.to_float_presentation_only());
        if (std::strncmp(m, "SM_Book_", 8) && std::strncmp(m, "SM_Vol_", 7)) return r;
        // (a thing drawn as a book -- a ledger on a book's mesh -- keeps a book's size below, as the shelves' table has it)
    }
    // WHICH TURN READS UPRIGHT: logic/spine_art.h's table, by the mesh and the AUTHORED material (MeshRenderer field 6: a
    // held cover swapped in at run time is the renderer's, not this field, so the turn stays its source's)
    {
        const char* mat = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, 6)));
        r.across = spine_turn(m, mat) == SPINE_ACROSS;
    }
    // (a thing from a room asleep has no body: its size from the shelves' own table, by the same mesh)
    ItemBox b;
    i32 tall = 0, deep = 0, thick = 0;
    if (!std::strncmp(m, "SM_Book_", 8) || !std::strncmp(m, "SM_Vol_", 7)) {
        if (item_box(e, &b)) {
            r.t = 2.f * b.half.x.to_float_presentation_only();
            r.h = 2.f * b.half.y.to_float_presentation_only();
        } else if (book_fit_size(e, &tall, &deep, &thick)) {
            r.t = float(thick) / 1000.f;
            r.h = float(tall) / 1000.f;
        }
    }
    return r;
}
}  // namespace
}  // namespace (the file's own: reading_layout_of is mm's, the hud asks it; re-layout, a684ae60's web link)

// set by the reader's page turn (mm_hud): read_turn plays once (hands_frame). mm's, not the file's own: mm_world.h's extern
// names it from mm_hud (round 43's gate on 26c00ded: in the anonymous namespace it had no definition to link)
bool g_hands_turn = false;
int g_hands_scene_gen = 0;

// THE HELD READING VIEW'S LAYOUT for a thing (art's cut-outs, reading_<form>.png): its form by its mesh (SM_Vol_<Form>_<mm>);
// a letter or any loose document (SM_Doc_*) is a single sheet of paper, reading_sheet (its back, reading_sheet_back, is
// mm_hud's as the page turns), but for the few documents that are bound; "" when it has no mesh to say
// A CLOSE LOOK (the director's playtest, 2026-12-23, Reaction Mass's pedestal note: "zoom the camera in when you inspect it, rather
// than picking up the note card"): a fixed thing (writing's `fixed`) read where it is opens no held page and no hands; the camera
// goes to it (close_look_camera). The thing read, or -1
int read_close_look(const PlayerState* p) {
    if (!p || p->reading < 0 || p->reading == p->held) return -1;
    const ItemState* it = state_of<ItemState>(T.item, p->reading);
    return it && it->cat >= 0 && catalog().items[it->cat].fixed ? p->reading : -1;
}
const char* reading_layout_of(int e) {
    auto& comps = game::W_comps();
    static int f_mesh = -2;
    if (f_mesh == -2 && T.mesh >= 0) {
        f_mesh = -1;
        const bliss::ComponentTypeDef& td = comps.type(u32(T.mesh));
        for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, "mesh")) f_mesh = int(i);
    }
    if (T.mesh < 0 || f_mesh < 0 || e < 0 || !comps.has(u32(T.mesh), e)) return "";
    const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, u32(f_mesh))));
    if (!m) return "";
    // (by the whole name, before the forms below: "The Ledger of Returns" is not a form's name that happens to match)
    static const struct { const char* mesh; const char* layout; } BOUND[] = {
        { "SM_Doc_TheLedgerOfReturns", "reading_ledger" }, { "SM_Doc_TheRecordOfTheEleventhWorld", "reading_ledger" },
        { "SM_Doc_TheRegisterBegun", "reading_quarto" }, { "SM_Doc_AChildsNotebookInGreen", "reading_octavo" },
        { "SM_Doc_TheCommissionersMinorityReport", "reading_octavo" } };
    for (const auto& b : BOUND) if (!std::strcmp(m, b.mesh)) return b.layout;
    if (!std::strncmp(m, "SM_Doc_", 7)) return "reading_sheet";
    if (const ItemState* it = state_of<ItemState>(T.item, e))      // a document with no art of its own (a card, a bundle's mesh)
        if (it->cat >= 0 && !std::strcmp(catalog().items[it->cat].kind, "document")) return "reading_sheet";
    static const struct { const char* mesh; const char* layout; } FORMS[] = {
        { "Duodecimo", "reading_duodecimo" }, { "Octavo", "reading_octavo" }, { "Quarto", "reading_quarto" },
        { "Folio", "reading_folio" }, { "Scroll", "reading_scroll" }, { "Tablet", "reading_tablet" }, { "Ledger", "reading_ledger" } };
    if (!std::strncmp(m, "SM_Vol_X_", 9)) return "reading_quarto";   // (Reaction Mass's volumes, 300 mm: the quarto's page)
    for (const auto& f : FORMS) if (std::strstr(m, f.mesh)) return f.layout;
    return "reading_octavo";
}

namespace {

// THE READ POSE BY THE BOOK'S WIDTH (art b6b67bae: one read_hold fits the octavo within 4 mm; the narrow forms float 3.5-4.7 cm
// outside the held book, the wide sink 3-6 cm under it): four clips by width. ON once art's glb carries them (the engine
// cannot say whether a mesh has a clip; a missing one would leave the hands still)
constexpr bool READ_CLIPS_BY_FORM = true;
const char* read_hold_clip(const char* layout) {
    if (!READ_CLIPS_BY_FORM || !layout) return "read_hold";
    if (!std::strcmp(layout, "reading_duodecimo") || !std::strcmp(layout, "reading_scroll") || !std::strcmp(layout, "reading_tablet") ||
        !std::strncmp(layout, "reading_sheet", 13))
        return "read_hold_narrow";
    if (!std::strcmp(layout, "reading_quarto") || !std::strcmp(layout, "reading_ledger")) return "read_hold_wide";
    if (!std::strcmp(layout, "reading_folio")) return "read_hold_folio";
    return "read_hold";                                                   // the octavo
}
// THE PAGE TURN (the lead, round 44: art made read_turn and a turn for each width, and the game played none): from and back
// to its width's hold, as hands-spec.md's clip table pairs them
const char* read_turn_clip(const char* layout) {
    const char* h = read_hold_clip(layout);
    if (!std::strcmp(h, "read_hold_narrow")) return "read_turn_narrow";
    if (!std::strcmp(h, "read_hold_wide")) return "read_turn_wide";
    if (!std::strcmp(h, "read_hold_folio")) return "read_turn_folio";
    return "read_turn";
}

// SHARP COVERS IN THE HAND (FP-12, design ruling 2026-12-13: held books only): a book in the hands -- and each stand-in under it --
// draws its own 1024 cover, art's cover_<id>_held (identified) or cover_<id>_held_unid, through world_mesh_material; set
// down or shelved, "" (its own again). A held material is swapped in only once it has streamed (never a plain frame), is
// asked for as the hands aim at a book, and a book with none published keeps its own. The engine's three calls come with
// bliss mm/material-prefetch 059a494 (fp-engine; native: published and ready are always true, so the native path swaps).
// MM_HELD_COVERS=0 builds without them
#ifndef MM_HELD_COVERS
#define MM_HELD_COVERS 1
#endif
bool held_cover_published(const char* name) {
#if MM_HELD_COVERS
    return game::world_material_published(name) != 0;
#else
    (void)name; return false;
#endif
}
bool held_cover_ready(const char* name) {
#if MM_HELD_COVERS
    return game::world_material_ready(name) != 0;
#else
    (void)name; return false;
#endif
}
void held_cover_prefetch(const char* name) {
#if MM_HELD_COVERS
    game::world_material_prefetch(name);
#else
    (void)name;
#endif
}
void held_cover_prefetch_end(const char* name) {           // (the aim moved off it, not taken: out of the wants now)
#if MM_HELD_COVERS
    game::world_material_prefetch_end(name);
#else
    (void)name;
#endif
}
// the held material this item would wear now ("" none): its own id, else (a painted display volume, "<book>.vN") its
// book's; _unid while a book that must be identified is not (`as_identified`: the name it would take once identified)
const char* held_cover_of(int item, bool as_identified = false) {
    static char buf[2][128];
    static int k = 0;
    char* out = buf[k++ & 1];
    out[0] = 0;
    const ItemState* it = state_of<ItemState>(T.item, item);
    if (!it || it->cat < 0) return out;
    const ItemDef& d = catalog().items[it->cat];
    if (!d.is_book || !d.id) return out;
    const bool unid = !as_identified && d.needs_identify && !(it->flags & IF_IDENTIFIED);
    char id[96];
    std::snprintf(id, sizeof(id), "%s", d.id);
    for (int pass = 0; pass < 2; ++pass) {
        std::snprintf(out, 128, "cover_%s_held%s", id, unid ? "_unid" : "");
        if (held_cover_published(out)) return out;
        char* v = std::strstr(id, ".v");                   // (a volume: its book's cover, when the book has one)
        if (!v) break;
        *v = 0;
    }
    // A VOLUME IN ITS BINDING (art, 2026-12-13: by BOOK id, each pointing at its work's image; one state -- a binding has
    // no unidentified look): bind_<book>_held, <book> the volume's id without its ".vN"
    if (std::strstr(d.id, ".v")) {
        std::snprintf(out, 128, "bind_%s_held", id);
        if (held_cover_published(out)) return out;
    }
    out[0] = 0;
    return out;
}
// one drawn entity's held material: set once streamed, "" when it should wear its own; `shown` remembers what is set
void held_cover_apply(int e, const char* want, std::string& shown) {
    if (e < 0) return;
    if (!*want) {
        if (!shown.empty()) { game::world_mesh_material(e, ""); shown.clear(); }
        return;
    }
    if (shown == want) return;
    held_cover_prefetch(want);
    if (!held_cover_ready(want)) return;                   // (its own until the sharp one has streamed: no plain frame)
    game::world_mesh_material(e, want);
    shown = want;
}

// THE SPINES TOWARD THE PLAYER, READING UPRIGHT (design ruling, 2026-12-13; fp-tests' e2e_hands: the spines faced the eye but the
// Short Keys' titles read upside down, the Register's upright). A book's spine is its local -Z and the stack sockets' +Z is
// toward the eye, so every book is turned to face it -- 180 degrees about the stack's up (+X), or, where its spine art runs
// the other way (Held::across: the plain covers, held_of), 180 degrees about the stack's across (+Y), front cover up. Each turn keeps the book
// where it was: about +X its height runs to -Y from its base (offset across +h/2), about +Y it runs to +Y (-h/2). A sheet
// (the letter under the books) lies flat on the stack: its face's normal is its own +Y, turned onto the stack's up
void seat_on_stack(int e, float under, const Held& hd, const float* off = nullptr) {     // off: up, left and toward the eye, m
    const float u = off ? off[0] : 0.f, l = off ? off[1] : 0.f, t = off ? off[2] : 0.f;
    if (hd.doc) game::world_attach_offset(e, under + 0.002f + u, l, t, 0, 0, -90);
    else if (hd.across) game::world_attach_offset(e, under + hd.t / 2 + u, -hd.h / 2 + l, t, 0, 180, 0);
    else game::world_attach_offset(e, under + hd.t / 2 + u, hd.h / 2 + l, t, 180, 0, 0);
}

const char* const HOLD_MARKS[HOLD_KINDS] = { "", "Keeper Hands Thin", "Keeper Hands Small", "Keeper Hands Fist", "", "Keeper Hands Wide" };
const char* const HOLD_SOCKETS[HOLD_KINDS] = { "", "SOCKET_Thin", "SOCKET_Small", "SOCKET_Fist", "SOCKET_Letter", "SOCKET_Wide" };
const char* const HOLD_CLIPS[HOLD_KINDS] = { "", "hold_thin", "hold_small", "hold_fist", "hold_letter", "hold_wide" };
char g_held_material[256] = "";                  // (e2e: "<the held material wanted>|<the one set>", mm_debug_held_material)

constexpr float TALL_SWING_M = 0.030f;           // taller than one case box by this: no reach that swings it (four thin books still reach)
constexpr float FLY_MS = 300.f;                  // ...and the book's own way onto the stack, or off it into its slot
constexpr float STACK_TOP_M = 0.100f;            // the tallest the hands hold a stack before it grows downward: one case box
float g_hands_drop = 0.f;                        // (tests: how far down they are, m)
void hands_frame(int pe, const PlayerState* p, const float* eye, float yaw, float pitch, float dt_ms) {
    static int hands = -2, stack_books[3] = { -1, -1, -1 }, stamp = -1;
    static bool contract = false;                 // art's held-item contract: zero rotation, each socket a book in place
    const int st = int(game::W_comps().instance_count(u32(T.player)));
    if (hands == -2 || st != stamp) {
        stamp = st;
        hands = find_object("Keeper Hands");
        contract = find_object("Keeper Hands Contract") >= 0;   // (authored only when the hands' mesh has SOCKET_Letter)
        g_holds = contract ? 1u << HOLD_FLAT : 0u;         // (the sheet's; the others where the scene build found their sockets)
        if (contract) for (int k : { HOLD_THIN, HOLD_SMALL, HOLD_FIST, HOLD_WIDE }) if (find_object(HOLD_MARKS[k]) >= 0) g_holds |= 1u << k;
        for (int k = 0; k < 3; ++k) {
            char nm[32];
            std::snprintf(nm, sizeof(nm), "Hand Stack Book %d", k + 1);
            stack_books[k] = find_object(nm);
        }
    }
    auto& comps = game::W_comps();
    // EVERY BODY: the local one hidden (its player sees the hands), the others walk, run, carry or stand
    static int last_clip[16] = {};
    static float last_x[16], last_z[16];
    static int carried[16] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    float my_speed = 0.f;                         // the local body's, for the hands' walk and sprint loops
    for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n && i < 16; ++i) {
        const int be = comps.instance_entity(u32(T.player), i);
        const PlayerState* bp = static_cast<const PlayerState*>(comps.instance_state(u32(T.player), i));
        const int body = child_named(be, "Body");
        if (body < 0 || !in_world(be)) continue;
        const bool mine = be == pe;
        game::world_mesh_shown(body, !mine);
        // ITS PACE FROM THE SIM, ONCE A TICK (fp-tests on 0b8df23ba: a keeper standing still played sprint_s -- the DRAWN position
        // per frame, at ~9 ms a frame, read a prediction's slide as metres a second; FP-10's footsteps had the same flaw):
        // the sim's place, measured each time the tick moves on; a jump of more than 1 m a tick (a portal, a load, a
        // teleport) is no walk
        static unsigned long long last_tick[16] = {};
        static float pace_of[16] = {};
        const unsigned long long tick = game::world_current_tick();
        if (tick != last_tick[i]) {
            const Vec3fp sp = world_pos(be);
            const float sx = float(fp_milli(sp.x)) / 1000.f, sz = float(fp_milli(sp.z)) / 1000.f;
            const float dx = sx - last_x[i], dz = sz - last_z[i], d = std::sqrt(dx * dx + dz * dz);
            const int hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 10;
            const float ticks = last_tick[i] && tick > last_tick[i] ? float(tick - last_tick[i]) : 1.f;
            pace_of[i] = (last_tick[i] && d < 1.f * ticks) ? d / (ticks / float(hz)) : 0.f;   // (a sprint is ~0.45 m a tick at 10 Hz)
            last_x[i] = sx; last_z[i] = sz; last_tick[i] = tick;
        }
        const float speed = pace_of[i];
        if (mine) my_speed = speed;
        const int clip = bp->reading >= 0 ? 5 : speed > 2.6f ? 3 : speed > 0.3f ? 2 : bp->held >= 0 ? 4 : 1;
        // THE BODY'S ONE-SHOTS (docs/simulacra-spec.md's clips; art-ui 2026-12-08): another player seen shelving plays
        // `shelve`, a curse taking hold of them `recoil`, Hoist or Sift beginning on them `cast`; the loop comes back after
        static float once_left[16] = {};
        static int place_seen[16] = {}, fit_was[16] = {}, spell_was[16] = {};
        static int bodies_gen = -1;
        if (bodies_gen != g_hands_scene_gen) {            // a load: adopt each body's state (bug 1, as the hands below)
            bodies_gen = g_hands_scene_gen;
            const LibraryState* lb0 = library();
            for (int j = 0; j < 16; ++j) { once_left[j] = 0.f; place_seen[j] = lb0 ? lb0->place_serial : 0; fit_was[j] = 1; spell_was[j] = 1; last_clip[j] = 0; }   // (its clip stopped with the old world)
        }
        if (!mine) {
            const LibraryState* lb = library();
            const char* once = nullptr;
            float once_ms = 0.f;
            const int spell_on = (bp->hoist > 0 || bp->sift > 0) ? 1 : 0;
            if (lb && lb->place_serial != place_seen[i] && lb->last_place_body == be) { once = "shelve"; once_ms = 36.f / 24.f * 1000.f; }
            else if (bp->fit && !fit_was[i]) { once = "recoil"; once_ms = 28.f / 24.f * 1000.f; }
            else if (spell_on && !spell_was[i]) { once = "cast"; once_ms = 30.f / 24.f * 1000.f; }
            if (lb) place_seen[i] = lb->place_serial;
            fit_was[i] = bp->fit ? 1 : 0;
            spell_was[i] = spell_on;
            if (once) { game::world_anim_play(body, once, false, 150); once_left[i] = once_ms; }
            else if (once_left[i] > 0.f) {
                once_left[i] -= dt_ms;
                if (once_left[i] <= 0.f) { once_left[i] = 0.f; last_clip[i] = 0; }   // (its loop plays again below)
            }
        }
        if (!mine && once_left[i] <= 0.f && clip != last_clip[i]) {
            static const char* const NAMES[] = { "", "idle", "walk", "sprint", "carry", "read" };
            game::world_anim_play(body, NAMES[clip], true, 180);
            last_clip[i] = clip;
        }
        // its held book at the waist (SOCKET_Carry); the local player's goes to the hands below
        const int want = (!mine && bp->held >= 0) ? bp->held : -1;
        if (carried[i] != want || (want >= 0 && game::world_attached_to(want) != body)) {   // (or let go of by a load: the same book, held before it and after)
            if (carried[i] >= 0 && game::world_attached_to(carried[i]) == body) each_drawn_part(carried[i], [](int x) { game::world_detach(x); });
            if (want >= 0) {
                const Held hd = held_of(want);
                each_drawn_part(want, [&](int x) {    // (its drawn parts with it: a letter is two meshes)
                    game::world_attach(x, body, "SOCKET_Carry");
                    if (contract) {               // the socket's frame is the book lying in place: half its thickness up, half its height across
                        if (hd.kind) game::world_attach_offset(x, hd.seat.x, hd.seat.y, hd.seat.z, hd.seat.rx, hd.seat.ry, hd.seat.rz);
                        else if (hd.doc) game::world_attach_offset(x, 0, 0, 0);
                        else seat_on_stack(x, 0.f, hd);   // (spines out, reading upright)
                    } else {
                        game::world_attach_offset(x, 0, 0, 0, 0, 0, 90);
                    }
                });
            }
            carried[i] = want;
        }
    }
    if (hands < 0) return;
    // THE HANDS AT THE EYE (authored in the camera's frame: forward -Z, up +Y): the view's yaw turned half round, its pitch
    const float a = yaw + 3.14159265f, b = -pitch;
    const float wy = std::cos(a / 2), yy = std::sin(a / 2), wx = std::cos(b / 2), xx = std::sin(b / 2);
    // A TALL STACK GROWS DOWNWARD (the director: the crosshair, the prompt and the slot aimed at are never behind it): its top
    // stays where one case box's is, below the crosshair, and the hands and all they hold go down by what it is taller --
    // along the view's own up, so it is the same looking level, down or up. Eased, so a book more or less is no jump
    static float drop = 0.f, drop_to = 0.f;
    static int drop_gen = -1;
    if (drop_gen != g_hands_scene_gen) { drop_gen = g_hands_scene_gen; drop = drop_to; }
    drop += (drop_to - drop) * (1.f - std::exp(-dt_ms / 110.f));
    if (std::fabs(drop_to - drop) < 0.0005f) drop = drop_to;
    g_hands_drop = drop;
    const float up[3] = { std::sin(b) * std::sin(a), std::cos(b), std::sin(b) * std::cos(a) };
    // (finer than a millimetre: this near the eye one is two or three pixels, and the hands shivered as the view turned)
    // THE STEP, WITH SOMETHING IN HAND (art's numbers: what the walk and sprint clips did to the wrists, whatever is held): a dip at each step
    // and a sway over two, faded in and out with the pace; none with reduced motion. Empty hands have clips of their own
    static float pace = 0.f, step_ms = 0.f, step_in = 0.f;
    float dip = drop, sway = 0.f;
    {
        const bool run = pace > 2.6f;
        const bool on = contract && p->held >= 0 && p->reading < 0 && pace > 0.3f && !game::world_reduced_motion();
        step_in += ((on ? 1.f : 0.f) - step_in) * (dt_ms >= 200.f ? 1.f : dt_ms / 200.f);
        step_ms = step_in > 0.01f ? std::fmod(step_ms + dt_ms / (run ? 333.f : 500.f), 4.f) : 0.f;      // (in steps)
        static float big = 0.f;
        big += ((run ? 1.f : 0.f) - big) * (dt_ms >= 200.f ? 1.f : dt_ms / 200.f);
        dip += step_in * (0.008f + 0.008f * big) * std::fabs(std::sin(3.14159265f * step_ms));
        sway = step_in * (0.004f + 0.002f * big) * std::sin(3.14159265f * step_ms / 2.f);
    }
    const float side[2] = { std::cos(a), -std::sin(a) };
    const float hands_at[3] = { eye[0] - up[0] * dip + side[0] * sway, eye[1] - up[1] * dip, eye[2] - up[2] * dip + side[1] * sway };
    const float hands_rot[4] = { wy * xx, yy * wx, -yy * xx, wy * wx };
    game::world_set_world_pose_frame(hands, hands_at, hands_rot);
    // what is held: the held book on SOCKET_Stack, on top of the stack's stand-ins
    int nstack = 0;
    int bottom = -1;
    for (int k = 0; k < MM_STACK_CAP; ++k)
        if (p->stack_items[k] >= 0) { ++nstack; if (bottom < 0) bottom = p->stack_items[k]; }
    if (bottom < 0) bottom = p->held;
    const int shown_stack = nstack < 3 ? nstack : 3;
    // THE HOLD BY THE BOTTOM BOOK'S FORM (FP-14, art fb51cb3c: hold_<d/s/q/f/t>N on SOCKET_Stack_<D/Q/F/T>, the octavo's on
    // SOCKET_Stack; a scroll alone hold_scroll on SOCKET_Scroll, which is the roll's own frame). A scroll under other books
    // takes the octavo's hold. A change of hold re-seats the stack (was the large hold, SOCKET_Stack_L, art 88e43abb)
    char form = hold_form(bottom);
    const bool lone_scroll = contract && form == 'r' && !nstack && p->held >= 0;
    if (form == 'r' || !form) form = 's';
    const char* stack_socket = contract ? hold_socket(form, lone_scroll) : "SOCKET_Stack";
    static const char* seated_socket = nullptr;
    const bool reseat = contract && stack_socket != seated_socket;
    seated_socket = stack_socket;
    // EACH STAND-IN SEATED WHERE IT IS SHOWN NOW (art, 2026-12-10, hands_3_hold_four: the bottom book of four sat 3-4 cm off
    // the others). The stand-ins were re-seated only on the frame the large hold flipped, and only those shown then: e2e_hands
    // held the Register (large) over the Short Key I, stand-in 1 went onto SOCKET_Stack_L, the Register was set down with
    // the stack empty (stand-in 1 hidden, still on _L), and when it showed again it was attached already -- on _L, with the
    // octavo's offset. Now each remembers the socket it is on and is seated again when that is not this frame's.
    // (Across the socket every book's middle is on the socket's line: its origin is its base centre and its offset -h/2 of
    // its own height -- the octavo stand-ins' -0.115, a held quarto's -0.15 -- so a mixed stack lines up as it is)
    // EACH STAND-IN WEARS THE BOOK IT STANDS FOR (the director's FP-8, fp-playtest-1 16/17: the stack under the held book was three
    // plain orange octavos, the floor's books bound and labelled): the stacked items are out of the world (IM_BAGGED, inactive,
    // not drawn), so stand-in k takes the look of the k-th of the top three -- its mesh, tint, material, variant, per-axis scale
    // and material regions (MeshRenderer 0-3, 6, 8-13; vis_scale stays 1000, the pet's Mouthful does the same, mm_pet.cpp) --
    // and sits on the ones under it by their own thickness and height (held_of), so a mixed stack lines up as it is.
    // MeshRenderer is presentation (not sim_hashed): the hands' own copy, nothing the sim reads
    int shown_item[3] = { -1, -1, -1 };
    {
        int n = 0, skip = nstack - shown_stack;                // (more than three: the top three show)
        for (int k = 0; k < MM_STACK_CAP && n < shown_stack; ++k) {
            if (p->stack_items[k] < 0) continue;
            if (skip > 0) { --skip; continue; }
            shown_item[n++] = p->stack_items[k];
        }
    }
    static const char* seated_sock[3] = { nullptr, nullptr, nullptr };
    float under = 0.f;                                     // the stack's thickness below stand-in k
    for (int k = 0; k < 3; ++k) {
        if (stack_books[k] < 0) continue;
        const int item = shown_item[k];
        // (a sheet under the books -- the letter -- lies flat: seat_on_stack. fp-engine on the 8460 build, boot_shelving.png:
        //  seated as a book, its flat mesh stood on edge through the stack as a bright sliver)
        const bool on = k < shown_stack && item >= 0;
        game::world_mesh_shown(stack_books[k], on);
        if (!on) continue;
        // (compared every frame, not cached by item: a load or a new scene brings the stand-ins back as authored)
        if (T.mesh >= 0 && comps.has(u32(T.mesh), item) && comps.has(u32(T.mesh), stack_books[k]))
            for (int f : { 0, 1, 2, 3, 6, 8, 9, 10, 11, 12, 13 }) {
                const i32 v = comps.get_field(u32(T.mesh), item, u32(f));
                if (comps.get_field(u32(T.mesh), stack_books[k], u32(f)) != v) comps.set_field(u32(T.mesh), stack_books[k], u32(f), v);
            }
        const Held hd = held_of(item);
        const bool moved = contract && seated_sock[k] != stack_socket;
        if (reseat || moved || game::world_attached_to(stack_books[k]) != hands) {
            game::world_attach(stack_books[k], hands, stack_socket);
            seated_sock[k] = stack_socket;
        }
        if (contract) {                                    // (a book's origin is its base centre, a sheet's its middle)
            seat_on_stack(stack_books[k], under, hd);   // (a book spine out and upright; a sheet flat)
        }
        else game::world_attach_offset(stack_books[k], 0, 0.032f * float(k), 0, 0, 180, 90);   // flat, the spine toward the eye
        under += hd.doc ? 0.004f : hd.t;                   // (a sheet under the books: the letter, a few mm)
    }
    const float stack_under = under;
    {   // (a page being read has its own pose, at the eye)
        const Held top = held_of(p->held);
        const float tall = stack_under + (p->held >= 0 && !top.doc && !lone_scroll && !top.kind ? top.t : 0.f);
        drop_to = contract && p->reading < 0 && tall > STACK_TOP_M ? tall - STACK_TOP_M : 0.f;
    }
    // THE CLIP: a one-shot when something was just done (picked up, bagged, thrown, shelved, cast), else the hold for what is
    // held, or its walk or sprint while moving (fp-arms 99dd1d19, docs/hands-spec.md). Read from what changed since the last
    // frame (the sim is untouched: this is the hands' own reading of it)
    static int held_was = -1, place_seen = -1, bag_was = 0, stack_was = 0, held_ticks_was = 0;
    static float fly_ms = 0.f, fly_from[3] = {}, out_ms = 0.f, out_from[3] = {};
    static int fly_item = -1, out_item = -1;
    static float one_shot_ms = 0.f, one_shot_t = 0.f;
    static const char* one_shot = nullptr;
    static int one_shot_item = -1;                 // (FP-17: the book a pickup one-shot carries)
    static char loop_now[32] = "";                 // (was 16: "read_hold_narrow" is 16 letters and came out "read_hold_narro", no clip)
    const LibraryState* lib = library();
    int bag_now = 0;
    for (int k = 0; k < MM_BAG_CAP; ++k) if (p->bag_items[k] >= 0) ++bag_now;
    // A WORLD JUST LOADED (the director's FP playtest, bug 1: Continue played the shelve on entering the game). What changed since the
    // last frame is read against this function's own memory, and a load (Continue, a restore) replaced the world under it: the
    // save's shelving count differed from the title's, a held book was "just picked up". The first frame of a scene adopts
    // what it holds and plays nothing
    static int hands_gen = -1;
    if (hands_gen != g_hands_scene_gen) {
        hands_gen = g_hands_scene_gen;
        held_was = p->held;
        held_ticks_was = p->held_ticks;
        bag_was = bag_now;
        stack_was = nstack;
        place_seen = lib ? lib->place_serial : -1;
        one_shot = nullptr;
        one_shot_ms = one_shot_t = 0.f;
        one_shot_item = -1;
        loop_now[0] = 0;
        g_hands_cast = g_hands_turn = false;
        fly_item = out_item = -1;
    }
    const char* once = nullptr;
    int once_frames = 0;
    if (p->held >= 0 && p->held != held_was && (held_was < 0 || nstack > stack_was)) {
        if (held_was < 0 && bag_now < bag_was) { once = "bag_out"; once_frames = 30; }     // out of the satchel at the right hip
        else {                                     // where it was taken from: the floor, a heap at the knee, or a shelf
            const ItemState* it = state_of<ItemState>(T.item, p->held);
            const float feet = float(fp_milli(world_pos(pe).y)), eye_h = p->eye_cur > 0 ? float(p->eye_cur) : 1600.f;
            const float rel = it ? (float(it->home_y) - feet) / eye_h : 0.f;
            if (rel > 0.45f) { once = "pickup_shelf"; once_frames = 36; }
            else if (rel > 0.15f) { once = "pickup_heap"; once_frames = 32; }
            else { once = "pickup_floor"; once_frames = 32; }
        }
    }
    if (held_was >= 0 && p->held < 0) {
        const ItemState* it = state_of<ItemState>(T.item, held_was);
        const ItemDef* d = it && it->cat >= 0 ? &catalog().items[it->cat] : nullptr;
        if (bag_now > bag_was) { once = "bag_in"; once_frames = 30; }
        else if (it && p->possess_t > 0 && it->glow > 0 && it->mode == IM_FALLING) { once = "throw"; once_frames = 34; }   // the possessed arm
        else if (d && d->curse >= 0 && catalog().curses[d->curse].kind == CK_FLEE && held_ticks_was >= T10(20)) {
            once = "recoil_flee"; once_frames = 36;                                   // it twisted free of the hands
        }
    }
    if (lib && place_seen >= 0 && lib->place_serial != place_seen && lib->last_place_body == pe) { once = "reach_shelve"; once_frames = 36; }
    if (g_hands_cast) { once = "cast_book"; once_frames = 26; g_hands_cast = false; }
    if (g_hands_turn) {                            // a page turned while reading: 30 frames, the page over at 15
        if (p->reading >= 0) { once = read_turn_clip(reading_layout_of(p->reading)); once_frames = 30; }
        g_hands_turn = false;
    }
    // A TALL STACK IS NOT SWUNG ABOUT (filmed with three case boxes: the pickup's and the shelving's reach carried the whole
    // stack up over the crosshair, tilted, and the reaching hand was off the screen): it keeps its hold, and eases to its
    // new height. A throw, a cast, a page and a book twisting free are still played
    // The book itself is drawn on its way: from where it lay onto the top of the stack, and from there into its slot
    const float fwd[3] = { -std::cos(b) * std::sin(a), std::sin(b), -std::cos(b) * std::cos(a) }, right[3] = { std::cos(a), 0.f, -std::sin(a) };
    float top_at[3];                                       // about where the top of the stack is drawn
    for (int k = 0; k < 3; ++k) top_at[k] = eye[k] + fwd[k] * 0.45f - up[k] * 0.16f;
    // (nor is a thing that is no book taken up with a book's moves: it goes straight to the hand, and from it)
    static bool thing_was = false;
    const bool things = (p->held >= 0 ? held_of(p->held).kind : HOLD_AUTO) != HOLD_AUTO || (p->held < 0 && thing_was);
    thing_was = p->held >= 0 && held_of(p->held).kind != HOLD_AUTO;
    if (once && (drop_to > TALL_SWING_M || drop > TALL_SWING_M || things)) {
        const bool from_bag = !std::strcmp(once, "bag_out"), taken = from_bag || !std::strncmp(once, "pickup_", 7), shelved = !std::strcmp(once, "reach_shelve");
        if (taken && p->held >= 0) {
            const ItemState* it = state_of<ItemState>(T.item, p->held);
            const float at[3] = { it ? float(it->home_x) / 1000.f : top_at[0], it ? float(it->home_y) / 1000.f : top_at[1], it ? float(it->home_z) / 1000.f : top_at[2] };
            float d2 = 0.f;
            for (int k = 0; k < 3; ++k) {                  // (the bag hangs at the right hip)
                fly_from[k] = from_bag ? right[k] * 0.35f - up[k] * 0.45f : at[k] - top_at[k];
                d2 += fly_from[k] * fly_from[k];
            }
            fly_item = d2 < 9.f ? p->held : -1;            // (called from afar by a spell: it is simply there)
            fly_ms = FLY_MS;
        }
        if (shelved && held_was >= 0) {
            out_item = held_was;
            out_ms = FLY_MS;
            for (int k = 0; k < 3; ++k) out_from[k] = top_at[k];
        }
        if (taken || shelved || !std::strcmp(once, "bag_in")) once = nullptr;
    }
    if (out_item >= 0) {                                   // into its slot: drawn from the stack to where it now stands
        const ItemState* it = state_of<ItemState>(T.item, out_item);
        out_ms -= dt_ms;
        if (out_ms <= 0.f || !it || it->mode != IM_SLOTTED) out_item = -1;
        else {
            const float t = 1.f - out_ms / FLY_MS, s = t * t * (3.f - 2.f * t);
            const Vec3fp w = world_pos(out_item);
            const float to[3] = { w.x.to_float_presentation_only(), w.y.to_float_presentation_only(), w.z.to_float_presentation_only() };
            const float* now = game::world_render_pos(out_item);
            game::world_render_nudge(out_item, out_from[0] + (to[0] - out_from[0]) * s - now[0], out_from[1] + (to[1] - out_from[1]) * s - now[1],
                                     out_from[2] + (to[2] - out_from[2]) * s - now[2]);
        }
    }
    float fly[3] = { 0.f, 0.f, 0.f };                      // the held book's way still to go: up, left, toward the eye
    if (fly_item >= 0) {
        fly_ms -= dt_ms;
        if (fly_ms <= 0.f || p->held != fly_item) fly_item = -1;
        else {
            const float t = 1.f - fly_ms / FLY_MS, s = 1.f - t * t * (3.f - 2.f * t);
            for (int k = 0; k < 3; ++k) { fly[0] += fly_from[k] * up[k] * s; fly[1] -= fly_from[k] * right[k] * s; fly[2] -= fly_from[k] * fwd[k] * s; }
        }
    }
    held_was = p->held;
    held_ticks_was = p->held_ticks;
    bag_was = bag_now;
    stack_was = nstack;
    if (lib) place_seen = lib->place_serial;
    // A PICKUP'S ONE-SHOT IS ITS BOOK'S (FP-17, fp-tests on fabadb038: a book shelved within pickup_shelf's 1.25 s left its
    // one-shot running, and its right-hand grip carried the NEXT book up from the stack). A pickup (or bag_out) one-shot ends
    // as soon as the hands hold anything else; presentation only: the hands' own memory, nothing the sim reads or saves
    if (!once && one_shot && p->held != one_shot_item &&
        (!std::strncmp(one_shot, "pickup_", 7) || !std::strcmp(one_shot, "bag_out"))) {
        one_shot = nullptr;
        one_shot_ms = 0.f;
        loop_now[0] = 0;
    }
    if (once) {
        game::world_anim_play(hands, once, false, 120);
        one_shot = once;
        one_shot_ms = float(once_frames) / 24.f * 1000.f;
        one_shot_t = 0.f;
        one_shot_item = p->held;
        loop_now[0] = 0;
    } else if (one_shot_ms > 0.f) {
        one_shot_ms -= dt_ms;
        one_shot_t += dt_ms;
        if (one_shot_ms <= 0.f) one_shot = nullptr;
    }
    // THE BOOK IN THE RIGHT HAND (SOCKET_Grip_R, on middle_02_R; zero offset, zero rotation: the book upright, the spine toward
    // the eye): a shelf pickup carries it there until its 'stack' at frame 30, a book from the satchel until 26; then onto the
    // stack. An event at frame f is f/24 s into the clip
    const float frame_now = one_shot_t * 24.f / 1000.f;
    const bool grip = contract && one_shot && p->held >= 0 &&
                      ((!std::strcmp(one_shot, "pickup_shelf") && frame_now < 30.f) || (!std::strcmp(one_shot, "bag_out") && frame_now < 26.f));
    static int in_hand = -1;
    static bool in_grip = false;
    static Held in_hand_dims{ 0.028f, 0.23f, false };
    const Held thing = held_of(p->held);
    const bool as_thing = p->held >= 0 && thing.kind != HOLD_AUTO;
    const int want = p->held >= 0 ? p->held : -1;
    static const char* in_sock = nullptr;
    const char* sock = as_thing ? HOLD_SOCKETS[thing.kind] : grip ? "SOCKET_Grip_R" : contract && thing.doc ? "SOCKET_Letter" : stack_socket;
    // (or let go of by a load, the same thing held before it and after: an attachment goes with the world it was made in)
    if (in_hand != want || reseat || in_grip != grip || (want >= 0 && in_sock != sock) || (want >= 0 && game::world_attached_to(want) != hands)) {
        if (in_hand >= 0 && game::world_attached_to(in_hand) == hands) each_drawn_part(in_hand, [](int x) { game::world_detach(x); });
        in_hand_dims = held_of(want);
        in_sock = sock;
        if (want >= 0) each_drawn_part(want, [&](int x) { game::world_attach(x, hands, sock); });
        in_hand = want;
        in_grip = grip;
    }
    if (want >= 0) {
        each_drawn_part(want, [&](int x) {
            if (!contract) game::world_attach_offset(x, 0, 0.032f * float(shown_stack), 0, 0, 180, 90);
            // (SPINE_TURN in the right hand too: SOCKET_Grip_R's frame is the book standing with its -Z away from the eye --
            //  art's rig assumed the spine there, as on the stack sockets -- so it is turned 180 degrees about its height, +Y)
            // (fp-tests on 1fb973529, hands_1b: under the half turn the front cover faced the eye at a slant; the quarter
            //  turn the other way brings the spine round to where the cover was)
            else if (in_hand_dims.kind) {                  // (on its way there: `fly` is up, left and toward the eye)
                const Seat& s = in_hand_dims.seat;
                const bool on_way = fly_item >= 0 && in_hand_dims.kind != HOLD_FLAT;
                game::world_attach_offset(x, s.x - (on_way ? fly[1] : 0.f), s.y + (on_way ? fly[0] : 0.f), s.z + (on_way ? fly[2] : 0.f), s.rx, s.ry, s.rz);
            }
            else if (grip && !in_hand_dims.doc) game::world_attach_offset(x, 0, 0, 0, 0, -90, 0);
            else if (grip || in_hand_dims.doc || lone_scroll) game::world_attach_offset(x, 0, 0, 0);   // (the roll's own frame)
            // THE SPINES TOWARD THE PLAYER (design ruling, 2026-12-13: "they're held with the spine facing away from you, so you can't
            // see which books are in the stack"): seat_on_stack, the held book as the stand-ins and SOCKET_Carry
            else seat_on_stack(x, stack_under, in_hand_dims, fly_item >= 0 ? fly : nullptr);
        });
    }
    // FP-12: the held book and the stand-ins wear their sharp covers; the one set down goes back to its own
    {
        static int held_e = -1;
        static std::string held_shown, stand_shown[3];
        static int covers_gen = -1;                        // (a load: every book is in its own cover again)
        if (covers_gen != g_hands_scene_gen) { covers_gen = g_hands_scene_gen; held_e = -1; held_shown.clear(); for (std::string& s : stand_shown) s.clear(); }
        if (held_e != want) { if (held_e >= 0 && !held_shown.empty()) game::world_mesh_material(held_e, ""); held_shown.clear(); held_e = want; }
        held_cover_apply(want, want >= 0 ? held_cover_of(want) : "", held_shown);
        std::snprintf(g_held_material, sizeof(g_held_material), "%s|%s", want >= 0 ? held_cover_of(want) : "", held_shown.c_str());
        // (a book that can be identified while held: its identified cover is asked for too, so the switch is never bare)
        if (want >= 0) { const char* idn = held_cover_of(want, true); if (*idn && held_shown != idn) held_cover_prefetch(idn); }
        for (int k = 0; k < 3; ++k) held_cover_apply(stack_books[k], k < shown_stack && shown_item[k] >= 0 ? held_cover_of(shown_item[k]) : "",
                                                     stand_shown[k]);
    }
    std::snprintf(g_hands_dbg, sizeof(g_hands_dbg), "hands %d, contract %d; held %d (a sheet %d) attached to %d on %s; one-shot %s, loop %s",
                  hands, int(contract), p->held, int(in_hand_dims.doc), want >= 0 ? game::world_attached_to(want) : -1,
                  want < 0 ? "-" : sock,
                  one_shot ? one_shot : "-", loop_now[0] ? loop_now : "-");
    // (the pace eased EVERY frame, a one-shot playing or not -- fp-tests on 604bcdc9f: frozen during a pickup, it came back
    //  from the value it had as the pickup began, a teleport's, and the first hold after it read as a sprint)
    // the speed eased over ~0.2 s, so a frame's jitter does not flick the loop
    pace += (my_speed - pace) * (dt_ms >= 200.f ? 1.f : dt_ms / 200.f);
    if (once || one_shot) return;
    char loop[32];
    const int total = (p->held >= 0 ? 1 : 0) + nstack;
    const int gait = pace > 2.6f ? 2 : pace > 0.3f ? 1 : 0;              // (the bodies' own thresholds, above)
    if (p->reading >= 0) std::snprintf(loop, sizeof(loop), "%s", read_hold_clip(reading_layout_of(p->reading)));
    else if (contract && in_hand_dims.doc && !nstack && total) std::snprintf(loop, sizeof(loop), "hold_letter");
    else if (as_thing) std::snprintf(loop, sizeof(loop), "%s", HOLD_CLIPS[thing.kind]);
    // (something held: its hold goes on while walking, so the grip never changes with the pace; the hands are moved for the step, above)
    else if (contract && gait && !total) std::snprintf(loop, sizeof(loop), "%s_empty", gait == 2 ? "sprint" : "walk");
    else if (!total) std::snprintf(loop, sizeof(loop), "idle_empty");
    else if (lone_scroll) std::snprintf(loop, sizeof(loop), "hold_scroll");
    else if (contract) std::snprintf(loop, sizeof(loop), "hold_%c%d", form, total < 4 ? total : 4);
    else std::snprintf(loop, sizeof(loop), "hold_s%d", total < 4 ? total : 4);
    if (std::strcmp(loop, loop_now)) {
        game::world_anim_play(hands, loop, true, 180);
        std::snprintf(loop_now, sizeof(loop_now), "%s", loop);
    }
    // (the hands' line again, now the loop is chosen -- fp-tests on b96ff1ed6: written only above it, a frame whose pickup
    //  one-shot had just ended read "loop -" though hold_s1 was set a few lines on; the eased pace beside it)
    std::snprintf(g_hands_dbg, sizeof(g_hands_dbg), "hands %d, contract %d; held %d (a sheet %d) attached to %d on %s; one-shot -, pace %.2f, loop %s",
                  hands, int(contract), p->held, int(in_hand_dims.doc), want >= 0 ? game::world_attached_to(want) : -1,
                  want < 0 ? "-" : sock, double(pace), loop_now[0] ? loop_now : "-");
}

// NO HANDS BEHIND A MENU (the Letter of Appointment stood over the Settings' lower rows): while a menu holds the screen the
// keeper's own hands, what they hold and the stack under it are not drawn. A page being read, the journal and the small
// cards are not menus (menu_holds_screen): there the hands stay. And THE OPEN PAGE IS THE HELD THING: while what the keeper
// holds is the thing being read, it is on the screen as the page, and the small one in the hands is not drawn (the letter
// stood beside its own sheet, the book lay under itself). Drawing only: they keep their pose and their place, so
// they come back as they were on the frame the menu goes; a held lamp still lights the room
// NO HANDS ON A SHEET, NONE ON A CLOSE LOOK (the director's playtest, 2026-12-23: the hands floated beside a note's card): a
// sheet is read as its page alone, the hands put away as for a menu; and a fixed thing looked at close (read_close_look) has none
bool hands_put_away(const PlayerState* p) {
    if (!p || p->reading < 0) return false;
    return !std::strncmp(reading_layout_of(p->reading), "reading_sheet", 13) || read_close_look(p) >= 0;
}
void hands_behind_menus(const PlayerState* p) {
    static int item = -1;                                  // the held thing not drawn now
    static bool hidden = false;
    const int hands = find_object("Keeper Hands");
    const bool hide = menu_holds_screen() || hands_put_away(p), page = p->held >= 0 && p->reading == p->held;
    if (hands < 0 || (!hide && !hidden && !page && item < 0)) { g_page_is_held = false; return; }
    auto& ents = game::W_entities();
    auto show = [&](int e, bool on) {
        if (e >= 0 && ents.is_object(e)) each_drawn_part(e, [on](int x) { game::world_mesh_shown(x, on); });
    };
    const int held = hide || page ? p->held : -1;
    if (item != held) { show(item, true); item = held; }   // (set down, the menu gone or the page closed: drawn again)
    show(held, false);
    g_page_is_held = page;
    if (!hide && !hidden) return;                          // (the hands themselves: only a menu hides them)
    show(hands, !hide);
    for (int c = ents.first_child(hands); c >= 0 && ents.is_object(c); c = ents.next_sibling(c)) show(c, !hide);
    if (hide)                                              // (shown, hands_frame says each frame which of them are)
        for (int k = 1; k <= 3; ++k) {
            char nm[32];
            std::snprintf(nm, sizeof(nm), "Hand Stack Book %d", k);
            show(find_object(nm), false);
        }
    hidden = hide;
    if (hide && std::strlen(g_hands_dbg) + 16 < sizeof(g_hands_dbg)) std::strcat(g_hands_dbg, "; not drawn");   // (the e2e's)
}

int g_row_held = -2, g_row_slot = -1, g_row_frames = 0, g_row_shown = -1;
// THE SHELF GLOW (the director's FP playtest FP-5/7, his call 2026-12-13: "Build the glow"): a warm light inside the compartment,
// in place of the row's brass outline, which showed one line from most heights and was cut off within 1.8 m. REUSABLE:
// a glow per key (SHELF_GLOW_HOME: the held book's home; game core's Mark Shelf takes its own key) over a set of slots,
// at their middle, half a book up from the board (a slot is a book's base on its board, at the row's depth), reaching
// `radius` metres. n = 0 turns the key's glow off. Presentation only (world_light_glow: the advanced lighting model)
constexpr float GLOW_R = 1.0f, GLOW_G = 0.70f, GLOW_B = 0.36f;   // candle amber, the HUD's accent warmed
constexpr float GLOW_INTENSITY = 2.4f;                            // (a reading lamp is 1.1-3.4 over 10-14 m: this over 0.7)
constexpr float GLOW_LIFT_M = 0.15f;
int g_glow_handle[SHELF_GLOW_KEYS] = { -1, -1, -1, -1 };
int g_glow_at[SHELF_GLOW_KEYS] = { -2, -2, -2, -2 };              // the first slot it was set for (a change re-places it)
float g_glow_gain[SHELF_GLOW_KEYS] = { 1, 1, 1, 1 };              // the strength it was last set at (x GLOW_INTENSITY)
void shelf_glow_at(int key, const int* slots, int n, float radius, float gain) {
    if (key < 0 || key >= SHELF_GLOW_KEYS) return;
    if (n <= 0 || !slots) {
        if (g_glow_handle[key] >= 0) game::world_light_glow_off(g_glow_handle[key]);
        g_glow_handle[key] = -1; g_glow_at[key] = -2;
        return;
    }
    if (gain < 0.1f) gain = 0.1f;
    if (g_glow_handle[key] >= 0 && g_glow_at[key] == slots[0] && std::fabs(gain - g_glow_gain[key]) < 0.08f * g_glow_gain[key])
        return;                                                     // (on, where it is, as strong: the slots do not move)
    float c[3] = { 0, 0, 0 };
    int m = 0;
    for (int k = 0; k < n; ++k) {
        if (slots[k] < 0 || !in_world(slots[k])) continue;
        const bliss::Transform& w = game::W_entities().world(slots[k]);
        const Vec3fp up = bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), milli_fp(UM(int(GLOW_LIFT_M * 1000.f))), fp::from_int(0) });
        c[0] += float(fp_milli(w.pos.x + up.x)) / 1000.f;
        c[1] += float(fp_milli(w.pos.y + up.y)) / 1000.f;
        c[2] += float(fp_milli(w.pos.z + up.z)) / 1000.f;
        ++m;
    }
    if (!m) { shelf_glow_at(key, nullptr, 0, 0.f, 1.f); return; }
    g_glow_handle[key] = game::world_light_glow(g_glow_handle[key], -1, c[0] / float(m), c[1] / float(m), c[2] / float(m),
                                                GLOW_R, GLOW_G, GLOW_B, GLOW_INTENSITY * gain, radius, 250);
    g_glow_at[key] = g_glow_handle[key] >= 0 ? slots[0] : -2;
    g_glow_gain[key] = gain;
}
void light_row(int held) {
    static int frame[9] = { -2, -2, -2, -2, -2, -2, -2, -2, -2 };
    static int stamp = -1;
    auto& comps = game::W_comps();
    const int st = int(comps.instance_count(u32(T.slot)));
    if (frame[0] == -2 || st != stamp) {                    // a scene (re)loaded: find the frames again (to keep them hidden)
        stamp = st;
        for (int k = 0; k < 9; ++k) {
            char nm[32];
            std::snprintf(nm, sizeof(nm), "Shelf Row Frame %c", ROW_FORMS[k]);
            frame[k] = find_object(nm);
        }
        for (int& h : g_glow_handle) h = -1;                // (a load: the light list's glows went with the old world)
        for (int& a : g_glow_at) a = -2;
    }
    if (held != g_row_held || ++g_row_frames >= 30) {      // its place, again when it changes (or twice a second)
        g_row_held = held;
        g_row_frames = 0;
        g_row_slot = held >= 0 ? shelf_home_slot(held) : -1;
    }
    // the home in this room glows, at any distance (a home in another room: nothing here, the edge hint points)
    const bool here = g_row_slot >= 0 && in_world(g_row_slot) && same_room(g_row_slot, local_player());
    // STRONGER WITH DISTANCE (fp-tests' glow shots, e6014477: clear at 1 m, lost among the lamp-lit cases at 4 m; design ruling: "visible
    // at any distance"): 1x within 1.2 m, rising with the distance to 3.5x (and a longer reach) by about 4 m
    float gain = 1.f;
    if (here) {
        const int me = local_player();
        if (me >= 0) {
            const Vec3fp d = world_pos(g_row_slot) - world_pos(me);
            const float dx = float(fp_milli(d.x)) / 1000.f, dy = float(fp_milli(d.y)) / 1000.f, dz = float(fp_milli(d.z)) / 1000.f;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            gain = dist <= 1.2f ? 1.f : std::fmin(3.5f, dist / 1.2f);
        }
        shelf_glow_at(SHELF_GLOW_HOME, &g_row_slot, 1, 0.7f + 0.15f * (gain - 1.f), gain);
    } else shelf_glow_at(SHELF_GLOW_HOME, nullptr, 0, 0.f, 1.f);
    for (int k = 0; k < 9; ++k)
        if (frame[k] >= 0) game::world_mesh_shown(frame[k], false);   // (the outline is retired: the glow speaks)
    // UP CLOSE THE MARKER SPEAKS (the lead, 2026-11-28): within 1.8 m the pale book stands in the home slot itself, as before;
    // farther, the glow alone (g_row_shown: the home is shown by the glow, -1 the marker may take over)
    bool near_row = false;
    if (here) {
        const int me = local_player();
        if (me >= 0) {                                  // (the sim's positions: a slot is a bare object, drawn by nothing)
            const Vec3fp d = world_pos(g_row_slot) - world_pos(me);
            const float dx = float(fp_milli(d.x)) / 1000.f, dz = float(fp_milli(d.z)) / 1000.f;
            near_row = dx * dx + dz * dz < 1.8f * 1.8f;
        }
    }
    g_row_shown = here && !near_row && g_glow_handle[SHELF_GLOW_HOME] >= 0 ? g_row_slot : -1;
}

// MARK SHELF'S OUTLINE (design ruling, 2026-12-13): while the local keeper has a shelf marked (PlayerState.mark_slot), each book whose
// home is on that shelf (or its whole bookcase: PlayerState.mark_what), and is not home -- loose, or on any slot but its own -- stands
// outlined in gold
// when it is within the spell's reach of the keeper, straight-line from the keeper's body, feet to eye (4.5 ft; 7.5 ft
// and 15 ft with the upgrades -- each half again on the playtest's "it kicks in at about 2 ft"; the whole room with the
// major). Measured to the nearest point of that segment, so a book anywhere from the floor to eye height gets the whole
// reach across the floor, and only one above the eye loses some to height. PRESENTATION: a bright line
// round the book's edges (world_outline_set), steady -- it was a warm tint, which barely showed on a floor book.
// The books are found once a mark is set (the house's home pass, cached), and again every few seconds
// ON EASY THROUGH EVERYTHING (the director's ruling): a book of the marked shelf shows its whole outline through walls,
// furniture and the books on it; on Normal and Hard only what is in view. The house's own difficulty says which (the host's,
// in co-op), so it follows a Continue or a new run by itself; the reach and the same-room rule are the same on all
int g_mark_glow_n = 0;                            // (tests: books glowing this frame, mm_debug_mark_glow)
void mark_glow_frame(int pe, const PlayerState* p) {
    static std::vector<int> books, lit;
    static int for_slot = -2, frames = 0;
    static bool for_case = false;
    auto& comps = game::W_comps();
    const int mark = p && p->mark_slot >= 0 && state_of<SlotState>(T.slot, p->mark_slot) ? p->mark_slot : -1;
    const bool whole_case = p && p->mark_what == MARK_CASE;   // every shelf of the marked bookcase
    if (mark != for_slot || whole_case != for_case || ++frames >= 180) {
        for_slot = mark;
        for_case = whole_case;
        frames = 0;
        books.clear();
        if (mark >= 0 && T.item >= 0)
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (it->cat < 0 || !catalog().items[it->cat].is_book) continue;
                const int e = comps.instance_entity(u32(T.item), i);
                const int home = shelf_home_slot(e);
                if (home < 0) continue;
                if (whole_case ? same_bookcase(home, mark) : same_shelf_row(home, mark))
                    books.push_back(e);
            }
    }
    float reach = 0.f;
    bool room = false;
    if (mark >= 0) {
        const SpellBook& b = catalog().spellbook;
        const int si = b.find_spell_hash(fact_hash("mark"));
        if (si >= 0) {
            SpellView sv = spell_view(const_cast<PlayerState*>(p));
            const SpellParams pr = spells_params(b.spells[si], sv);
            reach = float(pr.count) / 1000.f;
            room = pr.major != 0;
        }
    }
    std::vector<int> now;
    if (mark >= 0 && pe >= 0) {
        const Vec3fp me = world_pos(pe);
        const float eye_h = p->eye_cur > 0 ? float(p->eye_cur) / 1000.f : 1.6f;   // (milli, as fp_milli's: the same units)
        for (int e : books) {
            const ItemState* it = state_of<ItemState>(T.item, e);
            if (!it || it->mode == IM_HELD || it->mode == IM_BAGGED || !in_world(e)) continue;
            if (it->mode == IM_SLOTTED && it->slot >= 0 && shelf_home_slot(e) == it->slot) continue;   // home already
            if (!same_room(e, pe)) continue;
            if (!room) {                                   // straight-line, to the nearest point of the body (feet to eye)
                const Vec3fp d = world_pos(e) - me;
                const float dx = float(fp_milli(d.x)) / 1000.f, dz = float(fp_milli(d.z)) / 1000.f;
                float dy = float(fp_milli(d.y)) / 1000.f;
                dy = dy < 0.f ? dy : dy > eye_h ? dy - eye_h : 0.f;
                if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
            }
            now.push_back(e);
        }
    }
    // set as a book comes into reach, and again if the engine has let it go (a load, a new run: a new world has nothing
    // outlined); cleared as it leaves. The outline is its own line round the book: the hover's and the hint's tints are theirs
    for (int x : lit) if (std::find(now.begin(), now.end(), x) == now.end()) game::world_outline_clear(x);
    static int as_set = 0;
    const int flags = difficulty_now() == DIFF_EASY ? game::OUTLINE_THROUGH : 0;
    for (int x : now) if (flags != as_set || !game::world_outlined(x)) game::world_outline_set(x, 1.f, 0.8f, 0.2f, 1.f, 3.f, flags);
    as_set = flags;
    lit.swap(now);
    g_mark_glow_n = int(lit.size());
}

void set_highlight(int e) {
    if (e == L.highlighted) return;
    auto& comps = game::W_comps();
    auto restore = [&](int x, bool hi) {
        if (x < 0 || T.mesh < 0 || !comps.has(u32(T.mesh), x)) return;
        const int r = comps.get_field(u32(T.mesh), x, 1), g = comps.get_field(u32(T.mesh), x, 2),
                  b = comps.get_field(u32(T.mesh), x, 3);
        if (hi) game::world_mesh_tint(x, r * 3 / 2 + 150 > 2000 ? 2000 : r * 3 / 2 + 150,
                                      g * 3 / 2 + 150 > 2000 ? 2000 : g * 3 / 2 + 150, b * 3 / 2 + 100 > 2000 ? 2000 : b * 3 / 2 + 100);
        else game::world_mesh_tint(x, r, g, b);
    };
    restore(L.highlighted, false);
    restore(e, true);
    L.highlighted = e;
}

// ---- save / load (the engine's serialization; the game names the slot) ----
// (sized to the save: late-join's soak, 2026-12-04: the re-cut house's saves are 11-14 MB after 5 min of play, three times
//  the old fixed 4 MB, and quick_load said "No quick save yet." and loaded nothing; project.json's save_kb allows 96 MB.
//  Kept between frames: world_deserialize is performed frames later)
std::vector<unsigned char> g_load_buf;
// A LOAD THAT DID NOT TAKE IS SAID (shell-gaps, engine 8e64e46: soak A's quick load never built its scene, the clock ran
// on, and the save was laid over the played-on world): the load is a request performed frames later; watched until the
// engine says how it went, a refusal shows, so no one plays on in a world they think was loaded
int g_load_watch = 0;
// THE TITLE'S NEW GAME PLUS, FROM THE SAVE (the public-build review): the row once opened on a
// browser pref (mm.finished) and began NG+ from the house behind the title; now it loads the quick save and, once that
// has landed, begins NG+ from it only if its run has finished (an ending tried, a Turning, the run's end)
bool g_ngplus_after_load = false;
// THE TITLE STAYS UP UNTIL THE SAVE IS THERE (Continue pressed within half a second of a fresh page's title: the title went at
// once, and for a second or so the player saw a bare wall and the clock of a house not begun). 0 no load asked from the
// title; 1 asked: the title holds, the row pressed saying so, and takes no press; 2 landed (New Game: begun, with nothing to
// load): it holds until all of the room is there to draw, whichever way the keeper turns (world_regions_ready: its meshes and
// their first textures), or until the wait is given up (logic/title_hold.h). A load that fails leaves the title up, with the
// reason
int g_title_loading = 0;
int g_title_loading_row = 0;                     // the row that says so: the one pressed
TitleHold g_title_hold;
const char* g_title_failed = nullptr;             // why the last one asked did not load, in a word or two: on the Continue row until another is asked
// THE HOUSE BEHIND THE TITLE IS THE SAVE (Save and quit has just gone to the title, and nothing has been loaded since): Continue
// shows it at once, as it always has, and loads the save under it; there is nothing to wait for
bool g_behind_is_save = false;
// nullptr: saved; else why not, in a sentence (said on the HUD here, and in the shell's message: page_hook)
// `quiet`: no "Saved." (the autosave after a silent puzzle: its note would tell the player that something happened)
const char* quick_save(bool quiet = false) {
    static char why[160];
    auto no = [&](const char* w) { std::snprintf(why, sizeof(why), "%s", w); message(MSG_WARN, "%s", why); return static_cast<const char*>(why); };
    // the save is the host's (GDD §4.9): a joiner's world is a copy, and the engine refuses its writes
    if (!net_is_host()) return no("Only the librarian keeps the save.");
    // A FORMER JOINER'S PAGE (the multiplayer session's check of the autosave): its host has left, so it is "host" again, but the
    // world is still the librarian's and the engine refuses its writes until it builds one of its own (world_net_foreign_world)
    if (game::world_net_foreign_world()) return no("This house was the librarian's: it can't be saved here.");
    const int n = game::world_serialize();
    char err[160];
    std::snprintf(err, sizeof(err), "Could not save: %s", n > 0 ? "the browser refused to write it." : game::world_serial_error());
    if (n <= 0 || !game::world_file_write("mm/quick.sav", game::world_serialized(), n)) return no(err);
    {   // THE SAVE'S VERSION beside it (logic/save_version.h): quick_load reads it before it loads anything
        char v[12];
        const int vn = std::snprintf(v, sizeof(v), "%d", MM_SAVE_VERSION);
        game::world_file_write("mm/quick.ver", reinterpret_cast<const unsigned char*>(v), vn);
    }
    const char* scene = game::world_scene_id(0);
    game::world_file_write("mm/quick.scene", reinterpret_cast<const unsigned char*>(scene), int(std::strlen(scene)));
    {   // the keeper's own book: their notes, what they have seen and come across (logic/keepers_book.h)
        const std::string book = journal_pack();
        game::world_file_write("mm/quick.book", reinterpret_cast<const unsigned char*>(book.data()), int(book.size()));
    }
    {   // the title's Continue row reads it: "Day N · Season"
        const ClockNow cn = clock_now_world();
        char note[48];
        std::snprintf(note, sizeof(note), "%d|%s", int(cn.day + 1), season_name(cn.season));
        game::world_persist_set("mm.save_note", note);
    }
    game::world_persist_flush();
    if (!quiet) message(MSG_INFO, "Saved.");
    ++g_saves_made;
    return nullptr;
}
std::string quick_book_read() {                                // "" a save from before there was one
    const int n = game::world_file_size("mm/quick.book");
    std::string b(size_t(n > 0 ? n : 0), 0);
    return n > 0 && game::world_file_read("mm/quick.book", reinterpret_cast<unsigned char*>(&b[0]), n) == n ? b : std::string();
}
int quick_save_read(const unsigned char** data) {
    const int n = game::world_file_size("mm/quick.sav");
    if (n <= 0) return 0;
    g_load_buf.assign(size_t(n), 0);
    const int got = game::world_file_read("mm/quick.sav", g_load_buf.data(), n);
    if (data) *data = g_load_buf.data();
    return got == n ? n : 0;
}
// the quick save's version (mm/quick.ver; 0: none, as every save before version 2) and, when this build will not load it,
// the sentence the player is told (nullptr: it loads)
int quick_save_version() {
    unsigned char v[12] = {};
    const int n = game::world_file_size("mm/quick.ver");
    if (n <= 0 || n > int(sizeof(v))) return 0;
    return save_version_of(v, game::world_file_read("mm/quick.ver", v, n));
}
const char* quick_load_refusal() {
    if (game::world_file_size("mm/quick.sav") <= 0) return "No quick save yet.";
    if (const char* no = save_version_refusal(quick_save_version())) return no;
    // A SAVE THIS BUILD CANNOT READ IS REFUSED BEFORE ANYTHING CHANGES (game core, 2026-12-08): the title's Continue closed
    // the title and only then found the bytes unreadable, leaving the player in a house they had not chosen. The engine's
    // check touches nothing; the bytes are read once here and kept for quick_load
    const int n = quick_save_read(nullptr);
    if (n <= 0 || !game::world_deserialize_check(g_load_buf.data(), n))
        return "This save can't be read by this version of the game. Start a new game.";
    return nullptr;
}
void quick_load() {
    // (an older save loads and is migrated after, mm_save_compat.cpp; only a newer one, or unreadable bytes, is refused)
    if (const char* no = quick_load_refusal()) { message(MSG_WARN, "%s", no); return; }
    const int n = quick_save_read(nullptr);
    if (n <= 0) { message(MSG_WARN, "No quick save yet."); return; }
    char scene[96] = {};
    game::world_file_read("mm/quick.scene", reinterpret_cast<unsigned char*>(scene), int(sizeof(scene) - 1));
    if (!game::world_deserialize_check(g_load_buf.data(), n)) { message(MSG_WARN, "That save cannot be read: %s", game::world_serial_error()); return; }
    replay_stop_recording();                                  // the run's recorded world is gone
    // (an empty mm/quick.scene: the scene the save itself was made in; without a fresh build the engine refuses the bytes)
    if (!scene[0]) std::snprintf(scene, sizeof(scene), "%s", game::world_serial_scene(g_load_buf.data(), n, 0));
    if (scene[0]) game::world_scene_go(scene);
    game::world_deserialize(g_load_buf.data(), n);
    g_load_watch = 600;                                       // its outcome, frames later (mm_frame)
    L.synced = false;
}

// ---- SAVE EXPORT AND IMPORT (game core, 2026-12-08; First Playable): the quick save as a file the player keeps ----
// Export saves now (the quick save, as Save and quit does), wraps it with its version, scene and title note
// (logic/save_version.h save_pack_header) in the engine's export slot and, once that is on storage, downloads it as
// "manuscript-mastery-day-N.bsave". Import asks the browser for a file (from the key or row's press: a browser opens its
// picker only right after one), and a file of this game becomes the quick save -- the one it replaces kept beside it as
// mm/before-import.* -- and is loaded at once, as Continue would. An older or newer save, or bytes this build cannot read,
// are refused with the quick save's own sentences, and nothing changes.
constexpr const char* EXPORT_SLOT = "export";
constexpr const char* IMPORT_SLOT = "import";
int g_export_wait = 0;                                        // frames left to watch the export slot's write
bool g_import_wait = false;                                   // the browser's file picker is up
char g_export_name[64] = "";
void save_export(bool save_now) {
    if (!net_is_host()) { message(MSG_WARN, "Only the librarian keeps the save."); return; }
    if (g_export_wait > 0) return;                             // one at a time
    if (save_now && quick_save()) return;                      // (from the title: the save as kept, not the title's house; refused, it has said why: never the older one exported as if it were this)
    const int n = quick_save_read(nullptr);
    if (n <= 0) { message(MSG_WARN, "Could not export: no save yet."); return; }
    char scene[96] = {}, note[48] = {};
    game::world_file_read("mm/quick.scene", reinterpret_cast<unsigned char*>(scene), int(sizeof(scene) - 1));
    game::world_persist_get("mm.save_note", note, int(sizeof(note)));
    char head[256];
    const int hn = save_pack_header(head, int(sizeof(head)), MM_SAVE_VERSION, scene, note);
    if (hn <= 0) { message(MSG_WARN, "Could not export the save."); return; }
    std::string headed(head, size_t(hn));
    KeepersBook::into_header(headed, quick_book_read());
    std::vector<unsigned char> file(headed.begin(), headed.end());
    file.insert(file.end(), g_load_buf.begin(), g_load_buf.begin() + n);
    int day = 0;                                               // the save's own day, from its title note ("N|Season")
    for (const char* c = note; *c >= '0' && *c <= '9'; ++c) day = day * 10 + (*c - '0');
    if (day > 0) std::snprintf(g_export_name, sizeof(g_export_name), "manuscript-mastery-day-%d", day);
    else std::snprintf(g_export_name, sizeof(g_export_name), "manuscript-mastery");
    char label[64];
    std::snprintf(label, sizeof(label), "Exported \xC2\xB7 Day %d", day);
    if (!game::world_save_write(EXPORT_SLOT, file.data(), int(file.size()), label)) {
        message(MSG_WARN, "Could not export: %s", game::world_save_error(EXPORT_SLOT));
        return;
    }
    g_export_wait = 1800;                                     // up to ~30 s for the browser's storage
}
void save_import() {
    if (!net_is_host()) { message(MSG_WARN, "Only the librarian keeps the save."); return; }
    if (g_import_wait) return;
    game::world_save_import(IMPORT_SLOT);
    g_import_wait = true;
    message(MSG_INFO, "Choose a saved game (.bsave).");
}
// the file an import brought, checked and made the quick save; nullptr when it took, else the sentence the player is told
const char* import_take() {
    const int n = game::world_save_size(IMPORT_SLOT);
    if (n <= 0) return "That file holds no save.";
    std::vector<unsigned char> f(size_t(n), 0);
    if (game::world_save_read(IMPORT_SLOT, f.data(), n) != n) return "That file could not be read.";
    int ver = 0;
    char scene[96], note[48];
    const int at = save_unpack(f.data(), n, &ver, scene, int(sizeof(scene)), note, int(sizeof(note)));
    if (at < 0 || at >= n) return "That file is not a Manuscript Mastery save.";
    if (const char* no = save_version_refusal(ver)) return no;
    if (!game::world_deserialize_check(f.data() + at, n - at))
        return "This save can't be read by this version of the game. Start a new game.";
    {   // the quick save it replaces, kept beside it
        const int qn = game::world_file_size("mm/quick.sav");
        if (qn > 0) {
            std::vector<unsigned char> q(size_t(qn), 0);
            if (game::world_file_read("mm/quick.sav", q.data(), qn) == qn) game::world_file_write("mm/before-import.sav", q.data(), qn);
            unsigned char small[128] = {};
            const int vn = game::world_file_read("mm/quick.ver", small, int(sizeof(small)));
            if (vn > 0) game::world_file_write("mm/before-import.ver", small, vn);
            const int sn = game::world_file_read("mm/quick.scene", small, int(sizeof(small)));
            if (sn > 0) game::world_file_write("mm/before-import.scene", small, sn);
            const std::string old = quick_book_read();
            game::world_file_write("mm/before-import.book", reinterpret_cast<const unsigned char*>(old.data()), int(old.size()));
        }
    }
    game::world_file_write("mm/quick.sav", f.data() + at, n - at);
    char v[12];
    const int vn = std::snprintf(v, sizeof(v), "%d", ver);
    game::world_file_write("mm/quick.ver", reinterpret_cast<const unsigned char*>(v), vn);
    game::world_file_write("mm/quick.scene", reinterpret_cast<const unsigned char*>(scene), int(std::strlen(scene)));
    const std::string book = KeepersBook::from_header(f.data(), at);
    game::world_file_write("mm/quick.book", reinterpret_cast<const unsigned char*>(book.data()), int(book.size()));
    if (note[0]) game::world_persist_set("mm.save_note", note);
    game::world_persist_flush();
    return nullptr;
}
// the export's write and the import's picker, watched each frame; true when an import has just become the quick save
bool save_transfer_frame() {
    if (g_export_wait > 0) {
        const int st = game::world_save_status(EXPORT_SLOT);
        if (st == 2) {
            g_export_wait = 0;
            if (game::world_save_export(EXPORT_SLOT, g_export_name))
                message(MSG_INFO, "Exported: %s.bsave, in your downloads.", g_export_name);
            else message(MSG_WARN, "Could not export: %s", game::world_save_error(EXPORT_SLOT));
        } else if (st < 0) {
            g_export_wait = 0;
            message(MSG_WARN, "Could not export: %s", game::world_save_error(EXPORT_SLOT));
        } else if (--g_export_wait == 0) message(MSG_WARN, "Export failed: storage did not answer.");
    }
    if (!g_import_wait) return false;
    const int st = game::world_save_import_status();
    if (st == 0) return false;
    g_import_wait = false;
    if (st == -2) { message(MSG_INFO, "No file chosen."); return false; }
    if (st < 0) { message(MSG_WARN, "That file can't be imported: %s", game::world_save_import_error()); return false; }
    if (const char* no = import_take()) { message(MSG_WARN, "%s", no); return false; }
    message(MSG_INFO, "Imported. Loading it\xE2\x80\xA6");
    return true;
}

// ---- runs: a new run, and NG+ (GDD §4.13) ----
// A run's SEED is chosen here, by presentation, and enters the sim as a command — so the run is
// still a pure function of seed + inputs. NG+ rebuilds the world from its scenes and brings the
// carried knowledge, abilities and bag in as commands (OP_CARRY), which every peer applies.
struct PendingRun {
    bool active = false;
    bool ngplus = false;
    bool set_seed = false;
    int seed = 0;
    int epoch = -1;
    int32_t known[MM_KNOWN_CAP], journal[MM_JOURNAL_CAP], parts[MM_PART_CAP], spells[MM_SPELL_CAP],
        upgrades[MM_UPGRADE_CAP], bag_slots;
    int32_t turned = 0;          // begun at a Turning: the ending's hash (1 none), carried in as OP_CARRY 7 (the bridge)
    int32_t pet = 0;             // Novel awake: its kind + 1 (0 asleep), carried in as OP_CARRY 10 (design ruling, 2026-11-28)
    // REMEMBERED CALL NUMBERS (GDD §4.13): every work catalogued (shelved in its place) or identified (read) this
    // playthrough, as a bitmap over the catalogue's own indices (the same data on every peer); OP_CARRY 9 marks the new
    // turn's copies identified, 64 works a command, so their call numbers show whole from the start. (It was a command
    // per three ids: past ~6100 works that met the engine's 2048 pending commands a frame, and was capped at 4096)
    u32 catalogued[Catalog::ITEM_CAP / 32];
};
PendingRun g_run;
int g_scene_epoch = 0;

constexpr double TURNING_BEAT_MS = 9000.0;           // the Turning's held moment before the next turn (the beat's card)
void request_run(bool ngplus, double now_ms, bool set_seed = false) {
    const LibraryState* lib = library();
    const PlayerState* ex = state_of<PlayerState>(T.player, body_for_slot(0));
    if (!lib || !ex || !net_is_host()) return;
    g_run.active = true;
    g_run.ngplus = ngplus;
    if (!ngplus) journal_unpack("");                         // (a new keeper's book is blank; a New Game Plus keeps it)
    g_run.set_seed = set_seed;
    // a set seed is the category's published one; a random seed is any number (recorded, not re-derived)
    g_run.seed = set_seed ? int(catalog().run_set_seed) : int(u32(now_ms * 1000.0) * 2654435761u | 1u);
    g_run.epoch = g_scene_epoch;
    replay_arm_record();                                      // the run's scene load starts its replay
    // NG+ carries the EXEMPLAR's knowledge, spells and bag (each body has its own; fair copies have collated)
    std::memcpy(g_run.known, ex->known, sizeof(g_run.known));
    std::memcpy(g_run.journal, ex->journal, sizeof(g_run.journal));
    std::memcpy(g_run.parts, ex->parts, sizeof(g_run.parts));
    std::memcpy(g_run.spells, ex->spells, sizeof(g_run.spells));
    std::memcpy(g_run.upgrades, ex->upgrades, sizeof(g_run.upgrades));
    g_run.bag_slots = ex->bag_slots;
    g_run.turned = lib->turning ? (lib->ending ? lib->ending : 1) : 0;
    {   // NOVEL CARRIES INTO NG+ (design ruling, 2026-11-28): awake, its kind; its tree is the keeper's spells and upgrades
        const int cat = pet_entity();
        const PetState* ps = cat >= 0 ? state_of<PetState>(T.pet, cat) : nullptr;
        g_run.pet = ps && ps->mode != PM_STUFFED ? ps->species + 1 : 0;
    }
    std::memset(g_run.catalogued, 0, sizeof(g_run.catalogued));
    if (ngplus) {
        auto& comps = game::W_comps();
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->cat >= 0 && it->cat < Catalog::ITEM_CAP && (it->flags & (IF_IDENTIFIED | IF_SHELVE_CLAIMED)) &&
                catalog().items[it->cat].has_call)
                g_run.catalogued[it->cat >> 5] |= 1u << (it->cat & 31);
        }
    }
    game::world_scene_go(game::world_scene_id(0));               // the library as built
}

// tests (mm_slice follows the Turning into NG+): what the host has asked for, and setting it aside
}  // namespace

void quick_save_now() { quick_save(); }
// THE 5 AND 9 KEYS, wherever they are pressed (the input frame calls these over the pause card, a menu or a book as in play)
void quick_save_key() {
    const bool on_title = g_title == 1 || g_title_card || g_title_credits;
    if (on_title) message(MSG_WARN, "Nothing to save.\nContinue keeps your last save.");
    else if (library() && library()->turning) message(MSG_WARN, "Not while the house turns: save after.");
    else quick_save();                                     // (it says "Saved.", or why not)
}
void quick_load_key() {
    const bool on_title = g_title == 1 || g_title_card || g_title_credits;
    if (!dev_mode()) message(MSG_WARN, on_title ? "Continue loads your save." : "Your save is loaded from the title: Continue.");
    else if (on_title) message(MSG_WARN, "Continue loads your save.");
    else quick_load();
}
const char* hands_debug_line() { return g_hands_dbg; }
int quick_save_bytes(const unsigned char** data) { return quick_save_read(data); }
int quick_save_version_now() { return quick_save_version(); }
const char* quick_load_refused() { return quick_load_refusal(); }
int row_frame_shown() { return g_row_shown; }
// THE SHELF GLOW, FOR THE REST OF THE GAME (mm_world.h; game core's Mark Shelf): the one above is the file's own (its
// anonymous namespace), so this is the mm:: one the header names
void shelf_glow(int key, const int* slots, int n, float radius, float gain) { shelf_glow_at(key, slots, n, radius, gain); }
int row_frame_kind(int slot) { Vec3fp l{}; return row_frame_at(slot, &l, nullptr); }
int spell_pick_serial() { return g_spell_pick_serial; }   // (mm_hud.cpp: N pressed, the spell line flashes)
bool run_ngplus_pending() { return g_run.active && g_run.ngplus; }
bool run_finished(const LibraryState* lb) { return lb && (lb->run_end || lb->turned || lb->ending); }
void title_ngplus_arm() { g_ngplus_after_load = true; }
bool title_ngplus_choose() {
    if (const char* no = quick_load_refusal()) { message(MSG_WARN, "%s", no); return false; }
    title_ngplus_arm();
    quick_load();
    return true;
}
int title_ngplus_landed(double now_ms) {
    if (!g_ngplus_after_load) return -1;
    g_ngplus_after_load = false;
    if (run_finished(library())) { request_run(true, now_ms); metrics::visit("ngplus"); return 1; }
    say(MSG_INFO, "endings.ngplus.after_ending", "New Game Plus opens after an ending.");
    return 0;
}
bool run_pending_carries_exemplar() {
    const PlayerState* ex = state_of<PlayerState>(T.player, body_for_slot(0));
    return g_run.active && ex && !std::memcmp(g_run.known, ex->known, sizeof(g_run.known)) &&
           !std::memcmp(g_run.journal, ex->journal, sizeof(g_run.journal)) && !std::memcmp(g_run.parts, ex->parts, sizeof(g_run.parts)) &&
           !std::memcmp(g_run.spells, ex->spells, sizeof(g_run.spells)) && !std::memcmp(g_run.upgrades, ex->upgrades, sizeof(g_run.upgrades)) &&
           g_run.bag_slots == ex->bag_slots;
}
int run_pending_turned() { return g_run.active ? g_run.turned : 0; }
void run_pending_drop() { g_run.active = false; }
namespace {

void send_run(int pe) {
    const LibraryState* lib = library();
    if (!g_run.active || g_run.epoch == g_scene_epoch || !lib || !lib->started) return;
    game::world_cmd_game(OP_NEW_RUN, pe, g_run.seed, (g_run.ngplus ? 1 : 0) | (g_run.set_seed ? 2 : 0), 0, 0);
    if (g_run.ngplus) {
        auto send_set = [&](int what, const int32_t* set, int cap) {
            int buf[3], n = 0;
            for (int i = 0; i < cap; ++i) {
                if (!set[i]) continue;
                buf[n++] = set[i];
                if (n == 3) { game::world_cmd_game(OP_CARRY, pe, what, buf[0], buf[1], buf[2]); n = 0; }
            }
            if (n) game::world_cmd_game(OP_CARRY, pe, what, buf[0], n > 1 ? buf[1] : 0, n > 2 ? buf[2] : 0);
        };
        send_set(0, g_run.known, MM_KNOWN_CAP);
        send_set(1, g_run.journal, MM_JOURNAL_CAP);
        send_set(2, g_run.parts, MM_PART_CAP);
        send_set(3, g_run.spells, MM_SPELL_CAP);
        send_set(4, g_run.upgrades, MM_UPGRADE_CAP);
        if (g_run.bag_slots) game::world_cmd_game(OP_CARRY, pe, 6, g_run.bag_slots, 0, 0);
        if (g_run.turned) game::world_cmd_game(OP_CARRY, pe, 7, g_run.turned, 0, 0);
        if (g_run.pet) game::world_cmd_game(OP_CARRY, pe, 10, g_run.pet, 0, 0);
        for (int w = 0; w < Catalog::ITEM_CAP / 32; w += 2)
            if (g_run.catalogued[w] | g_run.catalogued[w + 1])
                game::world_cmd_game(OP_CARRY, pe, 9, w, i32(g_run.catalogued[w]), i32(g_run.catalogued[w + 1]));
    }
    g_run.active = false;
}

// ---- LOCAL PREDICTION (presentation only, 2026-12-02; design ruling: "Build prediction") ---------------------------------
// The sim moves the local body when its intent runs: the next tick solo, the input delay later in a session (3
// ticks, 100 ms), and the drawn body is then blended a tick behind. So the view answered a key 70-170 ms late.
// Here the local player's body is PREDICTED: from the sim's body at the tick the world is at, the ticks still in
// flight are run again with this peer's own intents (the ones already sent, at the ticks they will apply), by the
// same rules player_motion uses (speed, crouch, sprint, the curse's speed, move_character's collision and
// ground), and the frame's part of the next tick is added with the input held now. That is where the sim will put
// the body, shown now. Reconciled every frame from the newest tick: a difference that appears when a tick lands
// (a wall the sim met differently, a shove) is carried as an offset that fades over PRED_FADE_MS; more than a
// metre (a teleport, a portal, a load) is taken at once. Nothing here writes sim state: move_character_vy keeps
// its fall speed in a local, and the offset only moves the camera and what is drawn riding the body
// (world_render_nudge). Off when project.json "predict_local" is false, while possessed (the body is driven), or
// in the editor; remote players stay interpolated.
namespace {
struct PredIntent { unsigned long long apply; int packed; u32 yaw; };
constexpr int PRED_HIST = 32;
PredIntent g_pred_hist[PRED_HIST];
int g_pred_n = 0;
constexpr float PRED_FADE_MS = 100.f, PRED_SNAP_M = 1.f;
struct PredView { bool on = false, have = false; float shown[3] = {}, raw_prev[3] = {}, offset[3] = {}, next_prev[3] = {}; unsigned long long tick = 0; int travels = -1; };
PredView g_pred;
// stats for tests (mm_pred_stat): corrections and their sizes, frames predicted
double g_pred_corr_n = 0, g_pred_corr_sum = 0, g_pred_corr_max = 0, g_pred_frames = 0, g_pred_snaps = 0, g_pred_last[4] = { 0, 0, 0, 0 };
}
// an intent this peer just sent: it runs from the tick after the world's, plus the session's input delay
static void pred_note_intent(int packed, u32 yaw) {
    const unsigned long long apply = game::world_current_tick() + 1 + (unsigned long long)game::world_net_input_delay();
    if (g_pred_n == PRED_HIST) { std::memmove(g_pred_hist, g_pred_hist + 1, sizeof(PredIntent) * (PRED_HIST - 1)); --g_pred_n; }
    g_pred_hist[g_pred_n++] = PredIntent{ apply, packed, yaw };
}
// one tick of player_motion's walk for intent (packed, yaw) from `at` (fall speed in *vy); `p` gives the speeds
static Vec3fp pred_step(const PlayerState* p, int packed, u32 yaw, Vec3fp at, i32* vy, int hz) {
    int f = 0, s = 0; bool cr = false;
    unpack_intent(packed, &f, &s, &cr);
    const bool sprinting = intent_sprint(packed) && !cr;
    if (f == 0 && s == 0)                                  // a still body has the ground under it checked too, as in player_motion
        return physics().move_character_vy(at, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(0) }, milli_fp(p->radius), vy);
    const Vec3fp fwd = { bliss::fp_sin(yaw), fp::from_int(0), bliss::fp_cos(yaw) };
    Vec3fp dir = fwd * milli_fp(f * 1000) + right_of(yaw) * milli_fp(s * 1000);
    dir = bliss::fp_normalize(dir);
    const i64 base = cr ? p->crouch_speed : sprinting ? i64(p->walk_speed) * 1800 / 1000 : p->walk_speed;
    const i64 speed = base * p->speed_milli / 1000;
    const fp step = fp::from_ratio(speed, 1000 * i64(hz));
    return physics().move_character_vy(at, dir * step, milli_fp(p->radius), vy);
}
// the predicted body position (true), or false: prediction is off or does not apply now
static bool pred_body(int pe, const PlayerState* p, int now_packed, u32 now_yaw, float out[3], float base[3], float nxt[3]) {
    if (!game::world_predict_local() || (p->fit && !p->gentle) || p->levitate > 0) return false;
    const int hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 30;
    const unsigned long long T = game::world_current_tick();
    const unsigned long long D = (unsigned long long)game::world_net_input_delay();
    // the intents the sim has seen are gone from the history
    int keep = 0;
    while (keep < g_pred_n - 1 && g_pred_hist[keep + 1].apply <= T) ++keep;
    if (keep > 0) { std::memmove(g_pred_hist, g_pred_hist + keep, sizeof(PredIntent) * size_t(g_pred_n - keep)); g_pred_n -= keep; }
    // the intent running at tick k: the newest sent for k or before, else what the sim has now
    const int sim_packed = pack_intent(p->move_f / 1000, p->move_s / 1000, p->crouched != 0, p->sprinting != 0);
    auto intent_at = [&](unsigned long long k, int* packed, u32* yaw) {
        *packed = sim_packed; *yaw = u32(p->yaw);
        for (int i = 0; i < g_pred_n; ++i) if (g_pred_hist[i].apply <= k) { *packed = g_pred_hist[i].packed; *yaw = g_pred_hist[i].yaw; }
    };
    Vec3fp at = world_pos(pe);
    i32 vy = p->vy;
    for (unsigned long long k = T + 1; k <= T + D; ++k) {    // the ticks in flight (a session's input delay)
        int pk; u32 yw; intent_at(k, &pk, &yw);
        at = pred_step(p, pk, yw, at, &vy, hz);
    }
    // ...and this frame's part of the next one, with the input held now
    const Vec3fp next = pred_step(p, now_packed, now_yaw, at, &vy, hz);
    const float a = game::world_interp_alpha();
    out[0] = (at.x + (next.x - at.x) * fp::from_ratio(i64(a * 4096.f), 4096)).to_float_presentation_only();
    out[1] = (at.y + (next.y - at.y) * fp::from_ratio(i64(a * 4096.f), 4096)).to_float_presentation_only();
    out[2] = (at.z + (next.z - at.z) * fp::from_ratio(i64(a * 4096.f), 4096)).to_float_presentation_only();
    base[0] = at.x.to_float_presentation_only(); base[1] = at.y.to_float_presentation_only(); base[2] = at.z.to_float_presentation_only();
    nxt[0] = next.x.to_float_presentation_only(); nxt[1] = next.y.to_float_presentation_only(); nxt[2] = next.z.to_float_presentation_only();
    return true;
}
// the body position to draw this frame: predicted and reconciled, or the interpolated one; nudges what rides it
static void pred_frame(int pe, PlayerState* p, int now_packed, u32 now_yaw, float dt_ms, const float* interp, float out[3]) {
    float raw[3], base[3], nxt[3];
    if (!pred_body(pe, p, now_packed, now_yaw, raw, base, nxt)) {
        g_pred.have = false;
        out[0] = interp[0]; out[1] = interp[1]; out[2] = interp[2];
        return;
    }
    ++g_pred_frames;
    const unsigned long long tick = game::world_current_tick();
    const bool travelled = g_pred.travels >= 0 && p->travels != g_pred.travels;
    g_pred.travels = p->travels;
    if (!g_pred.have || travelled) {
        for (int k = 0; k < 3; ++k) { g_pred.offset[k] = 0; g_pred.raw_prev[k] = raw[k]; }
    } else if (tick == g_pred.tick + 1) {
        // a tick landed: the last frame's prediction FOR the tick now at the base (it was that frame's next) against
        // the base now. Equal when the prediction was right (walls included: both met the same wall); the difference
        // is what the sim did that this peer did not foresee (a shove, a door, a body in the way)
        float err2 = 0, e[3];
        for (int k = 0; k < 3; ++k) { e[k] = g_pred.next_prev[k] - base[k]; err2 += e[k] * e[k]; }
        const float err = std::sqrt(err2);
        if (err > PRED_SNAP_M) { for (int k = 0; k < 3; ++k) g_pred.offset[k] = 0; ++g_pred_snaps; }
        else if (err > 0.002f) {
            for (int k = 0; k < 3; ++k) g_pred.offset[k] += e[k];
            ++g_pred_corr_n; g_pred_corr_sum += err; if (err > g_pred_corr_max) g_pred_corr_max = err;
            g_pred_last[0] = e[0]; g_pred_last[1] = e[1]; g_pred_last[2] = e[2]; g_pred_last[3] = game::world_interp_alpha();
        }
    }
    const float fade = std::exp(-dt_ms / PRED_FADE_MS);
    for (int k = 0; k < 3; ++k) {
        g_pred.offset[k] *= fade;
        out[k] = raw[k] + g_pred.offset[k];
        g_pred.raw_prev[k] = raw[k];
        g_pred.next_prev[k] = nxt[k];
        g_pred.shown[k] = out[k];
    }
    g_pred.tick = tick; g_pred.have = true;
    // what rides the body is drawn moved with it: the book in hand and the stack under it
    const float nd[3] = { out[0] - interp[0], out[1] - interp[1], out[2] - interp[2] };
    game::world_render_nudge(pe, nd[0], nd[1], nd[2]);
    if (p->held >= 0) game::world_render_nudge(p->held, nd[0], nd[1], nd[2]);
    for (int k = 0; k < MM_STACK_CAP; ++k) if (p->stack_items[k] >= 0) game::world_render_nudge(p->stack_items[k], nd[0], nd[1], nd[2]);
}

// the loose thing in an open container (open_container: the hopper, the Glass Case) nearest the line of sight, -1 none;
// holding, a book to stack on a book
static int container_item(int hopper, const float* eye, const float* fwd, int held) {
    auto& comps = game::W_comps();
    if (hopper < 0 || T.item < 0 || (held >= 0 && !stacks_in_hands(held))) return -1;
    const bliss::Transform& w = game::W_entities().world(hopper);
    int best = -1;
    float best_d = 1e9f;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (e == held || !lies_free(e, it) || !in_world(e) || (held >= 0 && !(it->cat >= 0 && catalog().items[it->cat].is_book))) continue;
        const Vec3fp l = bliss::q_rotate(bliss::q_conjugate(w.rot), world_pos(e) - w.pos);          // (the hopper 0.75 by 0.55 and 0.85 deep, the case no larger)
        if (bliss::fp_abs(l.x) > milli_fp(UM(375)) || bliss::fp_abs(l.z) > milli_fp(UM(275)) || l.y < fp::from_int(0) || l.y > milli_fp(UM(1000))) continue;
        const float* o = game::world_render_pos(e);
        const float dx = o[0] - eye[0], dy = o[1] - eye[1], dz = o[2] - eye[2], t = dx * fwd[0] + dy * fwd[1] + dz * fwd[2];
        const float d = dx * dx + dy * dy + dz * dz - t * t;
        if (d < best_d) { best_d = d; best = e; }
    }
    return best;
}

// A PUZZLE'S OBJECT THAT IS ONLY A PLACE (a bare sill, an empty peg, a stage's middle): nothing of it meets the hands' ray, and a
// place for a thing is aimed at only with a thing in hand, so its words were never seen. The one whose place the line of
// sight passes within its reach of (`prompt_within`, else a hand's breadth), no farther than what the ray met, -1 none
static int place_looked_at(const float* eye, const float* fwd, float reach_m, float met_m) {
    struct Place { int e; float r; };
    static std::vector<Place> places;
    static int of = -1;
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    if (of != g_scene_epoch) {
        of = g_scene_epoch;
        places.clear();
        const Catalog& cat = catalog();
        for (int i = 0; i < cat.puzzle_count; ++i) {
            const PuzzleDef& z = cat.puzzles[i];
            if (z.tier == TIER_SILENT || z.prompt_object < 0 || !z.prompt[0]) continue;
            const int e = find_object(cat.names.at(z.prompt_object));
            if (e < 0 || state_of<UseState>(T.use, e) || state_of<DoorState>(T.door, e) || state_of<LampState>(T.lamp, e) || state_of<ItemState>(T.item, e)) continue;
            bool solid = T.collider >= 0 && comps.has(u32(T.collider), e);
            for (int c = ents.first_child(e); c >= 0 && ents.is_object(c) && !solid; c = ents.next_sibling(c)) solid = T.collider >= 0 && comps.has(u32(T.collider), c);
            if (!solid) places.push_back({ e, z.prompt_within > 0 ? float(UM(z.prompt_within)) / 1000.f : 0.35f * float(UNITS_PER_METRE) });
        }
    }
    const float far_ = met_m > 0.f && met_m < reach_m ? met_m : reach_m;
    int best = -1;
    float best_d = 1e9f;
    for (const Place& q : places) {
        if (!in_world(q.e)) continue;
        const float* o = game::world_render_pos(q.e);
        const float d[3] = { o[0] - eye[0], o[1] - eye[1], o[2] - eye[2] };
        float t = d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2];
        if (t < 0.f) continue;
        if (t > far_) t = far_;                               // (the end of the look: what it met, or an arm's length)
        const float off = std::sqrt((d[0] - fwd[0] * t) * (d[0] - fwd[0] * t) + (d[1] - fwd[1] * t) * (d[1] - fwd[1] * t) + (d[2] - fwd[2] * t) * (d[2] - fwd[2] * t));
        if (off <= q.r && off < best_d) { best_d = off; best = q.e; }
    }
    return best;
}

// The engine's player frame hook (bliss/game/player.h PlayerFrameHook): dt is in SECONDS. The look
// takes seconds; the fade and the hold-to-drop count milliseconds (dt_ms).
// THE AUTOSAVE (the director, 2026-12-26, correcting "saves only when asked"): the quick save, as the player's own, is made
//   1. when the keeper goes from one room to another (at most once in AUTOSAVE_GAP_MS: a quick run through three rooms saves
//      once, at the end of the gap, in the room it ended in);
//   2. when the upgrade tree closes after a step was bought;
//   3. at Save and quit (the pause card's own save, as before);
//   4. at a milestone: an objective done, a room's 25/50/75/100 % reached, a room opened, a puzzle solved. A milestone always saves.
// Never on the title, in the Turning, in a replay, while a load or a new run is under way, nor on a joiner's page (the host keeps
// the save). Still never as the tab closes or reloads, nor after a lost device or an error, and no recovery slot (2026-12-15)
namespace {
constexpr double AUTOSAVE_GAP_MS = 20000.0;
// A HOUSE JUST TAKEN UP SETTLES FIRST (fp-tests, e2e_save_asked on 827f134f: Continue, and the save changed by itself 6 s later):
// after a load, a new game or anything else that stopped it, the room and the milestones are only looked at for this long of play,
// never acted on -- the keeper set down in the saved room, a room's restoration counted again, are no move and no milestone
constexpr double AUTOSAVE_SETTLE_MS = 4000.0;
struct Autosave {
    bool on = true, pending = false, forced = false, tree_was_open = false;
    int room = -1, bought_at_open = 0, saves = 0;
    long long sig = -1, quiet_sig = -1;    // the milestones as they stood (-1: not yet looked at); the silent puzzles apart
    bool quiet = false;                    // only a silent puzzle moved: the save says nothing
    double clock_ms = 0.0, next_ok_ms = 0.0, settled_at_ms = -1.0;
    unsigned long long tick = 0;                  // the sim's tick last frame: a jump (a world loaded under it) settles again      // (the frames' own time, dt summed: the gap is play time, not the wall's)
} g_as;
// (`silent`: the silent puzzles only -- solved, they save as any milestone does, but with no "Saved.": a silent puzzle says nothing,
//  and the note would be a word about it; test_world's silent lamp puzzle on fdca4439)
long long milestone_sig(bool silent) {
    const Catalog& cat = catalog();
    long long s = 0;
    if (!silent) {
        s = objective_serial();
        for (int i = 0; i < cat.room_count; ++i)
            if (const RoomState* r = room_state_idx(i)) s = s * 31 + (r->unlocked ? 17 : 0) + __builtin_popcount(unsigned(r->milestones));
    }
    if (const LibraryState* lib = library())
        for (int i = 0; i < cat.puzzle_count; ++i)
            if ((cat.puzzles[i].tier == TIER_SILENT) == silent) s += (u32(lib->solved_bits[i >> 5]) >> (i & 31) & 1u) ? (i + 1) * 7919LL : 0;
    return s;
}
void autosave_frame(float dt_ms, int pe) {
    g_as.clock_ms += double(dt_ms);
    const double now_ms = g_as.clock_ms;
    {
        const unsigned long long t = game::world_current_tick();
        if (t < g_as.tick || t > g_as.tick + 64) g_as.settled_at_ms = -1.0;     // (a load: the world's tick is the save's)
        g_as.tick = t;
    }
    const LibraryState* lib = library();
    const bool can = g_as.on && g_title != 1 && !g_title_loading && lib && lib->started && !lib->turning && g_load_watch <= 0 &&
                     !replay_playing() && !g_run.active && net_is_host() && !game::world_net_foreign_world() && pe >= 0;
    if (!can) {                                    // (what changes while it may not save is not saved later: it is looked at afresh)
        g_as.pending = g_as.forced = false;
        g_as.room = -1;
        g_as.sig = g_as.quiet_sig = -1;
        g_as.tree_was_open = g_upgrade_open;
        g_as.bought_at_open = g_upgrades_bought;
        g_as.settled_at_ms = -1.0;
        return;
    }
    if (g_as.settled_at_ms < 0.0) { g_as.settled_at_ms = now_ms + AUTOSAVE_SETTLE_MS; g_as.pending = g_as.forced = false; }
    if (now_ms < g_as.settled_at_ms) {                 // (settling: only looked at)
        g_as.room = room_idx_at(world_pos(pe));
        g_as.sig = milestone_sig(false);
        g_as.quiet_sig = milestone_sig(true);
        g_as.tree_was_open = g_upgrade_open;
        g_as.bought_at_open = g_upgrades_bought;
        g_as.pending = g_as.forced = false;
        return;
    }
    const int r = room_idx_at(world_pos(pe));
    if (r >= 0) { if (g_as.room >= 0 && r != g_as.room) g_as.pending = true; g_as.room = r; }
    const long long sig = milestone_sig(false), qsig = milestone_sig(true);
    const bool loud = g_as.sig != -1 && sig != g_as.sig, hush = g_as.quiet_sig != -1 && qsig != g_as.quiet_sig;
    if (loud || hush) { g_as.quiet = !g_as.forced && !g_as.pending && !loud; g_as.forced = true; }
    g_as.sig = sig;
    g_as.quiet_sig = qsig;
    if (g_upgrade_open && !g_as.tree_was_open) g_as.bought_at_open = g_upgrades_bought;
    if (!g_upgrade_open && g_as.tree_was_open && g_upgrades_bought != g_as.bought_at_open) g_as.forced = true;
    g_as.tree_was_open = g_upgrade_open;
    if (!(g_as.forced || (g_as.pending && now_ms >= g_as.next_ok_ms))) return;
    g_as.pending = g_as.forced = false;
    g_as.next_ok_ms = now_ms + AUTOSAVE_GAP_MS;
    const bool quiet = g_as.quiet;
    g_as.quiet = false;
    if (!quick_save(quiet)) ++g_as.saves;          // ("Saved.", quietly -- or nothing after a silent puzzle; or why not, once)
}
}  // namespace
bool mm_frame(double now_ms, float dt) {
    const float dt_ms = dt * 1000.f;
    // (the house a load builds again has its title hidden, as authored: up again in the same frame, so nothing shows between)
    {   // (once for each house built, not every frame: a field set is a layout done again)
        static int shown_for = -1;
        if (g_title != 1 || !g_title_loading) shown_for = -1;
        else if (shown_for != int(g_scene_epoch)) if (const int root = find_object("Title"); root >= 0) { game::world_ui_set(root, bliss::UIF_VISIBLE, 1.f); shown_for = int(g_scene_epoch); }
    }
    if (g_load_watch > 0) {
        const int st = game::world_deserialize_status();
        if (st < 0) {
            // a refused load may have changed the world part-way (world_api.h): the house is built again, as it stands
            // in its scenes, so no one plays on in a half-laid save (game core, 2026-12-08)
            message(MSG_WARN, "Could not load: %s.\nThe house is as it was built.", game::world_serial_error());
            g_load_watch = 0;
            journal_unpack("");
            g_ngplus_after_load = false;
            if (g_title_loading) g_title_failed = "couldn't be loaded";
            g_title_loading = 0;                          // (the title, if it asked, stays: its house stands still again below)
            game::world_scene_go(game::world_scene_id(0));
            L.synced = false;
        }
        else if (st > 0) {
            g_load_watch = 0;
            journal_unpack(quick_book_read());
            save_after_load(quick_save_version());        // its version's migrations, then this build's house (mm_save_compat.cpp)
            // A SAVE MADE FROM THE PAUSE CARD (Save and quit, the usual one) HOLDS A PAUSED HOUSE: played on from, its clock
            // and its run timer stood still until the card was opened and closed again. It runs, unless a card is up here
            if (!g_pause_open && g_title != 1) game::world_cmd_game(OP_PAUSE, body_for_slot(0), 0, 0, 0, 0);
            if (g_title_loading) { g_title_loading = 2; g_title_hold.begin(now_ms); game::world_cmd_game(OP_PAUSE, body_for_slot(0), 1, 0, 0, 0); }
            title_ngplus_landed(now_ms);                 // (its new run is begun behind the title too)
        }
        else if (--g_load_watch == 0 && g_title_loading) {
            g_title_loading = 0;
            g_title_failed = "didn't load";
            g_ngplus_after_load = false;
            message(MSG_WARN, "Your save did not load. Try again.");
        }
    }
    bool imported = save_transfer_frame();
    if (!library() || game::world_authoring()) { g_view = FrameView{}; set_highlight(-1); return false; }
    // A HOST'S WORLD OF ANOTHER SAVE VERSION (the lead, 2026-12-07): its ids mean other things here, so a joiner leaves at
    // once, told why (an exported build's id, and the engine's fingerprint, refuse most such joins before any world comes)
    {
        static bool parted = false;
        const LibraryState* lb = library();
        if (!game::world_net_active() || game::world_net_is_host()) parted = false;
        else if (!parted && lb->started && lb->save_version != MM_SAVE_VERSION) {
            parted = true;
            message(MSG_WARN, "%s", lb->save_version < MM_SAVE_VERSION
                    ? "That game runs an older version: both players need the same one."
                    : "That game runs a newer version: both players need the same one.");
            game::world_net_request_leave();
        }
    }
    const int pe = local_player();
    if (pe < 0) { g_view = FrameView{}; return false; }
    action_ids();
    const bliss::InputSystem& in = *game::player_input();
    PlayerState* p = state_of<PlayerState>(T.player, pe);
    next_rooms_frame(pe, now_ms, g_scene_epoch, g_title != 1);
    send_run(pe);
    replay_frame();
    if (replay_playing()) L.synced = false;                   // a replay: the camera follows the body
    if (!L.synced || L.player != pe) {
        L.player = pe;
        L.yaw = bam_to_rad(u32(p->yaw));
        L.pitch = bam_to_rad(u32(p->pitch));
        L.synced = true;
        L.last_packed = -1;
    }
    // a text field has the keys, or the sound panel (M) does: the game's verbs and the look wait
    // THE PAUSE CARD (the director's HUD, docs/ui/library-hud): Esc, or the pointer let go, opens it; the clock and the run timer
    // stand still (OP_PAUSE, the host's); Up/Down choose, Enter takes: Resume, Settings (M is freed: settings live here),
    // Controls (the keys that were the bottom bar), Save and quit; Esc steps back (out of Settings or Controls, then out)
    // (a lock the browser refused, never held: a pointerlockerror, as just after an Esc let it go, reads as lost too.
    //  Only a lock that was held opens the card; a refused one leaves "Click to look around" and the next click asks again)
    static bool held_lock = false;
    g_lock_lost_now = look_lock_lost() && held_lock;
    held_lock = look_captured() && game::world_pointer_locked();
    // ---- THE TITLE: at boot, on the librarian's page in a browser (a joiner drops straight in; native tests and an
    //      e2e page that set the pref mm.title=skip never see it). While it is up the house stands still (OP_PAUSE) ----
    if (g_title < 0 && library() && library()->started) {
        char pref[16] = "";
        game::world_persist_get("mm.title", pref, int(sizeof(pref)));
#ifdef __EMSCRIPTEN__
        const bool web = true;
#else
        const bool web = false;
#endif
        g_title = (web && net_is_host() && std::strcmp(pref, "skip")) ? 1 : 0;
        if (g_title) {
            game::world_cmd_game(OP_PAUSE, pe, 1, 0, 0, 0);
            g_title_sel = title_row_enabled(0) ? 0 : 1;
            char seen[8] = "";
            g_title_notice = game::world_persist_get("mm.notice.seen", seen, int(sizeof(seen))) <= 0;
        }
    }
    // THE PAD IN THE MENUS (First Playable, fp-engine 2026-12-08): while a menu holds the screen the engine's NAVIGATION
    // LAYER is on (world_nav_set_active, set below each frame): the D-pad / left stick, A and B (and the arrows, Enter
    // and Backspace) are its verbs and stop producing actions, so each menu reads its keys OR the verbs
    auto navp = [](int v) { return game::world_nav_active() && game::world_nav_pressed(v); };
    const bool m_up = pressed(in, A.menu_up) || navp(game::NAV_UP_V), m_down = pressed(in, A.menu_down) || navp(game::NAV_DOWN_V);
    const bool m_ok = pressed(in, A.confirm) || navp(game::NAV_ACCEPT_V), m_back = navp(game::NAV_BACK_V);
    // A PRESS ON THE UI (the pointer free): the node it landed on this frame, read before the menus below take their keys.
    // ONE PRESS, ONE CLICK (e2e_hud_menus, 2026-12-09: a second click opened the menu again): with a menu open the same
    // press could reach the game too, a frame later, by the button path, and toggle the menu back. A UI node answers
    // once per 150 ms, whichever path brings the press (-2: the same press seen again, spent)
    // (the press is the UI's: over an interactive node the shell gives the button to the UI and the game's input never
    //  sees it, so a click on a medallion or a row is read from the UI's own press as it lands; Edge, e2e_hud_menus 2026-12-08)
    int ui_click = -1;
    {
        static int ui_pressed_was = -1;
        static double last_click_ms = -1e9;
        // (a fast tap -- pressed and released between two frames -- is the latched press: issue #46)
        const int ui_p = game::world_ui_pressed() >= 0 ? game::world_ui_pressed() : game::world_ui_pressed_since();
        if (!game::world_pointer_locked()) {
            int k = -1;
            if (ui_p >= 0 && ui_p != ui_pressed_was) k = ui_p;
            else if (in.pointer_pressed()) k = game::world_ui_hover();
            if (k >= 0 && now_ms - last_click_ms >= 150.0) { ui_click = k; last_click_ms = now_ms; }
            else if (k >= 0) ui_click = -2;
        }
        ui_pressed_was = ui_p;
        g_med_click = ui_click >= 0 ? hud_medallion_at(ui_click) : ui_click;     // (a medallion is that menu's key)
    }
    // THE MOUSE DRIVES THE MENUS (design ruling, 2026-12-10): a row the pointer moves onto is chosen (only as it arrives, so the keys
    // and the pad still choose under a still pointer); a click on a row takes it, as Enter / A would
    int hov_kind = MROW_NONE, hov_row = -1, click_kind = MROW_NONE, click_row = -1;
    {
        static int hover_was = -1;
        const int hov = game::world_pointer_locked() ? -1 : game::world_ui_hover();
        if (hov != hover_was) hov_kind = hud_menu_row_at(hov, &hov_row);
        hover_was = hov;
        if (ui_click >= 0) click_kind = hud_menu_row_at(ui_click, &click_row);
    }
    // THE IMPORT OFFERED (bliss world_save_import_offer; game core, 2026-12-11: a new browser's title could not bring a save
    // in -- its first I reached no one, the project's keys not yet the engine's, and a browser opens its file picker only
    // inside the press): while the title's rows or the pause card can take an import, the web shell opens the picker itself
    // in the I press; the game hears world_save_import_taken and watches the import as save_import does
    {
        const bool welcome = net_is_host() && !g_import_wait && !g_title_loading &&
                             ((g_title == 1 && !g_title_notice && !g_title_card && !g_title_credits && !sound_panel_open() && !coop_join_open()) ||
                              (g_title != 1 && g_pause_open && !sound_panel_open() && !g_controls_open));
        game::world_save_import_offer(welcome ? IMPORT_SLOT : "", "ImportSave");
        if (game::world_save_import_taken()) {
            g_import_wait = true;
            message(MSG_INFO, "Choose a saved game (.bsave).");
        }
    }
    // (the house behind the title stands still, the one just built again by a load too)
    if (g_title == 1 && net_is_host() && library()->started && !library()->paused && g_load_watch == 0) game::world_cmd_game(OP_PAUSE, pe, 1, 0, 0, 0);
    if (g_title == 1) {
        auto close_title = [&]() {
            g_title = 0;
            g_title_loading = 0;
            g_title_card = g_title_credits = false;
            game::world_cmd_game(OP_PAUSE, pe, 0, 0, 0, 0);
            // (no pointer request here: one the browser refuses reads as the lock lost, which opened the pause card; the
            //  first click takes the view, "Click to look around." saying so: writing's checklist, 2026-11-28)
        };
        // a load asked from here: the title holds until it has landed and its room is in
        auto load_behind = [&](int row, auto&& ask) {
            g_title_card = g_title_credits = false;
            g_title_failed = nullptr;
            ask();
            if (g_load_watch <= 0) g_title_failed = "couldn't be read";
            g_title_loading = g_load_watch > 0 ? 1 : 0;
            g_title_loading_row = row;
        };
        bool admitted = false;
        if (g_title_loading) {
            if (g_title_loading > 1) {
                int done = 0, total = 0;
                const bool in = game::world_regions_ready(&done, &total);
                if (g_run.active) g_title_hold.begin(now_ms);             // (a New Game Plus run being begun: not the room's time)
                else if (g_title_hold.over(now_ms, in, done, total)) close_title();
            }
        } else if (g_title_notice) {
            // the notice has the keys until Continue (Enter, the pad's A, Esc or B, or a click on Continue); a click on its link is
            // the web shell's (it opens the page in a new tab) and leaves the notice up
            const int ok = title_notice_button();          // (a click on the button or on its word, a child of it)
            const bool ok_clicked = ok >= 0 && ui_click >= 0 && (ui_click == ok || game::W_entities().parent(ui_click) == ok);
            if (m_ok || m_back || pressed(in, A.pause) || ok_clicked) {
                g_title_notice = false;
                game::world_persist_set("mm.notice.seen", "1");
            }
        } else if (sound_panel_open()) {
            // Settings has the keys and the pointer (sound_panel_frame below). BACK TO THE TITLE: Esc or the pad's B here;
            // Back or a click off the panel there (the live build froze here: Settings opened from the title under the title's own screen, and nothing
            // on this path closed it -- the arrows moved a panel no one could see, and every other key and click was lost)
            if (pressed(in, A.pause) || m_back) sound_panel_set_open(false);   // (a click off the panel: mm_settings.cpp)
        } else if (coop_join_frame(in, pressed(in, A.pause), &admitted) || admitted) {
            // the join panel has the keys (mm_coop.cpp). Admitted, this page is a joiner in the host's house: the title
            // goes without a command (this world was replaced; the host's is not ours to unpause)
            if (admitted) { g_title = 0; g_title_card = g_title_credits = false; }
        } else if (g_title_credits) {
            if (pressed(in, A.pause) || m_ok || m_back || ui_click >= 0 || in.pointer_pressed()) g_title_credits = false;
        } else if (g_title_card) {
            if (hov_kind == MROW_TITLE_OPTION) g_title_card_sel = hov_row;
            if (m_up && g_title_card_sel > 0) --g_title_card_sel;
            if (m_down && g_title_card_sel < 2) ++g_title_card_sel;
            const bool clicked = click_kind == MROW_TITLE_OPTION;
            if (clicked) g_title_card_sel = click_row;
            // (a click off the card, on the title's rows or the backdrop, steps back as Esc does)
            if (pressed(in, A.pause) || m_back || (click_kind == MROW_TITLE || (ui_click == -1 && in.pointer_pressed()))) g_title_card = false;
            else if (m_ok || clicked) {
                game::world_cmd_game(OP_DIFFICULTY, pe, g_title_card_sel, 0, 0, 0);
                metrics::visit("new");
                g_behind_is_save = false;
                // the house is there already, standing still behind the title; its room may not be (a fresh page)
                g_title_card = false;
                g_title_failed = nullptr;
                g_title_loading = 2;
                g_title_loading_row = 1;
                g_title_hold.begin(now_ms);
            }
        } else {
            int s = g_title_sel;
            if (hov_kind == MROW_TITLE && title_row_enabled(hov_row)) s = hov_row;
            bool take = m_ok;
            if (click_kind == MROW_TITLE && title_row_enabled(click_row)) { s = click_row; take = true; }
            if (m_up) for (int k = s - 1; k >= 0; --k) if (title_row_enabled(k)) { s = k; break; }
            if (m_down) for (int k = s + 1; k < 7; ++k) if (title_row_enabled(k)) { s = k; break; }
            g_title_sel = s;
            if (take && title_row_enabled(s)) {
                if (s == 0) {                      // Continue: an older save is refused here, the title kept open
                    if (const char* no = quick_load_refusal()) { message(MSG_WARN, "%s", no); g_title_failed = "couldn't be read"; }
                    else if (g_behind_is_save) { g_title_failed = nullptr; close_title(); quick_load(); metrics::visit("continue"); }
                    else { load_behind(0, [] { quick_load(); }); metrics::visit("continue"); }
                }
                else if (s == 1) { g_title_card = true; g_title_card_sel = 1; }
                else if (s == 2) {                 // New Game Plus: the save's own run, once it has finished (above)
                    if (const char* no = quick_load_refusal()) { message(MSG_WARN, "%s", no); g_title_failed = "couldn't be read"; }
                    else load_behind(2, [] { title_ngplus_choose(); });
                }
                else if (s == 3) coop_join_set_open(true);
                else if (s == 4) sound_panel_set_open(true);
                else if (s == 5) g_title_credits = true;
            }
            // SAVE EXPORT AND IMPORT on the title (a new browser has no save to Continue: it brings one in here)
            if (pressed(in, A.export_save)) {
                if (title_row_enabled(0)) save_export(false);
                else message(MSG_WARN, "No save to export yet.");
            }
            if (pressed(in, A.import_save)) save_import();
        }
        if (imported) { imported = false; g_behind_is_save = false; load_behind(0, [] { quick_load(); }); }
    }
    if (g_title != 1) {
        auto set_pause = [&](bool on) {
            if (on == g_pause_open) return;
            g_pause_open = on;
            g_pause_sel = 0;
            g_controls_open = false;
            if (!on && sound_panel_open()) sound_panel_set_open(false);
            // (alone, a real pause; in a session the card is this player's own and the house runs on: the director, 2026-11-28)
            if (net_present_count() <= 1 || !on) game::world_cmd_game(OP_PAUSE, pe, on ? 1 : 0, 0, 0, 0);
            sfx_event(on ? "ui.pause" : "ui.resume");      // audio's pause mix state comes and goes with these
        };
        if (g_lock_lost_now && !g_pause_open && !learned_popup_open()) set_pause(true);
        if (learned_popup_open()) {
            // (the "learned" card has the keys: its Esc closes it, not opens the pause card -- learned_popup_frame below)
        } else if (full_menu_open() && (pressed(in, A.pause) || m_back)) {
            full_menu_close();                             // (Esc puts a full-screen menu away before it is the pause card's)
        } else if (pressed(in, A.pause) || (m_back && g_pause_open) || g_med_click == 0) {
            if (g_pause_open && sound_panel_open()) sound_panel_set_open(false);
            else if (g_controls_open) g_controls_open = false;
            else set_pause(!g_pause_open);
        } else if (g_pause_open && g_med_click >= 1) {
            set_pause(false);                              // another medallion: the card goes, that menu opens below
        } else if (g_pause_open && !sound_panel_open() && !g_controls_open && in.pointer_pressed() && ui_click == -1 &&
                   game::world_ui_hover() < 0) {
            // a click back into the game resumes it (the lead, 12-04: a player must never be stuck in the card; its
            // buttons are keys only, so a click is never one of them), and the same click takes the pointer below
            set_pause(false);
            g_click_resumed = true;
        } else if (g_pause_open && !sound_panel_open() && !g_controls_open) {
            if (hov_kind == MROW_PAUSE && hov_row < pause_row_count()) g_pause_sel = hov_row;
            if (m_up && g_pause_sel > 0) --g_pause_sel;
            if (m_down && g_pause_sel < pause_row_count() - 1) ++g_pause_sel;
            const bool clicked = click_kind == MROW_PAUSE && click_row < pause_row_count();
            if (clicked) g_pause_sel = click_row;
            if (m_ok || clicked) {
                if (g_pause_sel == 0) set_pause(false);
                else if (g_pause_sel == 1) sound_panel_set_open(true);
                else if (g_pause_sel == 2) g_controls_open = true;
                else if (g_pause_sel == 4) save_export(true);          // (rows 4 and 5 once the scene has them: hud_ops.py)
                else if (g_pause_sel == 5) save_import();
                else if (g_pause_sel == 6) { game::world_cmd_game(OP_UNSTICK, pe, 0, 0, 0, 0); set_pause(false); }   // I'm stuck
                else save_and_quit(pe);
            }
            if (pressed(in, A.export_save)) save_export(true);
            if (pressed(in, A.import_save)) save_import();
        } else if (g_controls_open && (m_ok || ui_click >= 0 || in.pointer_pressed())) g_controls_open = false;
        coop_pause_frame(in, g_pause_open && !sound_panel_open() && !g_controls_open);   // its host line (M / Y: open the house)
        if (imported) { set_pause(false); quick_load(); }             // an import finished: it is played at once
    }
    // ---- a portal journey: face into the room arrived in, and fade up from black once that room is in (presentation;
    //      logic/passage_fade.h). While it waits the look, the walk and every action key are held, as under a menu (`typing`, below),
    //      and Esc still brings the pause card, over the black (mm_hud.cpp)
    {
        static int seen_travels = -1;
        if (seen_travels >= 0 && p->travels != seen_travels) {
            L.yaw = float(double(u32(p->yaw)) / 4294967296.0 * 6.283185307179586);
            L.pitch = 0;
            L.last_yaw = u32(p->yaw);
            g_passage.begin(now_ms);
        }
        seen_travels = p->travels;
        const bool in_now = g_passage.asks() && game::world_regions_ready(nullptr, nullptr);
        g_frame_fade = g_passage.step(now_ms, dt_ms, in_now, text_quick() ? 150.f : 450.f);   // 0.45 s up from black (0.15 quick)
    }
    const bool settings_keys = sound_panel_frame(in, dt_ms);   // (Pause > Settings: it has the keys while it is open)
    // THE LEARNED CARD (mm_settings.cpp): an ability this keeper has just come to know, once, over the game; it waits for any
    // menu, the title and the reader to close, and holds the keys while it is up
    const bool learned_keys = learned_popup_frame(in, pe, settings_keys || g_title == 1 || g_title_card || g_pause_open ||
                                                  g_controls_open || coop_join_open() || g_bag_open || g_craft_open || g_upgrade_open ||
                                                  g_passage.waiting || g_run_panel || g_journal || p->reading >= 0 || game::world_ui_focus() >= 0 ||
                                                  (library() && library()->turning));   // (not over the Turning: the next turn shows it)
    const bool typing = settings_keys || learned_keys || g_pause_open || g_title == 1 || g_passage.waiting || game::world_ui_focus() >= 0;
    const bool blind = typing || full_menu_open();        // (a menu over the whole screen: the keeper stands still under it)
    {   // the nav layer while a menu holds the screen (above); off in play, so the pad's buttons are the game's actions
        const bool want_nav = g_title == 1 || g_pause_open || settings_keys || full_menu_open();
        if (want_nav != game::world_nav_active()) game::world_nav_set_active(want_nav);
    }

    touch_frame(*game::player_input(), !blind && !menu_open_now());      // (the halves of the screen a finger walks and looks on)

    // ---- look ----
    if (p->fit && !p->gentle) {                 // possessed: the eyes go where the body is turned
        L.yaw = bam_to_rad(u32(p->yaw));
        L.last_yaw = rad_to_bam(L.yaw);
    } else if (!blind) {
        const LookDelta ld = look_sample(in, dt);
        // THE CAMERA'S YAW GROWS TO THE LEFT (bliss camera_basis: forward (sin y, 0, cos y), right (-cos y, 0, sin y),
        // the game's right_of too): a look that turns right (LookDelta +yaw) is a smaller yaw. Adding it turned the
        // view the wrong way round (design ruling, round 27: the mouse moved left, the view went right)
        L.yaw -= ld.yaw;
        L.pitch += ld.pitch;
        if (L.pitch > PITCH_LIMIT) L.pitch = PITCH_LIMIT;
        if (L.pitch < -PITCH_LIMIT) L.pitch = -PITCH_LIMIT;
        if (L.yaw > PI_F) L.yaw -= 2 * PI_F;
        if (L.yaw < -PI_F) L.yaw += 2 * PI_F;
    }

    // ---- intent ----
    int f = 0, s = 0;
    bool crouch = false, sprint = false;
    if (!blind) {
        f = (in.held(A.fwd) ? 1 : 0) - (in.held(A.back) ? 1 : 0);
        s = (in.held(A.right) ? 1 : 0) - (in.held(A.left) ? 1 : 0);
        crouch = in.held(A.crouch) || touch_crouched();
        sprint = (in.held(A.sprint) || touch_running()) && !crouch;
    }
    // (a close look holds the body still; a step ends it, as F does)
    if (read_close_look(p) >= 0 && (f || s)) {
        static double look_close_sent = -1.0;
        if (now_ms - look_close_sent > 300.0) { game::world_cmd_game(OP_READ, pe, -1, 0, 0, 0); look_close_sent = now_ms; }
        f = s = 0;
    }
    const int packed = pack_intent(f, s, crouch, sprint);
    const u32 yb = rad_to_bam(L.yaw), pb = rad_to_bam(L.pitch);
    const u32 dy = yb - L.last_yaw, dp = pb - L.last_pitch;
    const bool turned = (dy > (1u << 22) && dy < 0u - (1u << 22)) || (dp > (1u << 22) && dp < 0u - (1u << 22));
    if (packed != L.last_packed || (turned && now_ms - L.last_send_ms >= 50.0)) {
        game::world_cmd_game(OP_INTENT, pe, packed, int(yb), int(pb), 0);
        pred_note_intent(packed, yb);                       // local prediction: when it will run
        L.last_packed = packed;
        L.last_yaw = yb;
        L.last_pitch = pb;
        L.last_send_ms = now_ms;
    }

    // ---- camera: the body's drawn position, the sim's eye height, the local look ----
    // the body: PREDICTED (local prediction, above) or, when that is off, the sim's blended between ticks
    float rp[3];
    pred_frame(pe, p, packed, yb, dt_ms, game::world_render_pos(pe), rp);
    // THE EYE'S HEIGHT, SMOOTHED AT THE FRAME RATE (presentation, 2026-12-02). The sim's eye_cur eases toward
    // the crouch / stand height in 30 Hz steps (up to 0.3 m a step), and a stair lifts the body a whole step in
    // one tick: on a 60 or 165 Hz display the view hopped. The camera's height follows the sim's at a 50 ms time
    // constant instead; a jump of more than a metre (a load, a teleport, a portal) is taken at once. Never
    // written back to the sim: the sim's eye (reach, picking from the server's view) stays eye_cur.
    static float s_eye_y = 0.f;
    static bool s_eye_set = false;
    const float eye_sim_y = rp[1] + p->eye_cur / 1000.f;
    if (!s_eye_set || std::fabs(eye_sim_y - s_eye_y) > 1.f) { s_eye_y = eye_sim_y; s_eye_set = true; }
    else s_eye_y += (eye_sim_y - s_eye_y) * (1.f - std::exp(-float(dt_ms) / 50.f));
    const float eye[3] = { rp[0], s_eye_y, rp[2] };
    // A CLOSE LOOK (read_close_look; the director's playtest, 2026-12-23): the camera eases in to a spot before the thing's face,
    // looking square at it, and back out as it ends (~0.3 s each way). Presentation only: the body stays where it stood
    static float s_look = 0.f, s_leye[3] = {}, s_lyaw = 0.f, s_lpitch = 0.f;
    if (const int look = read_close_look(p); look >= 0) {
        int body = -1;                                       // (its collider's box, at its middle: rigid_item's "body")
        auto& ents = game::W_entities();
        for (int c = ents.first_child(look); c >= 0 && ents.is_object(c); c = ents.next_sibling(c))
            if (!std::strcmp(game::W_table().get_str(ents.name_idx(c)), "body")) { body = c; break; }
        const float* mid = game::world_render_pos(body >= 0 ? body : look);
        const Vec3fp nf = bliss::q_rotate(ents.world(look).rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) });   // (its face: -Z, standing)
        float n[3] = { nf.x.to_float_presentation_only(), nf.y.to_float_presentation_only(), nf.z.to_float_presentation_only() };
        const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (mid && nl > 1e-4f) {
            for (float& x : n) x /= nl;
            if ((eye[0] - mid[0]) * n[0] + (eye[1] - mid[1]) * n[1] + (eye[2] - mid[2]) * n[2] < 0.f) for (float& x : n) x = -x;   // (the side looked from)
            const float d = 0.17f;                           // (a 12.5 cm card about two-thirds of the view's height at 50 degrees)
            for (int k = 0; k < 3; ++k) s_leye[k] = mid[k] + n[k] * d;
            s_lyaw = std::atan2(-n[0], -n[2]);
            s_lpitch = std::asin(std::fmax(-1.f, std::fmin(1.f, n[1])));
        }
        s_look += (1.f - s_look) * (1.f - std::exp(-float(dt_ms) / 90.f));
    } else {
        s_look += (0.f - s_look) * (1.f - std::exp(-float(dt_ms) / 90.f));
        if (s_look < 0.002f) s_look = 0.f;
    }
    float ceye[3] = { eye[0], eye[1], eye[2] }, cyaw = L.yaw, cpitch = L.pitch;
    if (s_look > 0.f) {
        const float t = s_look * s_look * (3.f - 2.f * s_look);   // (smoothstep)
        for (int k = 0; k < 3; ++k) ceye[k] += (s_leye[k] - ceye[k]) * t;
        cyaw += std::remainder(s_lyaw - cyaw, 6.2831853f) * t;
        cpitch += (s_lpitch - cpitch) * t;
    }
    const float cp = std::cos(cpitch), sp = std::sin(cpitch), cy = std::cos(cyaw), sy = std::sin(cyaw);
    const float fwd[3] = { cp * sy, -sp, cp * cy };
    const float lead = 0.5f;          // player_camera_look_at's minimum distance
    game::player_camera_look_at(ceye[0] + fwd[0] * lead, ceye[1] + fwd[1] * lead, ceye[2] + fwd[2] * lead, cyaw, cpitch, lead);
    game::player_camera_apply();
    hands_frame(pe, p, eye, L.yaw, L.pitch, dt_ms);     // the keeper's hands at the eye, every body in its pace
    hands_behind_menus(p);

    // ---- the hands' aim ----
    watch_let_go(p->held, dt_ms);
    const bool holding = p->held >= 0;
    const u32 mask = holding ? (Q_SLOTS | Q_ITEMS | Q_STATIC) : (Q_ITEMS | Q_LAMPS | Q_USE | Q_STATIC);
    RayHit hit;
    FrameView v;
    int shelved_on_ray = -1;                       // a shelved book the ray met while a book is held (FP-9)
    v.player = pe;
    v.holding = p->held;
    v.reading = p->reading;
    // BY TOUCH the hands aim, for the frame of a tap, where the finger was (mm_touch.h); else through the middle as ever
    const TouchAim finger = touch_aim(in);
    if (finger.fresh) aim_reset();
    const float* const aim = finger.tap ? finger.dir : fwd;
    const float tip = finger.tap ? touch_finger() : 0.f;
    const bool any_hit = physics().raycast(eye, aim, p->reach / 1000.f, mask, p->held, &hit);
    if (any_hit) v.looked_at = hit.what == Q_STATIC ? whole_of(hit.entity) : hit.entity;
    if (any_hit && hit.what != Q_STATIC) {
        v.target = hit.entity;
        v.what = hit.what;
        if (holding && hit.what == Q_ITEMS) {          // a shelved book: its slot is the place
            const ItemState* it = state_of<ItemState>(T.item, hit.entity);
            const ItemState* hi = state_of<ItemState>(T.item, p->held);
            const bool books = it && hi && it->cat >= 0 && hi->cat >= 0 && catalog().items[it->cat].is_book &&
                               stacks_in_hands(p->held);   // (a letter under it too)
            // (a SHELVED book on the ray is no longer the target: its slot is taken, and in a packed row the home is a gap one
            //  book wide between them -- the aim flipped home / neighbour / home with every few pixels, design ruling 2026-12-10. The
            //  free slots nearest the line of sight decide, below, with the home's pull and the dwell)
            // THE STACK OF FOUR FROM THE KEYS (writing's onboarding gap 4): a loose book nearer than any slot, while a
            // book is held, stays the target: LMB stacks it on the one in hand (OP_GRAB while holding)
            if (books && it && lies_free(hit.entity, it)) { v.target = hit.entity; v.what = Q_ITEMS; }
            else {
                if (books && it && it->mode == IM_SLOTTED) shelved_on_ray = hit.entity;   // (FP-9, below)
                v.target = -1; v.what = 0;
            }
        } else if (holding && hit.what == Q_SLOTS) { v.target = -1; v.what = 0; }   // (a slot's pick sphere: the same way)
    }
    // A LAMP ON ITS FURNITURE WINS THE RAY (writing's proofread #8: Reading Lamp 1 read "Carrel [F] examine"): the static
    // the ray met first gives way to a lamp (or a thing to use) whose pick sphere lies just past it
    if (!holding && any_hit && hit.what == Q_STATIC) {
        RayHit lh;
        if (physics().raycast(eye, aim, p->reach / 1000.f, Q_LAMPS | Q_USE, p->held, &lh) && lh.dist <= hit.dist + 0.45f) {
            v.target = lh.entity;
            v.what = lh.what;
        }
    }
    // THE BOOK DROP'S LID, shut: the hopper or the lid under the crosshair is to be opened, by full hands too (before the
    // forgiving pick: the diary lying on the lid is taken by looking at it)
    if (any_hit && hit.what == Q_STATIC && drop_lid_shut(hit.entity)) { v.target = drop_hopper(); v.what = Q_USE; }
    // ...and OPEN, what lies in it is taken by pointing at the hopper (and what lies in the Glass Case, once that is open): it is deep, and a book on its floor shows only to a
    // keeper leaning right over it. The thing in it nearest the line of sight
    else if (const int box = any_hit && hit.what == Q_STATIC && v.what != Q_ITEMS ? open_container(hit.entity) : -1; box >= 0) {
        const int in_it = container_item(box, eye, aim, p->held);
        if (in_it >= 0) { v.target = in_it; v.what = Q_ITEMS; }
    }
    if (!holding && v.what != Q_ITEMS && v.what != Q_LAMPS && v.what != Q_USE &&
        !(any_hit && (hit.what == Q_USE || hit.what == Q_LAMPS))) {   // a forgiving pick
        const int it = nearest_item(eye, aim, p->reach / 1000.f, any_hit && hit.what == Q_STATIC ? hit.dist : 0.f, -1, tip);
        if (it >= 0) { v.target = it; v.what = Q_ITEMS; }
    }
    if (holding && v.what != Q_SLOTS && v.what != Q_ITEMS && v.what != Q_USE) {   // SHELVING, SHOWN: the free slot nearest the crosshair
        const int s = nearest_slot(eye, aim, p->reach / 1000.f, any_hit && hit.what == Q_STATIC ? hit.dist : 0.f, p->held);
        if (s >= 0) { v.target = s; v.what = Q_SLOTS; }
        // A SHELVED BOOK ONTO THE STACK (the director's FP playtest, FP-9; his rule 2026-12-13, "only when no slot nearby"): while a
        // book is held, the shelved book under the crosshair is the target only when no free slot is near the line of
        // sight; any slot there keeps the aim (the steady shelving of 2026-12-10 stays the rule). LMB / E stacks it
        else if (shelved_on_ray >= 0) { v.target = shelved_on_ray; v.what = Q_ITEMS; }
        // ...and the forgiving pick while holding: no slot near it, a loose book just off it stacks -- also past a thing the ray met that full
        // hands cannot take (a cup on the pile; what can be taken by none says so, mm_hud.cpp)
        else {
            float wall = any_hit && hit.what == Q_STATIC ? hit.dist : 0.f;
            if (RayHit sh; any_hit && hit.what != Q_STATIC && physics().raycast(eye, aim, p->reach / 1000.f, Q_STATIC, p->held, &sh)) wall = sh.dist;
            const int b = stacks_in_hands(p->held) ? nearest_item(eye, aim, p->reach / 1000.f, wall, p->held, tip) : -1;
            if (b >= 0) { v.target = b; v.what = Q_ITEMS; }
        }
    }
    {
        const SlotState* ss = (holding && v.what == Q_SLOTS) ? state_of<SlotState>(T.slot, v.target) : nullptr;
        light_row(holding ? p->held : -1);
        // A HOME ON A FIXTURE (a five-slot shelf, a chart hook, a bedside shelf: no row frame; design ruling 2026-11-27c, "some of
        // the books don't seem to highlight any shelves"): while nothing else is aimed at, the pale book stands in it
        int mark = ss && ss->occupant < 0 ? v.target : -1;
        if (mark < 0 && holding && g_row_shown < 0 && g_row_slot >= 0 && in_world(g_row_slot) && same_room(g_row_slot, local_player())) {   // (no frame drawn, whatever the reason)
            const SlotState* hs = state_of<SlotState>(T.slot, g_row_slot);
            if (hs && hs->occupant < 0) mark = g_row_slot;
        }
        show_marker(mark, p->held, mark >= 0 && ss && mark == v.target ? slot_colour(p, p->held, mark) : -1);
        // THE MARKER'S TOP ON SCREEN (the lead, round 19: the prompt sat on the pale marker): the marker's top projected
        // through this frame's camera (its look, the lens in use), as a fraction of the screen's height from the top
        if (mark >= 0 && in_world(mark)) {
            const bliss::Transform& w = game::W_entities().world(mark);
            const float up[3] = { sp * sy, cp, sp * cy };
            const float d[3] = { fp_milli(w.pos.x) / 1000.f - eye[0], fp_milli(w.pos.y) / 1000.f + g_marker_h - eye[1], fp_milli(w.pos.z) / 1000.f - eye[2] };
            const float depth = d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2];
            const float vert = d[0] * up[0] + d[1] * up[1] + d[2] * up[2];
            if (depth > 0.05f) v.mark_top = 0.5f - 0.5f * (vert / depth) / std::tan(game::player_camera_fov_y() * 0.5f);
        }
        if (!g_ever_shelved && library() && library()->started) {   // once a book has gone home, the lesson is learned
            auto& ic = game::W_comps();
            for (u32 i = 0, n = ic.instance_count(u32(T.item)); i < n && !g_ever_shelved; ++i)
                g_ever_shelved = (static_cast<const ItemState*>(ic.instance_state(u32(T.item), i))->flags & IF_SHELVE_CLAIMED) != 0;
        }
    }
    if (v.target < 0 && (v.looked_at < 0 || !is_prompt_object(v.looked_at)))
        if (const int q = place_looked_at(eye, aim, p->reach / 1000.f, any_hit ? hit.dist : 0.f); q >= 0) v.looked_at = q;
    v.look_mode = look_mode();
    v.spell = g_sel_spell;
    v.verb = g_sel_verb;
    v.object = g_sel_object;
    v.journal_open = g_journal;
    v.run_open = g_run_panel;
    v.fade = g_frame_fade;
    g_view = v;
    // FP-12: the book the hands aim at has its sharp cover asked for now, so it has streamed by the time it is in hand
    {
        static std::string aimed[2];                       // what the aim asked for last frame
        std::string now[2];
        if (v.what == Q_ITEMS && v.target >= 0) {
            now[0] = held_cover_of(v.target);
            const char* idn = held_cover_of(v.target, true);
            if (now[0] != idn) now[1] = idn;
        }
        // the aim moved off without taking it: out of the wants (unless it is in the hands now, or still aimed at)
        const std::string held0 = p->held >= 0 ? held_cover_of(p->held) : "", held1 = p->held >= 0 ? held_cover_of(p->held, true) : "";
        for (const std::string& a : aimed)
            if (!a.empty() && a != now[0] && a != now[1] && a != held0 && a != held1) held_cover_prefetch_end(a.c_str());
        for (const std::string& n : now) if (!n.empty()) held_cover_prefetch(n.c_str());
        aimed[0] = now[0]; aimed[1] = now[1];
    }
    set_highlight(v.what == Q_SLOTS ? -1 : v.target);
    {   // THE BOOK MARKED (the hints' form B, H): the hover's brass, breathing, on the book this body asked after
        static int shown = -1;
        const LibraryState* lb = library();
        const ItemState* hb = p->hint_book >= 0 ? state_of<ItemState>(T.item, p->hint_book) : nullptr;
        const int want = (hb && lb && lb->run_ticks < p->hint_until && !(hb->flags & IF_READ) && hb->mode != IM_HELD &&
                          in_world(p->hint_book)) ? p->hint_book : -1;
        auto& comps = game::W_comps();
        auto base = [&](int x) {
            if (x < 0 || T.mesh < 0 || !comps.has(u32(T.mesh), x) || x == L.highlighted) return;
            game::world_mesh_tint(x, comps.get_field(u32(T.mesh), x, 1), comps.get_field(u32(T.mesh), x, 2), comps.get_field(u32(T.mesh), x, 3));
        };
        if (shown != want) { base(shown); shown = want; }
        if (want >= 0 && want != L.highlighted && T.mesh >= 0 && comps.has(u32(T.mesh), want)) {
            const float k = 0.5f + 0.5f * std::sin(float(std::fmod(now_ms, 1600.0)) / 1600.f * 6.2832f);
            auto up = [&](int c, int add) { const int x = c * 3 / 2 + int(float(add) * (0.6f + 0.4f * k)); return x > 2000 ? 2000 : x; };
            game::world_mesh_tint(want, up(comps.get_field(u32(T.mesh), want, 1), 260), up(comps.get_field(u32(T.mesh), want, 2), 220),
                                  up(comps.get_field(u32(T.mesh), want, 3), 120));
        }
    }
    mark_glow_frame(pe, p);                            // Mark Shelf's books, outlined near the keeper
    teach_frame(v, dt_ms);                             // the first hour's prompts (writing/teaching.yaml)

    // ---- verbs ----
    // (the click that resumed from the pause card asks for the pointer and is spent: it takes nothing in the world)
    // A CLICK WITH A MENU UP IS THE MENU'S (design ruling, 2026-12-10): it never asks for the lock and never takes the world (E, the
    // key, still takes: only the mouse's button is spent); the lock comes back as the last menu closes (below)
    const bool menu_up = menu_open_now();
    const bool ui_spent = ui_click != -1 || (menu_up && in.pointer_pressed());
    const bool click_spent = !typing && (look_click_takes_lock(pressed(in, A.grab) && !ui_spent && !menu_up) || g_click_resumed);
    g_click_resumed = false;
    // THE TURNING: the library complete, the house goes dark: the host begins the next turn (NG+), the bridge room
    // first; a few seconds first, for the last shelf's beat (writing's endings check G14: the card stands there).
    // NOT A KEY'S: it was among the verbs below, so anything that had the keys (the learned card, come up in a world just
    // loaded) held the house in the dark for as long as it stood. It waits only with the house: paused, or under the title
    {
        // (the beat by the frames' own time, not the wall clock: a run driven faster than real time, the slice's, holds
        //  it as long in its own time; a load begins it again)
        static double turning_held = -1.0;
        static int turning_stamp = -1;
        if (turning_stamp != hud_stamp()) { turning_stamp = hud_stamp(); turning_held = -1.0; }
        const LibraryState* lb = library();
        if (!lb || !lb->turning) turning_held = -1.0;
        else if (!lb->paused && g_title != 1) turning_held = turning_held < 0.0 ? 0.0 : turning_held + double(dt) * 1000.0;
        // (NEW GAME PLUS AFTER ANY ENDING, a design ruling: the title's NG+ row reads it from the save, g_ngplus_after_load)
        if (lb && lb->turning && !lb->paused && g_title != 1 && !g_run.active && net_is_host() && turning_held >= TURNING_BEAT_MS && !voice_holds_turning()) request_run(true, now_ms);
    }
    // THE QUICK SAVE AND QUICK LOAD KEYS ANSWER EVERYWHERE (the lead, 2026-12-18: 5 on the pause card did nothing, and said nothing):
    // over the pause card, a menu or a book as in play; where they cannot act, one short line says why. Never while a field takes
    // the keys as letters
    if (!settings_keys && game::world_ui_focus() < 0) {
        if (pressed(in, A.save)) quick_save_key();
        if (pressed(in, A.load)) quick_load_key();
    }
    if (!typing && full_menu_open()) full_menu_keys(in);   // (its own keys, and the other menus'; nothing of the world's)
    else if (!typing && !click_spent) {
        if ((pressed(in, A.grab) && !ui_spent) || finger.tap) {
            if (!holding && v.target >= 0) game::world_cmd_game(OP_GRAB, pe, v.target, 0, 0, 0);
            else if (holding && (v.what == Q_ITEMS || v.what == Q_USE) && v.target >= 0) game::world_cmd_game(OP_GRAB, pe, v.target, 0, 0, 0);   // stack it (or the Book Drop's lid)
            else if (holding && v.what != Q_SLOTS && finger.tap) game::world_cmd_game(OP_PLACE, pe, -1, 0, finger.yaw, finger.pitch);   // set down where it tapped
            else if (holding) game::world_cmd_game(OP_PLACE, pe, v.what == Q_SLOTS ? v.target : -1, 0, 0, 0);
        }
        // DROP; while a book has you, HOLD it for a second: that always lets go (b = 1)
        static float drop_ms = 0;
        static bool drop_sent = false;
        if (in.held(A.drop) && holding) {
            drop_ms += dt_ms;
            if (p->fit && !p->gentle && drop_ms >= 1000.f && !drop_sent) { game::world_cmd_game(OP_PLACE, pe, -1, 1, 0, 0); drop_sent = true; }
        } else { drop_ms = 0; drop_sent = false; }
        if (pressed(in, A.drop) && holding && !(p->fit && !p->gentle)) game::world_cmd_game(OP_PLACE, pe, -1, 0, 0, 0);
        if (pressed(in, A.gentle)) game::world_cmd_game(OP_SETTING, pe, 0, p->gentle ? 0 : 1, 0, 0);
        if (pressed(in, A.rotate) && holding) game::world_cmd_game(OP_ROTATE, pe, 1, 0, 0, 0);
        if (pressed(in, A.rotate_back) && holding) game::world_cmd_game(OP_ROTATE, pe, -1, 0, 0, 0);
        if (pressed(in, A.read)) {
            int what = holding ? -1 : (v.what == Q_ITEMS ? v.target : -1);
            // a thing that is not a book with writing's examine line (look-texts.yaml): F examines it where it lies
            if (what >= 0 && p->reading < 0) {
                const ItemState* it = state_of<ItemState>(T.item, what);
                if (it && it->cat >= 0 && !catalog().items[it->cat].is_book)
                    if (const Catalog::Look* L = catalog().look_of(1, it->cat); L && L->examine[0]) { play::examine(display_name(what), L->examine, what); what = -2; }
            }
            // THE THING POINTED AT WINS F (the director's FP playtest, bug 6: with books in hand and "[F] examine" up for a pile on the
            // floor, F read the held book). The hover offers [F] examine for a thing with a look of its own (not an item,
            // a slot or a lamp: those lines say [LMB] only while holding); then F examines it, and the held book is read
            // when nothing pointed at offers F
            if (holding && p->reading < 0 && v.what != Q_ITEMS && v.what != Q_SLOTS && v.what != Q_LAMPS) {
                if (const char* ex = examine_text(v.target >= 0 ? v.target : v.looked_at); ex && *ex) {
                    play::examine(display_name(v.target >= 0 ? v.target : v.looked_at), ex, v.target >= 0 ? v.target : v.looked_at);
                    what = -2;
                }
            }
            if (what == -2) {}
            else if (holding || what >= 0 || p->reading >= 0) game::world_cmd_game(OP_READ, pe, what, 0, 0, 0);
            else if (const char* ex = examine_text(v.target >= 0 ? v.target : v.looked_at); ex && *ex)
                play::examine(display_name(v.target >= 0 ? v.target : v.looked_at), ex, v.target >= 0 ? v.target : v.looked_at);   // EXAMINE: the thing's own line, on F
        }
        const float wh = wheel_of(in, A.hold_wheel);
        if (wh != 0 && holding) game::world_cmd_game(OP_HOLD_DIST, pe, wh > 0 ? -UM(100) : UM(100), 0, 0, 0);
        // THE DEBUG KEYS ARE A DEVELOPER'S (the lead, 2026-11-28: 9 or 0 while hosting ended the co-op session): quick
        // load, a new run, the set seed, NG+, a simulacrum, the debug line answer only in dev mode (dev_mode(): a native
        // build, or a browser with the pref mm.dev=1); the title's Continue is the player's load
        const bool dev = dev_mode();
        if (dev && pressed(in, A.summon)) game::world_cmd_game(OP_SUMMON, pe, 0, 0, 0, 0);
        if (pressed(in, A.pin) && p->reading >= 0) game::world_cmd_game(OP_PIN, pe, p->reading, -1, 0, 0);
        // (no Difficulty key: difficulty lives in Pause > Settings and the New Game card; the lead, 2026-11-28)
        if (dev && pressed(in, A.new_run)) request_run(false, now_ms);
        if (dev && pressed(in, A.new_set)) request_run(false, now_ms, true);
        // NEW GAME PLUS AFTER ANY ENDING (design ruling, 2026-11-28: "After any ending"): before one is tried, the key says so
        if (dev && pressed(in, A.new_plus)) {
            const LibraryState* lb = library();
            if (lb && (lb->run_end || lb->turned || lb->ending)) request_run(true, now_ms);
            else say(MSG_INFO, "endings.ngplus.after_ending", "New Game Plus opens after an ending.");
        }
        // THE BAG (B, mm_menu_bag.cpp) and CRAFTING (Y, mm_menu_crafting.cpp): over the whole screen
        if (pressed(in, A.bag) || g_med_click == 1) { g_bag_open = !g_bag_open; g_craft_open = g_run_panel = g_upgrade_open = false; }
        if (pressed(in, A.refine) || g_med_click == 5) { g_craft_open = !g_craft_open; g_bag_open = g_run_panel = g_upgrade_open = false; }
        // (on a pad, Y is the Commonplace Book; while reading on Hard it is the pin, P's, which has no pad button of its own)
        if (pressed(in, A.journal) || g_med_click == 3) {
            const LibraryState* lb = library();
            if (g_med_click != 3 && pad_in_use() && p->reading >= 0 && lb && lb->difficulty == DIFF_HARD) game::world_cmd_game(OP_PIN, pe, p->reading, -1, 0, 0);
            else g_journal = !g_journal;
        }
        if (pressed(in, A.run_panel) || g_med_click == 2) { g_run_panel = !g_run_panel; g_bag_open = g_craft_open = g_upgrade_open = false; }
        // H, THE HINTS (design ruling, 2026-11-28, through the lead): in the Commonplace Book it notes the next step of the puzzle worked
        // in this room (form A), when what it rests on is read or sorted away; else, and out of the book, it marks the book
        // that holds what is needed (form B). Easy free; Normal 5/10/20 teja a step, 3 a book; Hard none (the sim says so)
        // (the director's final wording, through the lead: the next step is asked for in the journal's section, [Enter] there; H is
        // the wider hint, the book that knows lit, anywhere)
        if (pressed(in, A.hint)) game::world_cmd_game(OP_HINT, pe, hint_puzzle_in(room_idx_at(world_pos(pe)), pe), 1, 0, 0);
        if (pressed(in, A.replay) && !replay_playing()) {       // K: watch the last finished run (never over a run in play)
            const LibraryState* lb = library();
            if (lb && lb->run_end) replay_play("mm/replay.mmr", true);
            else message(MSG_INFO, "Finish a run first: K plays its replay.");
        }
        spell_keys(in, pe, p, v.target, eye, fwd);
        if (dev && pressed(in, A.dismiss)) {
            // the most recent simulacrum
            auto& comps = game::W_comps();
            int last = -1;
            for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.player), i);
                const auto* q = static_cast<const PlayerState*>(comps.instance_state(u32(T.player), i));
                if (q->is_host < 500 && in_world(e)) last = e;
            }
            if (last >= 0) game::world_cmd_game(OP_DISMISS, last, 0, 0, 0, 0);
        }
        if (dev && pressed(in, A.debug)) g_view_debug_toggle();
    }
    {   // THE FULL-SCREEN MENUS draw themselves, and say when their close button was pressed
        bool close = false;
        if (!full_menu_open()) menu::frame(menu::NONE, 0);
        menu_bag(in, pe, p, g_bag_open, &close);
        menu_run(in, g_run_panel, &close);
        menu_journal(in, pe, p, g_journal, &close);
        // (a full-screen card that is not one of those menus -- the pause card, the New Game card, Settings and Controls, from the title
        //  too -- has the captions along the bottom under it as the menus do, or a voice's lines stand over its middle rows)
        // (and on a narrow screen in play: the prompt stands under the crosshair, where the captions would)
        // (a narrow screen no longer: the captions stand above the aim's prompt there too -- mm_play_text.cpp captions_band)
        if (!full_menu_open() && (g_pause_open || g_title_card || g_title_credits || g_controls_open || sound_panel_open()))
            game::world_captions_band(0.995f);             // (lower than a menu's: a stack of two lines and a sound stays under the card)
        menu_upgrades(in, pe, p, g_upgrade_open, &close);
        menu_crafting(in, pe, p, g_craft_open, &g_sel_verb, &g_sel_object, &close);
        if (close) full_menu_close();
    }
    // THE PANELS' BRASS CLICK (audio_cues ui.menu.open / ui.menu.close): a panel coming up plays the open, the last one
    // going down the close; swapping one for another is an open. Presentation only (the pause card has ui.pause).
    {
        static u32 was = 0;
        const u32 now = (g_journal ? 1u : 0u) | (g_bag_open ? 2u : 0u) | (g_craft_open ? 4u : 0u) | (g_run_panel ? 8u : 0u) |
                        (g_upgrade_open ? 16u : 0u) | (sound_panel_open() ? 32u : 0u);
        if (now & ~was) sfx_event("ui.menu.open");
        else if (was && !now) sfx_event("ui.menu.close");
        was = now;
    }
    // THE MOUSE IS THE UI'S WHILE ANY MENU IS OPEN (design ruling, 2026-12-10: "When popups, menus, etc. are open, the mouse should be
    // free to use and should control the UI"): the title, the pause card, Settings, Controls, the bag, crafting, the
    // upgrades, the journal, the run panel, co-op's join panel, a text field. Open, the pointer is given back (the cursor
    // shows; hover and clicks reach the UI); the last one closed, it is asked for again: the closing press (a key, the pad,
    // a click on a medallion or a row) is the browser's gesture for it
    {
        static bool was_up = false;
        const bool up = menu_open_now();
        if (up) look_release_lock();
        else if (was_up) look_request_lock();
        was_up = up;
    }
    // SAFE GROUND: the sim hears when a menu or the journal is open on this screen (no episode starts
    // under one). Sent on a change, and again a half second on while the body has not caught up.
    {
        const int open = (g_journal || sound_panel_open() || full_menu_open()) ? 1 : 0;
        if (open != p->menu && (open != L.menu_sent || now_ms - L.menu_ms >= 500.0)) {
            game::world_cmd_game(OP_SETTING, pe, 1, open, 0, 0);
            L.menu_ms = now_ms;
            L.menu_sent = open;
        }
    }
    autosave_frame(dt_ms, pe);
    return true;
}

bool g_hook = (game::player_register_frame_hook(&mm_frame), true);
int player_entity_fn() { return library() ? local_player() : -1; }
bool g_hook2 = (game::player_register_entity_fn(&player_entity_fn), true);
// THE TITLE COVERS THE WORLD AT BOOT (game/player.h player_register_boot_cover_fn; the lead, 2026-12-10: the director's black
// screen waited on the world's assets and the lighting the title hides): 1 while the title will show (a browser, the pref
// mm.title not "skip", not a joiner's page: as g_title is decided below), 2 once it is up, 0 else. The shell then starts the
// frames under it and lets the rest of the boot finish behind it
int boot_cover_fn() {
    if (g_title == 1) return 2;
    if (g_title == 0) return 0;
#ifdef __EMSCRIPTEN__
    char pref[16] = "";
    game::world_persist_get("mm.title", pref, int(sizeof(pref)));
    if (!std::strcmp(pref, "skip")) return 0;
    const int joining = EM_ASM_INT({ try { return /[?&]join=/.test(location.search) ? 1 : 0; } catch (e) { return 0; } });
    return joining ? 0 : 1;
#else
    return 0;
#endif
}
bool g_hook_cover = (game::player_register_boot_cover_fn(&boot_cover_fn), true);

void scene_reset() { g_behind_is_save = false; L = Local{}; g_view = FrameView{}; ++g_scene_epoch; g_markers[0] = -2; g_ever_shelved = false; g_row_held = -2; }
bool g_hook3 = (game::game_register_scene_hooks(&scene_reset, nullptr), true);
// THE PLAYER PRESSED SAVE ON A MESSAGE OF THE PAGE'S (the graphics device lost; a release that replaced this one while it was
// open): the quick save, as Save and quit writes it, and an answer -- the message then says what came of it. The one time
// the page asks: the game never saves as the tab closes or a device is lost (design ruling, 2026-12-15; the autosave above,
// 2026-12-26, saves at its own moments). Nothing on the title (the house behind it is no one's game); a reason when a save would be a wrong one
void page_hook(int event) {
    if (event != game::PAGE_SAVE_ASKED) return;
    const LibraryState* lib = library();
    if (g_title == 1 || !lib || !lib->started) { game::world_page_nothing_to_save(); return; }
    const char* why = g_load_watch > 0 ? "Your saved game is still loading. Try again in a moment."
                    : replay_playing() ? "A replay is playing, not your own game."
                    : g_run.active ? "A new run is just beginning. Try again in a moment."
                    : quick_save();
    game::world_page_saved(!why, why);
}
bool g_hook_page = (game::game_register_page_hook(&page_hook), true);
// A SAVE LOADED WITHOUT ITS JOINERS (the lead, 2026-12-03; physics' quick-load soak): a co-op save keeps a simulacrum's body
// and what it holds, but no leave fires for a joiner who is not there -- the first tick after a load out of a session, every
// copy still in the house leaves as a leaving joiner does (what it held lands where it stood). Out of a session only: a
// joiner restoring the host's snapshot loads on its own, and must change nothing the host does not
bool g_loaded_unchecked = false;
// (the world's deserialize calls no game hook, and the scene-finished hook fires at the load_scene before it, on the
// template's fields: so this runs at the first tick after a load, the top of its motion, before any body moves)
bool g_copies_unrestored = false;
} // namespace

int g_upgrades_bought = 0;
int g_saves_made = 0;                              // (quick_save: every save written, the player's and the autosave's)
void autosave_enable(bool on) { g_as.on = on; }
int autosave_count() { return g_as.saves; }
const char* autosave_state() {                     // (tests: what it is watching)
    static char s[200];
    std::snprintf(s, sizeof(s), "on %d, room %d, pending %d, forced %d, clock %.0f, next %.0f, settled at %.0f, tick %llu", int(g_as.on), g_as.room,
                  int(g_as.pending), int(g_as.forced), g_as.clock_ms, g_as.next_ok_ms, g_as.settled_at_ms, g_as.tick);
    return s;
}


// SAVE AND QUIT (the playtest, 2026-12-11: "save and quit when I click with mouse does nothing" -- it saved and said so in a line
// the card hid, and stayed). Alone in a browser it saves and goes back to the title, Continue chosen; in a session the house runs
// on for the others (and natively there is no title), so it saves and says so. The autosave's third trigger (2026-12-26)
void save_and_quit(int pe) {
    const bool kept = !quick_save();               // (not saved: it has said why, and the game is not left)
#ifdef __EMSCRIPTEN__
    const bool to_title = kept && net_present_count() <= 1 && net_is_host();
#else
    const bool to_title = false;
#endif
    if (to_title) {
        g_pause_open = false;                      // (the card goes, as its own close would; the house stays paused, below)
        g_pause_sel = 0;
        g_controls_open = false;
        if (sound_panel_open()) sound_panel_set_open(false);
        sfx_event("ui.resume");
        g_title = 1;
        g_behind_is_save = true;
        g_title_card = g_title_credits = false;
        game::world_cmd_game(OP_PAUSE, pe, 1, 0, 0, 0);
        g_title_sel = title_row_enabled(0) ? 0 : 1;
    }
    (void)kept;                                    // ("Saved." is quick_save's own line)
}

void copies_restore() {                                  // a copy is a copy again: peer and is_host came back authored
    if (!g_copies_unrestored) return;
    g_copies_unrestored = false;
    auto& pc = game::W_comps();
    for (u32 i = 0, n = T.player >= 0 ? pc.instance_count(u32(T.player)) : 0; i < n; ++i) {
        auto* q = static_cast<PlayerState*>(pc.instance_state(u32(T.player), i));
        if (q && q->copy_slot > 0) { q->peer = q->copy_slot; q->is_host = 0; }
    }
}
namespace {
void scene_loaded() { g_copies_unrestored = true; g_loaded_unchecked = true; }
bool g_hook4 = (game::game_register_scene_hooks(nullptr, &scene_loaded), true);

} // namespace

void absent_copies_leave() {
    copies_restore();                                     // (if the motion has not already)
    if (!g_loaded_unchecked) return;
    g_loaded_unchecked = false;
#if MM_HAVE_NET
    if (game::world_net_active()) return;
#endif
    for (int slot = 1; slot <= 3; ++slot)
        if (body_for_slot(slot) >= 0) simulacrum_leave(slot);
    // AND NO BOOK HELD BY NOBODY (73f8244c's triage: the copy gone, its book still IM_HELD): a book the save has in a
    // hand whose body is not in the world is let go where it is, as a leave would
    auto& comps = game::W_comps();
    for (u32 i = 0, n = T.item >= 0 ? comps.instance_count(u32(T.item)) : 0; i < n; ++i) {
        const int ie = comps.instance_entity(u32(T.item), i);
        ItemState* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
        if (!it || it->mode != IM_HELD) continue;
        const PlayerState* hp = state_of<PlayerState>(T.player, it->holder);
        if (hp && in_world(it->holder) && hp->held == ie) continue;
        it->holder = -1;
        physics().hold_end(ie);
        item_to_room_at(ie, world_pos(ie));
    }
}

const FrameView& frame_view() { return g_view; }
bool shelving_taught() { return g_ever_shelved; }
void g_view_debug_toggle() { g_debug = !g_debug; }
void journal_set_open(bool on) { g_journal = on; }
void run_panel_set_open(bool on) { g_run_panel = on; }
bool upgrade_panel_open() { return g_upgrade_open; }
bool upgrade_panel_set_open(bool on) { g_upgrade_open = on; return true; }
bool pause_card_open() { return g_pause_open; }
bool any_menu_open() { return menu_open_now(); }
bool title_open() { return g_title == 1; }
bool title_loading() { return g_title == 1 && g_title_loading > 0; }
int title_loading_row() { return title_loading() ? g_title_loading_row : -1; }
int title_loading_percent() { return g_title_loading > 1 ? g_title_hold.percent() : -1; }
const char* title_load_failed() { return g_title_failed; }
int hud_stamp() { return g_scene_epoch * 4 + int(game::W_comps().instance_count(u32(T.hud))); }
bool hold_ready(int kind) { return kind > 0 && kind < 32 && (g_holds >> kind & 1u); }
void held_size(int item, float* thick_m, float* tall_m) { const Held h = held_of(item); *thick_m = h.t; *tall_m = h.h; }   // tests
bool menu_holds_screen() {
    return pause_card_open() || controls_open() || sound_panel_open() || upgrade_panel_open() || bag_panel_open() ||
           craft_panel_open() || g_run_panel || title_open();
}
bool dev_mode() {
#if defined(MM_PUBLIC_BUILD)
    return false;                                         // the public site: never (docs/hosting.md)
#elif defined(__EMSCRIPTEN__)
    static int v = -1;
    if (v < 0) {
        char b[8] = "";
        v = game::world_persist_get("mm.dev", b, int(sizeof(b))) > 0 && b[0] == '1' ? 1 : 0;
    }
    return v == 1;
#else
    return true;                                          // native: the tools and the tests
#endif
}
int title_sel() { return g_title_sel; }
int title_card() { return g_title_card ? g_title_card_sel : -1; }
bool title_credits() { return g_title_credits; }
bool title_notice() { return g_title == 1 && g_title_notice; }
// a title row that can be chosen: Continue with a save, NG+ with a save (it begins only if that save's run has finished),
// Join co-op (its code panel, mm_coop.cpp), Quit only on a desktop build
bool title_row_enabled(int k) {
    switch (k) {
    case 0: return game::world_file_size("mm/quick.sav") > 0;
    case 1: return true;
    case 2: return game::world_file_size("mm/quick.sav") > 0;   // (the save says whether its run finished, on loading)
    case 3: return coop_offered();                        // Join co-op (mm_coop.cpp: the code panel; engine mm/coop-signal)
    case 4: case 5: return true;
    default: return false;
    }
}
bool controls_open() { return g_controls_open; }
int pause_card_sel() { return g_pause_sel; }
bool bag_panel_open() { return g_bag_open; }
const char* item_bag_icon(const ItemDef& d, const ItemState& it) { return bag_icon(d, it); }
bool craft_panel_open() { return g_craft_open; }
bool view_debug() { return g_debug; }

// ---- simulation ----------------------------------------------------------------------------
void player_on_start(int e, PlayerState* p) {
    if (!p->inited) {
        // face the way the object faces: yaw from its rotation's forward (+Z at yaw 0)
        // (fixed point: the yaw whose forward best matches, searched in 4096 steps then refined)
        const bliss::Transform& w = game::W_entities().world(e);
        const Vec3fp f = bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(1) });
        u32 best = 0;
        fp best_dot = fp::from_int(-2);
        for (u32 k = 0; k < 4096; ++k) {
            const u32 a = k << 20;
            const fp d = bliss::fp_sin(a) * f.x + bliss::fp_cos(a) * f.z;
            if (d > best_dot) { best_dot = d; best = a; }
        }
        for (u32 step = 1u << 19; step >= (1u << 12); step >>= 1) {
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                const u32 a = best + u32(sgn) * step;
                const fp d = bliss::fp_sin(a) * f.x + bliss::fp_cos(a) * f.z;
                if (d > best_dot) { best_dot = d; best = a; }
            }
        }
        p->yaw = i32(best);
        p->eye_cur = p->eye_height;
        p->inited = 1;
    }
}

bool find_clear_place(int e, const PlayerState* p, Vec3fp* out);   // "I'm stuck" (below)
void player_cmd(int op, int e, int a, int b, int c) {
    PlayerState* p = state_of<PlayerState>(T.player, e);
    if (!p) return;
    if (op == OP_INTENT) {
        int f, s;
        bool cr;
        unpack_intent(a, &f, &s, &cr);
        p->move_f = f * 1000;
        p->move_s = s * 1000;
        p->crouched = cr ? 1 : 0;
        p->sprinting = intent_sprint(a) && !cr ? 1 : 0;
        if (!p->fit || p->gentle) p->yaw = b;   // a fit turns the body; the player's look waits
        // clamp pitch to the same limit the view uses (bam, signed)
        const i32 lim = i32(double(PITCH_LIMIT) * BAM_PER_RAD);
        p->pitch = c > lim ? lim : (c < -lim ? -lim : c);
        return;
    }
    if (op == OP_SUMMON) {                      // the debug door: the next free slot
        if (p->is_host < 500) return;
        for (int slot = 1; slot < 4; ++slot)
            if (body_for_slot(slot) < 0) { simulacrum_join(slot); return; }
        say(MSG_WARN, "copy_limit", "No more copies come.");
        return;
    }
    if (op == OP_DISMISS) {
        if (p->is_host > 500) return;
        simulacrum_leave(p->peer);
    }
    if (op == OP_UNSTICK) {                     // "I'm stuck": the books, the bag, the run and all else as they are
        Vec3fp at;
        if (!find_clear_place(e, p, &at)) return;
#if MM_HAVE_REGIONS
        game::world_teleport(e, -1, at, game::W_entities().world(e).rot, false);
#else
        game::W_entities().local(e).pos = at;
#endif
        p->vy = 0;
        bring_held_along(p, e);
        return;
    }
    if (op == OP_GOTO) {                        // the debug door: a body put at a point (milli METRES), in the tick
        const Vec3fp at{ milli_fp(UM(a)), milli_fp(UM(b)), milli_fp(UM(c)) };
#if MM_HAVE_REGIONS
        game::world_teleport(e, -1, at, game::W_entities().world(e).rot, false);
#else
        game::W_entities().local(e).pos = at;
#endif
        p->vy = 0;
        bring_held_along(p, e);                 // what it holds comes too (and into the room it lands in)
    }
    if (op == OP_DEBUG_SHELVE) {                // the debug door: the room's books home until it is b % restored
        const int ri = room_idx_at(world_pos(e));
        if (ri < 0) return;
        auto& comps = game::W_comps();
        int total = 0, right = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            if (s->room_idx != ri) continue;
            ++total;
            right += s->status == SLOT_CORRECT ? 1 : 0;
        }
        const int want = (total * b + 99) / 100;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && right < want; ++i) {
            const int it_e = comps.instance_entity(u32(T.item), i);
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->cat < 0 || catalog().items[it->cat].home_room != ri || it->mode == IM_SLOTTED || it->mode == IM_HELD) continue;
            const int slot = shelf_home_slot(it_e);
            const SlotState* s = state_of<SlotState>(T.slot, slot);
            if (!s || s->room_idx != ri || s->occupant >= 0) continue;
            if (!game::W_entities().active_self(it_e)) continue;    // a book still to come is not here to shelve
            // counted as the room counts it (mm_library.cpp, the slots pass): its slot's rule takes it
            const SlotRule* rule = slot_rule(s->rule_idx);
            if (hands_shelve(e, it_e, slot) && rule && slot_rule_accepts(*rule, catalog(), catalog().items[it->cat])) ++right;
        }
        message(MSG_INFO, "Debug: %d of %d places shelved.", right, total);
    }
}

// ---- simulacra (GDD §4.9) ------------------------------------------------------------------------
// A JOIN splits the host: a body from the scene's "Simulacrum Template", beside the host, carrying
// a copy of every host curse. A LEAVE folds it back: what it held is let go, its curses come
// home to the host, the body goes. Both run inside a tick (a command or the engine's peer hook),
// so every peer makes the same body with the same entity id.
int body_for_slot(int slot) {
    auto& comps = game::W_comps();
    if (T.player < 0) return -1;
    for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.player), i);
        const auto* q = static_cast<const PlayerState*>(comps.instance_state(u32(T.player), i));
        if (!in_world(e)) continue;
        if (slot == 0 ? q->is_host > 500 : (q->is_host < 500 && q->peer == slot)) return e;
    }
    return -1;
}

int simulacrum_join(int slot) {
    if (slot <= 0 || slot > 3) return -1;
    const int have = body_for_slot(slot);
    if (have >= 0) return have;
    const int he = body_for_slot(0);
    PlayerState* host = state_of<PlayerState>(T.player, he);
    const int tmpl = find_object("Simulacrum Template");
    if (!host || tmpl < 0) { say(MSG_WARN, "copy_no_room", "No copy comes here."); return -1; }
    const int sim = game::world_instantiate(tmpl, 0);
    if (sim < 0) return -1;
    game::W_entities().set_active(sim, true);
    PlayerState* q = state_of<PlayerState>(T.player, sim);
    if (!q) return -1;
    q->peer = slot;
    q->is_host = 0;
    q->copy_slot = slot;                              // (saved: a load puts peer and is_host back from it)
    q->held = -1;
    q->reading = -1;
    q->yaw = host->yaw;
    q->eye_cur = q->eye_height;
    q->inited = 1;
    // a FAIR COPY: the exemplar's knowledge and spells, its curses (below), its own empty hands and
    // an empty bag of the same size. From here on nothing is shared (GDD §4.9).
    std::memcpy(q->known, host->known, sizeof(q->known));
    std::memcpy(q->journal, host->journal, sizeof(q->journal));
    std::memcpy(q->parts, host->parts, sizeof(q->parts));
    std::memcpy(q->spells, host->spells, sizeof(q->spells));
    std::memcpy(q->upgrades, host->upgrades, sizeof(q->upgrades));
    q->bag_slots = host->bag_slots;
    for (i32& b : q->bag_items) b = -1;
    q->levitate = 0;
    const Vec3fp hp = world_pos(he);
    const Vec3fp side = right_of(u32(host->yaw)) * milli_fp(UM(1000));      // a metre to the side
    game::W_entities().local(sim).pos = physics().move_character(sim, hp, side, milli_fp(q->radius));
    // (no curses go with it: a curse is its book's, acting on whoever holds the book; the director, 2026-11-28)
    say(MSG_INFO, "copy_joins", "A fair copy steps out of you.");
    return sim;
}

void simulacrum_leave(int slot) {
    const int e = slot > 0 ? body_for_slot(slot) : -1;
    PlayerState* p = state_of<PlayerState>(T.player, e);
    if (!p) return;
    const int he = body_for_slot(0);
    PlayerState* host = state_of<PlayerState>(T.player, he);
    if (p->held >= 0) item_release_from(p->held, e);
    for (int k = 0; k < MM_STACK_CAP; ++k) {          // the books it carried under that one: set down at its feet
        const int s = p->stack_items[k];
        p->stack_items[k] = -1;
        if (ItemState* si = state_of<ItemState>(T.item, s)) {
            item_to_room_of(s, e);                     // (stacked in another room: into this one before it is shown)
            game::W_entities().set_active(s, true);
            si->holder = -1;
            si->mode = IM_FALLING;
            physics().teleport(s, world_pos(e) + Vec3fp{ milli_fp(UM(150)) * fp::from_int(k % 3 - 1), milli_fp(UM(400)), fp::from_int(0) },
                               bliss::Quatfp::identity());
        }
    }
    if (host) collate_into(host, he, p, e);          // knowledge, spells, curses and the bag come home
    game::world_destroy_object(e);
}

// "I'M STUCK" (the v0.1.2 playtest's ruling: a way out of a thing like the toppled chair "without having to start the game
// over"). In the sim, for the body that asked alone, and nothing but its place changes. A place will do when the body's own
// capsule is clear there, a floor is under its feet, and from there it can walk half a metre most ways
bool can_stand(const Vec3fp& near_, fp radius, Vec3fp* out) {
    const fp up = milli_fp(UM(300));
    const Vec3fp down{ fp::from_int(0), fp::from_int(-1), fp::from_int(0) };
    const fp d = physics().cast_static(near_ + Vec3fp{ fp::from_int(0), up, fp::from_int(0) }, down, up + milli_fp(UM(600)));
    if (d.raw <= 0 || d >= up + milli_fp(UM(600))) return false;       // inside something, or nothing under it
    const Vec3fp at{ near_.x, near_.y + up - d, near_.z };
    if (!physics().body_fits(at, radius)) return false;
    int ways = 0;
    for (u32 k = 0; k < 8; ++k) {
        const u32 y = k << 29;
        Vec3fp p = at;
        i32 vy = 0;
        for (int t = 0; t < 8; ++t) p = physics().move_character_vy(p, Vec3fp{ bliss::fp_sin(y), fp::from_int(0), bliss::fp_cos(y) } * milli_fp(UM(80)), radius, &vy);
        const Vec3fp went{ p.x - at.x, fp::from_int(0), p.z - at.z };
        if (bliss::fp_length(went) >= milli_fp(UM(400)) && p.y > at.y - milli_fp(UM(600))) ++ways;
    }
    if (ways < 5) return false;
    *out = at;
    return true;
}
bool find_clear_place(int e, const PlayerState* p, Vec3fp* out) {
    const Vec3fp here = world_pos(e);
    const fp radius = milli_fp(p->radius);
    const int room = room_idx_at(here);
    auto far_enough = [&](const Vec3fp& q) { return bliss::fp_length(q - here) > milli_fp(UM(400)); };   // (else it would be no help)
    // 1. where it last walked freely, in this room (or wherever, when it is in none: under a floor, outside the walls)
    if (p->free_set) {
        const Vec3fp f{ milli_fp(p->free_x), milli_fp(p->free_y), milli_fp(p->free_z) };
        if ((room < 0 || room_idx_at(f) == room) && far_enough(f) && can_stand(f, radius, out)) return true;
    }
    // 2. just inside one of this room's doors, the nearest first; 3. the nearest clear floor round about, in this room
    auto& comps = game::W_comps();
    std::vector<std::pair<i64, Vec3fp>> doors;
    Vec3fp vestibule{};
    bool have_vestibule = false;
    const int vest = catalog().find_room("vestibule");
    for (u32 i = 0, n = T.door >= 0 ? comps.instance_count(u32(T.door)) : 0; i < n; ++i) {
        const int de = comps.instance_entity(u32(T.door), i);
        const auto* d = static_cast<const DoorState*>(comps.instance_state(u32(T.door), i));
        const bliss::Transform& w = game::W_entities().world(de);
        Vec3fp at = w.pos + bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) }) * milli_fp(d->spawn);
        at.y = w.pos.y;
        const int dr = room_idx_at(at);
        if (dr == vest && !have_vestibule) { vestibule = at; have_vestibule = true; }
        if (room >= 0 && dr == room) doors.push_back({ i64(fp_milli(bliss::fp_length(at - here))), at });
    }
    std::stable_sort(doors.begin(), doors.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& d : doors) if (far_enough(d.second) && can_stand(d.second, radius, out)) return true;
    for (int r = 1; room >= 0 && r <= 10; ++r)
        for (u32 k = 0; k < 12; ++k) {
            const u32 y = k * 357913941u;
            const Vec3fp q = here + Vec3fp{ bliss::fp_sin(y), fp::from_int(0), bliss::fp_cos(y) } * milli_fp(UM(400) * r + UM(100));
            if (room_idx_at(q) == room && can_stand(q, radius, out)) return true;
        }
    // 4. the Vestibule, inside its first door (its floor cannot be asked while it sleeps: test_slice asks it)
    if (have_vestibule) { *out = vestibule; return true; }
    return false;
}

// THE READING ROOM'S OLD BACK-STAIR LANDING (design ruling, 2026-12-18): the Scriptorium door came down from its 6 m landing to the
// 3 m gallery and the landing and its stair went. A keeper saved standing up there lands at the door's foot, where it opens now
int off_old_landing() {
    int went = 0;
    for (u32 i = 0, n = T.player >= 0 ? game::W_comps().instance_count(u32(T.player)) : 0; i < n; ++i) {
        const int e = game::W_comps().instance_entity(u32(T.player), i);
        const PlayerState* p = state_of<PlayerState>(T.player, e);
        if (!p || !in_world(e)) continue;
        const Vec3fp here = world_pos(e);                                   // the landing: layout x -18..-14, y 4..8, at 6 m
        if (here.x < milli_fp(UM(263900)) || here.x > milli_fp(UM(268100)) || here.z < milli_fp(UM(3900)) || here.z > milli_fp(UM(8100)) ||
            here.y < milli_fp(UM(5400))) continue;
        Vec3fp at;
        if (!can_stand(Vec3fp{ milli_fp(UM(266250)), milli_fp(UM(3000)), milli_fp(UM(6000)) }, milli_fp(p->radius), &at)) continue;
#if MM_HAVE_REGIONS
        game::world_teleport(e, -1, at, game::W_entities().world(e).rot, false);
#else
        game::W_entities().local(e).pos = at;
#endif
        ++went;
    }
    return went;
}
bool step_clear(int body) {
    const PlayerState* p = state_of<PlayerState>(T.player, body);
    if (!p) return false;
    const Vec3fp here = world_pos(body);
    const fp radius = milli_fp(p->radius);
    if (physics().body_fits(here, radius)) return false;
    const int room = room_idx_at(here);
    for (int r = 1; r <= 20; ++r)
        for (u32 k = 0; k < 16; ++k) {
            const u32 y = k * 268435456u;
            const Vec3fp q = here + Vec3fp{ bliss::fp_sin(y), fp::from_int(0), bliss::fp_cos(y) } * milli_fp(UM(150) * r);
            Vec3fp at;
            if (room_idx_at(q) != room || !can_stand(q, radius, &at)) continue;
#if MM_HAVE_REGIONS
            game::world_teleport(body, -1, at, game::W_entities().world(body).rot, false);
#else
            game::W_entities().local(body).pos = at;
#endif
            return true;
        }
    return false;
}

void player_motion(u64) {
    const LibraryState* lib = library();
    auto& comps = game::W_comps();
    if (T.player < 0) return;
    const int hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 10;
    for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.player), i);
        if (!in_world(e)) continue;
        auto* p = static_cast<PlayerState*>(comps.instance_state(u32(T.player), i));
        // curses decide how fast this body can go
        CurseView cv{ p->curse_def, p->curse_src, p->curse_ticks };
        p->speed_milli = curse_speed_milli(cv, catalog().curses, catalog().curse_count);
        body_spells_tick(p, e);
        possession_tick(p, e);
        if (p->levitate > 0) {                            // Levitate: nothing you carry drags you down
            if (--p->levitate == 0) sfx_event("spell.levitate.end");
            if (p->speed_milli < 1000) p->speed_milli = 1000;
            if (ItemState* hi = state_of<ItemState>(T.item, p->held)) hi->hold_lag = 1000;
        }
        // walk
        const bool driven = p->fit && !p->gentle;
        const i32 mf = driven ? p->drive_f : p->move_f, ms = driven ? p->drive_s : p->move_s;
        if (mf != 0 || ms != 0) {
            const u32 y = u32(p->yaw);
            const Vec3fp fwd = { bliss::fp_sin(y), fp::from_int(0), bliss::fp_cos(y) };
            Vec3fp dir = fwd * milli_fp(mf) + right_of(y) * milli_fp(ms);
            dir = bliss::fp_normalize(dir);
            const i64 base = p->crouched ? p->crouch_speed : p->sprinting ? i64(p->walk_speed) * 1800 / 1000 : p->walk_speed;
            const i64 speed = base * p->speed_milli / 1000;
            const fp step = fp::from_ratio(speed, 1000 * i64(hz));
            bliss::Transform& t = game::W_entities().local(e);
            const Vec3fp was = t.pos;
            t.pos = physics().move_character(e, t.pos, dir * step, milli_fp(p->radius));
            // where it walks freely, noted three times a second: the whole step taken, the feet on a floor, the body clear.
            // By the run's own ticks, not the world's: those are other numbers in a replay, and it would part from its hashes
            if (lib && lib->tick_count % (hz >= 3 ? hz / 3 : 1) == 0 && !p->vy) {
                const Vec3fp went{ t.pos.x - was.x, fp::from_int(0), t.pos.z - was.z };
                if (bliss::fp_length(went) * fp::from_int(10) >= step * fp::from_int(9) && physics().body_fits(t.pos, milli_fp(p->radius)) &&
                    physics().cast_static(t.pos + Vec3fp{ fp::from_int(0), milli_fp(UM(50)), fp::from_int(0) },
                                          Vec3fp{ fp::from_int(0), fp::from_int(-1), fp::from_int(0) }, milli_fp(UM(100))) < milli_fp(UM(100))) {
                    p->free_x = fp_milli(t.pos.x); p->free_y = fp_milli(t.pos.y); p->free_z = fp_milli(t.pos.z); p->free_set = 1;
                }
            }
        } else {
            // STANDING STILL, THE GROUND STILL COUNTS (found by the trapdoor check): gravity and the
            // ground check ran only for a walking body, so a keeper idle on a floor that went (the Undercroft trapdoor
            // opening, any surface deactivated), or who let go of the keys mid-fall, hung in the air until a key was pressed.
            // No move, the same check: it stands where it stands, or falls
            bliss::Transform& t = game::W_entities().local(e);
            t.pos = physics().move_character(e, t.pos, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(0) }, milli_fp(p->radius));
        }
        game::W_entities().local(e).rot = yaw_quat(u32(p->yaw));
        // the eye eases to its height (crouching is not a teleport)
        const i32 target = p->crouched ? p->crouch_eye : p->eye_height;
        p->eye_cur += (target - p->eye_cur) / 2;
        if (p->eye_cur - target < 50 && target - p->eye_cur < 50) p->eye_cur = target;
        hands_motion(p, e);
    }
}

// TESTS AND TOOLS: point this client's eyes (presentation: the local look). The next frame sends the turn as an
// ordinary intent, so the body follows as it would a mouse. Radians in milli; pitch up positive.
float look_yaw_now() { return L.yaw; }       // tests: the local look's yaw, radians (grows to the left)
void look_set(int yaw_milli, int pitch_milli) {
    L.yaw = float(yaw_milli) / 1000.f;
    L.pitch = float(pitch_milli) / 1000.f;
    if (L.pitch > PITCH_LIMIT) L.pitch = PITCH_LIMIT;
    if (L.pitch < -PITCH_LIMIT) L.pitch = -PITCH_LIMIT;
}

double pred_stat(int k) {
    if (k == 9) { g_pred_corr_n = g_pred_corr_sum = g_pred_corr_max = g_pred_frames = g_pred_snaps = 0; for (double& v : g_pred_last) v = 0; return 0; }
    return k == 0 ? g_pred_corr_n : k == 1 ? (g_pred_corr_n ? g_pred_corr_sum / g_pred_corr_n : 0) : k == 2 ? g_pred_corr_max
         : k == 3 ? g_pred_frames : k == 4 ? g_pred_snaps : (k >= 5 && k <= 8) ? g_pred_last[k - 5] : 0;
}
char hold_form_of(int e) { return hold_form(e); }   // (tests: the hands' form for a thing)
} // namespace mm

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#if !defined(MM_PUBLIC_BUILD)   // (the test hooks: never on the public site, docs/hosting.md)
extern "C" EMSCRIPTEN_KEEPALIVE void mm_debug_look(int yaw_milli, int pitch_milli) { mm::look_set(yaw_milli, pitch_milli); }
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_look_yaw() { return int(std::lround(mm::L.yaw * 1000.f)); }       // (e2e_touch: which way a drag turned it)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_look_pitch() { return int(std::lround(mm::L.pitch * 1000.f)); }
// (e2e_touch: the keys drawn while playing, where they stand in CSS px: how many, the i-th's middle x (what 0) and y (1), and its key)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_cap_count() { const mm::play::Cap* c; return mm::play::caps(&c); }
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_cap(int i, int what) {
    const mm::play::Cap* c;
    if (i < 0 || i >= mm::play::caps(&c)) return -1;
    return int(what == 0 ? c[i].x + c[i].w * 0.5f : c[i].y + c[i].h * 0.5f);
}
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_cap_key(int i) { const mm::play::Cap* c; return i >= 0 && i < mm::play::caps(&c) ? c[i].key : ""; }
// THE AIM, AS THE HANDS HAVE IT (e2e_shelving): the slot a press of LMB would place into this frame (-1 none), and the
// held book's home slot (-1 none or nothing held)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_aim_slot() { return mm::g_view.what == mm::Q_SLOTS ? mm::g_view.target : -1; }
// (e2e_slot_colours: what the marker says of the slot aimed at -- -1 nothing, 0 another shelf, 1 its shelf, 2 its place)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_slot_colour() { return mm::slot_colour_shown(); }
// (e2e_touch: how far the held thing has been turned by Rotate, in 24ths of a turn)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_hold_turns() {
    const int pe = mm::local_player();
    const mm::PlayerState* p = pe >= 0 ? mm::state_of<mm::PlayerState>(mm::T.player, pe) : nullptr;
    return p ? int(std::llround(double(bliss::u32(p->hold_yaw)) / (4294967296.0 / 24.0))) % 24 : -1;
}
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_home_slot() {
    const int pe = mm::local_player();
    const mm::PlayerState* p = pe >= 0 ? mm::state_of<mm::PlayerState>(mm::T.player, pe) : nullptr;
    return p && p->held >= 0 ? mm::shelf_home_slot(p->held) : -1;
}
// (the hands' shots: their cast once, as Q would play it, without a spell to hand)
// (e2e_pick_stack: what the hands would take; the k-th loose thing of a mesh in the keeper's room, the nearest first; and
//  one laid on its side at a place, its height along +X, as a pile has it)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_target() { return mm::g_view.what == mm::Q_ITEMS ? mm::g_view.target : -1; }
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_loose_of_mesh(int kind, int k) {
    using namespace mm;
    static const char* const MESHES[] = { "SM_Book_CaseBox", "SM_Vol_Octavo_36", "SM_Vol_Octavo_20", "SM_Vol_Quarto_45", "SM_Vol_Folio_45" };
    if (kind < 0 || kind >= 5) return -1;
    const char* mesh = MESHES[kind];
    const int pe = local_player();
    auto& comps = game::W_comps();
    std::vector<std::pair<i64, int>> found;
    if (pe < 0 || T.item < 0 || T.mesh < 0) return -1;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->mode != IM_LOOSE || !in_world(e) || !comps.has(u32(T.mesh), e)) continue;
        const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, 0)));
        if (!m || std::strcmp(m, mesh)) continue;
        if (it->cat < 0 || catalog().items[it->cat].curse >= 0 || catalog().items[it->cat].forbidden != FB_NONE) continue;
        found.push_back({ i64(fp_milli(bliss::fp_length(world_pos(e) - world_pos(pe)))), e });
    }
    std::sort(found.begin(), found.end());
    return k >= 0 && k < int(found.size()) ? found[size_t(k)].second : -1;
}
extern "C" EMSCRIPTEN_KEEPALIVE void mm_debug_lay(int e, int x_milli, int y_milli, int z_milli) {
    using namespace mm;
    if (state_of<ItemState>(T.item, e))
        physics().teleport(e, Vec3fp{ milli_fp(x_milli), milli_fp(y_milli), milli_fp(z_milli) },
                           bliss::Quatfp{ fp::from_int(0), fp::from_int(0), milli_fp(-707), milli_fp(707) });
}
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_page_is_held() { return mm::g_page_is_held ? 1 : 0; }
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_hands_drop() { return int(std::lround(mm::g_hands_drop * 1000.f)); }   // (e2e_pick_stack: mm)
extern "C" EMSCRIPTEN_KEEPALIVE void mm_debug_hands_cast() { mm::g_hands_cast = true; }
// (e2e_hands: the reader's page turn, as PageNext turns it -- world_docview_turn and the hands' read_turn; 1 when it turned)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_page_next() { return mm::debug_page_next(); }
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_hands_text() { return mm::g_hands_dbg; }
// (e2e: the reading view's key plate -- its keys as the HUD set them, and where it was last drawn: x y w h in the 1920x1080 design)
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_reading_keys() { return mm::play::reading_keys_now(); }
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_prompt_plate(int k) { return k >= 0 && k < 4 ? int(std::lround(mm::play::debug_plate()[k])) : 0; }
// (e2e: the engine's UI band, [base, high): a scene whose HUD is marked ui="1" keeps it there, past bliss_high_index; the
//  suites' name and HUD scans walk it too -- tests/lib/e2e_game.js)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_ui_base() { return int(game::W_entities().ui_base()); }
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_ui_high() { return int(game::W_entities().ui_high_index()); }
namespace mm { extern char g_objective_dbg[480]; }
// (e2e: the objectives -- the HUD's line and note this frame -- and how many books Mark Shelf has glowing)
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_objective() { return mm::g_objective_dbg; }
// (e2e_mark_easy: the shelf `item` belongs on, marked, with the whole room's reach or the spell's first)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_mark_home(int item, int whole_room) {
    using namespace mm;
    auto* p = state_of<PlayerState>(T.player, local_player());
    const int home = item >= 0 && state_of<ItemState>(T.item, item) ? shelf_home_slot(item) : -1;
    if (!p) return -1;
    p->mark_slot = home;
    p->mark_what = MARK_SHELF;
    const i32 ids[2] = { i32(fact_hash("mark.ten")), i32(fact_hash("mark.room")) };
    for (i32& u : p->upgrades) if (u == ids[0] || u == ids[1]) u = 0;
    if (whole_room) for (i32 id : ids) for (i32& u : p->upgrades) if (!u) { u = id; break; }
    return home;
}
// (e2e_save_transfer: the keeper's own words in the Vestibule, written (1 some, 2 others) and read back)
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_journal_note(int write) {
    using namespace mm;
    const int room = catalog().find_room("vestibule");
    if (write) journal_note_set(room, write == 1 ? "The words exported,\non two lines." : "Other words.");
    return journal_note(room);
}
// (every e2e that reads the HUD: the words of the text in play, as given, a line each -- its nodes hold them in pieces)
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_play_text() { return mm::play::debug_text(); }
// (the probes that walk the house through its real doors, as a keeper who earned each would: a flag set, an ability known by every
//  body, or a door's whole lock made to hold -- its flags set and its abilities known, the doors it names opened the same way.
//  Returns how many of the lock's terms it could not make true (a puzzle, a room's restoration, ...): 0 the door now opens; -1 no such door)
namespace {
void debug_know(uint32_t h) {
    using namespace mm;
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
        auto* p = static_cast<PlayerState*>(comps.instance_state(u32(T.player), i));
        bool has = false;
        for (i32 x : p->spells) has = has || x == i32(h);
        if (!has) for (i32& x : p->spells) if (!x) { x = i32(h); break; }
    }
}
int debug_hold(int node, int depth) {
    using namespace mm;
    const Catalog& cat = catalog();
    if (node < 0 || depth > 8) return 0;
    const CondNode& c = cat.conds.nodes[node];
    int left = 0;
    switch (c.op) {
    case C_TRUE: return 0;
    case C_ALL: case C_ANY: case C_COUNT:
        for (int k = 0; k < c.kid_count; ++k) left += debug_hold(cat.conds.kids[c.first_kid + k], depth + 1);
        return left;
    case C_FLAG: library_set_flag(cat.names.at(c.a)); return 0;
    case C_KNOWS: debug_know(uint32_t(c.a)); return 0;
    case C_DOOR_OPEN: {
        const int d = cat.find_door_hash(fact_hash(cat.names.at(c.a)));
        return d >= 0 ? debug_hold(cat.doors[d].lock, depth + 1) : 1;
    }
    default: return 1;
    }
}
}  // namespace
extern "C" EMSCRIPTEN_KEEPALIVE void mm_debug_flag(const char* name) { if (name && *name) mm::library_set_flag(name); }
extern "C" EMSCRIPTEN_KEEPALIVE void mm_debug_ability(const char* id) { if (id && *id) debug_know(mm::fact_hash(id)); }
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_door_unlock(const char* door_id) {
    using namespace mm;
    const int d = door_id ? catalog().find_door_hash(fact_hash(door_id)) : -1;
    return d < 0 ? -1 : debug_hold(catalog().doors[d].lock, 0);
}
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_play_canvas() { return mm::menu::play_canvas(); }
// (e2e_mark_shelf: Mark Shelf's last upgrade, given; and how much is marked, a MarkWhat, 0 nothing)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_mark_case(int give) {
    using namespace mm;
    auto* p = state_of<PlayerState>(T.player, local_player());
    if (!p) return -1;
    if (give && !knows_mark_case(p)) for (i32& u : p->upgrades) if (!u) { u = i32(fact_hash("mark.case")); break; }
    return p->mark_slot >= 0 ? int(p->mark_what) : 0;
}
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_mark_glow() { return mm::g_mark_glow_n; }   // (e2e_hands: what the hands play and hold)
// (e2e_hands, FP-12: the held book's sharp cover, "<wanted>|<set>": wanted "" -- none published; set "" -- not yet streamed)
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_held_material() { return mm::g_held_material; }
// (e2e_hands 5d, the spine's decisive test: the held book -- its mesh, material, variant, what it is attached to, its local
//  and world rotation (milli quaternions) and its parent chain by name)
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_held_pose() {
    using namespace mm;
    static char out[640];
    out[0] = 0;
    const int pe = local_player();
    const PlayerState* p = pe >= 0 ? state_of<PlayerState>(T.player, pe) : nullptr;
    const int e = p ? p->held : -1;
    if (e < 0) { std::snprintf(out, sizeof(out), "nothing held"); return out; }
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    const char* mesh = T.mesh >= 0 && comps.has(u32(T.mesh), e) ? game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, 0))) : "";
    const char* mat = T.mesh >= 0 && comps.has(u32(T.mesh), e) ? game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, 6))) : "";
    const int var = T.mesh >= 0 && comps.has(u32(T.mesh), e) ? comps.get_field(u32(T.mesh), e, 8) : -1;
    const bliss::Quatfp lq = ents.local(e).rot, wq = ents.world(e).rot;
    int n = std::snprintf(out, sizeof(out), "held %d %s %s variant %d; attached to %d; local rot %d %d %d %d; world rot %d %d %d %d; parents",
                          e, mesh ? mesh : "", mat ? mat : "", var, game::world_attached_to(e), fp_milli(lq.x), fp_milli(lq.y), fp_milli(lq.z),
                          fp_milli(lq.w), fp_milli(wq.x), fp_milli(wq.y), fp_milli(wq.z), fp_milli(wq.w));
    for (int q = ents.parent(e), k = 0; q > 0 && k < 6 && n < int(sizeof(out)) - 40; q = ents.parent(q), ++k)
        n += std::snprintf(out + n, sizeof(out) - size_t(n), " < %s", object_name(q));
    return out;
}
// (e2e_hands, the right-hand grip's shot: a book shelved in the keeper's room, 0.9 m or more above its feet -- a shelf
//  pickup, pickup_shelf on SOCKET_Grip_R -- the nearest; -1 none. A new game's shelves are bare, so the test first shelves
//  one: mm_debug_shelve_for_pickup. Solo shots only: it skips the command queue)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_shelve_for_pickup() {
    using namespace mm;
    const int pe = local_player();
    if (pe < 0 || T.item < 0 || T.slot < 0) return -1;
    auto& comps = game::W_comps();
    const Vec3fp me = world_pos(pe);
    const int here = room_idx_at(me);                      // (rooms by position: a slot is a bare object)
    // a loose book of this room whose OWN home is here, empty, 0.9-1.5 m up (the lead: shelve it into its own home), the
    // nearest; -3 no loose book, -4 none with such a home, -5 the shelving did not take
    int book = -1, loose = 0;
    i64 best = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        const int e = comps.instance_entity(u32(T.item), i);
        if (!(it->mode == IM_LOOSE || it->mode == IM_FALLING) || it->cat < 0 || !catalog().items[it->cat].is_book) continue;
        if (catalog().items[it->cat].curse >= 0 || catalog().items[it->cat].forbidden != FB_NONE) continue;   // (plain books only)
        // (a loose book from anywhere in the house whose home is here: fp-tests on 183ea883f, the re-authored Vestibule's
        //  own loose books had no empty home 0.9-1.5 m up in it; the shelving brings the book to its home)
        ++loose;
        const int home = shelf_home_slot(e);
        const SlotState* hs = home >= 0 ? state_of<SlotState>(T.slot, home) : nullptr;
        if (!hs || hs->occupant >= 0 || room_idx_at(world_pos(home)) != here) continue;
        const Vec3fp d = world_pos(home) - me;
        if (fp_milli(d.y) < UM(900) || fp_milli(d.y) > UM(1500)) continue;
        const i64 dx = fp_milli(d.x), dz = fp_milli(d.z), dd = dx * dx + dz * dz;
        if (book < 0 || dd < best) { book = e; best = dd; }
    }
    if (!loose) return -3;
    if (book >= 0) return hands_shelve(pe, book, shelf_home_slot(book)) ? book : -5;
    // NO OWN HOME AT SHELF HEIGHT HERE (fp-tests on a25344877: none in the whole house for the re-authored Vestibule): any free
    // slot of this room 0.8-1.8 m above the feet -- high enough that the take plays pickup_shelf -- the nearest, and any
    // loose book that fits it, shelved there (a wrong place is allowed: the player may put a book anywhere it fits)
    int slot = -1;
    best = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        const int se = comps.instance_entity(u32(T.slot), i);
        if (s->occupant >= 0 || room_idx_at(world_pos(se)) != here) continue;
        const Vec3fp d = world_pos(se) - me;
        if (fp_milli(d.y) < UM(800) || fp_milli(d.y) > UM(1800)) continue;
        const i64 dx = fp_milli(d.x), dz = fp_milli(d.z), dd = dx * dx + dz * dz;
        if (slot < 0 || dd < best) { slot = se; best = dd; }
    }
    if (slot < 0) return -4;
    // (a plain book only: no curse, no Forbidden handling -- fp-tests on 208b83dcc: a book shelved WRONG fired its misshelve
    //  curse on the keeper, who was then driven about (sprint_s, a one-shot stuck through the later steps); one the slot's
    //  rule takes first, so nothing is misshelved at all)
    const SlotState* fs = state_of<SlotState>(T.slot, slot);
    const SlotRule* frule = fs ? slot_rule(fs->rule_idx) : nullptr;
    int plain = -1;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        const int e = comps.instance_entity(u32(T.item), i);
        if (!(it->mode == IM_LOOSE || it->mode == IM_FALLING) || it->cat < 0) continue;
        const ItemDef& d = catalog().items[it->cat];
        if (!d.is_book || d.curse >= 0 || d.forbidden != FB_NONE || !slot_fits(slot, e)) continue;
        if (frule && slot_rule_accepts(*frule, catalog(), d)) return hands_shelve(pe, e, slot) ? e : -5;
        if (plain < 0) plain = e;
    }
    if (plain >= 0) return hands_shelve(pe, plain, slot) ? plain : -5;
    return -6;                                              // (no loose book fits the slot)
}
// (e2e_hands 0d: a loose bound volume (SM_Vol_*) in the keeper's room, the nearest; -1 none)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_loose_volume_near() {
    using namespace mm;
    const int pe = local_player();
    if (pe < 0 || T.item < 0 || T.mesh < 0) return -1;
    auto& comps = game::W_comps();
    const Vec3fp me = world_pos(pe);
    const int here = room_idx_at(me);
    int best = -1;
    i64 best_d = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        const int e = comps.instance_entity(u32(T.item), i);
        if (it->mode != IM_LOOSE || !comps.has(u32(T.mesh), e) || room_idx_at(world_pos(e)) != here) continue;
        const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, 0)));
        if (!m || std::strncmp(m, "SM_Vol_", 7)) continue;
        const Vec3fp d = world_pos(e) - me;
        if (fp_milli(d.y) > UM(1200) || fp_milli(d.y) < -UM(300)) continue;      // (on the floor or a table, not a gallery)
        const i64 dx = fp_milli(d.x), dz = fp_milli(d.z), dd = dx * dx + dz * dz;
        if (best < 0 || dd < best_d) { best = e; best_d = dd; }
    }
    return best;
}
// (e2e_mark_shelf and probe_mark_on_shelve: the nearest PLAIN loose book in the keeper's room whose own home is in that
//  room too -- any form, not only the volumes above -- so a test can shelve the tutorial's ten as a player would; no
//  cursed or forbidden one, whose shelving would act on the keeper. `skip` books already tried are passed as a count of
//  how many nearest to pass over)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_plain_book_near(int skip) {
    using namespace mm;
    const int pe = local_player();
    if (pe < 0 || T.item < 0) return -1;
    auto& comps = game::W_comps();
    const Vec3fp me = world_pos(pe);
    const int here = room_idx_at(me);
    std::vector<std::pair<i64, int>> found;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->mode != IM_LOOSE || it->cat < 0 || !catalog().items[it->cat].is_book) continue;
        if (catalog().items[it->cat].curse >= 0 || catalog().items[it->cat].forbidden != FB_NONE) continue;
        const int e = comps.instance_entity(u32(T.item), i);
        if (!in_world(e) || room_idx_at(world_pos(e)) != here) continue;
        const int home = shelf_home_slot(e);
        if (home < 0 || room_idx_at(world_pos(home)) != here) continue;
        const Vec3fp d = world_pos(e) - me;
        const i64 dx = fp_milli(d.x), dz = fp_milli(d.z);
        found.push_back({ dx * dx + dz * dz, e });
    }
    std::sort(found.begin(), found.end());
    return skip >= 0 && skip < int(found.size()) ? found[size_t(skip)].second : -1;
}
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_shelved_book_near() {
    using namespace mm;
    const int pe = local_player();
    if (pe < 0 || T.item < 0) return -1;
    auto& comps = game::W_comps();
    const Vec3fp me = world_pos(pe);
    int best = -1;
    i64 best_d = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        const int e = comps.instance_entity(u32(T.item), i);
        if (it->mode != IM_SLOTTED || it->cat < 0 || !catalog().items[it->cat].is_book || !same_room(e, pe)) continue;
        const Vec3fp d = world_pos(e) - me;
        if (fp_milli(d.y) < UM(900)) continue;
        const i64 dx = fp_milli(d.x), dz = fp_milli(d.z), dd = dx * dx + dz * dz;
        if (best < 0 || dd < best_d) { best = e; best_d = dd; }
    }
    return best;
}   // (e2e_hands: what the hands play and hold)
// (e2e_hands: the held book's layout as opened -- 2 heading left / text right, 1 flowed, 0 not a two-page book -- x 100 + its pages)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_reading_layout() { return mm::g_reading_spread * 100 + mm::g_reading_pages; }
// (lighting's checks, tests/e2e_room_hours.js: the clock on `hours`, as the keeper's bed puts it; solo shots only)
extern "C" EMSCRIPTEN_KEEPALIVE void mm_debug_hours(int hours) { if (hours > 0) mm::sleep_hours(hours); }
// (art's close-ups, tests/e2e_art_closeups.js: every item in the keeper's room identified at once, as reading each would;
//  the library's tick then shows each volume's band and each cover book's own cover. Solo shots only: it skips the command
//  stream, so a session's peers would not see it)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_identify_room() {
    const int pe = mm::local_player();
    if (pe < 0) return 0;
    const int ri = mm::room_idx_at(mm::world_pos(pe));
    auto& comps = game::W_comps();
    int n = 0;
    for (bliss::u32 i = 0, m = comps.instance_count(bliss::u32(mm::T.item)); i < m; ++i) {
        const int e = comps.instance_entity(bliss::u32(mm::T.item), i);
        if (mm::room_idx_at(mm::world_pos(e)) != ri) continue;
        auto* it = static_cast<mm::ItemState*>(comps.instance_state(bliss::u32(mm::T.item), i));
        if (!(it->flags & mm::IF_IDENTIFIED)) { it->flags |= mm::IF_IDENTIFIED; ++n; }
    }
    return n;
}
// tests (probe_smooth.js): local prediction's counters. 0 corrections, 1 their mean size (m), 2 the largest,
// 3 frames predicted, 4 snaps; 9 resets them
extern "C" EMSCRIPTEN_KEEPALIVE double mm_pred_stat(int k) { return mm::pred_stat(k); }
#endif  // !MM_PUBLIC_BUILD
#endif
