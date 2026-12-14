// ---- ATTACHING TO A JOINT OR A SOCKET (2026-11-26, docs/animation.md ▸ Attaching) ----------
// Included by main.cpp after render_anim.inc. An `Attach` on an object DRAWS it at a joint or a
// SOCKET_* node of another object's skinned mesh (a creature's mouth, a hand, a lantern hook), or at
// that object's origin, plus an offset in the socket's frame. It carries the drawing; it does
// not move the object: the object's own transform (hashed, simulated, saved) stays wherever the game keeps
// it, and only its drawn instance follows the socket. Attach is presentation like the Animator:
// not hashed, never on the wire, and nothing the sim decides may read the drawn place back.
//
// TWO STEPS, one frame. (1) Here, while the instance list is built: the attached instance is put
// at the target's DRAWN transform (interpolated, its vis_scale) times the socket's BIND pose
// (the shell describes each skinned mesh's sockets and joints once, bliss_render_mesh_socket)
// times the offset. That is the whole of it for a target with no playing Animator, for the simple
// model and WebGL2 (which draw the bind pose), and it is what culling, regions, levels of detail
// and the shadow cache see. (2) The advanced model, after posing the target's joints, moves the
// instance from the bind socket to the POSED one (rhi_lighting.js ▸ attachPose) before it culls
// or draws anything, so the attached object and the socket come from the same palette in the same frame.
// A target that is not drawn this frame (hidden, a dormant room) leaves the object at its own
// transform. The object's children do not follow (attach each one that should).
struct AttachState {
    i32 on = 1000;
    i32 target = -1;            // FIELD_ENTITY: whose mesh it rides (-1: none)
    i32 socket = 0;             // FIELD_STRING: a socket or joint name in the target's mesh ("" = its origin)
    i32 off_x = 0, off_y = 0, off_z = 0;       // milli metres, in the socket's frame (the target's scale applies)
    i32 rot_x = 0, rot_y = 0, rot_z = 0;       // milli degrees, about the socket's X then Y then Z
    // ---- runtime (never authored, never hashed): the resolved socket
    i32 rt_mesh = -1, rt_name = -1, rt_ver = -1, rt_sock = -1;
};
static const FieldDef ATTACH_FIELDS[] = {
    { "on", 1000, 0, 1000, 1000 },
    { "target", -1, 0, 0, 0, FIELD_ENTITY },
    { "socket", 0, 0, 0, 0, FIELD_STRING },
    { "offset_x", 0, -100000, 100000, 10 },
    { "offset_y", 0, -100000, 100000, 10 },
    { "offset_z", 0, -100000, 100000, 10 },
    { "rot_x", 0, -180000, 180000, 1000 },
    { "rot_y", 0, -180000, 180000, 1000 },
    { "rot_z", 0, -180000, 180000, 1000 },
};
static int T_ATTACH = -1;

static void attach_register() {
    ComponentTypeDef at{};
    at.name = "Attach";
    at.fields = ATTACH_FIELDS; at.field_count = sizeof(ATTACH_FIELDS) / sizeof(ATTACH_FIELDS[0]);
    at.state_size = sizeof(AttachState);
    at.capacity = 256;
    at.sim_hashed = false;                       // presentation (docs/animation.md ▸ Attaching)
    T_ATTACH = g_comps.register_type(at);
}

