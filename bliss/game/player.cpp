// The player layer (see player.h): input, the view, frame ownership, and the plain viewer
// that runs when no game owns the frame.
#include "player.h"
#include "game_actions.h"
#include "world_api.h"

#include <cmath>
#include <cstring>

using bliss::InputEvent;
using bliss::InputSystem;
using bliss::u32;
using bliss::i32;
using bliss::Transform;

namespace game {

// ---- state ------------------------------------------------------------------
static InputSystem* g_in = nullptr;

struct Camera { float yaw = 0.7f, pitch = 0.42f, dist = 60, tx = 0, ty = 0, tz = 0; };
static Camera g_cam;
static const Camera CAM_DEFAULT;
static float g_vw = 1280, g_vh = 720, g_dpr = 1;   // viewport, CSS px
static float g_vp[16];
static float g_eye[3];
static float g_basis[9];                            // right, up, fwd

static constexpr int MAX_SEL = 4096;
static int g_sel[MAX_SEL];
static int g_sel_count = 0;
static unsigned g_sel_version = 1;

// the viewer's gestures
static bool g_left_down = false, g_banding = false;
static float g_anchor_x = 0, g_anchor_y = 0;

static bool g_play_mode = false, g_authoring = false;

// ---- the projection ---------------------------------------------------------
// The one place the lens is written down: a 50-degree vertical field of view.
static constexpr float PI_F = 3.14159265f;
static constexpr float CAM_FOV_Y_RAD = 50.f * PI_F / 180.f;
// THE CLIP PLANES are the project's (project.json "camera": {"near", "far"}; player_set_clip).
// 1 and 9000 are the engine's long-standing values, so a project that says nothing is unchanged.
// A first-person game in real metres wants a near plane of centimetres: at 1 a rack you stand
// next to is cut away.
static constexpr float CLIP_NEAR_DEFAULT = 1.f, CLIP_FAR_DEFAULT = 9000.f;
static float g_near = CLIP_NEAR_DEFAULT, g_far = CLIP_FAR_DEFAULT;
// the lens IN USE this frame: the followed Camera's where it sets one, else the defaults above
static float g_fov_eff = CAM_FOV_Y_RAD;
static void camera_basis() {
    float cy = std::cos(g_cam.yaw), sy = std::sin(g_cam.yaw);
    float cp = std::cos(g_cam.pitch), sp = std::sin(g_cam.pitch);
    float fwd[3] = { cp * sy, -sp, cp * cy };
    float right[3] = { -cy, 0, sy };                 // fwd × worldUp: no roll
    float up[3] = { right[1]*fwd[2] - right[2]*fwd[1],
                    right[2]*fwd[0] - right[0]*fwd[2],
                    right[0]*fwd[1] - right[1]*fwd[0] };
    std::memcpy(g_basis + 0, right, 12);
    std::memcpy(g_basis + 3, up, 12);
    std::memcpy(g_basis + 6, fwd, 12);
    for (int i = 0; i < 3; ++i) g_eye[i] =
        (i == 0 ? g_cam.tx : i == 1 ? g_cam.ty : g_cam.tz) - fwd[i] * g_cam.dist;
}
// THE CAMERA OBJECT THIS CLIENT LOOKS THROUGH (player_camera_follow), -1 = the player layer's
// own camera above. Read every frame from the object's composed WORLD transform: its position is
// the eye, its rotation turns the object's local axes into the view's (objects face -Z, so the
// view looks down the object's -Z, +Y up). Never authored, never hashed: it is this client's
// choice of what to show.
static int g_follow = -1;
static bool follow_basis() {
    // authoring takes the view back for good: the editor flies its own camera, and a game's
    // request to look through one of its objects does not outlive Play
    if (g_authoring) g_follow = -1;
    if (g_follow < 0 || !W_entities().is_object(g_follow) || !W_entities().alive(g_follow)) return false;
    const Transform& t = W_entities().world(g_follow);
    const float qx = t.rot.x.to_float_presentation_only(), qy = t.rot.y.to_float_presentation_only(),
                qz = t.rot.z.to_float_presentation_only(), qw = t.rot.w.to_float_presentation_only();
    auto rot = [&](float vx, float vy, float vz, float* o) {   // v + 2q x (q x v + w v)
        const float cx = qy * vz - qz * vy + qw * vx, cy = qz * vx - qx * vz + qw * vy, cz = qx * vy - qy * vx + qw * vz;
        o[0] = vx + 2.f * (qy * cz - qz * cy); o[1] = vy + 2.f * (qz * cx - qx * cz); o[2] = vz + 2.f * (qx * cy - qy * cx);
    };
    rot(1, 0, 0, g_basis + 0);       // right
    rot(0, 1, 0, g_basis + 3);       // up
    rot(0, 0, -1, g_basis + 6);      // forward: the object's front
    g_eye[0] = t.pos.x.to_float_presentation_only();
    g_eye[1] = t.pos.y.to_float_presentation_only();
    g_eye[2] = t.pos.z.to_float_presentation_only();
    return true;
}
static void build_vp() {
    if (!follow_basis()) camera_basis();
    const float* r = g_basis, *u = g_basis + 3, *f = g_basis + 6;
    float aspect = g_vw / g_vh;
    // THE LENS: a followed Camera's own fov / near / far where it sets them (0 = inherit)
    float fov = CAM_FOV_Y_RAD, near = g_near, far = g_far;
    float lf = 0.f, ln = 0.f, lfar = 0.f;
    const bool following = player_camera_followed() >= 0;
    if (following && world_camera_lens(g_follow, &lf, &ln, &lfar)) {
        if (lf >= 1.f && lf <= 170.f) fov = lf * PI_F / 180.f;
        if (ln >= 1e-4f) near = ln;
        if (lfar > 0.f) far = lfar;
        if (!(far > near * 2.f)) { near = g_near; far = g_far; }   // a broken pair: the project's
    }
    g_fov_eff = fov;
    float pf = 1.f / std::tan(fov / 2);
    // a far ORBIT view keeps its depth range: the far plane scales with the orbit distance
    if (!following && g_cam.dist * 4.f > far) far = g_cam.dist * 4.f;
    float pa = pf / aspect, pb = pf;
    float pc = (far + near) / (near - far), pd = (2 * far * near) / (near - far);
    float vr[4] = { r[0], r[1], r[2], -(r[0]*g_eye[0] + r[1]*g_eye[1] + r[2]*g_eye[2]) };
    float vu[4] = { u[0], u[1], u[2], -(u[0]*g_eye[0] + u[1]*g_eye[1] + u[2]*g_eye[2]) };
    float vf[4] = { -f[0], -f[1], -f[2], (f[0]*g_eye[0] + f[1]*g_eye[1] + f[2]*g_eye[2]) };
    for (int c = 0; c < 4; ++c) {
        g_vp[c*4 + 0] = pa * vr[c];
        g_vp[c*4 + 1] = pb * vu[c];
        g_vp[c*4 + 2] = pc * vf[c] + pd * (c == 3 ? 1.f : 0.f);
        g_vp[c*4 + 3] = -vf[c];
    }
}
static bool project_css(float x, float y, float z, float* sx, float* sy) {
    float cw = g_vp[0]*x + g_vp[4]*y + g_vp[8]*z  + g_vp[12];
    float ch = g_vp[1]*x + g_vp[5]*y + g_vp[9]*z  + g_vp[13];
    float w  = g_vp[3]*x + g_vp[7]*y + g_vp[11]*z + g_vp[15];
    if (w < 1e-4f) return false;
    *sx = (cw / w * 0.5f + 0.5f) * g_vw;
    *sy = (0.5f - ch / w * 0.5f) * g_vh;
    return true;
}

// ---- selection --------------------------------------------------------------
bool player_is_selected(int e) {
    for (int i = 0; i < g_sel_count; ++i) if (g_sel[i] == e) return true;
    return false;
}
static void sel_add(int e) { if (!player_is_selected(e) && g_sel_count < MAX_SEL) { g_sel[g_sel_count++] = e; ++g_sel_version; } }
static void sel_remove(int e) {
    for (int i = 0; i < g_sel_count; ++i) if (g_sel[i] == e) { g_sel[i] = g_sel[--g_sel_count]; ++g_sel_version; return; }
}
void player_select_single(int e) { g_sel_count = 0; sel_add(e); ++g_sel_version; }
void player_select_toggle(int e) { if (player_is_selected(e)) sel_remove(e); else sel_add(e); }
void player_select_clear() { if (g_sel_count) { g_sel_count = 0; ++g_sel_version; } }
int player_selection_count() { return g_sel_count; }
const int* player_selection_list() { return g_sel; }
unsigned player_selection_version() { return g_sel_version; }

// ---- picking: anything drawn (a mesh or a sprite) -----------------------------
static int g_t_mesh = -2, g_t_sprite = -2;
static bool drawn(int e) {
    if (g_t_mesh == -2) { g_t_mesh = W_comps().find_type("MeshRenderer"); g_t_sprite = W_comps().find_type("SpriteRenderer"); }
    return (g_t_mesh >= 0 && W_comps().state(u32(g_t_mesh), e)) || (g_t_sprite >= 0 && W_comps().state(u32(g_t_sprite), e));
}
static bool screen_of(int e, float* sx, float* sy) {
    return project_css(world_get_world_pos_milli(e, 0) / 1000.f, world_get_world_pos_milli(e, 1) / 1000.f,
                       world_get_world_pos_milli(e, 2) / 1000.f, sx, sy);
}
static int pick_at(float px, float py, float radius) {
    int best = -1; float bd = radius * radius;
    const int hi = int(W_entities().high_index());
    for (int e = 0; e < hi; ++e) {
        if (!W_entities().is_object(e) || !drawn(e)) continue;
        float sx, sy;
        if (!screen_of(e, &sx, &sy)) continue;
        const float d = (sx - px) * (sx - px) + (sy - py) * (sy - py);
        if (d < bd) { bd = d; best = e; }
    }
    return best;
}
static void band_select(float x0, float y0, float x1, float y1, bool additive) {
    if (!additive) player_select_clear();
    const float lx = x0 < x1 ? x0 : x1, hx = x0 < x1 ? x1 : x0, ly = y0 < y1 ? y0 : y1, hy = y0 < y1 ? y1 : y0;
    const int hi = int(W_entities().high_index());
    for (int e = 0; e < hi; ++e) {
        if (!W_entities().is_object(e) || !drawn(e)) continue;
        float sx, sy;
        if (screen_of(e, &sx, &sy) && sx >= lx && sx <= hx && sy >= ly && sy <= hy) sel_add(e);
    }
}

// ---- camera ops -------------------------------------------------------------
void player_camera_orbit(float dx, float dy) {
    g_cam.yaw += dx * 0.006f;
    g_cam.pitch += dy * 0.006f;
    if (g_cam.pitch > 1.5707f) g_cam.pitch = 1.5707f;
    if (g_cam.pitch < -1.5707f) g_cam.pitch = -1.5707f;
}
void player_camera_pan(float dx, float dy) {
    camera_basis();
    const float* r = g_basis, *u = g_basis + 3;
    float k = g_cam.dist / g_vh * 0.9f;
    g_cam.tx -= (r[0]*dx - u[0]*dy) * k;
    g_cam.ty -= (r[1]*dx - u[1]*dy) * k;
    g_cam.tz -= (r[2]*dx - u[2]*dy) * k;
}
void player_camera_zoom(float delta) {
    g_cam.dist *= delta > 0 ? 1.12f : delta < 0 ? 1.f / 1.12f : 1.f;
    if (g_cam.dist < 0.5f) g_cam.dist = 0.5f;
    if (g_cam.dist > 200000.f) g_cam.dist = 200000.f;
}
void player_camera_focus() {
    if (!g_sel_count) return;
    double x = 0, y = 0, z = 0; int n = 0;
    for (int i = 0; i < g_sel_count; ++i) {
        const int e = g_sel[i];
        if (!W_entities().is_object(e)) continue;
        x += world_get_world_pos_milli(e, 0) / 1000.0; y += world_get_world_pos_milli(e, 1) / 1000.0; z += world_get_world_pos_milli(e, 2) / 1000.0; ++n;
    }
    if (n) { g_cam.tx = float(x / n); g_cam.ty = float(y / n); g_cam.tz = float(z / n); }
}
void player_camera_reset() { g_cam = CAM_DEFAULT; }

// Straight down at a ground-plane rectangle. Yaw PI puts screen-right on +X and screen-up on
// -Z (camera_basis derives right from yaw alone); nothing degenerates at pitch PI/2.
void player_camera_top_down(float cx, float cz, float half_x, float half_z) {
    g_cam.yaw = PI_F;
    g_cam.pitch = PI_F * 0.5f;
    g_cam.tx = cx; g_cam.ty = 0; g_cam.tz = cz;
    const float t = std::tan(CAM_FOV_Y_RAD * 0.5f);
    const float aspect = g_vh > 1 ? g_vw / g_vh : 1.f;
    const float dv = half_z / t, dh = half_x / (t * aspect);
    float d = (dv > dh ? dv : dh) * 1.08f;
    if (d < 1.f) d = 1.f;
    g_cam.dist = d;
    build_vp();
}
// At pitch PI/2: right = (-cos yaw, 0, sin yaw), up = (sin yaw, 0, cos yaw); the yaw that puts
// screen-up on (up_x, up_z) is atan2(up_x, up_z).
void player_camera_top_down_turned(float cx, float cz, float half_x, float half_z, float up_x, float up_z) {
    player_camera_top_down(cx, cz, half_x, half_z);
    if (up_x * up_x + up_z * up_z > 1e-12f) { g_cam.yaw = std::atan2(up_x, up_z); build_vp(); }
}
void player_camera_look_at(float cx, float cy, float cz, float yaw, float pitch, float dist) {
    g_cam.tx = cx; g_cam.ty = cy; g_cam.tz = cz;
    g_cam.yaw = yaw; g_cam.pitch = pitch;
    // the eye may come as close to its target as the near plane allows (0.5 at the default
    // near of 1, exactly as before), so a first-person camera can sit at the head
    const float lo = g_near < 0.5f ? g_near : 0.5f;
    g_cam.dist = dist < lo ? lo : dist;
}
bool player_set_clip(float near_plane, float far_plane) {
    // positive, finite, and a far plane worth having: anything else is refused, and the
    // planes in force stay
    if (!(near_plane >= 1e-4f && near_plane <= 1e4f)) return false;
    if (!(far_plane > near_plane * 2.f && far_plane <= 1e7f)) return false;
    g_near = near_plane; g_far = far_plane;
    build_vp();
    return true;
}
float player_camera_near() { return g_near; }
float player_camera_far() { return g_far; }
void player_camera_apply() { build_vp(); }
void player_camera_follow(int entity) { g_follow = entity >= 0 ? entity : -1; build_vp(); }
int  player_camera_followed() {
    if (g_authoring) g_follow = -1;
    return (g_follow >= 0 && W_entities().is_object(g_follow) && W_entities().alive(g_follow)) ? g_follow : -1;
}

// ---- frame ownership --------------------------------------------------------
static PlayerFrameHook g_frame_hooks[8];
static int g_frame_hook_count = 0;
static int g_frame_owned = 0;
int player_frame_owned() { return g_frame_owned; }
void player_register_frame_hook(PlayerFrameHook fn) {
    if (!fn) return;
    for (int i = 0; i < g_frame_hook_count; ++i) if (g_frame_hooks[i] == fn) return;
    if (g_frame_hook_count < 8) g_frame_hooks[g_frame_hook_count++] = fn;
}
static PlayerEntityFn g_entity_fns[8];
static int g_entity_fn_count = 0;
void player_register_entity_fn(PlayerEntityFn fn) {
    if (!fn) return;
    for (int i = 0; i < g_entity_fn_count; ++i) if (g_entity_fns[i] == fn) return;
    if (g_entity_fn_count < 8) g_entity_fns[g_entity_fn_count++] = fn;
}
static BootCoverFn g_cover_fns[4];
static int g_cover_fn_count = 0;
void player_register_boot_cover_fn(BootCoverFn fn) {
    if (!fn) return;
    for (int i = 0; i < g_cover_fn_count; ++i) if (g_cover_fns[i] == fn) return;
    if (g_cover_fn_count < 4) g_cover_fns[g_cover_fn_count++] = fn;
}
int player_boot_cover() {
    int best = 0;
    for (int i = 0; i < g_cover_fn_count; ++i) { const int v = g_cover_fns[i](); if (v > best) best = v; }
    return best;
}
int player_entity() {
    for (int i = 0; i < g_entity_fn_count; ++i) { const int e = g_entity_fns[i](); if (e >= 0) return e; }
    return -1;
}
bliss::InputSystem* player_input() { return g_in; }

// Leaving play (or starting to author) gives the pointer back: a game's request does not
// outlive the game running, or Stop in an editor would leave the viewport locked.
void player_set_play_mode(int on) {
    g_play_mode = on != 0;
    if (g_play_mode) player_select_clear();
    else if (g_in) g_in->pointer_lock_request(false);
}
int  player_play_mode() { return g_play_mode ? 1 : 0; }
void player_set_authoring(int on) {
    g_authoring = on != 0;
    if (g_authoring && g_in) g_in->pointer_lock_request(false);
}
int  player_authoring() { return g_authoring ? 1 : 0; }
// the pointer-lock state lives in the input system (input.h ▸ POINTER LOCK); these are its
// older names, kept for the editor's call
void player_set_mouse_captured(int on) { if (g_in) g_in->feed_pointer_lock(on != 0); }
int  player_mouse_captured() { return (g_in && g_in->pointer_locked()) ? 1 : 0; }

// ---- the frame --------------------------------------------------------------
// A game's hook first; with none owning the frame, the VIEWER: the wheel zooms, a right drag
// orbits, a middle drag (or Shift + right drag) pans, a left click picks the drawn object under
// the cursor (Shift adds or removes it), a left drag selects everything inside the band, F
// centres on the selection.
void player_frame(double now_ms, float dt) {
    (void)dt;
    g_frame_owned = 0;
    for (int i = 0; i < g_frame_hook_count; ++i)
        if (g_frame_hooks[i](now_ms, dt)) { g_frame_owned = 1; return; }
    if (!g_in) { build_vp(); return; }

    static const u32 SHIFT_L = bliss::input_hash("ShiftLeft"), SHIFT_R = bliss::input_hash("ShiftRight"), KEY_F = bliss::input_hash("KeyF");
    const bool shift = g_in->code_held(SHIFT_L) || g_in->code_held(SHIFT_R);
    const float dx = g_in->cursor_dx(), dy = g_in->cursor_dy();
    if (g_in->wheel() != 0.f) player_camera_zoom(g_in->wheel());
    if (g_in->button_down(2) && (dx != 0.f || dy != 0.f)) { if (shift) player_camera_pan(dx, dy); else player_camera_orbit(dx, dy); }
    if (g_in->button_down(1) && (dx != 0.f || dy != 0.f)) player_camera_pan(dx, dy);
    static bool f_was = false;
    const bool f = g_in->code_held(KEY_F);
    if (f && !f_was) player_camera_focus();
    f_was = f;

    const float cx = g_in->cursor_x(), cy = g_in->cursor_y();
    if (g_in->button_pressed(0)) { g_left_down = true; g_banding = false; g_anchor_x = cx; g_anchor_y = cy; }
    if (g_left_down && !g_banding && std::hypot(cx - g_anchor_x, cy - g_anchor_y) > 5.f) g_banding = true;
    if (g_left_down && g_in->button_released(0)) {
        build_vp();
        if (g_banding) band_select(g_anchor_x, g_anchor_y, cx, cy, shift);
        else {
            const int e = pick_at(cx, cy, 24.f);
            if (e < 0) { if (!shift) player_select_clear(); }
            else if (shift) player_select_toggle(e);
            else player_select_single(e);
        }
        g_left_down = g_banding = false;
    }
    build_vp();
}

// ---- for the shells -----------------------------------------------------------
const float* player_cursor_plane(float px, float py, float plane_y) {
    static float out[3];
    float hit[3];
    const bool ok = world_screen_to_plane(px, py, plane_y, hit);
    out[0] = ok ? hit[0] : 0.f; out[1] = ok ? hit[2] : 0.f; out[2] = ok ? 1.f : 0.f;
    return out;
}
void player_set_viewport(float w, float h, float dpr) {
    if (w > 1) g_vw = w;
    if (h > 1) g_vh = h;
    g_dpr = dpr;
}
const float* player_vp() { return g_vp; }
const float* player_eye() { return g_eye; }
const float* player_camera_basis() { return g_basis; }
float player_camera_fov_y() { return g_fov_eff; }   // the lens in use (picking follows the view)
const float* player_viewport_css() { static float v[3]; v[0] = g_vw; v[1] = g_vh; v[2] = g_dpr; return v; }
bool player_project_css(float x, float y, float z, float* sx, float* sy) { return project_css(x, y, z, sx, sy); }
const float* player_ui_state() {
    static float ui[8];
    ui[0] = g_banding ? 1.f : 0.f;
    ui[1] = g_anchor_x; ui[2] = g_anchor_y;
    ui[3] = g_in ? g_in->cursor_x() : 0.f; ui[4] = g_in ? g_in->cursor_y() : 0.f;
    return ui;
}
void player_init(InputSystem* in) { g_in = in; build_vp(); }

} // namespace game
