// ---- 120k OBJECTS, MEASURED (bliss_smoke --scale; 2026-11-28; docs/scale.md ▸ 120k objects) ----
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp before main(). Builds the synthetic house (scale_house.inc: by default
// 33 rooms x 1800 volumes, two objects a volume, ~121k objects and ~119k unique strings) and
// measures what that size costs, end to end:
//   1. building it, and a tick with the keeper in one room (the other 32 dormant);
//   2. THE SCENE FILE (.bsb): written, its size raw and LZ-packed (what a download costs), loaded
//      back into an empty engine, and written again byte for byte;
//   3. A SNAPSHOT (a join package's world, a load point): written, its size raw and packed, restored,
//      and the tick hash after it is the hash before;
//   4. A SAVE (world_serialize: what changed since the scene was built) and a JOIN PACKAGE;
//   5. memory: the sim heap and the string table.
// Asserted: everything round-trips and the counts hold. Timings are printed, never asserted.
// BLISS_SCALE_ROOMS / BLISS_SCALE_BOOKS change the size.

static int scale_test() {
    using namespace game;
    auto envi = [](const char* k, int d) { const char* v = std::getenv(k); return v ? std::atoi(v) : d; };
    const int ROOMS = envi("BLISS_SCALE_ROOMS", 33), BOOKS = envi("BLISS_SCALE_BOOKS", 1800), HZ = 30;
    const int objects = scale_house_objects(ROOMS, BOOKS), books = ROOMS * BOOKS;
    auto pow2 = [](int v) { int p = 1024; while (p < v) p <<= 1; return p; };
    bliss_set_cap("entities", pow2(objects + objects / 8));
    bliss_set_cap("colliders", pow2(objects));
    bliss_set_cap("collider_pairs", pow2(objects));
    bliss_set_cap("renders", pow2(books + 256));
    bliss_set_cap("component:RigidBody", pow2(books + 64));
    bliss_set_cap("component:MeshRenderer", pow2(books + 64));
    bliss_set_cap("scene_kb", envi("BLISS_SCALE_SCENE_KB", 98304));
    bliss_set_cap("save_kb", envi("BLISS_SCALE_SAVE_KB", 98304));
    bliss_set_cap("physics_bodies", 4096);
    bliss_set_cap("physics_colliders", 8192);
    bliss_set_cap("physics_pairs", 16384);
    const int sim_mb = envi("BLISS_SCALE_SIM_MB", 384);
    if (!bliss_init_config(16, sim_mb, 16, 4, 1) || !bliss_init()) { std::fprintf(stderr, "scale: init failed\n"); return 1; }
    auto fail = [](const std::string& w) { std::fprintf(stderr, "scale: FAILED: %s\n", w.c_str()); return 1; };
    bliss_set_physics_model(1);
    bliss_set_sim_hz(HZ);
    const double dt = 1000.0 / HZ;
    auto heap_used = [&]() { return double(usize(sim_mb) * MB - g_engine.heaps().sim().remaining()) / double(MB); };
    auto hash = []() { return (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo(); };
    auto lz_size = [](const u8* p, usize n) {
        std::vector<u8> out(lz_bound(n));
        return lz_compress(p, n, out.data(), out.size());
    };

    // ---- 1. build, and a tick ----
    double t0 = prof_now_ms();
    const int made = scale_house_build(ROOMS, BOOKS);
    const double build_ms = prof_now_ms() - t0;
    if (made != objects) return fail("the house made " + std::to_string(made) + " objects, want " + std::to_string(objects));
    for (int k = 0; k < 4; ++k) bliss_frame(dt);
    t0 = prof_now_ms();
    for (int k = 0; k < 60; ++k) bliss_frame(dt);
    const double frame_ms = (prof_now_ms() - t0) / 60.0;
    std::printf("scale: %d rooms x %d volumes = %d objects, %u strings (%.1f MB), %d bodies asleep; built in %.0f ms; "
                "a frame with 32 rooms dormant %.3f ms; sim heap %.1f MB used\n",
                ROOMS, BOOKS, made, unsigned(g_table.count()), double(g_table.bytes_used()) / double(MB), books, build_ms, frame_ms,
                heap_used());
    const u64 h_before = hash();

    // ---- 2. the scene file ----
    t0 = prof_now_ms();
    const int bsb = bliss_bsb_write();
    const double bsb_write_ms = prof_now_ms() - t0;
    if (bsb <= 0) return fail("the .bsb did not fit scene_kb " + std::to_string(bliss_get_cap("scene_kb")));
    std::vector<u8> file(g_bsb, g_bsb + bsb);
    const usize bsb_lz = lz_size(file.data(), file.size());
    t0 = prof_now_ms();
    const int loaded = bliss_bsb_load(bsb);
    const double bsb_load_ms = prof_now_ms() - t0;
    if (!loaded || int(g_entities.object_count()) != objects - 0)
        return fail("the .bsb loaded " + std::to_string(g_entities.object_count()) + " objects, want " + std::to_string(objects));
    const int bsb2 = bliss_bsb_write();
    if (bsb2 != bsb || std::memcmp(g_bsb, file.data(), usize(bsb)) != 0) return fail("write -> load -> write is not byte-stable");
    std::printf("scale: .bsb %.1f MB (%.1f MB LZ-packed, %.0f B a volume), written in %.0f ms, loaded in %.0f ms, rewritten byte for byte\n",
                bsb / double(MB), bsb_lz / double(MB), double(bsb) / books, bsb_write_ms, bsb_load_ms);
    bliss_bsb_load(bsb);
    for (int k = 0; k < 4; ++k) bliss_frame(dt);

    // ---- 3. a snapshot ----
    const u64 h0 = hash();
    t0 = prof_now_ms();
    const int snap = bliss_snapshot_write();
    const double snap_ms = prof_now_ms() - t0;
    if (snap <= 0) return fail("the snapshot did not fit save_kb " + std::to_string(bliss_get_cap("save_kb")));
    std::vector<u8> sbytes(g_bsav, g_bsav + snap);
    const usize snap_lz = lz_size(sbytes.data(), sbytes.size());
    for (int k = 0; k < 10; ++k) bliss_frame(dt);
    const u64 h_after10 = hash();
    std::memcpy(g_bsav, sbytes.data(), sbytes.size());
    t0 = prof_now_ms();
    if (!bliss_snapshot_restore(snap)) return fail("the snapshot did not restore");
    const double restore_ms = prof_now_ms() - t0;
    if (hash() != h0) return fail("the hash after a restore is not the hash it was taken at");
    for (int k = 0; k < 10; ++k) bliss_frame(dt);
    if (hash() != h_after10) return fail("ten ticks after a restore are not the ten ticks before it");
    std::printf("scale: snapshot %.1f MB (%.1f MB LZ-packed), written in %.0f ms, restored in %.0f ms, the same 10 ticks after\n",
                snap / double(MB), snap_lz / double(MB), snap_ms, restore_ms);

    // ---- 4. a save, a join package ----
    t0 = prof_now_ms();
    const int save = serialize_world();
    const double save_ms = prof_now_ms() - t0;
    int pkg = 0;
    if (bliss_net_host(2)) {
        for (int i = 0; i < 3 && pkg <= 0; ++i) { pkg = bliss_net_package_write(1, 0); if (pkg <= 0) bliss_frame(dt); }
        bliss_net_stop();
    }
    if (save <= 0) return fail("the save did not write");
    if (pkg <= 0) return fail("the join package did not write");
    u64 save_fnv = 1469598103934665603ULL;
    for (u8 c : g_ser) save_fnv = (save_fnv ^ c) * 1099511628211ULL;
    std::printf("scale: save %.2f MB (written in %.0f ms, fnv %016llx), join package %.1f MB; tick hash %016llx (built %016llx)\n",
                save / double(MB), save_ms, (unsigned long long)save_fnv, pkg / double(MB), (unsigned long long)hash(),
                (unsigned long long)h_before);
    // ---- 5. the keeper walks every room: what a save of a house that was all visited weighs ----
    // A body that has ticked once (its room awake) differs from the body as built in its runtime
    // fields, so each room visited adds its bodies to the save; packed (a save file is LZ-packed,
    // engine/core/save_file.h) the zeros mostly go.
    {
        i32 keeper = -1;
        for (u32 e = 1; e < g_entities.high_index() && keeper < 0; ++e)
            if (g_entities.is_object(i32(e)) && !std::strcmp(g_table.get_str(g_entities.name_idx(i32(e))), "keeper")) keeper = i32(e);
        if (keeper < 0) return fail("no keeper");
        t0 = prof_now_ms();
        for (int r = 0; r < ROOMS; ++r) {
            g_entities.local(keeper).pos = { fp::from_int(r * 80), fp_one, fp::from_int(2) };
            for (int k = 0; k < 3; ++k) bliss_frame(dt);
        }
        const double walk_ms = prof_now_ms() - t0;
        const int all = serialize_world();
        if (all <= 0) return fail("the save after the walk did not write");
        const usize all_lz = lz_size(g_ser.data(), g_ser.size());
        std::printf("scale: the keeper walked all %d rooms (%.0f ms, 3 frames each): save %.1f MB (%.1f MB LZ-packed, %.0f B a volume)\n",
                    ROOMS, walk_ms, all / double(MB), all_lz / double(MB), double(all) / books);
    }
    // ---- 6. four players in four rooms: the multiplayer case (every room they are in awake) ----
    {
        if (scale_house_players(ROOMS, 4) != 3) return fail("the other three keepers were not made");
        for (int k = 0; k < 6; ++k) bliss_frame(dt);
        t0 = prof_now_ms();
        for (int k = 0; k < 60; ++k) bliss_frame(dt);
        const double f4 = (prof_now_ms() - t0) / 60.0;
        const int snap4 = bliss_snapshot_write();
        std::printf("scale: four keepers in four rooms: a frame %.3f ms (4 rooms awake, 29 dormant); snapshot %.1f MB; sim heap %.1f MB "
                    "used of %d, physics buffers %.1f MB\n",
                    f4, snap4 / double(MB), heap_used(), sim_mb, bliss_physics_heap_bytes() / double(MB));
    }
    std::printf("scale OK: %d objects\n", objects);
    return 0;
}
