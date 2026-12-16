// RUN INFO (L; docs/ui/menus.md): this run's time, how far it has got toward each record, and every room restored, when, and
// how long after the one before. A finished run can be watched again from here (K, or the button). The words are writing's (panel-texts run_menu).
#include "mm_menu_frame.h"
#include "mm_world.h"
#include "logic/calendar.h"
#include "logic/knowledge.h"

#include "../bliss/engine/input/input.h"
#include "../bliss/game/game_actions.h"
#include "../bliss/game/world_api.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace mm {
using namespace menu;

namespace {

constexpr int ROWS = 7, HIT_REPLAY = HIT_FIRST, HIT_UP = HIT_FIRST + 1, HIT_DOWN = HIT_FIRST + 2;
int g_top = 0, g_age = 0, g_splits = 0;           // the first room shown; the record is counted afresh now and then
bool g_was_up = false;
RunRecord g_run;

const char* word(char* out, size_t cap, const char* key, const char* fall, std::initializer_list<const char*> kv = {}) {
    char k[64];
    std::snprintf(k, sizeof(k), "run_menu.%s", key);
    return text_of(out, cap, k, fall, kv);
}
// "1:12:08", "31:12"; a finished run and a split tell their tenths too: "31:12.4"
void clock_text(int64_t ticks, bool tenths, char* out, size_t cap) {
    const int hz = std::max(1, game::world_sim_hz());
    const int64_t t = std::max<int64_t>(0, ticks) * 10 / hz, s = t / 10, h = s / 3600;
    int n = h ? std::snprintf(out, cap, "%lld:%02d:%02d", (long long)h, int(s / 60 % 60), int(s % 60)) : std::snprintf(out, cap, "%d:%02d", int(s / 60), int(s % 60));
    if (tenths && n > 0 && size_t(n) < cap) std::snprintf(out + n, cap - size_t(n), ".%d", int(t % 10));
}
float fitted(const char* s, float size, float w, Font f = BODY) { const float has = width_of(s, size, f); return has > w ? size * w / has : size; }
void sheet(float x, float y, float w, float h) {
    Box b;
    b.bg_a = 0.9f; b.border = accent(); b.border_a = 0.38f; b.border_w = 1.f; b.radius = 18.f;
    panel(x, y, w, h, b);
}
void rule(float x, float y, float w) {
    Box b;
    b.bg = accent(); b.bg_a = 0.38f;
    panel(x, y, w, 1.f, b);
}
const char* split_name(const LibraryState* lib, int k, char* out, size_t cap) {
    for (int r = 0; r < catalog().room_count; ++r) if (name_hash(catalog().rooms[r].id) == u32(lib->split_room[k])) return catalog().rooms[r].name;
    return word(out, cap, "split_ending", "The ending");
}

void draw_time(const LibraryState* lib) {
    constexpr float X = 56.f, Y = 130.f, W = 1808.f, H = 216.f;
    char b[96], v[96];
    sheet(X, Y, W, H);
    label(X + 56.f, Y + 42.f, 500.f, 30.f, g_run.finished ? word(b, sizeof(b), "finished", "This run, finished") : word(b, sizeof(b), "this_run", "This run"), 23.f, accent());
    clock_text(g_run.ticks, g_run.finished, v, sizeof(v));
    label(X + 56.f, Y + 70.f, 560.f, 101.f, v, 92.f, TEXT_HI, LEFT, DISPLAY);
    // the facts, from the right: each as wide as its words
    struct Fact { char head[32], value[64]; } f[4];
    int n = 0;
    const ClockNow cn = clock_now_world();
    char num[16];
    std::snprintf(num, sizeof(num), "%d", int(cn.day + 1));
    word(f[n].head, sizeof(f[n].head), "day", "Day"); word(f[n].value, sizeof(f[n].value), "day_value", "{n}, {season}", { "{n}", num, "{season}", season_name(cn.season) }); ++n;
    word(f[n].head, sizeof(f[n].head), "difficulty", "Difficulty"); std::snprintf(f[n].value, sizeof(f[n].value), "%s", difficulty_name(lib->difficulty)); ++n;
    word(f[n].head, sizeof(f[n].head), "house", "House");
    std::snprintf(num, sizeof(num), "%u", unsigned(g_run.seed));
    if (!g_run.seed) word(f[n].value, sizeof(f[n].value), "as_built", "As built");
    else word(f[n].value, sizeof(f[n].value), g_run.set_seed ? "seed_set" : "seed", g_run.set_seed ? "Set seed {seed}" : "Seed {seed}", { "{seed}", num });
    ++n;
    if (g_run.ngplus) { word(f[n].head, sizeof(f[n].head), "game", "Game"); word(f[n].value, sizeof(f[n].value), "ngplus", "New Game Plus"); ++n; }
    float x = X + W - 56.f;
    for (int k = n - 1; k >= 0; --k) {
        const float w = std::max(width_of(f[k].head, 21.f), width_of(f[k].value, 30.f, DISPLAY)) + 4.f;
        x -= w;
        label(x, Y + 72.f, w, 28.f, f[k].head, 21.f, TEXT_LOW);
        label(x, Y + 102.f, w, 40.f, f[k].value, 30.f, TEXT_HI, LEFT, DISPLAY);
        x -= 72.f;
    }
    if (lib->run_end && !replay_playing()) {
        Box bt;
        bt.bg = accent(); bt.bg_a = hovered() == HIT_REPLAY ? 0.88f : 1.f; bt.radius = 28.f; bt.hit = HIT_REPLAY;
        panel(X + 520.f, Y + 80.f, 330.f, 56.f, bt);
        const char* say = word(b, sizeof(b), pad() ? "replay_pad" : "replay", pad() ? "Watch this run  A" : "Watch this run  K");
        label(X + 520.f, Y + 80.f, 330.f, 56.f, say, 19.f, INK, CENTER, DISPLAY, 1.f, 500, 0.04f);
    }
}

void draw_progress() {
    constexpr float X = 56.f, Y = 378.f, W = 888.f, H = 646.f, IX = X + 45.f, IW = W - 90.f;
    char a[96], b[96], n[16], of[16];
    sheet(X, Y, W, H);
    label(IX, Y + 40.f, IW, 32.f, word(a, sizeof(a), "progress", "Progress"), 24.f, accent(), LEFT, DISPLAY, 1.f, 500, 0.04f);
    const struct { const char* key; const char* fall; int got, total; } P[3] = {
        { "books", "Books brought home", int(g_run.books_catalogued), int(g_run.books_total) },
        { "rooms", "Rooms restored", int(g_run.rooms_restored), int(g_run.rooms_total) },
        { "notes", "Pencil notes found", int(g_run.musings_found), int(g_run.musings_total) } };
    for (int k = 0; k < 3; ++k) {
        const float y = Y + 106.f + 82.f * float(k);
        label(IX, y, 500.f, 32.f, word(a, sizeof(a), P[k].key, P[k].fall), 25.f, TEXT_HI);
        std::snprintf(n, sizeof(n), "%d", P[k].got); std::snprintf(of, sizeof(of), "%d", P[k].total);
        label(IX, y, IW, 32.f, word(b, sizeof(b), "of", "{n} of {total}", { "{n}", n, "{total}", of }), 25.f, TEXT_MID, RIGHT);
        Box back;
        back.bg = TEXT; back.bg_a = 0.16f; back.radius = 4.f;
        panel(IX, y + 41.f, IW, 8.f, back);
        const float part = P[k].total > 0 ? std::min(1.f, float(P[k].got) / float(P[k].total)) : 0.f;
        if (part > 0.f) { Box bar; bar.bg = accent(); bar.bg_a = 1.f; bar.radius = 4.f; panel(IX, y + 41.f, std::max(8.f, IW * part), 8.f, bar); }
    }
    label(IX, Y + 360.f, IW, 32.f, word(a, sizeof(a), "records", "Records"), 24.f, accent(), LEFT, DISPLAY, 1.f, 500, 0.04f);
    const uint32_t cats = g_run.finished ? run_categories(g_run) : 0;
    const int ei = g_run.ending ? catalog().find_ending_hash(g_run.ending) : -1;
    const struct { const char* key; const char* fall; uint32_t cat; } R[3] = { { "any_ending", "Any ending", CAT_ANY }, { "all_books", "All books", CAT_ALL_BOOKS }, { "all_rooms", "All rooms", CAT_ALL_ROOMS } };
    for (int k = 0; k < 3; ++k) {
        const float y = Y + 411.f + 59.f * float(k);
        const bool done = (cats & R[k].cat) != 0;
        rule(IX, y, IW);
        label(IX, y + 1.f, 400.f, 58.f, word(a, sizeof(a), R[k].key, R[k].fall), 24.f, TEXT_HI);
        const char* say = k == 0 && ei >= 0 ? catalog().endings[ei].name
                        : done ? word(b, sizeof(b), "done", "done")
                        : k == 0 ? word(b, sizeof(b), "none_tried", "none tried yet")
                        : g_run.finished ? word(b, sizeof(b), "not_reached", "not reached") : word(b, sizeof(b), "in_progress", "in progress");
        const float w = IW - 420.f - (done ? 40.f : 0.f);
        if (done) icon("run.done", IX + IW - 13.f, y + 30.f, 26.f, accent());
        label(IX + 420.f, y + 1.f, w, 58.f, say, fitted(say, 24.f, w), done ? TEXT_HI : TEXT_LOW, RIGHT);
    }
}

void draw_rooms(const LibraryState* lib) {
    constexpr float X = 976.f, Y = 378.f, W = 888.f, H = 646.f, IX = X + 45.f, IW = W - 90.f, TOOK = IX + IW - 210.f;
    char a[96], b[32], n[16], to[16], of[16];
    sheet(X, Y, W, H);
    label(IX, Y + 40.f, IW, 32.f, word(a, sizeof(a), "restored", "Rooms restored"), 24.f, accent(), LEFT, DISPLAY, 1.f, 500, 0.04f);
    if (!g_splits) text(IX, Y + 96.f, IW, word(a, sizeof(a), "none_yet", "None yet. Each room you restore is listed here with its time."), 25.f, TEXT_MID);
    else {
        label(IX, Y + 90.f, 300.f, 28.f, word(a, sizeof(a), "room", "Room"), 20.f, TEXT_LOW);
        label(TOOK - 190.f, Y + 90.f, 190.f, 28.f, word(a, sizeof(a), "since", "Since last"), 20.f, TEXT_LOW, RIGHT);
        label(IX + IW - 200.f, Y + 90.f, 200.f, 28.f, word(a, sizeof(a), "at", "At"), 20.f, TEXT_LOW, RIGHT);
        for (int r = 0; r < ROWS && g_top + r < g_splits; ++r) {
            const int k = g_top + r;
            const float y = Y + 128.f + 61.f * float(r);
            rule(IX, y, IW);
            const char* nm = split_name(lib, k, a, sizeof(a));
            label(IX, y + 1.f, 390.f, 60.f, nm, fitted(nm, 25.f, 390.f), TEXT_HI);
            clock_text(int64_t(lib->split_tick[k]) - (k ? lib->split_tick[k - 1] : 0), true, b, sizeof(b));
            label(TOOK - 190.f, y + 1.f, 190.f, 60.f, b, 24.f, TEXT_MID, RIGHT);
            clock_text(lib->split_tick[k], true, b, sizeof(b));
            label(IX + IW - 200.f, y + 1.f, 200.f, 60.f, b, 24.f, accent(), RIGHT, DISPLAY);
        }
    }
    const int togo = std::max(0, int(g_run.rooms_total - g_run.rooms_restored));
    std::snprintf(n, sizeof(n), "%d", togo);
    label(IX, Y + H - 68.f, 400.f, 28.f, togo == 1 ? word(a, sizeof(a), "to_go_one", "1 room to go") : togo ? word(a, sizeof(a), "to_go", "{n} rooms to go", { "{n}", n }) : word(a, sizeof(a), "to_go_none", "Every room is restored"), 21.f, TEXT_LOW);
    if (g_splits > ROWS) {                                // the list is longer than its box: where it stands, and its two arrows
        std::snprintf(n, sizeof(n), "%d", g_top + 1); std::snprintf(to, sizeof(to), "%d", std::min(g_splits, g_top + ROWS)); std::snprintf(of, sizeof(of), "%d", g_splits);
        label(IX + IW - 380.f, Y + H - 68.f, 268.f, 28.f, word(a, sizeof(a), "shown", "{from} to {to} of {total}", { "{from}", n, "{to}", to, "{total}", of }), 21.f, TEXT_LOW, RIGHT);
        for (int k = 0; k < 2; ++k) {
            const bool can = k ? g_top + ROWS < g_splits : g_top > 0;
            const float cx = IX + IW - 70.f + 50.f * float(k), cy = Y + H - 54.f, d = k ? 4.f : -4.f;
            Box c;
            c.radius = 20.f; c.border = accent(); c.border_w = 1.f; c.border_a = can && hovered() == (k ? HIT_DOWN : HIT_UP) ? 1.f : 0.38f; c.hit = can ? (k ? HIT_DOWN : HIT_UP) : 0;
            panel(cx - 20.f, cy - 20.f, 40.f, 40.f, c);
            const Rgb fg = can ? TEXT_HI : EDGE;
            line(cx - 7.f, cy - d, cx, cy + d, 2.5f, fg); line(cx, cy + d, cx + 7.f, cy - d, 2.5f, fg);
        }
    }
}

uint32_t signature(const LibraryState* lib) {
    uint32_t h = 2166136261u;
    auto mix = [&](uint32_t x) { h = (h ^ x) * 16777619u; };
    mix(uint32_t(g_run.ticks / std::max(1, game::world_sim_hz()))); mix(g_run.finished ? 1u : 0u); mix(g_run.ending);
    mix(uint32_t(g_run.books_catalogued)); mix(uint32_t(g_run.rooms_restored)); mix(uint32_t(g_run.musings_found));
    mix(uint32_t(g_splits)); mix(uint32_t(g_top)); mix(uint32_t(clock_now_world().day)); mix(uint32_t(lib->difficulty)); mix(replay_playing() ? 1u : 0u);
    const Rgb a = accent();
    mix(uint32_t(a.r * 255.f) << 16 | uint32_t(a.g * 255.f) << 8 | uint32_t(a.b * 255.f));
    return h;
}

} // namespace

