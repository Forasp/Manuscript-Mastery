// THE BOOK DROP'S LID OPENS (the v0.1.4 playtest: ten registers home and no seventh to be found: it lies in the drop room's
// hopper, under a lid that nothing opened, so the register run, the desk's drawer and the Bindery's key were out of every
// player's reach -- and the slice took the book by name, so no test had looked). Here it is got as a player gets it: from
// where a keeper can stand, by what the hands' ray meets. Included by test_slice.cpp
static bool lid_ray(const float* eye, const float* at, RayHit* h, u32 mask = Q_ITEMS | Q_STATIC) {
    float d[3] = { at[0] - eye[0], at[1] - eye[1], at[2] - eye[2] };
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (float& v : d) v /= l;
    return physics().raycast(eye, d, float(P(g_pl)->reach) / 1000.f, mask, P(g_pl)->held, h);
}
// the places round (x, z) a keeper stands free on the floor, and how many of them have the ray on `item` within reach
static int lid_places(float x, float z, int item, float* sx, float* sz, int* stood) {
    int n = 0, best_seen = 0;
    *stood = 0;
    for (int r = 0; r < 4; ++r) for (int k = 0; k < 24; ++k) {
        const float a = float(k) * 0.2618f, d = 0.7f + 0.25f * float(r);
        const Vec3fp f{ milli_fp(mu(x + std::sin(a) * d)), fp::from_int(0), milli_fp(mu(z + std::cos(a) * d)) };
        if (room_idx_at(f) != catalog().find_room("vestibule") || !physics().body_fits(f, milli_fp(P(g_pl)->radius))) continue;
        ++*stood;
        const float eye[3] = { x + std::sin(a) * d, float(P(g_pl)->eye_height) / 1000.f, z + std::cos(a) * d };
        const int body = game::W_entities().first_child(item);
        // (any part of it that shows will do: points all over its box, not its middle alone, which a side may hide)
        const bliss::Transform& w = game::W_entities().world(body);
        auto& cc = game::W_comps();
        int seen = 0;
        for (int i = 0; i < 125; ++i) {
            const int g[3] = { i % 5 - 2, i / 5 % 5 - 2, i / 25 - 2 };
            const Vec3fp q = w.pos + bliss::q_rotate(w.rot, Vec3fp{ milli_fp(cc.get_field(u32(T.collider), body, 3) * g[0] * 45 / 100), milli_fp(cc.get_field(u32(T.collider), body, 4) * g[1] * 45 / 100),
                                                                    milli_fp(cc.get_field(u32(T.collider), body, 5) * g[2] * 45 / 100) });
            const float at[3] = { stuck_f(q.x), stuck_f(q.y), stuck_f(q.z) };
            RayHit h;
            seen += lid_ray(eye, at, &h) && h.entity == item;
        }
        if (seen > best_seen) { best_seen = seen; *sx = eye[0]; *sz = eye[2]; }
        if (seen >= 5) ++n;
    }
    std::printf("  (of 125 points of it, %d show from the best place, %.2f %.2f)\n", best_seen, *sx, *sz);
    return n;
}
// every place a keeper can WALK to from (x, y, z), by the walking rule itself, on a 0.3 m grid: the feet of each
struct Walked { std::vector<Vec3fp> at; std::unordered_map<i64, int> cell; };
static i64 walked_key(const Vec3fp& p) {
    const auto q = [](fp v) { const i64 m = i64(fp_milli(v)); return m >= 0 ? m / 300 : -((-m + 299) / 300); };
    return (q(p.x) + 500000) * 1000000007LL + (q(p.z) + 500000) * 4096 + (i64(fp_milli(p.y)) + 20000) / 700;
}
static Walked walk_from(const Vec3fp& start, size_t cap = 60000) {
    Walked w;
    w.at.push_back(start);
    w.cell[walked_key(start)] = 0;
    for (size_t k = 0; k < w.at.size() && w.at.size() < cap; ++k)
        for (int d = 0; d < 8; ++d) {
            const float a = float(d) * 0.7853982f;
            const Vec3fp step{ milli_fp(i32(std::sin(a) * 80.f)), fp::from_int(0), milli_fp(i32(std::cos(a) * 80.f)) };
            Vec3fp p = w.at[k];
            i32 vy = 0;
            for (int t = 0; t < 4; ++t) p = physics().move_character_vy(p, step, milli_fp(P(g_pl)->radius), &vy);
            if (vy) continue;                                 // (a fall: not a walk)
            const i64 c = walked_key(p);
            if (w.cell.count(c)) continue;
            w.cell[c] = int(w.at.size());
            w.at.push_back(p);
        }
    return w;
}
static void drop_lid_check() {
    auto open_it = [](const char* when) {
        g_pl = E("Librarian");
        const int hopper = drop_hopper(), lid = E("Hopper Lid"), seventh = item_named("register-of-keepers-seventh"), diary = item_named("loop-diary-of-a-june-snow");
        const float hx = X(hopper, 0), hz = X(hopper, 2);
        put_player(hx - 0.2f, hz + 1.3f);
        ticks(10);
        {   // the hopper is walked to, from the middle of the Vestibule
            const int vest = E("Room: Vestibule");
            const Walked w = walk_from(Vec3fp{ milli_fp(mu(X(vest, 0))), fp::from_int(0), milli_fp(mu(X(vest, 2))) });
            float near_ = 1e9f;
            for (const Vec3fp& q : w.at) if (std::fabs(stuck_f(q.y)) < 0.3f) near_ = std::min(near_, std::hypot(stuck_f(q.x) - hx, stuck_f(q.z) - hz));
            std::printf("  (walking from the middle of the Vestibule: %d places, the nearest %.2f m from the hopper)\n", int(w.at.size()), near_);
            CHECK(near_ < 1.2f);
        }
        float sx = 0, sz = 0;
        int stood = 0;
        CHECK(drop_lid_shut(hopper) && drop_lid_shut(lid));
        const int shut = lid_places(hx, hz, seventh, &sx, &sz, &stood);
        CHECK(stood >= 6);
        CHECK_EQ(shut, 0);                                    // (the fault: from nowhere)
        // the crosshair on the lid or the hopper's side meets the one or the other, which is what offers "open the lid"
        const float eye[3] = { X(g_pl, 0), 1.6f, X(g_pl, 2) }, on_lid[3] = { hx + 0.1f, 0.87f, hz + 0.2f };
        RayHit h;
        CHECK(lid_ray(eye, on_lid, &h, Q_STATIC) && drop_lid_shut(h.entity));
        game::world_cmd_game(OP_GRAB, g_pl, hopper, 0, 0, 0);
        ticks(2);
        CHECK(library()->drop_lid > 0 && library()->drop_lid < 1000);   // (it swings)
        ticks(40);
        CHECK_EQ(library()->drop_lid, 1000);
        CHECK(!drop_lid_shut(hopper));
        const int open = lid_places(hx, hz, seventh, &sx, &sz, &stood);
        // the diary that lay on the lid: on the floor, by the feet
        const float dy = X(diary, 1), dd = std::hypot(X(diary, 0) - X(g_pl, 0), X(diary, 2) - X(g_pl, 2));
        std::printf("the Book Drop's lid, %s: shut, the Seventh's register from %d of %d places; open, from %d; the diary at height %.2f, %.2f m from the keeper\n", when, shut, stood, open, dy, dd);
        CHECK(open >= 3);
        CHECK(dy > -0.05f && dy < 0.2f && dd < 1.2f);
        // and by pointing at the hopper, from wherever a keeper can stand by it
        {
            game::world_cmd_game(OP_PLACE, g_pl, -1, 1, 0, 0);
            ticks(3);
            int at_it = 0, places = 0;
            for (int k = 0; k < 24; ++k) {
                const float a = float(k) * 0.2618f, px = hx + std::sin(a) * 1.1f, pz = hz + std::cos(a) * 1.1f;
                const Vec3fp f{ milli_fp(mu(px)), fp::from_int(0), milli_fp(mu(pz)) };
                if (room_idx_at(f) != catalog().find_room("vestibule") || !physics().body_fits(f, milli_fp(P(g_pl)->radius))) continue;
                put_player(px, pz);
                ticks(1);
                look_set(int(std::lround(std::atan2(hx - px, hz - pz) * 1000.f)), 600);
                ticks(2);
                ++places;
                const FrameView& v = frame_view();
                const int t = v.what == Q_ITEMS ? v.target : -1;
                at_it += t >= 0 && std::hypot(X(t, 0) - hx, X(t, 2) - hz) < 0.45f;
            }
            std::printf("  (pointing at the open hopper offers what is in it from %d of %d places)\n", at_it, places);
            CHECK(places >= 6 && at_it == places);
        }
        // taken as a player takes it, from the best of those places
        put_player(sx, sz);
        ticks(3);
        game::world_cmd_game(OP_GRAB, g_pl, seventh, 0, 0, 0);
        ticks(3);
        CHECK_EQ(P(g_pl)->held, seventh);
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
        ticks(20);
        // nobody is shut in by it: round the hopper a keeper still walks
        CHECK(stuck_best_way(world_pos(g_pl)) > 0.5f);
    };
    CHECK(load_scene());
    ticks(20);
    open_it("a new game");
    // saved and loaded, it stands open
    {
        const int n = bliss_serialize();
        const std::vector<unsigned char> save(bliss_serialized(), bliss_serialized() + (n > 0 ? n : 0));
        const bliss::Quatfp was = game::W_entities().local(E("Hopper Lid")).rot;
        CHECK(load_scene() && bliss_deserialize_now(save.data(), int(save.size())) != 0);
        ticks(3);
        const bliss::Quatfp is = game::W_entities().local(E("Hopper Lid")).rot;
        CHECK(library()->drop_lid == 1000 && was.x.raw == is.x.raw && was.y.raw == is.y.raw && was.z.raw == is.z.raw && was.w.raw == is.w.raw);
    }
    // a save from before the lid opened (v0.1.2's): shut, and it opens
    {
        const std::vector<unsigned char> old = stuck_file(MM_PROJECT_DIR "/../tests/fixtures/saves/v012_stuck_in_chair.sav");
        CHECK(!old.empty() && load_scene() && bliss_deserialize_now(old.data(), int(old.size())) != 0);
        g_pl = E("Librarian");
        CHECK_EQ(library()->drop_lid, 0);
        game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
        game::world_cmd_game(OP_PLACE, g_pl, -1, 1, 0, 0); ticks(3);
        for (int k = 0; k < 4 && P(g_pl)->held >= 0; ++k) { game::world_cmd_game(OP_PLACE, g_pl, -1, 1, 0, 0); ticks(3); }
        open_it("a v0.1.2 save");
    }
}
