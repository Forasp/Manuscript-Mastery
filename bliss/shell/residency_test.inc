// ---- PHYSICS RESIDENCY, PROVED (bliss_smoke --residency; ctest residency; docs/residency.md) -------
// ---------------------------------------------------------------------------------------------
// ROOMS rooms of BOOKS sleeping books on shelves (the house's shape), a drawer on a slider joint with
// books on it in room 1, two players; built once and written as a .bsb, then every run LOADS it (as a
// game does). What it proves:
//   0. BOOT WITHOUT THE WHOLE HOUSE: with residency on, the load puts no room's physics in the pools:
//      every room is stored from the start, and the occupied one loads on the first tick.
//   1. THE RESIDENCY RULE: two players in a room and one leaves — no store; the last one leaves — stored after
//      exactly the grace; someone back inside the grace — no store, no load.
//   2. EXACT: a room stored and loaded 100 times comes back with every byte (state, lifecycle memos,
//      baseline) it left with — each load re-recorded and compared — and its pools hold only the
//      resident rooms' instances while it is stored; the live-room count says so.
//   3. THE SAME ON EVERY PEER: two runs of one script (players walking room to room) give the same
//      tick hash every tick; and a snapshot taken mid-walk (rooms stored) and restored resumes on the
//      same hashes, as a joiner would.
//   4. THE BOOKS ARE WHERE THEY WERE: after the walk every book's world position is bit-equal to a run
//      with residency off (a stored room is out of time, as a dormant one always was).
//   5. OFF IS OFF: with residency off nothing is ever stored.
//  10. A STORED BODY'S PARTS SLEEP WITH IT: the drawer's front and handle, objects of their own under the body that is
//      stored and with no physics, are frozen and not drawn while the room sleeps, and awake when it is.

static std::vector<u8> g_res_test_bsb;
static void residency_build_scene() {
    using namespace game;
    const int REGIONS = 4, BODIES = 120, PER_RACK = 20;
    char nm[64];
    world_residency_set(false, 90);
    scene_new("Residency");
    auto box = [&](i32 parent, int x, int y, int z, int hx, int hy, int hz) {
        const i32 e = g_entities.create(parent);
        g_entities.set_name_idx(e, g_table.add_str(nm));
        g_entities.local(e).pos = { fp::from_ratio(x, 1000), fp::from_ratio(y, 1000), fp::from_ratio(z, 1000) };
        g_comps.attach(u32(T_COLLIDER), e);
        g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
        g_comps.set_field(u32(T_COLLIDER), e, 4, hy);
        g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
        return e;
    };
    auto body = [&](i32 e, int mass_g, bool asleep) {
        g_comps.attach(u32(T_RIGIDBODY), e);
        g_comps.set_field(u32(T_RIGIDBODY), e, 0, mass_g);
        g_comps.set_field(u32(T_RIGIDBODY), e, 9, asleep ? 1000 : 0);
    };
    for (int r = 0; r < REGIONS; ++r) {
        const i32 region = g_entities.create(EntityPool::ROOT);
        std::snprintf(nm, sizeof(nm), "Region %d", r);
        g_entities.set_name_idx(region, g_table.add_str(nm));
        g_entities.local(region).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
        g_comps.attach(u32(T_REGION), region);
        g_comps.set_field(u32(T_REGION), region, 4, 30000);
        g_comps.set_field(u32(T_REGION), region, 6, 30000);
        std::snprintf(nm, sizeof(nm), "Region %d floor", r);
        box(region, 0, -50, 0, 25000, 50, 25000);
        for (int b = 0, s = 0; b < BODIES; ++s) {
            const int sx = (s % 3) * 2200 - 2200, sy = 300 + (s / 3) * 400;
            std::snprintf(nm, sizeof(nm), "Region %d rack %d", r, s);
            box(region, sx, sy, -4000, 900, 10, 120);
            for (int k = 0; k < PER_RACK && b < BODIES; ++k, ++b) {
                std::snprintf(nm, sizeof(nm), "Region %d rack %d body %d", r, s, k);
                const i32 e = box(region, sx - 850 + k * 34 * 2, sy + 10 + 110 + 1, -4000, 15, 110, 80);
                body(e, 450, true);
            }
        }
        if (r != 1) continue;
        std::snprintf(nm, sizeof(nm), "Drawer");
        const i32 drawer = box(region, 6000, 400, 3000, 300, 60, 250);
        body(drawer, 2000, true);
        g_comps.set_field(u32(T_RIGIDBODY), drawer, 6, 0);
        g_comps.attach(u32(T_JOINT), drawer);
        g_comps.set_field(u32(T_JOINT), drawer, 0, 1000);
        g_comps.set_field(u32(T_JOINT), drawer, 3, 1000);
        g_comps.set_field(u32(T_JOINT), drawer, 5, 350);
        i32 part = drawer;                              // its mesh in parts, one under the other: no physics of their own
        for (const char* pn : { "Drawer front", "Drawer handle" }) {
            part = g_entities.create(part);
            g_entities.set_name_idx(part, g_table.add_str(pn));
            g_comps.attach(u32(T_MESH), part);
        }
        for (int k = 0; k < 3; ++k) {
            std::snprintf(nm, sizeof(nm), "Drawer body %d", k);
            const i32 e = box(region, 5800 + k * 120, 400 + 60 + 15 + 1, 3000, 50, 15, 80);
            body(e, 400, true);
        }
    }
    for (int k = 0; k < 2; ++k) {
        const i32 p = g_entities.create(EntityPool::ROOT);
        std::snprintf(nm, sizeof(nm), "Player %d", k);
        g_entities.set_name_idx(p, g_table.add_str(nm));
        g_entities.local(p).pos = { fp_zero, fp_one, fp::from_int(2 + k) };
        world_region_set_occupant(p, true);
    }
    scene_finish();
    const int n = bliss_bsb_write();
    g_res_test_bsb.assign(g_bsb, g_bsb + (n > 0 ? n : 0));
}

