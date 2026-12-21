// READING ALONG THE SHELF (mm_hands.cpp shelf_row_step, OP_READ b = 1; mm_hud.cpp read_along): the page keys past a shelf book's
// last page open the next book along its row, passing an empty place, and stop at the row's end; going back, the book before;
// each book reached counts as read as if it had been opened by itself; nothing is picked up or moved; a book in the hands never
// moves on. Included by test_slice.cpp; alone: MM_SLICE_READ_ALONG_ONLY=1
static void read_along_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    // a row of at least five empty places on a bookcase in the Vestibule, at a height one reads from the floor
    const int here = catalog().find_room("vestibule");
    std::vector<int> row;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n && row.size() < 5; ++i) {
        const int e = comps.instance_entity(u32(T.slot), i);
        const SlotRule* r = slot_rule(S(e)->rule_idx);
        if (!r || r->kind != RULE_SHELF || S(e)->room_idx != here || X(e, 1) > 1.8f || X(e, 1) < 0.6f) continue;
        std::vector<int> mates;
        for (int c = ents.first_child(ents.parent(e)); c >= 0 && ents.is_object(c); c = ents.next_sibling(c))
            if (S(c) && same_shelf_row(e, c)) mates.push_back(c);
        bool empty = mates.size() >= 5;
        for (int c : mates) if (S(c)->occupant >= 0) empty = false;
        if (empty) row = mates;
    }
    CHECK(row.size() >= 5);
    if (row.size() < 5) return;
    // its order as one faces the case, by shelf_row_step itself below: first the places by x
    std::sort(row.begin(), row.end(), [&](int a, int b) { return X(a, 0) < X(b, 0); });   // (world x: a straight row)
    // three books, not from this row, none read yet
    std::vector<int> books;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && books.size() < 4; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const ItemState* it = I(e);
        const ItemDef* d = it && it->cat >= 0 ? &catalog().items[it->cat] : nullptr;
        if (!d || !d->is_book || it->mode == IM_HELD || (it->flags & IF_READ) || d->forbidden != FB_NONE || d->curse >= 0) continue;
        books.push_back(e);
    }
    CHECK(books.size() >= 4);
    if (books.size() < 4) return;
    const int A = books[0], B = books[1], C = books[2], held = books[3];
    // places 0, 2, 3 by x: an empty place between the first two; places 1 and 4 stay empty
    CHECK(hands_shelve(g_pl, A, row[0]) && hands_shelve(g_pl, B, row[2]) && hands_shelve(g_pl, C, row[3]));
    ticks(2);
    // ---- the step itself: the empty place passed, the ends stop; one way or the other is right, and back again is its mirror ----
    const int dir = shelf_row_step(A, 1) == B ? 1 : -1;                    // (which way is "right" is the case's, below)
    CHECK_EQ(shelf_row_step(A, dir), B);
    CHECK_EQ(shelf_row_step(B, dir), C);
    CHECK_EQ(shelf_row_step(C, dir), -1);                                  // the row's end (the place beyond is empty)
    CHECK_EQ(shelf_row_step(C, -dir), B);
    CHECK_EQ(shelf_row_step(B, -dir), A);
    CHECK_EQ(shelf_row_step(A, -dir), -1);
    // right is right as one faces the case: where the row's places share a run, its order climbs to the right
    {
        const SlotState* s0 = S(row[0]);
        const SlotState* s4 = S(row[4]);
        const char* run = game::W_table().get_str(u32(s0->run));
        if (run && *run && s0->run_name == s4->run_name && s0->order != s4->order)
            CHECK((dir > 0) == (s0->order < s4->order));
    }
    // ---- read along, through the sim: A, then B and C as the page keys go past the end; back again; the row's end stays ----
    const auto read_flags = [&](int e) { return int(I(e)->flags & IF_READ); };
    const i32 pos_b[3] = { i32(X(B, 0) * 1000), i32(X(B, 1) * 1000), i32(X(B, 2) * 1000) };
    go_to(row[2]);
    ticks(2);
    game::world_cmd_game(OP_READ, g_pl, A, 0, 0, 0);
    ticks(2);
    CHECK_EQ(P(g_pl)->reading, A);
    CHECK(read_flags(A));
    CHECK(!read_flags(B) && !read_flags(C));
    CHECK(read_along(P(g_pl), g_pl, dir));                                 // (the HUD's call when the page does not turn)
    ticks(2);
    CHECK_EQ(P(g_pl)->reading, B);
    CHECK(read_flags(B));                                                   // counted as read, as if opened by itself
    game::world_cmd_game(OP_READ, g_pl, B, 1, 0, 0);                       // a second press, late: never a close
    ticks(2);
    CHECK_EQ(P(g_pl)->reading, B);
    CHECK(read_along(P(g_pl), g_pl, dir));
    ticks(2);
    CHECK_EQ(P(g_pl)->reading, C);
    CHECK(read_flags(C));
    CHECK(!read_along(P(g_pl), g_pl, dir));                                // the row's end: nothing sent, C stays open
    ticks(2);
    CHECK_EQ(P(g_pl)->reading, C);
    CHECK(read_along(P(g_pl), g_pl, -dir));
    CHECK_EQ(g_open_last, B);                                               // (going back: the book before opens at its end)
    ticks(2);
    CHECK_EQ(P(g_pl)->reading, B);
    CHECK_EQ(g_open_last, -1);                                              // (taken up by the reader as B opened)
    CHECK(read_along(P(g_pl), g_pl, -dir));
    ticks(2);
    CHECK_EQ(P(g_pl)->reading, A);
    CHECK(!read_along(P(g_pl), g_pl, -dir));
    // ---- THE READING VIEW'S KEYS (the director, 2026-12-20: the plate stays up while a book is open, with next/previous page/book):
    //      what the plate says Z and X do is what they do: a page while there is a spread that way, else the book along the row, else none
    {
        char k[192];
        const auto keys = [&](int page, int pages, int step, bool pb, bool nb, bool hard) {
            reading_keys_line(k, int(sizeof(k)), page, pages, step, pb, nb, hard);
            return std::string(k);
        };
        const auto is = [](const std::string& got, const char* want) {
            if (got != want) std::printf("  plate keys: \"%s\", want \"%s\"\n", got.c_str(), want);
            return got == want;
        };
        // a ten-page book of spreads, alone on its row: the first spread, a middle one, the last
        CHECK(is(keys(0, 10, 2, false, false, false), "[X] next page   [F] close"));
        CHECK(is(keys(4, 10, 2, false, false, false), "[Z] previous page   [X] next page   [F] close"));
        CHECK(is(keys(8, 10, 2, false, false, false), "[Z] previous page   [F] close"));
        CHECK(is(keys(8, 9, 2, false, false, false), "[Z] previous page   [F] close"));     // (an odd count: its last spread)
        // in a row: at the first spread Z is the book before, at the last X the book after; a middle spread still turns pages
        CHECK(is(keys(0, 10, 2, true, true, false), "[Z] previous book   [X] next page   [F] close"));
        CHECK(is(keys(4, 10, 2, true, true, false), "[Z] previous page   [X] next page   [F] close"));
        CHECK(is(keys(8, 10, 2, true, true, false), "[Z] previous page   [X] next book   [F] close"));
        CHECK(is(keys(0, 2, 2, true, true, false), "[Z] previous book   [X] next book   [F] close"));  // (one spread)
        // a scroll (one page at a time), and Hard's pin
        CHECK(is(keys(2, 3, 1, false, true, false), "[Z] previous page   [X] next book   [F] close"));
        CHECK(is(keys(1, 3, 1, false, false, true), "[Z] previous page   [X] next page   [F] close   [P] pin a passage"));
        // on this row, by the step itself: A at its end one way, C at the other; the book in the middle has both
        const auto along = [&](int e, int d) { return shelf_row_step(e, d) >= 0; };
        const int lo = dir > 0 ? A : C, hi = dir > 0 ? C : A;               // (Z is -1, X is +1)
        CHECK(is(keys(0, 2, 2, along(lo, -1), along(lo, 1), false), "[X] next book   [F] close"));
        CHECK(is(keys(0, 2, 2, along(B, -1), along(B, 1), false), "[Z] previous book   [X] next book   [F] close"));
        CHECK(is(keys(0, 2, 2, along(hi, -1), along(hi, 1), false), "[Z] previous book   [F] close"));
        std::printf("  read along: the plate now: \"%s\"\n", play::reading_keys_now());
    }
    // the books stay where they stand: each in its place, none in the hands
    CHECK_EQ(I(A)->slot, row[0]);
    CHECK_EQ(I(B)->slot, row[2]);
    CHECK_EQ(I(C)->slot, row[3]);
    CHECK(P(g_pl)->held != A && P(g_pl)->held != B && P(g_pl)->held != C);
    CHECK(std::abs(i32(X(B, 0) * 1000) - pos_b[0]) < 5 && std::abs(i32(X(B, 1) * 1000) - pos_b[1]) < 5 && std::abs(i32(X(B, 2) * 1000) - pos_b[2]) < 5);
    // an along that names a book off the row is refused (an old peer, a stale press)
    game::world_cmd_game(OP_READ, g_pl, held, 1, 0, 0);
    ticks(2);
    CHECK_EQ(P(g_pl)->reading, A);
    game::world_cmd_game(OP_READ, g_pl, A, 0, 0, 0);                       // F closes it as before
    ticks(2);
    CHECK_EQ(P(g_pl)->reading, -1);
    // ---- a book in the hands never moves on ----
    if (P(g_pl)->held >= 0) item_release_from(P(g_pl)->held, g_pl, true);   // (the hands empty first: into the bag)
    hands_take(P(g_pl), g_pl, held, true);                                 // (that very book, from wherever it is)
    ticks(2);
    const int in_hand = P(g_pl)->held;
    CHECK_EQ(in_hand, held);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    ticks(2);
    CHECK_EQ(P(g_pl)->reading, in_hand);
    CHECK_EQ(shelf_row_step(in_hand, 1), -1);
    CHECK(!read_along(P(g_pl), g_pl, 1) && !read_along(P(g_pl), g_pl, -1));
    game::world_cmd_game(OP_READ, g_pl, A, 1, 0, 0);                       // an along from a held book is refused too
    ticks(2);
    CHECK_EQ(P(g_pl)->reading, in_hand);
}
