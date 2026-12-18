// ---- IS THE VIEW IN, PROVED (bliss_smoke --view-ready; 2026-12-15) ----------------------------------------------
// Included by shell/main.cpp before main(). The engine's half of world_view_ready (render_stream.inc); the page's half,
// what "in" means, is tests/e2e_view_ready.js. The test plays the page: bliss_view_judge_set after each frame.
//   1. a shell that does not judge (native, the editor): always true;
//   2. a page that judges: false at the first ask, true after three good frames running, false at once on a bad one;
//   3. it is asked for only while the game asks, and an ask after a pause starts over;
//   4. a scene load, another scene beside it, a snapshot restore (waiting, then laid) each start it over;
//   5. so does a jump of the camera, and a small move does not;
//   6. world_regions_ready, the same for all of the regions drawn: 1, 2, 3 and a restore as above, its counts, and no camera in it.
//   7. world_view_covered holds for the frame it was said in, and no longer.

static int view_ready_test() {
    using namespace game;
    if (!bliss_init()) { std::fprintf(stderr, "view-ready: init failed\n"); return 1; }
    auto fail = [](const std::string& w) { std::fprintf(stderr, "view-ready: FAILED: %s\n", w.c_str()); return 1; };
    scene_new("View");
    scene_finish();
    g_engine.reset_sim();
    bliss_set_viewport(1280, 720, 1);
    auto frame = [](int in) { bliss_frame(16.0); if (bliss_view_asked()) bliss_view_judge_set(in); };
    // asks each frame, the page saying `in` after it; the frames until it is true, or -1
    auto until = [&](int in) { for (int k = 0; k < 10; ++k) { if (world_view_ready()) return k; frame(in); } return -1; };
    // 1. a shell that does not judge
    if (!world_view_ready()) return fail("a shell that does not judge: not ready");
    // 2. a page that does
    bliss_view_judged(1);
    if (int k = until(1); k != 3) return fail("three good frames: true after " + std::to_string(k));
    frame(0);
    if (world_view_ready()) return fail("the last frame missed something, still ready");
    if (until(0) >= 0) return fail("never a good frame, ready");
    if (until(1) != 3) return fail("good again: not after three");
    // 3. nobody asks
    for (int k = 0; k < 12; ++k) frame(1);
    if (bliss_view_asked()) return fail("still judged with nobody asking");
    if (world_view_ready()) return fail("an ask after a pause was answered from before it");
    if (until(1) < 0) return fail("after a pause: never ready");
    // 4. other worlds
    scene_new("View2");
    scene_finish();
    if (world_view_ready()) return fail("a new scene, answered from the old one");
    if (until(1) < 0) return fail("a new scene: never ready");
    world_scene_go(world_scene_id(0));
    if (world_view_ready()) return fail("a scene load waits, ready");
    bliss_scene_request_clear();
    if (world_view_ready()) return fail("a scene load in flight, ready");
    bliss_scene_requests_settled();
    if (until(1) < 0) return fail("the request settled: never ready");
    const int len = bliss_snapshot_write();
    if (len <= 0) return fail("no snapshot");
    const std::vector<unsigned char> snap(g_bsav, g_bsav + len);
    world_snapshot_restore(snap.data(), len);
    if (world_view_ready()) return fail("a restore waits, ready");
    bliss_frame(16.0);
    if (world_snapshot_restore_status() != 1) return fail("the snapshot was refused");
    if (world_view_ready()) return fail("a restored world, answered from the one before");
    if (until(1) < 0) return fail("a restored world: never ready");
    // 5. the camera
    auto look = [](float x, float yaw) { bliss_camera_look_at(x, 0.f, 0.f, yaw, 0.2f, 6.f); bliss_frame(0.0); };
    look(0.f, 0.f);
    if (until(1) < 0) return fail("the camera set: never ready");
    look(0.2f, 0.f);
    if (!world_view_ready()) return fail("a 20 cm move started it over");
    look(30.f, 0.f);
    if (world_view_ready()) return fail("the camera 30 m off, still ready");
    if (until(1) < 0) return fail("the new place: never ready");
    look(30.f, 1.5f);
    if (world_view_ready()) return fail("the camera turned round, still ready");
    // 6. the room
    auto rframe = [](int d, int t) { bliss_frame(16.0); if (bliss_regions_asked()) bliss_regions_judge_set(d >= t, d, t); };
    auto runtil = [&](int d, int t) { for (int k = 0; k < 10; ++k) { if (world_regions_ready(nullptr, nullptr)) return k; rframe(d, t); } return -1; };
    int d = -1, t = -1;
    if (world_regions_ready(&d, &t) || d != 0 || t != 0) return fail("the room at the first ask: ready, or counted already");
    rframe(3, 8);
    if (world_regions_ready(&d, &t) || d != 3 || t != 8) return fail("the room, 3 of 8: " + std::to_string(d) + " of " + std::to_string(t));
    if (runtil(7, 8) >= 0) return fail("the room with one missing: ready");
    if (runtil(8, 8) != 3) return fail("the room in: not after three good frames");
    look(-30.f, 3.f);
    if (!world_regions_ready(nullptr, nullptr)) return fail("the camera turned, and the room started over");
    rframe(7, 8);
    if (world_regions_ready(nullptr, nullptr)) return fail("something more wanted, the room still ready");
    if (runtil(8, 8) < 0) return fail("the room in again: never ready");
    for (int k = 0; k < 12; ++k) rframe(8, 8);
    if (bliss_regions_asked()) return fail("the room still judged with nobody asking");
    if (world_regions_ready(&d, &t) || t != 0) return fail("the room, an ask after a pause answered from before it");
    if (runtil(8, 8) < 0) return fail("the room after a pause: never ready");
    const int world = bliss_view_world();
    world_snapshot_restore(snap.data(), len);
    if (world_regions_ready(nullptr, nullptr)) return fail("a restore waits, the room ready");
    bliss_frame(16.0);
    if (bliss_view_world() == world) return fail("a restored world has the number of the one before");
    if (world_regions_ready(&d, &t) || t != 0) return fail("a restored world, its room answered from the one before");
    if (runtil(8, 8) < 0) return fail("a restored world: the room never ready");
    // 7. the view covered
    bliss_frame(16.0);
    if (bliss_view_covered()) return fail("covered, and nobody said so");
    world_view_covered();
    if (!bliss_view_covered()) return fail("the frame it was said in is not covered");
    bliss_frame(16.0);
    if (bliss_view_covered()) return fail("still covered a frame after it was last said");
    bliss_view_judged(0);
    if (!world_regions_ready(&d, &t) || t != 0) return fail("a shell that does not judge: the room not ready");
    std::printf("view-ready OK: true natively; judged: three good frames, off at a bad one, only while asked; a load, "
                "a restore and a camera jump start it over; the room: the same without the camera, and counted\n");
    return 0;
}