static int residency_run(bool on, int grace, std::vector<u64>* hashes, std::vector<Vec3fp>* poses, std::string* why) {
    using namespace game;
    const double dt = 1000.0 / 30.0;
    auto fail = [&](const std::string& w) { if (why) *why = w; return 1; };
    world_residency_set(on, grace);
    bliss_residency_verify(1);
    std::memcpy(g_bsb, g_res_test_bsb.data(), g_res_test_bsb.size());
    if (!bliss_bsb_load(int(g_res_test_bsb.size()))) return fail("the scene's .bsb did not load");
    // the rooms (Regions, attach order), the players and the books (by name, tree order)
    std::vector<i32> regions, bodies;
    i32 players[2] = { -1, -1 }, parts[2] = { -1, -1 };
    for (u32 i = 0, n = g_comps.instance_count(u32(T_REGION)); i < n; ++i) regions.push_back(g_comps.instance_entity(u32(T_REGION), i));
    {
        std::vector<i32> st;
        for (i32 c = g_entities.first_child(EntityPool::ROOT); c != ENTITY_NONE; c = g_entities.next_sibling(c)) st.push_back(c);
        std::reverse(st.begin(), st.end());
        while (!st.empty()) {
            const i32 e = st.back(); st.pop_back();
            const char* nm = g_table.get_str(u32(g_entities.name_idx(e)));
            if (std::strstr(nm, "slab")) bodies.push_back(e);
            if (!std::strcmp(nm, "Player 0")) players[0] = e;
            if (!std::strcmp(nm, "Player 1")) players[1] = e;
            if (!std::strcmp(nm, "Drawer front")) parts[0] = e;
            if (!std::strcmp(nm, "Drawer handle")) parts[1] = e;
            std::vector<i32> kids;
            for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c)) kids.push_back(c);
            for (auto it = kids.rbegin(); it != kids.rend(); ++it) st.push_back(*it);
        }
    }
    if (regions.size() != 4 || players[0] < 0 || players[1] < 0 || bodies.size() != 4 * 120 + 3) return fail("the scene came back wrong from its .bsb");
    const int REGIONS = int(regions.size());
    // 0. BOOT: no room's physics in the pools, every room stored
    if (on) {
        if (g_comps.instance_count(u32(T_COLLIDER)) || g_comps.instance_count(u32(T_RIGIDBODY)) || g_comps.instance_count(u32(T_JOINT)))
            return fail("the load put " + std::to_string(g_comps.instance_count(u32(T_COLLIDER))) + " colliders in the pool");
        if (bliss_physics_stored_regions() != REGIONS) return fail("the load stored " + std::to_string(bliss_physics_stored_regions()) + " regions, wanted every one");
    } else if (!g_comps.instance_count(u32(T_COLLIDER))) return fail("residency off: the load put nothing in the pools");
    g_engine.reset_sim();
    auto tick_once = [&]() { const u64 t0 = g_engine.current_tick(); for (int k = 0; k < 8 && g_engine.current_tick() == t0; ++k) bliss_frame(dt); };
    auto go = [&](int k, int region) { g_entities.local(players[k]).pos = { fp::from_int(region * 80), fp_one, fp::from_int(2 + k) }; };
    auto stored = [&](int r) { return !world_region_resident(regions[usize(r)]); };
    auto run_ticks = [&](int n) { for (int k = 0; k < n; ++k) { tick_once(); if (hashes) hashes->push_back((u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo()); } };
    // both players in room 0: it loads on the first tick, the others stay stored
    run_ticks(grace + 2);
    if (on) {
        for (int r = 1; r < REGIONS; ++r) if (!stored(r)) return fail("region " + std::to_string(r) + " not stored after the grace");
        if (stored(0)) return fail("the occupied region was not loaded");
        if (bliss_physics_live_regions() != 1) return fail("live regions " + std::to_string(bliss_physics_live_regions()) + ", wanted 1");
        u32 out0 = 0;
        for (u32 i = 0, n = g_comps.instance_count(u32(T_COLLIDER)); i < n; ++i)
            if (region_of(g_comps.instance_entity(u32(T_COLLIDER), i)) != regions[0]) ++out0;
        if (out0) return fail(std::to_string(out0) + " colliders of stored regions are in the pool");
    } else if (bliss_physics_stored_regions()) return fail("residency off stored a region");
    // 10. the drawer's parts sleep with room 1, stored or only dormant, and are not drawn
    auto parts_asleep = [&](bool want) {
        region_gate();
        for (i32 p : parts) if (p < 0 || region_frozen(p) != want) return false;
        bliss_render_instances();
        return (bliss_rendered_instances() == 0) == want;       // (they are the house's only meshes)
    };
    if (!parts_asleep(true)) return fail("region 1 sleeps, and the parts of its stored drawer do not");
    // 1. THE RESIDENCY RULE. Both into room 1 (loaded), then player 1 leaves for room 2: room 1 stays
    go(0, 1); go(1, 1);
    run_ticks(2);
    if (!parts_asleep(false)) return fail("region 1 is awake, and its drawer's parts are not");
    if (on && stored(1)) return fail("region 1 not loaded when entered");
    go(1, 2);
    run_ticks(2);
    if (on && (bliss_physics_live_regions() != 3 || bliss_physics_grace_regions() != 1))   // rooms 1 and 2 occupied, room 0 in its grace
        return fail("live " + std::to_string(bliss_physics_live_regions()) + ", in grace " + std::to_string(bliss_physics_grace_regions()) + ": wanted 3 and 1");
    run_ticks(grace + 3);
    if (on && stored(1)) return fail("region 1 stored while a player is still in it");
    if (on && bliss_physics_grace_regions() != 0) return fail("a region still in its grace after it ran out");
    go(0, 2);                                            // the last one leaves: stored after exactly the grace
    run_ticks(grace - 1);
    if (on && stored(1)) return fail("region 1 stored before the grace ran out");
    run_ticks(2);
    if (on && !stored(1)) return fail("region 1 not stored after the grace");
    // back inside the grace: player 1 to room 0, player 0 into room 3 and back to room 2 inside the
    // grace: room 2 is never stored (so never reloaded); room 3, left, is
    go(1, 0);
    run_ticks(2);
    const int s2 = bliss_region_store_count(regions[2]);
    go(0, 3);
    run_ticks(grace / 2);
    go(0, 2);
    run_ticks(grace + 2);
    if (on && (stored(2) || bliss_region_store_count(regions[2]) != s2))
        return fail("a step back inside the grace stored region 2 (" + std::to_string(bliss_region_store_count(regions[2]) - s2) + " times)");
    if (on && !stored(3)) return fail("region 3, left, was not stored after the grace");
    // 2. EXACT: 100 cycles of room 1 (with its drawer and joint)
    for (int c = 0; c < 100; ++c) {
        go(0, 1);
        run_ticks(2);
        go(0, 2);
        run_ticks(grace + 1);
        if (on && !stored(1)) return fail("cycle " + std::to_string(c) + ": region 1 not stored");
    }
    if (on && bliss_residency_stat(4) != 0) return fail(std::to_string(int(bliss_residency_stat(4))) + " loads did not come back byte for byte");
    // 3. A SNAPSHOT mid-walk (rooms stored), the walk after it, then the snapshot restored and the same
    //    walk again: the same hashes (a joiner's view)
    if (on) {
        const int len = bliss_snapshot_write();
        if (len <= 0) return fail("the snapshot did not write");
        std::vector<u8> snap(g_bsav, g_bsav + len);
        const Transform p0 = g_entities.local(players[0]), p1 = g_entities.local(players[1]);
        auto walk = [&](std::vector<u64>& h) {
            for (int r = 0; r < REGIONS; ++r) {
                go(0, r); go(1, (r + 1) % REGIONS);
                for (int k = 0; k < grace / 2 + 9; ++k) { tick_once(); h.push_back((u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo()); }
            }
        };
        std::vector<u64> ha, hb;
        walk(ha);
        std::memcpy(g_bsav, snap.data(), snap.size());
        if (!bliss_snapshot_restore(int(snap.size()))) return fail(std::string("the snapshot did not restore: ") + bliss_snapshot_error());
        if (bliss_physics_stored_regions() != 2) return fail("the restored snapshot holds " + std::to_string(bliss_physics_stored_regions()) + " stored regions, not 2");
        g_entities.local(players[0]) = p0; g_entities.local(players[1]) = p1;
        walk(hb);
        if (ha != hb) {
            for (usize t = 0; t < ha.size() && t < hb.size(); ++t)
                if (ha[t] != hb[t]) return fail("the restored snapshot left the run's hashes at tick " + std::to_string(t) + " after it");
            return fail("the restored run ran a different number of ticks");
        }
    }
    // 9. A BODY STORED MID-FALL (late-join's soak: a book 36 m under the Music Room's floor on re-entry):
    //    a book lifted 2 m and woken in room 1, its room left 3 ticks later, stored while it falls, loaded
    //    again: it must land on what is under it (a shelf, the floor), never fall through. The moves are
    //    made in every run; with residency off it falls in one go.
    {
        go(0, 1); go(1, 1);
        run_ticks(3);
        i32 faller = -1;
        for (i32 b : bodies) if (region_of(b) == regions[1] && g_comps.has(u32(T_RIGIDBODY), b)) { faller = b; break; }
        if (faller < 0) return fail("fall: no body in region 1");
        g_entities.local(faller).pos.y = g_entities.local(faller).pos.y + fp::from_int(2);
        if (auto* rb = static_cast<RigidBodyState*>(g_comps.state(u32(T_RIGIDBODY), faller))) { rb->awake = 1; rb->sleep_ticks = 0; }
        run_ticks(3);                                    // falling now
        const i64 vy_mid = static_cast<const RigidBodyState*>(g_comps.state_c(u32(T_RIGIDBODY), faller))->vy;
        go(0, 2); go(1, 2);
        run_ticks(grace + 2);
        if (on && !stored(1)) return fail("fall: region 1 not stored while the body fell");
        if (on) {
            const u8* rs = residency_stored_state(faller, u32(T_RIGIDBODY));
            if (!rs || reinterpret_cast<const RigidBodyState*>(rs)->vy != vy_mid || vy_mid >= 0)
                return fail("fall: the stored body is not the falling one (vy " + std::to_string(vy_mid) + ")");
        }
        go(0, 1);
        run_ticks(120);                                  // loaded, and four seconds to land
        const fp y = g_entities.world(faller).pos.y;
        if (y < fp::from_ratio(-50, 1000)) return fail("fall: the body fell through to y " + std::to_string(y.raw) + " raw");
        go(0, 0); go(1, 0);
    }
    // 8. PORTAL TRANSFERS: a book carried from room 0 (resident) into room 2 (stored) leaves the pools
    //    with its bytes into room 2's record; a book of room 3 (stored) taken into room 0 comes into the
    //    pools as its record had it; room 2 entered, the carried book is back, every load still exact
    //    (the moves are made in every run, residency on or off; the checks with it on)
    {
        go(0, 0); go(1, 0);
        run_ticks(grace + 3);                            // rooms 1, 2, 3 stored, room 0 resident
        if (on && (!stored(2) || !stored(3) || stored(0))) return fail("transfers: the regions are not as wanted");
        i32 carried = -1, taken = -1;
        for (i32 b : bodies) {
            if (carried < 0 && region_of(b) == regions[0]) carried = b;
            if (taken < 0 && region_of(b) == regions[3]) taken = b;
        }
        if (carried < 0 || taken < 0) return fail("transfers: no bodies to carry");
        if (on && (!g_comps.has(u32(T_COLLIDER), carried) || g_comps.has(u32(T_COLLIDER), taken)))
            return fail("transfers: the bodies are not where the test wants them");
        ColliderState before{};
        std::memcpy(&before, g_comps.state_c(u32(T_COLLIDER), carried), sizeof before);
        g_entities.reparent(carried, regions[2]);          // through a portal: into a stored room
        g_entities.reparent(taken, regions[0]);            // ...and out of one
        run_ticks(1);
        if (on) {
            if (g_comps.has(u32(T_COLLIDER), carried) || !residency_has_stored(carried, u32(T_COLLIDER)))
                return fail("transfers: a body carried into a stored region kept its collider in the pool");
            if (!g_comps.has(u32(T_COLLIDER), taken) || !g_comps.has(u32(T_RIGIDBODY), taken) || residency_has_stored(taken, u32(T_COLLIDER)))
                return fail("transfers: a body taken out of a stored region did not come into the pools");
            if (bliss_entity_parked(taken) || !bliss_entity_parked(carried)) return fail("transfers: the parks are wrong");
        }
        go(0, 2);
        run_ticks(2);
        if (on) {
            if (!g_comps.has(u32(T_COLLIDER), carried)) return fail("transfers: region 2 entered, the carried body's collider is not back");
            if (std::memcmp(&before, g_comps.state_c(u32(T_COLLIDER), carried), sizeof before) != 0)
                return fail("transfers: the carried body's collider came back changed");
            if (bliss_residency_stat(4) != 0) return fail("transfers: a load was not exact");
        }
    }
    // a walk round every room, both players apart, then together in room 3
    for (int r = 0; r < REGIONS; ++r) { go(0, r); go(1, (r + 2) % REGIONS); run_ticks(grace / 3 + 7); }
    go(0, 3); go(1, 3);
    run_ticks(grace + 3);
    for (int r = 0; r < REGIONS; ++r) { go(0, r); run_ticks(2); }     // every room loaded once more, to read the books
    if (poses) for (i32 b : bodies) poses->push_back(g_entities.world(b).pos);
    if (on && bliss_residency_stat(4) != 0) return fail("a load was not exact");
    return 0;
}

// 6. SAVES: a book made kinematic and another book moved while their rooms were resident; the rooms
//    stored; a save written; a FRESH load of the house (every room stored) and the save laid over it:
//    the body's saved field (kinematic) is in the stored room's record, and in the pool when the room loads; the moved book is
//    where it was put; no physics instance was lost (nothing read as detached).
static int residency_save_check(int grace, std::string* why) {
    using namespace game;
    const double dt = 1000.0 / 30.0;
    auto fail = [&](const std::string& w) { if (why) *why = w; return 1; };
    auto load = [&]() { std::memcpy(g_bsb, g_res_test_bsb.data(), g_res_test_bsb.size()); return bliss_bsb_load(int(g_res_test_bsb.size())) != 0; };
    auto find = [&](const char* name) {
        for (i32 e = 1; e < i32(g_entities.high_index()); ++e)
            if (g_entities.is_object(e) && !std::strcmp(g_table.get_str(u32(g_entities.name_idx(e))), name)) return e;
        return i32(-1);
    };
    auto tick_once = [&]() { const u64 t0 = g_engine.current_tick(); for (int k = 0; k < 8 && g_engine.current_tick() == t0; ++k) bliss_frame(dt); };
    world_residency_set(true, grace);
    if (!load()) return fail("the scene did not load");
    g_engine.reset_sim();
    std::vector<i32> regions;
    for (u32 i = 0, n = g_comps.instance_count(u32(T_REGION)); i < n; ++i) regions.push_back(g_comps.instance_entity(u32(T_REGION), i));
    const i32 p0 = find("Player 0"), p1 = find("Player 1");
    const i32 heavy = find("Region 1 rack 2 body 3"), moved = find("Region 2 rack 0 body 5");
    if (p0 < 0 || p1 < 0 || heavy < 0 || moved < 0) return fail("the save check's objects are missing");
    auto go = [&](i32 p, int region) { g_entities.local(p).pos = { fp::from_int(region * 80), fp_one, fp::from_int(2) }; };
    go(p0, 1); go(p1, 2);
    for (int k = 0; k < 3; ++k) tick_once();
    if (!g_comps.has(u32(T_RIGIDBODY), heavy) || !g_comps.has(u32(T_RIGIDBODY), moved)) return fail("regions 1 and 2 did not load for the save check");
    g_comps.set_field(u32(T_RIGIDBODY), heavy, 1, 1000);          // kinematic (a SERIALIZED field)
    const Vec3fp put = { fp::from_int(2 * 80 + 3), fp::from_ratio(150, 1000), fp::from_int(4) };
    g_entities.local(moved).pos = put - g_entities.world(regions[2]).pos;
    go(p0, 0); go(p1, 0);
    for (int k = 0; k < grace + 3; ++k) tick_once();
    if (world_region_resident(regions[1]) || world_region_resident(regions[2])) return fail("regions 1 and 2 were not stored before the save");
    const Vec3fp moved_at = g_entities.world(moved).pos;
    // a save and a snapshot READ the stored records: none taken back into wasm or packed again (2026-12-03:
    // a save did that once per room per component type, 3 s solo, 19.5 s in a 4-peer session)
    const double takes0 = bliss_residency_stat(11);
    const int n = bliss_serialize();
    if (bliss_snapshot_write() <= 0) return fail("the snapshot did not write");
    if (bliss_residency_stat(11) != takes0) return fail("a save or a snapshot took " + std::to_string(int(bliss_residency_stat(11) - takes0)) + " stored records back into wasm");
    if (n <= 0) return fail(std::string("the save did not write: ") + bliss_serial_error());
    std::vector<u8> save(bliss_serialized(), bliss_serialized() + n);
    // a fresh load and the save over it
    if (!load()) return fail("the scene did not load again");
    if (!bliss_deserialize_now(save.data(), int(save.size()))) return fail(std::string("the save did not apply: ") + bliss_serial_error());
    const i32 heavy2 = find("Region 1 rack 2 body 3"), moved2 = find("Region 2 rack 0 body 5"), q0 = find("Player 0");
    if (heavy2 < 0 || moved2 < 0 || q0 < 0) return fail("the loaded save lost its objects");
    const u8* rs = residency_stored_state(heavy2, u32(T_RIGIDBODY));
    if (!rs) return fail("the changed body's body is not in its stored region's record after the load");
    if (reinterpret_cast<const i32*>(rs)[1] != 1000) return fail("the stored region's record has kinematic " + std::to_string(reinterpret_cast<const i32*>(rs)[1]) + ", the save said 1000");
    g_engine.reset_sim();
    go(q0, 1);
    for (int k = 0; k < 3; ++k) tick_once();
    if (!g_comps.has(u32(T_RIGIDBODY), heavy2) || g_comps.get_field(u32(T_RIGIDBODY), heavy2, 1) != 1000) return fail("loaded, the body is not the saved kinematic");
    const Vec3fp at = g_entities.world(moved2).pos;
    if (at.x.raw != moved_at.x.raw || at.y.raw != moved_at.y.raw || at.z.raw != moved_at.z.raw) return fail("the moved body is not where the save put it");
    // every room in once: every collider the house built is back in a pool
    for (int r = 0; r < 4; ++r) { go(q0, r); for (int k = 0; k < 3; ++k) tick_once(); }
    u32 colliders = 0;
    for (int r = 0; r < 4; ++r) {
        std::vector<i32> st{ regions[usize(r)] };
        while (!st.empty()) { const i32 e = st.back(); st.pop_back(); if (g_comps.has(u32(T_COLLIDER), e) || residency_has_stored(e, u32(T_COLLIDER))) ++colliders;
            for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c)) st.push_back(c); }
    }
    const u32 built = 4 * (1 + 120 + 6) + 1 + 3;                  // floor, books, shelves a room; the drawer and its books
    if (colliders != built) return fail("after the save, " + std::to_string(colliders) + " colliders, the scene built " + std::to_string(built));
    return 0;
}

