// THE TEXT IN PLAY (src/mm_play_text.cpp): what the prompt and the held thing's pill say. Included by test_slice.cpp; alone:
// MM_SLICE_PLAY_ONLY=1
#include "../src/mm_menu_frame.h"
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
        CHECK(P(g_pl)->reading >= 0 && !says("[G] drop") && !says("[LMB]") && !says("Spell:"));
        game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
        ticks(3);
        CHECK(says("[G] drop"));
    }
    // ---- MESSAGES: at most three, the oldest goes; the same words count up, a warning too; Enter's skip clears them ----
    const auto lines = [&](const char* what) { int n = 0; for (const char* p = play::debug_text(); (p = std::strstr(p, what)) != nullptr; ++p) ++n; return n; };
    while (P(g_pl)->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3); }
    look_set(0, -1200);                                                          // (at the ceiling: nothing aimed at)
    ticks(3);
    play::skip();
    for (const char* m : { "One.", "Two.", "Three.", "Four." }) message(MSG_INFO, "%s", m);
    ticks(1);
    CHECK(!says("One.") && says("Two.") && says("Three.") && says("Four."));
    play::skip();
    for (int k = 0; k < 3; ++k) { message(MSG_WARN, "Your hands are full."); ticks(5); }
    CHECK(lines("Your hands are full.") == 1 && says("Your hands are full.  (3)"));
    message(MSG_INFO, "A title\nand its second line");
    ticks(1);
    CHECK(says("A title\nand its second line"));
    ticks(90);
    CHECK(!says("Your hands are full.") && !play::messages_up());                // (they go by themselves)
    // ---- a tip waits for all that, and comes when it is quiet ----
    play::tip("A tip.");
    message(MSG_INFO, "Busy.");
    ticks(1);
    CHECK(play::tip_waits());
    play::skip();
    // ---- A STORY: told by what is looked at it stands under the crosshair, not among the cards; from nowhere, it is a card ----
    message(MSG_PUZZLE, "From afar.");
    ticks(1);
    CHECK(says("From afar.") && play::messages_up());
    play::skip();
    // ---- EXAMINE: up while the thing is looked at, gone when it is not, and gone when asked for again ----
    auto look_at = [&](int e) {
        go_to(e);
        const float ex = X(g_pl, 0), ey = X(g_pl, 1) + P(g_pl)->eye_cur / 1000.f, ez = X(g_pl, 2);
        const float dx = X(e, 0) - ex, dy = X(e, 1) - ey, dz = X(e, 2) - ez;
        look_set(int(std::atan2(dx, dz) * 1000.f), int(std::atan2(-dy, std::sqrt(dx * dx + dz * dz)) * 1000.f));
        ticks(3);
        return frame_view().target;
    };
    if (const int t = last >= 0 ? look_at(last) : -1; t >= 0) {
        play::examine("The thing", "What it says of itself.", t);
        ticks(100);
        CHECK(says("The thing: What it says of itself."));
        look_set(0, -1200);
        ticks(6);
        CHECK(!says("What it says of itself."));
        look_at(last);
        play::examine("The thing", "What it says of itself.", t);
        ticks(1);
        play::examine("The thing", "What it says of itself.", t);
        ticks(1);
        CHECK(!says("What it says of itself."));
        message(MSG_PUZZLE, "Told by the thing.");
        ticks(1);
        CHECK(says("Told by the thing."));
    } else CHECK(false);
    play::skip();
    // ---- the chips: what to do, and the spell chosen with its cost; nothing of either over a menu's words ----
    ticks(2);
    CHECK(objective_current() >= 0 && says(catalog().objectives[objective_current()].text));
    // ---- a full-screen menu puts it all away, the layer too; a message that comes meanwhile waits for it to close ----
    {
        CHECK(!menu::open());
        upgrade_panel_set_open(true);
        {
            ticks(4);
            CHECK(menu::open() && !play::debug_text()[0]);
            message(MSG_INFO, "Meanwhile.");
            message(MSG_INFO | MSG_IN_MENU, "Shown by the menu.");
            ticks(100);
            CHECK(!play::debug_text()[0]);
            upgrade_panel_set_open(false);
            ticks(4);
            CHECK(!menu::open() && says("Meanwhile.") && !says("Shown by the menu."));
            message(MSG_INFO | MSG_IN_MENU, "Composed by key.");
            ticks(1);
            CHECK(says("Composed by key."));                          // (no menu up: it is said)
            play::skip();
        }
    }
    // ---- every message's kind has a symbol, and what is dropped says nothing: a lamp put out ----
    const int at = message_serial();
    const int lamp = E("Lamp 1") >= 0 ? E("Lamp 1") : -1;
    if (lamp >= 0 && state_of<LampState>(T.lamp, lamp) && state_of<LampState>(T.lamp, lamp)->lit) {
        use(lamp);
        ticks(2);
        CHECK(!state_of<LampState>(T.lamp, lamp)->lit);
        CHECK_EQ(message_serial(), at);
    }
}
