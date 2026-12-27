// THE E2E FIXTURE GAME — test scaffolding, never part of a shipped engine.
//
// Compiled in only when CMake is configured with -DBLISS_TEST_FIXTURES=ON (the build the
// browser suites run against). The engine itself carries no game, so a suite that needs
// game behaviour — something that moves on a command, a hashed number to edit, an entity
// field to point at a template, a button that changes the scene — gets it from here, the
// way a real game would provide it: self-registered components, a claimed range of game
// command ops, UI events read in the game's own frame.
//
//   TestMover   (hashed)  walks toward a target at `speed`; ops 240 move (a,b,c = target
//                         milli), 241 stop. `moving` and the target are fields so a test can
//                         read them through bliss_comp_get.
//   TestStats   (hashed)  hp / max_hp: plain numbers to edit, undo and round-trip.
//   TestSpawner (hashed)  prefab (an ENTITY field) + count: the prefab-picker fixture.
//   TestFlow    (unique)  reads UI events each frame: "test.go.<scene>", "test.load.<scene>",
//                         "test.unload.<scene>" request scene changes; "test.count" adds one
//                         to the persisted slot "test.count".
//   TestLook    (unique, presentation) MOUSE-LOOK: a left press asks for the pointer lock
//                         (or every frame while `keep_wanting`); sums the "LookX"/"LookY"
//                         axes into look_x/look_y (milli); mirrors `locked`, counts `lost`
//                         and `clicks`; KeyI sets the player's LookX axis to x2 inverted
//                         through the settings path (world_input_set_axis). `frames` counts
//                         its frames, so a test knows it has started before it clicks.
//   rooms       ops 245 / 246: load / unload, ADDITIVELY and from inside a tick, the scene
//               a (0 "hall", 1 "music_room", 2 "attic") — what a co-op game does with rooms,
//               deterministic on every peer (e2e_dropin_game).
//   TestPad     (unique, presentation) A CONTROLS SCREEN AND A PAD MENU (e2e_gamepad): mirrors
//               the "Fwd" action's value, sums the "LookY" axis, the right trigger's travel and
//               "Prev" presses; KeyT sets the player's stick tuning (left deadzone 0.5; right
//               look x2, invert Y), KeyY the triggers' (deadzone 0.1, press 0.3), KeyB rebinds
//               "Use" to PadX (world_input_bind_code), KeyN resets the controls. While `menu`,
//               the UI holds the controller and world_ui_nav_drive runs over the whole UI:
//               `focused` is its answer, `accepted` the node focused when Accept was pressed,
//               `clicks` the "test.count" click events read right after (the menu's buttons).
//   TestSave    (unique, presentation) A SAVE-AND-QUIT SCREEN (e2e_saves): KeyS saves the world
//               to "slot1" (labelled "Chapter <n>"), KeyA to "autosave", KeyL loads "slot1"
//               (world_save_load_world), KeyE exports "slot1" as "my_save.bsave", KeyI imports a
//               file into "slot2", KeyU sets the player's UI scale to 1.5, KeyO back to 1.
//               `saves` counts KeyS presses.
//   TestCarry   (unique, hashed) FIRST-PERSON CARRYING (mm/integration): under the pointer lock
//               the "LookX"/"LookY" axes aim a hand (op 247 sends the look, milli); KeyG grabs the
//               rigid body the look ray hits (op 248, world_rb_hold), KeyR lets go (249); the
//               hand moves every tick (world_rb_hold_move). A frame hook puts the camera at the
//               eye along the look. Needs project.json "physics_model": "advanced".
//   avatars     a peer hook (drop-in multiplayer): when slot N joins, an object "Avatar N"
//               carrying a TestMover appears at (N*10, 0, 0); when it leaves, it goes. Made
//               inside the tick, so the e2e can check every peer made the same one. It is a
//               RegionOccupant (it keeps the room it stands in awake) and has ears (an
//               AudioListener, switched on only on its own peer: TestEars).
//   portals     op 250 (mm/room-audio-coop): `entity` goes through the Portal `a`, carrying `b`
//               (-1 none) — a portal teleport as a GAME command (e2e_regions_coop). The engine's
//               own command (world_cmd_portal) is the other road.
//   TestPet     (hashed) a PET that follows its Follower leader (a cat, a companion):
//               pads after it on the floor plane at `speed` until `stop` away, integer milli maths
//               only, so every peer and every late joiner has the cat in the same place. The engine
//               brings it through doors with its leader (Follower).
//   TestNames   (hashed) PRESENTATION NAMES BESIDE SIM NAMES: every frame it plays a clip and
//               swaps a material under a name only this peer uses; every `every` ticks the sim
//               interns a new name into `tag`, a hashed string field. The tick hashes stay equal
//               only while presentation names never take sim indices (e2e_present_strings).
//   page hook   (e2e_web_robust) hidden: a single-player sim held; shown: let go; save now: autosave.sav
//               in the file store; every event appended to the persisted slot "test.page".
//   TestEars    (unique, presentation) each peer hears from ITS OWN avatar: every frame, the
//               AudioListener of "Avatar N" is on only where N is this peer's slot (a scene's
//               "Avatar 0" is the host's, or a solo game's).
#include "../../../game/game_registry.h"
#include "../../../game/world_api.h"
#include "../../../game/player.h"
#include "../../../game/game_actions.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