// THE SOCKET TABLE: per skinned mesh (by its asset NAME, which outlives a scene load; table
// indices do not), each socket and joint by name, its index `k` in the shell's own table for that
// mesh (sockets first, then the joints), and its BIND transform in mesh space (position and
// rotation; the shell drops scale). The shell describes a mesh once it has loaded it.
static constexpr u32 SOCKET_NAME_MAX = 64;
struct MeshSocket { char mesh[SOCKET_NAME_MAX]; char name[SOCKET_NAME_MAX]; i32 k; float p[3], q[4]; };
static MeshSocket* g_sockets = nullptr;
static u32 g_socket_n = 0, g_socket_cap = 0;
static i32 g_socket_ver = 0;                     // bumped on any change: attachments re-resolve
BLISS_EXPORT void bliss_render_mesh_sockets_clear(const char* mesh) {
    u32 w = 0;
    for (u32 i = 0; i < g_socket_n; ++i)
        if (mesh && std::strcmp(g_sockets[i].mesh, mesh) != 0) g_sockets[w++] = g_sockets[i];
    g_socket_n = w; ++g_socket_ver;
}
BLISS_EXPORT void bliss_render_mesh_socket(const char* mesh, const char* name, int k, float px, float py, float pz,
                                           float qx, float qy, float qz, float qw) {
    if (!mesh || !mesh[0] || !name || !name[0] || std::strlen(mesh) >= SOCKET_NAME_MAX ||
        std::strlen(name) >= SOCKET_NAME_MAX) return;
    if (g_socket_n == g_socket_cap) {
        const u32 cap = g_socket_cap ? g_socket_cap * 2 : 128;
        auto* nb = static_cast<MeshSocket*>(std::realloc(g_sockets, sizeof(MeshSocket) * cap));
        if (!nb) return;
        g_sockets = nb; g_socket_cap = cap;
    }
    MeshSocket& s = g_sockets[g_socket_n++];
    std::memcpy(s.mesh, mesh, std::strlen(mesh) + 1); std::memcpy(s.name, name, std::strlen(name) + 1); s.k = k;
    s.p[0] = px; s.p[1] = py; s.p[2] = pz;
    const float l = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
    const float il = l > 0.f ? 1.f / l : 0.f;
    s.q[0] = l > 0.f ? qx * il : 0.f; s.q[1] = qy * il; s.q[2] = qz * il; s.q[3] = l > 0.f ? qw * il : 1.f;
    ++g_socket_ver;
}
BLISS_EXPORT int bliss_render_mesh_socket_count() { return int(g_socket_n); }

static void aq_mul(const float* a, const float* b, float* o) {          // o = a b (x y z w)
    const float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    const float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    const float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    const float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    o[0] = x; o[1] = y; o[2] = z; o[3] = w;
}
static void aq_rot(const float* q, const float* v, float* o) {          // o = q v q*
    const float ax = q[1] * v[2] - q[2] * v[1] + q[3] * v[0];
    const float ay = q[2] * v[0] - q[0] * v[2] + q[3] * v[1];
    const float az = q[0] * v[1] - q[1] * v[0] + q[3] * v[2];
    o[0] = v[0] + 2.f * (q[1] * az - q[2] * ay);
    o[1] = v[1] + 2.f * (q[2] * ax - q[0] * az);
    o[2] = v[2] + 2.f * (q[0] * ay - q[1] * ax);
}
// the offset's rotation: about X, then Y, then Z (q = qz qy qx)
static void attach_offset_quat(const AttachState* A, float* q) {
    const float d = 3.14159265358979f / 180000.f;
    const float hx = float(A->rot_x) * d * 0.5f, hy = float(A->rot_y) * d * 0.5f, hz = float(A->rot_z) * d * 0.5f;
    const float qx[4] = { std::sin(hx), 0.f, 0.f, std::cos(hx) };
    const float qy[4] = { 0.f, std::sin(hy), 0.f, std::cos(hy) };
    const float qz[4] = { 0.f, 0.f, std::sin(hz), std::cos(hz) };
    float t[4];
    aq_mul(qz, qy, t); aq_mul(t, qx, q);
}
// which socket an attachment names in its target's mesh (-1: its origin), re-resolved when the
// mesh, the name or the socket table change (a loaded scene starts with an empty cache)
static i32 attach_resolve(AttachState* A, i32 mesh_idx) {
    if (A->rt_mesh == mesh_idx && A->rt_name == A->socket && A->rt_ver == g_socket_ver) return A->rt_sock;
    A->rt_mesh = mesh_idx; A->rt_name = A->socket; A->rt_ver = g_socket_ver; A->rt_sock = -1;
    if (str_named(A->socket) && str_named(mesh_idx)) {
        const char* want = g_table.get_str(u32(A->socket));
        const char* mesh = g_table.get_str(u32(mesh_idx));
        for (u32 i = 0; i < g_socket_n; ++i)
            if (std::strcmp(g_sockets[i].mesh, mesh) == 0 && std::strcmp(g_sockets[i].name, want) == 0) {
                A->rt_sock = i32(i); break;
            }
    }
    return A->rt_sock;
}

