// THE SIMPLE PHYSICS ADAPTER (mm_physics.h) on today's engine model: Colliders (spheres and
// boxes, positional response) for the static world; the game moves its own items.
//
//   * STATIC geometry is every active, solid Collider that is not on a body the game moves
//     (walls, floors, shelves, the door). Items carry no Collider: the game owns their motion.
//   * A LOOSE item rests on the highest static top under it, falls when there is none (gravity,
//     fixed point), and slides when pushed (flee, repel), with friction.
//   * A HELD item is driven toward the hand: exactly with stiffness 1000, lagging with less —
//     the Simple stand-in for the Advanced model's hold spring.
//   * The CHARACTER slides along walls: the full move, else each axis alone, tested as two
//     spheres (knee, chest) against the static boxes with the engine's own exact gap test.
#include "mm_physics.h"

#include "../bliss/engine/sim/collision.h"
#include "../bliss/game/world_api.h"

#include <cmath>
#include <cstring>

namespace mm {

Vec3fp throw_capped(const Vec3fp& vel) {
    const fp cap = milli_fp(UM(MM_THROW_MAX_MMS));
    const fp len = bliss::fp_length(vel);
    if (len <= cap || len.raw == 0) return vel;
    return bliss::fp_normalize(vel) * cap;
}

using bliss::ColliderBody;
using bliss::collide_gap;

namespace {

// The kit's rooms bring a collision proxy per wall, floor tile, shelf board and prop (a few
// thousand for the slice); a hull reads as its box here (docs/physics.md: `half` is its box).
constexpr int STATIC_CAP = 4096;

struct StaticBody {
    int e;
    fp reach;                    // a bound on its extent from its centre (hx + hy + hz, or the radius)
    ColliderBody b;
};

// THE AWAKE ROOMS ONLY (2026-11-28, house-size profiling): the instances of type t that are not
// in a dormant Region, in attach order (the engine keeps the list: ComponentSystem::live_instances),
// or every instance when nothing is frozen. A loop that skips !in_world anyway visits the same ones
// in the same order; at 41k objects most of the house is dormant and was paid for every tick.
struct LiveList {
    const u32* idx = nullptr; u32 n = 0;
    explicit LiveList(int t) {
        auto& comps = game::W_comps();
        if (t < 0) return;
        (void)game::world_region_frozen(-1);               // the frozen set current first
        idx = comps.live_instances(u32(t), bliss::ComponentSystem::LIVE_TICK, &n);
        if (!idx) n = comps.instance_count(u32(t));
    }
    u32 operator[](u32 k) const { return idx ? idx[k] : k; }
};

} // namespace
bool item_box(int item, ItemBox* out) {
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    if (item < 0 || T.collider < 0 || !ents.is_object(item)) return false;
    for (int c = ents.first_child(item); c >= 0 && ents.is_object(c); c = ents.next_sibling(c)) {
        if (!comps.has(u32(T.collider), c) || comps.get_field(u32(T.collider), c, 2) <= 500) continue;
        out->body = c;
        out->half = Vec3fp{ milli_fp(comps.get_field(u32(T.collider), c, 3)), milli_fp(comps.get_field(u32(T.collider), c, 4)),
                            milli_fp(comps.get_field(u32(T.collider), c, 5)) } * ents.world(c).scale;
        return true;
    }
    return false;
}
fp item_box_distance(int item, const Vec3fp& from) {
    ItemBox b;
    if (!item_box(item, &b)) return bliss::fp_length(from - world_pos(item));
    const bliss::Transform& w = game::W_entities().world(b.body);
    const Vec3fp l = bliss::q_rotate(bliss::q_conjugate(w.rot), from - w.pos);
    auto out = [](fp v, fp h) { const fp a = v < fp::from_int(0) ? -v : v; return a > h ? a - h : fp::from_int(0); };
    return bliss::fp_length(Vec3fp{ out(l.x, b.half.x), out(l.y, b.half.y), out(l.z, b.half.z) });
}
namespace {
class SimplePhysics : public PhysicsAdapter {
public:
    const char* name() const override { return "simple"; }

