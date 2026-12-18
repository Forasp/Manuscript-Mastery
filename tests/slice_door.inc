// THROUGH A DOOR THE SCREEN STAYS BLACK UNTIL THE ROOM IS IN (src/logic/passage_fade.h), as a page that streams sees it: the test
// plays the page (world_regions_ready's counts, bliss_regions_judge_set). While black no key walks, turns or takes; Esc brings the
// pause card, which can be seen; the run's clock goes on. MM_SLICE_DOOR=1 runs this alone, in seconds. Included by test_slice.cpp
extern "C" {
void bliss_view_judged(int on);
int bliss_regions_asked();
void bliss_regions_judge_set(int in, int done, int total);
void bliss_actions_begin(const char* project);
int bliss_actions_add(const char* name, const char* desc, const char* keys, const char* handler);
int bliss_actions_axis(const char* name, float per_count, float per_second);
void bliss_actions_commit();
void bliss_actions_reset();
void bliss_input_key(unsigned code_hash, int down);
void bliss_input_mouse_delta(float dx, float dy);
}
namespace mm { bool controls_open(); bool bag_panel_open(); }
static unsigned door_key(const char* code) { unsigned h = 2166136261u; for (; *code; ++code) { h ^= (unsigned char)*code; h *= 16777619u; } return h; }
static void door_hold_check() {
    const std::string vest = "Room: Vestibule", read = "Room: Reading Room";
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(20);
    bliss_actions_begin("ManuscriptMastery");
    bliss_actions_add("Forward", "", "KeyW", "");
    bliss_actions_add("Pause", "", "Escape", "");
    bliss_actions_add("Bag", "", "KeyB", "");
    bliss_actions_add("LookX", "", "MouseX", "");
    bliss_actions_axis("LookX", 0.12f, 180.f);
    bliss_actions_commit();
    game::world_pointer_lock(true);
    bliss_pointer_lock_feed(1);
    ticks(3);
    bliss_view_judged(1);
    bool in = false;
    // real time: the wait is by the frame's clock, which natively is the wall's
    const auto now = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const auto frame = [&] {
        const double t0 = now();
        bliss_frame(16.0);
        if (bliss_regions_asked()) bliss_regions_judge_set(in ? 1 : 0, in ? 9 : 3, 9);
        while (now() - t0 < 16.0) {}
    };
    const auto frames = [&](int n) { for (int k = 0; k < n; ++k) frame(); };
    const auto key = [&](const char* code) { bliss_input_key(door_key(code), 1); frames(2); bliss_input_key(door_key(code), 0); frames(2); };
    // put down in the other room as a door does it (a door's own lock is another section's)
    const auto go = [&](const std::string& room) {
        const int r = E(room.c_str());
        game::world_set_pos_milli(g_pl, mu(X(r, 0)), mu(0), mu(X(r, 2)));
        ++P(g_pl)->travels;
        for (int k = 0; k < 10 && frame_view().fade < 1.f; ++k) frame();
        CHECK(frame_view().fade == 1.f);
    };
    const auto black_for = [&](double most) { const double t0 = now(); while (frame_view().fade >= 1.f && now() - t0 < most) frame(); return now() - t0; };
    const int fade = game::W_comps().instance_count(u32(T.hud)) ? static_cast<const HudState*>(game::W_comps().instance_state(u32(T.hud), 0))->fade : -1;
    const int shade = E("HUD Pause"), card = E("HUD Pause Card");
    CHECK(fade >= 0 && shade >= 0 && card >= 0);
    const auto alpha = [&](int e) { return bliss_ui_get(e, 15 /* UIF_BG_A */); };

    // ---- the keys do work here, before any door ----
    in = true;
    frames(40);
    {
        const float x = X(g_pl, 0), z = X(g_pl, 2), y = look_yaw_now();
        bliss_input_key(door_key("KeyW"), 1); frames(30); bliss_input_key(door_key("KeyW"), 0); frames(4);
        CHECK(std::hypot(X(g_pl, 0) - x, X(g_pl, 2) - z) > 0.3f);
        bliss_input_mouse_delta(200.f, 0.f); frames(2);
        CHECK(std::fabs(look_yaw_now() - y) > 0.05f);
        key("KeyB"); CHECK(bag_panel_open()); key("KeyB"); CHECK(!bag_panel_open());
    }
    // ---- a room not in: black, and nothing walks, turns or opens ----
    in = false;
    go(read);
    const i64 run0 = library()->run_ticks;
    {
        const float x = X(g_pl, 0), z = X(g_pl, 2), y = look_yaw_now();
        bliss_input_key(door_key("KeyW"), 1);
        bliss_input_mouse_delta(200.f, 0.f);
        frames(30);
        key("KeyB");
        CHECK(!bag_panel_open());
        CHECK(std::hypot(X(g_pl, 0) - x, X(g_pl, 2) - z) < 0.02f);
        CHECK(look_yaw_now() == y);
        CHECK(frame_view().fade == 1.f && alpha(fade) == 1.f);
        CHECK(library()->run_ticks > run0);                      // the run's clock goes on
        // Esc: the card, over the black and not under it; Resume's key again, and the black is as it was
        key("Escape");
        CHECK(pause_card_open() && library()->paused);
        CHECK(alpha(fade) == 0.f && alpha(shade) == 1.f && bliss_ui_get(shade, 0) > 0.5f && bliss_ui_get(card, 0) > 0.5f);
        key("Escape");
        CHECK(!pause_card_open());
        frames(2);
        CHECK(!library()->paused);
        CHECK(frame_view().fade == 1.f && alpha(fade) == 1.f && bliss_ui_get(shade, 0) < 0.5f);
        // ---- it comes in: up from black, and the key still held walks ----
        in = true;
        const double told = black_for(1000.0);
        CHECK(told < 150.0);
        frames(40);
        CHECK(frame_view().fade == 0.f && alpha(fade) == 0.f);
        CHECK(std::hypot(X(g_pl, 0) - x, X(g_pl, 2) - z) > 0.1f);
        bliss_input_key(door_key("KeyW"), 0);
        frames(4);
    }
    // ---- a room that is in already: hardly any wait; one that never comes: 4 s ----
    in = true;
    go(vest);
    const double quick = black_for(1000.0);
    CHECK(quick < 150.0);
    frames(40);
    in = false;
    go(read);
    const double most = black_for(8000.0);
    CHECK(most > 3500.0 && most < 4500.0);
    std::printf("a door: black %.0f ms for a room that is in already, %.0f ms for one that never comes\n", quick, most);
    frames(40);
    CHECK(frame_view().fade == 0.f);
    // ---- as it was: a shell that has everything, in the Vestibule ----
    bliss_view_judged(0);
    go(vest);
    frames(40);
    CHECK(frame_view().fade == 0.f);
    game::world_pointer_lock(false);
    bliss_pointer_lock_feed(0);
    bliss_actions_reset();
    frames(4);
    if (pause_card_open()) { key("Escape"); }
}
