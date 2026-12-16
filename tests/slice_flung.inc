// TAKING A BOX FROM UNDER A BOOK LEAVES THE BOOK WHERE IT WAS (fp-tests, v0.1.4: the book shot up 114 cm and came down 148 cm
// away): a case box on its side with a book lying on it, taken from where a keeper stands. Included by test_slice.cpp
static void flung_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    auto& comps = game::W_comps();
    const int vest = E("Room: Vestibule");
    put_player(X(vest, 0), X(vest, 2));
    ticks(4);
    for (int k = 0; k < 6 && P(g_pl)->held >= 0; ++k) { game::world_cmd_game(OP_PLACE, g_pl, -1, 1, 0, 0); ticks(3); }
    std::vector<int> boxes, books;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        if (I(e)->mode != IM_LOOSE || !active(e) || !in_world(e)) continue;
        const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, 0)));
        if (!std::strcmp(m, "SM_Book_CaseBox")) boxes.push_back(e);
        else if (!std::strncmp(m, "SM_Vol_Octavo", 13)) books.push_back(e);
    }
    CHECK(boxes.size() >= 5 && books.size() >= 5);
    const Quatfp lying{ fp::from_int(0), fp::from_int(0), milli_fp(-707), milli_fp(707) };
    float worst_up = 0.f, worst_off = 0.f;
    for (size_t k = 0; k < 5 && k < boxes.size() && k < books.size(); ++k) {
        const int box = boxes[k], book = books[k];
        const float x = X(g_pl, 0), z = X(g_pl, 2) - 1.1f;
        physics().teleport(box, Vec3fp{ milli_fp(mu(x - 0.16f)), milli_fp(mu(0.06f)), milli_fp(mu(z)) }, lying);
        ticks(12);
        physics().teleport(book, Vec3fp{ milli_fp(mu(x - 0.10f + 0.03f * float(k))), milli_fp(mu(0.14f)), milli_fp(mu(z)) }, lying);
        ticks(25);
        const float bx = X(book, 0), by = X(book, 1), bz = X(book, 2);
        game::world_cmd_game(OP_GRAB, g_pl, box, 0, 0, 0);
        float top = by;
        for (int t = 0; t < 40; ++t) { ticks(1); top = std::max(top, X(book, 1)); }
        const float off = std::hypot(X(book, 0) - bx, X(book, 2) - bz);
        std::printf("  (a book on a case box at %.2f m, the box taken: the book went up %.0f cm, and lies %.0f cm away at %.2f m; held %d)\n", by, (top - by) * 100, off * 100, X(book, 1), int(P(g_pl)->held == box));
        CHECK_EQ(P(g_pl)->held, box);
        CHECK(X(book, 1) < by - 0.05f);                       // (and it does come down: nothing hangs where the box was)
        worst_up = std::max(worst_up, top - by); worst_off = std::max(worst_off, off);
        game::world_cmd_game(OP_PLACE, g_pl, -1, 1, 0, 0);
        ticks(10);
        for (int e : { box, book }) physics().teleport(e, Vec3fp{ milli_fp(mu(x + 4.f + 0.4f * float(k))), milli_fp(mu(0.2f)), milli_fp(mu(z + (e == box ? 0.f : 1.f))) }, lying);
        ticks(5);
    }
    std::printf("a box taken from under a book: the book up %.0f cm at most, %.0f cm away at most\n", worst_up * 100, worst_off * 100);
    CHECK(worst_up < 0.05f);
    CHECK(worst_off < 0.30f);
}

// ...and in the heaps as the scene lays them: every case box of the Vestibule with something lying on it, taken in turn from
// beside it (the world put back after each), and whatever lay near it watched
static void flung_heaps() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(20);
    auto& comps = game::W_comps();
    for (int k = 0; k < 6 && P(g_pl)->held >= 0; ++k) { game::world_cmd_game(OP_PLACE, g_pl, -1, 1, 0, 0); ticks(3); }
    const int n0 = bliss_snapshot_write();
    const std::vector<unsigned char> was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + n0);
    const int vroom = room_at(world_pos(g_pl));
    std::vector<int> boxes;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        if (I(e)->mode == IM_LOOSE && in_world(e) && room_at(world_pos(e)) == vroom &&
            !std::strcmp(game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, 0))), "SM_Book_CaseBox")) boxes.push_back(e);
    }
    int tried = 0, flung = 0, lay_on = 0, came = 0;
    float worst = 0.f;
    for (int box : boxes) {
        if (tried >= 60) break;
        std::vector<std::pair<int, Vec3fp>> near_;
        std::vector<bool> over;                              // squarely on it
        bool on = false;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            if (e == box || I(e)->mode != IM_LOOSE || !in_world(e)) continue;
            const float dx = X(e, 0) - X(box, 0), dy = X(e, 1) - X(box, 1), dz = X(e, 2) - X(box, 2);
            if (std::hypot(dx, dz) > 0.6f || std::fabs(dy) > 0.5f) continue;
            near_.push_back({ e, world_pos(e) });
            over.push_back(dy > 0.05f && dy < 0.16f && std::hypot(dx, dz) < 0.15f);
            on = on || (dy > 0.05f && std::hypot(dx, dz) < 0.35f);
        }
        if (!on) continue;
        ++tried;
        put_player(X(box, 0) + 0.2f, X(box, 2) + 0.9f);
        look_set(3141, 900);
        ticks(1);
        game::world_cmd_game(OP_GRAB, g_pl, box, 0, 0, 0);
        std::vector<float> top(near_.size(), -9.f);
        for (int t = 0; t < 30; ++t) { ticks(1); for (size_t k = 0; k < near_.size(); ++k) top[k] = std::max(top[k], X(near_[k].first, 1)); }
        for (size_t k = 0; k < near_.size(); ++k)
            if (over[k]) { ++lay_on; came += X(near_[k].first, 1) < stuck_f(near_[k].second.y) - 0.02f; }
        for (size_t k = 0; k < near_.size(); ++k) {
            const float up = top[k] - stuck_f(near_[k].second.y), off = std::hypot(X(near_[k].first, 0) - stuck_f(near_[k].second.x), X(near_[k].first, 2) - stuck_f(near_[k].second.z));
            if (up > 0.15f || off > 0.5f) {
                if (++flung <= 12) std::printf("  (%s taken: %s goes up %.0f cm and lies %.0f cm away)\n", catalog().items[I(box)->cat].id, catalog().items[I(near_[k].first)->cat].id, up * 100, off * 100);
                worst = std::max(worst, std::max(up, off));
            }
        }
        std::memcpy(bliss_snapshot_buffer(), was.data(), was.size());
        CHECK(bliss_snapshot_restore(n0));
        g_pl = E("Librarian");
    }
    std::printf("...of %d things lying on a box taken, %d came down by 2 cm or more\n", lay_on, came);
    CHECK(came * 2 > lay_on);
    std::printf("%d boxes taken from under something in the heaps: %d things flung, the worst %.0f cm\n", tried, flung, worst * 100);
    CHECK(tried >= 20);
    CHECK_EQ(flung, 0);
}
