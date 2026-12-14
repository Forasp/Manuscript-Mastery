// THE E2E FIXTURE GAME, part two: a camera a test can place (see fixture_game.cpp for what the
// fixture game is). Compiled in only with -DBLISS_TEST_FIXTURES=ON.
//
//   TestCam     (unique, presentation) OWNS THE CAMERA through a frame hook while present and
//               enabled: looks along +Z at the origin from `dist` (milli units) and, when
//               `near` > 0, sets the clip planes (near/far milli) - the camera-near suite's way
//               to put a surface a known distance from the eye.
#include "../../../game/game_registry.h"
#include "../../../game/world_api.h"
#include "../../../game/player.h"

using bliss::ComponentTypeDef;
using bliss::FieldDef;
using bliss::i32;
using bliss::u32;

namespace {

struct CamState { i32 enabled = 1000, dist = 5000, near_m = 0, far_m = 500000; };
const FieldDef CAM_FIELDS[] = {
    { "enabled", 1000, 0, 1000, 1000 }, { "dist", 5000, 1, 100000000, 1 },
    { "near", 0, 0, 10000000, 1 }, { "far", 500000, 0, 100000000, 1 },
};
int g_testcam = -1;

bool testcam_hook(double, float) {
    if (g_testcam < 0 || game::W_comps().instance_count(u32(g_testcam)) == 0) return false;
    const auto* c = static_cast<const CamState*>(game::W_comps().instance_state(u32(g_testcam), 0));
    if (c->enabled < 500) return false;
    if (c->near_m > 0) game::world_camera_set_clip(float(c->near_m) / 1000.f, float(c->far_m) / 1000.f);
    game::player_camera_look_at(0.f, 0.f, 0.f, 0.f, 0.f, float(c->dist) / 1000.f);
    game::player_camera_apply();
    return true;
}

void camera_fixture_register(bliss::ComponentSystem& cs) {
    ComponentTypeDef d{};
    d.name = "TestCam"; d.fields = CAM_FIELDS; d.field_count = 4;
    d.state_size = sizeof(CamState); d.capacity = 2; d.unique_per_scene = true;
    g_testcam = cs.register_type(d);
    game::player_register_frame_hook(&testcam_hook);
}

bool _registered = (game::game_register_script(&camera_fixture_register), true);

} // namespace
