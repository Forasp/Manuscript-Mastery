// EVERY PUZZLE'S PROMPT CAN BE LOOKED AT. A prompt shows when the crosshair is on its puzzle's object; some of those objects are
// places only, with nothing solid to look at (the stage of the Memory Theatre, a bare sill, an empty peg), and their words
// were never seen. Here a keeper with empty hands stands at places round each and looks at it, through the frame the game
// itself runs; and the things an older save left hanging in the air are set down. Included by test_slice.cpp
namespace mm { void look_set(int yaw_milli, int pitch_milli); }
static bool prompt_seen(int puzzle, const Vec3fp& at, float aim_up) {
    const float px = stuck_f(at.x), py = stuck_f(at.y), pz = stuck_f(at.z), eye = float(P(g_pl)->eye_height) / 1000.f;
    static const float ROUND[] = { 1.0f, 1.4f, 1.8f, 2.6f, 3.4f };
    const std::vector<float> floors = { py, py - 0.45f, py - 0.85f, py - 1.0f, py - 1.5f, py - 1.6f, py - 0.9f };
    for (float fy : floors) for (float d : ROUND) for (int k = 0; k < 16; ++k) {
        const float a = float(k) * 0.3926991f, x = px + std::sin(a) * d, z = pz + std::cos(a) * d;
        // (a place a keeper stands: free, with a floor right under it)
        const Vec3fp f{ milli_fp(mu(x)), milli_fp(mu(fy + 0.02f)), milli_fp(mu(z)) };
        if (!physics().body_fits(f, milli_fp(P(g_pl)->radius))) continue;
        const float o[3] = { x, fy + 0.3f, z }, down[3] = { 0.f, -1.f, 0.f };
        RayHit h;
        if (!physics().raycast(o, down, 0.45f, Q_STATIC, -1, &h)) continue;
        put_player3(x, fy + 0.02f, z);
        ticks(2);
        const float dx = px - x, dy = py + aim_up - (X(g_pl, 1) + eye), dz = pz - z, flat = std::hypot(dx, dz);
        look_set(int(std::atan2(dx, dz) * 1000.f), int(std::atan2(-dy, flat) * 1000.f));
        bliss_frame(16.0); bliss_frame(16.0);
        if (hud_prompt_puzzle() == puzzle) return true;
        if (frame_view().what == Q_ITEMS && frame_view().looked_at == find_object(catalog().names.at(catalog().puzzles[puzzle].prompt_object))) return true;   // (a loose book by it is offered first)
        const SlotState* hook = state_of<SlotState>(T.slot, find_object(catalog().names.at(catalog().puzzles[puzzle].prompt_object)));
        if (hook && hook->occupant >= 0 && frame_view().target == hook->occupant) return true;      // (what hangs on it is: the Buttery's card)
    }
    return false;
}
static void prompts_check() {
    const Catalog& cat = catalog();
    int looked = 0, unseen = 0;
    ticks(20);
    game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
    ticks(3);
    for (int k = 0; k < 8 && P(g_pl)->held >= 0; ++k) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(10); }   // (a new keeper comes with a book in hand)
    CHECK(P(g_pl)->held < 0);
    for (int i = 0; i < cat.puzzle_count; ++i) {
        const PuzzleDef& z = cat.puzzles[i];
        if (z.tier == TIER_SILENT || z.prompt_object < 0 || !z.prompt[0]) continue;
        if (!std::strcmp(z.id, "keepers-bedroom.wake-novel")) continue;      // (a secret, behind the bed: found, not pointed out)
        const int e = find_object(cat.names.at(z.prompt_object));
        if (e < 0) { if (std::strncmp(z.id, "gb.", 3)) { std::printf("  NO OBJECT: %s (%s)\n", z.id, cat.names.at(z.prompt_object)); ++unseen; } continue; }   // (gb: the test scene's)
        bool later = solved(z.id);                            // (done already, or behind an earlier puzzle of the same object: that one's words first)
        for (int j = 0; j < i; ++j) later = later || (cat.puzzles[j].prompt_object == z.prompt_object && cat.puzzles[j].prompt[0] && cat.puzzles[j].tier != TIER_SILENT);
        if (later) { std::printf("  (later: %s)\n", z.id); continue; }
        if (!game::W_entities().active_self(e)) { std::printf("  (not there yet: %s)\n", z.id); continue; }
        ++looked;
        // (its room woken first)
        const Vec3fp at = world_pos(e);
        put_player3(stuck_f(at.x), stuck_f(at.y), stuck_f(at.z));
        ticks(8);
        const bool ok = prompt_seen(i, world_pos(e), 0.f) || prompt_seen(i, world_pos(e), 0.5f) || prompt_seen(i, world_pos(e), 1.2f);
        std::printf("  prompt %s: %s | %s%s\n", ok ? "seen" : "NEVER SEEN", z.id, object_name(e), in_world(e) ? "" : " (not there yet)");
        unseen += !ok;
    }
    std::printf("prompts: %d looked for, %d never seen\n", looked, unseen);
    CHECK(looked >= 40);
    CHECK_EQ(unseen, 0);
}
// A WHEEL TURNED IN AN OLDER SAVE: its stand moved since, it is put there with the face it was left on, once
static void wheels_check() {
    static const struct { const char* name; float ox, oy, oz; } ROWS[] = {
        { "The Cipher Wheel", 2509.6f, 0.8f, -1.f }, { "Lens 2", 3752.4f, 0.78f, -2.f }, { "Lens 3", 3750.f, 0.78f, -2.f }, { "Stage Clock", 4746.f, 2.4f, 8.4f } };
    auto& ents = game::W_entities();
    CHECK(load_scene());
    g_pl = E("Librarian");
    ensure_started();
    Vec3fp now[std::size(ROWS)];
    Quatfp turn[std::size(ROWS)];
    int face[std::size(ROWS)], k = 0;
    for (const auto& r : ROWS) {
        const int e = E(r.name);
        CHECK(e >= 0 && U(e));
        if (e < 0 || !U(e)) return;
        now[k] = ents.local(e).pos;
        const int faces = U(e)->faces / 1000;
        U(e)->face = (U(e)->face + 1) % faces;                  // turned one on, as a keeper would leave it
        wheel_pose(e, U(e));
        face[k] = U(e)->face;
        turn[k++] = ents.local(e).rot;
        ents.local(e).pos = Vec3fp{ milli_fp(mu(r.ox)), milli_fp(mu(r.oy)), milli_fp(mu(r.oz)) };
    }
    const int n = bliss_serialize();
    const std::vector<unsigned char> old(bliss_serialized(), bliss_serialized() + (n > 0 ? n : 0));
    CHECK(load_scene() && bliss_deserialize_now(old.data(), int(old.size())) != 0);
    const auto there = [&](int i) {
        const bliss::Transform& t = ents.local(E(ROWS[i].name));
        return std::fabs(stuck_f(t.pos.x - now[i].x)) < 0.002f && std::fabs(stuck_f(t.pos.y - now[i].y)) < 0.002f && std::fabs(stuck_f(t.pos.z - now[i].z)) < 0.002f;
    };
    for (int i = 0; i < k; ++i) CHECK(!there(i));                // (the save does keep the old place)
    save_after_load(4);
    for (int i = 0; i < k; ++i) {
        const int e = E(ROWS[i].name);
        const Quatfp q = ents.local(e).rot;
        CHECK(there(i));
        CHECK_EQ(int(U(e)->face), face[i]);
        CHECK(std::fabs(stuck_f(q.x) * stuck_f(turn[i].x) + stuck_f(q.y) * stuck_f(turn[i].y) + stuck_f(q.z) * stuck_f(turn[i].z) + stuck_f(q.w) * stuck_f(turn[i].w)) > 0.999f);
    }
    CHECK_EQ(reseat_wheels(), 0);
    std::printf("wheels: %d turned in an older save, put where their stands are now\n", k);
}
static void strays_check() {
    struct Row { const char* id; float x, y, z, ox, oy, oz; };     // where each lies now, and where every release up to v0.1.7 laid it
    static const Row ROWS[] = {
        { "letter-of-appointment", -0.05f, 1.022f, -1.04f, -0.05f, 1.035f, -0.25f }, { "vestibule.bindery-key", 0.42f, 1.036f, -0.95f, 0.25f, 1.03f, -0.55f },
        { "flett-letters-1", 1748.5f, 0.522f, 10.4f, 1748.5f, 0.67f, 10.4f }, { "memory-theatre.image-lamp", 2998.971f, 0.002f, 0.516f, 2999.2f, 1.05f, 0.f },
        { "memory-theatre.image-key", 2998.202f, 0.002f, 1.081f, 2998.748f, 1.05f, 0.938f }, { "memory-theatre.image-ship", 2997.28f, 0.002f, 0.832f, 2997.733f, 1.05f, 1.17f },
        { "memory-theatre.image-bell", 2996.901f, 0.002f, -0.044f, 2996.919f, 1.05f, 0.521f }, { "memory-theatre.image-thread", 2997.349f, 0.002f, -0.887f, 2996.919f, 1.05f, -0.521f },
        { "memory-theatre.image-gate", 2998.287f, 0.002f, -1.062f, 2997.733f, 1.05f, -1.17f }, { "memory-theatre.image-hand", 2999.009f, 0.002f, -0.437f, 2998.748f, 1.05f, -0.938f } };
    // (a board's place is under its middle: its origin is its foot, off to one side once it lies)
    auto pose = [](int e) { return in_world(e) ? game::W_entities().world(e) : game::W_entities().local(e); };
    auto where = [&](int e) {
        const bliss::Transform w = pose(e);
        if (std::strncmp(catalog().items[I(e)->cat].id, "memory-theatre.image-", 21)) return w.pos;
        const Vec3fp half = bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), milli_fp(mu(0.0825f)), fp::from_int(0) });
        const bool flat = stuck_f(half.y) < 0.04f;
        return Vec3fp{ w.pos.x + half.x, flat ? w.pos.y - milli_fp(mu(0.008f)) : w.pos.y, w.pos.z + half.z };
    };
    auto flat = [&](int e) { return stuck_f(bliss::q_rotate(pose(e).rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) }).y) > 0.99f; };
    auto at = [&](int e, float x, float y, float z) {
        const Vec3fp p = where(e);
        const bool ok = std::fabs(stuck_f(p.x) - x) < 0.05f && std::fabs(stuck_f(p.y) - y) < 0.05f && std::fabs(stuck_f(p.z) - z) < 0.05f;
        if (!ok) std::printf("  (%s at %.3f %.3f %.3f, not %.3f %.3f %.3f)\n", I(e)->cat >= 0 ? catalog().items[I(e)->cat].id : "?", stuck_f(p.x), stuck_f(p.y), stuck_f(p.z), x, y, z);
        return ok;
    };
    const std::vector<unsigned char> old = stuck_file(MM_PROJECT_DIR "/../tests/fixtures/saves/v012_stuck_in_chair.sav");
    for (const bool moved : { false, true }) {
        CHECK(old.size() > 1000 && load_scene() && bliss_deserialize_now(old.data(), int(old.size())) != 0);
        g_pl = E("Librarian");
        ensure_started();
        for (const Row& r : ROWS) {
            const int e = item_named(r.id);
            CHECK(e >= 0);
            if (e < 0) return;
            // (a save keeps the places of the rooms it has been in: this one has been in the Vestibule, and its keeper has had
            //  the letter. The key is as v0.1.2 left it; the rest are put where a keeper who had been there would have them)
            if (!std::strcmp(r.id, "vestibule.bindery-key")) CHECK(at(e, r.ox, r.oy, r.oz));
            I(e)->flags &= ~IF_FOUND;
            const Vec3fp was{ milli_fp(mu(r.ox)), milli_fp(mu(r.oy)), milli_fp(mu(r.oz)) };
            if (in_world(e)) physics().teleport(e, was, game::W_entities().local(e).rot);
            else game::W_entities().local(e).pos = was;
            if (!std::strncmp(r.id, "memory-theatre.image-", 21)) {     // (standing, as every release laid it)
                if (in_world(e)) physics().teleport(e, was, Quatfp{ fp::from_int(0), fp::from_int(0), fp::from_int(0), fp::from_int(1) });
                else game::W_entities().local(e).rot = Quatfp{ fp::from_int(0), fp::from_int(0), fp::from_int(0), fp::from_int(1) };
            }
            if (moved) I(e)->flags |= IF_FOUND;               // taken once and put back where it was: the player's
        }
        save_after_load(4);
        for (const Row& r : ROWS) {
            const int e = item_named(r.id);
            CHECK(moved ? at(e, r.ox, r.oy, r.oz) : at(e, r.x, r.y, r.z));
            if (!std::strncmp(r.id, "memory-theatre.image-", 21)) CHECK(flat(e) == !moved);
        }
        if (moved) continue;
        CHECK_EQ(lay_boards(), 0);
        CHECK_EQ(bring_out_strays(), 0);                       // nothing is moved twice
        game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
        for (const char* room : { "Room: Vestibule", "Room: Chronicle Stacks", "Room: Memory Theatre" }) {     // at rest there, its room awake
            const int re = E(room);
            put_player(X(re, 0) + (std::strstr(room, "Vestibule") ? 3.f : -3.f), X(re, 2) + 2.f);
            ticks(90);
            for (const Row& r : ROWS) if (const int e = item_named(r.id); std::fabs(X(e, 0) - X(re, 0)) < 60.f) {
                CHECK(at(e, r.x, r.y, r.z));
            }
        }
        const int n = bliss_serialize();
        const std::vector<unsigned char> again(bliss_serialized(), bliss_serialized() + (n > 0 ? n : 0));
        CHECK(load_scene() && bliss_deserialize_now(again.data(), int(again.size())) != 0);
        save_after_load(4);
        for (const Row& r : ROWS) CHECK(at(item_named(r.id), r.x, r.y, r.z));
    }
}
