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
        { "Room: Reading Room", 314, "the gallery's east end: the second stair fills the walkway" },
        { "Room: Still Room", 1, "the Seed Press: a bookcase before its doorway" },
        { "Room: Memory Theatre", 210, "the stage has no steps" },
        { "Room: Keepers' Study", 354, "the upper floor's ladder cannot be climbed" },
        { "Room: Catalogue Hall", 778, "the galleries are broken off over the doors" },
        { "Room: Little Theatre", 2, "the stage's clock and dresser" },
        { "Room: Counting House", 0, "the west wing: under 0.8 m by the strongroom grille" },
        { "Room: Cellar Archive", 0, "a nook 0.9 m up, on a piece of furniture" },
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
        const auto walk_all = [&](std::vector<Vec3fp>& places, std::set<int>& left, const Vec3fp& from) {
            std::unordered_map<i64, int> have;
            std::vector<Vec3fp> starts{ from };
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
        walk_all(places, far_doors, visit.in);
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
        std::map<std::string, int> cut_by;                    // (every cut-off thing, counted by what holds it: a case, a table)
        const auto fault = [&](const char* what, int e) {
            ++cut;
            {
                const int up = ents.parent(e);
                char k[160];
                std::snprintf(k, sizeof(k), "%s (%.1f %.1f %.1f)", up > 0 ? object_name(up) : "-", up > 0 ? X(up, 0) : 0.f, up > 0 ? X(up, 1) : 0.f,
                              up > 0 ? X(up, 2) : 0.f);
                ++cut_by[k];
            }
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
        // ---- HOW WIDE THE WAYS ARE: what lies behind a gap under 0.8 m fails; under 1.2 m it is named with its width (MM_SLICE_WALK_WIDTHS=1 measures it
        //      by 0.1 m; without, at 0.8 m alone). The wider a body walks, the more it is kept out of; what it loses lies behind the gap ----
        bool narrow = false;
        {
            std::vector<char> lost(places.size(), 0);
            static const bool widths = std::getenv("MM_SLICE_WALK_WIDTHS") != nullptr;
            for (const i32 wide : { 800, 900, 1000, 1100, 1200 }) {
                if (wide > 800 && !widths) break;
                P(g_pl)->radius = wide / 2;
                // (from where that body fits nearest the way in: the arrival itself may be close to its door)
                Vec3fp from = visit.in;
                float nearest = 1e9f;
                for (const Vec3fp& q : places) {
                    const float d = std::hypot(stuck_f(q.x - visit.in.x), stuck_f(q.z - visit.in.z)) + std::fabs(stuck_f(q.y - visit.in.y)) * 4.f;
                    if (d < nearest && d < 3.f && physics().body_fits(q, milli_fp(wide / 2))) { nearest = d; from = q; }
                }
                std::vector<Vec3fp> reached;
                std::set<int> left(doors.begin(), doors.end());
                walk_all(reached, left, from);
                P(g_pl)->radius = radius;
                // a place is lost when no place of the wide walk is within a wide body's own reach of it
                std::unordered_map<i64, std::vector<int>> by;
                const auto at_ = [](const Vec3fp& q, int a, int b) { return (i64(std::floor(stuck_f(q.x))) + a) * 1000003 + i64(std::floor(stuck_f(q.z))) + b; };
                for (int k = 0; k < int(reached.size()); ++k) by[at_(reached[k], 0, 0)].push_back(k);
                std::vector<int> gone;
                for (int k = 0; k < int(places.size()); ++k) {
                    if (lost[k]) continue;
                    bool near_ = false;
                    for (int a = -1; a <= 1 && !near_; ++a) for (int b = -1; b <= 1 && !near_; ++b)
                        if (const auto g = by.find(at_(places[k], a, b)); g != by.end())
                            for (int q : g->second)
                                if (std::hypot(stuck_f(reached[q].x - places[k].x), stuck_f(reached[q].z - places[k].z)) < 0.95f && std::fabs(stuck_f(reached[q].y - places[k].y)) < 0.8f) { near_ = true; break; }
                    if (!near_) { lost[k] = 1; gone.push_back(k); }
                }
                // ...in patches, the larger ones said: the first of a patch is the nearest to the way in, so about where the gap is
                std::vector<char> done(gone.size(), 0);
                for (size_t g = 0; g < gone.size(); ++g) {
                    if (done[g]) continue;
                    std::vector<size_t> patch{ g };
                    done[g] = 1;
                    float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
                    for (size_t h = 0; h < patch.size(); ++h) {
                        const Vec3fp& q = places[gone[patch[h]]];
                        x0 = std::min(x0, stuck_f(q.x)); x1 = std::max(x1, stuck_f(q.x)); z0 = std::min(z0, stuck_f(q.z)); z1 = std::max(z1, stuck_f(q.z));
                        for (size_t o = 0; o < gone.size(); ++o)
                            if (!done[o] && std::hypot(stuck_f(places[gone[o]].x - q.x), stuck_f(places[gone[o]].z - q.z)) < 0.65f && std::fabs(stuck_f(places[gone[o]].y - q.y)) < 0.6f) { done[o] = 1; patch.push_back(o); }
                    }
                    if (patch.size() < 20) continue;             // (under about 2 m2: a nook, not a way)
                    const Vec3fp& q = places[gone[g]];
                    // what stands round the gap: the nearest solid things about its middle
                    std::set<std::string> round;
                    std::set<int> round_e;
                    for (int k = 0; k < 16; ++k) {
                        const float o[3] = { stuck_f(q.x), stuck_f(q.y) + 0.7f, stuck_f(q.z) }, d[3] = { std::sin(float(k) * 0.3927f), 0.f, std::cos(float(k) * 0.3927f) };
                        RayHit hit;
                        if (physics().raycast(o, d, 1.3f, Q_STATIC, -1, &hit)) {
                            const int he = ents.parent(hit.entity) >= 0 ? ents.parent(hit.entity) : hit.entity;
                            round.insert(object_name(he));
                            round_e.insert(he);
                        }
                    }
                    std::string by_;
                    for (const std::string& n : round) if (by_.size() < 150) by_ += (by_.empty() ? "" : ", ") + n;
                    // AN IRON SPIRAL'S FOOT (FP-66: Flett's upper rings, behind spiral 1): its treads run from the post to 0.9 m, so the 0.8 m body
                    // never climbs one, while a keeper does (the walk itself, and the hatch's and Flett's climbs, go up every spiral). It is said,
                    // and not failed: a stair, not a way -- only where the gap is ON the spiral, within its treads' reach of its post (1 m): a
                    // squeeze beside a spiral, a case or a rail by its outer edge, still fails
                    bool spiral = false;
                    for (const int he : round_e)
                        if (std::strstr(object_name(he), "Stair_Spiral") && std::hypot(stuck_f(q.x) - X(he, 0), stuck_f(q.z) - X(he, 2)) <= 1.0f) spiral = true;
                    std::printf("  %s: %s | under %.1f m wide near %.1f %.1f %.1f, between %s; behind it %d places, x %.1f to %.1f, z %.1f to %.1f%s\n", wide == 800 ? "NARROW" : "TIGHT", room,
                                float(wide) / 1000.f, stuck_f(q.x), stuck_f(q.y), stuck_f(q.z), by_.c_str(), int(patch.size()), x0, x1, z0, z1, spiral ? " (an iron spiral: a stair)" : "");
                    narrow |= wide == 800 && !spiral;
                }
            }
        }
        int most = 0;
        const char* why = "";
        bool known = false;
        const auto bare = [](const char* s) { return std::strncmp(s, "Room: ", 6) ? s : s + 6; };   // (the room's group, or a marker before)
        for (const auto& k : KNOWN) if (!std::strcmp(bare(k.room), bare(room))) { most = k.most; why = k.why; known = true; }
        for (const auto& [k, n] : cut_by) std::printf("  cut off, by holder: %s | %s: %d\n", room, k.c_str(), n);
        std::printf("walk: %s, in by %s: %d places, %d doors, %d things cut off%s%s\n", room, visit.by.c_str(), int(places.size()), int(doors.size()), cut, (cut || narrow) && known ? " -- known: " : "", (cut || narrow) && known ? why : "");
        std::fflush(stdout);
        CHECK(!door_cut);
        CHECK(!narrow || known);                                // (a room already known not to be whole is said, not failed twice)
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
    std::printf("table: the book at %.2f %.2f %.2f, mode %d, world %d\n", X(book, 0), X(book, 1), X(book, 2), int(I(book)->mode), int(in_world(book)));
    I(book)->flags &= ~IF_PINNED;                              // (a body held still is not moved by a teleport: let go first, as a loaded save has it, with no tick between)
    game::world_rb_unfreeze(book);
    const int went = follow_moved_furniture();
    std::printf("table: %d followed; the book at %.2f %.2f %.2f\n", went, X(book, 0), X(book, 1), X(book, 2));
    CHECK(went >= 2);
    ticks(1);
    CHECK(std::fabs(X(book, 2) + 2.7f) < 0.05f && std::fabs(X(book, 0) - 236.4f) < 0.05f);
    CHECK(physics().body_fits(world_pos(g_pl), milli_fp(P(g_pl)->radius)));
    ticks(60);
    CHECK(X(book, 1) > 0.7f);                                  // (it lies on the table)
    CHECK_EQ(follow_moved_furniture(), 0);
    // ---- the Long Stair, landing 2's flight head: its railing starts 0.45 m from the head's corner, so the toppled case's books are
    //      reached from the corner. Beyond the deck's edge there (x 748.05) is the stair's well, 6 m down: a body walked, slid along the
    //      rail or pushed hard at the gap from every side stays up: down the flight is fine, into the well (to the ground) is not (a co-op player pushing is a body moving the same way) ----
    {
        int fell = 0, fell_rail = 0, fell_any = 0, runs = 0;
        for (const auto& at : { std::array<float, 3>{ 748.35f, 6.05f, -1.85f }, std::array<float, 3>{ 748.35f, 6.05f, -2.25f }, std::array<float, 3>{ 748.6f, 6.05f, -1.75f } })
            for (int k = 0; k < 16; ++k) {
                put_player3(at[0], at[1], at[2]);
                ticks(3);
                // (2 s at full pace, then a sidestep along the rail each way: where it first leaves the deck's height is where it went off)
                const u32 yaw = u32(double(k) * 22.5 / 360.0 * 4294967296.0);
                float off[3] = { 0, 99, 0 };
                for (int t = 0; t < 50; ++t) {
                    const int f = t < 20 ? 1 : 0, sd = t < 20 ? 0 : t < 35 ? 1 : -1;
                    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(f, sd, false), int(yaw), 0, 0);
                    ticks(1);
                    if (off[1] > 98 && X(g_pl, 1) < 5.4f) { off[0] = X(g_pl, 0); off[1] = X(g_pl, 1); off[2] = X(g_pl, 2); }
                }
                game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), int(yaw), 0, 0);
                ticks(20);
                ++runs;
                // (into the well by the gap: it left the deck within half a metre of the gap's middle, and came down to the ground)
                const bool by_gap = off[1] < 98 && off[0] < 748.05f && off[2] < -1.6f && off[2] > -2.2f,
                           by_rail = off[1] < 98 && off[0] < 748.05f && off[2] <= -2.2f;   // (where the rail stands: never)
                fell_rail += X(g_pl, 1) < 2.0f && by_rail;
                if (X(g_pl, 1) < 2.0f)
                    std::printf("  %s: from %.2f %.2f %.2f facing %.1f, off the deck at %.2f %.2f %.2f, now %.2f %.2f %.2f\n", by_gap ? "FELL BY THE GAP" : "(down elsewhere)",
                                at[0], at[1], at[2], float(k) * 22.5f, off[0], off[1], off[2], X(g_pl, 0), X(g_pl, 1), X(g_pl, 2));
                fell += X(g_pl, 1) < 2.0f && by_gap;
                fell_any += X(g_pl, 1) < 2.0f;
            }
        std::printf("the 6 m flight head's corner: %d walks from three places, %d into the well by the 0.45 m gap, %d past the rail\n", runs, fell, fell_rail);
        CHECK_EQ(fell_rail, 0);
        CHECK_EQ(fell_any, 0);                                 // (with the spiral's rail, nobody reaches the ground from the 6 m deck at all)
        put_player3(242.f, 0.f, -5.f);                         // (back to the Reading Room)
        ticks(10);
    }
    // ---- THE UNDERCROFT'S STAIR, COMING UP (#209, 2026-12-20: "coming back up from the Undercroft is hard"). The hatch spiral stands in a
    //      2 x 2 m shaft walled on every side below the floor; its last tread used to point at the Vestibule's south wall, so a keeper came
    //      up facing it. Turned 45 degrees with its landing (art/layouts/vestibule.json), it comes up facing the hall. A keeper climbs it as a
    //      player does, turning with it from its foot, and at its head holds W a little either way: every one is out on the Vestibule's
    //      floor. (The fixed headings from half a metre down are counted as well: into two walls, most of them cannot be) ----
    {
        // (the trapdoor open, as vestibule.trapdoor-opens does once the Cellar Archive is unlocked: the leaf away, the open one shown)
        object_shown_set(E("Undercroft Trapdoor"), false);
        object_shown_set(E("Undercroft Trapdoor (open)"), true);
        ticks(5);
        const float cx = -9.f, cy = -7.f;                       // (the column, the layout's x and y; the Vestibule's x is mirrored)
        const auto lx = [] { return -X(g_pl, 0); };
        const auto ly = [] { return X(g_pl, 2); };
        const auto yaw_of = [](float dlx, float dly) {          // a layout direction as the intent's yaw: forward is (sin, cos) in the engine
            const double a = std::atan2(double(-dlx), double(dly));
            return int(u32(int64_t((a < 0 ? a + 6.283185307 : a) / 6.283185307 * 4294967296.0)));
        };
        const auto out_on_floor = [&] { return X(g_pl, 1) > -0.05f && std::hypot(lx() - cx, ly() - cy) > 1.0f; };
        int climbs = 0, out = 0;
        for (int k = 0; k < 16; ++k) {
            const float a0 = 35.f * 3.14159265f / 180.f;        // (on the shaft's floor, just before the stair's foot)
            put_player3(-(cx + 0.55f * std::cos(a0)), -3.f + 0.05f, cy + 0.55f * std::sin(a0));
            ticks(3);
            int yaw = 0;
            bool up = false;
            for (int t = 0; t < 900 && !up; ++t) {             // up it, turning with it
                const float px = lx() - cx, py = ly() - cy, r = std::hypot(px, py), ph = std::atan2(py, px);
                const float tx = -std::sin(ph), ty = std::cos(ph);                 // (anticlockwise, as its treads climb)
                const float in = (r - 0.55f) * 2.f;
                yaw = yaw_of(tx - in * px / (r > 1e-3f ? r : 1.f), ty - in * py / (r > 1e-3f ? r : 1.f));
                game::world_cmd_game(OP_INTENT, g_pl, pack_intent(1, 0, false), yaw, 0, 0);
                ticks(1);
                up = X(g_pl, 1) > -0.3f;
            }
            ++climbs;
            // (then on, a little either way of where it was going: up to 40 degrees. At 45 to the left a keeper turns back over the open shaft and
            //  steps down onto the stair again, which is a stair's way; on main's stair three of sixteen stuck in the south wall's corner)
            const int turn = int((float(k) - 7.5f) / 7.5f * 40.f / 360.f * 4294967296.0);
            for (int t = 0; t < 60; ++t) { game::world_cmd_game(OP_INTENT, g_pl, pack_intent(1, 0, false), yaw + turn, 0, 0); ticks(1); }
            game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), yaw + turn, 0, 0);
            ticks(20);
            const bool ok = out_on_floor();
            out += ok;
            if (!ok) std::printf("  NOT OUT OF THE UNDERCROFT'S SHAFT: climb %d (%.0f deg off), at %.2f %.2f %.2f\n", k, (float(k) - 7.5f) / 7.5f * 40.f, X(g_pl, 0), X(g_pl, 1), X(g_pl, 2));
        }
        int fixed = 0;                                          // (test runs: from half a metre down, set off in sixteen ways)
        for (int k = 0; k < 16; ++k) {
            const float a = 296.f * 3.14159265f / 180.f;
            put_player3(-(cx + 0.55f * std::cos(a)), -0.43f + 0.05f, cy + 0.55f * std::sin(a));
            ticks(3);
            const int yaw = int(u32(double(k) * 22.5 / 360.0 * 4294967296.0));
            for (int t = 0; t < 60; ++t) { game::world_cmd_game(OP_INTENT, g_pl, pack_intent(1, 0, false), yaw, 0, 0); ticks(1); }
            game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), yaw, 0, 0);
            ticks(20);
            fixed += out_on_floor();
        }
        std::printf("the Undercroft's stair: %d of %d climbs out onto the Vestibule's floor; from half a metre down, %d of 16 headings\n", out, climbs, fixed);
        CHECK_EQ(out, climbs);
        put_player3(242.f, 0.f, -5.f);
        ticks(10);
    }
    // ---- FLETT'S ONE SPIRAL'S LANDINGS (FP-66; 2026-12-19, v0.1.16: a keeper pushing on round a spiral's top treads stepped off over the
    //      room's well and fell). One spiral from the ground to the 9 m ring now, three kit flights on one post at (2.5, -4.33), each turned
    //      78 deg on from the one below; at each ring a landing in that gap and a railed bridge on to the ring (art/layouts/flett-shelves.json).
    //      From each flight's last three treads and its landing, walked and pushed every way: up, down and over the bridge are fine, into
    //      the well is not; and from each, the ring is reached ----
    {
        const float mx = 7250.f, cx = 2.5f, cy = -4.33f;         // (the room's middle in the engine's x; the post in the layout's x, y)
        for (int ring = 1; ring <= 3; ++ring) {
            const float fy = -21.f + 24.f * float(ring - 1), h = 3.f * float(ring);   // (flight k's layout yaw; its ring's floor)
            int runs = 0, fell = 0, onto = 0;
            // (a flight's last tread stands at its yaw - 65 deg (layout bearing), the two before 22 deg back; its landing at yaw - 15)
            for (const auto& tr : { std::array<float, 3>{ fy - 109.f, h - 0.38f, 0.6f }, std::array<float, 3>{ fy - 87.f, h - 0.17f, 0.6f },
                                    std::array<float, 3>{ fy - 65.f, h + 0.05f, 0.6f }, std::array<float, 3>{ fy - 15.f, h + 0.05f, 0.6f } })
                for (int k = 0; k < 16; ++k) {
                    const float a = tr[0] * 3.14159265f / 180.f, lx = cx + tr[2] * std::cos(a), ly = cy + tr[2] * std::sin(a);
                    put_player3(mx - lx, tr[1], ly);
                    ticks(3);
                    const u32 yaw = u32(double(k) * 22.5 / 360.0 * 4294967296.0);
                    // (a fall, not a walk down: more than 0.5 m dropped while the keeper is off the spiral -- more than 1 m from its post --
                    //  and over the well. Walking down the flights to the ring below or the floor is no fall; the bridges and the floor are flat)
                    bool in_well = false;
                    float last_y = X(g_pl, 1), dropped = 0.f;
                    for (int t = 0; t < 80; ++t) {
                        const int f = t < 20 ? 1 : 0, sd = t < 20 ? 0 : t < 35 ? 1 : t < 50 ? -1 : 0;
                        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(f, sd, false), int(yaw), 0, 0);
                        ticks(1);
                        const float qx = mx - X(g_pl, 0), qy = X(g_pl, 2), y = X(g_pl, 1);
                        if (std::hypot(qx - cx, qy - cy) > 1.0f && std::hypot(qx, qy) < 7.0f) dropped += std::max(0.f, last_y - y);
                        if (dropped > 0.5f && !in_well) {
                            in_well = true;
                            std::printf("  FELL INTO FLETT'S WELL: ring %d, from %.0f deg facing %.1f, at %.2f %.2f %.2f (tick %d)\n", ring, tr[0], float(k) * 22.5f, X(g_pl, 0), y, X(g_pl, 2), t);
                        }
                        last_y = y;
                    }
                    ++runs;
                    const float px = mx - X(g_pl, 0), py = X(g_pl, 2);
                    fell += in_well;
                    onto += X(g_pl, 1) > h - 0.1f && X(g_pl, 1) < h + 0.5f && std::hypot(px, py) > 7.0f;   // (over the bridge onto the ring)
                }
            std::printf("flett's one spiral, ring %d: %d walks from its last three treads and its landing, %d into the well, %d onto the ring\n", ring, runs, fell, onto);
            CHECK_EQ(fell, 0);
            CHECK(onto > 0);
        }
        put_player3(242.f, 0.f, -5.f);
        ticks(10);
    }
    // ---- and up the stair to the gallery, by the walking rule ----
    bool up = false;
    for (const Vec3fp& p : walk_from(Vec3fp{ milli_fp(mu(248.f)), fp::from_int(0), milli_fp(mu(-5.f)) }).at) up |= stuck_f(p.y) > 2.9f;
    CHECK(up);
}
