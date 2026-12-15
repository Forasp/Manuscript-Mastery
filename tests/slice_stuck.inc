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
