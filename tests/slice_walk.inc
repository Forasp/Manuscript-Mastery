// THE HOUSE ON FOOT (a table stood across the foot of the Reading Room's only stair, and a railing ran unbroken along every landing of the
// Long Stair: the reach test walked in by every door, locked or not, so it was upstairs already, and it asked for items, never for shelves).
// Here a keeper starts where a new game starts and goes on only through doors they have walked to: in each room, from the door they first
// come in by, with the furniture in place, every other door, every shelf place and every thing to use must come within reach. What a puzzle
// opens is open. MM_SLICE_WALK_ONLY=1; included by test_slice.cpp
// walk_from, finer where it climbs: on a stair a place is kept every 0.15 m and 0.2 m of height, and half steps are taken, or the tight turns of an
// iron spiral are skipped over
static std::vector<Vec3fp> walk_stairs_too(const Vec3fp& start, size_t cap = 120000) {
    const auto fine = [](const Vec3fp& p) {
        const auto q = [](fp v, i64 c) { const i64 m = i64(fp_milli(v)); return m >= 0 ? m / c : -((-m + c - 1) / c); };
        return ((q(p.x, 150) + 1000000) * 1000000007LL + (q(p.z, 150) + 1000000)) * 4096 + (i64(fp_milli(p.y)) + 20000) / 200 + (1LL << 62);
    };
    std::vector<Vec3fp> at{ start };
    std::unordered_map<i64, int> cell;
    cell[walked_key(start)] = 0;
    for (size_t k = 0; k < at.size() && at.size() < cap; ++k)
        for (int d = 0; d < 16; ++d) {
            const float a = float(d) * 0.3926991f;
            const Vec3fp step{ milli_fp(i32(std::sin(a) * 80.f)), fp::from_int(0), milli_fp(i32(std::cos(a) * 80.f)) };
            Vec3fp p = at[k];
            i32 vy = 0;
            for (int t = 1; t <= 4; ++t) {
                p = physics().move_character_vy(p, step, milli_fp(P(g_pl)->radius), &vy);
                if (vy) break;                                // (a fall: not a walk)
                const i32 rise = fp_milli(p.y - at[k].y);
                const bool climbs = rise > 15 || rise < -15;
                if (t < 4 && !climbs) continue;
                if (d & 1 && !climbs) continue;               // (on the flat eight ways do)
                if (cell.emplace(climbs ? fine(p) : walked_key(p), 1).second) at.push_back(p);
            }
        }
    return at;
}
static void house_walk() {
    // (what is known and not yet mended: room, how many things at most, why. Only ever shorter)
    static const struct { const char* room; int most; const char* why; } KNOWN[] = {
        { "Room: Reading Room", 140, "the gallery's east end: the second stair fills the walkway" },
        { "Room: Still Room", 1, "the Seed Press: a bookcase before its doorway" },
        { "Room: Memory Theatre", 210, "the stage has no steps" },
        { "Room: Keepers' Study", 180, "the upper floor's ladder cannot be climbed" },
        { "Room: Catalogue Hall", 450, "the galleries are broken off over the doors" },
        { "Room: Little Theatre", 1, "the stage's dresser" },
    };
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    for (const char* nm : { "Undercroft Trapdoor", "Press Door (locked)", "Chest 117" }) if (const int e = find_object(nm); e >= 0) object_shown_set(e, false);
    ticks(2);
    const float reach = float(P(g_pl)->reach) / 1000.f, eye_h = float(P(g_pl)->eye_height) / 1000.f;
    const i32 radius = P(g_pl)->radius;
    const auto arrival = [&](int de) {
        const auto* d = state_of<DoorState>(T.door, de);
        const bliss::Transform& w = ents.world(de);
        Vec3fp at = w.pos + bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) }) * milli_fp(d->spawn);
        at.y = w.pos.y;
        return at;
    };
    const auto partner = [&](int de) {
        const auto* d = state_of<DoorState>(T.door, de);
        for (u32 i = 0, n = comps.instance_count(u32(T.door)); i < n; ++i) {
            const int oe = comps.instance_entity(u32(T.door), i);
            const auto* o = static_cast<const DoorState*>(comps.instance_state(u32(T.door), i));
            if (oe != de && o->def == d->def && d->def >= 0 && (o->end > 500) != (d->end > 500)) return oe;
        }
        return -1;
    };
    struct Visit { int room; Vec3fp in; std::string by; };
    std::vector<Visit> todo{ { room_at(world_pos(g_pl)), world_pos(g_pl), "the start" } };
    std::set<int> met{ todo[0].room };
    int faults = 0, n_doors = 0, n_slots = 0;
    for (size_t v = 0; v < todo.size(); ++v) {
        const Visit visit = todo[v];
        const char* room = object_name(visit.room);
        put_player3(stuck_f(visit.in.x), stuck_f(visit.in.y), stuck_f(visit.in.z));
        ticks(6);
        std::vector<int> doors;
        for (u32 i = 0, n = comps.instance_count(u32(T.door)); i < n; ++i) {
            const int de = comps.instance_entity(u32(T.door), i);
            if (state_of<DoorState>(T.door, de)->def >= 0 && room_at(arrival(de)) == visit.room) doors.push_back(de);
        }
        // every place walked to from there; the room's own ladders and flights, once walked to, are taken
        std::set<int> taken, far_doors(doors.begin(), doors.end());
        const auto walk_all = [&](std::vector<Vec3fp>& places, std::set<int>& left) {
            std::unordered_map<i64, int> have;
            std::vector<Vec3fp> starts{ visit.in };
            taken.clear();
            for (size_t s = 0; s < starts.size(); ++s) {
                if (!have.count(walked_key(starts[s]))) for (const Vec3fp& p : walk_stairs_too(starts[s])) if (have.emplace(walked_key(p), 1).second) places.push_back(p);
                for (auto it = left.begin(); it != left.end();) {
                    const int de = *it;
                    const float dx = X(de, 0), dy = X(de, 1), dz = X(de, 2);
                    bool near_ = false;
                    for (const Vec3fp& p : places) {
                        const float a = stuck_f(p.x) - dx, b = stuck_f(p.y) - dy, c = stuck_f(p.z) - dz;
                        if (a * a + c * c < reach * reach && std::fabs(b) < 0.9f) { near_ = true; break; }
                    }
                    if (!near_) { ++it; continue; }
                    it = left.erase(it);
                    if (const int o = partner(de); o >= 0 && room_at(arrival(o)) == visit.room && taken.insert(o).second) starts.push_back(arrival(o));
                }
            }
        };
        std::vector<Vec3fp> places;
        walk_all(places, far_doors);
        // ---- on through the doors reached ----
        for (int de : doors) {
            if (far_doors.count(de)) continue;
            ++n_doors;
            const int o = partner(de);
            if (o < 0) continue;
            const Vec3fp at = arrival(o);
            if (const int r = room_at(at); r >= 0 && met.insert(r).second) todo.push_back({ r, at, object_name(o) });
        }
        // ---- every shelf place and thing to use, within reach of a place walked, nothing solid between ----
        std::unordered_map<i64, std::vector<int>> grid;
        const auto cell = [](float x, float z) { return i64(std::floor(x / 3.f)) * 100003 + i64(std::floor(z / 3.f)); };
        for (int k = 0; k < int(places.size()); ++k) grid[cell(stuck_f(places[k].x), stuck_f(places[k].z))].push_back(k);
        const auto got_at = [&](float x, float y, float z, int self, bool ray) {      // (blocked as the hands' pick is: by what stands 0.45 m or more before it)
            for (int a = -1; a <= 1; ++a) for (int b = -1; b <= 1; ++b) {
                const auto g = grid.find(cell(x + 3.f * float(a), z + 3.f * float(b)));
                if (g == grid.end()) continue;
                for (int k : g->second) {
                    const float eye[3] = { stuck_f(places[k].x), stuck_f(places[k].y) + eye_h, stuck_f(places[k].z) };
                    float d[3] = { x - eye[0], y - eye[1], z - eye[2] };
                    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    if (l > reach || l < 0.01f) continue;
                    if (!ray) return true;
                    for (float& c : d) c /= l;
                    RayHit hit;
                    if (!physics().raycast(eye, d, l, Q_STATIC, -1, &hit) || hit.dist > l - 0.45f || ents.parent(hit.entity) == self) return true;
                }
            }
            return false;
        };
        int cut = 0, shown = 0;
        const auto fault = [&](const char* what, int e) {
            ++cut;
            if (++shown <= 5) std::printf("  CUT OFF: %s | %s %s at %.2f %.2f %.2f\n", room, what, object_name(e), X(e, 0), X(e, 1), X(e, 2));
        };
        bool door_cut = false;
        for (int de : far_doors) {
            // (the hatch's spiral ends short of the floor: a keeper drops in, and it is gone on from there; known until it has a step)
            if (!std::strcmp(object_name(de), "Undercroft Stair")) {
                std::printf("  KNOWN: %s | %s only by a drop: the spiral ends short of the floor\n", room, object_name(de));
                if (const int o = partner(de); o >= 0) if (const Vec3fp at = arrival(o); met.insert(room_at(at)).second) todo.push_back({ room_at(at), at, object_name(o) });
                continue;
            }
            fault("the door", de);
            door_cut = true;
        }
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const int e = comps.instance_entity(u32(T.slot), i);
            if (!in_world(e) || room_at(world_pos(e)) != visit.room) continue;
            ++n_slots;
            const bliss::Transform& w = ents.world(e);
            const Vec3fp q = w.pos + bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), milli_fp(mu(0.12f)), milli_fp(mu(-0.25f)) });   // (before its spine)
            if (!got_at(stuck_f(q.x), stuck_f(q.y), stuck_f(q.z), e, true) && !got_at(X(e, 0), X(e, 1) + 0.12f, X(e, 2), e, true)) fault("the place", e);
        }
        for (u32 i = 0, n = comps.instance_count(u32(T.use)); i < n; ++i) {
            const int e = comps.instance_entity(u32(T.use), i);
            if (!in_world(e) || room_at(world_pos(e)) != visit.room) continue;
            const float r = float(state_of<UseState>(T.use, e)->radius) / 1000.f;
            bool ok = got_at(X(e, 0), X(e, 1), X(e, 2), e, false);
            for (int k = 0; k < 24 && !ok; ++k) {              // (its pick is a ball: round it, and round its lower half)
                const float down = float(k / 8) * 0.785f, a = float(k) * 0.785f;
                ok = got_at(X(e, 0) + r * std::cos(down) * std::sin(a), X(e, 1) - r * std::sin(down), X(e, 2) + r * std::cos(down) * std::cos(a), e, false);
            }
            if (!ok) fault("the thing to use,", e);
        }
        // ---- and at 0.8 m: what a narrow gap alone lets through (said, not failed) ----
        std::vector<Vec3fp> wide;
        std::set<int> wide_left(doors.begin(), doors.end());
        P(g_pl)->radius = 400;
        walk_all(wide, wide_left);
        P(g_pl)->radius = radius;
        for (int de : wide_left) if (!far_doors.count(de)) std::printf("  TIGHT: %s | %s only by a gap under 0.8 m\n", room, object_name(de));
        if (float(wide.size()) < 0.8f * float(places.size())) std::printf("  TIGHT: %s | %d places at 0.6 m, %d at 0.8 m\n", room, int(places.size()), int(wide.size()));
        int most = 0;
        const char* why = "";
        for (const auto& k : KNOWN) if (!std::strcmp(k.room, room)) { most = k.most; why = k.why; }
        std::printf("walk: %s, in by %s: %d places, %d doors, %d things cut off%s%s\n", room, visit.by.c_str(), int(places.size()), int(doors.size()), cut, cut && most ? " -- known: " : "", cut && most ? why : "");
        std::fflush(stdout);
        CHECK(!door_cut);
        CHECK(cut <= most);
        faults += cut;
    }
    std::printf("walk: %d rooms of %d come to on foot, %d doors, %d shelf places; %d things cut off\n", int(todo.size()), int(comps.instance_count(u32(T.room))), n_doors, n_slots, faults);
    CHECK_EQ(int(todo.size()), int(comps.instance_count(u32(T.room))));
}
// THE TABLE MOVED (save_compat's follow_moved_furniture): what a keeper had laid on it goes with it; a keeper standing where it is now steps clear
static void moved_table_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    put_player3(242.f, 0.f, -5.f);
    ticks(10);
    const int book = item_named("the-ropewalk-4.v2");
    CHECK(book >= 0 && in_world(book));
    // (at rest where the table was, as a save has it: nothing is there now, so it is held still until the load's step has run)
    game::world_rb_freeze(book, Vec3fp{ milli_fp(mu(236.4f)), milli_fp(mu(0.78f)), milli_fp(mu(-0.3f)) }, game::W_entities().world(book).rot);
    I(book)->flags |= IF_PINNED;
    ticks(2);
    I(book)->mode = IM_LOOSE;
    put_player3(237.f, 0.f, -2.8f);                            // (in the table as it stands now)
    CHECK(follow_moved_furniture() >= 2);
    I(book)->flags &= ~IF_PINNED;
    game::world_rb_unfreeze(book);
    ticks(1);
    CHECK(std::fabs(X(book, 2) + 2.7f) < 0.05f && std::fabs(X(book, 0) - 236.4f) < 0.05f);
    CHECK(physics().body_fits(world_pos(g_pl), milli_fp(P(g_pl)->radius)));
    ticks(60);
    CHECK(X(book, 1) > 0.7f);                                  // (it lies on the table)
    CHECK_EQ(follow_moved_furniture(), 0);
    // ---- and up the stair to the gallery, by the walking rule ----
    bool up = false;
    for (const Vec3fp& p : walk_from(Vec3fp{ milli_fp(mu(248.f)), fp::from_int(0), milli_fp(mu(-5.f)) }).at) up |= stuck_f(p.y) > 2.9f;
    CHECK(up);
}