    // ---------------------------------------------------------------- presentation
    bool raycast(const float* o, const float* d, float max_dist, u32 mask, int ignore, RayHit* out) override {
        RayHit best;
        best.dist = max_dist > 0 ? max_dist : 1e30f;
        bool found = false;
        const float* best_c = nullptr;                       // the middle of the pick sphere that is nearest, and its radius
        float best_mid[3] = {}, best_r = 0.f;
        auto consider = [&](int e, u32 what, float t) {
            if (t < 0 || t >= best.dist) return;
            best_c = nullptr;
            best.entity = e; best.what = what; best.dist = t;
            best.x = o[0] + d[0] * t; best.y = o[1] + d[1] * t; best.z = o[2] + d[2] * t;
            found = true;
        };
        auto& comps = game::W_comps();
        auto& ents = game::W_entities();
        auto sphere_t = [&](const float* c, float r) -> float {
            const float ox = o[0] - c[0], oy = o[1] - c[1], oz = o[2] - c[2];
            const float b = ox * d[0] + oy * d[1] + oz * d[2];
            const float cc = ox * ox + oy * oy + oz * oz - r * r;
            const float disc = b * b - cc;
            if (disc < 0) return -1.f;
            const float s = std::sqrt(disc);
            float t = -b - s;
            if (t < 0) t = -b + s;
            return t;
        };
        auto sphere = [&](int e, u32 what, const float* c, float r) {
            const float t = sphere_t(c, r);
            if (t < 0 || t >= best.dist) return;
            consider(e, what, t);
            best_mid[0] = c[0]; best_mid[1] = c[1]; best_mid[2] = c[2]; best_r = r; best_c = best_mid;
        };
        // AN ITEM IS WHERE IT IS SEEN: the ray against its own box (item_box), the nearest surface first. It was a sphere of
        // MMItem.radius round its origin -- one END of a book lying down -- so in a pile a neighbour's sphere won over the
        // book squarely under the crosshair. A bound first: only what the ray passes near has its box looked up
        int item_e = -1;
        float item_t = max_dist > 0 ? max_dist : 1e30f;
        if (mask & Q_ITEMS) {
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.item), i);
                if (e == ignore || !in_world(e)) continue;
                const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (it->mode == IM_HELD) continue;
                const float* p = game::world_render_pos(e);
                const float along = (p[0] - o[0]) * d[0] + (p[1] - o[1]) * d[1] + (p[2] - o[2]) * d[2];
                if (along < -ITEM_BOUND || along > item_t + ITEM_BOUND) continue;
                const float ax = p[0] - o[0] - d[0] * along, ay = p[1] - o[1] - d[1] * along, az = p[2] - o[2] - d[2] * along;
                if (ax * ax + ay * ay + az * az > ITEM_BOUND * ITEM_BOUND) continue;
                float t = item_ray(e, o, d);
                if (t < -1.5f) t = sphere_t(p, it->radius / 1000.f);   // (no body of its own: as it was)
                if (t >= 0.f && t < item_t) { item_t = t; item_e = e; }
            }
        }
        if (mask & Q_SLOTS) {
            for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.slot), i);
                if (!in_world(e)) continue;
                const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
                const bliss::Transform& w = ents.world(e);
                const float c[3] = { w.pos.x.to_float_presentation_only(), w.pos.y.to_float_presentation_only(),
                                     w.pos.z.to_float_presentation_only() };
                sphere(e, Q_SLOTS, c, s->radius / 1000.f);
            }
        }
        if (mask & Q_LAMPS) {
            for (u32 i = 0, n = comps.instance_count(u32(T.lamp)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.lamp), i);
                if (!in_world(e)) continue;
                const auto* l = static_cast<const LampState*>(comps.instance_state(u32(T.lamp), i));
                const float* p = game::world_render_pos(e);
                sphere(e, Q_LAMPS, p, l->radius / 1000.f);
            }
        }
        if ((mask & Q_USE) && T.use >= 0) {
            for (u32 i = 0, n = comps.instance_count(u32(T.use)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.use), i);
                if (!in_world(e)) continue;
                const auto* u = static_cast<const UseState*>(comps.instance_state(u32(T.use), i));
                const float* p = game::world_render_pos(e);
                // a station's radius is what it takes in; it is picked by a hand's breadth
                const float r = u->kind == UK_STATION ? 0.25f * float(UNITS_PER_METRE) : u->radius / 1000.f;
                sphere(e, Q_USE, p, r);
            }
        }
        if ((mask & Q_USE) && T.pet >= 0) {                  // Novel: its middle, a hand's height off the floor
            for (u32 i = 0, n = comps.instance_count(u32(T.pet)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.pet), i);
                if (!in_world(e)) continue;
                const auto* s = static_cast<const PetState*>(comps.instance_state(u32(T.pet), i));
                const float* p = game::world_render_pos(e);
                const float c[3] = { p[0], p[1] + 0.25f * float(UNITS_PER_METRE), p[2] };
                sphere(e, Q_USE, c, s->radius / 1000.f);
            }
        }
        if ((mask & Q_USE) && T.door >= 0) {                 // portal doors: their middle, at hand height
            for (u32 i = 0, n = comps.instance_count(u32(T.door)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.door), i);
                if (!in_world(e)) continue;
                const auto* ds = static_cast<const DoorState*>(comps.instance_state(u32(T.door), i));
                const float* p = game::world_render_pos(e);
                const float c[3] = { p[0], p[1] + 1.2f * float(UNITS_PER_METRE), p[2] }, r = ds->radius / 1000.f;
                // STANDING RIGHT AT IT (inside its pick sphere) the ray starts in the sphere and meets only its far side, past the leaves:
                // the door is aimed at when the ray points roughly toward its middle (within about 45 degrees), at the middle's
                // distance along the ray, so a thing nearer on the ray still wins and a door beside or behind is never picked
                const float vx = c[0] - o[0], vy = c[1] - o[1], vz = c[2] - o[2], l = std::sqrt(vx * vx + vy * vy + vz * vz);
                if (l < r) {
                    const float t = vx * d[0] + vy * d[1] + vz * d[2];
                    if (t > 0.f && t >= 0.7f * l && t < best.dist) {
                        consider(e, Q_USE, t);
                        best_mid[0] = c[0]; best_mid[1] = c[1]; best_mid[2] = c[2]; best_r = r; best_c = best_mid;
                    }
                } else sphere(e, Q_USE, c, r);
            }
        }
        if (mask & Q_STATIC) {
            // boxes exactly (slab test in the box's frame), spheres as spheres: walls occlude
            for (u32 i = 0, n = comps.instance_count(u32(T.collider)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.collider), i);
                if (!in_world(e) || !is_static(e)) continue;
                const bliss::Transform& w = ents.world(e);
                const float sc = w.scale.to_float_presentation_only();
                const float c[3] = { w.pos.x.to_float_presentation_only(), w.pos.y.to_float_presentation_only(),
                                     w.pos.z.to_float_presentation_only() };
                if (comps.get_field(u32(T.collider), e, 2) > 500) {
                    const float h[3] = { comps.get_field(u32(T.collider), e, 3) / 1000.f * sc,
                                         comps.get_field(u32(T.collider), e, 4) / 1000.f * sc,
                                         comps.get_field(u32(T.collider), e, 5) / 1000.f * sc };
                    const float q[4] = { w.rot.x.to_float_presentation_only(), w.rot.y.to_float_presentation_only(),
                                         w.rot.z.to_float_presentation_only(), w.rot.w.to_float_presentation_only() };
                    float lo[3], ld[3];
                    const float rel[3] = { o[0] - c[0], o[1] - c[1], o[2] - c[2] };
                    rotate_inv(q, rel, lo);
                    rotate_inv(q, d, ld);
                    consider(e, Q_STATIC, ray_box(lo, ld, h));
                } else {
                    consider(e, Q_STATIC, sphere_t(c, comps.get_field(u32(T.collider), e, 0) / 1000.f * sc));
                }
            }
        }
        // THE ITEM UNDER THE CROSSHAIR, against what is picked by a sphere (a lamp's is 0.45 m, a door's over a metre): the
        // item's surface is exact, so it wins -- but not over the lamp or the door itself standing before it: its upright
        // middle, a hand's breadth wide, nearer than the item
        if (item_e >= 0) {
            bool takes = !found || item_t < best.dist;
            if (!takes && best_c) {
                const float w = best_r < 0.12f ? best_r : 0.12f, rx = best_c[0] - o[0], rz = best_c[2] - o[2], flat = d[0] * d[0] + d[2] * d[2];
                const float t = flat > 1e-6f ? (rx * d[0] + rz * d[2]) / flat : 0.f;        // where the ray passes its upright line
                const float ex = d[0] * t - rx, ez = d[2] * t - rz;
                const bool before = flat > 1e-6f && t > 0.f && t < item_t && ex * ex + ez * ez < w * w && std::fabs(o[1] + d[1] * t - best_c[1]) < best_r;
                takes = !before;
            }
            if (takes) {
                best.entity = item_e; best.what = Q_ITEMS; best.dist = item_t;
                best.x = o[0] + d[0] * item_t; best.y = o[1] + d[1] * item_t; best.z = o[2] + d[2] * item_t;
                found = true;
            }
        }
        if (found && out) *out = best;
        return found;
    }
    // no item's box reaches further than this from its origin (the largest, a rolling case, 2.27 m: test_slice checks them all)
    static constexpr float ITEM_BOUND = 2.4f;
    // the ray's distance to the item's box as it is drawn, -1 past it, -2 when it has none
    static float item_ray(int e, const float* o, const float* d) {
        ItemBox b;
        if (!item_box(e, &b)) return -2.f;
        const bliss::Transform& w = game::W_entities().world(b.body);
        const float* c = game::world_render_pos(b.body);
        const float h[3] = { b.half.x.to_float_presentation_only(), b.half.y.to_float_presentation_only(), b.half.z.to_float_presentation_only() };
        const float rel[3] = { o[0] - c[0], o[1] - c[1], o[2] - c[2] };
        // (the box's own sphere before its faces: a room's books are thousands)
        const float along = -(rel[0] * d[0] + rel[1] * d[1] + rel[2] * d[2]), rr = rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2];
        if (rr - along * along > h[0] * h[0] + h[1] * h[1] + h[2] * h[2]) return -1.f;
        const float q[4] = { w.rot.x.to_float_presentation_only(), w.rot.y.to_float_presentation_only(),
                             w.rot.z.to_float_presentation_only(), w.rot.w.to_float_presentation_only() };
        float lo[3], ld[3];
        rotate_inv(q, rel, lo);
        rotate_inv(q, d, ld);
        return ray_box(lo, ld, h);
    }

    // ---------------------------------------------------------------- simulation
    void begin_tick(u64) override {
        auto& comps = game::W_comps();
        auto& ents = game::W_entities();
        n_static_ = 0;
        const LiveList live(T.collider);
        for (u32 k = 0; k < live.n && n_static_ < STATIC_CAP; ++k) {
            const u32 i = live[k];
            const int e = comps.instance_entity(u32(T.collider), i);
            if (!in_world(e) || !is_static(e)) continue;
            const bliss::Transform& w = ents.world(e);
            ColliderBody b;
            b.pos = w.pos;
            b.prev = w.pos;
            b.rot = w.rot;
            const i32 shape = comps.get_field(u32(T.collider), e, 2);
            if (shape > 500) {
                b.shape = bliss::SHAPE_BOX;
                b.half = { milli_fp(comps.get_field(u32(T.collider), e, 3)) * w.scale,
                           milli_fp(comps.get_field(u32(T.collider), e, 4)) * w.scale,
                           milli_fp(comps.get_field(u32(T.collider), e, 5)) * w.scale };
            } else {
                b.shape = bliss::SHAPE_SPHERE;
                b.radius = milli_fp(comps.get_field(u32(T.collider), e, 0)) * w.scale;
            }
            const fp reach = b.shape == bliss::SHAPE_BOX ? b.half.x + b.half.y + b.half.z : b.radius;
            statics_[n_static_++] = { e, reach, b };
        }
    }

    // Collide and slide: the whole move if it is clear; else the farthest clear part of each
    // candidate (the move, its X alone, its Z alone), found by bisection — so a wall stops
    // you flush against it, and a diagonal into it slides along it.
    Vec3fp move_character(int, const Vec3fp& from, const Vec3fp& delta, fp radius) override {
        const Vec3fp cand[3] = { delta, { delta.x, fp::from_int(0), fp::from_int(0) }, { fp::from_int(0), fp::from_int(0), delta.z } };
        Vec3fp best = from;
        fp best_len = fp::from_int(0);
        for (int c = 0; c < 3; ++c) {
            if (c > 0 && (c == 1 ? delta.x.raw == 0 : delta.z.raw == 0)) continue;
            if (blocked(from + cand[c], radius)) {
                // the largest fraction of this candidate that is clear (12 halvings)
                fp lo = fp::from_int(0), hi = fp::from_int(1);
                for (int k = 0; k < 12; ++k) {
                    const fp mid = fp::from_raw((lo.raw + hi.raw) >> 1);
                    if (blocked(from + cand[c] * mid, radius)) hi = mid; else lo = mid;
                }
                const Vec3fp p = from + cand[c] * lo;
                const fp len = bliss::fp_length(cand[c] * lo);
                if (len > best_len) { best = p; best_len = len; }
                continue;
            }
            const fp len = bliss::fp_length(cand[c]);
            if (c == 0) return from + cand[c];
            if (len > best_len) { best = from + cand[c]; best_len = len; }
        }
        return best;
    }

    bool overlaps_static(const Vec3fp& c, fp radius) override {
        ColliderBody s;
        s.shape = bliss::SHAPE_SPHERE;
        s.radius = radius;
        s.pos = c;
        s.prev = c;
        return overlaps_any(s);
    }

    fp cast_static(const Vec3fp& o, const Vec3fp& d, fp max) override {
        fp best = max;
        for (int i = 0; i < n_static_; ++i) {
            const ColliderBody& b = statics_[i].b;
            if (b.shape != bliss::SHAPE_BOX) continue;
            const Quatfp inv = bliss::q_conjugate(b.rot);
            const Vec3fp lo = bliss::q_rotate(inv, o - b.pos);
            const Vec3fp ld = bliss::q_rotate(inv, d);
            fp t;
            if (ray_box_fp(lo, ld, b.half, &t) && t < best) best = t;
        }
        return best;
    }

    void hold_begin(int body, const HoldParams& p) override {
        ItemState* it = item(body);
        if (!it) return;
        it->hold_lag = p.stiffness_milli;
        it->vel_x = it->vel_y = it->vel_z = 0;
    }
    void hold_drive(int body, const Vec3fp& target, const Quatfp& rot) override {
        ItemState* it = item(body);
        if (!it) return;
        bliss::Transform& t = game::W_entities().local(body);
        const fp k = milli_fp(it->hold_lag < 50 ? 50 : (it->hold_lag > 1000 ? 1000 : it->hold_lag));
        t.pos = t.pos + (target - t.pos) * k;
        t.rot = bliss::q_nlerp(t.rot, rot, k);
    }
    void hold_end(int body) override {
        ItemState* it = item(body);
        if (!it) return;
        it->hold_lag = 1000;
        it->vel_x = it->vel_y = it->vel_z = 0;
        it->mode = IM_FALLING;
    }
    void place(int body, const Vec3fp& pos, const Quatfp& rot) override {
        ItemState* it = item(body);
        bliss::Transform& t = game::W_entities().local(body);
        t.pos = pos;
        t.rot = rot;
        if (it) it->vel_x = it->vel_y = it->vel_z = 0;
    }
    void teleport(int body, const Vec3fp& pos, const Quatfp& rot) override {
        place(body, pos, rot);
        if (ItemState* it = item(body)) it->mode = IM_FALLING;
    }
    void impulse(int body, const Vec3fp& dv) override {
        ItemState* it = item(body);
        if (!it || it->mode == IM_HELD || it->mode == IM_SLOTTED || it->mode == IM_BAGGED || (it->flags & IF_PINNED)) return;
        it->vel_x += fp_milli(dv.x);
        it->vel_y += fp_milli(dv.y);
        it->vel_z += fp_milli(dv.z);
        if (it->vel_y != 0) it->mode = IM_FALLING;
    }
    Vec3fp velocity(int body) override {
        const ItemState* it = item(body);
        return it ? Vec3fp{ milli_fp(it->vel_x), milli_fp(it->vel_y), milli_fp(it->vel_z) } : Vec3fp{};
    }

    void step(u64) override {
        auto& comps = game::W_comps();
        auto& ents = game::W_entities();
        const int hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 10;
        const fp dt = fp::from_ratio(1, hz);
        const fp g = milli_fp(UM(9800));                // 9.8 m/s^2 in units
        const fp friction = fp::from_ratio(55, 100);    // horizontal speed kept per tick
        const LiveList live(T.item);
        for (u32 k = 0; k < live.n; ++k) {
            const u32 i = live[k];
            const int e = comps.instance_entity(u32(T.item), i);
            auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
            if (!in_world(e) || it->mode == IM_HELD || it->mode == IM_SLOTTED || it->mode == IM_BAGGED || (it->flags & IF_PINNED)) continue;
            if (rigid(e)) continue;                               // a real body: the engine moves it
            bliss::Transform& t = ents.local(e);
            const fp half = milli_fp(it->half_h);
            const fp rad = milli_fp(it->radius);
            // horizontal: slide where pushed, then friction
            if (it->vel_x != 0 || it->vel_z != 0) {
                const Vec3fp dv = { milli_fp(it->vel_x) * dt, fp::from_int(0), milli_fp(it->vel_z) * dt };
                t.pos = move_body(t.pos, dv, rad);
                it->vel_x = fp_milli(milli_fp(it->vel_x) * friction);
                it->vel_z = fp_milli(milli_fp(it->vel_z) * friction);
                if (it->vel_x > -UM(5) && it->vel_x < UM(5)) it->vel_x = 0;    // 5 mm/s: stopped
                if (it->vel_z > -UM(5) && it->vel_z < UM(5)) it->vel_z = 0;
            }
            // vertical: rest on the highest static top below, else fall
            const fp floor_y = support_below(t.pos, half);
            const fp bottom = t.pos.y - half;
            if (bottom > floor_y + milli_fp(UM(1)) || it->vel_y > 0) {
                it->mode = IM_FALLING;
                const fp vy = milli_fp(it->vel_y) - g * dt;
                fp ny = t.pos.y + vy * dt;
                if (ny - half <= floor_y && vy.raw <= 0) {
                    ny = floor_y + half;
                    it->vel_y = 0;
                    it->mode = IM_LOOSE;
                } else {
                    it->vel_y = fp_milli(vy);
                    if (it->vel_y < -UM(20000)) it->vel_y = -UM(20000);   // terminal speed, 20 m/s
                }
                t.pos.y = ny;
            } else {
                t.pos.y = floor_y + half;
                it->vel_y = 0;
                it->mode = IM_LOOSE;
            }
        }
    }

    int blocker(const Vec3fp& feet, fp radius) const {
        for (int k = 0; k < 2; ++k) {
            ColliderBody s;
            s.shape = bliss::SHAPE_SPHERE;
            s.radius = radius;
            s.pos = { feet.x, k ? feet.y + milli_fp(UM(1200)) : feet.y + radius + milli_fp(UM(100)), feet.z };
            s.prev = s.pos;
            for (int i = 0; i < n_static_; ++i)
                if (collide_gap(s, statics_[i].b).raw < 0) return statics_[i].e;
        }
        return -1;
    }

