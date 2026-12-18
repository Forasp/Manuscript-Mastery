// ---- ACCESSIBILITY, PROVED (bliss_smoke --accessibility; 2026-11-28) -----------------------------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp before main(). What it proves, through the world API a game calls:
//   1. CAPTIONS: key events show by default and DETAIL ones only in "every sound"; off shows none;
//      a repeat refreshes the line showing instead of stacking; at most max_lines, the oldest
//      DETAIL dropped first; they expire on display time and world_caption_end fades one early;
//      world_caption_next puts a speaker's next words in the place of the last, at full, no second line;
//      a source to the left, the right, behind and ahead of the camera is marked so;
//   2. REDUCED MOTION calms the engine's own motion: a flickering light's swing is a quarter as
//      deep, a particle burst comes out over a third of a second at half speed;
//   3. READABLE TEXT: a dim label on a dark panel reaches 4.5:1 (enhanced) and 7:1 (high); a
//      bare label is given a plate and reaches the ratio against it; a 9 px label is drawn at
//      the minimum, grown by the UI scale;
//   4. NONE OF IT IS SIM STATE: a scene with bodies falling is replayed from a snapshot with every
//      setting changed — the same tick hash every frame, the same world save.

static int accessibility_test() {
    using namespace game;
    if (!bliss_init()) { std::fprintf(stderr, "accessibility: init failed\n"); return 1; }
    auto fail = [](const std::string& w) { std::fprintf(stderr, "accessibility: FAILED: %s\n", w.c_str()); return 1; };
    auto field = [](int t, const char* name) {
        const ComponentTypeDef& d = g_comps.type(u32(t));
        for (u32 i = 0; i < d.field_count; ++i) if (!std::strcmp(d.fields[i].name, name)) return int(i);
        return -1;
    };
    scene_new("Accessibility");
    scene_finish();
    g_engine.reset_sim();
    bliss_frame(16.0);

    // ---- 1. captions ----
    if (world_captions_mode() != 1) return fail("captions are not on for key events by default");
    world_caption("[a bell, low]", CAPTION_KEY, 2000, -1);
    if (world_caption("[footsteps on stone]", CAPTION_DETAIL, 2000, -1) != 0 || bliss_captions_count() != 1)
        return fail("a DETAIL caption showed under the default mode");
    world_caption("[a bell, low]", CAPTION_KEY, 2000, -1);
    if (bliss_captions_count() != 1) return fail("a repeat stacked instead of refreshing");
    world_captions_set_mode(2);
    world_caption("[footsteps on stone]", CAPTION_DETAIL, 2000, -1);
    world_caption("[a page turns]", CAPTION_DETAIL, 2000, -1);
    world_caption("[a whisper from the held book]", CAPTION_KEY, 4000, -1);
    if (bliss_captions_count() != 3) return fail("more lines than max_lines");
    bool bell = false, whisper = false, steps = false;
    for (int i = 0; i < bliss_captions_count(); ++i) {
        const std::string t = bliss_caption_text(i);
        bell |= t == "[a bell, low]"; whisper |= t == "[a whisper from the held book]"; steps |= t == "[footsteps on stone]";
    }
    if (!bell || !whisper || steps) return fail("the oldest DETAIL line was not the one dropped");
    for (int k = 0; k < 160; ++k) bliss_frame(16.0);           // 2.56 s: the 2 s ones are gone
    if (bliss_captions_count() != 1 || std::strcmp(bliss_caption_text(0), "[a whisper from the held book]") != 0)
        return fail("captions did not expire on display time");
    const float band = bliss_captions_y();
    world_captions_band(0.98f);
    if (bliss_captions_y() < 0.97f) return fail("world_captions_band did not move the band");
    world_captions_band(0.f);
    if (bliss_captions_y() != band) return fail("world_captions_band(0) did not give the project's band back");
    const int id = world_caption("[a hum, steady]", CAPTION_KEY, 20000, -1);
    world_caption_end(id);
    for (int k = 0; k < 30; ++k) bliss_frame(16.0);
    for (int i = 0; i < bliss_captions_count(); ++i) if (!std::strcmp(bliss_caption_text(i), "[a hum, steady]")) return fail("world_caption_end did not fade it");
    {   // a speaker's next words: the same caption, the same place, no second line and no fading in again; a gone one afresh
        world_captions_clear();
        const int first = world_caption("the first words", CAPTION_KEY, 2000, -1);
        for (int k = 0; k < 30; ++k) bliss_frame(16.0);
        if (world_caption_next(first, "the next words", 1000) != first || bliss_captions_count() != 1 || std::strcmp(bliss_caption_text(0), "the next words") ||
            bliss_caption_alpha(0) < 0.999f) return fail("world_caption_next did not take the first one's place");
        for (int k = 0; k < 80; ++k) bliss_frame(16.0);
        if (bliss_captions_count() != 0) return fail("world_caption_next kept the first one's time");
        const int again = world_caption_next(first, "and later", 1000);
        if (again <= 0 || again == first || bliss_captions_count() != 1) return fail("world_caption_next of a gone caption was not asked for afresh");
        if (bliss_caption_kind(0) != CAPTION_SPEECH) return fail("a speaker's words are not a SPEECH caption");
        world_captions_clear();
        // SPEECH shows as KEY does (the default mode), and the shell may be told it by kind
        if (world_caption("spoken words", CAPTION_SPEECH, 2000, -1) <= 0 || bliss_caption_kind(0) != CAPTION_SPEECH)
            return fail("a SPEECH caption did not show in the default mode");
        if (world_caption("[an odd kind]", 7, 2000, -1) <= 0 || bliss_caption_kind(1) != CAPTION_KEY) return fail("an unknown kind is not KEY");
        world_captions_clear();
        world_captions_band(0.98f);
        if (!bliss_captions_band_held()) return fail("bliss_captions_band_held: the game's band not seen");
        world_captions_band(0.f);
        if (bliss_captions_band_held()) return fail("bliss_captions_band_held: still held after world_captions_band(0)");
        // the rect the captions keep clear of: read back as set, cleared by a zero size, a NaN is none
        if (bliss_captions_clear(2) != 0.f) return fail("a clear rect set before any was asked for");
        world_captions_clear_rect(160.f, 90.f, 960.f, 540.f);
        if (bliss_captions_clear(0) != 160.f || bliss_captions_clear(1) != 90.f || bliss_captions_clear(2) != 960.f ||
            bliss_captions_clear(3) != 540.f || bliss_captions_clear(4) != 0.f)
            return fail("world_captions_clear_rect: the rect not read back as set");
        world_captions_clear_rect(0.f, 0.f, 0.f, 0.f);
        if (bliss_captions_clear(2) != 0.f || bliss_captions_clear(1) != 0.f) return fail("world_captions_clear_rect: not cleared by a zero size");
        world_captions_clear_rect(std::nanf(""), 0.f, 100.f, 100.f);
        if (bliss_captions_clear(2) != 0.f) return fail("world_captions_clear_rect: a NaN rect kept");
    }
    world_captions_set_mode(0);
    if (world_caption_next(0, "nobody reads this", 1000) != 0) return fail("captions off still showed the next words");
    if (world_caption("[a bell, low]", CAPTION_KEY, 2000, -1) != 0 || bliss_captions_count() != 0) return fail("captions off still showed one");
    world_captions_set_mode(1);
    {   // where from: objects placed around the camera
        game::player_set_viewport(1280, 720, 1);
        bliss_frame(16.0);
        const float* eye = game::player_eye();
        const float* b = game::player_camera_basis();
        auto at = [&](float r, float f) {
            const i32 e = g_entities.create(EntityPool::ROOT);
            g_entities.local(e).pos = { fp::from_ratio(i64(double(eye[0] + b[0] * r + b[6] * f) * 1000.0), 1000), fp::from_ratio(i64(double(eye[1] + b[1] * r + b[7] * f) * 1000.0), 1000),
                                        fp::from_ratio(i64(double(eye[2] + b[2] * r + b[8] * f) * 1000.0), 1000) };
            g_entities.update_world();
            return e;
        };
        const i32 L = at(-6.f, 1.f), R = at(6.f, 1.f), B = at(0.f, -6.f), A = at(0.2f, 6.f);
        world_captions_clear();
        world_caption("left", CAPTION_KEY, 5000, L); world_caption("right", CAPTION_KEY, 5000, R); world_caption("behind", CAPTION_KEY, 5000, B);
        const int want[3] = { -1, 1, 2 };
        for (int i = 0; i < 3; ++i) if (bliss_caption_dir(i) != want[i]) return fail(std::string("the direction of ") + bliss_caption_text(i));
        world_captions_clear();
        world_caption("ahead", CAPTION_KEY, 5000, A);
        if (bliss_caption_dir(0) != 0) return fail("a sound ahead marked as to one side");
        world_captions_clear();
    }
    std::printf("accessibility: captions — key by default, detail on request, off; refreshed not stacked; max lines; expiry; left / right / behind / ahead\n");

    // ---- 2. reduced motion ----
    {
        const int TP = game::TYPES.point_light, TE = game::TYPES.particle_emitter;
        if (TP < 0 || TE < 0) return fail("no PointLight / ParticleEmitter types");
        const float* eye = game::player_eye();
        const float* b = game::player_camera_basis();
        const i32 lamp = g_entities.create(EntityPool::ROOT);
        g_entities.local(lamp).pos = { fp::from_ratio(i64(double(eye[0] + b[6] * 4.f) * 1000.0), 1000), fp::from_ratio(i64(double(eye[1] + b[7] * 4.f) * 1000.0), 1000), fp::from_ratio(i64(double(eye[2] + b[8] * 4.f) * 1000.0), 1000) };
        g_comps.attach(u32(TP), lamp);
        g_comps.set_field(u32(TP), lamp, u32(field(TP, "flicker")), 800);
        g_comps.set_field(u32(TP), lamp, u32(field(TP, "flicker_speed")), 6000);
        g_entities.update_world();
        auto swing = [&]() {
            float lo = 1e9f, hi = -1e9f;
            for (int k = 0; k < 400; ++k) {
                bliss_render_lights(double(k) * 7.3);
                for (int i = 0; i < bliss_render_light_count(); ++i) {
                    const float* o = bliss_render_lights(double(k) * 7.3) + i * bliss_render_light_stride();
                    if (o[0] != 1.f) continue;
                    lo = o[19] < lo ? o[19] : lo; hi = o[19] > hi ? o[19] : hi;
                }
            }
            return hi - lo;
        };
        const float full = swing();
        world_set_reduced_motion(true);
        const float calm = swing();
        world_set_reduced_motion(false);
        if (!(full > 0.2f) || !(calm < full * 0.4f)) { char m[96]; std::snprintf(m, sizeof(m), "the flicker swing %.3f -> %.3f under reduced motion", double(full), double(calm)); return fail(m); }
        const i32 em = g_entities.create(EntityPool::ROOT);
        g_comps.attach(u32(TE), em);
        g_comps.set_field(u32(TE), em, u32(field(TE, "on")), 0);
        g_comps.set_field(u32(TE), em, u32(field(TE, "max")), 400000);
        g_entities.update_world();
        auto burst_frames = [&](float* speed) {
            world_particles_burst(em, 200);
            int frames = 0, got = 0;
            while (got < 200 && frames < 200) {
                const float* rec = bliss_render_emitters(16.0);
                for (int i = 0; i < g_emitter_count; ++i)
                    if (int(rec[i * EMIT_FLOATS + 8]) == em) { got += int(rec[i * EMIT_FLOATS + 7]); *speed = rec[i * EMIT_FLOATS + 10]; }
                ++frames;
            }
            return frames;
        };
        float s0 = 0, s1 = 0;
        const int f0 = burst_frames(&s0);
        world_set_reduced_motion(true);
        const int f1 = burst_frames(&s1);
        world_set_reduced_motion(false);
        if (f0 != 1 || f1 < 8 || f1 > 40 || !(std::fabs(s1 - s0 * 0.5f) < 1e-4f)) {
            char m[128]; std::snprintf(m, sizeof(m), "a burst: %d frame(s) -> %d under reduced motion, speed %.3f -> %.3f", f0, f1, double(s0), double(s1));
            return fail(m);
        }
        std::printf("accessibility: reduced motion — flicker swing %.2f -> %.2f; a 200-particle burst over %d frames (was %d) at half speed\n",
                    double(full), double(calm), f1, f0);
    }

    // ---- 3. readable text ----
    {
        const int cv = g_uisys.add(-1, UI_CANVAS);
        g_uisys.set(cv, UIF_SCALE_MODE, 0);
        const int panel = g_uisys.add(cv, UI_PANEL);
        g_uisys.set(panel, UIF_OFFSET_L, 0); g_uisys.set(panel, UIF_OFFSET_T, 0); g_uisys.set(panel, UIF_OFFSET_R, -600); g_uisys.set(panel, UIF_OFFSET_B, -400);
        g_uisys.set(panel, UIF_BG_R, 0.10f); g_uisys.set(panel, UIF_BG_G, 0.10f); g_uisys.set(panel, UIF_BG_B, 0.12f); g_uisys.set(panel, UIF_BG_A, 1.f);
        const int dim = g_uisys.add(panel, UI_TEXT);         // a dim label on the dark panel
        g_uisys.set(dim, UIF_OFFSET_L, 20); g_uisys.set(dim, UIF_OFFSET_T, 20); g_uisys.set(dim, UIF_OFFSET_R, -300); g_uisys.set(dim, UIF_OFFSET_B, -50);
        g_uisys.set(dim, UIF_FG_R, 0.35f); g_uisys.set(dim, UIF_FG_G, 0.33f); g_uisys.set(dim, UIF_FG_B, 0.30f);
        g_uisys.set(dim, UIF_TEXT_SIZE, 9);
        g_uisys.set_text(dim, "Dim small label");
        const int bare = g_uisys.add(cv, UI_TEXT);           // a label on nothing (over the scene)
        g_uisys.set(bare, UIF_OFFSET_L, 700); g_uisys.set(bare, UIF_OFFSET_T, 20); g_uisys.set(bare, UIF_OFFSET_R, -900); g_uisys.set(bare, UIF_OFFSET_B, -50);
        g_uisys.set(bare, UIF_FG_R, 0.85f); g_uisys.set(bare, UIF_FG_G, 0.70f); g_uisys.set(bare, UIF_FG_B, 0.42f);
        g_uisys.set_text(bare, "Brass on the scene");
        g_entities.update_world();
        g_uisys.solve(1280, 720);
        static float list[UI_DRAW_FLOATS * 64];
        auto rec = [&](int node) -> const float* {
            const int n = g_uisys.build_draw_list(list, 64);
            for (int i = 0; i < n; ++i) if (int(list[i * UI_DRAW_FLOATS + 22]) == node) return list + i * UI_DRAW_FLOATS;
            return nullptr;
        };
        const float panel_bg[3] = { 0.10f, 0.10f, 0.12f };
        const float* r = rec(dim);
        const float ratio0 = UiSystem::contrast_ratio(r + 9, panel_bg);
        if (ratio0 >= 4.5f || r[8] != 0.f) return fail("the fixture's dim label is already readable");
        for (int mode = 1; mode <= 2; ++mode) {
            world_ui_set_text_contrast(mode);
            const float want = mode == 2 ? 7.f : 4.5f;
            r = rec(dim);
            const float got = UiSystem::contrast_ratio(r + 9, panel_bg);
            if (got < want - 0.01f || r[8] != 0.f) { char m[96]; std::snprintf(m, sizeof(m), "contrast %d: the dim label is %.2f:1 (want %.1f)", mode, double(got), double(want)); return fail(m); }
            const float* q = rec(bare);
            const float plate[3] = { q[5], q[6], q[7] };
            if (!(q[8] > 0.5f) || UiSystem::contrast_ratio(q + 9, plate) < want - 0.01f) return fail("a bare label got no plate, or not the ratio against it");
        }
        std::printf("accessibility: text contrast — a dim label %.2f:1 -> %.2f:1 (enhanced) / %.2f:1 (high); a bare label gets a plate\n",
                    double(ratio0), double(UiSystem::contrast_ratio((world_ui_set_text_contrast(1), rec(dim)) + 9, panel_bg)),
                    double(UiSystem::contrast_ratio((world_ui_set_text_contrast(2), rec(dim)) + 9, panel_bg)));
        world_ui_set_text_contrast(0);
        r = rec(dim);
        if (std::fabs(r[19] - 9.f) > 0.01f) return fail("the label is not drawn at its own 9 px without a minimum");
        world_ui_set_min_text_px(13.f);
        r = rec(dim);
        if (std::fabs(r[19] - 13.f) > 0.01f) return fail("the minimum text size did not apply");
        g_uisys.set_player_scale(1.5f);
        g_uisys.solve(1280, 720);
        r = rec(dim);
        if (std::fabs(r[19] - 19.5f) > 0.01f) return fail("the minimum did not grow with the UI scale");
        g_uisys.set_player_scale(1.f);
        // the game's presentation floor: drawn under it never, the player's own minimum untouched and not saved
        g_uisys.solve(1280, 720);
        {
            const int req0 = g_req_count;
            world_ui_set_min_text_floor(15.f);
            if (g_req_count != req0) return fail("the presentation floor asked the shell to save it");
            r = rec(dim);
            if (std::fabs(r[19] - 15.f) > 0.01f || world_ui_min_text_px() != 13.f || bliss_a11y_get(3) != 130)
                return fail("the presentation floor: not drawn at 15 px, or it changed the player's minimum");
            g_uisys.set_player_scale(1.5f);
            g_uisys.solve(1280, 720);
            r = rec(dim);
            if (std::fabs(r[19] - 19.5f) > 0.01f) return fail("the player's grown minimum is not the larger floor");
            g_uisys.set_player_scale(0.5f);
            g_uisys.solve(1280, 720);
            r = rec(dim);
            if (std::fabs(r[19] - 15.f) > 0.01f) return fail("the presentation floor shrank with the UI scale");
            g_uisys.set_player_scale(1.f);
            g_uisys.solve(1280, 720);
            world_ui_set_min_text_floor(0.f);
            if (bliss_ui_text_floor() != 0.f) return fail("the presentation floor not cleared");
        }
        world_ui_set_min_text_px(0.f);
        std::printf("accessibility: minimum text — a 9 px label drawn at 13 px, 19.5 px at UI scale 1.5\n");
    }

    // ---- 4. none of it is sim state ----
    {
        bliss_set_physics_model(1);
        scene_new("Falling");
        for (int k = 0; k < 10; ++k) {
            const i32 e = g_entities.create(EntityPool::ROOT);
            g_entities.local(e).pos = { fp::from_ratio(k * 700 - 3500, 1000), fp::from_int(2 + k % 3), fp_zero };
            g_comps.attach(u32(T_COLLIDER), e);
            g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
            g_comps.set_field(u32(T_COLLIDER), e, 3, 250); g_comps.set_field(u32(T_COLLIDER), e, 4, 250); g_comps.set_field(u32(T_COLLIDER), e, 5, 250);
            g_comps.attach(u32(T_RIGIDBODY), e);
        }
        const i32 fl = g_entities.create(EntityPool::ROOT);
        g_entities.local(fl).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
        g_comps.attach(u32(T_COLLIDER), fl);
        g_comps.set_field(u32(T_COLLIDER), fl, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), fl, 3, 20000); g_comps.set_field(u32(T_COLLIDER), fl, 4, 50); g_comps.set_field(u32(T_COLLIDER), fl, 5, 20000);
        scene_finish();
        g_engine.reset_sim();
        const int n0 = bliss_snapshot_write();
        std::vector<u8> snap(g_bsav, g_bsav + n0);
        auto run = [&](std::vector<u64>& out) {
            for (int f = 0; f < 40; ++f) {
                if (f % 7 == 0) world_caption("[a book lands]", CAPTION_KEY, 1000, -1);
                bliss_frame(100.0);
                bliss_render_lights(double(f) * 100.0);
                out.push_back((u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo());
            }
        };
        std::vector<u64> a, c;
        run(a);
        const int sa = serialize_world();
        const std::vector<u8> save_a(g_ser.begin(), g_ser.begin() + sa);
        std::memcpy(g_bsav, snap.data(), snap.size());
        if (!bliss_snapshot_restore(n0)) return fail("the snapshot did not restore");
        world_captions_set_mode(2); world_set_reduced_motion(true); world_ui_set_text_contrast(2); world_ui_set_min_text_px(16.f);
        run(c);
        const int sc = serialize_world();
        const std::vector<u8> save_c(g_ser.begin(), g_ser.begin() + sc);
        for (int f = 0; f < 40; ++f)
            if (a[usize(f)] != c[usize(f)]) { char m[80]; std::snprintf(m, sizeof(m), "frame %d: the tick hash moved with the settings", f); return fail(m); }
        if (save_a != save_c) return fail("the world's save moved with the settings");
        if (a.front() == a.back()) return fail("the scene did not move (the comparison would prove nothing)");
        world_captions_set_mode(1); world_set_reduced_motion(false); world_ui_set_text_contrast(0); world_ui_set_min_text_px(0.f);
        bliss_shell_req_clear();
        std::printf("accessibility: every setting changed mid-run: 40 frames hash-identical, the save identical\n");
    }
    std::printf("accessibility OK\n");
    return 0;
}