// THE LIST THE SHELL POSES FROM, one record per attached instance drawn at a drawn target:
//   0 its instance slot · 1 the target's slot · 2 the socket's index k in the shell's table for
//   the target's mesh (-1: the origin) · 3..5 the offset (m) · 6..9 its rotation (x y z w) ·
//   10 the target's animation record (-1: none; render_anim.inc) · 11 the entity
static constexpr u32 ATTACH_MAX = 256, ATTACH_FLOATS = 12;
static float g_attaches[ATTACH_MAX * ATTACH_FLOATS];
static u32 g_attach_n = 0;
// entity -> this frame's instance slot (a stamp per entity, so nothing is cleared per frame)
static i32* g_slot_of_ent = nullptr;
static u32* g_slot_stamp = nullptr;
static u32 g_slot_cap = 0, g_slot_frame = 0;
static void attach_begin_list() {
    g_attach_n = 0;
    ++g_slot_frame;
    const u32 hi = g_entities.high_index() + 1;
    if (hi > g_slot_cap) {
        u32 cap = g_slot_cap ? g_slot_cap : 1024;
        while (cap < hi) cap *= 2;
        auto* ns = static_cast<i32*>(std::realloc(g_slot_of_ent, sizeof(i32) * cap));
        auto* nt = static_cast<u32*>(std::realloc(g_slot_stamp, sizeof(u32) * cap));
        if (ns) g_slot_of_ent = ns;
        if (nt) g_slot_stamp = nt;
        if (!ns || !nt) return;
        for (u32 i = g_slot_cap; i < cap; ++i) g_slot_stamp[i] = 0;
        g_slot_cap = cap;
    }
}
static void attach_note_slot(i32 e, u32 slot) {
    if (e < 0 || u32(e) >= g_slot_cap) return;
    g_slot_of_ent[e] = i32(slot); g_slot_stamp[e] = g_slot_frame;
}
static i32 attach_slot_of(i32 e) {
    return (e >= 0 && u32(e) < g_slot_cap && g_slot_stamp[e] == g_slot_frame) ? g_slot_of_ent[e] : -1;
}
// after every instance is written (bliss_render_instances): place each attached one
static void attach_place_all() {
    if (T_ATTACH < 0 || !g_slot_cap) return;
    const u32 T = u32(T_ATTACH), n = g_comps.instance_count(T);
    for (u32 i = 0; i < n && g_attach_n < ATTACH_MAX; ++i) {
        const i32 e = g_comps.instance_entity(T, i);
        auto* A = static_cast<AttachState*>(g_comps.instance_state(T, i));
        if (A->on <= 500 || A->target == e) continue;
        const i32 s = attach_slot_of(e), ts = attach_slot_of(A->target);
        if (s < 0 || ts < 0) continue;                  // not drawn, or its target is not
        const auto* tm = static_cast<const MeshRendererState*>(g_comps.state(u32(T_MESH), A->target));
        if (!tm) continue;
        const i32 k = attach_resolve(A, tm->mesh_idx);
        const float* P = g_instances + usize(ts) * INSTANCE_FLOATS;
        float* o = g_instances + usize(s) * INSTANCE_FLOATS;
        const float off[3] = { float(A->off_x) / 1000.f, float(A->off_y) / 1000.f, float(A->off_z) / 1000.f };
        float oq[4]; attach_offset_quat(A, oq);
        // in the target's mesh space: socket ∘ offset
        float lp[3], lq[4];
        if (k >= 0) {
            const MeshSocket& S = g_sockets[k];
            float r[3]; aq_rot(S.q, off, r);
            lp[0] = S.p[0] + r[0]; lp[1] = S.p[1] + r[1]; lp[2] = S.p[2] + r[2];
            aq_mul(S.q, oq, lq);
        } else {
            lp[0] = off[0]; lp[1] = off[1]; lp[2] = off[2];
            lq[0] = oq[0]; lq[1] = oq[1]; lq[2] = oq[2]; lq[3] = oq[3];
        }
        // ...then the target's drawn transform (its scale on the mesh space, not on the object)
        const float sc = P[7], sp[3] = { lp[0] * sc, lp[1] * sc, lp[2] * sc };
        float wp[3]; aq_rot(P + 3, sp, wp);
        o[0] = P[0] + wp[0]; o[1] = P[1] + wp[1]; o[2] = P[2] + wp[2];
        aq_mul(P + 3, lq, o + 3);
        float* r = g_attaches + g_attach_n * ATTACH_FLOATS;
        r[0] = float(s); r[1] = float(ts); r[2] = k >= 0 ? float(g_sockets[k].k) : -1.f;
        r[3] = off[0]; r[4] = off[1]; r[5] = off[2];
        r[6] = oq[0]; r[7] = oq[1]; r[8] = oq[2]; r[9] = oq[3];
        const float packed = P[11];
        r[10] = packed >= 2048.f ? float(i32(packed) / 2048 - 1) : -1.f;
        r[11] = float(e);
        ++g_attach_n;
    }
}
BLISS_EXPORT float* bliss_render_attaches() { return g_attaches; }
BLISS_EXPORT int bliss_render_attach_count() { return int(g_attach_n); }
BLISS_EXPORT int bliss_render_attach_stride() { return int(ATTACH_FLOATS); }

