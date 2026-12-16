// THE TEXT IN PLAY (src/mm_play_text.cpp): what the prompt and the held thing's pill say. Included by test_slice.cpp; alone:
// MM_SLICE_PLAY_ONLY=1
#include "../src/mm_play_text.h"
static void play_check() {
    // ---- a line in its parts ----
    play::Line l;
    play::split("The Register Case      [LMB] take   [F] read   [RMB] mark this shelf", &l);
    CHECK(!std::strcmp(l.title, "The Register Case") && l.key_count == 3);
    CHECK(!std::strcmp(l.keys[0].cap, "Click") && !std::strcmp(l.keys[0].act, "take") && !std::strcmp(l.keys[1].cap, "F") && !std::strcmp(l.keys[2].act, "mark this shelf"));
    play::split("A Tract [Untitled], I      [D-pad Left] cast", &l);
    CHECK(!std::strcmp(l.title, "A Tract [Untitled], I") && l.key_count == 1 && !std::strcmp(l.keys[0].cap, "D-pad Left"));
    play::split("[F] close", &l);
    CHECK(!l.title[0] && l.key_count == 1);
    play::split("Candle Tree", &l);
    CHECK(!std::strcmp(l.title, "Candle Tree") && l.key_count == 0);
    play::split("", &l);
    CHECK(!l.title[0] && l.key_count == 0);
    // ---- in the house: the letter in hand on its pill; a book aimed at, its prompt ----
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    const auto says = [](const char* what) { return std::strstr(play::debug_text(), what) != nullptr; };
    CHECK(P(g_pl)->held >= 0 && says("[G] drop") && !says("Holding"));
    while (P(g_pl)->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3); }
    CHECK(!says("[G] drop"));
    auto& comps = game::W_comps();
    int looked = 0, last = -1;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && looked < 5; i += 37) {
        const int e = comps.instance_entity(u32(T.item), i);
        if (I(e)->mode != IM_LOOSE || !catalog().items[I(e)->cat].is_book || room_of(e) != room_of(g_pl)) continue;
        go_to(e);
        const float ex = X(g_pl, 0), ey = X(g_pl, 1) + P(g_pl)->eye_cur / 1000.f, ez = X(g_pl, 2);
        const float dx = X(e, 0) - ex, dy = X(e, 1) - ey, dz = X(e, 2) - ez;
        look_set(int(std::atan2(dx, dz) * 1000.f), int(std::atan2(-dy, std::sqrt(dx * dx + dz * dz)) * 1000.f));
        ticks(3);
        if (frame_view().target < 0 || frame_view().what != Q_ITEMS) continue;
        ++looked;
        last = frame_view().target;
        CHECK(says("[LMB] take") && says("[F] read"));
    }
    std::printf("play: %d books aimed at, the last: %s\n", looked, play::debug_text());
    CHECK(looked > 0);
    // ---- nothing while a page is open ----
    if (last >= 0) {
        hands_take(g_pl, last);
        ticks(3);
        game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
        ticks(3);
        CHECK(P(g_pl)->reading >= 0 && !play::debug_text()[0]);
        game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
        ticks(3);
        CHECK(says("[G] drop"));
    }
}
