// THE SHELF-FILL FIXTURES (issue #250: the big rooms' bare cases cut, and every room's runs spread over its cases). Two saves of
// the house as it stood before that change, written once by this build and kept in tests/fixtures/saves, so old_saves_load
// proves the change keeps what a player had shelved: an early one (the new game, a few seconds in) and a mid-game one (the
// Vestibule's books all shelved home, half the Reading Room's, three books shelved on another book's place, one book in the
// keeper's hands and one in the bag).
//   MM_SLICE_SHELF_FIXTURES_OUT=<dir> writes <dir>/shelf-fill-early.sav and <dir>/shelf-fill-mid.sav and stops.
static bool shelf_fixture_write(const char* dir, const char* name) {
    const int len = game::world_serialize();
    if (len <= 0) { std::printf("  (fixture %s: the world did not serialize: %s)\n", name, game::world_serial_error()); return false; }
    const std::string path = std::string(dir) + "/" + name;
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fwrite(game::world_serialized(), 1, size_t(len), f);
    std::fclose(f);
    std::printf("fixture %s: %d bytes\n", path.c_str(), len);
    return true;
}

static int shelf_fixtures_write(const char* dir) {
    g_pl = E("Librarian");
    ticks(60);                                                       // (the new game, two seconds in)
    CHECK(shelf_fixture_write(dir, "shelf-fill-early.sav"));
    int home = 0, wrong = 0;
    auto shelve = [&](int b, int slot) {
        place_in_slot_now(g_pl, b, slot);
        return I(b)->mode == IM_SLOTTED && I(b)->slot == slot;
    };
    // the Vestibule's books, every one on its own place
    std::vector<int> spare;
    for (int b : books_of("vestibule")) {
        if (I(b)->mode == IM_SLOTTED) continue;
        const int s = shelf_home_slot(b);
        if (s >= 0 && S(s)->occupant < 0 && shelve(b, s)) ++home;
        else spare.push_back(b);
    }
    // half the Reading Room's; of the rest, three on places that are not theirs (the game lets them be), one held, one bagged
    const std::vector<int> rr = books_of("reading-room");
    std::vector<int> rest;
    for (size_t k = 0; k < rr.size(); ++k) {
        const int b = rr[k];
        if (I(b)->mode == IM_SLOTTED) continue;
        const int s = k % 2 ? -1 : shelf_home_slot(b);
        if (s >= 0 && S(s)->occupant < 0 && shelve(b, s)) ++home;
        else rest.push_back(b);
    }
    for (size_t k = 0; k + 1 < rest.size() && wrong < 3; ++k) {
        const int b = rest[k], other = shelf_home_slot(rest[k + 1]);  // (the next book's place: a slot of the same room)
        if (other >= 0 && S(other)->occupant < 0 && shelve(b, other)) { ++wrong; rest.erase(rest.begin() + long(k)); }
    }
    ticks(2);
    CHECK(home > 300);
    CHECK_EQ(wrong, 3);
    CHECK(rest.size() >= 2);
    if (rest.size() < 2) return g_fail;
    if (P(g_pl)->held >= 0) item_release_from(P(g_pl)->held, g_pl, true);
    if (P(g_pl)->bag_slots < 2) P(g_pl)->bag_slots = 2;              // (the bag of holding, as a player who has earned it)
    hands_take(P(g_pl), g_pl, rest[0], true);                        // the one for the bag: taken up, then into the bag
    game::world_cmd_game(OP_BAG_PUT, g_pl, 0, 0, 0, 0);
    ticks(2);
    hands_take(P(g_pl), g_pl, rest[1], true);                        // and one in the hands
    ticks(2);
    const bool bagged = I(rest[0])->mode == IM_BAGGED, held = P(g_pl)->held == rest[1] && I(rest[1])->mode == IM_HELD;
    CHECK(bagged);
    CHECK(held);
    std::printf("fixture shelf-fill-mid: %d books shelved home (the Vestibule and half the Reading Room), %d on another's place, "
                "%s bagged, %s held\n", home, wrong, catalog().items[I(rest[0])->cat].id, catalog().items[I(rest[1])->cat].id);
    CHECK(shelf_fixture_write(dir, "shelf-fill-mid.sav"));
    std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail;
}
