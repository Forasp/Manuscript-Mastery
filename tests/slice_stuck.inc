// THE TOPPLED CHAIR (v0.1.2's playtest: a keeper walked over SM_Chair_Toppled in the Vestibule and could not move again, in any
// direction, and saved there). A body's capsule starts a step (0.38 m) above its feet: standing on the chair's back, 0.13 m
// up, its foot was inside the seat, and from there every sweep began in contact. Included by test_slice.cpp
static const int STUCK_HZ = 30;
// how far the body gets from `at` in 20 ticks, walking each of 16 ways: the best of them
static float stuck_best_way(const Vec3fp& at, float* dir_out = nullptr) {
    float best = 0.f;
    for (int d = 0; d < 16; ++d) {
        const float a = float(d) * 0.392699f;
        Vec3fp p = at;
        i32 vy = 0;
        const Vec3fp step{ milli_fp(i32(std::sin(a) * 83.f)), fp::from_int(0), milli_fp(i32(std::cos(a) * 83.f)) };
        for (int k = 0; k < 20; ++k) p = physics().move_character_vy(p, step, milli_fp(P(g_pl)->radius), &vy);
        const float l = std::hypot((p.x - at.x).to_float_presentation_only(), (p.z - at.z).to_float_presentation_only());
        if (l > best) { best = l; if (dir_out) *dir_out = a; }
    }
    return best;
}
struct StuckWalks { int walks = 0, trapped = 0; std::vector<Vec3fp> at; };
// walk over a thing at (cx, cz) from 48 ways, at a crouch, a walk and a sprint, straight at it and to each side of it
static StuckWalks stuck_walks(float cx, float cz, float floor_y, float from = 1.7f) {
    StuckWalks r;
    for (int d = 0; d < 48; ++d) for (float mps : { 0.7f, 2.5f, 4.5f }) for (int side = -4; side <= 4; ++side) {
        const float a = float(d) * 0.1308997f, sx = std::sin(a), cz_ = std::cos(a), off = float(side) * 0.12f;
        Vec3fp p{ milli_fp(mu(cx - sx * from + cz_ * off)), milli_fp(mu(floor_y)), milli_fp(mu(cz - cz_ * from - sx * off)) };
        i32 vy = 0;
        if (stuck_best_way(p) < 0.3f) continue;               // (it starts in something: no walk)
        ++r.walks;
        const Vec3fp step{ milli_fp(i32(sx * mps * 1000.f / float(STUCK_HZ))), fp::from_int(0), milli_fp(i32(cz_ * mps * 1000.f / float(STUCK_HZ))) };
        for (int k = 0; k < int(2.f * from * float(STUCK_HZ) / mps); ++k) {
            const Vec3fp was = p;
            p = physics().move_character_vy(p, step, milli_fp(P(g_pl)->radius), &vy);
            if ((p.x - was.x).raw || (p.z - was.z).raw) continue;
            if (stuck_best_way(p) < 0.05f) { ++r.trapped; r.at.push_back(p); }
            break;
        }
    }
    return r;
}
static float stuck_f(fp v) { return v.to_float_presentation_only(); }
// what a save made while stuck must keep
struct StuckKept { i32 held = -1, stack[MM_STACK_CAP], bag[MM_BAG_CAP], teja = 0, run = 0, spells[MM_SPELL_CAP], known[MM_KNOWN_CAP]; };
static StuckKept stuck_kept() {
    StuckKept k;
    std::memset(&k, 0, sizeof(k));                             // (compared whole)
    const PlayerState* p = P(g_pl);
    k.held = p->held; k.teja = bal("teja"); k.run = library()->run_ticks;
    std::memcpy(k.stack, p->stack_items, sizeof(k.stack)); std::memcpy(k.bag, p->bag_items, sizeof(k.bag));
    std::memcpy(k.spells, p->spells, sizeof(k.spells)); std::memcpy(k.known, p->known, sizeof(k.known));
    return k;
}
static std::vector<unsigned char> stuck_file(const char* path) {
    std::vector<unsigned char> d;
    if (FILE* f = std::fopen(path, "rb")) { unsigned char b[65536]; size_t k; while ((k = std::fread(b, 1, sizeof(b), f)) > 0) d.insert(d.end(), b, b + k); std::fclose(f); }
    return d;
}
// the trap shown, and a save made in it (MM_SLICE_STUCK_SAVE=<file>): v0.1.2's build writes tests/fixtures' stuck save with this
static int stuck_repro() {
    const int vest = E("Room: Vestibule"), chair = E("Vestibule Chair_Toppled");
    put_player(X(vest, 0), X(vest, 2));
    ticks(20);
    const StuckWalks w = stuck_walks(X(chair, 0), X(chair, 2), 0.f);
    std::printf("the toppled chair at %.2f %.2f: %d walks over it, %d ended stuck\n", X(chair, 0), X(chair, 2), w.walks, w.trapped);
    for (size_t k = 0; k < w.at.size() && k < 6; ++k)
        std::printf("  (stuck at %.3f %.3f %.3f)\n", stuck_f(w.at[k].x), stuck_f(w.at[k].y), stuck_f(w.at[k].z));
    const char* out = std::getenv("MM_SLICE_STUCK_SAVE");
    if (!out || !*out || w.at.empty()) return w.trapped;
    // a keeper who has played: books home, teja, a book in the bag, two in the hands
    auto& comps = game::W_comps();
    int got = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && got < 12; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const ItemState* it = I(e);
        if (it->mode != IM_LOOSE || !in_world(e) || it->cat < 0 || !catalog().items[it->cat].is_book || catalog().items[it->cat].curse >= 0) continue;
        const int home = shelf_home_slot(e);
        if (home < 0 || room_idx_at(world_pos(home)) != room_idx_at(world_pos(g_pl))) continue;
        if (P(g_pl)->held >= 0 && got < 10) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3); }
        put_player(X(e, 0), X(e, 2));
        game::world_cmd_game(OP_GRAB, g_pl, e, 0, 0, 0); ticks(3);
        if (got < 10) { put_player(X(home, 0), X(home, 2)); game::world_cmd_game(OP_PLACE, g_pl, home, 0, 0, 0); ticks(3); }
        ++got;
    }
    const Vec3fp s = w.at[w.at.size() / 2];
    put_player3(stuck_f(s.x), stuck_f(s.y), stuck_f(s.z));
    // (by the real command, every way, a second each: as the player tried)
    ticks(5);
    const float x0 = X(g_pl, 0), z0 = X(g_pl, 2);
    float far_ = 0.f;
    for (int d = 0; d < 8; ++d) for (bool sprint : { false, true }) {
        const int f = d == 0 || d == 1 || d == 7 ? 1 : d >= 3 && d <= 5 ? -1 : 0, r = d >= 1 && d <= 3 ? 1 : d >= 5 ? -1 : 0;
        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(f, r, false, sprint), 0, 0, 0);
        ticks(12);
        far_ = std::max(far_, std::hypot(X(g_pl, 0) - x0, X(g_pl, 2) - z0));
    }
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), 0, 0, 0);
    ticks(2);
    game::world_cmd_game(OP_PAUSE, g_pl, 1, 0, 0, 0);          // Save and quit: from the pause card
    ticks(2);
    const int n = game::world_serialize();
    std::printf("the keeper at %.3f %.3f %.3f, every way tried: %.3f m; holding %d, teja %d, run %d; the save %d bytes to %s\n", X(g_pl, 0), X(g_pl, 1),
                X(g_pl, 2), far_, P(g_pl)->held, bal("teja"), library()->run_ticks, n, out);
    if (FILE* f = n > 0 ? std::fopen(out, "wb") : nullptr) { std::fwrite(game::world_serialized(), 1, size_t(n), f); std::fclose(f); }
    return w.trapped;
}

