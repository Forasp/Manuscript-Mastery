// THE TEXT IN PLAY (src/mm_play_text.cpp): what the prompt and the held thing's pill say. Included by test_slice.cpp; alone:
// MM_SLICE_PLAY_ONLY=1
#include "../src/mm_menu_frame.h"
#include "../bliss/engine/ui/ui.h"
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
    for (int k = 0; k < 120 && play::quieted(); ++k) ticks(1);     // (the room's first-entry moment holds the middle of the screen: the prompt waits it out)
    CHECK(!play::quieted());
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
    // ---- AT 1280 x 720 THE PROMPT'S PLATE TOUCHES NOTHING, however high the thing aimed at: not the counters, the clock, the pill, the room's name, nor
    //      the first message card ----
    {
        bliss_set_viewport(1280.f, 720.f, 1.f);
        ticks(3);
        const float k = 720.f / 1080.f;
        const char* const LINES[] = { "Shelf      [LMB] shelve it here   [RMB] unmark this bookcase", "Shelf      [LMB] shelve it here   [RMB] mark the whole bookcase",
            "The Statistical Account of the Parish of Kilcolm, in the Stewartry of Kirkcudbright, Drawn Up by the Minister from the Answers of the Parishioners, III.15      [LMB] take   [F] read   [RMB] mark the whole bookcase",
            "Shelf      [X] shelve it here   [D-pad Left] unmark this bookcase",
            "Click to look around." };                       // (the hint before the first click: on the edge too, the held pill stays at the top)
        int looked = 0, touched = 0, moved = 0;
        for (const char* line : LINES)
            for (float top = -1.f; top < 0.62f; top += top < 0.f ? 1.02f : 0.02f) {
                play::prompt(line, top);
                play::frame(16.f, false, false);
                const float* q = play::debug_plate();
                ++looked;
                moved += std::fabs(q[0] + q[2] / 2.f - 960.f) > 1.f;
                const auto clear_of = [&](const char* what, float x, float y, float w, float h) {
                    if (q[0] + q[2] <= x || x + w <= q[0] || q[1] + q[3] <= y || y + h <= q[1]) return;
                    if (++touched <= 6) std::printf("  (the prompt at %.0f %.0f %.0f %.0f touches %s at %.0f %.0f %.0f %.0f; the marker's top %.2f)\n", q[0], q[1], q[2], q[3], what, x, y, w, h, top);
                };
                for (const char* nm : { "HUD Resource 0", "HUD Resource 1", "HUD Resource 2", "HUD Resource 3", "HUD Resource 4", "HUD Almanac", "HUD Run Line", "HUD Menu" })
                    if (const int e = find_object(nm); e >= 0 && bliss_ui_rect(e, 2) > 0.f)
                        clear_of(nm, bliss_ui_rect(e, 0) / k, bliss_ui_rect(e, 1) / k, bliss_ui_rect(e, 2) / k, bliss_ui_rect(e, 3) / k);
                for (const char* nm : { "HUD Room Name", "HUD Room Progress" })      // (a label's words, not its box: the longest room's, all of it restored)
                    if (const int e = find_object(nm); e >= 0) {
                        const bool name = nm[9] == 'N';
                        float wide = name ? 0.f : menu::width_of("100% restored \xC2\xB7 1117 / 1117", bliss_ui_get(e, int(bliss::UIF_TEXT_SIZE)) * 1.2f);
                        for (int r = 0; name && r < catalog().room_count; ++r) wide = std::max(wide, menu::width_of(catalog().rooms[r].name, bliss_ui_get(e, int(bliss::UIF_TEXT_SIZE)) * 1.2f, menu::DISPLAY, 0.05f));
                        clear_of(nm, bliss_ui_rect(e, 0) / k, bliss_ui_rect(e, 1) / k, 10.f + wide, bliss_ui_rect(e, 3) / k);
                    }
                clear_of("the +1", bliss_ui_rect(E("HUD Resource 0"), 0) / k, bliss_ui_rect(E("HUD Resource 0"), 1) / k, 60.f, 56.f);
                clear_of("a message card", 1450.f, 272.f, 430.f, 300.f);
                CHECK(q[0] >= 0.f && q[0] + q[2] <= 1920.f);
                CHECK(q[1] >= 720.f);                       // (the bottom third: never over the middle of the screen -- the director, 2026-12-20)
                CHECK(q[1] + q[3] >= 1080.f - 40.f);        // (and at its bottom edge: "that bar should sit at the actual bottom")
                CHECK(play::captions_band() * 1080.f <= q[1]);   // (the captions above it, never over it)
            }
        std::printf("play: the prompt's plate in %d places, %d off the middle, %d touching something\n", looked, moved, touched);
        CHECK(looked > 100 && moved == 0 && touched == 0);   // (centred low, wherever the pale book stands, and clear of everything)
        // ---- SOMETHING IN THE HANDS, on a wide screen too (the director: the controls bars at the bottom; the held pill is one): its pill on
        //      the bottom edge, the prompt -- or the hint -- just above it, the captions above both, nothing with keys at the top ----
        play::held("A Letter of Appointment      [LMB] set down   [G] drop   [F] read");
        for (const char* line : { "Click to look around.", LINES[0], LINES[2] }) {
            play::prompt(line, -1.f);
            play::frame(16.f, false, false);
            const float* pl = play::debug_pill(), * q = play::debug_plate();
            std::printf("play, held: the pill at %.0f %.0f %.0f %.0f, the prompt at %.0f %.0f %.0f %.0f, the captions' foot %.0f\n",
                        pl[0], pl[1], pl[2], pl[3], q[0], q[1], q[2], q[3], play::captions_band() * 1080.f);
            CHECK(pl[1] + pl[3] >= 1080.f - 20.f && pl[1] >= 720.f);           // the pill on the bottom edge
            CHECK(q[1] + q[3] <= pl[1] - 4.f && q[1] + q[3] >= pl[1] - 20.f);   // the prompt just above it
            CHECK(q[1] >= 720.f);                                              // both in the bottom third
            CHECK(play::captions_band() * 1080.f <= q[1]);                     // the captions above both
            CHECK(std::fabs(pl[0] + pl[2] / 2.f - 960.f) < 1.f && std::fabs(q[0] + q[2] / 2.f - 960.f) < 1.f);
        }
        // (and that very book open: its pill is not drawn over a book, so the reading view's key plate keeps the bottom edge -- 261 with
        //  266: the plate stood 70 units up, over the place of a pill that was not there)
        play::reading_keys("[Z] previous page   [X] next page   [F] close");
        play::frame(16.f, true, false);
        {
            const float* q = play::debug_plate();
            std::printf("play, a held book open: its key plate at %.0f %.0f %.0f %.0f\n", q[0], q[1], q[2], q[3]);
            CHECK(q[1] + q[3] >= 1080.f - 20.f);
        }
        play::reading_keys("");
        play::held("");
        // ---- the keys drawn, as a finger finds them: on the plate, in screen pixels, named as they were written ----
        play::prompt("Shelf      [LMB] shelve it here   [RMB] unmark it", -1.f);
        play::frame(16.f, false, false);
        const play::Cap* caps = nullptr;
        const int n = play::caps(&caps);
        const float* plate = play::debug_plate();
        int lmb = -1, rmb = -1;
        for (int c = 0; c < n; ++c) { if (!std::strcmp(caps[c].key, "LMB")) lmb = c; if (!std::strcmp(caps[c].key, "RMB")) rmb = c; }
        CHECK(lmb >= 0 && rmb >= 0);
        if (lmb >= 0 && rmb >= 0) {
            for (int c : { lmb, rmb })
                CHECK(caps[c].w > 10.f && caps[c].h > 10.f && caps[c].x >= plate[0] * k - 1.f && caps[c].x + caps[c].w <= (plate[0] + plate[2]) * k + 1.f &&
                      caps[c].y >= plate[1] * k - 1.f && caps[c].y + caps[c].h <= (plate[1] + plate[3]) * k + 1.f);
            CHECK(caps[lmb].x + caps[lmb].w <= caps[rmb].x);
        }
        play::frame(16.f, true, false);                         // (a page has the floor)
        CHECK_EQ(play::caps(&caps), 0);
        CHECK_EQ(touched, 0);
        play::prompt("", -1.f);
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
    // ---- QUIET: something has the middle of the screen (a room's name, large): the prompt fades out, and comes back after ----
    {
        play::prompt("Shelf      [LMB] shelve it here", -1.f);
        play::frame(16.f, false, false);
        CHECK(says("shelve it here"));
        play::quiet(true);
        play::frame(300.f, false, false);
        CHECK(!says("shelve it here"));
        play::quiet(false);
        play::frame(300.f, false, false);
        CHECK(says("shelve it here"));
        play::prompt("", -1.f);
    }
    // ---- ENTER SKIPS the cards up (the SkipText action calls play::skip) ----
    {
        message(MSG_INFO, "A line to be skipped.");
        ticks(3);
        CHECK(says("A line to be skipped."));
        play::skip();
        ticks(2);
        CHECK(!says("A line to be skipped."));
    }
    // ---- A QUICK SAVE WHILE PAUSED says "Saved." where it can be read (the soak's host saves with the house paused) ----
    {
        game::world_cmd_game(OP_PAUSE, g_pl, 1, 0, 0, 0);
        ticks(3);
        quick_save_now();
        ticks(3);
        if (!says("Saved.")) std::printf("  (paused, after a quick save: \"%s\")\n", play::debug_text());
        CHECK(says("Saved."));
        game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
        ticks(2);
    }
    // ---- A NARROW SCREEN (844 x 390 at a UI scale of 1.6, fp-touch's picture): the held pill drops under the top band, centred; the
    //      prompt stands low, above the captions, as on every screen (2026-12-20) ----
    {
        bliss_set_viewport(844.f, 390.f, 1.f);
        bliss_ui_set_player_scale(1.6f);
        ticks(3);
        play::held("A Catalogue of the Book-Treasures of the Abbey, XIX      [G] drop   [F] read");
        float foot_band = 0.f;
        for (const float top : { -1.f, 0.30f, 0.10f, -2.f }) {
            play::prompt(top < -1.5f ? "Click to look around." : "Shelf      [LMB] shelve it here", top < -1.5f ? -1.f : top);
            play::frame(16.f, false, false);
            // (the held pill on the bottom edge, the prompt -- "Click to look around." -- just above it, both below the screen's middle
            //  third: fp-tests at 844x390, UI scale 1.6 and 2, found the pill under the top band, in the middle)
            const float* pill = play::debug_pill(), * q = play::debug_plate();
            if (const int e = find_object("HUD Resource 0"); e >= 0) foot_band = bliss_ui_rect(e, 1) + bliss_ui_rect(e, 3);
            float ex[3];
            menu::play_begin(ex); menu::play_end();
            const float vis_top = -ex[1], vis_bottom = 1080.f + ex[1], third = vis_top + (vis_bottom - vis_top) * 2.f / 3.f;
            std::printf("play, narrow: the pill at %.0f %.0f %.0f %.0f, the prompt at %.0f %.0f %.0f %.0f, the screen %.0f..%.0f (lower third from %.0f) (the marker's top %.2f)\n",
                        pill[0], pill[1], pill[2], pill[3], q[0], q[1], q[2], q[3], vis_top, vis_bottom, third, top);
            CHECK(play::debug_pill_foot() < 0.f);                     // (the chips and cards keep their places under the band)
            CHECK(pill[1] + pill[3] >= vis_bottom - 20.f);            // the pill on the bottom edge
            CHECK(q[1] + q[3] <= pill[1] - 4.f && q[1] + q[3] >= pill[1] - 20.f);   // the prompt just above it
            CHECK(q[1] >= third);                                     // both in the lower third, never the middle
            CHECK(play::captions_band() * (vis_bottom - vis_top) + vis_top <= q[1] + 1.f);   // the captions above both
            std::printf("play, narrow: the captions' foot at %.3f of the screen\n", play::captions_band());
            CHECK(play::captions_band() > 0.6f && play::captions_band() < 0.95f);   // (above the plate, below the middle)
        }
        (void)foot_band;
        bliss_ui_set_player_scale(1.f);
        bliss_set_viewport(1280.f, 720.f, 1.f);
        ticks(3);
        play::frame(16.f, false, false);
        CHECK(play::debug_pill_foot() < 0.f);
        play::held("");
        play::prompt("", -1.f);
    }
    // ---- A BOOK OPEN: ITS KEY PLATE ON THE EDGE, THE CAPTIONS BETWEEN IT AND THE BOOK, never over the pages (fp-tests' picture: "[a boon,
    //      given]" over the open book's lower edge). The held book is raised as much as a line of speech needs, and no more ----
    {
        game::DocviewLayoutDef L;
        L.name = "slice_held_test"; L.kind = game::DOCVIEW_SPREAD; L.image = "";
        L.image_w = 1000.f; L.image_h = 700.f;
        const float r0[4] = { 60, 60, 400, 580 }, r1[4] = { 540, 60, 400, 580 };
        for (int q = 0; q < 4; ++q) { L.rect[0][q] = r0[q]; L.rect[1][q] = r1[q]; }
        L.fit = game::DOCVIEW_FIT_HELD;
        L.hold = 0.8f;                                     // (a tall book: the default size, nothing left under it)
        CHECK(game::world_docview_define(L));
        static const float VIEWS[2][2] = { { 1920.f, 1080.f }, { 1280.f, 720.f } };
        for (const auto& vp : VIEWS) {
            bliss_set_viewport(vp[0], vp[1], 1.f);
            bliss_ui_draw_list();                          // (the layers laid out at this size before the first measure)
            CHECK(game::world_docview_open("slice_held_test", "Words of a test page.", 0));
            float lift = 0.f, worst = 1e9f;
            for (int f = 0; f < 120; ++f) {                // (four seconds: the book breathes)
                bliss_frame(33.0);                         // (the book placed, raised as last asked; the game's own frame reads nothing open)
                bliss_ui_draw_list();
                play::reading_keys("[X] next page   [F] close");
                play::frame(33.f, true, false);
                game::DocviewPlacement pl;
                float ex[3];
                menu::play_begin(ex); menu::play_end();
                const float* q = play::debug_plate();
                const float tall = 1080.f + 2.f * ex[1], top = -ex[1], foot = top + play::captions_band() * tall;
                if (f > 20 && game::world_docview_placement(pl)) {
                    const float book = (pl.rect[1] + pl.rect[3]) / ex[2] + top;        // the book's lower edge, in the design
                    const float line = (32.f * 1.28f + 30.f) * tall / 1080.f;
                    worst = std::fmin(worst, foot - line - book);                       // room under the book for a line of speech
                    CHECK(foot <= q[1] && foot >= q[1] - 30.f);                         // the captions' foot just over the plate
                    CHECK(q[1] + q[3] >= 1080.f + ex[1] - 20.f);                        // the plate on the edge
                }
                lift = play::reading_lift();
            }
            std::printf("play, a book open at %.0fx%.0f: the plate's top %.0f, the captions' foot %.0f, the book raised %.3f, the least room under it for a line %.1f\n",
                        vp[0], vp[1], play::debug_plate()[1], play::captions_band() * 1080.f, lift, worst);
            CHECK(worst >= -2.f);                          // never a caption line over the pages (a pixel or two of the book's sway)
            CHECK(lift < 0.2f);
            game::world_docview_close();
            play::reading_keys("");
            play::frame(16.f, true, false);
            bliss_frame(16.0);
            CHECK(play::reading_lift() == 0.f);            // (closed: the next book is held where its layout puts it)
        }
        bliss_set_viewport(1280.f, 720.f, 1.f);
    }
    // ---- THE QUICK SAVE KEY (the soak: 5 over the pause card did nothing and said nothing; the input frame now calls this anywhere,
    //      the browser checks the card): it saves, and says so ----
    {
        game::world_file_delete("mm/quick.sav");
        const unsigned char* none = nullptr;
        CHECK_EQ(quick_save_bytes(&none), 0);
        play::skip();
        quick_save_key();
        ticks(3);
        const unsigned char* saved = nullptr;
        CHECK(quick_save_bytes(&saved) > 1000);
        CHECK(says("Saved."));
    }
}