protected:
    StaticBody statics_[STATIC_CAP];
    int n_static_ = 0;

    static ItemState* item(int e) { return state_of<ItemState>(T.item, e); }
    // an item with a RigidBody under the advanced model (the engine integrates it)
    static bool rigid(int e) { return T.rigid >= 0 && game::world_physics_model() == 1 && game::W_comps().has(u32(T.rigid), e); }

    // Static = a solid Collider on something the game does not move.
    static bool is_static(int e) {
        auto& comps = game::W_comps();
        if (comps.get_field(u32(T.collider), e, 1) > 500) return false;      // a trigger
        if (T.item >= 0 && comps.has(u32(T.item), e)) return false;
        if (T.player >= 0 && comps.has(u32(T.player), e)) return false;
        return true;
    }

    // a sphere probe against the static set; the far ones are skipped by their bound first
    bool overlaps_any(const ColliderBody& probe) const {
        for (int i = 0; i < n_static_; ++i) {
            const StaticBody& s = statics_[i];
            const fp lim = s.reach + probe.radius;
            if (bliss::fp_abs(probe.pos.x - s.b.pos.x) > lim || bliss::fp_abs(probe.pos.z - s.b.pos.z) > lim ||
                bliss::fp_abs(probe.pos.y - s.b.pos.y) > lim) continue;
            if (collide_gap(probe, s.b).raw < 0) return true;
        }
        return false;
    }

    // a character at `feet`: a knee sphere and a chest sphere
    bool blocked(const Vec3fp& feet, fp radius) const {
        ColliderBody s;
        s.shape = bliss::SHAPE_SPHERE;
        s.radius = radius;
        s.pos = { feet.x, feet.y + radius + milli_fp(UM(100)), feet.z };    // the knee, 10 cm clear of the floor
        s.prev = s.pos;
        if (overlaps_any(s)) return true;
        s.pos.y = feet.y + milli_fp(UM(1200));                              // the chest, 1.2 m
        s.prev = s.pos;
        return overlaps_any(s);
    }

    // an item's centre sliding (one sphere)
    Vec3fp move_body(const Vec3fp& c, const Vec3fp& d, fp r) const {
        auto hit = [&](const Vec3fp& p) {
            ColliderBody s;
            s.shape = bliss::SHAPE_SPHERE;
            s.radius = r;
            s.pos = p;
            s.prev = p;
            return overlaps_any(s);
        };
        const Vec3fp full = c + d;
        if (!hit(full)) return full;
        const Vec3fp xo = { c.x + d.x, c.y, c.z };
        if (!hit(xo)) return xo;
        const Vec3fp zo = { c.x, c.y, c.z + d.z };
        if (!hit(zo)) return zo;
        return c;
    }

    // The highest static top under the point whose top is not above the point (a surface the
    // item can stand on). Boxes are taken as upright (their rotation about Y only). Nothing
    // under it: the ground plane y = 0, so nothing falls forever.
    fp support_below(const Vec3fp& p, fp half) const {
        fp best = fp::from_int(0);
        bool any = false;
        const fp lift = half + milli_fp(UM(10));
        for (int i = 0; i < n_static_; ++i) {
            const ColliderBody& b = statics_[i].b;
            if (b.shape != bliss::SHAPE_BOX) continue;
            const Vec3fp l = bliss::q_rotate(bliss::q_conjugate(b.rot), p - b.pos);
            if (bliss::fp_abs(l.x) > b.half.x || bliss::fp_abs(l.z) > b.half.z) continue;
            const fp top = b.pos.y + b.half.y;
            if (top > p.y - half + lift) continue;        // above us: not a support
            if (!any || top > best) { best = top; any = true; }
        }
        return best;
    }

    static void rotate_inv(const float* q, const float* v, float* out) {
        // q^-1 * v for a unit quaternion
        const float x = -q[0], y = -q[1], z = -q[2], w = q[3];
        const float tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
        out[0] = v[0] + w * tx + (y * tz - z * ty);
        out[1] = v[1] + w * ty + (z * tx - x * tz);
        out[2] = v[2] + w * tz + (x * ty - y * tx);
    }
    static float ray_box(const float* o, const float* d, const float* h) {
        float t0 = -1e30f, t1 = 1e30f;
        for (int a = 0; a < 3; ++a) {
            if (std::fabs(d[a]) < 1e-9f) {
                if (o[a] < -h[a] || o[a] > h[a]) return -1.f;
                continue;
            }
            float ta = (-h[a] - o[a]) / d[a], tb = (h[a] - o[a]) / d[a];
            if (ta > tb) { const float s = ta; ta = tb; tb = s; }
            if (ta > t0) t0 = ta;
            if (tb < t1) t1 = tb;
            if (t0 > t1) return -1.f;
        }
        if (t1 < 0) return -1.f;
        return t0 >= 0 ? t0 : 0.f;     // inside the box: hit at once
    }
    static bool ray_box_fp(const Vec3fp& o, const Vec3fp& d, const Vec3fp& h, fp* out) {
        fp t0 = fp::from_int(-1000000), t1 = fp::from_int(1000000);
        const fp* oa[3] = { &o.x, &o.y, &o.z };
        const fp* da[3] = { &d.x, &d.y, &d.z };
        const fp* ha[3] = { &h.x, &h.y, &h.z };
        for (int a = 0; a < 3; ++a) {
            const fp oo = *oa[a], dd = *da[a], hh = *ha[a];
            if (bliss::fp_abs(dd).raw < (fp::ONE_RAW >> 20)) {
                if (oo < -hh || oo > hh) return false;
                continue;
            }
            fp ta = (-hh - oo) / dd, tb = (hh - oo) / dd;
            if (ta > tb) { const fp s = ta; ta = tb; tb = s; }
            if (ta > t0) t0 = ta;
            if (tb < t1) t1 = tb;
            if (t0 > t1) return false;
        }
        if (t1.raw < 0) return false;
        *out = t0.raw >= 0 ? t0 : fp::from_int(0);
        return true;
    }
};