// 10. A QUICK SAVE LOADS AS IF NEVER SAVED (game core's gate, 2026-12-03: a book's RigidBody diverged a tick
//     after a load). Players in two rooms, one room stored, one in its grace, books knocked in the air in an
//     occupied room; a save; 60 ticks of tick hashes; the house loaded afresh with the save laid over it; the
//     same 60 ticks must hash the same. Run with residency off (the control) and on.
static int residency_roundtrip(bool on, int grace, std::string* why) {
    using namespace game;
    const double dt = 1000.0 / 30.0;
    auto fail = [&](const std::string& w) { if (why) *why = w; return 1; };
    auto load = [&]() { std::memcpy(g_bsb, g_res_test_bsb.data(), g_res_test_bsb.size()); return bliss_bsb_load(int(g_res_test_bsb.size())) != 0; };
    auto find = [&](const char* name) {
        for (i32 e = 1; e < i32(g_entities.high_index()); ++e)
            if (g_entities.is_object(e) && !std::strcmp(g_table.get_str(u32(g_entities.name_idx(e))), name)) return e;
        return i32(-1);
    };
    auto tick_once = [&]() { const u64 t0 = g_engine.current_tick(); for (int k = 0; k < 8 && g_engine.current_tick() == t0; ++k) { bliss_frame(dt); bliss_entity_view(); } };   // (the view read each frame, as a page does)
    auto hash = [&]() { return (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo(); };
    world_residency_set(on, grace);
    if (!load()) return fail("the scene did not load");
    g_engine.reset_sim();
    const i32 p0 = find("Player 0"), p1 = find("Player 1");
    auto go = [&](i32 p, int region) { g_entities.local(p).pos = { fp::from_int(region * 80), fp_one, fp::from_int(2) }; };
    // books in a room knocked up and sideways (left mid-air when the room is then left: stored or in grace mid-fall)
    auto knock = [&](int region) {
        const i32 rr = g_comps.instance_entity(u32(T_REGION), u32(region));
        int knocked = 0;
        for (u32 i = 0, n = g_comps.instance_count(u32(T_RIGIDBODY)); i < n && knocked < 10; ++i) {
            const i32 e = g_comps.instance_entity(u32(T_RIGIDBODY), i);
            if (region_of(e) != rr) continue;
            world_rb_add_impulse(e, { fp::from_ratio(300 * (knocked % 3 - 1), 1000), fp::from_ratio(900, 1000), fp::from_ratio(200, 1000) });
            ++knocked;
        }
    };
    go(p0, 0); go(p1, 1);
    for (int k = 0; k < 30; ++k) tick_once();
    // BOOKS MOVED AND SETTLED BEFORE THE SAVE (physics' spec 2026-12-04, (b)): one in room 0 (in its grace
    // at the save: in the pools) and one in room 1 (stored at the save: in its record), pushed along the
    // floor and left to come to rest. The save must write no RigidBody record for either (their last pose
    // is their pose, predicted), and the load must give them back exactly
    std::vector<i32> settled;
    std::vector<Vec3fp> settled_from;
    for (int region = 0; region < 2; ++region) {
        const i32 rr = g_comps.instance_entity(u32(T_REGION), u32(region));
        i32 pick = -1;                                   // the room's LAST body (knock() takes its first ten)
        for (u32 i = 0, n = g_comps.instance_count(u32(T_RIGIDBODY)); i < n; ++i) {
            const i32 e = g_comps.instance_entity(u32(T_RIGIDBODY), i);
            if (region_of(e) == rr && !world_rb_kinematic(e)) pick = e;
        }
        if (pick < 0) return fail("no body to push");
        settled.push_back(pick); settled_from.push_back(g_entities.world(pick).pos);
        world_rb_add_impulse(pick, { fp::from_ratio(600, 1000), fp::from_ratio(300, 1000), fp_zero });
    }
    for (int k = 0; k < 240; ++k) tick_once();
    for (usize k = 0; k < settled.size(); ++k) {
        if (g_entities.world(settled[k]).pos.x == settled_from[k].x) return fail("a pushed body did not move");
        if (!world_rb_asleep(settled[k])) return fail("a pushed body did not come to rest in 240 ticks");
    }
    knock(1); tick_once();
    go(p1, 2);
    for (int k = 0; k < grace + 5; ++k) tick_once();      // room 1 stored (its books left mid-air)
    // GAME VERBS ON A STORED ROOM'S BODIES (late-join's drift: a book shelved into a stored room stayed on
    // the floor): frozen at a shelf pose, made kinematic, set moving; each must do what it does with
    // residency off (into the record), and the save must carry it
    {
        const i32 region1 = g_comps.instance_entity(u32(T_REGION), 1);
        std::vector<i32> b1;
        for (i32 e = 1; e < i32(g_entities.high_index()) && b1.size() < 3; ++e)
            if (g_entities.is_object(e) && region_of(e) == region1 && (g_comps.has(u32(T_RIGIDBODY), e) || residency_has_stored(e, u32(T_RIGIDBODY)))) b1.push_back(e);
        if (b1.size() < 3) return fail("verbs: region 1 has no three bodies");
        if (on && g_comps.has(u32(T_RIGIDBODY), b1[0])) return fail("verbs: region 1 is not stored");
        const Vec3fp rack = g_entities.world(b1[0]).pos + Vec3fp{ fp::from_ratio(700, 1000), fp::from_int(2), fp::from_ratio(-400, 1000) };
        world_rb_freeze(b1[0], rack, Quatfp{ fp_zero, fp_zero, fp_zero, fp_one });
        if (g_entities.world(b1[0]).pos.y != rack.y || g_entities.world(b1[0]).pos.x != rack.x) return fail("verbs: a body frozen at a rack pose in a stored region did not move there");
        if (!world_rb_frozen(b1[0])) return fail("verbs: a body frozen in a stored region does not read frozen");
        world_rb_set_velocity(b1[1], { fp_zero, fp::from_int(1), fp_zero });
        if (world_rb_velocity(b1[1]).y != fp::from_int(1)) return fail("verbs: a velocity set on a stored body does not read back");
        world_rb_set_kinematic(b1[2], true);
        if (!world_rb_kinematic(b1[2])) return fail("verbs: a stored body made kinematic does not read so");
        if (on && g_comps.has(u32(T_RIGIDBODY), b1[0])) return fail("verbs: a verb took the body back into the pools");
    }
    tick_once();
    knock(0); tick_once();
    go(p0, 3);
    for (int k = 0; k < 5; ++k) tick_once();              // room 0 in its grace (mid-air too), rooms 2 and 3 occupied
    knock(3);
    tick_once(); tick_once();
    // every body's place, in every room (late-join's soak: books in rooms nobody stood in moved at a load)
    std::vector<i32> bodies;
    for (i32 e = 1; e < i32(g_entities.high_index()); ++e)
        if (g_entities.is_object(e) && (g_comps.has(u32(T_RIGIDBODY), e) || residency_has_stored(e, u32(T_RIGIDBODY)))) bodies.push_back(e);
    auto places = [&]() { std::vector<Vec3fp> v; for (i32 e : bodies) v.push_back(g_entities.world(e).pos); return v; };
    auto differ = [&](const std::vector<Vec3fp>& a, const std::vector<Vec3fp>& b, const char* when) -> std::string {
        int bad = 0; std::string first;
        for (usize i = 0; i < a.size(); ++i)
            if (a[i].x.raw != b[i].x.raw || a[i].y.raw != b[i].y.raw || a[i].z.raw != b[i].z.raw) {
                if (!bad++) { char buf[256]; std::snprintf(buf, sizeof buf, " (first: entity %d in region %d, (%.3f %.3f %.3f) vs (%.3f %.3f %.3f))", bodies[i], region_of(bodies[i]),
                    a[i].x.to_float_presentation_only(), a[i].y.to_float_presentation_only(), a[i].z.to_float_presentation_only(), b[i].x.to_float_presentation_only(), b[i].y.to_float_presentation_only(), b[i].z.to_float_presentation_only()); first = buf; }
            }
        return bad ? std::to_string(bad) + " of " + std::to_string(a.size()) + " bodies " + when + first : std::string();
    };
    const int n = bliss_serialize();
    if (n <= 0) return fail(std::string("the save did not write: ") + bliss_serial_error());
    std::vector<u8> save(bliss_serialized(), bliss_serialized() + n);
    const auto at_save = places();
    // (whether they wrote a RigidBody record: a body the solver brought to rest keeps sleep_ticks and its floor
    // contact, which the build has not, so it does; only one whose other fields are the build's writes none.
    // Either way the load must give them back exactly: the checks below)
    // the live world is the full compose's, and the entity view (what a page reads) is the world
    if (!g_entities.worlds_match_full()) return fail("at the save a world transform was behind its local one (a skipped compose)");
    {
        const float* v = bliss_entity_view();
        for (usize i = 0; i < bodies.size(); ++i) {
            const float* o = v + usize(bodies[i]) * 10;
            const Vec3fp& w = at_save[i];
            if (o[0] != w.x.to_float_presentation_only() || o[1] != w.y.to_float_presentation_only() || o[2] != w.z.to_float_presentation_only()) {
                char buf[200]; std::snprintf(buf, sizeof buf, "at the save the entity view of %d (region %d) is (%.3f %.3f %.3f), its world (%.3f %.3f %.3f)", bodies[i], region_of(bodies[i]),
                    o[0], o[1], o[2], w.x.to_float_presentation_only(), w.y.to_float_presentation_only(), w.z.to_float_presentation_only());
                return fail(buf);
            }
        }
    }
    std::vector<u64> kept;
    for (int k = 0; k < 60; ++k) { tick_once(); kept.push_back(hash()); }
    const auto at_60 = places();
    // then everyone walks through every room (each woken: what was frozen in it moves again)
    auto tour = [&](std::vector<u64>& hs) {
        const u32 nr = g_comps.instance_count(u32(T_REGION));
        for (u32 r = 0; r < nr; ++r) { go(p0, int(r)); go(p1, int((r + 1) % nr)); for (int k = 0; k < 20; ++k) { tick_once(); hs.push_back(hash()); } }
    };
    std::vector<u64> tour_a; tour(tour_a);
    // late-join's soak A (a7f65dea): books DROPPED AFTER THE SAVE in a room stored at the save, the room
    // stored again before the load, came back where they were dropped. Room 1 entered, its books knocked
    // about, left and stored again (its record now the post-save state) before the load
    go(p0, 1); go(p1, 1);
    for (int k = 0; k < 10; ++k) tick_once();
    knock(1);
    for (int k = 0; k < 20; ++k) { tick_once(); tour_a.push_back(hash()); }
    go(p0, 2); go(p1, 3);
    for (int k = 0; k < grace + 5; ++k) { tick_once(); tour_a.push_back(hash()); }
    const auto after_tour = places();
    if (differ(at_save, after_tour, "x").empty()) return fail("the moves after the save moved nothing (the check would prove nothing)");
    if (!load()) return fail("the scene did not load again");
    if (!bliss_deserialize_now(save.data(), int(save.size()))) return fail(std::string("the save did not apply: ") + bliss_serial_error());
    { const std::string d = differ(at_save, places(), "are not where the save had them right after the load"); if (!d.empty()) return fail(d); }
    for (int k = 0; k < 60; ++k) {
        tick_once();
        if (hash() != kept[usize(k)]) return fail(std::to_string(k + 1) + " ticks after the load the world is not the one that never saved");
    }
    { const std::string d = differ(at_60, places(), "differ from the never-saved run 60 ticks after the load"); if (!d.empty()) return fail(d); }
    std::vector<u64> tour_b; tour(tour_b);
    // late-join's soak A (a7f65dea): books DROPPED AFTER THE SAVE in a room stored at the save, the room
    // stored again before the load, came back where they were dropped. Room 1 entered, its books knocked
    // about, left and stored again (its record now the post-save state) before the load
    go(p0, 1); go(p1, 1);
    for (int k = 0; k < 10; ++k) tick_once();
    knock(1);
    for (int k = 0; k < 20; ++k) { tick_once(); tour_b.push_back(hash()); }
    go(p0, 2); go(p1, 3);
    for (int k = 0; k < grace + 5; ++k) { tick_once(); tour_b.push_back(hash()); }
    for (usize k = 0; k < tour_a.size(); ++k)
        if (tour_a[k] != tour_b[k]) return fail("touring every region after the load: tick " + std::to_string(k + 1) + " is not the never-saved run's");
    { const std::string d = differ(after_tour, places(), "differ from the never-saved run after touring every region"); if (!d.empty()) return fail(d); }
    // A SAVE WRITTEN BEFORE THE PACKING (no 'BSVZ': its bytes as they are) still loads, the same
    {
        u32 magic = 0, raw = 0;
        if (save.size() >= 8) { std::memcpy(&magic, save.data(), 4); std::memcpy(&raw, save.data() + 4, 4); }
        if (magic != SER_PACKED_MAGIC) return fail("the save is not packed");
        std::vector<u8> old;
        if (!res_unpack(save.data() + 8, save.size() - 8, old, raw)) return fail("the packed save did not unpack");
        if (!load()) return fail("the scene did not load again");
        if (!bliss_deserialize_now(old.data(), int(old.size()))) return fail(std::string("an unpacked (older) save did not apply: ") + bliss_serial_error());
        const std::string d = differ(at_save, places(), "are not where an unpacked (older) save had them");
        if (!d.empty()) return fail(d);
    }
    return 0;
}

static int residency_test() {
    if (!bliss_init()) { std::fprintf(stderr, "residency: init failed\n"); return 1; }
    bliss_set_physics_model(1);
    bliss_set_sim_hz(30);
    residency_build_scene();
    if (g_res_test_bsb.empty()) { std::fprintf(stderr, "residency: FAILED: the scene did not write\n"); return 1; }
    const int GRACE = 20;
    std::vector<u64> h1, h2, h0;
    std::vector<Vec3fp> p1, p2, p0;
    std::string why;
    if (residency_run(true, GRACE, &h1, &p1, &why)) { std::fprintf(stderr, "residency: FAILED: %s\n", why.c_str()); return 1; }
    const double stores = bliss_residency_stat(0), loads = bliss_residency_stat(1), bytes = bliss_residency_stat(2);
    const double load_ms = bliss_residency_stat(6);
    if (residency_run(true, GRACE, &h2, &p2, &why)) { std::fprintf(stderr, "residency: FAILED (second run): %s\n", why.c_str()); return 1; }
    {   // PHYSICS-AB (physics, 2026-12-02): the kept query world against a full rebuild every gather, across every store and load
        std::vector<u64> hf; std::vector<Vec3fp> pf;
        bliss_set_full_walks(1); bliss_set_physics_full_gather(1);
        const int rc = residency_run(true, GRACE, &hf, &pf, &why);
        bliss_set_full_walks(0); bliss_set_physics_full_gather(0);
        if (rc) { std::fprintf(stderr, "residency: FAILED (full walks): %s\n", why.c_str()); return 1; }
        for (usize t = 0; t < h1.size() && t < hf.size(); ++t)
            if (h1[t] != hf[t]) { std::fprintf(stderr, "PHYSICS-AB: kept world and full rebuild differ at tick %zu of %zu\n", t, h1.size()); return 1; }
        if (hf.size() != h1.size()) { std::fprintf(stderr, "PHYSICS-AB: the full-rebuild run ran %zu ticks, not %zu\n", hf.size(), h1.size()); return 1; }
        std::fprintf(stderr, "PHYSICS-AB: kept world == full rebuild over %zu ticks (%zu vs %zu)\n", h1.size(), h1.size(), hf.size());
    }
    if (h1 != h2) {
        for (usize t = 0; t < h1.size() && t < h2.size(); ++t)
            if (h1[t] != h2[t]) { std::fprintf(stderr, "residency: FAILED: two runs of one script differ at tick %zu\n", t); return 1; }
        std::fprintf(stderr, "residency: FAILED: two runs ran %zu and %zu ticks\n", h1.size(), h2.size());
        return 1;
    }
    if (residency_run(false, GRACE, &h0, &p0, &why)) { std::fprintf(stderr, "residency: FAILED (off): %s\n", why.c_str()); return 1; }
    if (p0.size() != p1.size()) { std::fprintf(stderr, "residency: FAILED: body counts differ\n"); return 1; }
    for (usize i = 0; i < p0.size(); ++i)
        if (p0[i].x.raw != p1[i].x.raw || p0[i].y.raw != p1[i].y.raw || p0[i].z.raw != p1[i].z.raw) {
            std::fprintf(stderr, "residency: FAILED: body %zu is not where a run without residency has it\n", i);
            return 1;
        }
    if (bliss_physics_stored_regions()) { std::fprintf(stderr, "residency: FAILED: residency off left a region stored\n"); return 1; }
    if (residency_save_check(GRACE, &why)) { std::fprintf(stderr, "residency: FAILED (saves): %s\n", why.c_str()); return 1; }
    if (residency_roundtrip(false, GRACE, &why)) { std::fprintf(stderr, "residency: FAILED (a save round trip, residency OFF: the control): %s\n", why.c_str()); return 1; }
    if (residency_roundtrip(true, GRACE, &why)) { std::fprintf(stderr, "residency: FAILED (a save round trip): %s\n", why.c_str()); return 1; }
    bliss_residency_offload_test(1);                       // ...and with the records out of the heap, as on the web
    if (residency_roundtrip(true, GRACE, &why)) { bliss_residency_offload_test(0); std::fprintf(stderr, "residency: FAILED (a save round trip, offloaded): %s\n", why.c_str()); return 1; }
    bliss_residency_offload_test(0);
    // 7. OUT OF THE WASM HEAP (the web's store, simulated here): the same run, every stored record
    //    packed and held outside, brought back only while needed: the same hashes, every check again
    bliss_residency_offload_test(1);
    std::vector<u64> h3;
    std::vector<Vec3fp> p3;
    if (residency_run(true, GRACE, &h3, &p3, &why)) { bliss_residency_offload_test(0); std::fprintf(stderr, "residency: FAILED (offloaded): %s\n", why.c_str()); return 1; }
    // a fresh boot, offloaded: every room stored, its bytes out of the heap
    game::world_residency_set(true, GRACE);
    std::memcpy(g_bsb, g_res_test_bsb.data(), g_res_test_bsb.size());
    bliss_bsb_load(int(g_res_test_bsb.size()));
    const double off_packed = bliss_residency_stat(8), off_raw = bliss_residency_stat(9), held = bliss_residency_stat(3);
    if (h3 != h1) { bliss_residency_offload_test(0); std::fprintf(stderr, "residency: FAILED: offloaded records changed the hashes\n"); return 1; }
    if (residency_save_check(GRACE, &why)) { bliss_residency_offload_test(0); std::fprintf(stderr, "residency: FAILED (saves, offloaded): %s\n", why.c_str()); return 1; }
    bliss_residency_offload_test(0);
    if (off_packed <= 0 || held > 0) { std::fprintf(stderr, "residency: FAILED: offloaded, %.0f bytes out and %.0f still held in wasm\n", off_packed, held); return 1; }
    game::world_residency_set(false, 90);
    std::printf("residency OK: a .bsb booted with no region's physics in the pools, the design rule (two in, one out: kept; the last "
                "out: stored after the grace; back inside it: no reload), %d stores and %d loads byte-exact (%.1f KB "
                "stored, the last load %.3f ms), the pools only the resident region's, a snapshot with stored regions restored "
                "on the same hashes, a save across stored regions loaded back (a stored body's saved field, a moved body, no instance "
                "lost), two runs hash-identical over %zu ticks, every body where a run without residency has it; the records out "
                "of the heap (packed %.0f KB for %.0f KB) on the same hashes\n",
                int(stores), int(loads), bytes / 1024.0, load_ms, h1.size(), off_packed / 1024.0, off_raw / 1024.0);
    return 0;
}

// bliss_smoke --save-size <scene.bsb> [ticks per room]: WHAT FILLS A SAVE OF A REAL HOUSE (the lead, 2026-12-04:
// the re-cut house's quick saves are 11.8-13.7 MB). The house booted with residency on and the project's caps;
// a save as built, then every room woken in turn (as if visited) for the ticks given and left to be stored; a
// save again. Each save's breakdown (bliss_serial_breakdown). Game components the smoke does not know are not
// in it: the engine's share.
static int save_size_tool(const char* path, int per_region) {
    FILE* f = std::fopen(path, "rb");
    if (!f) { std::fprintf(stderr, "save-size: cannot open %s\n", path); return 1; }
    std::vector<u8> bsb; { u8 buf[65536]; usize n; while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) bsb.insert(bsb.end(), buf, buf + n); }
    std::fclose(f);
    const struct { const char* n; int v; } caps[] = { { "entities", 262144 }, { "strings", 65536 }, { "strings_kb", 4096 }, { "scene_kb", 49152 },
        { "save_kb", 98304 }, { "colliders", 16384 }, { "collider_pairs", 32768 }, { "scene_roots", 4096 }, { "renders", 196608 },
        { "physics_bodies", 2048 }, { "physics_colliders", 16384 }, { "physics_pairs", 16384 }, { "component:RigidBody", 12288 },
        { "component:ConvexHull", 2048 } };
    for (const auto& c : caps) bliss_set_cap(c.n, c.v);
    bliss_init_config(64, 256, 512, 16, 8);              // (the project's sim heap: 256 MB)
    if (!bliss_init()) { std::fprintf(stderr, "save-size: init failed\n"); return 1; }
    bliss_set_physics_model(1);
    bliss_set_sim_hz(30);
    game::world_residency_set(true, 90);
    if (bsb.size() > usize(bliss_bsb_capacity())) { std::fprintf(stderr, "save-size: the scene is %zu B, the buffer %d\n", bsb.size(), bliss_bsb_capacity()); return 1; }
    std::memcpy(g_bsb, bsb.data(), bsb.size());
    if (!bliss_bsb_load(int(bsb.size()))) { std::fprintf(stderr, "save-size: the scene did not load\n"); return 1; }
    g_engine.reset_sim();
    const double dt = 1000.0 / 30.0;
    auto tick_once = [&]() { const u64 t0 = g_engine.current_tick(); for (int k = 0; k < 8 && g_engine.current_tick() == t0; ++k) bliss_frame(dt); };
    for (int k = 0; k < 5; ++k) tick_once();
    std::printf("save-size: %u objects; a save as built:\n", g_entities.object_count());
    bliss_serial_breakdown(bliss_serialized(), bliss_serialize());
    const u32 nr = T_REGION >= 0 ? g_comps.instance_count(u32(T_REGION)) : 0;
    for (u32 r = 0; r < nr; ++r) {
        const i32 re = g_comps.instance_entity(u32(T_REGION), r);
        game::world_region_set_control(re, REGION_AWAKE);
        for (int k = 0; k < per_region; ++k) tick_once();
        game::world_region_set_control(re, REGION_AUTO);
    }
    for (int k = 0; k < 100; ++k) tick_once();
    std::printf("save-size: every region (%u) woken %d ticks in turn, then stored:\n", nr, per_region);
    bliss_serial_breakdown(bliss_serialized(), bliss_serialize());
    return 0;
}
