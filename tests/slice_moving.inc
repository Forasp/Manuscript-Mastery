// A BOOK STILL MOVING, WITH ONE IN HAND (a pile that had just been disturbed offered nothing, the crosshair square on a book): it is offered
// and goes onto the stack; the one just let go is not taken back by the next press. And how long a disturbed pile takes to rest.
// Included by test_slice.cpp; alone: MM_SLICE_MOVING_ONLY=1
static void moving_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    auto& comps = game::W_comps();
    const auto empty_hands = [] { for (int k = 0; k < 8 && P(g_pl)->held >= 0; ++k) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3); } };
    const auto aim = [&](int e) {
        const float ex = X(g_pl, 0), ey = X(g_pl, 1) + P(g_pl)->eye_cur / 1000.f, ez = X(g_pl, 2);
        const float* o = game::world_render_pos(e);
        const float m = 1.f / float(UNITS_PER_METRE), dx = o[0] * m - ex, dy = o[1] * m - ey, dz = o[2] * m - ez;
        look_set(int(std::atan2(dx, dz) * 1000.f), int(std::atan2(-dy, std::sqrt(dx * dx + dz * dz)) * 1000.f));
    };
    const auto is_book = [](int e) { return I(e)->cat >= 0 && catalog().items[I(e)->cat].is_book; };
    const auto round = [&](int e, float r) {
        std::vector<int> v;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const int o = comps.instance_entity(u32(T.item), i);
            if (o != e && (I(o)->mode == IM_LOOSE || I(o)->mode == IM_FALLING) && is_book(o) && in_world(o) && std::fabs(X(o, 0) - X(e, 0)) < r &&
                std::fabs(X(o, 2) - X(e, 2)) < r && std::fabs(X(o, 1) - X(e, 1)) < r) v.push_back(o);
        }
        return v;
    };
    std::vector<int> middles;                                  // a book low in each of six piles of the Vestibule
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && middles.size() < 6; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        if (I(e)->mode != IM_LOOSE || !is_book(e) || !in_world(e) || room_of(e) != room_of(g_pl) || round(e, 0.4f).size() < 8) continue;
        bool apart = true;
        for (int m : middles) apart &= std::hypot(X(m, 0) - X(e, 0), X(m, 2) - X(e, 2)) > 1.5f;
        if (apart) middles.push_back(e);
    }
    CHECK(middles.size() >= 3);
    int moving_offered = 0, stacked = 0, taken_back = 0, never = 0;
    for (int e : middles) {
        empty_hands();
        go_to(e);
        ticks(1);
        const std::vector<int> pile = round(e, 0.8f);
        game::world_cmd_game(OP_GRAB, g_pl, e, 0, 0, 0);
        ticks(1);
        if (P(g_pl)->held != e) continue;
        // ---- the pile is on the move: one of its books under the crosshair, taken with the first in hand ----
        for (int o : pile) {
            if (I(o)->mode != IM_FALLING) continue;
            aim(o);
            ticks(1);
            const int t = frame_view().target;
            if (frame_view().what != Q_ITEMS || t < 0 || I(t)->mode != IM_FALLING) continue;
            ++moving_offered;
            game::world_cmd_game(OP_GRAB, g_pl, t, 0, 0, 0);
            ticks(1);
            CHECK_EQ(P(g_pl)->held, t);
            CHECK_EQ(P(g_pl)->stack_items[0], e);
            stacked += P(g_pl)->held == t;
            // ---- let go, it falls, and is not offered again while it does ----
            game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
            ticks(1);
            if (P(g_pl)->held == e && I(t)->mode == IM_FALLING) { aim(t); ticks(1); taken_back += I(t)->mode == IM_FALLING && frame_view().target == t; }
            break;
        }
        empty_hands();
        // ---- and how long until it rests (a tick is a tenth of a second) ----
        int last = 0, still_moving = 0;
        for (int k = 1; k <= 300; ++k) {
            ticks(1);
            still_moving = 0;
            for (int o : pile) still_moving += I(o)->mode == IM_FALLING;
            if (!still_moving) break;
            last = k;
        }
        never += still_moving > 0;
        std::printf("moving: a pile of %d rests %.1f s after its last book was set down%s\n", int(pile.size()), last / 10.f, still_moving ? " -- NOT AT REST" : "");
        for (int o : pile) if (still_moving && I(o)->mode == IM_FALLING) std::printf("  (still moving: %s at %.2f %.2f %.2f)\n", catalog().items[I(o)->cat].id, X(o, 0), X(o, 1), X(o, 2));
    }
    std::printf("moving: %d moving books offered with one in hand, %d stacked, %d offered again as they fell\n", moving_offered, stacked, taken_back);
    CHECK(moving_offered > 0 && stacked == moving_offered);
    CHECK_EQ(taken_back, 0);
    CHECK_EQ(never, 0);
}