// THE ADVANCED ADAPTER (project.json "physics_model": "advanced"): the engine's rigid bodies.
//   * ITEMS with a RigidBody are real bodies: the hold is the engine's spring (world_rb_hold), a
//     place FREEZES the body at the slot's pose (shelved books are static, ruled 2b44e2d), a pick
//     thaws it, a drop releases it, flee / repel are velocity changes, a throw is a throw.
//     Items without one (the graybox) keep the Simple behaviour.
//   * The CHARACTER is a capsule swept against the static world (layer 0: walls, floors, hulls,
//     stairs) with one slide, then stood on whatever a ray straight down finds within a step:
//     stairs, galleries and mezzanines are walked, not climbed by script; nothing under the feet,
//     and it falls.
//   * QUERIES the hands make hit static geometry through the engine's own raycast (hulls as hulls).
constexpr unsigned MASK_STATIC = 1u;
// a presentation float into fixed point (the hands' ray only: never sim state)
inline fp fpf(float v) { return fp::from_raw(decltype(fp{}.raw)(v * float(fp::ONE_RAW))); }          // RigidBody.layer 0: the world; items are on layer 1

class AdvancedPhysics final : public SimplePhysics {
public:
    const char* name() const override { return "advanced"; }

    bool raycast(const float* o, const float* d, float max_dist, u32 mask, int ignore, RayHit* out) override {
        RayHit best;
        bool found = SimplePhysics::raycast(o, d, max_dist, mask & ~u32(Q_STATIC), ignore, &best);
        if (mask & Q_STATIC) {
            game::WorldPhysHit h;
            const float sc = 1.f / float(UNITS_PER_METRE);
            const Vec3fp org = { fpf(o[0]), fpf(o[1]), fpf(o[2]) };
            const Vec3fp dir = { fpf(d[0]), fpf(d[1]), fpf(d[2]) };
            if (game::world_phys_raycast(org, dir, fpf(max_dist), MASK_STATIC, &h, -1)) {
                const float t = h.t.to_float_presentation_only();
                if (!found || t < best.dist) {
                    best.entity = h.collider; best.what = Q_STATIC; best.dist = t;
                    best.x = o[0] + d[0] * t; best.y = o[1] + d[1] * t; best.z = o[2] + d[2] * t;
                    found = true;
                }
            }
            (void)sc;
        }
        if (found && out) *out = best;
        return found;
    }