void menu_run(const bliss::InputSystem& in, bool up, bool* close) {
    const LibraryState* lib = library();
    if (!up || !lib) { g_was_up = false; return; }
    if (!g_was_up) g_age = 0;
    if (g_age-- <= 0) { g_age = 60; g_run = run_record(); }      // (it counts every book in the house: once a second or so)
    g_run.ticks = lib->run_end ? lib->run_end : lib->run_ticks;
    g_splits = 0;
    while (g_splits < MM_SPLIT_CAP && lib->split_room[g_splits]) ++g_splits;
    const int last = std::max(0, g_splits - ROWS);
    if (!g_was_up) { g_was_up = true; g_top = last; }      // (the newest are the ones looked for)
    static unsigned short a_prev = 0xFFFF, a_next = 0xFFFF, a_replay = 0xFFFF;
    if (a_prev == 0xFFFF) { a_prev = game::game_action_id("PagePrev"); a_next = game::game_action_id("PageNext"); a_replay = game::game_action_id("Replay"); }
    auto nav = [&](int verb) { return game::world_nav_active() && game::world_nav_pressed(verb); };
    auto key = [&](unsigned short a) {
        for (u32 i = 0; i < in.event_count(); ++i) if (a != 0xFFFF && in.events()[i].action == a && in.events()[i].type == bliss::EV_PRESSED) return true;
        return false;
    };
    if (nav(game::NAV_UP_V)) --g_top;
    if (nav(game::NAV_DOWN_V)) ++g_top;
    if (key(a_prev)) g_top -= ROWS;
    if (key(a_next)) g_top += ROWS;
    g_top = std::max(0, std::min(g_top, last));
    bool watch = key(a_replay) || nav(game::NAV_ACCEPT_V);
    bool dirty = menu::frame(RUN, signature(lib));
    if (const int hit = clicked()) {
        dirty = true;
        if (hit == HIT_CLOSE) *close = true;
        else if (hit == HIT_REPLAY) watch = true;
        else if (hit == HIT_UP && g_top > 0) { --g_top; sfx_event("ui.click"); }
        else if (hit == HIT_DOWN && g_top < last) { ++g_top; sfx_event("ui.click"); }
    }
    if (watch && lib->run_end && !replay_playing()) { *close = true; replay_play("mm/replay.mmr", true); return; }
    if (!dirty || !menu::open()) return;
    char title[48], cw[24];
    menu::begin(word(title, sizeof(title), "title", "Run Info"), word(cw, sizeof(cw), "close", "Close"), pad() ? "B" : "L");
    draw_time(lib);
    draw_progress();
    draw_rooms(lib);
    menu::end();
}

} // namespace mm
