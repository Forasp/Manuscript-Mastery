// THE ROOM'S MOMENTS: mm_play_moments.h. Round 2 (build/ui-redesign/round2, PlayRestored): the name in Cinzel at 66 px, letter-spaced,
// a 320 px brass rule, "Restored" at 32 px in the accent, on a dark plate that fades out at its edges; the top of it 300 px down.
#include "mm_play_moments.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../bliss/engine/ui/ui.h"
#include "../bliss/game/world_api.h"
#include "mm_menu_frame.h"
#include "mm_play_text.h"
#include "mm_world.h"

namespace mm {
namespace moments {

namespace {
using menu::Rgb;
using menu::hex;

struct Moment { std::string title, line; int room = -1; };   // room: a first entry's room (-1 any other moment)
constexpr float SHOW_MS = 4000.f, IN_MS = 450.f, OUT_MS = 700.f;
constexpr float W = 1920.f, H = 1080.f, TOP = 300.f, NAME = 66.f, LINE = 32.f, RULE_W = 320.f;
constexpr Rgb TEXT_HI = hex(0xF3ECDA);

std::vector<Moment> g_queue;                      // waiting, the oldest first
Moment g_up;                                      // up now (title "" none)
float g_ms = 0.f;                                 // how long it has been up, counted only while it can be seen
int g_gen = -1;                                   // the world the memory below is of
bool g_based = false;                             // its baseline is taken
bool g_seen[128] = {};                            // rooms seen, as last looked
int g_room = -1, g_room_pct = 0;                  // the room the keeper was in last frame, and its restoration then

// the canvas: a plate, the name, the rule, the second line
int g_canvas = -1, g_stamp = -1, g_plate = -1, g_name = -1, g_rule = -1, g_line = -1;

void set(int id, int f, float v) { if (id >= 0) game::world_ui_set(id, f, v); }
void rgba(int id, int f0, Rgb c, float a) { set(id, f0, c.r); set(id, f0 + 1, c.g); set(id, f0 + 2, c.b); set(id, f0 + 3, a); }
void at(int id, float x, float y, float w, float h) {
    for (int f : { bliss::UIF_ANCHOR_MIN_X, bliss::UIF_ANCHOR_MIN_Y, bliss::UIF_ANCHOR_MAX_X, bliss::UIF_ANCHOR_MAX_Y }) set(id, f, 0.f);
    set(id, bliss::UIF_OFFSET_L, x); set(id, bliss::UIF_OFFSET_T, y);
    set(id, bliss::UIF_OFFSET_R, -(x + w)); set(id, bliss::UIF_OFFSET_B, -(y + h));      // (measured inward)
}
void show(bool on) {
    set(g_canvas, bliss::UIF_VISIBLE, on ? 1.f : 0.f);
    static int was = -1;                          // the prompt over the crosshair steps aside while a name is up (play::quiet: it
    if (int(on) != was) { was = int(on); play::quiet(on); }      //  fades, and its keys still work)
}

bool make() {
    auto& ents = game::W_entities();
    if (g_canvas >= 0 && g_stamp == hud_stamp() && ents.is_object(g_canvas)) return true;
    g_stamp = hud_stamp();
    g_canvas = game::world_ui_add(-1, bliss::UI_CANVAS);
    if (g_canvas < 0) return false;
    set(g_canvas, bliss::UIF_REF_W, W); set(g_canvas, bliss::UIF_REF_H, H); set(g_canvas, bliss::UIF_SCALE_MODE, 2.f);
    const int stage = game::world_ui_add(g_canvas, bliss::UI_PANEL);     // the 1920x1080 design, centred on the screen
    game::world_set_object_name(stage, "Room Moment");                   // (named: tests/slice_menus.inc leaves this passing card out)
    for (int f : { bliss::UIF_ANCHOR_MIN_X, bliss::UIF_ANCHOR_MIN_Y, bliss::UIF_ANCHOR_MAX_X, bliss::UIF_ANCHOR_MAX_Y }) set(stage, f, 0.5f);
    set(stage, bliss::UIF_OFFSET_L, -W / 2); set(stage, bliss::UIF_OFFSET_T, -H / 2);
    set(stage, bliss::UIF_OFFSET_R, -W / 2); set(stage, bliss::UIF_OFFSET_B, -H / 2);
    for (int f : { bliss::UIF_BG_A, bliss::UIF_BORDER_W, bliss::UIF_BORDER_A, bliss::UIF_INTERACTIVE }) set(stage, f, 0.f);
    g_plate = game::world_ui_add(stage, bliss::UI_PANEL);
    game::world_ui_set_image(g_plate, "play_moment_plate");              // dark at its middle, gone at its edges
    set(g_plate, bliss::UIF_BORDER_W, 0.f); set(g_plate, bliss::UIF_BG_A, 0.f);
    g_name = game::world_ui_add(stage, bliss::UI_TEXT);
    game::world_ui_set_font(g_name, "Cinzel");
    set(g_name, bliss::UIF_TEXT_SIZE, NAME); set(g_name, bliss::UIF_ALIGN, 1.f); set(g_name, bliss::UIF_TEXT_WEIGHT, 500.f);
    set(g_name, bliss::UIF_LETTER_SPACING, 0.06f);
    g_rule = game::world_ui_add(stage, bliss::UI_PANEL);
    set(g_rule, bliss::UIF_BORDER_W, 0.f);
    g_line = game::world_ui_add(stage, bliss::UI_TEXT);
    game::world_ui_set_font(g_line, "Cormorant");
    set(g_line, bliss::UIF_TEXT_SIZE, LINE); set(g_line, bliss::UIF_ALIGN, 1.f); set(g_line, bliss::UIF_TEXT_WEIGHT, 500.f);
    for (int id : { g_canvas, stage, g_plate, g_name, g_rule, g_line }) set(id, bliss::UIF_INTERACTIVE, 0.f);
    show(false);
    return true;
}

void add(Moment&& m) {
    for (const Moment& q : g_queue) if (q.title == m.title && q.line == m.line) return;
    if (g_up.title == m.title && g_up.line == m.line) return;
    g_queue.push_back(std::move(m));
}

// what the simulation says now, against last frame
void look(int body) {
    if (g_gen != g_hands_scene_gen) { g_gen = g_hands_scene_gen; g_based = false; g_queue.clear(); g_up = Moment{}; }
    const Catalog& cat = catalog();
    const int re = body >= 0 && in_world(body) ? room_at(world_pos(body)) : -1;
    const RoomState* r = re >= 0 ? state_of<RoomState>(T.room, re) : nullptr;
    const int ri = r && r->room_idx >= 0 && r->room_idx < 128 && r->room_idx < cat.room_count ? r->room_idx : -1;
    const int pct = r ? int(r->restoration) : 0;
    if (!g_based) {                               // a world just loaded, or a new game: what is so already makes nothing
        if (!library()) return;
        for (int i = 0; i < 128; ++i) g_seen[i] = room_seen(i);
        g_room = ri; g_room_pct = pct; g_based = true;
        return;
    }
    for (int i = 0; i < 128 && i < cat.room_count; ++i) {
        const bool s = room_seen(i);
        if (s && !g_seen[i]) add(Moment{ cat.rooms[i].name, "", i });  // entered for the first time
        g_seen[i] = s;
    }
    if (ri >= 0 && ri == g_room && g_room_pct < 100 && pct >= 100) {  // restored while the keeper is in it
        char t[64];
        const std::string name = cat.rooms[ri].name;
        for (size_t i = 0; i < g_queue.size(); ++i)                    // (it outranks its own first entry)
            if (g_queue[i].title == name && g_queue[i].line.empty()) { g_queue.erase(g_queue.begin() + long(i)); break; }
        if (g_up.title == name && g_up.line.empty()) g_ms = std::fmax(g_ms, SHOW_MS - OUT_MS);
        add(Moment{ name, text_of(t, sizeof(t), "hud.room_restored", "Restored") });
    }
    // A ROOM'S NAME IS FOR WHILE THE KEEPER IS IN IT (fp-tests 2026-12-18: through the Reading Room's gallery door within a breath of
    // coming in, the Scriptorium was greeted by "The Reading Room", still waiting for the screen): on into another room, any first
    // entry of a room left behind goes from the queue, and one up now fades out. (Between rooms, -1, nothing is dropped)
    if (ri >= 0 && ri != g_room) {
        for (size_t i = g_queue.size(); i-- > 0;)
            if (g_queue[i].room >= 0 && g_queue[i].room != ri) g_queue.erase(g_queue.begin() + long(i));
        if (g_up.room >= 0 && g_up.room != ri) g_ms = std::fmax(g_ms, SHOW_MS - OUT_MS);
    }
    g_room = ri; g_room_pct = pct;
}
} // namespace

void frame(float dt_ms, int body, bool busy) {
    look(body);
    if (!make()) return;
#if defined(MM_HAVE_TEXT_FLOOR)
    {   // SMALL SCREENS (round 2, the lead): under 900 px tall every word on screen draws at 15 px or more. The engine takes the
        // larger of this and the player's own minimum, and this is never saved: the player's setting is theirs
        static float floor_now = -1.f;
        float r[4];
        const float want = game::world_ui_rect(g_canvas, r) && r[3] > 0.f && r[3] < 900.f ? 15.f : 0.f;
        if (want != floor_now) { floor_now = want; game::world_ui_set_min_text_floor(want); }
    }
#endif
    if (g_up.title.empty()) {
        if (busy || g_queue.empty()) { show(false); return; }
        g_up = std::move(g_queue.front());
        g_queue.erase(g_queue.begin());
        g_ms = 0.f;
    }
    if (busy) { show(false); return; }            // it waits, unseen, and its time with it
    g_ms += dt_ms;
    if (g_ms >= SHOW_MS) { g_up = Moment{}; show(false); return; }
    const bool calm = game::world_reduced_motion();
    const float a = g_ms < IN_MS ? g_ms / IN_MS : g_ms > SHOW_MS - OUT_MS ? (SHOW_MS - g_ms) / OUT_MS : 1.f;
    const float rise = calm ? 0.f : (1.f - std::fmin(1.f, g_ms / IN_MS)) * 10.f;      // it settles a few pixels as it comes
    const bool second = !g_up.line.empty();
    const float tw = menu::width_of(g_up.title.c_str(), NAME, menu::DISPLAY, 0.06f);
    const float w = std::fmax(tw, second ? RULE_W : 0.f) + 220.f;
    const float h = 40.f + NAME * 1.2f + (second ? 16.f + 1.f + 14.f + LINE * 1.2f : 0.f) + 44.f;
    const float x = W / 2.f - w / 2.f, y = TOP + rise;
    const Rgb acc = menu::accent();
    at(g_plate, x, y, w, h); rgba(g_plate, bliss::UIF_IMG_R, Rgb{ 1.f, 1.f, 1.f }, a);
    float yy = y + 40.f;
    game::world_ui_set_text(g_name, g_up.title.c_str());
    at(g_name, x, yy, w, NAME * 1.2f); rgba(g_name, bliss::UIF_FG_R, TEXT_HI, a);
    yy += NAME * 1.2f + 16.f;
    set(g_rule, bliss::UIF_VISIBLE, second ? 1.f : 0.f); set(g_line, bliss::UIF_VISIBLE, second ? 1.f : 0.f);
    if (second) {
        at(g_rule, W / 2.f - RULE_W / 2.f, yy, RULE_W, 1.f); rgba(g_rule, bliss::UIF_BG_R, acc, a);
        yy += 1.f + 14.f;
        game::world_ui_set_text(g_line, g_up.line.c_str());
        at(g_line, x, yy, w, LINE * 1.2f); rgba(g_line, bliss::UIF_FG_R, acc, a);
    }
    show(true);
}

void debug_show(const char* title, const char* line) { if (title && *title) add(Moment{ title, line ? line : "" }); }
const char* debug_title() { return g_up.title.c_str(); }
const char* debug_line() { return g_up.line.c_str(); }
int debug_waiting() { return int(g_queue.size()); }

} // namespace moments
} // namespace mm

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#if !defined(MM_PUBLIC_BUILD)   // (the test hooks: never on the public site, docs/hosting.md)
// (tests/e2e_play_display.js: a moment on demand, for its pictures; and what is up)
extern "C" EMSCRIPTEN_KEEPALIVE void mm_debug_moment(const char* title, const char* line) { mm::moments::debug_show(title, line); }
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_moment_title() { return mm::moments::debug_title(); }
// (and a line of speech, as the voice gives one: the captions' speech style)
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_speech(const char* text, int ms) { return game::world_caption_next(0, text, ms); }
#endif
#endif