// THE SHADOW CACHE: an object held in a moving socket moves with the pose, which the instance record (the
// bind socket) does not show, so the target's pose is mixed into the attached instance's hash.
static void attach_mix_hashes(u64* inst_hash, u32 ninst) {
    for (u32 a = 0; a < g_attach_n; ++a) {
        const float* r = g_attaches + a * ATTACH_FLOATS;
        const u32 s = u32(r[0]), ts = u32(r[1]);
        if (s >= ninst || ts >= ninst || r[10] < 0.f) continue;
        u64 h = inst_hash[s] ^ (inst_hash[ts] * 0x9E3779B97F4A7C15ull);
        h ^= h >> 31; h *= 0x100000001b3ull;
        inst_hash[s] = h;
    }
}

// ---- the game's side (game/world_api.h) ----
namespace game {
static AttachState* attach_of(int entity, bool make) {
    if (T_ATTACH < 0 || !g_entities.is_object(entity)) return nullptr;
    auto* A = static_cast<AttachState*>(g_comps.state(u32(T_ATTACH), entity));
    if (!A && make) {
        g_comps.attach(u32(T_ATTACH), entity);
        A = static_cast<AttachState*>(g_comps.state(u32(T_ATTACH), entity));
    }
    return A;
}
void world_attach(int entity, int target, const char* socket) {
    AttachState* A = attach_of(entity, true);
    if (!A) return;
    A->target = g_entities.is_object(target) ? target : -1;
    A->socket = i32(g_table.add_str_side(socket ? socket : ""));   // presentation: never a sim index
    A->on = 1000;
}
void world_attach_offset(int entity, float x, float y, float z, float rx_deg, float ry_deg, float rz_deg) {
    AttachState* A = attach_of(entity, false);
    if (!A) return;
    const auto m = [](float v) { return i32(std::lround(double(v) * 1000.0)); };
    A->off_x = m(x); A->off_y = m(y); A->off_z = m(z);
    A->rot_x = m(rx_deg); A->rot_y = m(ry_deg); A->rot_z = m(rz_deg);
}
// DETACHED IS GONE (2026-12-03): the component is taken off, not left switched off. It was kept with
// on = 0, so every book ever held kept one and the Attach pool (256) filled in a half-hour of play.
// The next world_attach makes a fresh one.
void world_detach(int entity) {
    if (T_ATTACH >= 0 && g_entities.is_object(entity) && g_comps.has(u32(T_ATTACH), entity))
        g_comps.detach(u32(T_ATTACH), entity);
}
int world_attached_to(int entity) {
    const AttachState* A = attach_of(entity, false);
    return A && A->on > 500 ? A->target : -1;
}
}