    Vec3fp move_character(int e, const Vec3fp& from, const Vec3fp& delta, fp radius) override {
        PlayerState* p = state_of<PlayerState>(T.player, e);
        return move_character_vy(from, delta, radius, p ? &p->vy : nullptr);
    }
    Vec3fp move_character_vy(const Vec3fp& from, const Vec3fp& delta, fp radius, i32* vy) override {
        const fp step = milli_fp(UM(380)), skin = milli_fp(UM(15)), top = milli_fp(UM(1750));
        const fp hs = (top - step - radius - radius) / fp::from_int(2);
        const Quatfp id{ fp::from_int(0), fp::from_int(0), fp::from_int(0), fp::from_int(1) };
        const fp lift = step + radius + hs;
        Vec3fp move = { delta.x, fp::from_int(0), delta.z };
        Vec3fp at = from;
        bool inside = false;                                  // it begins inside something solid
        for (int pass = 0; pass < 2 && (move.x.raw || move.z.raw); ++pass) {
            Vec3fp c0 = { at.x, at.y + lift, at.z };
            game::WorldPhysHit h;
            if (!game::world_phys_sweep_capsule(c0, id, radius, hs, c0 + move, MASK_STATIC, &h, -1)) { at = at + move; break; }
            // STUCK (v0.1.2's playtest, the Vestibule's toppled chair; and any save made so): a body that begins inside something
            // is stopped at once whichever way it goes, for good. Walking, it is lifted clear, by a step at most and to
            // the first height it fits at -- it was over the thing's low parts -- and goes on from there; where no height
            // will do it may go any way that does not take it deeper. Neither can take it through a wall or a floor
            if (!pass && h.t.raw <= 0) {
                inside = true;
                const fp inch = milli_fp(UM(20));
                for (fp up = inch; up <= step; up = up + inch)
                    if (body_fits(Vec3fp{ from.x, from.y + up, from.z }, radius)) { at.y = from.y + up; inside = false; break; }
                c0.y = at.y + lift;
                if (!game::world_phys_sweep_capsule(c0, id, radius, hs, c0 + move, MASK_STATIC, &h, -1, inside)) { at = at + move; break; }
            }
            const fp len = bliss::fp_length(move);
            fp frac = h.t - (len.raw ? skin / len : fp::from_int(0));
            if (frac.raw < 0) frac = fp::from_int(0);
            at = at + move * frac;
            // slide: what is left of the move, along the wall
            Vec3fp n = { h.normal.x, fp::from_int(0), h.normal.z };
            if (!n.x.raw && !n.z.raw) break;
            n = bliss::fp_normalize(n);
            Vec3fp rest = move * (fp::from_int(1) - frac);
            const fp into = rest.x * n.x + rest.z * n.z;
            move = { rest.x - n.x * into, fp::from_int(0), rest.z - n.z * into };
        }
        // stand on what is under the feet (a step up at most), or fall
        const int hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 30;
        const fp dt = fp::from_ratio(1, hz);
        game::WorldPhysHit g;
        const Vec3fp down{ fp::from_int(0), fp::from_int(-1), fp::from_int(0) };
        // A BODY STANDING STILL NEVER STEPS UP. A walk looks for ground from a step above the feet, and so climbs stairs; a still
        // body looked for it there too would climb on its own: up a case's shelves (0.34 m apart, less than a step), or up
        // through anything solid it is inside (the ray hits at once, at its own start). Pressed to a case the body's centre is
        // a radius off and neither can happen, but one can be put there, by a load onto a room whose furniture has moved. So a
        // still body settles by a few centimetres at most, and inside something solid it stays; a walk climbs out, as ever
        const bool still = !delta.x.raw && !delta.z.raw;
        const fp rise = still ? milli_fp(UM(60)) : step;
        const Vec3fp ro{ at.x, at.y + rise, at.z };
        const fp below = milli_fp(UM(600));
        // NO STEP, UP OR DOWN, TO WHERE THE BODY DOES NOT FIT: the ground is found by one ray at its middle, and the capsule
        // starts a step above the feet -- so stepping off a toppled chair's back (0.13 m) onto the floor between its legs put
        // the capsule's foot in the legs and the seat, and there it stayed. It rests at the height it had, on what it would
        // have gone into, until the way down is clear
        const fp height = at.y;
        auto settle = [&]() {
            if (at.y.raw == height.raw || inside || body_fits(at, radius)) return;
            if (!body_fits(Vec3fp{ at.x, height, at.z }, radius)) return;        // (no better there: as it was)
            at.y = height;
            if (vy) *vy = 0;
        };
        const bool ground = game::world_phys_raycast(ro, down, rise + below, MASK_STATIC, &g, -1);
        if (still && ground && g.t.raw <= 0) {
            if (vy) *vy = 0;
            return from;
        }
        if (ground && (!vy || *vy >= 0 || g.point.y >= at.y - milli_fp(UM(60)))) {
            at.y = g.point.y;
            if (vy) *vy = 0;
        } else if (vy) {
            const fp nvy = milli_fp(*vy) - milli_fp(UM(9800)) * dt;
            *vy = fp_milli(nvy) < -UM(20000) ? -UM(20000) : fp_milli(nvy);
            fp ny = at.y + milli_fp(*vy) * dt;
            // land on what the fall reaches this tick
            game::WorldPhysHit l;
            if (game::world_phys_raycast(Vec3fp{ at.x, at.y, at.z }, down, at.y - ny + skin, MASK_STATIC, &l, -1)) { ny = l.point.y; *vy = 0; }
            at.y = ny;
        }
        settle();
        return at;
    }
    bool body_fits(const Vec3fp& feet, fp radius) override {
        const fp step = milli_fp(UM(380)), top = milli_fp(UM(1750)), hs = (top - step - radius - radius) / fp::from_int(2);
        const Quatfp id{ fp::from_int(0), fp::from_int(0), fp::from_int(0), fp::from_int(1) };
        const Vec3fp c{ feet.x, feet.y + step + radius + hs, feet.z };
        game::WorldPhysHit h;
        return !game::world_phys_sweep_capsule(c, id, radius, hs, c + Vec3fp{ fp::from_int(0), milli_fp(1), fp::from_int(0) }, MASK_STATIC, &h, -1) || h.t.raw > 0;
    }

