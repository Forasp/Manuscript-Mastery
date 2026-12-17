// A BOOK SHELVED SAYS "+1" BESIDE THE COUNTER, AND NOTHING IN THE MESSAGES (src/logic/gain_note.h, mm_hud.cpp). Included by
// test_slice.cpp; alone: MM_SLICE_GAINS_ONLY=1
static int gains_captioned() {                                // how many captions of a book settling are up
    int n = 0;
    for (int i = 0; i < bliss_captions_count(); ++i) n += std::strstr(bliss_caption_text(i), "settles in its place") != nullptr;
    return n;
}
static void gains_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    game::world_captions_set_mode(2);                         // (every sound: a book settling is captioned only then)
    ticks(30);
    const int teja = ledger_key(catalog().ledger, "teja");
    const auto counter = [&]() {                              // the number on the screen is the balance, always
        const int e = E("HUD Resource 0 Text");
        return e >= 0 && std::atoi(game::world_ui_text(e)) == int(ledger_balance(teja));
    };
    CHECK(teja >= 0 && resource_counter(teja) == 0);
    CHECK(!*hud_gain_text(0));                                // (what a new game starts with is no gain)
    // ---- ten books that are worth one teja each, a second apart ----
    auto& comps = game::W_comps();
    std::vector<std::pair<int, int>> books;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && books.size() < 11; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const ItemState* it = I(e);
        const ItemDef& d = catalog().items[it->cat];
        if (!d.is_book || d.curse >= 0 || d.forbidden || it->mode != IM_LOOSE || (it->flags & (IF_SHELVE_CLAIMED | IF_WRONG_CLAIMED)) ||
            d.shelve_yield.n != 1 || d.shelve_yield.key[0] != teja || d.shelve_yield.amount[0] != 1 || room_idx_at(world_pos(e)) != d.home_room) continue;
        const int h = shelf_home_slot(e);
        if (h >= 0 && S(h)->occupant < 0) books.emplace_back(e, h);
    }
    CHECK(books.size() == 11);
    if (books.size() < 11) return;
    const int had = ledger_balance(teja), msgs = message_serial();
    int lines = 0, captions = 0, up = 0;
    for (int k = 0; k < 10; ++k) {
        place_in_slot_now(g_pl, books[size_t(k)].first, books[size_t(k)].second);
        for (int t = 0; t < 10; ++t) {
            ticks(1);
            CHECK(counter());
            const int now = gains_captioned();
            captions += now > up;
            up = now;
        }
        char want[16];
        std::snprintf(want, sizeof(want), "+%d", k + 1);
        CHECK(!std::strcmp(hud_gain_text(0), want));
    }
    for (int back = 0; back < message_serial() - msgs && back < 8; ++back) {
        const char* m = message_text(back, nullptr);
        for (const auto& b : books) lines += std::strstr(m, catalog().items[I(b.first)->cat].name) != nullptr;
        lines += std::strstr(m, "teja") != nullptr || std::strstr(m, " is home") != nullptr;
        std::printf("  (a message while shelving: %s)\n", m);
    }
    std::printf("gains: ten books in ten seconds: %d teja, \"%s\", %d lines about them, captioned %d\n", int(ledger_balance(teja)) - had, hud_gain_text(0), lines, captions);
    CHECK_EQ(int(ledger_balance(teja)) - had, 10);
    CHECK_EQ(lines, 0);
    CHECK_EQ(captions, 1);
    ticks(20);
    CHECK(!*hud_gain_text(0));                                // gone in under two seconds
    // (with key sounds alone, the default, a shelved book is not captioned; a wrong thing on a puzzle's own place is)
    game::world_captions_set_mode(1);
    ticks(130);
    {
        const auto up_now = [&]() { int n = 0; for (int i = 0; i < bliss_captions_count(); ++i) n += std::strstr(bliss_caption_text(i), "settles") || std::strstr(bliss_caption_text(i), "dull note") || std::strstr(bliss_caption_text(i), "teja"); return n; };
        place_in_slot_now(g_pl, books[1].first, books[1].second);
        ticks(3);
        CHECK_EQ(up_now(), 0);
        int place = -1;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n && place < 0; ++i) {
            const int e = comps.instance_entity(u32(T.slot), i);
            if (S(e)->occupant < 0 && S(e)->room_idx < 0 && place_outcome(P(g_pl), books[2].first, e) == PLACE_WRONG) place = e;
        }
        CHECK(place >= 0);
        place_in_slot_now(g_pl, books[2].first, place);
        ticks(3);
        CHECK_EQ(up_now(), 1);
        ticks(50);
    }
    // ---- set down again on its own shelf: nothing at all ----
    {
        const int at = message_serial();
        place_in_slot_now(g_pl, books[0].first, books[0].second);
        ticks(2);
        CHECK_EQ(message_serial(), at);
        CHECK(!*hud_gain_text(0));
    }
    // ---- a wrong shelf says nothing either: the slot's colour said it before ----
    {
        int wrong = -1;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n && wrong < 0; ++i) {
            const int e = comps.instance_entity(u32(T.slot), i);
            if (S(e)->occupant < 0 && S(e)->room_idx == S(books[10].second)->room_idx && place_outcome(P(g_pl), books[10].first, e) == PLACE_WRONG) wrong = e;
        }
        CHECK(wrong >= 0);
        const int at = message_serial();
        place_in_slot_now(g_pl, books[10].first, wrong);
        ticks(2);
        for (int back = 0; back < message_serial() - at && back < 8; ++back) CHECK(!std::strstr(message_text(back, nullptr), "belong"));
        CHECK(library()->last_place_outcome == PLACE_WRONG);
        CHECK(counter());
        ticks(20);
    }
    // ---- what is spent says so too, and what came says it beside its own counter ----
    {
        Amounts a;
        a.add(teja, 3);
        CHECK(ledger_try_spend(a));
        ticks(1);
        CHECK(!std::strcmp(hud_gain_text(0), "-3"));
        CHECK(counter());
        Amounts r;
        r.add(LK_RENOWN, 2);
        ledger_grant(r);
        ticks(1);
        CHECK(!std::strcmp(hud_gain_text(4), "+2") && !std::strcmp(hud_gain_text(0), "-3"));
        ticks(20);
    }
    // ---- a save loaded is no gain ----
    {
        const int n = bliss_serialize();
        const std::vector<unsigned char> save(bliss_serialized(), bliss_serialized() + (n > 0 ? n : 0));
        Amounts a;
        a.add(teja, 50);
        ledger_grant(a);
        ticks(20);
        CHECK(bliss_deserialize_now(save.data(), int(save.size())) != 0);
        save_after_load(5);
        for (int t = 0; t < 10; ++t) { ticks(1); CHECK(!*hud_gain_text(0)); }
        CHECK(counter());
    }
    // ---- a room restored still says so ----
    {
        bool said = false;
        int at = message_serial();
        const int room = catalog().find_room("vestibule");
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && !said; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            const ItemDef& d = catalog().items[I(e)->cat];
            if (!d.is_book || d.home_room != room || I(e)->mode == IM_SLOTTED) continue;
            const int h = shelf_home_slot(e);
            if (h < 0 || S(h)->occupant >= 0) continue;
            place_in_slot_now(g_pl, e, h);
            if (i % 8) continue;
            ticks(1);
            for (int back = std::min(7, message_serial() - at - 1); back >= 0; --back) {
                const char* m = message_text(back, nullptr);
                if (std::strstr(m, "% restored.")) { said = true; std::printf("gains: %s\n", m); CHECK(!std::strstr(m, "enown")); }
            }
            at = message_serial();
        }
        CHECK(said);
    }
}
// THE AIMED SLOT'S COLOUR IS WHAT SHELVING THERE COMES TO (mm_hands.cpp place_outcome): green its place, yellow its shelf, red another
static void colours_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    auto& comps = game::W_comps();
    CHECK_EQ(int(library()->difficulty), int(DIFF_NORMAL));
    // ---- foretold and then done, over the house: every 40th book on its place, and on slots here and there ----
    int tried = 0, n_of[3] = { 0, 0, 0 }, wrong = 0;
    std::vector<int> free_slots;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) if (const int e = comps.instance_entity(u32(T.slot), i); S(e)->occupant < 0) free_slots.push_back(e);
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; i += 12) {
        const int b = comps.instance_entity(u32(T.item), i);
        const ItemDef& d = catalog().items[I(b)->cat];
        if (!d.is_book || I(b)->mode != IM_LOOSE) continue;
        std::vector<int> at;
        if (const int h = shelf_home_slot(b); h >= 0) {
            at.push_back(h);
            for (int s : free_slots) if (s != h && S(s)->occupant < 0 && S(s)->room_idx == S(h)->room_idx && place_outcome(P(g_pl), b, s) == PLACE_ROW) { at.push_back(s); break; }
        }
        for (size_t k = 0; k < 3; ++k) at.push_back(free_slots[(size_t(i) * 7919 + k * 104729) % free_slots.size()]);
        for (int s : at) {
            if (S(s)->occupant >= 0) continue;
            bool back = false;
            const PlaceOutcome said = place_outcome(P(g_pl), b, s, &back);
            const int colour = slot_colour(P(g_pl), b, s), was = library()->place_serial;
            place_in_slot_now(g_pl, b, s);
            ++tried;
            if (back) { wrong += library()->place_serial != was || said != PLACE_WRONG; continue; }
            ++n_of[int(said)];
            const bool ok = library()->last_place_outcome == said && colour == (S(s)->room_idx < 0 ? -1 : int(said));
            if (!ok && wrong < 5) std::printf("  (%s on %s: said %d, coloured %d, came to %d)\n", d.id, object_name(s), int(said), colour, int(library()->last_place_outcome));
            wrong += !ok;
        }
    }
    std::printf("colours: %d placings foretold (%d green, %d yellow, %d red), %d otherwise\n", tried, n_of[PLACE_HOME], n_of[PLACE_ROW], n_of[PLACE_WRONG], wrong);
    CHECK(n_of[0] > 50 && n_of[1] > 50 && n_of[2] > 50);
    CHECK_EQ(wrong, 0);
    // ---- aimed at with four books in hand: each slot in its colour, changing with the book on top; none on Hard ----
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    while (P(g_pl)->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3); }     // (the letter a new keeper holds)
    const auto held_now = [&]() { int k = P(g_pl)->held >= 0; for (int j = 0; j < MM_STACK_CAP; ++j) k += P(g_pl)->stack_items[j] >= 0; return k; };
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && held_now() < 4; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const ItemDef& d = catalog().items[I(e)->cat];
        const int h = shelf_home_slot(e);
        if (d.is_book && d.curse < 0 && !d.forbidden && I(e)->mode == IM_LOOSE && h >= 0 && S(h)->occupant < 0 && S(h)->room_idx == catalog().find_room("vestibule") && X(h, 1) > 0.5f && X(h, 1) < 2.f && slot_rule(S(h)->rule_idx)->kind == RULE_SHELF) {
            go_to(e);
            game::world_cmd_game(OP_GRAB, g_pl, e, 0, 0, 0);
            ticks(5);
        }
    }
    std::printf("colours: %d books in hand\n", held_now());
    CHECK_EQ(held_now(), 4);
    int seen[3] = { 0, 0, 0 }, hard[3] = { 0, 0, 0 };
    const auto markers_outlined = [&]() {
        int n = 0;
        for (const char* f : { "Octavo", "Quarto", "Folio", "Scroll", "Tablet", "CaseBox", "CaseRound" })
            if (const int e = find_object((std::string("Shelf Marker ") + f).c_str()); e >= 0) n += game::world_outlined(e);
        return n;
    };
    const auto aim = [&](int s) {
        go_to(s);
        ticks(2);
        const float ex = X(g_pl, 0), ey = X(g_pl, 1) + P(g_pl)->eye_cur / 1000.f, ez = X(g_pl, 2);
        const float dx = X(s, 0) - ex, dy = X(s, 1) + 0.04f - ey, dz = X(s, 2) - ez;
        look_set(int(std::atan2(dx, dz) * 1000.f), int(std::atan2(-dy, std::sqrt(dx * dx + dz * dz)) * 1000.f));
        ticks(6);
        return frame_view().what == Q_SLOTS && frame_view().target >= 0;
    };
    // ---- the marker is a ghost in every form and colour: see-through, and with next to no light of its own ----
    for (const char* n : { "SM_BookMarker_Codex", "SM_BookMarker_Folio", "SM_BookMarker_Scroll", "SM_BookMarker_Tablet", "SM_BookMarker_CaseBox", "SM_BookMarker_CaseRound",
                           "shelf_marker_wrong", "shelf_marker_row", "shelf_marker_home" }) {
        std::ifstream f(std::string(MM_PROJECT_DIR) + "/assets/" + n + ".bmat");
        const std::string def((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        const auto after = [&](const char* key) { const size_t at = def.find(key); return at == std::string::npos ? 9.f : float(std::atof(def.c_str() + def.find_first_of("0123456789", at + std::strlen(key)))); };
        CHECK(after("\"opacity\":") < 0.8f);
        CHECK(after("\"emissive\":") < 0.35f);
    }
    while (P(g_pl)->held >= 0) {
        const int b = P(g_pl)->held, home = shelf_home_slot(b);
        int of[3] = { -1, -1, home };
        for (int s : free_slots) if (S(s)->occupant < 0 && s != home && X(s, 1) > 0.5f && X(s, 1) < 2.f && S(s)->room_idx == S(home)->room_idx) {
            const int o = place_outcome(P(g_pl), b, s);
            if (of[o] < 0) of[o] = s;
        }
        for (int s : of) if (s >= 0 && aim(s)) {
            const int at = frame_view().target, want = place_outcome(P(g_pl), b, at);
            CHECK_EQ(slot_colour_shown(), want);
            CHECK(std::strstr(slot_colours_taught(), "Green") != nullptr);
            CHECK_EQ(markers_outlined(), 0);                    // (its colour alone: no line round it)
            ++seen[want];
        }
        // ---- on Hard every slot looks the same before the book is put down, right or wrong ----
        const int diff = library()->difficulty;
        library()->difficulty = DIFF_HARD;
        for (int s : of) if (s >= 0 && aim(s)) {
            ++hard[place_outcome(P(g_pl), b, frame_view().target)];
            CHECK_EQ(slot_colour_shown(), -1);
            CHECK(!*slot_colours_taught());
            CHECK_EQ(markers_outlined(), 0);
        }
        library()->difficulty = diff;
        ticks(2);
        const int top = P(g_pl)->held;
        place_in_slot_now(g_pl, top, home);
        ticks(6);
        if (P(g_pl)->held == top) break;
        if (P(g_pl)->held < 0) for (int k = 0; k < MM_STACK_CAP; ++k) if (P(g_pl)->stack_items[k] >= 0) { stack_pop_into_hands(P(g_pl), g_pl); ticks(3); break; }
    }
    std::printf("colours: aimed at with books in hand: %d green, %d yellow, %d red\n", seen[2], seen[1], seen[0]);
    std::printf("colours: on Hard, the same slots all plain: %d right, %d on the shelf, %d wrong\n", hard[2], hard[1], hard[0]);
    CHECK(seen[0] && seen[1] && seen[2]);
    CHECK(hard[0] && hard[1] && hard[2]);
}