// free it both ways: from where it is put, walking each of 16 ways by the real command, and by "I'm stuck"
static float stuck_walk_out(const Vec3fp& at, int ways, int* freed) {
    float least = 1e9f;
    *freed = 0;
    for (int d = 0; d < ways; ++d) {
        put_player3(stuck_f(at.x), stuck_f(at.y), stuck_f(at.z), float(d) * 360.f / float(ways));
        ticks(1);
        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(1, 0, false), P(g_pl)->yaw, 0, 0);
        ticks(12);                                            // (over a second)
        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), P(g_pl)->yaw, 0, 0);
        ticks(1);
        const float l = std::hypot(X(g_pl, 0) - stuck_f(at.x), X(g_pl, 2) - stuck_f(at.z));
        if (l > 0.5f) ++*freed;
        if (l < least) least = l;
    }
    return least;
}
static bool stuck_press(const char* what) {
    const Vec3fp was = world_pos(g_pl);
    const int room = room_idx_at(was);
    game::world_cmd_game(OP_UNSTICK, g_pl, 0, 0, 0, 0);
    ticks(3);
    const Vec3fp at = world_pos(g_pl);
    const bool fits = physics().body_fits(at, milli_fp(P(g_pl)->radius));
    const float way = stuck_best_way(at), y0 = X(g_pl, 1);
    ticks(20);
    const bool stands = std::fabs(X(g_pl, 1) - y0) < 0.05f;
    const bool ok = fits && way > 1.f && stands && (room < 0 || room_idx_at(at) == room);
    std::printf("  (I'm stuck, %s: %.2f %.2f %.2f -> %.2f %.2f %.2f; %s, %s, walks %.2f m, %s)\n", what, stuck_f(was.x), stuck_f(was.y), stuck_f(was.z),
                stuck_f(at.x), stuck_f(at.y), stuck_f(at.z), fits ? "clear" : "NOT CLEAR", stands ? "on a floor" : "FALLS", way,
                room_idx_at(at) == room ? "the same room" : "another room");
    return ok;
}
static void stuck_check() {
    const int vest = E("Room: Vestibule"), chair = E("Vestibule Chair_Toppled");
    put_player(X(vest, 0), X(vest, 2));
    ticks(20);
    // ---- 1. no walk over the chair ends stuck ----
    const StuckWalks w = stuck_walks(X(chair, 0), X(chair, 2), 0.f);
    std::printf("the toppled chair: %d walks over it, %d ended stuck\n", w.walks, w.trapped);
    CHECK(w.walks > 500);
    CHECK_EQ(w.trapped, 0);
    // ---- 2. v0.1.2's own save, made stuck in it from the pause card (tests/fixtures/saves; written by stuck_repro on that build) ----
    const std::vector<unsigned char> save = stuck_file(MM_PROJECT_DIR "/../tests/fixtures/saves/v012_stuck_in_chair.sav");
    CHECK(!save.empty());
    auto load = [&]() {
        const bool ok = load_scene() && bliss_deserialize_now(save.data(), int(save.size())) != 0;
        g_pl = E("Librarian");
        return ok;
    };
    if (!save.empty() && load()) {
        const StuckKept k0 = stuck_kept();
        const Vec3fp at = world_pos(g_pl);
        CHECK(library()->paused == 1 && k0.held >= 0 && k0.teja > 0 && k0.run > 0);
        CHECK(!physics().body_fits(at, milli_fp(P(g_pl)->radius)));   // (stuck it is)
        ticks(10);
        const StuckKept k1 = stuck_kept();
        CHECK(!std::memcmp(&k0, &k1, sizeof(k0)));
        int freed = 0;
        const float least = stuck_walk_out(at, 16, &freed);
        std::printf("v0.1.2's save at %.2f %.2f %.2f: walking out, %d ways of 16 free (the least %.2f m)\n", stuck_f(at.x), stuck_f(at.y), stuck_f(at.z), freed, least);
        CHECK_EQ(freed, 16);
        const StuckKept k2 = stuck_kept();
        CHECK(!std::memcmp(&k0, &k2, sizeof(k0)));             // (paused still: the run's timer too)
        CHECK(load());
        CHECK(stuck_press("v0.1.2's save"));
        const StuckKept k3 = stuck_kept();
        CHECK(!std::memcmp(&k0, &k3, sizeof(k0)));
        std::printf("  (kept, walking and by the button: holding %d, teja %d, run %d, the stack, the bag, the spells, what is known)\n", k3.held, k3.teja, k3.run);
        game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
        ticks(2);
    } else CHECK(false);
    // ---- 3. "I'm stuck" from inside a case, under the floor, in mid-air, possessed; and only for who asked ----
    P(g_pl)->free_set = 0;                                    // (as from a save before this build: no place noted)
    {
        auto& comps = game::W_comps();
        int deep = -1;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n && deep < 0; ++i) {
            const int s = comps.instance_entity(u32(T.slot), i);
            if (in_world(s) && X(s, 1) > 0.5f && X(s, 1) < 1.2f && !physics().body_fits(Vec3fp{ milli_fp(mu(X(s, 0))), fp::from_int(0), milli_fp(mu(X(s, 2))) }, milli_fp(P(g_pl)->radius))) deep = s;
        }
        CHECK(deep >= 0);
        if (deep >= 0) { put_player3(X(deep, 0), 0.f, X(deep, 2)); ticks(1); CHECK(stuck_press("inside a case")); }
        put_player3(X(vest, 0), -1.2f, X(vest, 2));
        CHECK(stuck_press("under the floor"));
        put_player3(X(vest, 0), 2.0f, X(vest, 2));
        CHECK(stuck_press("in mid-air"));
        P(g_pl)->fit = 1; P(g_pl)->possess_t = 50; P(g_pl)->possess_end = 5000;
        put_player3(X(chair, 0), 0.f, X(chair, 2));
        CHECK(stuck_press("possessed, on the chair"));
        P(g_pl)->fit = 0; P(g_pl)->possess_t = 0; P(g_pl)->possess_end = 0;
        CHECK(simulacrum_join(1) >= 0);
        ticks(2);
        const int sim = body_for_slot(1);
        if (sim >= 0) {
            const Vec3fp s0 = world_pos(sim);
            game::world_cmd_game(OP_UNSTICK, g_pl, 0, 0, 0, 0);
            ticks(2);
            CHECK(bliss::fp_length(world_pos(sim) - s0) < milli_fp(mu(0.05f)));
            simulacrum_leave(1);
            ticks(1);
        }
    }
    // ---- 4. the last place walked freely is noted, and is where it goes back to ----
    put_player(X(vest, 0), X(vest, 2), 0);
    ticks(2);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(1, 0, false), P(g_pl)->yaw, 0, 0);
    ticks(10);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), P(g_pl)->yaw, 0, 0);
    ticks(1);
    CHECK_EQ(P(g_pl)->free_set, 1);
    const float fx = float(P(g_pl)->free_x) / 1000.f, fz = float(P(g_pl)->free_z) / 1000.f;
    put_player3(X(chair, 0), 0.f, X(chair, 2));
    CHECK(stuck_press("after a walk"));
    CHECK(std::hypot(X(g_pl, 0) - fx, X(g_pl, 2) - fz) < 0.05f);
    // ---- 5. the last resort, the Vestibule's door, is clear floor ----
    {
        Vec3fp at{};
        bool ok = false;
        auto& comps = game::W_comps();
        for (u32 i = 0, n = comps.instance_count(u32(T.door)); i < n && !ok; ++i) {
            const int de = comps.instance_entity(u32(T.door), i);
            const auto* d = static_cast<const DoorState*>(comps.instance_state(u32(T.door), i));
            const bliss::Transform& t = game::W_entities().world(de);
            at = t.pos + bliss::q_rotate(t.rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) }) * milli_fp(d->spawn);
            at.y = t.pos.y;
            ok = room_idx_at(at) == catalog().find_room("vestibule");
        }
        CHECK(ok && physics().body_fits(at, milli_fp(P(g_pl)->radius)) && stuck_best_way(at) > 1.f);
    }
    put_player(X(vest, 0), X(vest, 2));
    ticks(2);
}