using bliss::ComponentTypeDef;
using bliss::FieldDef;
using bliss::i32;
using bliss::u32;
using bliss::u64;

namespace {

// ---- TestMover ------------------------------------------------------------------
struct MoverState { i32 speed = 20000, moving = 0, target_x = 0, target_y = 0, target_z = 0; };
const FieldDef MOVER_FIELDS[] = {
    { "speed", 20000, 0, 1000000, 1000 },
    { "moving", 0, 0, 1000, 1000 },
    { "target_x", 0, 0, 0, 0 },
    { "target_y", 0, 0, 0, 0 },
    { "target_z", 0, 0, 0, 0 },
};
int g_mover = -1;

long long isqrt64(long long v) {
    if (v <= 0) return 0;
    long long r = (long long)__builtin_sqrt((double)v);   // a guess; corrected exactly below
    while (r * r > v) --r;
    while ((r + 1) * (r + 1) <= v) ++r;
    return r;
}

void mover_tick(i32 e, void* st, u64) {
    auto* m = static_cast<MoverState*>(st);
    if (m->moving < 500) return;
    const int hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 10;
    const long long step = m->speed / hz;                       // milli units this tick
    const long long px = game::world_get_pos_milli(e, 0), py = game::world_get_pos_milli(e, 1),
                    pz = game::world_get_pos_milli(e, 2);
    const long long dx = m->target_x - px, dy = m->target_y - py, dz = m->target_z - pz;
    const long long len = isqrt64(dx * dx + dy * dy + dz * dz);
    if (len <= step || len == 0) {
        game::world_set_pos_milli(e, m->target_x, m->target_y, m->target_z);
        m->moving = 0;
        return;
    }
    game::world_set_pos_milli(e, int(px + dx * step / len), int(py + dy * step / len),
                              int(pz + dz * step / len));
}

void mover_cmd(int op, int entity, int a, int b, int c, int, int, int, int) {
    if (g_mover < 0 || entity < 0) return;
    auto* m = static_cast<MoverState*>(game::W_comps().state(u32(g_mover), entity));
    if (!m) return;
    if (op == 240) { m->target_x = a; m->target_y = b; m->target_z = c; m->moving = 1000; }
    else if (op == 241) m->moving = 0;
}

// ---- rooms: additive loads asked from inside a tick ----------------------------------
const char* const ROOMS[] = { "hall", "music_room", "attic" };
void room_cmd(int op, int, int a, int, int, int, int, int, int) {
    if (a < 0 || a > 2) return;
    if (op == 245) game::world_scene_load(ROOMS[a]);
    else game::world_scene_unload(ROOMS[a]);
}

// ---- portals: through a door as a game command ------------------------------------------
void portal_cmd(int op, int entity, int a, int b, int, int, int, int, int) {
    if (op != 250 || entity < 0) return;
    const int carried[1] = { b };
    game::world_portal_traverse(entity, a, b >= 0 ? carried : nullptr, b >= 0 ? 1 : 0);
}

// ---- TestPet: a cat that follows its leader -------------------------------------------------
struct PetState { i32 speed = 2000, stop = 1200, steps = 0; };
const FieldDef PET_FIELDS[] = {
    { "speed", 2000, 0, 100000, 100 }, { "stop", 1200, 0, 100000, 100 }, { "steps", 0, 0, 2000000000, 1 },
};
void pet_tick(i32 e, void* st, u64) {
    auto* p = static_cast<PetState*>(st);
    const int lead = game::world_follower_leader(e);
    if (lead < 0) return;
    const long long dx = game::world_get_world_pos_milli(lead, 0) - game::world_get_world_pos_milli(e, 0);
    const long long dz = game::world_get_world_pos_milli(lead, 2) - game::world_get_world_pos_milli(e, 2);
    const long long len = isqrt64(dx * dx + dz * dz);
    const int hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 10;
    const long long step = p->speed / hz;
    if (len <= p->stop || len == 0) return;
    const long long go = len - p->stop < step ? len - p->stop : step;
    game::world_set_world_pos_milli(e, int(game::world_get_world_pos_milli(e, 0) + dx * go / len),
                                    game::world_get_world_pos_milli(e, 1),
                                    int(game::world_get_world_pos_milli(e, 2) + dz * go / len));
    p->steps += 1;
}

// ---- TestNames: per-peer presentation names beside hashed sim names (2026-11-28) ---------
// Every frame, on its own peer only, it plays an animation clip and swaps a material under a
// name no other peer uses ("clip <slot> <frame>"). Every `every` ticks the SIM names something:
// `tag` (a hashed FIELD_STRING) becomes "sim name <n>", a string no table holds yet. The
// presentation names must never take a sim string index, or `tag` would hold a different
// number on each peer and the tick hashes would part (e2e_present_strings).
struct NamesState { i32 tag = 0, every = 10, count = 0; };
const FieldDef NAMES_FIELDS[] = {
    { "tag", 0, 0, 0, 0, bliss::FIELD_STRING }, { "every", 10, 1, 1000, 1 },
    { "count", 0, 0, 2000000000, 1 },
};
int g_names_frames = 0;                                 // this peer's frames: presentation, never hashed
void names_tick(i32, void* st, u64 tick) {
    auto* s = static_cast<NamesState*>(st);
    if (s->every <= 0 || tick % u64(s->every) != 0) return;
    char nm[32];
    std::snprintf(nm, sizeof(nm), "sim name %d", s->count);
    s->tag = i32(game::W_table().add_str(nm));          // the sim's own new string, from a tick
    s->count += 1;
}
void names_frame(i32 e, void*, float) {
    char nm[48];
    const int me = game::world_net_local_slot();
    std::snprintf(nm, sizeof(nm), "clip %d %d", me, g_names_frames);
    game::world_anim_play(e, nm);
    std::snprintf(nm, sizeof(nm), "mat %d %d", me, g_names_frames);
    game::world_mesh_material(e, nm);
    g_names_frames += 1;
}

// ---- TestEars: each peer listens from its own avatar ------------------------------------
struct EarsState { i32 enabled = 1000; };
const FieldDef EARS_FIELDS[] = { { "enabled", 1000, 0, 1000, 1000 } };
int g_listener_t = -1;
void ears_frame(i32, void* st, float) {
    if (static_cast<EarsState*>(st)->enabled < 500 || g_listener_t < 0) return;
    auto& ents = game::W_entities();
    const int me = game::world_net_local_slot();
    for (bliss::u32 e = 0; e < ents.high_index(); ++e) {
        if (!ents.alive(i32(e)) || !game::W_comps().has(u32(g_listener_t), i32(e))) continue;
        const char* nm = game::W_table().get_str(ents.name_idx(i32(e)));
        if (std::strncmp(nm, "Avatar ", 7)) continue;
        const i32 want = std::atoi(nm + 7) == me ? 1000 : 0;
        if (game::W_comps().get_field(u32(g_listener_t), i32(e), 0) != want)
            game::W_comps().set_field(u32(g_listener_t), i32(e), 0, want);
    }
}

// ---- TestStats / TestSpawner -------------------------------------------------------
struct StatsState { i32 hp = 30000, max_hp = 30000; };
const FieldDef STATS_FIELDS[] = {
    { "hp", 30000, 0, 1000000, 1000 },
    { "max_hp", 30000, 0, 1000000, 1000 },
};
struct SpawnerState { i32 prefab = -1, count = 0; };
const FieldDef SPAWNER_FIELDS[] = {
    { "prefab", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "count", 0, 0, 64000, 1000 },
};

// ---- TestFlow ----------------------------------------------------------------------
struct FlowState { i32 enabled = 1000; };
const FieldDef FLOW_FIELDS[] = { { "enabled", 1000, 0, 1000, 1000 } };

void flow_frame(i32, void* st, float) {
    if (static_cast<FlowState*>(st)->enabled < 500) return;
    char ev[96];
    for (int guard = 0; guard < 16 && game::world_ui_poll_event(ev, sizeof(ev)) > 0; ++guard) {
        if (!std::strncmp(ev, "test.go.", 8)) game::world_scene_go(ev + 8);
        else if (!std::strncmp(ev, "test.load.", 10)) game::world_scene_load(ev + 10);
        else if (!std::strncmp(ev, "test.unload.", 12)) game::world_scene_unload(ev + 12);
        else if (!std::strcmp(ev, "test.count")) {
            char buf[32] = {};
            game::world_persist_get("test.count", buf, sizeof(buf));
            std::snprintf(buf, sizeof(buf), "%d", std::atoi(buf) + 1);
            game::world_persist_set("test.count", buf);
        }
    }
}

// ---- TestLook -------------------------------------------------------------------
struct LookState {
    i32 enabled = 1000, keep_wanting = 0, look_x = 0, look_y = 0, locked = 0, lost = 0, clicks = 0, frames = 0;
    float fx = 0.f, fy = 0.f;          // runtime: the sums, unrounded
    bool key_i = false;
};
const FieldDef LOOK_FIELDS[] = {
    { "enabled", 1000, 0, 1000, 1000 }, { "keep_wanting", 0, 0, 1000, 1000 },
    { "look_x", 0, -2000000000, 2000000000, 1000 }, { "look_y", 0, -2000000000, 2000000000, 1000 },
    { "locked", 0, 0, 1000, 1000 }, { "lost", 0, 0, 2000000000, 1000 }, { "clicks", 0, 0, 2000000000, 1000 },
    { "frames", 0, 0, 2000000000, 1000 },
};

void look_frame(i32, void* st, float) {
    auto* l = static_cast<LookState*>(st);
    if (l->enabled < 500) return;
    l->frames += 1000;
    bliss::InputSystem* in = game::player_input();
    if (in && in->button_pressed(0)) { l->clicks += 1000; game::world_pointer_lock(true); }
    if (l->keep_wanting >= 500) game::world_pointer_lock(true);
    l->fx += game::world_input_axis("LookX");
    l->fy += game::world_input_axis("LookY");
    l->look_x = i32(l->fx * 1000.f);
    l->look_y = i32(l->fy * 1000.f);
    l->locked = game::world_pointer_locked() ? 1000 : 0;
    if (game::world_pointer_lock_lost()) l->lost += 1000;
    const bool ki = in && in->code_held(bliss::input_hash("KeyI"));
    if (ki && !l->key_i)
        for (int i = 0; i < game::world_input_action_count(); ++i)
            if (!std::strcmp(game::world_input_action_name(i), "LookX") && game::world_input_action_is_axis(i))
                game::world_input_set_axis(i, 2.f, true);
    l->key_i = ki;
}

// ---- TestPad (mm/input-gamepad: a controls screen and a pad-driven menu) -----------------
struct PadState {
    i32 enabled = 1000, menu = 0, focused = -1, accepted = -1, fwd = 0, look_y = 0, throttle = 0, prev = 0, frames = 0, clicks = 0;
    float fy = 0.f;
    bool menu_was = false, kt = false, ky = false, kb = false, kn = false;
};
const FieldDef PAD_FIELDS[] = {
    { "enabled", 1000, 0, 1000, 1000 }, { "menu", 0, 0, 1000, 1000 },
    { "focused", -1, -1, 2000000000, 1 }, { "accepted", -1, -1, 2000000000, 1 },
    { "fwd", 0, -2000000000, 2000000000, 1000 }, { "look_y", 0, -2000000000, 2000000000, 1000 },
    { "throttle", 0, 0, 1000, 1000 }, { "prev", 0, 0, 2000000000, 1000 }, { "frames", 0, 0, 2000000000, 1000 },
    { "clicks", 0, 0, 2000000000, 1000 },
};
int action_index(const char* name) {
    for (int i = 0; i < game::world_input_action_count(); ++i)
        if (!std::strcmp(game::world_input_action_name(i), name)) return i;
    return -1;
}
void pad_frame(i32, void* st, float) {
    auto* p = static_cast<PadState*>(st);
    if (p->enabled < 500) return;
    p->frames += 1000;
    bliss::InputSystem* in = game::player_input();
    if (!in) return;
    const unsigned short fwd = game::game_action_id("Fwd"), prev = game::game_action_id("Prev");
    p->fwd = fwd != 0xFFFF ? i32(in->value(fwd) * 1000.f) : 0;
    p->fy += game::world_input_axis("LookY");
    p->look_y = i32(p->fy * 1000.f);
    p->throttle = i32(game::world_input_trigger(1) * 1000.f);
    for (unsigned i = 0; i < in->event_count(); ++i)
        if (in->events()[i].action == prev && in->events()[i].type == bliss::EV_PRESSED) p->prev += 1000;
    // the settings screen's keys (an edge each: a held key acts once)
    auto edge = [&](const char* code, bool& was) { const bool now = in->code_held(bliss::input_hash(code)); const bool e = now && !was; was = now; return e; };
    if (edge("KeyT", p->kt)) {
        game::world_input_set_stick_tuning(0, 0.5f, 1.f, 1.f, 1.f, false, false);
        game::world_input_set_stick_tuning(1, 0.2f, 1.f, 1.f, 2.f, false, true);
    }
    if (edge("KeyY", p->ky)) game::world_input_set_trigger_tuning(0.1f, 0.3f);
    if (edge("KeyB", p->kb)) game::world_input_bind_code(action_index("Use"), "PadX");
    if (edge("KeyN", p->kn)) game::world_input_reset_keys();
    // the menu: the UI holds the controller while it is open
    const bool menu = p->menu >= 500;
    if (menu != p->menu_was) { game::world_nav_set_active(menu); if (!menu) game::world_ui_nav_hover(-1); p->menu_was = menu; }
    if (menu) {
        const bool accept = game::world_nav_pressed(game::NAV_ACCEPT_V);
        const int before = game::world_ui_nav_hovered();
        p->focused = game::world_ui_nav_drive(nullptr, 0, false);
        if (accept && before >= 0) p->accepted = before;
        // the click the driver just made: read it NOW, in this frame (a shell drains what the
        // game leaves): the menu's buttons say "test.count"
        char ev[64];
        for (int guard = 0; guard < 16 && game::world_ui_poll_event(ev, sizeof(ev)) > 0; ++guard)
            if (!std::strcmp(ev, "test.count")) p->clicks += 1000;
    } else p->focused = -1;
}

// ---- TestSave (mm/durable-saves: a save-and-quit screen) ---------------------------------
struct SaveScreenState { i32 enabled = 1000, saves = 0; bool k[8] = {}; };
const FieldDef SAVESCREEN_FIELDS[] = { { "enabled", 1000, 0, 1000, 1000 }, { "saves", 0, 0, 2000000000, 1 } };
void save_screen_frame(i32, void* st, float) {
    auto* s = static_cast<SaveScreenState*>(st);
    if (s->enabled < 500) return;
    bliss::InputSystem* in = game::player_input();
    if (!in) return;
    static const char* const KEYS[8] = { "KeyS", "KeyA", "KeyL", "KeyE", "KeyI", "KeyU", "KeyO", "KeyD" };
    for (int i = 0; i < 8; ++i) {
        const bool now = in->code_held(bliss::input_hash(KEYS[i]));
        const bool edge = now && !s->k[i];
        s->k[i] = now;
        if (!edge) continue;
        char label[48];
        switch (i) {
        case 0: ++s->saves; std::snprintf(label, sizeof(label), "Chapter %d", s->saves); game::world_save_world("slot1", label); break;
        case 1: game::world_save_world("autosave", "Autosave"); break;
        case 2: game::world_save_load_world("slot1"); break;
        case 3: game::world_save_export("slot1", "my_save"); break;
        case 4: game::world_save_import("slot2"); break;
        case 5: game::world_ui_set_scale(1.5f); break;
        case 6: game::world_ui_set_scale(1.f); break;
        case 7: game::world_save_delete("slot2"); break;
        }
    }
}

// ---- TestCarry (mm/integration: pointer-lock look x a held rigid body) ------------
// What a first-person carrying game does, split the way the house rules demand:
//   on_frame (PRESENTATION): while the pointer is locked, sums the "LookX"/"LookY" axes into a
//     yaw/pitch (degrees), points the camera along them from the object's position (the eye),
//     and SENDS the look direction as a game command (milli ints): op 247. KeyG asks to grab
//     (op 248), KeyR to let go (op 249). It writes no component state.
//   commands + on_tick (SIMULATION, hashed): the stored direction puts the hand `reach` ahead
//     of the eye; a grab raycasts along it and holds the first rigid body hit
//     (world_rb_hold); every tick the hand moves (world_rb_hold_move). Fixed-point only.
struct CarryState {
    i32 enabled = 1000, reach = 1000, holding = -1, grabs = 0, dir_x = 0, dir_y = 0, dir_z = 1000, looks = 0;
};
const FieldDef CARRY_FIELDS[] = {
    { "enabled", 1000, 0, 1000, 1000 }, { "reach", 1000, 100, 5000, 1000 },
    { "holding", -1, -1, 2000000000, 1 }, { "grabs", 0, 0, 2000000000, 1 },
    { "dir_x", 0, -1000, 1000, 1000 }, { "dir_y", 0, -1000, 1000, 1000 }, { "dir_z", 1000, -1000, 1000, 1000 },
    { "looks", 0, 0, 2000000000, 1 },
};
int g_carry = -1;
// presentation memory (never hashed, never sent): this client's look
float g_carry_yaw = 0.f, g_carry_pitch = 0.f, g_carry_eye[3] = { 0.f, 0.f, 0.f };
int g_carry_sent[3] = { 0, 0, 1000 };
bool g_carry_cam = false, g_carry_kg = false, g_carry_kr = false;

bliss::Vec3fp carry_milli(long long x, long long y, long long z) {
    return { bliss::fp::from_ratio(x, 1000), bliss::fp::from_ratio(y, 1000), bliss::fp::from_ratio(z, 1000) };
}
bliss::Vec3fp carry_eye(i32 e) {
    return carry_milli(game::world_get_world_pos_milli(e, 0), game::world_get_world_pos_milli(e, 1),
                       game::world_get_world_pos_milli(e, 2));
}
bliss::Vec3fp carry_hand(i32 e, const CarryState* c) {
    const bliss::Vec3fp eye = carry_eye(e);
    const long long r = c->reach;   // milli
    return { eye.x + bliss::fp::from_ratio(c->dir_x * r, 1000000), eye.y + bliss::fp::from_ratio(c->dir_y * r, 1000000),
             eye.z + bliss::fp::from_ratio(c->dir_z * r, 1000000) };
}
void carry_cmd(int op, int e, int a, int b, int c, int, int, int, int) {
    if (g_carry < 0 || e < 0 || !game::W_comps().has(u32(g_carry), e)) return;
    auto* s = static_cast<CarryState*>(game::W_comps().state(u32(g_carry), e));
    if (op == 247) { s->dir_x = a; s->dir_y = b; s->dir_z = c; s->looks += 1; return; }
    if (op == 249) { if (s->holding >= 0) game::world_rb_release(s->holding); s->holding = -1; return; }
    if (op != 248 || s->holding >= 0) return;
    // the look direction, normalised in fp (the command carries milli of a unit vector)
    const long long len = isqrt64((long long)s->dir_x * s->dir_x + (long long)s->dir_y * s->dir_y + (long long)s->dir_z * s->dir_z);
    if (len <= 0) return;
    const bliss::Vec3fp dir = { bliss::fp::from_ratio(s->dir_x, len), bliss::fp::from_ratio(s->dir_y, len),
                                bliss::fp::from_ratio(s->dir_z, len) };
    game::WorldPhysHit hit;
    if (!game::world_phys_raycast(carry_eye(e), dir, bliss::fp::from_int(4), ~0u, &hit) || hit.body < 0) return;
    game::WorldHold h; h.rotate = false;
    if (game::world_rb_hold(hit.body, hit.point, carry_hand(e, s), nullptr, h)) { s->holding = hit.body; s->grabs += 1; }
}
void carry_tick(i32 e, void* st, u64) {
    auto* s = static_cast<CarryState*>(st);
    if (s->enabled < 500 || s->holding < 0) return;
    if (!game::world_rb_held(s->holding)) { s->holding = -1; return; }
    game::world_rb_hold_move(s->holding, carry_hand(e, s), nullptr);
}
void carry_frame(i32 e, void* st, float) {
    const auto* s = static_cast<const CarryState*>(st);
    if (s->enabled < 500) return;
    g_carry_eye[0] = game::world_get_world_pos_milli(e, 0) / 1000.f;
    g_carry_eye[1] = game::world_get_world_pos_milli(e, 1) / 1000.f;
    g_carry_eye[2] = game::world_get_world_pos_milli(e, 2) / 1000.f;
    g_carry_cam = true;
    if (game::world_pointer_locked()) {
        g_carry_yaw += game::world_input_axis("LookX");
        g_carry_pitch += game::world_input_axis("LookY");
        if (g_carry_pitch > 80.f) g_carry_pitch = 80.f;
        if (g_carry_pitch < -80.f) g_carry_pitch = -80.f;
    }
    const float ry = g_carry_yaw * 0.017453292f, rp = g_carry_pitch * 0.017453292f;
    // the player camera's own convention (game/player.cpp camera_basis): yaw 0 looks down +Z,
    // positive pitch looks down
    const int d[3] = { int(1000.f * __builtin_cosf(rp) * __builtin_sinf(ry)), int(-1000.f * __builtin_sinf(rp)),
                       int(1000.f * __builtin_cosf(rp) * __builtin_cosf(ry)) };
    if (d[0] != g_carry_sent[0] || d[1] != g_carry_sent[1] || d[2] != g_carry_sent[2]) {
        game::world_cmd_game(247, e, d[0], d[1], d[2], 0);
        g_carry_sent[0] = d[0]; g_carry_sent[1] = d[1]; g_carry_sent[2] = d[2];
    }
    bliss::InputSystem* in = game::player_input();
    const bool kg = in && in->code_held(bliss::input_hash("KeyG"));
    const bool kr = in && in->code_held(bliss::input_hash("KeyR"));
    if (kg && !g_carry_kg) game::world_cmd_game(248, e, 0, 0, 0, 0);
    if (kr && !g_carry_kr) game::world_cmd_game(249, e, 0, 0, 0, 0);
    g_carry_kg = kg; g_carry_kr = kr;
}
// first person: the camera sits at the eye and looks along this client's look
bool carry_camera(double, float) {
    if (!g_carry_cam || game::player_authoring()) return false;
    const float ry = g_carry_yaw * 0.017453292f, rp = g_carry_pitch * 0.017453292f, k = 0.05f;
    const float f[3] = { __builtin_cosf(rp) * __builtin_sinf(ry), -__builtin_sinf(rp), __builtin_cosf(rp) * __builtin_cosf(ry) };
    game::player_camera_look_at(g_carry_eye[0] + f[0] * k, g_carry_eye[1] + f[1] * k, g_carry_eye[2] + f[2] * k, ry, rp, k);
    game::player_camera_apply();
    return true;
}

void fixture_register(bliss::ComponentSystem& cs) {
    ComponentTypeDef d{};
    d.name = "TestMover"; d.fields = MOVER_FIELDS; d.field_count = 5;
    d.state_size = sizeof(MoverState); d.capacity = 256; d.sim_hashed = true;
    d.on_tick = mover_tick;
    g_mover = cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "TestStats"; d.fields = STATS_FIELDS; d.field_count = 2;
    d.state_size = sizeof(StatsState); d.capacity = 256; d.sim_hashed = true;
    cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "TestSpawner"; d.fields = SPAWNER_FIELDS; d.field_count = 2;
    d.state_size = sizeof(SpawnerState); d.capacity = 64; d.sim_hashed = true;
    cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "TestFlow"; d.fields = FLOW_FIELDS; d.field_count = 1;
    d.state_size = sizeof(FlowState); d.capacity = 4; d.unique_per_scene = true;
    d.on_frame = flow_frame;
    cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "TestLook"; d.fields = LOOK_FIELDS; d.field_count = 8;
    d.state_size = sizeof(LookState); d.capacity = 4; d.unique_per_scene = true;
    d.on_frame = look_frame;
    cs.register_type(d);

    game::game_register_cmd_range(240, 244, &mover_cmd);
    game::game_register_cmd_range(245, 246, &room_cmd);

    d = ComponentTypeDef{};
    d.name = "TestPad"; d.fields = PAD_FIELDS; d.field_count = 10;
    d.state_size = sizeof(PadState); d.capacity = 4; d.unique_per_scene = true;
    d.on_frame = pad_frame;
    cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "TestSave"; d.fields = SAVESCREEN_FIELDS; d.field_count = 2;
    d.state_size = sizeof(SaveScreenState); d.capacity = 4; d.unique_per_scene = true;
    d.on_frame = save_screen_frame;
    cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "TestCarry"; d.fields = CARRY_FIELDS; d.field_count = 8;
    d.state_size = sizeof(CarryState); d.capacity = 4; d.unique_per_scene = true; d.sim_hashed = true;
    d.on_tick = carry_tick;
    d.on_frame = carry_frame;
    g_carry = cs.register_type(d);
    game::game_register_cmd_range(247, 249, &carry_cmd);
    game::player_register_frame_hook(&carry_camera);
    game::game_register_cmd_range(250, 250, &portal_cmd);

    d = ComponentTypeDef{};
    d.name = "TestEars"; d.fields = EARS_FIELDS; d.field_count = 1;
    d.state_size = sizeof(EarsState); d.capacity = 4; d.unique_per_scene = true;
    d.on_frame = ears_frame;
    cs.register_type(d);
    g_listener_t = cs.find_type("AudioListener");

    d = ComponentTypeDef{};
    d.name = "TestPet"; d.fields = PET_FIELDS; d.field_count = 3;
    d.state_size = sizeof(PetState); d.capacity = 8; d.sim_hashed = true;
    d.on_tick = pet_tick;
    cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "TestNames"; d.fields = NAMES_FIELDS; d.field_count = 3;
    d.state_size = sizeof(NamesState); d.capacity = 4; d.sim_hashed = true;
    d.on_tick = names_tick;
    d.on_frame = names_frame;
    cs.register_type(d);
}

// ---- avatars: what a drop-in game does when a peer joins or leaves -------------------
int find_named(const char* nm) {
    auto& ents = game::W_entities();
    for (bliss::u32 e = 0; e < ents.high_index(); ++e)
        if (ents.alive(i32(e)) && !std::strcmp(game::W_table().get_str(ents.name_idx(i32(e))), nm)) return int(e);
    return -1;
}
void fixture_peer(int slot, bool joined, unsigned long long) {
    char nm[24];
    std::snprintf(nm, sizeof(nm), "Avatar %d", slot);
    if (!joined) { const int e = find_named(nm); if (e >= 0) game::world_destroy_object(e); return; }
    auto& ents = game::W_entities();
    const i32 e = ents.create(bliss::EntityPool::ROOT);
    ents.set_name_idx(e, game::W_table().add_str(nm));
    if (g_mover >= 0) game::W_comps().attach(u32(g_mover), e);
    game::world_set_pos_milli(e, slot * 10000, 0, 0);
    game::world_region_set_occupant(e, true);          // the room it stands in stays awake
    if (g_listener_t >= 0) {                           // its ears, on only on its own peer (TestEars)
        game::W_comps().attach(u32(g_listener_t), e);
        game::W_comps().set_field(u32(g_listener_t), e, 0, 0);
    }
}

// ---- the page (e2e_web_robust): what a game does when the browser hides or stops it ---------
// Hidden: a single-player game holds its sim (a session keeps running: the shell ticks it behind
// the tab); shown: it lets go of the hold it took (never one a menu took). A save asked for: a file in
// the store. Every event is appended to the persisted slot "test.page" (H, V, S), for the suite to read.
bool g_page_paused = false;
void fixture_page(int ev) {
    char seen[64] = {0};
    game::world_persist_get("test.page", seen, int(sizeof(seen)));
    const size_t n = std::strlen(seen);
    if (n + 1 < sizeof(seen)) { seen[n] = ev == game::PAGE_HIDDEN ? 'H' : ev == game::PAGE_VISIBLE ? 'V' : 'S'; seen[n + 1] = 0; }
    game::world_persist_set("test.page", seen);
    if (ev == game::PAGE_HIDDEN && !game::world_net_active() && !game::world_sim_paused()) {
        game::world_set_sim_paused(true); g_page_paused = true;
    } else if (ev == game::PAGE_VISIBLE && g_page_paused) {
        game::world_set_sim_paused(false); g_page_paused = false;
    } else if (ev == game::PAGE_SAVE_ASKED) {
        static const unsigned char save[] = "fixture autosave";
        // (a test asks for another answer through the persisted slot "test.page.answer")
        char want[16] = {0};
        game::world_persist_get("test.page.answer", want, int(sizeof(want)));
        if (!std::strcmp(want, "refuse")) { game::world_page_saved(false, "The fixture is busy."); return; }
        if (!std::strcmp(want, "none")) { game::world_page_nothing_to_save(); return; }
        game::world_file_write("autosave.sav", save, int(sizeof(save) - 1));
        if (std::strcmp(want, "silent")) game::world_page_saved(true);
    }
}

bool _registered = (game::game_register_script(&fixture_register),
                    game::game_register_peer_hook(&fixture_peer),
                    game::game_register_page_hook(&fixture_page), true);

} // namespace
