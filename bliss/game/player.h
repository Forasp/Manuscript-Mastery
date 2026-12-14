// The player layer: input, the view, and who owns the frame (presentation-side C++).
//
// GENERIC. Nothing here knows what a game is. A game takes the frame by registering a
// frame hook (it reads input, sends its commands, places the camera); with no hook owning
// it, the frame belongs to a plain VIEWER — orbit, pan and zoom the camera, click or drag to
// select objects — which is what an editor or a scene browser needs.
// Floats are fine here; anything sim-bound leaves as a command.
#pragma once

#include "../engine/input/input.h"

namespace game {

void player_init(bliss::InputSystem* in);
void player_frame(double now_ms, float dt_sec);   // action dispatch happens first

// A GAME TAKES THE FRAME. A hook registered here runs at the top of player_frame; the first
// one that returns true owns the frame (it has read input, issued its commands and placed the
// camera) and the viewer below does not run. Idempotent; up to 8, in registration order.
using PlayerFrameHook = bool (*)(double now_ms, float dt_sec);
void player_register_frame_hook(PlayerFrameHook fn);
// A hook that placed the camera calls this before returning true, so the view matrix is
// rebuilt for the frame it just decided.
void player_camera_apply();
// LOOK THROUGH AN OBJECT (2026-11-25). The view comes from `entity`'s world transform every
// frame (position = eye; the object's -Z is forward, +Y up) instead of the orbit camera above,
// until -1 or the object goes away. Per CLIENT: each peer chooses its own, nothing is hashed or
// sent, which is how several player cameras in one world each render only on their own client
// (world_camera_for_player / world_local_player). Switching cameras is calling it again.
// Authoring (player_set_authoring) drops it; player_camera_look_at has no visible effect while it
// holds.
void player_camera_follow(int entity);
int  player_camera_followed();   // -1 when none (or the object is gone)
// Look at a world point from a yaw/pitch (radians) and distance: the primitive under every
// camera rule (orbit, chase, top-down).
void player_camera_look_at(float cx, float cy, float cz, float yaw, float pitch, float dist);
// THE CLIP PLANES (world units): near and far. Defaults 1 and 9000, the engine's values before
// they were a setting; a project sets its own in project.json ("camera": {"near", "far"}), and
// game code may change them at run time. Refused (false, nothing changes) unless
// 0.0001 <= near <= 10000 and near * 2 < far <= 1e7. The far plane still grows with an orbit
// camera's distance (x4) so a far view keeps its depth range.
bool  player_set_clip(float near_plane, float far_plane);
float player_camera_near();
float player_camera_far();
// The input system, for a hook that reads actions or raw devices itself.
bliss::InputSystem* player_input();
// Did a registered frame hook own the LAST frame? (The shells read it: a scene a game owns is
// played, not browsed.)
int player_frame_owned();
// WHO THE PLAYER IS. A game registers a function naming its player object (-1 while there is
// none); the first that answers >= 0 wins. Idempotent; up to 8.
using PlayerEntityFn = int (*)();
void player_register_entity_fn(PlayerEntityFn fn);
int  player_entity();
// THE FIRST SCREEN COVERS THE WORLD (a title, a main menu): a game registers a function answering 1 when the screen it
// shows first is opaque over the whole view, so the world behind it need not be ready. The web shell then starts frames
// once the start scene is built, its rooms' first assets are asked for and the fonts are in; the rest of those assets and
// the lighting's pipelines finish behind the cover (shell/game.html bootCover). 0, or no function: the frames wait for
// them, as before. 2: the cover is ON SCREEN now (the shell's loading screen comes down; until then it stays, so the
// world is never seen half-loaded). Asked after the start scene is built (the persisted prefs are in by then), and each
// frame until the cover is up. Up to 4; the largest answer wins.
using BootCoverFn = int (*)();
void player_register_boot_cover_fn(BootCoverFn fn);
int  player_boot_cover();

// ---- play / authoring state (the editor sets these) ----
void player_set_play_mode(int on);
int  player_play_mode();
void player_set_authoring(int on);   // an editor has this scene open
int  player_authoring();
void player_set_mouse_captured(int on);   // pointer-lock state from the shell
int  player_mouse_captured();             // ...as a game reads it
// cursor ray → horizontal plane at plane_y (world floats; 3rd = hit flag)
const float* player_cursor_plane(float px_css, float py_css, float plane_y);

// ---- the view (the renderers read these) ----
void player_set_viewport(float w_css, float h_css, float dpr);
const float* player_vp();      // 16 floats, column-major
const float* player_eye();     // 3 floats
const float* player_camera_basis();   // right(3) up(3) forward(3), world space, unit
float player_camera_fov_y();          // vertical field of view, radians
const float* player_viewport_css();   // {w, h, dpr}
// world → CSS-pixel screen; false if behind the camera
bool player_project_css(float x, float y, float z, float* sx, float* sy);
// overlay state: [0] band-select active, [1..4] band x0 y0 x1 y1 (CSS px)
const float* player_ui_state();

// ---- camera ops (the viewer, an editor's buttons) ----
void player_camera_orbit(float dx_px, float dy_px);
void player_camera_pan(float dx_px, float dy_px);
void player_camera_zoom(float wheel_delta);
void player_camera_focus();      // centre on the selection
void player_camera_reset();
// Look STRAIGHT DOWN at the ground-plane rectangle centred on (cx, cz) with half-extents
// (half_x, half_z), far enough back that all of it fits the viewport.
void player_camera_top_down(float cx, float cz, float half_x, float half_z);
// The same view TURNED about the vertical: screen-up is the ground-plane direction
// (up_x, up_z) instead of -Z. (0, -1) is exactly player_camera_top_down.
void player_camera_top_down_turned(float cx, float cz, float half_x, float half_z,
                                   float up_x, float up_z);

// ---- selection: a set of objects (an editor's, a viewer's) ----
int player_selection_count();
const int* player_selection_list();
unsigned player_selection_version();
void player_select_single(int entity);
void player_select_toggle(int entity);
void player_select_clear();
bool player_is_selected(int entity);

} // namespace game