    bool overlaps_static(const Vec3fp& c, fp radius) override {
        int hit[1];
        return game::world_phys_overlap_sphere(c, radius, MASK_STATIC, hit, 1, -1) > 0;
    }
    fp cast_static(const Vec3fp& o, const Vec3fp& d, fp max) override {
        game::WorldPhysHit h;
        return game::world_phys_raycast(o, d, max, MASK_STATIC, &h, -1) ? h.t : max;
    }

    void hold_begin(int body, const HoldParams& hp) override {
        if (!rigid(body)) { SimplePhysics::hold_begin(body, hp); return; }
        if (game::world_rb_frozen(body)) game::world_rb_unfreeze(body);
        game::WorldHold h;
        if (hp.stiffness_milli < 1000) {                      // a heavy thing lags: a weaker hand
            h.stiffness = h.stiffness * milli_fp(hp.stiffness_milli < 100 ? 100 : hp.stiffness_milli);
            h.max_force = h.max_force * milli_fp(hp.stiffness_milli < 100 ? 100 : hp.stiffness_milli);
        }
        if (hp.max_force_milli > 0) h.max_force = milli_fp(hp.max_force_milli);
        if (hp.damping_milli > 0) h.damping = milli_fp(hp.damping_milli);
        const Vec3fp at = game::W_entities().world(body).pos;
        game::world_rb_hold(body, at, at, nullptr, h);
    }
    void rouse(int body) override { if (rigid(body) && !game::world_rb_frozen(body)) game::world_rb_wake(body); }
    void hold_drive(int body, const Vec3fp& target, const Quatfp& rot) override {
        if (!rigid(body)) { SimplePhysics::hold_drive(body, target, rot); return; }
        game::world_rb_hold_move(body, target, &rot);
    }
    void hold_end(int body) override {
        if (!rigid(body)) { SimplePhysics::hold_end(body); return; }
        game::world_rb_release(body);
        game::world_rb_wake(body);
        if (ItemState* it = item(body)) it->mode = IM_FALLING;
    }
    void place(int body, const Vec3fp& pos, const Quatfp& rot) override {
        if (!rigid(body)) { SimplePhysics::place(body, pos, rot); return; }
        if (game::world_rb_held(body)) game::world_rb_release(body);
        game::world_rb_freeze(body, pos, rot);                 // snapped, static until picked up
    }
    void unplace(int body) override {
        if (rigid(body) && game::world_rb_frozen(body)) game::world_rb_unfreeze(body);
    }
    void teleport(int body, const Vec3fp& pos, const Quatfp& rot) override {
        if (!rigid(body)) { SimplePhysics::teleport(body, pos, rot); return; }
        if (game::world_rb_held(body)) game::world_rb_release(body);
        // the engine's own teleport (freeze puts a body at a world pose; thaw lets it go there): a
        // transform write alone is not enough for a body that has just woken from a dormant room
        game::world_rb_freeze(body, pos, rot);
        game::world_rb_unfreeze(body);
        bliss::Transform& t = game::W_entities().local(body);
        t.pos = pos;
        t.rot = rot;
        game::world_rb_set_velocity(body, Vec3fp{});
        game::world_rb_set_angular_velocity(body, Vec3fp{});
        game::world_rb_wake(body);
        if (ItemState* it = item(body)) it->mode = IM_FALLING;
    }
    void impulse(int body, const Vec3fp& dv) override {
        if (!rigid(body)) { SimplePhysics::impulse(body, dv); return; }
        ItemState* it = item(body);
        if (!it || it->mode == IM_HELD || it->mode == IM_SLOTTED || it->mode == IM_BAGGED || (it->flags & IF_PINNED)) return;
        game::world_rb_set_velocity(body, game::world_rb_velocity(body) + dv);
        game::world_rb_wake(body);
        it->mode = IM_FALLING;
    }
    Vec3fp velocity(int body) override {
        if (!rigid(body)) return SimplePhysics::velocity(body);
        return game::world_rb_velocity(body);
    }
    void throw_body(int body, const Vec3fp& vel) override {
        if (!rigid(body)) { SimplePhysics::throw_body(body, vel); return; }
        if (game::world_rb_frozen(body)) game::world_rb_unfreeze(body);
        game::world_rb_throw(body, throw_capped(vel));
        if (ItemState* it = item(body)) it->mode = IM_FALLING;
    }
    void step(u64 tick) override {
        SimplePhysics::step(tick);                            // the items that are not bodies
        auto& comps = game::W_comps();
        auto& ents = game::W_entities();
        const LiveList live(T.item);
        for (u32 k = 0; k < live.n; ++k) {
            const u32 i = live[k];
            const int e = comps.instance_entity(u32(T.item), i);
            auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
            if (!rigid(e) || !in_world(e)) continue;
            // Fasten: a pinned thing is frozen where it lies; let go, it is a body again
            const bool frozen = game::world_rb_frozen(e);
            if ((it->flags & IF_PINNED) && !frozen && it->mode != IM_HELD) {
                const bliss::Transform& w = ents.world(e);
                game::world_rb_freeze(e, w.pos, w.rot);
            } else if (!(it->flags & IF_PINNED) && frozen && it->mode != IM_SLOTTED) {
                game::world_rb_unfreeze(e);
            } else if (it->mode == IM_SLOTTED && !frozen && it->slot >= 0 && ents.is_object(it->slot)) {
                // a slotted thing is frozen in its slot; one found thawed (its freeze lost: round 41's
                // toppled case, six books slotted, unfrozen, slid 0.3 m down the tilted shelf) is put back
                const bliss::Transform& sw = ents.world(it->slot);
                game::world_rb_freeze(e, sw.pos, sw.rot);
            }
            if (it->mode == IM_LOOSE || it->mode == IM_FALLING)
                it->mode = game::world_rb_asleep(e) ? IM_LOOSE : IM_FALLING;
        }
    }
};

SimplePhysics g_simple;
AdvancedPhysics g_advanced;
PhysicsAdapter* g_active = &g_simple;

} // namespace

PhysicsAdapter& physics() { return *g_active; }
int physics_debug_blocker(const Vec3fp& feet, fp radius) { return g_simple.blocker(feet, radius); }

void physics_select(const char* model) {
    g_active = (model && !std::strcmp(model, "advanced")) ? static_cast<PhysicsAdapter*>(&g_advanced) : &g_simple;
}

} // namespace mm
