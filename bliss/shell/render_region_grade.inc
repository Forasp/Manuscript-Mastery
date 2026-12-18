// ---- A REGION'S GRADE (2026-11-28, docs/lighting.md ▸ A region's grade) ----------------------------
// Included by main.cpp before render_lights.inc. A scene has ONE day: an Atmosphere's keys
// (or the scene's Environment) give the ambient, the fog and the exposure. A region's own Environment
// is ignored while an Atmosphere drives the day, so without this a warm region and a cold one would
// share one light, and a region whose lamps are out would go to black.
//
// A `RegionGrade` on an object in a region (anywhere in its Region's tree, or inside its box) GRADES
// whatever the day gives, while the eye is in that region:
//   * grade_r/g/b and `ambient` multiply the ambient (both halves of the hemisphere);
//   * floor_r/g/b ADD an ambient floor, so the region never goes black, whatever the hour and the lamps;
//   * `exposure` multiplies the exposure (a dark place seen with adapted eyes);
//   * fog_r/g/b and fog_density replace the fog when fog_density >= 0 (-1: the day's fog).
// It is presentation, like every light: not hashed, never on the wire, and nothing the sim decides
// may read it. The advanced model reads it (the simple model has no ambient to grade). A grade in
// no Region is the scene's: it applies wherever no region's grade does. The eye's region changes at a
// portal (its own fade covers the change), so the grade switches, it does not blend.
struct RegionGradeState {
    i32 on = 1000;
    i32 grade_r = 1000, grade_g = 1000, grade_b = 1000;  // milli: multiplies the ambient's colour
    i32 ambient = 1000;                                // milli: multiplies the ambient's strength
    i32 floor_r = 0, floor_g = 0, floor_b = 0;         // milli: added to the ambient (linear-ish, as ambient_r)
    i32 exposure = 1000;                               // milli: multiplies the exposure
    i32 fog_r = 120, fog_g = 110, fog_b = 100;
    i32 fog_density = -1;                              // milli per metre; -1 keeps the day's fog
};
static const FieldDef REGION_GRADE_FIELDS[] = {
    { "on", 1000, 0, 1000, 1000 },
    { "grade_r", 1000, 0, 4000, 10 }, { "grade_g", 1000, 0, 4000, 10 }, { "grade_b", 1000, 0, 4000, 10 },
    { "ambient", 1000, 0, 8000, 10 },
    { "floor_r", 0, 0, 2000, 5 }, { "floor_g", 0, 0, 2000, 5 }, { "floor_b", 0, 0, 2000, 5 },
    { "exposure", 1000, 50, 8000, 10 },
    { "fog_r", 120, 0, 2000, 10 }, { "fog_g", 110, 0, 2000, 10 }, { "fog_b", 100, 0, 2000, 10 },
    { "fog_density", -1, -1, 1000, 1 },
};
static int T_REGION_GRADE = -1;
static void region_grade_register() {
    ComponentTypeDef md{};
    md.name = "RegionGrade";
    md.was = "RoomMood";                         // (until 2026-12: scenes and saves that say so load)
    md.fields = REGION_GRADE_FIELDS; md.field_count = sizeof(REGION_GRADE_FIELDS) / sizeof(REGION_GRADE_FIELDS[0]);
    md.state_size = sizeof(RegionGradeState);
    md.capacity = 256;
    md.sim_hashed = false;                       // presentation (docs/lighting.md ▸ A region's grade)
    T_REGION_GRADE = g_comps.register_type(md);
}

// the grade in force: the one in the eye's room, else one in no room (the scene's), else none
static i32 g_region_grade_entity = -1;
static const RegionGradeState* region_grade_pick() {
    g_region_grade_entity = -1;
    if (T_REGION_GRADE < 0) return nullptr;
    const u32 T = u32(T_REGION_GRADE), n = g_comps.instance_count(T);
    if (!n) return nullptr;
    const float* eye = game::player_eye();
    const Vec3fp ep = { fp::from_ratio(i32(eye[0] * 1000.f), 1000), fp::from_ratio(i32(eye[1] * 1000.f), 1000),
                        fp::from_ratio(i32(eye[2] * 1000.f), 1000) };
    const i32 here = region_at_point(ep);
    const bool regions = region_gate();
    const RegionGradeState* scene = nullptr;
    i32 scene_e = -1;
    for (u32 i = 0; i < n; ++i) {
        const i32 e = g_comps.instance_entity(T, i);
        if (!g_entities.active_world(e) || (regions && region_frozen(e))) continue;
        const auto* M = static_cast<const RegionGradeState*>(g_comps.instance_state(T, i));
        if (M->on <= 500) continue;
        const i32 r = region_containing(e);
        if (r >= 0 && r == here) { g_region_grade_entity = e; return M; }
        if (r < 0 && !scene) { scene = M; scene_e = e; }
    }
    g_region_grade_entity = scene_e;
    return scene;
}
// grade the environment record (bliss_render_env: 0-2 sky-half ambient, 3-5 ground half, 6-8 fog,
// 9 fog density, 11 exposure)
static void region_grade_apply(float* o) {
    const RegionGradeState* M = region_grade_pick();
    if (!M) return;
    const float t[3] = { float(M->grade_r) / 1000.f, float(M->grade_g) / 1000.f, float(M->grade_b) / 1000.f };
    const float f[3] = { float(M->floor_r) / 1000.f, float(M->floor_g) / 1000.f, float(M->floor_b) / 1000.f };
    const float a = float(M->ambient) / 1000.f;
    for (int c = 0; c < 3; ++c) {
        o[c] = o[c] * t[c] * a + f[c];
        o[3 + c] = o[3 + c] * t[c] * a + f[c];
        o[21 + c] = f[c];              // the floor alone: ambient occlusion never darkens below it
    }
    o[11] *= float(M->exposure) / 1000.f;
    if (M->fog_density >= 0) {
        o[6] = float(M->fog_r) / 1000.f; o[7] = float(M->fog_g) / 1000.f; o[8] = float(M->fog_b) / 1000.f;
        o[9] = float(M->fog_density) / 1000.f;
    }
}
// which RegionGrade graded the last environment (-1 none): for tests and the editor
BLISS_EXPORT int bliss_render_region_grade() { return g_region_grade_entity; }
