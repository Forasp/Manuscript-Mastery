// Bliss Engine — Phase 0 unit tests (tiny zero-dependency harness).
#include "../engine/core/no_dialogs.h"   // headless: an abort prints and exits, never a dialog
#include "../engine/core/heap.h"
#include "../engine/core/engine.h"
#include "../engine/core/prof.h"
#include "../engine/events/event_bus.h"
#include "../engine/fpmath/fp.h"
#include "../engine/fpmath/quat.h"
#include "../engine/scene/entity.h"
#include "../engine/scene/components.h"
#include "../engine/sim/collision.h"
#include "../engine/scene/raycast.h"
#include "../engine/scene/region.h"
#include "../engine/core/sort.h"
#include "../engine/core/datatable.h"
#include "../engine/core/lz.h"
#include "../engine/core/delta.h"
#include "../engine/core/save_file.h"
#include "../engine/input/input.h"
#include "../engine/net/lockstep.h"
#include "../engine/ui/ui.h"
#include "../engine/ui/ui_nav.h"

#include <cstdio>
#include <cmath>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>
#include <algorithm>

using namespace bliss;

static int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++g_failures; \
    std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define TEST(name) std::printf("[test] %s\n", name)

#include "test_rigid.h"   // the advanced physics model (needs CHECK / TEST above)

// ---- fpmath -----------------------------------------------------------------
static void test_fp_basics() {
    TEST("fp basics");
    fp a = fp::from_int(6), b = fp::from_int(4);
    CHECK((a * b).to_int() == 24);
    CHECK((a / b) == fp::from_ratio(3, 2));
    CHECK((a - b - b - b) == fp::from_int(-6));
    CHECK(fp_abs(fp::from_int(-7)) == fp::from_int(7));
    CHECK(fp_lerp(fp_zero, fp::from_int(10), fp::from_ratio(1, 2)) == fp::from_int(5));
    // Negative multiply keeps exact semantics.
    CHECK((fp::from_int(-3) * fp::from_ratio(1, 2)) == fp::from_ratio(-3, 2));
}

// fp division and from_ratio divide an i128 (the dividend is shifted past 64 bits), which
// compiles to a call into the toolchain's builtins (__divti3 / __udivti3). On Windows those are
// NOT in the MSVC runtime and the build links clang's compiler-rt for them (CMakeLists.txt ▸
// WINDOWS NATIVE). volatile inputs keep the compiler from folding the calls away, so this
// test fails to LINK, loudly, on a toolchain that lacks them, and pins the answers where it has them.
static void test_fp_wide_division() {
    TEST("fp: 128-bit division (toolchain builtins) gives exact answers");
    volatile i64 big = 0x7FFFFFFFLL, neg = -1234567LL, den = 7;
    fp a = fp::from_int(i32(big)), n = fp::from_int(i32(neg)), d = fp::from_int(i32(den));
    CHECK((a / d).raw == ((i64(0x7FFFFFFF) << 32) / 7));
    CHECK((n / d).raw == (i64(-1234567) * fp::ONE_RAW) / 7);      // truncates toward zero
    CHECK(fp::from_ratio(i64(big), i64(den)).raw == ((i64(0x7FFFFFFF) << 32) / 7));
    // unsigned: isqrt128 of a value past 2^64
    CHECK(fp_sqrt(fp::from_int(i32(big))).to_int() == 46340);  // floor(sqrt(2^31 - 1))
}

static void test_fp_sqrt() {
    TEST("fp sqrt exactness");
    CHECK(fp_sqrt(fp::from_int(144)) == fp::from_int(12));
    CHECK(fp_sqrt(fp::from_int(2)).raw == 0x16A09E667LL);  // sqrt(2) fp32.32, floor
    CHECK(fp_sqrt(fp_zero) == fp_zero);
    // sqrt is monotonic (spot lattice).
    fp prev = fp_zero;
    for (int i = 1; i < 2000; ++i) {
        fp s = fp_sqrt(fp::from_ratio(i, 7));
        CHECK(s >= prev);
        prev = s;
    }
}

static void test_fp_trig() {
    TEST("fp trig LUT");
    CHECK(fp_sin(0) == fp_zero);
    CHECK(fp_sin(0x40000000u) == fp_one);              // sin(90°) == 1 exactly
    CHECK(fp_sin(0x80000000u) == fp_zero);             // sin(180°)
    CHECK(fp_cos(0) == fp_one);
    // Accuracy vs libm (allowed only in tests): < 1e-5 across the circle.
    for (u32 i = 0; i < 10000; ++i) {
        bam32 ang = i * 429496u;                        // sweep the u32 range
        double ref = std::sin(2.0 * M_PI * double(ang) / 4294967296.0);
        double got = double(fp_sin(ang).raw) / 4294967296.0;
        CHECK(std::fabs(ref - got) < 1e-5);
    }
    // Odd symmetry: sin(-x) == -sin(x) on LUT nodes.
    CHECK(fp_sin(0x00100000u * 4).raw == -fp_sin(u32(0) - 0x00100000u * 4).raw);
}

static void test_fp_determinism_golden() {
    TEST("fp determinism (golden hash)");
    // A mixed workload hashed; must be BIT-IDENTICAL on every machine/compiler.
    // If this hash ever changes, sim determinism is broken — do not "fix" the
    // hash, fix the regression.
    u64 h = 1469598103934665603ULL;                     // FNV-1a 64
    auto mix = [&](i64 v) { h = (h ^ u64(v)) * 1099511628211ULL; };
    Pcg32 rng; rng.seed(42, 7);
    fp acc = fp_zero;
    for (int i = 0; i < 5000; ++i) {
        fp r = rng.next_fp01();
        acc += fp_sqrt(r * fp::from_int(1000)) - fp_sin(bam32(rng.next()));
        acc = fp_clamp(acc, fp::from_int(-100000), fp::from_int(100000));
        mix(acc.raw);
    }
    // Captured on first run; verified identical across g++ -O2, clang++ -O0/-O3.
    CHECK(h == 0x2ab914ba8e6170e0ULL);
}

static void test_pcg32() {
    TEST("pcg32 reference stream");
    Pcg32 a, b, c;
    a.seed(12345, 0); b.seed(12345, 0); c.seed(12345, 1);
    bool same = true, diff = false;
    for (int i = 0; i < 100; ++i) {
        u32 va = a.next();
        same &= (va == b.next());
        diff |= (va != c.next());
    }
    CHECK(same);   // same seed+stream → identical
    CHECK(diff);   // different stream → decorrelated
    for (int i = 0; i < 1000; ++i) CHECK(a.next_bounded(37) < 37);
}

// ---- quaternions ------------------------------------------------------------
static bool fp_near(fp a, fp b, i64 eps_raw = 1 << 12) {   // ~1e-6 tolerance
    return fp_abs(a - b).raw <= eps_raw;
}
static bool vec_near(const Vec3fp& a, const Vec3fp& b) {
    return fp_near(a.x, b.x) && fp_near(a.y, b.y) && fp_near(a.z, b.z);
}

static void test_quat_basics() {
    TEST("quat: identity, axis-angle, rotate");
    const Vec3fp X = { fp_one, fp_zero, fp_zero };
    const Vec3fp Y = { fp_zero, fp_one, fp_zero };
    const Vec3fp Z = { fp_zero, fp_zero, fp_one };

    CHECK(q_rotate(Quatfp::identity(), X) == X);       // identity is exact

    // 90° about Z takes X → Y.
    Quatfp qz90 = q_from_axis_angle(Z, 0x40000000u);
    CHECK(vec_near(q_rotate(qz90, X), Y));
    // 90° about Y takes Z → X (right-handed).
    Quatfp qy90 = q_from_axis_angle(Y, 0x40000000u);
    CHECK(vec_near(q_rotate(qy90, Z), X));
    // Unit-ness holds.
    CHECK(fp_near(q_length_sq(qz90), fp_one));
}

static void test_quat_composition() {
    TEST("quat: composition, conjugate, nlerp");
    const Vec3fp X = { fp_one, fp_zero, fp_zero };
    const Vec3fp Z = { fp_zero, fp_zero, fp_one };

    // Two 90° yaws compose to a 180° yaw: X → -X.
    Quatfp q90 = q_from_axis_angle(Z, 0x40000000u);
    Quatfp q180 = q_mul(q90, q90);
    CHECK(vec_near(q_rotate(q180, X), Vec3fp{ -fp_one, fp_zero, fp_zero }));
    // q * q̄ rotates nothing.
    Quatfp qi = q_normalize(q_mul(q90, q_conjugate(q90)));
    CHECK(vec_near(q_rotate(qi, X), X));
    // nlerp endpoints are exact; midpoint of 0°→90° about Z is 45°.
    Quatfp q45 = q_nlerp(Quatfp::identity(), q90, fp::from_ratio(1, 2));
    Vec3fp v45 = q_rotate(q45, X);
    CHECK(fp_near(v45.x, v45.y, 1 << 16));             // x == y at 45°
    CHECK(v45.x > fp_zero && v45.y > fp_zero);
    // Determinism spot-check: axis-angle from LUT nodes is bit-stable.
    Quatfp a = q_from_axis_angle(Z, 0x13370000u);
    Quatfp b = q_from_axis_angle(Z, 0x13370000u);
    CHECK(a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w);
}

// ---- scene graph ------------------------------------------------------------
static void test_scene_hierarchy() {
    TEST("scene: implicit root, transforms compose, hierarchical active");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    u8* region = static_cast<u8*>(heaps.sim().alloc(EntityPool::storage_bytes(32)));
    EntityPool pool;
    pool.init(region, 32);

    const Vec3fp Y = { fp_zero, fp_one, fp_zero };
    // The scene IS its root: top-level objects parent to it implicitly.
    i32 group = pool.create(ENTITY_NONE);              // "no parent" = the scene
    i32 child = pool.create(group);
    CHECK(pool.parent(group) == EntityPool::ROOT);
    CHECK(!pool.is_object(EntityPool::ROOT));          // root is not an object
    CHECK(pool.object_count() == 2);

    // Group yawed 90° about Y at (100,0,-50); child at group-local (0,0,-10):
    // local -Z rotated 90° about Y → -X: child world = (90, 0, -50).
    pool.local(group).pos = { fp::from_int(100), fp_zero, fp::from_int(-50) };
    pool.local(group).rot = q_from_axis_angle(Y, 0x40000000u);
    pool.local(child).pos = { fp_zero, fp_zero, fp::from_int(-10) };
    pool.update_world();
    CHECK(vec_near(pool.world(child).pos,
                   Vec3fp{ fp::from_int(90), fp_zero, fp::from_int(-50) }));

    // Moving the group moves the child (empty parents are real objects).
    pool.local(group).pos.x = fp::from_int(107);
    pool.update_world();
    CHECK(vec_near(pool.world(child).pos,
                   Vec3fp{ fp::from_int(97), fp_zero, fp::from_int(-50) }));

    // Uniform scale composes and scales child offsets.
    pool.local(group).scale = fp::from_int(2);
    pool.update_world();
    CHECK(fp_near(pool.world(child).scale, fp::from_int(2)));

    // Hierarchical active: deactivating the group deactivates the subtree,
    // but the child's own flag survives.
    pool.set_active(group, false);
    pool.update_world();
    CHECK(!pool.active_world(child) && pool.active_self(child));
    pool.set_active(group, true);
    pool.update_world();
    CHECK(pool.active_world(child));
    heaps.shutdown();
}

static void test_scene_lifecycle_determinism() {
    TEST("scene: create/destroy/reparent — free list + traversal deterministic");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    u8* region = static_cast<u8*>(heaps.sim().alloc(EntityPool::storage_bytes(32)));
    EntityPool pool;
    pool.init(region, 32);

    i32 a = pool.create(-1);
    i32 b = pool.create(-1);
    i32 c1 = pool.create(b);
    i32 c2 = pool.create(b);
    u16 gen_b = pool.generation(b);

    // reparent: c1 moves to the END of a's child list; cycles are refused
    CHECK(pool.reparent(c1, a));
    CHECK(!pool.reparent(a, c1));
    CHECK(pool.parent(c1) == a);

    // destroy b's subtree: b and c2 die, slots return LIFO
    pool.destroy(b);
    CHECK(!pool.alive(b) && !pool.alive(c2) && pool.alive(c1));
    CHECK(pool.object_count() == 2);

    // reuse bumps the generation → stale ids detectable
    i32 d = pool.create(-1);
    CHECK(pool.alive(d));
    if (d == b) CHECK(pool.generation(d) != gen_b);

    // traversal is DFS, children in insertion order
    i32 order[8];
    u32 n = pool.traverse(order, 8);
    CHECK(n == pool.object_count());
    CHECK(order[0] == a && order[1] == c1);

    // Sibling order is scene data, so placement must be exact: insert before
    // the index-th child, and report where something sits (an editor needs
    // both to reorder a hierarchy and to UNDO a reparent faithfully).
    i32 p0 = pool.create(-1);
    i32 k0 = pool.create(p0), k1 = pool.create(p0), k2 = pool.create(p0);
    CHECK(pool.child_index(k0) == 0 && pool.child_index(k2) == 2);
    CHECK(pool.reparent_at(k2, p0, 0));                  // move last to front
    CHECK(pool.child_index(k2) == 0 && pool.child_index(k0) == 1 &&
          pool.child_index(k1) == 2);
    CHECK(pool.reparent_at(k2, p0, 1));                  // and back to middle
    CHECK(pool.child_index(k0) == 0 && pool.child_index(k2) == 1);
    CHECK(pool.reparent_at(k0, p0, 99));                 // past the end appends
    CHECK(pool.child_index(k0) == 2);
    heaps.shutdown();
}

static void test_datatable() {
    TEST("datatable: dedup, spec blob layout, round trip");
    static u8 region[DataTable::storage_bytes(64, 4096)];
    DataTable t;
    t.init(region, 64, 4096);
    u32 a = t.add_str("lantern");
    u32 b = t.add_str("barrel");
    CHECK(t.add_str("lantern") == a);          // identical bytes → same index
    CHECK(a != b && t.count() == 2);
    CHECK(std::strcmp(t.get_str(a), "lantern") == 0);

    static u8 blob[4096];
    u32 n = t.write_blob(blob, sizeof(blob));
    CHECK(n == t.blob_size());
    // the director's layout: version 1; 24-bit LE count; LUT offset 20; data offset
    // 20 + 8·count; 8 reserved zero bytes; then 8-byte LUT entries.
    CHECK(blob[0] == 1);
    CHECK((u32(blob[1]) | (u32(blob[2]) << 8) | (u32(blob[3]) << 16)) == 2);
    auto r32 = [&](u32 off) {
        return u32(blob[off]) | (u32(blob[off+1]) << 8) |
               (u32(blob[off+2]) << 16) | (u32(blob[off+3]) << 24);
    };
    CHECK(r32(4) == 20);
    CHECK(r32(8) == 20 + 8 * 2);
    for (int k = 12; k < 20; ++k) CHECK(blob[k] == 0);
    CHECK(r32(20) == r32(8));                  // entry 0 data offset (absolute)
    CHECK(r32(24) == 8);                       // "lantern\0" length
    DataTable t2;
    static u8 region2[DataTable::storage_bytes(64, 4096)];
    t2.init(region2, 64, 4096);
    CHECK(t2.read_blob(blob, n));
    CHECK(t2.count() == 2 && std::strcmp(t2.get_str(b), "barrel") == 0);
}

// The dedup is a hash index (2026-11-26: a scene holding a whole game's rooms has thousands of
// strings). It must find exactly what a scan finds: the lowest index with those bytes.
// SEALED SUBTREES: a sealed subtree is skipped by the compose until something in it is written,
// and every world transform is the full pass's after every kind of write
static void test_sealed_subtrees() {
    TEST("scene: sealed subtrees skip the compose, and every write (local, active, reparent, create, destroy) still lands");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    u8* region = static_cast<u8*>(heaps.sim().alloc(EntityPool::storage_bytes(64)));
    static EntityPool pool;
    pool.init(region, 64);
    auto at = [](int x) { return Vec3fp{ fp::from_int(x), fp_zero, fp_zero }; };
    const i32 awake = pool.create(ENTITY_NONE), region_root = pool.create(ENTITY_NONE);
    pool.local(region_root).pos = at(100);
    i32 rack = pool.create(region_root), bodies[8];
    pool.local(rack).pos = at(5);
    for (int k = 0; k < 8; ++k) { bodies[k] = pool.create(rack); pool.local(bodies[k]).pos = at(k); }
    const i32 mover = pool.create(awake);
    pool.update_world();
    CHECK(pool.worlds_match_full() && pool.world(bodies[3]).pos.x == fp::from_int(108));
    pool.set_sealed(region_root, true);
    pool.local(mover).pos = at(1);                     // a write outside the sealed room
    pool.update_world();
    CHECK(pool.last_skipped() == 1 && pool.last_composed() == 3 && pool.worlds_match_full());
    // reads do not mark
    fp sum = fp_zero;
    for (int k = 0; k < 8; ++k) sum = sum + pool.local_c(bodies[k]).pos.x;
    pool.update_world();
    CHECK(pool.last_skipped() == 1 && sum == fp::from_int(28));
    // a write inside it: walked, composed
    pool.local(bodies[5]).pos = at(50);
    pool.update_world();
    CHECK(pool.last_skipped() == 0 && pool.world(bodies[5]).pos.x == fp::from_int(155) && pool.worlds_match_full());
    pool.update_world();
    CHECK(pool.last_skipped() == 1);                   // and sealed again after
    // the sealed root itself moved: its parent world changed for everything under it
    pool.local(region_root).pos = at(200);
    pool.update_world();
    CHECK(pool.world(bodies[0]).pos.x == fp::from_int(205) && pool.worlds_match_full());
    // active, reparent in and out, create, destroy — each inside the sealed room
    pool.set_active(rack, false);
    pool.update_world();
    CHECK(!pool.active_world(bodies[2]) && pool.worlds_match_full());
    pool.set_active(rack, true);
    pool.reparent(mover, bodies[1]);                    // into the room
    pool.update_world();
    CHECK(pool.active_world(bodies[2]) && pool.world(mover).pos.x == fp::from_int(207) && pool.worlds_match_full());
    pool.reparent(mover, awake);                       // and out
    const i32 born = pool.create(bodies[7]);
    pool.local(born).pos = at(3);
    pool.update_world();
    CHECK(pool.world(born).pos.x == fp::from_int(215) && pool.world(mover).pos.x == fp::from_int(1) && pool.worlds_match_full());
    pool.destroy(bodies[6]);
    pool.update_world();
    CHECK(pool.worlds_match_full() && pool.last_skipped() == 0);
    pool.update_world();
    CHECK(pool.last_skipped() == 1);
    // more writes than the barrier lists: the compose walks everything, and still matches
    for (int r = 0; r < 3; ++r) for (int k = 0; k < 8; ++k) if (k != 6) pool.local(bodies[k]).pos = at(k + r);
    pool.update_world();
    CHECK(pool.worlds_match_full());
    // a world stamp moves only when the world does
    const u32 s0 = pool.world_stamp(bodies[0]);
    pool.update_world();
    CHECK(pool.world_stamp(bodies[0]) == s0);
    pool.local(bodies[0]).pos = at(9);
    pool.update_world();
    CHECK(pool.world_stamp(bodies[0]) > s0);
    // unsealed: an ordinary compose again
    pool.set_sealed(region_root, false);
    pool.update_world();
    CHECK(pool.last_skipped() == 0 && pool.worlds_match_full());

    // PAST THE LIST: a library built in one go writes more objects than the barrier lists. The
    // compose walks everything, and after it one write in a sealed room must still be seen
    // (the unlisted marks used to stay set and hide the next write: a 20,000-book library)
    constexpr u32 BIG = 12000;
    u8* big_region = static_cast<u8*>(heaps.sim().alloc(EntityPool::storage_bytes(BIG + 8)));
    static EntityPool big;
    big.init(big_region, BIG + 8);
    const i32 hall = big.create(ENTITY_NONE);
    i32 last = -1;
    for (u32 i = 0; i < BIG; ++i) { last = big.create(hall); big.local(last).pos = at(int(i % 100)); }
    big.update_world();
    big.set_sealed(hall, true);
    big.update_world();
    CHECK(big.last_skipped() == 1 && big.worlds_match_full());
    big.local(last).pos = at(500);
    big.update_world();
    CHECK(big.world(last).pos.x == fp::from_int(500) && big.worlds_match_full());
}

// THE CHANGE LOG (web perf): every object whose world a compose changed is logged, in stamp
// order, once per compose that changed it; a reader that follows the log sees exactly the objects
// a walk over every stamp would; past CHANGE_LOG the ring has overrun (the reader walks)
static void test_change_log() {
    TEST("scene: the change log names exactly what each compose changed (compose, subtree, overrun); instance_index");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    constexpr u32 CAP = EntityPool::CHANGE_LOG + 64;
    u8* region = static_cast<u8*>(heaps.sim().alloc(EntityPool::storage_bytes(CAP)));
    static EntityPool pool;
    pool.init(region, CAP);
    auto at = [](int x) { return Vec3fp{ fp::from_int(x), fp_zero, fp_zero }; };
    const i32 region_root = pool.create(ENTITY_NONE), rack = pool.create(region_root), other = pool.create(ENTITY_NONE);
    i32 bodies[16];
    for (int k = 0; k < 16; ++k) { bodies[k] = pool.create(rack); pool.local(bodies[k]).pos = at(k); }
    pool.update_world();
    // what changed since `from`, as a set, against a walk over every stamp newer than `stamp`
    auto logged = [&](u64 from) { std::vector<i32> v; for (u64 k = from; k < pool.change_count(); ++k) v.push_back(pool.changed_at(k)); std::sort(v.begin(), v.end()); v.erase(std::unique(v.begin(), v.end()), v.end()); return v; };
    auto stamped = [&](u32 after) { std::vector<i32> v; for (u32 i = 1; i < pool.high_index(); ++i) if (pool.alive(i32(i)) && pool.world_stamp(i32(i)) > after) v.push_back(i32(i)); return v; };
    CHECK(pool.change_count() == 19);                 // the first compose: everything
    u64 pos = pool.change_count();
    u32 st = pool.compose_count();
    pool.local(bodies[3]).pos = at(40);                 // one book
    pool.update_world();
    CHECK(logged(pos) == std::vector<i32>{ bodies[3] } && logged(pos) == stamped(st));
    pos = pool.change_count(); st = pool.compose_count();
    pool.local(rack).pos = at(2);                     // the shelf: it and every book under it
    pool.local(other).pos = at(9);
    pool.update_world();
    CHECK(logged(pos).size() == 18 && logged(pos) == stamped(st));
    pos = pool.change_count(); st = pool.compose_count();
    pool.update_world();                               // nothing written: nothing logged
    CHECK(pool.change_count() == pos);
    pool.local(bodies[5]).pos = at(77);                 // two composes, one read
    pool.update_world();
    pool.local(bodies[6]).pos = at(78);
    pool.update_world_subtree(bodies[6]);
    CHECK(logged(pos) == stamped(st) && logged(pos).size() == 2);
    // an overrun: more changed than the ring holds; a reader that far behind must walk
    pos = pool.change_count();
    i32 many = -1;
    for (u32 i = 0; i < EntityPool::CHANGE_LOG + 8; ++i) { many = pool.create(other); pool.local(many).pos = at(int(i)); }
    pool.update_world();
    CHECK(pool.change_count() - pos > EntityPool::CHANGE_LOG);
    CHECK(pool.changed_at(pool.change_count() - 1) == many);   // the ring holds the newest

    // ComponentSystem::instance_index: the instance (attach order) of e, kept through a detach
    ComponentSystem cs;
    cs.init(&heaps.sim(), &pool, CAP);
    ComponentTypeDef d{};
    d.name = "IndexComp"; d.state_size = 4; d.capacity = 8;
    const int t = cs.register_type(d);
    CHECK(t >= 0);
    CHECK(cs.attach(u32(t), bodies[0]) == 0 && cs.attach(u32(t), bodies[1]) == 1 && cs.attach(u32(t), bodies[2]) == 2);
    CHECK(cs.instance_index(u32(t), bodies[1]) == 1 && cs.instance_index(u32(t), bodies[9]) == -1);
    const u32 lv = cs.layout_version();
    cs.detach(u32(t), bodies[0]);                       // the last instance moves into slot 0
    CHECK(cs.layout_version() != lv);
    CHECK(cs.instance_index(u32(t), bodies[0]) == -1 && cs.instance_index(u32(t), bodies[2]) == 0 &&
          cs.instance_entity(u32(t), u32(cs.instance_index(u32(t), bodies[1]))) == bodies[1]);
    CHECK(cs.instance_index(u32(t), -1) == -1 && cs.instance_index(u32(99), bodies[1]) == -1);
}

// THE ENTITY -> INSTANCE MAP, DENSE AND SPARSE (2026-12-08): a small pool's map is an open-addressed
// table, a big one's an array over every object. Thousands of random attaches, detaches (swap-removes),
// a sort and a clear on one of each, against a reference: has / instance_index / state / instance_entity
// agree at every step, and the sparse type takes far less of the heap than the dense one.
static void test_component_maps() {
    TEST("components: the entity map, dense and sparse, under random attach/detach/sort/clear against a reference");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    constexpr u32 CAP = 4096;
    u8* region = static_cast<u8*>(heaps.sim().alloc(EntityPool::storage_bytes(CAP)));
    static EntityPool pool;
    pool.init(region, CAP);
    std::vector<i32> ents;
    for (u32 k = 0; k < CAP - 8; ++k) ents.push_back(pool.create(ENTITY_NONE));
    ComponentSystem cs;
    cs.init(&heaps.sim(), &pool, CAP);
    ComponentTypeDef ds{}; ds.name = "SparseComp"; ds.state_size = 8; ds.capacity = 24;      // 2 x 24 -> 64 slots, 512 B: sparse (<= a 16th of the 16 KB dense map)
    ComponentTypeDef dd{}; dd.name = "DenseComp";  dd.state_size = 8; dd.capacity = 2048;    // dense
    const int ts = cs.register_type(ds), td = cs.register_type(dd);
    CHECK(ts >= 0 && td >= 0);
    CHECK(cs.pool_bytes(u32(ts)) < usize(CAP) * 4);          // no entity_cap-sized array (that alone is 16 KB)
    CHECK(cs.pool_bytes(u32(td)) >= usize(CAP) * 4);
    u32 seed = 12345;
    auto rnd = [&]() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; };
    for (int t : { ts, td }) {
        const u32 cap = t == ts ? ds.capacity : dd.capacity;
        std::map<i32, u32> ref;                                   // entity -> its value
        auto check_all = [&]() {
            bool ok = cs.instance_count(u32(t)) == ref.size();
            for (u32 i = 0; ok && i < cs.instance_count(u32(t)); ++i) {
                const i32 e = cs.instance_entity(u32(t), i);
                ok = ref.count(e) && cs.instance_index(u32(t), e) == i32(i) &&
                     *static_cast<const u32*>(cs.state_c(u32(t), e)) == ref[e];
            }
            for (int k = 0; ok && k < 64; ++k) {                  // some that are not attached
                const i32 e = ents[rnd() % ents.size()];
                ok = ref.count(e) ? cs.has(u32(t), e) : (!cs.has(u32(t), e) && cs.state_c(u32(t), e) == nullptr && cs.instance_index(u32(t), e) == -1);
            }
            return ok;
        };
        bool ok = true;
        for (int step = 0; step < 20000 && ok; ++step) {
            const i32 e = ents[rnd() % (t == ts ? 300 : ents.size())];    // the sparse one: a few hundred, so they collide
            if (rnd() % 3 && ref.size() < cap) {
                if (!ref.count(e)) { ok = cs.attach(u32(t), e) >= 0; const u32 v = rnd(); *static_cast<u32*>(cs.state(u32(t), e)) = v; ref[e] = v; }
                else ok = cs.attach(u32(t), e) == -1;                  // one per object
            } else if (ref.count(e)) { cs.detach(u32(t), e); ref.erase(e); }
            if (step % 997 == 0) ok = ok && check_all();
            if (step == 10000) { cs.sort_by_entity(u32(t)); ok = ok && check_all(); }
        }
        CHECK(ok && check_all());
        // full, then refused
        while (ref.size() < cap) { const i32 e = ents[rnd() % ents.size()]; if (!ref.count(e)) { CHECK(cs.attach(u32(t), e) >= 0); ref[e] = 0; *static_cast<u32*>(cs.state(u32(t), e)) = 0; } }
        { i32 e = -1; for (i32 x : ents) if (!ref.count(x)) { e = x; break; } CHECK(e >= 0 && cs.attach(u32(t), e) == -1); }
        CHECK(check_all());
        // every one detached in a random order: the table's deletions shift back without losing any
        std::vector<i32> order; for (auto& kv : ref) order.push_back(kv.first);
        for (usize k = order.size(); k > 1; --k) std::swap(order[k - 1], order[rnd() % k]);
        bool ok2 = true;
        for (usize k = 0; k < order.size(); ++k) {
            cs.detach(u32(t), order[k]); ref.erase(order[k]);
            if (k % 7 == 0) ok2 = ok2 && check_all();
        }
        CHECK(ok2 && cs.instance_count(u32(t)) == 0);
        // and a clear
        for (u32 k = 0; k < cap / 2; ++k) CHECK(cs.attach(u32(t), ents[k]) >= 0);
        cs.clear();
        bool none = true;
        for (u32 k = 0; k < cap; ++k) none = none && !cs.has(u32(t), ents[k]);
        CHECK(none && cs.instance_count(u32(ts)) == 0 && cs.instance_count(u32(td)) == 0);
        ref.clear();
    }
}

// THE SAVE FILE (engine/core/save_file.h): round trips packed and stored; ANY single flipped bit,
// any cut, is refused as damaged; a newer version, another game, not-a-save are named
static void test_save_file() {
    TEST("save file: packed / stored round trips; every flipped bit and every cut refused; newer, other game, not a save");
    // the CRC-32 everyone agrees on
    const char* q = "123456789";
    CHECK(crc32_ieee(reinterpret_cast<const u8*>(q), 9) == 0xCBF43926u);
    // a save-shaped payload: records that repeat, and some noise
    std::vector<u8> pay;
    for (int i = 0; i < 6000; ++i) { pay.push_back(u8(i % 7)); pay.push_back(u8((i * 37) >> 3)); pay.push_back(0); pay.push_back(0); }
    const std::vector<u8> f = save_file_encode(pay.data(), pay.size(), "demo", "Chapter 3 \xc2\xb7 12 h 04 m", 1764000000000ull);
    SaveFileInfo info; std::vector<u8> back;
    CHECK(save_file_decode(f.data(), f.size(), &info, &back) == SAVEF_OK && back == pay);
    CHECK(info.packed && f.size() < pay.size() && info.game == "demo" && info.label == "Chapter 3 \xc2\xb7 12 h 04 m");
    CHECK(info.saved_at_ms == 1764000000000ull && info.raw_len == pay.size() && info.version == SAVE_FILE_VERSION);
    CHECK(save_file_encode(pay.data(), pay.size(), "demo", "Chapter 3 \xc2\xb7 12 h 04 m", 1764000000000ull) == f);   // deterministic
    // incompressible bytes are stored, not packed
    std::vector<u8> noise(2000); u32 x = 12345; for (auto& b : noise) { x = x * 1103515245u + 12345u; b = u8(x >> 24); }
    const std::vector<u8> g = save_file_encode(noise.data(), noise.size(), "", "", 0);
    CHECK(save_file_decode(g.data(), g.size(), &info, &back) == SAVEF_OK && back == noise && !info.packed);
    // tiny and empty
    const std::vector<u8> e = save_file_encode(nullptr, 0, "demo", "", 0);
    CHECK(save_file_decode(e.data(), e.size(), &info, &back) == SAVEF_OK && back.empty());
    // every single flipped bit of the packed file is caught (the magic's flips: not a save)
    int caught = 0, total = 0;
    for (usize i = 0; i < f.size(); i += (i < 64 ? 1 : 37))
        for (int bit = 0; bit < 8; bit += (i < 64 ? 1 : 3)) {
            std::vector<u8> d = f; d[i] ^= u8(1u << bit); ++total;
            const int r = save_file_decode(d.data(), d.size(), nullptr, &back);
            if (r == SAVEF_DAMAGED || (i < 4 && r == SAVEF_NOT_A_SAVE)) ++caught;
        }
    CHECK(caught == total);
    // every cut short
    bool cuts = true;
    for (usize n = 0; n < f.size(); n += (n < 64 ? 1 : 101)) { const int r = save_file_decode(f.data(), n, nullptr, nullptr); cuts = cuts && r != SAVEF_OK; }
    CHECK(cuts);
    CHECK(save_file_decode(reinterpret_cast<const u8*>("PK\x03\x04 a zip, not a save"), 24, nullptr, nullptr) == SAVEF_NOT_A_SAVE);
    // a newer version (re-checksummed, so only the version is wrong)
    std::vector<u8> nv = f; nv[4] = 9;
    const u32 c = crc32_ieee(nv.data(), nv.size() - 4);
    for (int k = 0; k < 4; ++k) nv[nv.size() - 4 + usize(k)] = u8(c >> (8 * k));
    CHECK(save_file_decode(nv.data(), nv.size(), nullptr, nullptr) == SAVEF_NEWER);
    // another game's
    save_file_decode(f.data(), f.size(), &info, nullptr);
    CHECK(save_check_game(info, "demo") == SAVEF_OK && save_check_game(info, "other") == SAVEF_OTHER_GAME && save_check_game(info, "") == SAVEF_OK);
    CHECK(std::strstr(save_file_error_text(SAVEF_OTHER_GAME), "different game") != nullptr);
}

// delta (engine/core/delta.h): a snapshot as the bytes that differ from a baseline. Exact round
// trips for the shapes play makes — the same, fields changed in place, an object added or removed
// (everything after it shifted), nothing in common, an empty baseline — small where they share,
// and a decoder that refuses bad bytes.
static void test_delta() {
    TEST("delta: exact round trips (same, edited in place, shifted by an insert or a removal, unrelated, empty), small where shared, refuses malformed input");
    u32 seed = 777;
    auto rnd = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
    // a snapshot-shaped baseline: records of 96 bytes, mostly zeros and small ints, each a little different
    std::vector<u8> base(96 * 4000);
    for (usize r = 0; r < 4000; ++r) {
        u8* q = base.data() + r * 96;
        std::memset(q, 0, 96);
        const u32 id = u32(r) * 2654435761u;
        std::memcpy(q, &id, 4);
        for (int k = 0; k < 6; ++k) q[8 + k * 8] = u8(rnd() & 31);
        q[90] = u8(r);
    }
    auto round = [&](const std::vector<u8>& b, const std::vector<u8>& t, usize* ops_n) {
        std::vector<u8> ops;
        delta_encode(b.data(), b.size(), t.data(), t.size(), ops);
        if (ops_n) *ops_n = ops.size();
        std::vector<u8> back(t.size() + 1, 0xCD);
        if (!delta_decode(b.data(), b.size(), ops.data(), ops.size(), back.data(), t.size())) return false;
        return back[t.size()] == 0xCD && std::memcmp(back.data(), t.data(), t.size()) == 0;
    };
    usize n_same = 0, n_edit = 0, n_ins = 0, n_del = 0, n_rand = 0;
    CHECK(round(base, base, &n_same) && n_same < 16);                      // the same: one copy
    std::vector<u8> edit = base;                                           // 200 fields changed in place
    for (int k = 0; k < 200; ++k) { const usize at = (rnd() % 4000) * 96 + 8 + 8 * (rnd() % 6); edit[at] ^= 0x5A; edit[at + 1] = u8(rnd()); }
    CHECK(round(base, edit, &n_edit) && n_edit < 200 * 12);
    std::vector<u8> ins = edit;                                            // an object added mid-way: everything after shifted
    std::vector<u8> extra(37);
    for (auto& b : extra) b = u8(rnd());
    ins.insert(ins.begin() + 96 * 1500 + 13, extra.begin(), extra.end());
    CHECK(round(base, ins, &n_ins) && n_ins < n_edit + 200);
    std::vector<u8> del = base;                                            // one removed: everything after shifted back
    del.erase(del.begin() + 96 * 2500, del.begin() + 96 * 2501);
    CHECK(round(base, del, &n_del) && n_del < 64);
    std::vector<u8> unrelated(base.size());
    for (auto& b : unrelated) b = u8(rnd());
    CHECK(round(base, unrelated, &n_rand) && n_rand >= unrelated.size());  // nothing to copy: all literal
    CHECK(round(std::vector<u8>(), edit, nullptr));                        // no baseline at all
    CHECK(round(base, std::vector<u8>(), nullptr));                        // nothing to send
    std::printf("  delta of a %zu-byte baseline: same %zu bytes, 200 fields edited %zu, + an insert %zu, a removal %zu, unrelated %zu\n",
                base.size(), n_same, n_edit, n_ins, n_del, n_rand);
    // malformed: truncated, a copy outside the baseline, the wrong length
    std::vector<u8> ops;
    delta_encode(base.data(), base.size(), edit.data(), edit.size(), ops);
    std::vector<u8> out(edit.size());
    CHECK(!delta_decode(base.data(), base.size(), ops.data(), ops.size() - 1, out.data(), out.size()));
    CHECK(!delta_decode(base.data(), base.size(), ops.data(), ops.size(), out.data(), out.size() - 1));
    CHECK(!delta_decode(base.data(), base.size() / 2, ops.data(), ops.size(), out.data(), out.size()));
    const u8 bad[] = { 0x03, 0xFE, 0xFF, 0xFF, 0x7F };                    // copy 1 byte from far outside
    CHECK(!delta_decode(base.data(), base.size(), bad, sizeof(bad), out.data(), 1));
    CHECK(delta_hash(base.data(), base.size()) != delta_hash(edit.data(), edit.size()));
}

// lz: exact round trips on what a snapshot looks like, and a decoder that refuses bad bytes
static void test_lz() {
    TEST("lz: exact round trips (zeros, records, noise, tiny), packs a snapshot-shaped buffer, refuses malformed input");
    auto round = [](const std::vector<u8>& in, usize* packed) {
        std::vector<u8> z(lz_bound(in.size())), back(in.size() + 1, 0xCD);
        const usize zn = lz_compress(in.data(), in.size(), z.data(), z.size());
        if (packed) *packed = zn;
        if (!zn) return false;
        if (!lz_decompress(z.data(), zn, back.data(), in.size())) return false;
        if (back[in.size()] != 0xCD) return false;             // nothing past the expected length
        return std::memcmp(back.data(), in.data(), in.size()) == 0;
    };
    u32 seed = 12345;
    auto rnd = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
    for (usize n : { usize(0), usize(1), usize(3), usize(4), usize(5), usize(17), usize(300) }) {
        std::vector<u8> v(n);
        for (auto& b : v) b = u8(rnd());
        CHECK(round(v, nullptr));
        std::vector<u8> zeros(n, 0);
        CHECK(round(zeros, nullptr));
    }
    std::vector<u8> zeros(1 << 20, 0);
    usize zp = 0;
    CHECK(round(zeros, &zp) && zp < 8192);                     // a megabyte of zeros is a few KB
    std::vector<u8> noise(200000);
    for (auto& b : noise) b = u8(rnd());
    usize np = 0;
    CHECK(round(noise, &np) && np <= lz_bound(noise.size()));
    // snapshot-shaped: 20,000 records of 504 bytes, mostly zero, a few fields varying
    std::vector<u8> recs(usize(20000) * 504, 0);
    for (usize r = 0; r < 20000; ++r) {
        u8* p = recs.data() + r * 504;
        const u32 a = u32(r * 34), b = 450, c = u32(r % 50);
        std::memcpy(p, &b, 4); std::memcpy(p + 40, &a, 4); std::memcpy(p + 44, &c, 4);
        for (int k = 0; k < 16; ++k) p[60 + k * 4] = 0xFF;            // empty touch slots (-1)
    }
    usize rp = 0;
    CHECK(round(recs, &rp) && rp * 8 < recs.size());
    // overlapping matches longer than their offset, at the very end of the input
    std::vector<u8> tail(1000, 7);
    tail[0] = 1;
    CHECK(round(tail, nullptr));
    // the same input packs to the same bytes
    std::vector<u8> z1(lz_bound(recs.size())), z2(lz_bound(recs.size()));
    CHECK(lz_compress(recs.data(), recs.size(), z1.data(), z1.size()) ==
          lz_compress(recs.data(), recs.size(), z2.data(), z2.size()) && z1 == z2);
    // too small an output buffer is refused, not overrun
    std::vector<u8> small(16);
    CHECK(lz_compress(noise.data(), noise.size(), small.data(), small.size()) == 0);
    // malformed: every truncation, a wrong expected length, a bad offset, garbage
    std::vector<u8> z(lz_bound(recs.size()));
    const usize zn = lz_compress(recs.data(), 5000, z.data(), z.size());
    std::vector<u8> out(5000);
    bool refused = true;
    for (usize cut = 0; cut < zn; ++cut) refused = refused && !lz_decompress(z.data(), cut, out.data(), 5000);
    CHECK(refused);
    CHECK(!lz_decompress(z.data(), zn, out.data(), 4999));
    CHECK(!lz_decompress(z.data(), zn, out.data(), 5001));
    const u8 bad_off[] = { 0x10, 'a', 0x09, 0x00 };             // one literal, then a match 9 back
    CHECK(!lz_decompress(bad_off, sizeof(bad_off), out.data(), 100));
    bool no_crash = true;
    for (int t = 0; t < 2000; ++t) {
        u8 g[64];
        for (auto& b : g) b = u8(rnd());
        no_crash = no_crash && (lz_decompress(g, 1 + rnd() % 64, out.data(), 1 + rnd() % 5000) || true);
    }
    CHECK(no_crash);
}

// THE TABLE GROWS: a small growable table gives the same indices, the same dedup and the same
// blob as one booted big enough, and never moves a payload it handed out
static void test_datatable_grows() {
    TEST("datatable: grows past its boot size, pointers stable, indices and blob as a big table's, bounded");
    constexpr u32 N = 30000;
    static u8 small_region[DataTable::storage_bytes(64, 1024)];
    static u8 big_region[DataTable::storage_bytes(N + 8, 4 * 1024 * 1024)];
    DataTable s, b;
    s.init(small_region, 64, 1024);
    s.set_growable(1u << 20, usize(64) << 20);
    b.init(big_region, N + 8, 4 * 1024 * 1024);
    char nm[96];
    bool same = true;
    std::vector<const char*> held;
    for (u32 i = 0; i < N; ++i) {
        std::snprintf(nm, sizeof(nm), i % 5 == 0 ? "Region %02u rack %02u body %05u with a long label to fill chunks"
                                                 : "Region %02u rack %02u body %05u", i % 32, (i / 50) % 20, i);
        const u32 a = s.add_str(nm), c = b.add_str(nm);
        same = same && a == c && a == i;
        held.push_back(s.get_str(a));
        if (i % 7 == 0) {
            const u32 d = s.add_str("Region 00 rack 00 body 00000 with a long label to fill chunks");
            same = same && d == 0;
        }
    }
    CHECK(same && s.count() == N && b.count() == N && s.refused() == 0 && s.grown() > 4);
    bool stable = true;                          // every pointer handed out still reads its string
    for (u32 i = 0; i < N; ++i) stable = stable && std::strcmp(held[i], s.get_str(i)) == 0 && held[i] == s.get_str(i);
    CHECK(stable);
    static u8 b1[20 + 8 * (N + 8) + 4 * 1024 * 1024], b2[sizeof(b1)];
    const u32 n1 = s.write_blob(b1, sizeof(b1)), n2 = b.write_blob(b2, sizeof(b2));
    CHECK(n1 && n1 == n2 && std::memcmp(b1, b2, n1) == 0);       // byte-identical
    // a small growable table reads the big blob back, and keeps the first of a repeat
    static u8 r_region[DataTable::storage_bytes(16, 256)];
    DataTable r;
    r.init(r_region, 16, 256);
    r.set_growable(1u << 20, usize(64) << 20);
    CHECK(r.read_blob(b1, n1) && r.count() == N && std::strcmp(r.get_str(N - 1), s.get_str(N - 1)) == 0);
    CHECK(r.add_str(s.get_str(12345)) == 12345 && r.count() == N);
    // clear() keeps the chunks: refilling reuses them, and a re-init gives them back
    const u32 g = s.grown();
    s.clear();
    for (u32 i = 0; i < 1000; ++i) { std::snprintf(nm, sizeof(nm), "again %05u", i); s.add_str(nm); }
    CHECK(s.count() == 1000 && s.grown() == g);
    // bounded: past its limit it refuses, and says so in refused()
    static u8 l_region[DataTable::storage_bytes(16, 256)];
    DataTable l;
    l.init(l_region, 16, 256);
    l.set_growable(100, 4096);
    u32 last = 0;
    for (u32 i = 0; i < 200; ++i) { std::snprintf(nm, sizeof(nm), "s%04u", i); last = l.add_str(nm); }
    CHECK(l.count() == 100 && l.refused() == 100 && last == DATATABLE_NO_ENTRY);
    // not growable: exactly the old behaviour
    static u8 f_region[DataTable::storage_bytes(16, 256)];
    DataTable f;
    f.init(f_region, 16, 256);
    for (u32 i = 0; i < 20; ++i) { std::snprintf(nm, sizeof(nm), "f%04u", i); f.add_str(nm); }
    CHECK(f.count() == 16 && f.refused() == 4 && f.grown() == 0);
}

static void test_datatable_scale() {
    TEST("datatable: hashed dedup at 20k entries, read_blob keeps the first of a repeat");
    constexpr u32 N = 20000, CAP = N + 1, BYTES = 512 * 1024;
    static u8 region[DataTable::storage_bytes(CAP, BYTES)];
    DataTable t;
    t.init(region, CAP, BYTES);
    char s[32];
    bool ok = true;
    for (u32 i = 0; i < N; ++i) { std::snprintf(s, sizeof(s), "Region %02u body %05u", i % 31, i); ok = ok && t.add_str(s) == i; }
    CHECK(ok && t.count() == N);
    ok = true;
    for (u32 i = 0; i < N; i += 7) { std::snprintf(s, sizeof(s), "Region %02u body %05u", i % 31, i); ok = ok && t.add_str(s) == i; }
    CHECK(ok && t.count() == N);                     // every repeat found, nothing added
    CHECK(t.add_str("one more") == N);
    CHECK(t.add_str("over the cap") == DATATABLE_NO_ENTRY);
    // round trip: the reloaded table's index finds the same entries
    static u8 blob[20 + 8 * CAP + BYTES];
    const u32 n = t.write_blob(blob, sizeof(blob));
    CHECK(n == t.blob_size());
    static u8 region2[DataTable::storage_bytes(CAP, BYTES)];
    DataTable t2;
    t2.init(region2, CAP, BYTES);
    CHECK(t2.read_blob(blob, n) && t2.count() == CAP);
    std::snprintf(s, sizeof(s), "Region %02u body %05u", 12345u % 31, 12345u);
    CHECK(t2.add_str(s) == 12345 && t2.add_str("one more") == N);
    // a blob that repeats a payload (entry 1 = entry 0's bytes): dedup answers entry 0
    static u8 r3[DataTable::storage_bytes(8, 256)];
    DataTable t3;
    t3.init(r3, 8, 256);
    t3.add_str("x"); t3.add_str("y");
    static u8 b3[256];
    const u32 n3 = t3.write_blob(b3, sizeof(b3));
    std::memcpy(b3 + 28, b3 + 20, 8);                // LUT entry 1 := LUT entry 0
    CHECK(t3.read_blob(b3, n3) && t3.count() == 2 && std::strcmp(t3.get_str(1), "x") == 0);
    CHECK(t3.add_str("x") == 0 && t3.add_str("y") == 2);
}

// ---- component system -------------------------------------------------------
struct TestCompState {                          // field prefix + runtime
    i32 power = 0, mode = 0;
    i32 runtime_acc = 0;
};
static int g_tc_events[64];
static int g_tc_event_n = 0;
static void tc_log(int v) { if (g_tc_event_n < 64) g_tc_events[g_tc_event_n++] = v; }

static void test_component_system() {
    TEST("components: attach defaults, lifecycle order, hash coverage");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    u8* region = static_cast<u8*>(heaps.sim().alloc(EntityPool::storage_bytes(32)));
    EntityPool pool;
    pool.init(region, 32);
    ComponentSystem cs;
    cs.init(&heaps.sim(), &pool, 32);

    static const FieldDef FIELDS[] = {
        { "power", 500, 0, 1000, 100 },
        { "mode", 0, 0, 0, 0 },                // unbounded
    };
    ComponentTypeDef d{};
    d.name = "TestComp";
    d.fields = FIELDS; d.field_count = 2;
    d.state_size = sizeof(TestCompState);
    d.capacity = 8;
    d.sim_hashed = true;
    d.on_start = [](i32, void* st) { tc_log(1); (void)st; };
    d.on_enable = [](i32, void*) { tc_log(2); };
    d.on_disable = [](i32, void*) { tc_log(3); };
    d.on_tick = [](i32, void* st, u64) {
        ++static_cast<TestCompState*>(st)->runtime_acc;
        tc_log(4);
    };
    d.on_destroy = [](i32, void*) { tc_log(5); };
    int t = cs.register_type(d);
    CHECK(t >= 0 && cs.find_type("TestComp") == t);

    i32 e = pool.create(-1);
    pool.update_world();
    g_tc_event_n = 0;
    CHECK(cs.attach(u32(t), e) == 0);
    CHECK(cs.attach(u32(t), e) == -1);         // one per object
    CHECK(cs.get_field(u32(t), e, 0) == 500);  // FieldDef default applied
    cs.set_field(u32(t), e, 0, 9999);
    CHECK(cs.get_field(u32(t), e, 0) == 1000); // clamped to max

    // first tick: start → enable → tick, in that order
    cs.tick_all(1);
    CHECK(g_tc_event_n == 3 && g_tc_events[0] == 1 && g_tc_events[1] == 2 &&
          g_tc_events[2] == 4);

    // deactivate → disable fires once, no tick while inactive
    pool.set_active(e, false);
    pool.update_world();
    cs.tick_all(2);
    cs.tick_all(3);
    CHECK(g_tc_event_n == 4 && g_tc_events[3] == 3);

    // hash covers sim_hashed state: same state → same hash, changed → changed
    pool.set_active(e, true);
    pool.update_world();
    cs.tick_all(4);
    u64 h1 = cs.hash(HASH_SEED);
    CHECK(h1 == cs.hash(HASH_SEED));
    cs.set_field(u32(t), e, 1, 42);
    CHECK(cs.hash(HASH_SEED) != h1);

    // detach fires disable + destroy
    g_tc_event_n = 0;
    cs.detach(u32(t), e);
    CHECK(g_tc_event_n == 2 && g_tc_events[0] == 3 && g_tc_events[1] == 5);
    CHECK(!cs.has(u32(t), e) && cs.instance_count(u32(t)) == 0);
    heaps.shutdown();
}

// ---- the display-rate hook --------------------------------------------------
// on_frame is presentation and NOTHING ELSE. The rule it has to keep is that a
// run with the hook firing and a run without it produce the SAME tick hash
// stream, byte for byte — because a display-rate callback that can move the sim
// is a desync between two players with different monitors, arriving silently.
//
// Shaped after test_profiler's determinism argument: off, then ON, then off
// again, and it is the THIRD run that carries the weight. Two runs agreeing
// proves the hook is inert; the third proves turning it on left nothing behind
// — no accumulated drift, no state the second run seeded for the first.
struct FrameSimState {                          // hashed: this is simulation
    i32 speed = 0;
    i32 pos = 0;
};
struct FramePresentState {                      // NOT hashed: this is a picture
    i32 gain = 0;                               // authored field prefix
    float smoothed = 0.f;                       // runtime, display-rate
    i32 calls = 0;
};
static int g_frame_calls = 0;
static int g_frame_sim_writes = 0;

static void run_frame_scenario(u64* hashes, int nframes, bool hooks_on,
                               int* frame_calls) {
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    u8* region = static_cast<u8*>(heaps.sim().alloc(EntityPool::storage_bytes(32)));
    EntityPool pool;
    pool.init(region, 32);
    ComponentSystem cs;
    cs.init(&heaps.sim(), &pool, 32);

    static const FieldDef SIM_FIELDS[] = { { "speed", 3, 0, 100, 1 },
                                           { "pos", 0, 0, 0, 0 } };
    ComponentTypeDef sd{};
    sd.name = "FrameSim";
    sd.fields = SIM_FIELDS; sd.field_count = 2;
    sd.state_size = sizeof(FrameSimState);
    sd.capacity = 8;
    sd.sim_hashed = true;
    sd.on_tick = [](i32, void* st, u64) {
        FrameSimState* s = static_cast<FrameSimState*>(st);
        s->pos += s->speed;                     // the simulation, at 10 Hz
    };
    const int ts = cs.register_type(sd);
    CHECK(ts >= 0);

    static const FieldDef P_FIELDS[] = { { "gain", 7, 0, 100, 1 } };
    ComponentTypeDef pd{};
    pd.name = "FramePresent";
    pd.fields = P_FIELDS; pd.field_count = 1;
    pd.state_size = sizeof(FramePresentState);
    pd.capacity = 8;
    pd.sim_hashed = false;
    pd.on_frame = [](i32, void* st, float dt_ms) {
        FramePresentState* p = static_cast<FramePresentState*>(st);
        // Wall dt, float, runtime half only — the shape every presentation
        // component is meant to have.
        p->smoothed += (float(p->gain) - p->smoothed) * (dt_ms / 1000.f);
        ++p->calls;
        ++g_frame_calls;
    };
    CHECK(cs.register_type(pd) >= 0);

    cs.set_frame_hooks(hooks_on);
    g_frame_calls = 0;

    i32 e = pool.create(-1);
    i32 hidden = pool.create(-1);
    pool.set_active(hidden, false);
    pool.update_world();
    CHECK(cs.attach(u32(ts), e) == 0);
    CHECK(cs.attach(u32(cs.find_type("FramePresent")), e) == 0);
    // An INACTIVE object presents nothing — same hierarchical gate as on_tick.
    CHECK(cs.attach(u32(cs.find_type("FramePresent")), hidden) == 1);

    // A frame is: the sim's ticks for this frame, then presentation. Three
    // display frames per 10 Hz tick, which is the ratio that made the old
    // 100 ms staircase visible in the first place.
    u64 t = 0;
    for (int f = 0; f < nframes; ++f) {
        if (f % 3 == 0) cs.tick_all(++t);
        cs.frame_all(16.6667f);
        hashes[f] = cs.hash(HASH_SEED);
    }
    *frame_calls = g_frame_calls;
    CHECK(!cs.frame_hash_violation());
    heaps.shutdown();
}

static void test_frame_hook_determinism() {
    TEST("on_frame: display-rate presentation cannot move the tick hash");
    static u64 off1[120], on[120], off2[120];
    int c_off1 = 0, c_on = 0, c_off2 = 0;
    run_frame_scenario(off1, 120, false, &c_off1);
    run_frame_scenario(on,   120, true,  &c_on);
    run_frame_scenario(off2, 120, false, &c_off2);
    CHECK(std::memcmp(off1, on, sizeof(off1)) == 0);
    CHECK(std::memcmp(off1, off2, sizeof(off1)) == 0);   // the one that matters
    // …and the sim really evolved, so "identical" is not "identically empty".
    CHECK(off1[0] != off1[60] && off1[60] != off1[119]);
    // The hook is genuinely wired: once per display frame, for the ACTIVE
    // instance only — 120 frames, one live FramePresent, one hidden.
    CHECK(c_on == 120);
    CHECK(c_off1 == 0 && c_off2 == 0);
}

// The other half of the promise: a presentation callback that DOES write
// simulation state is caught, here, rather than by a desync in a session
// nobody can reproduce. Only a checked build carries the guard, so only a
// checked build asserts it.
// A hashed component may keep a PRESENTATION tail out of the tick hash (hashed_bytes): a
// camera's lens beside its simulation fields.
static void test_hashed_bytes() {
    TEST("components: hashed_bytes folds only the leading bytes; the tail is presentation");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    u8* region = static_cast<u8*>(heaps.sim().alloc(EntityPool::storage_bytes(16)));
    EntityPool pool;
    pool.init(region, 16);
    ComponentSystem cs;
    cs.init(&heaps.sim(), &pool, 16);
    struct Cam { i32 player, fov; };
    static const FieldDef F[] = { { "player", 0, 0, 3000, 1000 }, { "fov", 0, 0, 170000, 1000 } };
    ComponentTypeDef d{};
    d.name = "LensProbe"; d.fields = F; d.field_count = 2;
    d.state_size = sizeof(Cam); d.capacity = 4; d.sim_hashed = true;
    d.hashed_bytes = u32(sizeof(i32));                 // `player` only
    const int t = cs.register_type(d);
    i32 e = pool.create(-1);
    pool.update_world();
    CHECK(t >= 0 && cs.attach(u32(t), e) == 0);
    const u64 h0 = cs.hash(HASH_SEED);
    cs.set_field(u32(t), e, 1, 90000);                 // the lens: no change to the hash
    CHECK(cs.hash(HASH_SEED) == h0 && cs.get_field(u32(t), e, 1) == 90000);
    cs.set_field(u32(t), e, 0, 1000);                  // the simulation half: changes it
    CHECK(cs.hash(HASH_SEED) != h0);
}

// DESYNC FORENSICS (docs/networking.md): a type's part is exactly its share of the tick hash, so
// chaining every type's part reproduces hash(); a change shows in that type's part and its
// instance's own hash, and nowhere else.
static void test_hash_type_parts() {
    TEST("components: hash_type_part chains to hash(); a change shows in its own type and instance");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    u8* region = static_cast<u8*>(heaps.sim().alloc(EntityPool::storage_bytes(16)));
    EntityPool pool;
    pool.init(region, 16);
    ComponentSystem cs;
    cs.init(&heaps.sim(), &pool, 16);
    struct S2 { i32 a, b; };
    static const FieldDef F[] = { { "a", 0, 0, 100000, 1 }, { "b", 0, 0, 100000, 1 } };
    ComponentTypeDef d{};
    d.fields = F; d.field_count = 2; d.state_size = sizeof(S2); d.capacity = 4; d.sim_hashed = true;
    d.name = "PartA"; const int ta = cs.register_type(d);
    d.name = "PartB"; d.hash_words = true; const int tb = cs.register_type(d);
    d.name = "PartAbsent"; d.hash_only_if_present = true; d.hash_words = false; const int tc = cs.register_type(d);
    d.name = "PartUnhashed"; d.sim_hashed = false; d.hash_only_if_present = false; const int tu = cs.register_type(d);
    CHECK(ta >= 0 && tb >= 0 && tc >= 0 && tu >= 0);
    const i32 e1 = pool.create(-1), e2 = pool.create(-1);
    pool.update_world();
    CHECK(cs.attach(u32(ta), e1) >= 0 && cs.attach(u32(tb), e1) >= 0 && cs.attach(u32(tb), e2) >= 0 && cs.attach(u32(tu), e2) >= 0);
    cs.set_field(u32(tb), e2, 1, 7);
    auto chain = [&]() { u64 h = HASH_SEED; for (u32 t = 0; t < cs.type_count(); ++t) { const u64 p = cs.hash_type_part(t, h, nullptr, nullptr); if (p) h = p; } return h; };
    CHECK(chain() == cs.hash(HASH_SEED));
    CHECK(cs.hash_type_part(u32(tc), HASH_SEED, nullptr, nullptr) == 0);   // absent, hash_only_if_present
    CHECK(cs.hash_type_part(u32(tu), HASH_SEED, nullptr, nullptr) == 0);   // not sim_hashed
    struct Seen { i32 e[4]; u64 h[4]; int n; };
    auto rec = [](void* c, i32 e, u64 h) { auto* s = static_cast<Seen*>(c); if (s->n < 4) { s->e[s->n] = e; s->h[s->n] = h; ++s->n; } };
    Seen before{}, after{};
    const u64 pa0 = cs.hash_type_part(u32(ta), HASH_SEED, nullptr, nullptr);
    const u64 pb0 = cs.hash_type_part(u32(tb), HASH_SEED, rec, &before);
    cs.set_field(u32(tb), e2, 0, 99);                  // one instance of one type
    const u64 pb1 = cs.hash_type_part(u32(tb), HASH_SEED, rec, &after);
    CHECK(cs.hash_type_part(u32(ta), HASH_SEED, nullptr, nullptr) == pa0);   // the other type: unchanged
    CHECK(pb1 != pb0 && before.n == 2 && after.n == 2);
    CHECK(before.e[0] == e1 && before.h[0] == after.h[0]);                   // the other instance: unchanged
    CHECK(before.e[1] == e2 && before.h[1] != after.h[1]);                   // this one: changed
    CHECK(chain() == cs.hash(HASH_SEED));
}

static void test_frame_hook_purity_guard() {
    TEST("on_frame: writing sim_hashed state from presentation is detected");
#if BLISS_CHECK_FRAME_PURITY
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    u8* region = static_cast<u8*>(heaps.sim().alloc(EntityPool::storage_bytes(16)));
    EntityPool pool;
    pool.init(region, 16);
    ComponentSystem cs;
    cs.init(&heaps.sim(), &pool, 16);

    static const FieldDef F[] = { { "speed", 1, 0, 100, 1 }, { "pos", 0, 0, 0, 0 } };
    ComponentTypeDef bad{};
    bad.name = "BadPresent";
    bad.fields = F; bad.field_count = 2;
    bad.state_size = sizeof(FrameSimState);
    bad.capacity = 4;
    bad.sim_hashed = true;                      // …and writes itself per frame
    bad.on_tick = [](i32, void*, u64) {};
    bad.on_frame = [](i32, void* st, float) {
        static_cast<FrameSimState*>(st)->pos += 1;      // THE BUG
        ++g_frame_sim_writes;
    };
    const int t = cs.register_type(bad);
    CHECK(t >= 0);
    i32 e = pool.create(-1);
    pool.update_world();
    CHECK(cs.attach(u32(t), e) == 0);
    cs.tick_all(1);                             // start the instance
    CHECK(!cs.frame_hash_violation());
    g_frame_sim_writes = 0;
    cs.frame_all(16.6667f);
    CHECK(g_frame_sim_writes == 1);             // it really ran…
    CHECK(cs.frame_hash_violation());           // …and it really was caught
    cs.clear_frame_hash_violation();
    CHECK(!cs.frame_hash_violation());
    heaps.shutdown();
#else
    std::printf("  (skipped: BLISS_CHECK_FRAME_PURITY is off in this build)\n");
#endif
}

// ---- orientation maths ------------------------------------------------------
static void test_q_from_forward() {
    TEST("quat: q_from_forward aligns -Z to direction");
    const Vec3fp NEG_Z = { fp_zero, fp_zero, fp::from_int(-1) };
    const Vec3fp X = { fp_one, fp_zero, fp_zero };
    // identity case
    CHECK(vec_near(q_rotate(q_from_forward(NEG_Z), NEG_Z), NEG_Z));
    // -Z → +X
    CHECK(vec_near(q_rotate(q_from_forward(X), NEG_Z), X));
    // singular case: -Z → +Z (180°) must still be a valid rotation
    const Vec3fp Z = { fp_zero, fp_zero, fp_one };
    CHECK(vec_near(q_rotate(q_from_forward(Z), NEG_Z), Z));
    // unit-ness
    CHECK(fp_near(q_length_sq(q_from_forward(X)), fp_one));
}

// ---- profiler ---------------------------------------------------------------
static void test_profiler() {
    TEST("profiler: toggle, zones, frame flip");
    Profiler& p = Profiler::instance();
    p.enabled = true;
    for (int i = 0; i < 3; ++i) {
        BLISS_PROF_SCOPE("test.zone");
        volatile int sink = 0;
        for (int j = 0; j < 1000; ++j) sink += j;
    }
    p.frame_flip();
    ProfZoneStat zones[Profiler::MAX_ZONES];
    u32 n = p.snapshot(zones, Profiler::MAX_ZONES);
    bool found = false;
    for (u32 i = 0; i < n; ++i)
        if (zones[i].calls == 3 && zones[i].total_ms >= 0.0
            && std::strcmp(zones[i].name, "test.zone") == 0) found = true;
    CHECK(found);
    // Disabled: zero overhead path records nothing.
    p.enabled = false;
    { BLISS_PROF_SCOPE("test.zone2"); }
    p.frame_flip();
    n = p.snapshot(zones, Profiler::MAX_ZONES);
    for (u32 i = 0; i < n; ++i) CHECK(std::strcmp(zones[i].name, "test.zone2") != 0);
}

// The capture ring is what turns "it stutters sometimes" into a frame number.
// Averages cannot show a spike; the ring must keep each frame separately,
// wrap without losing the newest, and stay silent while the profiler is off.
static void test_capture_ring() {
    TEST("profiler: frame capture ring");
    Profiler& p = Profiler::instance();
    p.enabled = true;
    p.capture_clear();
    CHECK(p.captured_frames() == 0);

    static u16 calls[Profiler::MAX_ZONES];
    static float ms[Profiler::MAX_ZONES];
    ProfFrame f;

    // Frames 1..5, with a deliberate spike on frame 3.
    for (u32 i = 1; i <= 5; ++i) {
        { BLISS_PROF_SCOPE("test.cap"); }
        ProfFrame h;
        h.frame = i; h.tick = i * 2;
        h.dt_ms = 16.f; h.cost_ms = (i == 3) ? 40.f : 4.f;
        h.start_ms = double(i) * 16.0;
        p.frame_flip(h);
    }
    CHECK(p.captured_frames() == 5);
    // age 0 is the NEWEST frame
    CHECK(p.capture_frame(0, f, calls, ms) && f.frame == 5);
    CHECK(p.capture_frame(4, f, calls, ms) && f.frame == 1);
    CHECK(!p.capture_frame(5, f, calls, ms));
    // the spike survives intact — this is the whole point of the ring
    CHECK(p.capture_frame(2, f, calls, ms) && f.frame == 3 && f.cost_ms == 40.f);
    CHECK(f.tick == 6);

    // The zone slice belongs to its own frame: one call per frame recorded.
    u32 zi = Profiler::MAX_ZONES;
    for (u32 i = 0; i < p.zone_count(); ++i)
        if (std::strcmp(p.zone_name(i), "test.cap") == 0) zi = i;
    CHECK(zi < Profiler::MAX_ZONES);
    CHECK(p.capture_frame(0, f, calls, ms) && calls[zi] == 1);

    // Wrap: keep the newest CAPTURE_FRAMES, drop the oldest, never overrun.
    for (u32 i = 6; i <= Profiler::CAPTURE_FRAMES + 20; ++i) {
        ProfFrame h = {};
        h.frame = i;
        p.frame_flip(h);
    }
    CHECK(p.captured_frames() == Profiler::CAPTURE_FRAMES);
    CHECK(p.capture_frame(0, f, calls, ms)
          && f.frame == Profiler::CAPTURE_FRAMES + 20);
    CHECK(p.capture_frame(Profiler::CAPTURE_FRAMES - 1, f, calls, ms)
          && f.frame == 21);

    // Profiler off: the ring stops growing. Instrumentation is never a cost
    // you pay for having switched it off.
    p.enabled = false;
    u32 before = p.captured_frames();
    for (int i = 0; i < 10; ++i) { ProfFrame h = {}; p.frame_flip(h); }
    CHECK(p.captured_frames() == before);
    p.capture_clear();
    CHECK(p.captured_frames() == 0);
}

// ---- heaps ------------------------------------------------------------------
static void test_heaps_lifecycle() {
    TEST("heaps: init, budgets, high-water");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    CHECK(HeapConfig::release_default().total() <= 1984 * MB);  // §3.2 contract

    void* p = heaps.persistent().alloc(1000);
    CHECK(p != nullptr && (uintptr_t(p) & 15) == 0);

    // Frame heap: data survives exactly one swap.
    u32* fa = static_cast<u32*>(heaps.frame().alloc(4));
    *fa = 0xABCD1234;
    heaps.end_frame();
    CHECK(*fa == 0xABCD1234);          // one swap: still valid
    HeapStats fs = heaps.frame().stats();
    CHECK(fs.used == 0 && fs.high_water >= 4);

    heaps.shutdown();
}

static void test_pool_determinism() {
    TEST("pool: O(1) alloc/free, deterministic order");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    u8* region = static_cast<u8*>(heaps.sim().alloc(64 * 128));
    PoolAllocator pool;
    pool.init("t", region, 64, 128);

    void* first[4];
    for (int i = 0; i < 4; ++i) first[i] = pool.alloc();
    // Fresh pool allocates in index order — deterministic by construction.
    for (int i = 0; i < 4; ++i) CHECK(first[i] == region + i * 64);
    pool.free(first[2]);
    CHECK(pool.alloc() == first[2]);   // LIFO free-list reuse, deterministic
    CHECK(pool.live() == 4);
    heaps.shutdown();
}

static void test_freelist() {
    TEST("free list: split, coalesce, reuse, double-free guard");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    FreeListAllocator& fl = heaps.asset();

    void* a = fl.alloc(1 * MB);
    void* b = fl.alloc(2 * MB);
    void* c = fl.alloc(4 * MB);
    CHECK(a && b && c);
    HeapStats s1 = fl.stats();
    CHECK(s1.alloc_count == 3 && s1.used > 7 * MB);

    fl.free(b);
    fl.free(a);                        // must coalesce with b's hole
    void* d = fl.alloc(3 * MB);        // only fits if a+b coalesced
    CHECK(d != nullptr);
    fl.free(d);
    fl.free(c);
    HeapStats s2 = fl.stats();
    CHECK(s2.alloc_count == 0 && s2.used == 0);
    CHECK(s2.high_water == s1.high_water);

    // Full-capacity reuse after everything freed proves total coalescing.
    void* big = fl.alloc(30 * MB);
    CHECK(big != nullptr);
    fl.free(big);
    heaps.shutdown();
}

static void test_handles() {
    TEST("handle table: resolve, stale detection, relocate");
    Heaps heaps;
    CHECK(heaps.init(HeapConfig::dev_small()));
    HandleTable& ht = heaps.handles();

    int x = 0, y = 0;
    Handle h = ht.acquire(&x);
    CHECK(ht.resolve(h) == &x);
    ht.relocate(h, &y);
    CHECK(ht.resolve(h) == &y);        // eviction/defrag support
    ht.release(h);
    CHECK(ht.resolve(h) == nullptr);   // stale handle caught
    Handle h2 = ht.acquire(&x);
    CHECK(h2.index() == h.index() && h2.gen() != h.gen());
    CHECK(ht.resolve(h) == nullptr);   // old gen still dead after slot reuse
    CHECK(ht.resolve(Handle{}) == nullptr);
    heaps.shutdown();
}

// ---- event bus --------------------------------------------------------------
struct BusFixture {
    Heaps heaps;
    EventBus bus;
    BusFixture() {
        heaps.init(HeapConfig::dev_small());
        bus.init("test", heaps.persistent(), 64 * KB);
    }
    ~BusFixture() { heaps.shutdown(); }
};

struct TestEvent { int value; };

static void test_bus_deferred_fifo() {
    TEST("bus: deferred FIFO delivery, subscriber order");
    BusFixture f;
    f.bus.register_channel<TestEvent>(3);
    static int log[16]; static int log_n;
    log_n = 0;
    // Two subscribers: registration order == delivery order.
    f.bus.subscribe(3, [](void*, const void* e) {
        log[log_n++] = static_cast<const TestEvent*>(e)->value * 10;
    }, nullptr);
    f.bus.subscribe(3, [](void*, const void* e) {
        log[log_n++] = static_cast<const TestEvent*>(e)->value * 10 + 1;
    }, nullptr);

    f.bus.publish(3, TestEvent{1});
    f.bus.publish(3, TestEvent{2});
    CHECK(log_n == 0);                 // nothing delivered before drain
    CHECK(f.bus.pending_count() == 2);
    f.bus.drain();
    CHECK(log_n == 4);
    CHECK(log[0] == 10 && log[1] == 11 && log[2] == 20 && log[3] == 21);
    CHECK(f.bus.pending_count() == 0);
}

static void test_bus_publish_during_drain() {
    TEST("bus: publish-during-drain defers to next drain");
    static BusFixture* fx;
    BusFixture f; fx = &f;
    f.bus.register_channel<TestEvent>(1);
    f.bus.register_channel<TestEvent>(2);   // higher channel, published-into mid-drain
    static int got1, got2; got1 = got2 = 0;
    f.bus.subscribe(1, [](void*, const void* e) {
        ++got1;
        if (static_cast<const TestEvent*>(e)->value == 7)
            fx->bus.publish(2, TestEvent{8});   // cascades, must NOT land this drain
    }, nullptr);
    f.bus.subscribe(2, [](void*, const void*) { ++got2; }, nullptr);

    f.bus.publish(1, TestEvent{7});
    f.bus.drain();
    CHECK(got1 == 1 && got2 == 0);     // cascade deferred even to a later channel
    f.bus.drain();
    CHECK(got2 == 1);
    f.bus.drain();
    CHECK(got1 == 1 && got2 == 1);     // and it doesn't re-fire
}

static void test_bus_channel_order() {
    TEST("bus: channels drain in ID order");
    BusFixture f;
    f.bus.register_channel<TestEvent>(5);
    f.bus.register_channel<TestEvent>(9);
    static int order[4]; static int n; n = 0;
    f.bus.subscribe(5, [](void*, const void*) { order[n++] = 5; }, nullptr);
    f.bus.subscribe(9, [](void*, const void*) { order[n++] = 9; }, nullptr);
    f.bus.publish(9, TestEvent{0});    // published first…
    f.bus.publish(5, TestEvent{0});
    f.bus.drain();
    CHECK(n == 2 && order[0] == 5 && order[1] == 9);   // …but 5 delivers first
}

// ---- input system -----------------------------------------------------------
static u32 count_events(const InputSystem& in, u16 action, u8 type) {
    u32 n = 0;
    for (u32 i = 0; i < in.event_count(); ++i)
        if (in.events()[i].action == action && in.events()[i].type == type) ++n;
    return n;
}

static void test_input_generic_events() {
    TEST("input: generic pressed/released, wheel value");
    InputSystem in;
    u16 fwd = in.register_action("Forward");
    u16 g3 = in.register_action("Group3");
    u16 g7 = in.register_action("Group7");
    u16 zoom = in.register_action("Zoom");
    CHECK(in.register_action("Forward") == fwd);           // idempotent
    in.bind(input_hash("KeyW"), fwd);
    in.bind(input_hash("Digit3"), g3);
    in.bind(input_hash("Digit7"), g7);
    in.bind(input_hash("Wheel"), zoom);

    in.feed_key(input_hash("KeyW"), true);
    in.feed_key(input_hash("KeyW"), true);                 // auto-repeat: ignored
    in.feed_key(input_hash("Digit3"), true);
    in.feed_key(input_hash("Digit7"), true);
    in.feed_wheel(-120.f);
    in.feed_key(input_hash("KeyW"), false);
    in.swap_frame();

    CHECK(count_events(in, fwd, EV_PRESSED) == 1);
    CHECK(count_events(in, fwd, EV_RELEASED) == 1);
    CHECK(count_events(in, g3, EV_PRESSED) == 1);          // one function per digit
    CHECK(count_events(in, g7, EV_PRESSED) == 1);
    bool wheel_ok = false;
    for (u32 i = 0; i < in.event_count(); ++i)
        if (in.events()[i].action == zoom && in.events()[i].value == -120.f)
            wheel_ok = true;
    CHECK(wheel_ok);
}

static void test_input_one_function_per_input() {
    TEST("input: one function per input (rebind replaces), held, cursor");
    InputSystem in;
    u16 stop = in.register_action("StopOrBack");
    u16 focus = in.register_action("Focus");
    u16 sel = in.register_action("Select");
    in.bind(input_hash("KeyS"), stop);
    in.bind(input_hash("KeyS"), focus);                    // REBIND: replaces
    in.bind(input_hash("MouseLeft"), sel);
    // a function may still have several inputs
    in.bind(input_hash("Space"), focus);

    in.feed_key(input_hash("KeyS"), true);
    in.feed_key(input_hash("Space"), true);
    in.swap_frame();
    CHECK(count_events(in, stop, EV_PRESSED) == 0);        // old mapping gone
    CHECK(count_events(in, focus, EV_PRESSED) == 2);       // KeyS + Space both fire it
    CHECK(!in.held(stop) && in.held(focus));
    in.feed_key(input_hash("KeyS"), false);
    in.feed_key(input_hash("Space"), false);
    CHECK(!in.held(focus));

    // mouse buttons participate in held(); cursor delta is per-frame
    in.feed_button(0, true, 100, 100);
    CHECK(in.held(sel));
    in.swap_frame();                                       // latch (100,100)
    in.feed_move(130, 90);
    in.swap_frame();
    CHECK(in.cursor_x() == 130 && in.cursor_y() == 90);
    CHECK(in.cursor_dx() == 30 && in.cursor_dy() == -10);
    in.swap_frame();
    CHECK(in.cursor_dx() == 0);                            // no motion since

    // release_all emits RELEASED so game state machines close cleanly
    in.feed_button(2, true, 0, 0);
    in.release_all();
    in.swap_frame();
    CHECK(!in.held(sel));
    CHECK(count_events(in, sel, EV_RELEASED) == 1);
}

static void test_input_contexts() {
    TEST("input: contexts route a press to its claimer; the hold stays with it");
    InputSystem in;
    const u16 fire = in.register_action("Fire"), use = in.register_action("Use"), zoom = in.register_action("Zoom");
    in.bind(input_hash("MouseLeft"), fire);
    in.bind(input_hash("KeyF"), use);
    in.bind(input_hash("Wheel"), zoom);
    // no contexts: nothing routed, everything still reported as before
    in.feed_button(0, true, 0, 0); in.swap_frame();
    CHECK(count_events(in, fire, EV_PRESSED) == 1 && in.routed_to(0) == 0 && in.held(fire));
    in.feed_button(0, false, 0, 0); in.swap_frame();

    const InputContext walk = in.context_push("walk");
    in.context_claim(walk, fire); in.context_claim(walk, use);
    in.feed_button(0, true, 0, 0); in.swap_frame();
    CHECK(in.pressed_in(walk, fire) && in.held_in(walk, fire) && in.owner_of(fire) == walk);

    // a seat is taken WITH THE BUTTON DOWN: the hold stays walk's, the seat never sees it
    const InputContext seat = in.context_push("seat");
    in.context_claim(seat, fire); in.context_claim(seat, use);
    in.swap_frame();
    CHECK(in.held_in(walk, fire) && !in.held_in(seat, fire));
    in.feed_button(0, false, 0, 0); in.swap_frame();
    CHECK(in.released_in(walk, fire) && !in.released_in(seat, fire) && in.owner_of(fire) == 0);
    // a fresh press is the seat's (topmost claimer)
    in.feed_button(0, true, 0, 0); in.swap_frame();
    CHECK(in.pressed_in(seat, fire) && !in.pressed_in(walk, fire) && in.held_in(seat, fire));

    // STANDING UP with the button down: the seat goes, its hold is dropped — walk does not
    // inherit it (the 2026-10-03 bug: up from the guns, the pistol fired)
    in.context_remove(seat);
    CHECK(!in.context_live(seat) && in.context_top() == walk);
    in.swap_frame();
    CHECK(in.held(fire) && !in.held_in(walk, fire) && in.owner_of(fire) == 0);
    in.feed_button(0, false, 0, 0); in.swap_frame();
    CHECK(!in.released_in(walk, fire));                        // the release is no one's either
    in.feed_button(0, true, 0, 0); in.swap_frame();
    CHECK(in.pressed_in(walk, fire) && in.held_in(walk, fire));   // pressed fresh: walk's again
    in.feed_button(0, false, 0, 0); in.swap_frame();
    CHECK(!in.pressed_in(seat, fire) && !in.held_in(seat, fire));   // a stale handle is refused

    // a MODAL context (a menu) swallows what it does not claim; what it claims it gets
    const InputContext menu = in.context_push("menu", true);
    in.context_claim(menu, use);
    in.feed_button(0, true, 0, 0); in.feed_key(input_hash("KeyF"), true); in.swap_frame();
    CHECK(!in.pressed_in(walk, fire) && !in.pressed_in(menu, fire) && in.owner_of(fire) == 0);
    CHECK(in.pressed_in(menu, use) && !in.pressed_in(walk, use));
    in.feed_button(0, false, 0, 0); in.feed_key(input_hash("KeyF"), false); in.swap_frame();
    CHECK(in.released_in(menu, use));
    in.context_remove(menu);
    // a tap inside one frame: pressed and released both routed to the claimer
    in.feed_key(input_hash("KeyF"), true); in.feed_key(input_hash("KeyF"), false); in.swap_frame();
    CHECK(in.pressed_in(walk, use) && in.released_in(walk, use) && !in.held_in(walk, use));
    // wheel notches route like presses (no release)
    in.context_claim(walk, zoom);
    in.feed_wheel(1.f); in.swap_frame();
    CHECK(in.pressed_in(walk, zoom));
    // a full stack refuses (no crash), and a removed slot is reused with a fresh handle
    InputContext many[InputSystem::MAX_CONTEXTS]; u32 got = 0;
    for (u32 i = 0; i < InputSystem::MAX_CONTEXTS; ++i) { many[i] = in.context_push("x"); if (many[i]) ++got; }
    CHECK(got == InputSystem::MAX_CONTEXTS - 1);
    for (u32 i = 0; i < InputSystem::MAX_CONTEXTS; ++i) in.context_remove(many[i]);
    const InputContext again = in.context_push("again");
    CHECK(again != 0 && again != seat && again != menu && in.context_live(walk));
}

static void test_input_pads() {
    TEST("input: pad buttons and sticks are codes with analog values; drift switches nothing");
    InputSystem in;
    const u16 fwd = in.register_action("Fwd"), use = in.register_action("Use"), fire = in.register_action("Fire");
    in.bind(input_hash("PadLStickUp"), fwd); in.bind(input_hash("KeyW"), fwd);
    in.bind(input_hash("PadA"), use); in.bind(input_hash("PadRT"), fire);
    CHECK(in.device() == DEV_KBM);
    // drift: 0.15 on a stick is no push, and the device does not change
    in.feed_pad_connected(0, true, 1);
    in.feed_pad_axes(0, 0.f, -0.15f, 0.f, 0.f); in.swap_frame();
    CHECK(!in.held(fwd) && in.device() == DEV_KBM);
    // 0.6 up: past the deadzone, rescaled ((0.6-0.2)/0.8 = 0.5), the code is held, PAD in use
    in.feed_pad_axes(0, 0.f, -0.6f, 0.f, 0.f); in.swap_frame();
    CHECK(in.held(fwd) && std::fabs(in.value(fwd) - 0.5f) < 0.01f);
    CHECK(in.device() == DEV_PAD && in.pad_family() == 1 && count_events(in, fwd, EV_PRESSED) == 1);
    float sx = 0, sy = 0; in.stick(0, &sx, &sy);
    CHECK(std::fabs(sy + 0.5f) < 0.01f && sx == 0.f);
    // hysteresis: 0.32 after the deadzone (0.456 raw) stays held, below 0.25 lets go
    in.feed_pad_axes(0, 0.f, -0.456f, 0.f, 0.f); in.swap_frame();
    CHECK(in.held(fwd));
    in.feed_pad_axes(0, 0.f, -0.3f, 0.f, 0.f); in.swap_frame();
    CHECK(!in.held(fwd) && count_events(in, fwd, EV_RELEASED) == 1);
    // a key still drives the same action, and switches the device back
    in.feed_key(input_hash("KeyW"), true); in.swap_frame();
    CHECK(in.held(fwd) && in.value(fwd) == 1.f && in.device() == DEV_KBM);
    in.feed_key(input_hash("KeyW"), false);
    // a trigger is analog; a button is a press
    in.feed_pad_button(0, 7, 0.7f); in.feed_pad_button(0, 0, 1.f); in.swap_frame();
    CHECK(in.held(fire) && std::fabs(in.value(fire) - 0.7f) < 0.01f && in.held(use) && in.device() == DEV_PAD);
    // a second pad holding the same button: one press, and the release waits for both
    in.feed_pad_connected(1, true, 0);
    in.feed_pad_button(1, 0, 1.f); in.swap_frame();
    CHECK(count_events(in, use, EV_PRESSED) == 0 && in.held(use));
    // unplugging pad 0 releases exactly what it held: the trigger; A is still pad 1's
    in.feed_pad_connected(0, false, 0); in.swap_frame();
    CHECK(!in.held(fire) && in.held(use) && count_events(in, fire, EV_RELEASED) == 1 && count_events(in, use, EV_RELEASED) == 0);
    in.feed_pad_button(1, 0, 0.f); in.swap_frame();
    CHECK(!in.held(use) && count_events(in, use, EV_RELEASED) == 1);
    // the mouse needs to TRAVEL to count: 2 px no, 5 px yes
    in.feed_pad_button(1, 1, 1.f); in.swap_frame();
    CHECK(in.device() == DEV_PAD);
    in.feed_move(10, 10); in.feed_move(11, 11); in.swap_frame();
    CHECK(in.device() == DEV_PAD);
    in.feed_move(14, 13); in.swap_frame();
    CHECK(in.device() == DEV_KBM);
}

static void test_input_axes() {
    TEST("input: axes — mouse motion x per_count, a stick x per_second x the frame, the player's sensitivity and invert");
    InputSystem in;
    const u16 lx = in.register_action("LookX"), ly = in.register_action("LookY"), fwd = in.register_action("Fwd");
    in.bind(input_hash("MouseX"), lx); in.bind(input_hash("PadRStickX"), lx);
    in.bind(input_hash("MouseY"), ly);
    in.bind(input_hash("KeyW"), fwd);
    CHECK(in.is_axis(lx) && in.is_axis(ly) && !in.is_axis(fwd));
    CHECK(InputSystem::is_axis_code(input_hash("PadLStickY")) && !InputSystem::is_axis_code(input_hash("PadLStickUp")));
    in.axis_set_scale(lx, 0.1f, 2.0f);                      // the project: 0.1 per px, 2 per second
    in.axis_set_scale(ly, 0.1f, 2.0f);
    in.swap_frame(1000.0);                                  // the first frame has no length
    CHECK(in.frame_seconds() == 0.f && in.axis(lx) == 0.f);
    // motion accumulates between frames and is published for exactly one
    in.feed_mouse_delta(30.f, -5.f); in.feed_mouse_delta(10.f, -5.f);
    in.swap_frame(1016.0);
    CHECK(std::fabs(in.axis(lx) - 4.f) < 1e-4f && std::fabs(in.axis(ly) + 1.f) < 1e-4f);
    CHECK(in.mouse_dx() == 40.f && in.mouse_dy() == -10.f);
    CHECK(in.event_count() == 0 && !in.held(lx) && in.value(lx) == 0.f);   // an axis presses nothing
    in.swap_frame(1032.0);
    CHECK(in.axis(lx) == 0.f && in.mouse_dx() == 0.f);      // and it does not linger
    // a stick is a RATE: full right for a 50 ms frame at 2/s is 0.1
    in.feed_pad_connected(0, true, 0);
    in.feed_pad_axes(0, 0.f, 0.f, 1.f, 0.f);
    in.swap_frame(1082.0);
    CHECK(std::fabs(in.frame_seconds() - 0.05f) < 1e-4f && std::fabs(in.axis(lx) - 0.1f) < 1e-3f);
    // the mouse and the stick add (one action, two devices)
    in.feed_mouse_delta(10.f, 0.f);
    in.swap_frame(1132.0);
    CHECK(std::fabs(in.axis(lx) - 1.1f) < 1e-3f);
    // the player: x2, inverted — the project's scale is untouched
    in.axis_set_player(lx, 2.f, true);
    in.feed_pad_axes(0, 0.f, 0.f, 0.f, 0.f);
    in.feed_mouse_delta(10.f, 0.f);
    in.swap_frame(1148.0);
    CHECK(std::fabs(in.axis(lx) + 2.f) < 1e-4f);
    const InputSystem::AxisTuning t = in.axis_tuning(lx);
    CHECK(t.per_count == 0.1f && t.per_second == 2.f && t.sensitivity == 2.f && t.invert);
    in.axis_set_player(lx, -3.f, false);                    // nonsense is OFF, never a flip
    CHECK(in.axis_tuning(lx).sensitivity == 0.f);
    in.axis_reset(lx);
    CHECK(in.axis_tuning(lx).per_count == 1.f && in.axis_tuning(lx).sensitivity == 1.f && !in.axis_tuning(lx).invert);
    // a slept tab is not a stick held for a minute: the frame is clamped to 0.1 s
    in.axis_set_scale(lx, 0.1f, 2.0f);
    in.feed_pad_axes(0, 0.f, 0.f, 1.f, 0.f);
    in.swap_frame(61148.0);
    CHECK(std::fabs(in.axis(lx) - 0.2f) < 1e-3f);
    // focus loss: motion that arrived before it is not the next frame's
    in.feed_mouse_delta(500.f, 0.f); in.release_all();
    in.swap_frame(61164.0);
    CHECK(in.mouse_dx() == 0.f);
    // relative motion wakes the mouse as the device in use, even with the cursor standing still
    in.feed_pad_button(0, 0, 1.f); in.swap_frame(61180.0);
    CHECK(in.device() == DEV_PAD);
    in.feed_mouse_delta(6.f, 0.f); in.swap_frame(61196.0);
    CHECK(in.device() == DEV_KBM);
}

static void test_input_axes_routing() {
    TEST("input: axes follow contexts and the nav layer as presses would");
    InputSystem in;
    const u16 lx = in.register_action("LookX"), mx = in.register_action("MoveX");
    in.bind(input_hash("MouseX"), lx);
    in.bind(input_hash("PadLStickX"), mx);
    in.swap_frame(0.0);
    const InputContext walk = in.context_push("walk");
    in.context_claim(walk, lx); in.context_claim(walk, mx);
    in.feed_mouse_delta(5.f, 0.f); in.swap_frame(16.0);
    CHECK(in.axis_in(walk, lx) == 5.f);
    // a modal menu on top takes it: the view does not turn under a pause screen
    const InputContext menu = in.context_push("menu", true);
    in.feed_mouse_delta(5.f, 0.f); in.swap_frame(32.0);
    CHECK(in.axis_in(walk, lx) == 0.f && in.axis_in(menu, lx) == 0.f && in.axis(lx) == 5.f);
    in.context_remove(menu);
    in.feed_mouse_delta(5.f, 0.f); in.swap_frame(48.0);
    CHECK(in.axis_in(walk, lx) == 5.f);
    // the UI holding the controller reads the left stick: MoveX goes quiet, as its buttons would
    in.feed_pad_connected(0, true, 0);
    in.feed_pad_axes(0, 1.f, 0.f, 0.f, 0.f); in.swap_frame(148.0);
    CHECK(in.axis(mx) > 0.09f);
    in.nav_set_active(true); in.swap_frame(248.0);
    CHECK(in.axis(mx) == 0.f);
    in.nav_set_active(false); in.swap_frame(348.0);
    CHECK(in.axis(mx) > 0.09f);
}

static void test_input_pointer_lock() {
    TEST("input: pointer lock — asked by the game, done by the shell, lost without asking clears the want");
    InputSystem in;
    CHECK(!in.pointer_lock_wanted() && !in.pointer_locked() && !in.pointer_lock_lost());
    in.pointer_lock_request(true);
    CHECK(in.pointer_lock_wanted() && !in.pointer_locked());
    in.feed_pointer_lock(true); in.swap_frame(0.0);
    CHECK(in.pointer_locked() && in.pointer_lock_wanted() && !in.pointer_lock_lost());
    // Escape / a blur: the browser ends it, the game did not ask
    in.feed_pointer_lock(false);
    CHECK(!in.pointer_locked() && !in.pointer_lock_wanted());
    CHECK(!in.pointer_lock_lost());                         // reported from the next frame...
    in.swap_frame(16.0);
    CHECK(in.pointer_lock_lost());
    in.swap_frame(32.0);
    CHECK(!in.pointer_lock_lost());                         // ...for one frame
    // the game gives it back itself: no loss is reported
    in.pointer_lock_request(true); in.feed_pointer_lock(true); in.swap_frame(48.0);
    in.pointer_lock_request(false); in.feed_pointer_lock(false); in.swap_frame(64.0);
    CHECK(!in.pointer_lock_lost() && !in.pointer_locked() && !in.pointer_lock_wanted());
    // the browser refuses (no gesture): a loss too, so a game that asked is told
    in.pointer_lock_request(true); in.feed_pointer_lock(false); in.swap_frame(80.0);
    CHECK(in.pointer_lock_lost() && !in.pointer_lock_wanted());
}

static void test_input_touch_zones() {
    TEST("input: a touch zone owns its contact; sticks emit pad codes, buttons press actions");
    InputSystem in;
    const u16 fwd = in.register_action("Fwd"), right = in.register_action("Right"), use = in.register_action("Use"),
              point = in.register_action("Point");
    in.bind(input_hash("PadLStickUp"), fwd); in.bind(input_hash("PadLStickRight"), right);
    in.bind(input_hash("TouchPoint"), point);
    TouchZone st; st.kind = ZONE_STICK; st.rect[0] = 0; st.rect[1] = 300; st.rect[2] = 400; st.rect[3] = 300; st.travel = 50;
    st.codes[0] = input_hash("PadLStickUp"); st.codes[1] = input_hash("PadLStickDown");
    st.codes[2] = input_hash("PadLStickLeft"); st.codes[3] = input_hash("PadLStickRight");
    in.touch_zone_set(0, st);
    TouchZone bt; bt.kind = ZONE_BUTTON; bt.rect[0] = 700; bt.rect[1] = 500; bt.rect[2] = 60; bt.rect[3] = 60; bt.action = use;
    in.touch_zone_set(1, bt);
    // a thumb lands on the stick: floating, so the centre is where it landed; push up 40 of 50
    CHECK(in.feed_touch(7, TOUCH_DOWN, 100, 400) == 0);
    CHECK(in.device() == DEV_TOUCH);
    in.feed_touch(7, TOUCH_MOVE, 100, 360); in.swap_frame();
    CHECK(in.held(fwd) && !in.held(right));
    float cx, cy, kx, ky; bool down;
    CHECK(in.touch_zone_state(0, &cx, &cy, &kx, &ky, &down) && down && cx == 100 && std::fabs(ky + 0.8f) < 0.01f);
    float sx, sy; in.stick(0, &sx, &sy); CHECK(sy < -0.6f);
    // sliding far off the zone keeps steering (the contact is the zone's until it lifts)
    in.feed_touch(7, TOUCH_MOVE, 600, 400); in.swap_frame();
    CHECK(in.held(right) && !in.held(fwd));
    // a second finger on the button presses its action, no code in between
    CHECK(in.feed_touch(8, TOUCH_DOWN, 720, 520) == 1);
    in.swap_frame();
    CHECK(count_events(in, use, EV_PRESSED) == 1 && in.held(use));
    // a third finger elsewhere is FREE: listed for gestures, and the shell may make it the pointer
    CHECK(in.feed_touch(9, TOUCH_DOWN, 500, 100) == -1 && in.touch_count() == 1);
    in.feed_touch_pointer(TOUCH_DOWN, 500, 100); in.swap_frame();
    CHECK(in.held(point) && in.cursor_x() == 500 && in.pointer_pressed() && !in.button_pressed(0));   // (the world's press, whichever pointer)
    in.feed_touch(9, TOUCH_UP, 500, 100); in.feed_touch_pointer(TOUCH_UP, 500, 100);
    in.feed_touch(8, TOUCH_UP, 720, 520); in.feed_touch(7, TOUCH_UP, 600, 400); in.swap_frame();
    CHECK(!in.held(point) && !in.held(use) && !in.held(right) && in.touch_count() == 0);
    CHECK(count_events(in, use, EV_RELEASED) == 1);
    // clearing a zone with a finger on it lets go
    in.feed_touch(11, TOUCH_DOWN, 720, 520); in.swap_frame();
    CHECK(in.held(use));
    in.touch_zone_clear(1); in.swap_frame();
    CHECK(!in.held(use) && count_events(in, use, EV_RELEASED) == 1);
    // and a key takes the touch controls away
    in.feed_key(input_hash("KeyQ"), true);
    CHECK(in.device() == DEV_KBM);
}

// A DRAG ZONE under the UI turns a view; a finger that stays where it landed is a tap, on either side
static void test_input_touch_taps() {
    TEST("input: a drag zone's motion, a tap against a drag, zones under the UI, two fingers at once");
    InputSystem in;
    const u16 fwd = in.register_action("Fwd"), point = in.register_action("Point");
    in.bind(input_hash("PadLStickUp"), fwd); in.bind(input_hash("TouchPoint"), point);
    TouchZone st; st.kind = ZONE_STICK; st.rect[2] = 400; st.rect[3] = 400; st.travel = 60; st.under_ui = st.taps = true;
    st.codes[0] = input_hash("PadLStickUp"); st.codes[1] = input_hash("PadLStickDown");
    st.codes[2] = input_hash("PadLStickLeft"); st.codes[3] = input_hash("PadLStickRight");
    in.touch_zone_set(0, st);
    TouchZone dr; dr.kind = ZONE_DRAG; dr.rect[0] = 400; dr.rect[2] = 400; dr.rect[3] = 400; dr.under_ui = dr.taps = true;
    in.touch_zone_set(1, dr); in.touch_zone_set(2, dr);
    in.swap_frame(0.0);
    // the UI is asked first: the contact is free until it has declined
    CHECK(in.feed_touch(1, TOUCH_DOWN, 600, 200) == -1 && in.touch_count() == 1);
    CHECK(in.feed_touch_under(1, 600, 200) == 1 && in.touch_count() == 0);
    // a finger's tremor is neither a drag nor the end of a tap; it rests, for as long as it does
    in.feed_touch(1, TOUCH_MOVE, 605, 203); in.swap_frame(100.0);
    TouchTap t;
    CHECK(in.touch_drag_x() == 0.f && in.touch_resting(&t) && t.x == 600.f && t.ms == 100.f);
    in.feed_touch(1, TOUCH_UP, 605, 203); in.swap_frame(116.0);
    CHECK(in.touch_tap_count() == 1 && in.touch_tap(0).x == 600.f && in.touch_tap(0).y == 200.f && in.touch_tap(0).ms == 100.f);
    CHECK(!in.touch_resting(nullptr) && !in.held(point));
    in.swap_frame(132.0);
    CHECK(in.touch_tap_count() == 0);                       // for one frame
    // a drag: no jump by the slop, then pixel for pixel, off the zone too; and it ends in no tap
    in.feed_touch(2, TOUCH_DOWN, 600, 200); in.feed_touch_under(2, 600, 200);
    in.feed_touch(2, TOUCH_MOVE, 612, 200); in.swap_frame(148.0);
    CHECK(in.touch_drag_x() == 0.f && !in.touch_resting(nullptr));
    in.feed_touch(2, TOUCH_MOVE, 632, 195); in.feed_touch(2, TOUCH_MOVE, 300, 190); in.swap_frame(164.0);
    CHECK(in.touch_drag_x() == -312.f && in.touch_drag_y() == -10.f);
    // while it looks, the other thumb walks, and a third finger taps
    in.feed_touch(3, TOUCH_DOWN, 100, 300); CHECK(in.feed_touch_under(3, 100, 300) == 0);
    in.feed_touch(3, TOUCH_MOVE, 100, 293); in.swap_frame(180.0);
    CHECK(!in.held(fwd) && in.touch_drag_x() == 0.f);
    in.feed_touch(3, TOUCH_MOVE, 100, 250); in.swap_frame(196.0);
    CHECK(in.held(fwd));
    in.feed_touch(4, TOUCH_DOWN, 700, 100); CHECK(in.feed_touch_under(4, 700, 100) == 2);
    in.feed_touch(4, TOUCH_UP, 700, 100); in.feed_touch(2, TOUCH_UP, 300, 190); in.feed_touch(3, TOUCH_UP, 100, 250); in.swap_frame(212.0);
    CHECK(in.touch_tap_count() == 1 && in.touch_tap(0).x == 700.f && !in.held(fwd));
    // a thumb that only touched the stick's side is a tap there
    in.feed_touch(5, TOUCH_DOWN, 50, 60); in.feed_touch_under(5, 50, 60);
    in.feed_touch(5, TOUCH_UP, 52, 61); in.swap_frame(228.0);
    CHECK(in.touch_tap_count() == 1 && in.touch_tap(0).x == 50.f);
    // one the OS took, a zone cleared under it, the focus lost: no tap
    in.feed_touch(6, TOUCH_DOWN, 600, 60); in.feed_touch_under(6, 600, 60); in.feed_touch(6, TOUCH_CANCEL, 600, 60);
    in.feed_touch(7, TOUCH_DOWN, 600, 60); in.feed_touch_under(7, 600, 60); in.touch_zone_clear(1); in.feed_touch(7, TOUCH_UP, 600, 60);
    in.feed_touch(8, TOUCH_DOWN, 600, 60); in.feed_touch_under(8, 600, 60); in.release_all(); in.feed_touch(8, TOUCH_UP, 600, 60);
    in.swap_frame(244.0);
    CHECK(in.touch_tap_count() == 0 && !in.touch_resting(nullptr));
    // nowhere to go: it stays free, the shell makes it the pointer
    in.touch_zones_clear();
    CHECK(in.feed_touch(9, TOUCH_DOWN, 600, 60) == -1 && in.feed_touch_under(9, 600, 60) == -1 && in.touch_count() == 1);
}

// THE PLAYER'S PAD TUNING (input.h): the defaults are the old deadzone exactly; deadzone, outer
// and curve shape the stick (its codes, stick(), its axes); a stick's sensitivity and invert reach
// its AXIS output only; the triggers' deadzone and press point; bumpers and triggers as actions
static void test_input_pad_tuning() {
    TEST("input: pad tuning — defaults unchanged; deadzone, outer, curve; the stick's look sensitivity / invert; triggers and bumpers");
    // 1. the defaults reproduce the pre-tuning deadzone bit for bit, over the whole throw
    {
        const InputSystem::StickTuning d{};
        bool same = true;
        for (int i = 0; i <= 200 && same; ++i) {
            const float raw = -1.1f + i * 0.011f;
            float x = raw * 0.6f, y = raw * 0.8f;
            // the old one: radial, (min(m,1) - 0.2) / 0.8 / m
            float ox = x, oy = y;
            const float m = std::sqrt(ox * ox + oy * oy);
            if (m < 0.2f) ox = oy = 0.f; else { const float k = ((m > 1.f ? 1.f : m) - 0.2f) / (1.f - 0.2f) / m; ox *= k; oy *= k; }
            InputSystem::shape_stick(d, x, y);
            same = (x == ox && y == oy);
        }
        CHECK(same);
    }
    InputSystem in;
    const u16 fwd = in.register_action("Fwd"), lx = in.register_action("LookX"), ly = in.register_action("LookY"),
              mx = in.register_action("MouseLook"), lb = in.register_action("Prev"), rb = in.register_action("Next"),
              lt = in.register_action("Brake"), rt = in.register_action("Throttle");
    in.bind(input_hash("PadLStickUp"), fwd);
    in.bind(input_hash("PadRStickX"), lx); in.bind(input_hash("PadRStickY"), ly); in.bind(input_hash("MouseX"), mx);
    in.bind(input_hash("PadLB"), lb); in.bind(input_hash("PadRB"), rb); in.bind(input_hash("PadLT"), lt); in.bind(input_hash("PadRT"), rt);
    in.feed_pad_connected(0, true, 0);
    in.swap_frame(1000.0);
    // 2. a wider deadzone: 0.6 up is a push by default ((0.6-0.2)/0.8 = 0.5), centred at deadzone 0.65
    in.feed_pad_axes(0, 0.f, -0.6f, 0.f, 0.f); in.swap_frame(1016.0);
    CHECK(in.held(fwd) && std::fabs(in.value(fwd) - 0.5f) < 1e-3f);
    InputSystem::PadTuning t = in.pad_tuning();
    t.stick[0].deadzone = 0.65f;
    in.pad_set_tuning(t);
    in.feed_pad_axes(0, 0.f, -0.6f, 0.f, 0.f); in.swap_frame(1032.0);
    CHECK(!in.held(fwd));
    // 3. outer 0.8: 0.8 of the throw is full; curve 2: half-way out (0.5 after the rescale) is 0.25
    t.stick[0] = InputSystem::StickTuning{ 0.2f, 0.8f, 1.f, 1.f, false, false };
    in.pad_set_tuning(t);
    in.feed_pad_axes(0, 0.f, -0.8f, 0.f, 0.f); in.swap_frame(1048.0);
    float sx = 0, sy = 0; in.stick(0, &sx, &sy);
    CHECK(std::fabs(sy + 1.f) < 1e-5f && std::fabs(in.value(fwd) - 1.f) < 1e-5f);
    t.stick[0].curve = 2.f; t.stick[0].outer = 1.f;
    in.pad_set_tuning(t);
    in.feed_pad_axes(0, 0.f, -0.6f, 0.f, 0.f); in.swap_frame(1064.0);   // (0.6-0.2)/0.8 = 0.5, squared
    in.stick(0, &sx, &sy);
    CHECK(std::fabs(sy + 0.25f) < 1e-5f);
    // ...the direction is kept: a diagonal stays a diagonal
    in.feed_pad_axes(0, 0.6f, -0.6f, 0.f, 0.f); in.swap_frame(1080.0);
    in.stick(0, &sx, &sy);
    CHECK(std::fabs(sx + sy) < 1e-5f && sx > 0.f);
    in.feed_pad_axes(0, 0.f, 0.f, 0.f, 0.f);
    // 4. the right stick's look: sensitivity 2 and invert Y reach its axes, not the mouse, not stick()
    t = InputSystem::PadTuning{};
    t.stick[1].sensitivity = 2.f; t.stick[1].invert_y = true;
    in.pad_set_tuning(t);
    in.feed_pad_axes(0, 0.f, 0.f, 1.f, 0.f); in.feed_mouse_delta(5.f, 0.f);
    in.swap_frame(1130.0);                                           // a 50 ms frame, 1/s scale
    CHECK(std::fabs(in.axis(lx) - 0.1f) < 1e-3f && in.axis(ly) == 0.f);
    CHECK(in.axis(mx) == 5.f);                                       // the mouse is the mouse
    in.stick(1, &sx, &sy);
    CHECK(sx == 1.f && sy == 0.f);                                   // stick() is not the look
    in.feed_pad_axes(0, 0.f, 0.f, 0.f, 1.f);
    in.swap_frame(1180.0);
    CHECK(std::fabs(in.axis(ly) + 0.1f) < 1e-3f && in.axis(lx) == 0.f);   // inverted Y
    in.axis_set_player(ly, 1.f, true);                               // the action's invert on top
    in.feed_pad_axes(0, 0.f, 0.f, 0.f, 1.f);
    in.swap_frame(1230.0);
    CHECK(std::fabs(in.axis(ly) - 0.1f) < 1e-3f);
    in.feed_pad_axes(0, 0.f, 0.f, 0.f, 0.f); in.swap_frame(1240.0);
    // 5. bumpers press; triggers are analog with their own press point
    in.feed_pad_button(0, 4, 1.f); in.feed_pad_button(0, 5, 1.f); in.swap_frame(1412.0);
    CHECK(count_events(in, lb, EV_PRESSED) == 1 && count_events(in, rb, EV_PRESSED) == 1);
    in.feed_pad_button(0, 4, 0.f); in.feed_pad_button(0, 5, 0.f);
    in.feed_pad_button(0, 7, 0.3f); in.swap_frame(1428.0);
    CHECK(!in.held(rt) && std::fabs(in.trigger(1) - 0.3f) < 1e-5f);  // travel without a press
    in.feed_pad_button(0, 7, 0.6f); in.swap_frame(1444.0);
    CHECK(in.held(rt) && std::fabs(in.value(rt) - 0.6f) < 1e-5f);
    in.feed_pad_button(0, 7, 0.f); in.swap_frame(1460.0);
    CHECK(!in.held(rt));
    t.trigger_deadzone = 0.1f; t.trigger_press = 0.25f;
    in.pad_set_tuning(t);
    in.feed_pad_button(0, 6, 0.05f); in.swap_frame(1476.0);
    CHECK(in.trigger(0) == 0.f && !in.held(lt));                     // drift
    in.feed_pad_button(0, 6, 0.4f); in.swap_frame(1492.0);           // (0.4-0.1)/0.9 = 0.33: past 0.25, presses
    CHECK(in.held(lt) && std::fabs(in.trigger(0) - 1.f / 3.f) < 1e-5f);
    in.feed_pad_button(0, 6, 0.25f); in.swap_frame(1508.0);          // 0.17: still held (it lets go below 0.10)
    CHECK(in.held(lt));
    in.feed_pad_button(0, 6, 0.15f); in.swap_frame(1524.0);          // 0.056: lets go
    CHECK(!in.held(lt));
    // 6. nonsense is clamped; reset is the defaults
    t.stick[0] = InputSystem::StickTuning{ -1.f, 0.f, 99.f, -4.f, false, false };
    t.trigger_press = 0.f;
    in.pad_set_tuning(t);
    const InputSystem::PadTuning& c = in.pad_tuning();
    CHECK(c.stick[0].deadzone == 0.f && c.stick[0].outer >= 0.05f && c.stick[0].curve == 5.f && c.stick[0].sensitivity == 0.f);
    CHECK(c.trigger_press >= 0.2f);
    in.pad_reset_tuning();
    CHECK(in.pad_tuning().stick[0].deadzone == InputSystem::STICK_DEADZONE && in.pad_tuning().trigger_press == InputSystem::BUTTON_PRESS);
    // 7. the D-pad is the nav layer's Up..Right, LB/RB its tabs (the defaults' table)
    in.nav_bind(input_hash("PadDown"), NAVV_DOWN); in.nav_bind(input_hash("PadRB"), NAVV_TAB_NEXT);
    in.nav_set_active(true);
    in.feed_pad_button(0, 13, 1.f); in.feed_pad_button(0, 5, 1.f); in.swap_frame(1600.0);
    CHECK(in.nav_pressed(NAVV_DOWN) && in.nav_pressed(NAVV_TAB_NEXT) && count_events(in, rb, EV_PRESSED) == 0);
}

static void test_input_nav_layer() {
    TEST("input: the nav layer has its own table; active, it eats its codes; a press keeps its meaning");
    InputSystem in;
    const u16 order1 = in.register_action("Order1"), use = in.register_action("Use"), fire = in.register_action("Fire");
    in.bind(input_hash("PadUp"), order1); in.bind(input_hash("PadA"), use); in.bind(input_hash("PadRT"), fire);
    // inactive: D-pad up is both Order1 and Up
    in.feed_pad_button(0, 12, 1.f); in.swap_frame(0.0);
    CHECK(count_events(in, order1, EV_PRESSED) == 1 && in.nav_pressed(NAVV_UP));
    in.feed_pad_button(0, 12, 0.f); in.swap_frame(16.0);
    // active: Up only; RT (not in the nav table) is still Fire
    in.nav_set_active(true);
    in.feed_pad_button(0, 12, 1.f); in.feed_pad_button(0, 7, 1.f); in.swap_frame(100.0);
    CHECK(count_events(in, order1, EV_PRESSED) == 0 && in.nav_pressed(NAVV_UP) && in.held(fire) && !in.held(order1));
    // repeat: not at 300, at 480 (380 after the press), then every 110
    in.swap_frame(300.0); CHECK(!in.nav_pressed(NAVV_UP));
    in.swap_frame(480.0); CHECK(in.nav_pressed(NAVV_UP));
    in.swap_frame(520.0); CHECK(!in.nav_pressed(NAVV_UP));
    in.swap_frame(590.0); CHECK(in.nav_pressed(NAVV_UP));
    in.feed_pad_button(0, 12, 0.f); in.feed_pad_button(0, 7, 0.f); in.swap_frame(600.0);
    CHECK(count_events(in, order1, EV_RELEASED) == 0 && !in.nav_held(NAVV_UP));
    // an A held from BEFORE the UI took the controller releases as Use, not Accept-only
    in.nav_set_active(false);
    in.feed_pad_button(0, 0, 1.f); in.swap_frame(700.0);
    CHECK(in.held(use) && in.nav_pressed(NAVV_ACCEPT));
    in.nav_set_active(true);
    in.feed_pad_button(0, 0, 0.f); in.swap_frame(716.0);
    CHECK(count_events(in, use, EV_RELEASED) == 1);
    // rebinding the gameplay action leaves Accept where it was
    in.bind(input_hash("PadX"), use);
    in.feed_pad_button(0, 2, 1.f); in.feed_pad_button(0, 0, 1.f); in.swap_frame(800.0);
    CHECK(in.nav_pressed(NAVV_ACCEPT) && in.nav_pressed(NAVV_ALT1));
    CHECK(std::strcmp(nav_verb_name(NAVV_ACCEPT), "Accept") == 0);
    // a UI that acted on a press uses it up: the game behind reads it as not pressed (nav_consume)
    in.nav_consume(NAVV_ACCEPT);
    CHECK(!in.nav_pressed(NAVV_ACCEPT) && in.nav_pressed(NAVV_ALT1));
    // context_raise keeps claims and holds, and puts the context on top
    const InputContext a = in.context_push("a"), b = in.context_push("b");
    in.context_claim(a, fire); in.context_claim(b, fire);
    in.context_raise(a);
    CHECK(in.context_top() == a);
    in.feed_pad_button(0, 7, 1.f); in.swap_frame(900.0);
    CHECK(in.pressed_in(a, fire) && in.value_in(a, fire) > 0.9f && in.value_in(b, fire) == 0.f);
}

// ---- serialization: marked members, packed by name, read by a later struct ---------
// v1 as an older build had it; v2 as this one has it: fields moved, one added, one renamed
// (SERIALIZED_WAS), one grown, one removed, one no longer marked, a pointer never marked.
namespace ser_v1 { struct S { i32 hp; i32 speed; i32 slots[2]; i32 gone; i32 fuel; i32 pilot; i32 decal; i32 cache; }; }
namespace ser_v2 { struct S { i32 speed; i32 hp; i32 armor; i32 slots[3]; i32 charge; i32 pilot; i32 decal; void* ptr; i32 cache; }; }
constexpr SerialField F_S1[] = {
    BLISS_SERIAL_ROW(ser_v1::S, hp, SER_KEEP, nullptr), BLISS_SERIAL_ROW(ser_v1::S, speed, SER_KEEP, nullptr),
    BLISS_SERIAL_ROW(ser_v1::S, slots, SER_KEEP, nullptr), BLISS_SERIAL_ROW(ser_v1::S, gone, SER_KEEP, nullptr),
    BLISS_SERIAL_ROW(ser_v1::S, fuel, SER_KEEP, nullptr), BLISS_SERIAL_ROW(ser_v1::S, pilot, SER_KEEP | SER_REF, nullptr),
    BLISS_SERIAL_ROW(ser_v1::S, decal, SER_KEEP | SER_STR, nullptr), BLISS_SERIAL_ROW(ser_v1::S, cache, SER_KEEP, nullptr) };
constexpr SerialField F_S2[] = {
    BLISS_SERIAL_ROW(ser_v2::S, speed, SER_KEEP, nullptr), BLISS_SERIAL_ROW(ser_v2::S, hp, SER_KEEP, nullptr),
    BLISS_SERIAL_ROW(ser_v2::S, armor, SER_KEEP, nullptr), BLISS_SERIAL_ROW(ser_v2::S, slots, SER_KEEP, nullptr),
    BLISS_SERIAL_ROW(ser_v2::S, charge, SER_KEEP, "fuel"), BLISS_SERIAL_ROW(ser_v2::S, pilot, SER_KEEP | SER_REF, nullptr),
    BLISS_SERIAL_ROW(ser_v2::S, decal, SER_KEEP | SER_STR, nullptr), BLISS_SERIAL_ROW(ser_v2::S, ptr, 0, nullptr),
    BLISS_SERIAL_ROW(ser_v2::S, cache, 0, nullptr) };
static_assert(BLISS_SERIAL_COVERS(ser_v1::S, F_S1), "v1 covered");
static_assert(BLISS_SERIAL_COVERS(ser_v2::S, F_S2), "v2 covered");
constexpr SerialField F_S2_MISSING[] = {
    BLISS_SERIAL_ROW(ser_v2::S, speed, SER_KEEP, nullptr), BLISS_SERIAL_ROW(ser_v2::S, hp, SER_KEEP, nullptr),
    BLISS_SERIAL_ROW(ser_v2::S, slots, SER_KEEP, nullptr), BLISS_SERIAL_ROW(ser_v2::S, charge, SER_KEEP, nullptr),
    BLISS_SERIAL_ROW(ser_v2::S, pilot, SER_KEEP | SER_REF, nullptr), BLISS_SERIAL_ROW(ser_v2::S, decal, SER_KEEP | SER_STR, nullptr),
    BLISS_SERIAL_ROW(ser_v2::S, ptr, 0, nullptr), BLISS_SERIAL_ROW(ser_v2::S, cache, 0, nullptr) };
static_assert(!BLISS_SERIAL_COVERS(ser_v2::S, F_S2_MISSING), "a member left out of a table is caught");

// the "world" both sides see: objects 7 and 9 with stable ids 700 and 900; strings by name
static const char* g_ut_strs[] = { "", "decal_a", "decal_b" };
static u64 ut_uid_of(i32 e, void*) { return e == 7 ? 700 : e == 9 ? 900 : 0; }
static i32 ut_entity_of(u64 u, void*) { return u == 700 ? 70 : u == 900 ? 90 : -1; }   // a new session's ids
static u32 ut_str_out(i32 idx, void*) { return u32(idx); }
static i32 ut_str_in(u32 li, void*) { return li == 2 ? 42 : -1; }                       // its index in the new table

static void test_serial_mapping() {
    TEST("serialization: marked members packed by name, read by a changed struct (moved, added, renamed, grown, removed, refs, strings)");
    const SerialDescription d1{ F_S1, 8, 1, nullptr }, d2{ F_S2, 9, 2, nullptr };
    CHECK(d1.kept_count() == 8 && d2.kept_count() == 7);
    CHECK(d1.packed_size() == 4 + 4 + 8 + 4 + 4 + 8 + 4 + 4);          // the ref packs to a u64 stable id
    ser_v1::S old{}; old.hp = 70; old.speed = 4000; old.slots[0] = 11; old.slots[1] = 22; old.gone = 9; old.fuel = 33;
    old.pilot = 9; old.decal = 2; old.cache = 5;
    SerialLinks out; out.uid_of = &ut_uid_of; out.str_out = &ut_str_out;
    u8 rec[64] = {};
    serial_pack(rec, reinterpret_cast<const u8*>(&old), d1, out);
    // the data's own description of its fields (what a serialized world carries)
    SavedField sf[8]; u32 at = 0;
    for (u32 i = 0; i < 8; ++i) {
        std::snprintf(sf[i].name, sizeof(sf[i].name), "%s", F_S1[i].name);
        sf[i].size = serial_packed_size(F_S1[i]); sf[i].flags = F_S1[i].flags; sf[i].at = at; at += sf[i].size;
    }
    ser_v2::S now{}; now.armor = 5; now.slots[2] = -1; int marker = 0; now.ptr = &marker; now.cache = 77;   // what the build made
    SerialLinks in; in.entity_of = &ut_entity_of; in.str_in = &ut_str_in;
    serial_unpack(reinterpret_cast<u8*>(&now), d2, rec, at, sf, 8, in);
    CHECK(now.hp == 70 && now.speed == 4000);                  // moved: found by name
    CHECK(now.armor == 5);                                     // new: keeps what the build made
    CHECK(now.slots[0] == 11 && now.slots[1] == 22 && now.slots[2] == -1);   // grown: the saved part, the rest the build's
    CHECK(now.charge == 33);                                   // renamed: SERIALIZED_WAS(fuel)
    CHECK(now.pilot == 90);                                    // an object id: through its stable id, to this session's object
    CHECK(now.decal == 42);                                    // a string: through its text, to this table's index
    CHECK(now.ptr == &marker && now.cache == 77);              // not marked now: never read
    SavedState ss; ss.version = 1; ss.bytes = rec; ss.size = at; ss.fields = sf; ss.field_count = 8;
    CHECK(ss.i32_or("gone", -5) == 9 && ss.i32_or("nope", -5) == -5);   // removed: still there for a migration
    CHECK(ss.i32_or("pilot", -5) == -5);                                // a ref is not a plain number
    // the baseline hash: marked members only
    ser_v2::S a{}, b{}; a.cache = 1; b.cache = 2;
    CHECK(serial_hash(reinterpret_cast<const u8*>(&a), d2) == serial_hash(reinterpret_cast<const u8*>(&b), d2));
    b.hp = 1;
    CHECK(serial_hash(reinterpret_cast<const u8*>(&a), d2) != serial_hash(reinterpret_cast<const u8*>(&b), d2));
}

// ---- engine loop ------------------------------------------------------------
static void test_engine_tick_cadence() {
    TEST("engine: 10 Hz tick cadence + stall clamp");
    Engine e;
    CHECK(e.init(HeapConfig::dev_small()));
    for (int i = 0; i < 60; ++i) { e.begin_frame(16.6667); e.end_frame(); }
    EngineStats st; e.get_stats(st);
    CHECK(st.frame_number == 60);
    CHECK(st.sim_tick == 10);          // 1 s of frames → exactly 10 ticks
    e.begin_frame(5000.0);             // tab-hidden stall
    e.end_frame();
    EngineStats st2; e.get_stats(st2);
    CHECK(st2.sim_tick - st.sim_tick <= 3);   // clamped, no tick spiral
    e.shutdown();
}

static void test_engine_negative_dt() {
    TEST("engine: a negative or NaN frame dt is no time (a browser's first rAF timestamp predates the loop)");
    Engine e;
    CHECK(e.init(HeapConfig::dev_small()));
    e.set_sim_hz(30);
    e.reset_sim();
    e.begin_frame(-5000.0); e.end_frame();     // a starved boot: the first frame "began" 5 s ago
    e.begin_frame(__builtin_nan("")); e.end_frame();
    CHECK(e.interp_alpha() >= 0.0);
    e.begin_frame(e.sim_dt_ms()); e.end_frame();   // one tick's worth is one tick, at once
    EngineStats st; e.get_stats(st);
    CHECK(st.sim_tick == 1);
    e.shutdown();
}

static void test_engine_tick_rate_setting() {
    TEST("engine: sim_hz is a runtime setting (30 Hz: 1 s of frames = 30 ticks)");
    Engine e;
    CHECK(e.init(HeapConfig::dev_small()));
    CHECK(e.sim_hz() == Engine::SIM_HZ_DEFAULT);
    e.set_sim_hz(30);
    CHECK(e.sim_hz() == 30);
    for (int i = 0; i < 60; ++i) { e.begin_frame(16.6667); e.end_frame(); }
    EngineStats st; e.get_stats(st);
    CHECK(st.sim_tick == 30);
    // interp_alpha is measured against the LIVE dt, so it stays in [0, 1)
    CHECK(e.interp_alpha() >= 0.0 && e.interp_alpha() < 1.0);
    // clamped both ways
    e.set_sim_hz(0);    CHECK(e.sim_hz() == 1);
    e.set_sim_hz(9999); CHECK(e.sim_hz() == 240);
    e.shutdown();
}

// ---- lockstep ---------------------------------------------------------------
// Two in-process sessions wired back-to-back: the full peer protocol without
// a network. deliver() moves outbox packets across, like the wire would.
static void net_deliver(LockstepSession& from, LockstepSession& to) {
    for (u32 i = 0; i < from.out_count(); ++i) {
        u32 len = 0;
        const u8* p = from.out_data(i, &len);
        to.on_packet(p, len);
    }
    from.out_clear();
}

static void test_lockstep_gating_and_merge() {
    TEST("lockstep: input delay, tick gating, deterministic merge");
    static u8 storeA[LockstepSession::WINDOW * LockstepSession::MAX_NET_PLAYERS *
                     LockstepSession::BLOB_CAP + LockstepSession::OUTBOX_CAP];
    static u8 storeB[sizeof(storeA)];
    LockstepSession A, B;
    A.init(storeA); B.init(storeB);
    LockstepConfig ca; ca.player_count = 2; ca.local_player = 0; ca.input_delay = 2;
    LockstepConfig cb = ca; cb.local_player = 1;
    A.start(ca); B.start(cb);

    // pre-seeded bootstrap: ticks 1..delay ready everywhere, 3 is not
    CHECK(A.ready(1) && A.ready(2) && !A.ready(3));
    CHECK(B.ready(1) && B.ready(2));

    // A alone can execute the seeded window, then stalls — that's the gate
    A.begin_tick(1); A.begin_tick(2);
    CHECK(!A.ready(3));
    CHECK(A.waiting_tick() == 3);

    // B executes 1..2 too; cross-deliver → both can proceed
    B.begin_tick(1); B.begin_tick(2);
    net_deliver(A, B); net_deliver(B, A);
    CHECK(A.ready(3) && A.ready(4));
    CHECK(B.ready(3) && B.ready(4));

    // A queues a command during tick 3 → lands in tick 5 (3 + delay),
    // and B sees it in player 0's blob for tick 5, byte-exact.
    const u8 CMD[5] = { 9, 1, 2, 3, 4 };
    A.queue_local(CMD, sizeof(CMD));
    A.begin_tick(3); B.begin_tick(3);
    net_deliver(A, B); net_deliver(B, A);
    A.begin_tick(4); B.begin_tick(4);
    net_deliver(A, B); net_deliver(B, A);
    CHECK(A.ready(5) && B.ready(5));
    u32 len = 0;
    const u8* blob = B.commands(5, 0, &len);            // player 0 = A
    CHECK(len == sizeof(CMD) && blob && std::memcmp(blob, CMD, len) == 0);
    const u8* own = A.commands(5, 0, &len);             // A's own slot matches
    CHECK(len == sizeof(CMD) && own && std::memcmp(own, CMD, len) == 0);
    B.commands(5, 1, &len);
    CHECK(len == 0);                                    // B sent nothing
}

static void test_lockstep_hash_exchange() {
    TEST("lockstep: hash exchange in sync + desync tripwire");
    static u8 storeA[LockstepSession::WINDOW * LockstepSession::MAX_NET_PLAYERS *
                     LockstepSession::BLOB_CAP + LockstepSession::OUTBOX_CAP];
    static u8 storeB[sizeof(storeA)];
    LockstepSession A, B;
    A.init(storeA); B.init(storeB);
    LockstepConfig ca; ca.player_count = 2; ca.local_player = 0; ca.input_delay = 2;
    LockstepConfig cb = ca; cb.local_player = 1;
    A.start(ca); B.start(cb);

    // matching hashes for ticks 1..8 → still in sync
    for (u64 t = 1; t <= 8; ++t) {
        A.begin_tick(t); B.begin_tick(t);
        A.note_hash(t, 0xC0FFEE00 + t);
        B.note_hash(t, 0xC0FFEE00 + t);
        net_deliver(A, B); net_deliver(B, A);
    }
    CHECK(A.desync_tick() == -1 && B.desync_tick() == -1);
    CHECK(A.local_hash(8) == 0xC0FFEE08);

    // tick 9 diverges → both sides latch tick 9 as the desync point
    A.begin_tick(9); B.begin_tick(9);
    A.note_hash(9, 0xAAAA);
    B.note_hash(9, 0xBBBB);
    net_deliver(A, B); net_deliver(B, A);
    CHECK(A.desync_tick() == 9);
    CHECK(B.desync_tick() == 9);
}

static void test_lockstep_solo() {
    TEST("lockstep: solo session still applies the input delay");
    static u8 store[LockstepSession::WINDOW * LockstepSession::MAX_NET_PLAYERS *
                    LockstepSession::BLOB_CAP + LockstepSession::OUTBOX_CAP];
    LockstepSession S;
    S.init(store);
    LockstepConfig c; c.player_count = 1; c.local_player = 0; c.input_delay = 2;
    S.start(c);
    CHECK(S.ready(1));                       // solo never stalls…
    const u8 CMD[3] = { 1, 0, 0 };
    S.queue_local(CMD, sizeof(CMD));
    S.begin_tick(1);
    u32 len = 0;
    S.commands(1, 0, &len);
    CHECK(len == 0);                         // …but delay still applies:
    CHECK(S.ready(3));
    const u8* blob = S.commands(3, 0, &len); // command executes at 1+2
    CHECK(len == 3 && blob && blob[0] == 1);
    CHECK(S.out_count() == 0);               // and nothing hits the wire
}

// ---- drop-in sessions: late join, leave/rejoin, resync --------------------------
// A STAR of in-process peers around a host, exactly the shape shell/bliss_net.js
// builds: every guest talks only to the host, the host relays each guest packet to
// every other guest in arrival order, and every channel is reliable and ordered. The
// world is a toy (a u64 folded from every command plus who is present) so the test
// is about the PROTOCOL: a joiner that restores the host's world at tick N and the
// session state after it, replays the relayed stream, catches up, is admitted, and
// from then on agrees with everyone tick for tick; a peer that vanishes mid-flight;
// the same slot taken again; a member whose world is corrupted and resynced. The real
// world's half of the same claim (a snapshot joined over the real sim) is bliss_smoke's.
namespace dropin {

struct Msg { int kind; std::vector<u8> bytes; };   // 0 packet, 1 package, 2 resync ack, 3 "slot resynced"
enum : int { MSG_PACKET = 0, MSG_PACKAGE = 1, MSG_ACK = 2, MSG_RESYNCED = 3 };

struct Peer {
    std::vector<u8> store;
    LockstepSession s;
    u64 state = 0, tick = 0;
    bool avatar[LockstepSession::MAX_NET_PLAYERS] = {};
    std::vector<u64> hash;              // hash[t] = this peer's hash after tick t (0 = not run)
    std::deque<Msg> inq;                // what has arrived, in order, not yet taken
    bool connected = false, loaded = false, ready_sent = false;
    int conn_state = 0;                 // host's view: 0 none, 1 spectator, 2 admitting/member
    bool resyncing = false;             // host's view
    u64 resync_from = 0;                // first tick this peer's hashes are trusted again
    u8 slot = 0;
    Peer() : store(LockstepSession::storage_bytes()), hash(4096, 0) { s.init(store.data()); }
};

static u64 fold(u64 h, u64 v) { return (h ^ v) * 1099511628211ULL; }

// the toy sim: one tick, the way sim_tick_hook does it
static void sim_tick(Peer& P) {
    const u64 t = P.tick + 1;
    u8 member[8][2]; int mc = 0;
    if (P.s.active()) {
        P.s.begin_tick(t);
        for (u32 p = 0; p < LockstepSession::MAX_NET_PLAYERS; ++p) {
            u32 len = 0;
            const u8* b = P.s.commands(t, p, &len);
            for (u32 i = 0; b && i + 1 < len; i += 2) {
                if (b[i] == 'G') P.state = fold(P.state, u64(b[i + 1]) + p * 256 + 1);
                else if ((b[i] == 'J' || b[i] == 'L') && p == 0 && mc < 8) {
                    member[mc][0] = b[i] == 'J' ? LockstepSession::MEMBER_JOIN : LockstepSession::MEMBER_LEAVE;
                    member[mc][1] = b[i + 1]; ++mc;
                }
            }
        }
    }
    for (int k = 0; k < mc; ++k)
        if (P.s.apply_membership(member[k][0], member[k][1], t)) {
            P.avatar[member[k][1]] = member[k][0] == LockstepSession::MEMBER_JOIN;   // "spawn / remove"
            P.state = fold(P.state, 7919u * member[k][1] + member[k][0]);
        }
    P.state = fold(P.state, t);
    P.tick = t;
    u64 h = P.state;
    for (u32 p = 0; p < LockstepSession::MAX_NET_PLAYERS; ++p) h = fold(h, P.avatar[p] ? p + 1 : 0);
    if (t < P.hash.size()) P.hash[t] = h;
    P.s.note_hash(t, h);
}

static std::vector<u8> package(Peer& H, u8 slot, bool resync) {
    std::vector<u8> out(32 + LockstepSession::storage_bytes() / 4);
    u8* p = out.data();
    std::memcpy(p, &H.state, 8); std::memcpy(p + 8, &H.tick, 8);
    for (u32 i = 0; i < 4; ++i) p[16 + i] = H.avatar[i] ? 1 : 0;
    p[20] = slot; p[21] = resync ? 1 : 0;
    const u32 n = H.s.write_state(p + 28, u32(out.size() - 28), H.tick);
    std::memcpy(p + 24, &n, 4);
    out.resize(28 + n);
    return out;
}
static bool load(Peer& G, const std::vector<u8>& pkg) {
    const u8* p = pkg.data();
    u64 st, tk; std::memcpy(&st, p, 8); std::memcpy(&tk, p + 8, 8);
    u32 n; std::memcpy(&n, p + 24, 4);
    G.s.stop();                                    // as the world restore does
    u64 base = 0;
    if (!G.s.read_state(p + 28, n, p[20], p[21] != 0, &base) || base != tk) return false;
    G.state = st; G.tick = tk;
    for (u32 i = 0; i < 4; ++i) G.avatar[i] = p[16 + i] != 0;
    G.slot = p[20];
    G.loaded = true;
    return true;
}

struct Net {
    Peer H;                                        // the host, slot 0
    Peer* g[LockstepSession::MAX_NET_PLAYERS] = {};   // by slot; nullptr = free
    int frames = 0;
    u32 host_stalls = 0;

    void send_host_to(Peer& G, Msg m) { if (G.connected) G.inq.push_back(std::move(m)); }
    // move every outbox across the star; the host relays guest packets verbatim
    void pump() {
        for (u32 i = 0; i < H.s.out_count(); ++i) {
            u32 len = 0; const u8* d = H.s.out_data(i, &len);
            for (Peer* G : g) if (G && G->connected) G->inq.push_back({ MSG_PACKET, std::vector<u8>(d, d + len) });
        }
        H.s.out_clear();
        for (Peer* G : g) {
            if (!G || !G->connected) continue;
            for (u32 i = 0; i < G->s.out_count(); ++i) {
                u32 len = 0; const u8* d = G->s.out_data(i, &len);
                H.inq.push_back({ MSG_PACKET, std::vector<u8>(d, d + len) });
                H.inq.back().bytes.push_back(G->slot);   // the host knows which channel it came on
            }
            G->s.out_clear();
        }
    }
    // the host takes what arrived (relaying first, as the JS does)
    void host_take() {
        while (!H.inq.empty()) {
            Msg m = std::move(H.inq.front()); H.inq.pop_front();
            const u8 from = m.bytes.back(); m.bytes.pop_back();
            if (m.kind == MSG_ACK) {               // the resynced peer has the package: its bad hashes are all in
                H.s.clear_desync(from);
                if (g[from]) g[from]->resyncing = false;
                for (Peer* O : g) if (O && O->connected && O->slot != from)
                    O->inq.push_back({ MSG_RESYNCED, std::vector<u8>{ from } });
                continue;
            }
            if (!g[from] || !g[from]->connected) continue;
            for (Peer* O : g) if (O && O->connected && O->slot != from) O->inq.push_back(m);
            const int r = H.s.on_packet(m.bytes.data(), u32(m.bytes.size()));
            CHECK(r != LockstepSession::PACKET_DEFER);   // the host is never behind its own guests
        }
    }
    static void guest_take(Peer& G, Net& net) {
        while (!G.inq.empty()) {
            Msg& m = G.inq.front();
            if (m.kind == MSG_PACKAGE) {
                const bool resync = m.bytes[21] != 0;
                CHECK(load(G, m.bytes));
                if (resync) { G.inq.pop_front(); net.H.inq.push_back({ MSG_ACK, std::vector<u8>{ G.slot } }); continue; }
                G.inq.pop_front();
                continue;
            }
            if (m.kind == MSG_RESYNCED) { G.s.clear_desync(m.bytes[0]); G.inq.pop_front(); continue; }
            if (!G.loaded) break;                  // packets wait for the package in front of them
            const int r = G.s.on_packet(m.bytes.data(), u32(m.bytes.size()));
            if (r == LockstepSession::PACKET_DEFER) break;
            G.inq.pop_front();
        }
    }
    static void run(Peer& P) {
        if (P.s.ready(P.tick + 1)) sim_tick(P);
        for (int k = 0; k < 64 && P.s.behind(P.tick); ++k) sim_tick(P);
    }
    u8 free_slot() const {
        for (u8 s = 1; s < LockstepSession::MAX_NET_PLAYERS; ++s)
            if (!g[s] && !H.s.in_roster(s)) return s;
        return 0;
    }
    Peer* connect() {
        const u8 s = free_slot();
        if (!s) return nullptr;
        Peer* G = new Peer();
        G->slot = s; G->connected = true; G->conn_state = 1;
        g[s] = G;
        // the package goes first on the new channel; everything relayed after it follows
        G->inq.push_back({ MSG_PACKAGE, package(H, s, false) });
        return G;
    }
    void disconnect(u8 s) {
        Peer* G = g[s];
        G->connected = false;
        G->inq.clear();
        const u8 cmd[2] = { 'L', s };
        H.s.queue_local(cmd, 2);
        H.s.note_membership_queued();
        H.s.host_cover(s, H.tick + 1, H.tick + 1 + H.s.config().input_delay);
        delete G; g[s] = nullptr;
    }
    void frame() {
        ++frames;
        // everyone says something every frame (members' commands reach the sim; a
        // spectator's are dropped by its session, as they must be)
        const u8 hc[2] = { 'G', u8(frames * 7) };
        H.s.queue_local(hc, 2);
        for (Peer* G : g) if (G && G->loaded) { const u8 c[2] = { 'G', u8(frames * 13 + G->slot) }; G->s.queue_local(c, 2); }
        // the host: admit a caught-up spectator; resync a member that disagreed with it
        for (Peer* G : g) {
            if (!G) continue;
            if (G->conn_state == 1 && G->ready_sent && i64(H.tick) - i64(G->tick) <= 2 * i64(H.s.config().input_delay) + 2) {
                const u8 cmd[2] = { 'J', G->slot };
                H.s.queue_local(cmd, 2);
                H.s.note_membership_queued();
                G->conn_state = 2;
            }
            if (G->conn_state == 2 && !G->resyncing && (H.s.desync_mask() & (1u << G->slot)) && H.s.in_roster(G->slot)) {
                G->resyncing = true;
                G->resync_from = H.tick + 1;
                G->inq.push_back({ MSG_PACKAGE, package(H, G->slot, true) });
            }
        }
        const u64 before = H.tick;
        run(H);
        if (H.tick == before) ++host_stalls;
        for (Peer* G : g) if (G && G->loaded) run(*G);
        pump();
        host_take();
        for (Peer* G : g) if (G) {
            guest_take(*G, *this);
            if (G->loaded && G->conn_state == 1 && !G->ready_sent && G->inq.empty() && !G->s.behind(G->tick))
                G->ready_sent = true;               // "ready" (the JS sends its tick with it)
        }
    }
};

} // namespace dropin

static void test_lockstep_dropin() {
    TEST("lockstep: drop-in — late joins at different times, leave, rejoin, resync; hashes agree");
    using namespace dropin;
    Net* net = new Net();
    Peer& H = net->H;
    // the host plays alone for a while with no session at all
    for (int i = 0; i < 100; ++i) sim_tick(H);
    // …then opens its running game: the session starts at ITS tick, not at zero
    LockstepConfig c; c.player_count = 1; c.local_player = 0; c.input_delay = 2; c.open = true;
    H.s.start(c, H.tick);
    CHECK(H.s.ready(H.tick + 1) && H.s.in_roster(0) && H.s.member_count() == 1);

    Peer* A = nullptr; Peer* B = nullptr; Peer* C = nullptr; Peer* B2 = nullptr;
    u64 a_join_at = 0, b_left_at = 0;
    for (int f = 1; f <= 420; ++f) {
        if (f == 10) A = net->connect();
        if (f == 45) B = net->connect();
        if (f == 90) C = net->connect();
        net->frame();
        if (A && !a_join_at && H.s.in_roster(A->slot)) a_join_at = H.tick;
        // B vanishes mid-stream, with packets of its own still in its outbox
        if (f == 160) { CHECK(B && H.s.in_roster(B->slot)); const u8 s = B->slot; net->disconnect(s); B = nullptr; b_left_at = H.tick; }
        // the same slot taken again, once the leave has executed
        if (f == 200) { B2 = net->connect(); CHECK(B2 && B2->slot == 2); }
        // A's world is corrupted (a "desync bug"); the host notices and resyncs it
        if (f == 300) A->state ^= 0xBADu;
    }
    CHECK(A && C && B2 && a_join_at > 0 && b_left_at > 0);
    CHECK(A->slot == 1 && C->slot == 3 && B2->slot == 2);
    // everyone joined is a member, in sync, with the same roster and the same avatars
    for (Peer* G : { A, B2, C }) {
        CHECK(G->conn_state == 2 && H.s.in_roster(G->slot) && G->s.local_member());
        for (u32 p = 0; p < 4; ++p) {
            CHECK(G->avatar[p] == H.avatar[p]);
            CHECK(G->s.in_roster(p) == H.s.in_roster(p));
        }
        CHECK(G->tick + 2u * c.input_delay + 2 >= H.tick);   // live, not lagging
    }
    CHECK(H.avatar[1] && H.avatar[2] && H.avatar[3]);
    CHECK(H.s.generation(2) == 2);                      // slot 2: B, then B2
    // TICK FOR TICK: every tick a guest ran — replayed or live — matches the host's.
    // A is held to it only from its resync on (its world was deliberately broken before).
    u32 compared = 0;
    for (Peer* G : { A, B2, C }) {
        const u64 from = G == A ? A->resync_from : 1;
        for (u64 t = from; t <= G->tick && t <= H.tick; ++t) {
            if (!G->hash[t]) continue;
            if (G->hash[t] != H.hash[t]) { CHECK(G->hash[t] == H.hash[t]); std::printf("    slot %u tick %llu\n", G->slot, (unsigned long long)t); break; }
            ++compared;
        }
    }
    CHECK(compared > 600);
    CHECK(A->resync_from > 0 && !A->resyncing);          // the corruption WAS caught and repaired
    CHECK(H.s.desync_mask() == 0 && H.s.desync_tick() == -1);
    for (Peer* G : { A, B2, C }) CHECK(G->s.desync_tick() == -1);
    // the host kept playing: stalls only while somebody it was waiting for caught up
    CHECK(H.tick >= 100 + 420 - 40);
    std::printf("    host at tick %llu, %u stalled frames, %u guest ticks compared, A resynced from %llu\n",
                (unsigned long long)H.tick, net->host_stalls, compared, (unsigned long long)A->resync_from);
    for (Peer* G : net->g) delete G;
    delete net;
}

// The bootstrap a joiner gets is the start-of-session bootstrap, moved: admitted at
// tick J, it owes nothing for J+1..J+D and everything after.
static void test_lockstep_join_bootstrap() {
    TEST("lockstep: a slot joined at tick J owes blobs from J+delay+1, and a vanished one is covered");
    static u8 store[LockstepSession::WINDOW * LockstepSession::MAX_NET_PLAYERS *
                    LockstepSession::BLOB_CAP + LockstepSession::OUTBOX_CAP];
    LockstepSession S;
    S.init(store);
    LockstepConfig c; c.player_count = 1; c.local_player = 0; c.input_delay = 2; c.open = true;
    S.start(c, 50);
    CHECK(!S.required(0, 52) && S.required(0, 53));          // the host's own bootstrap
    for (u64 t = 51; t <= 60; ++t) S.begin_tick(t);
    CHECK(S.apply_membership(LockstepSession::MEMBER_JOIN, 1, 60));
    CHECK(!S.apply_membership(LockstepSession::MEMBER_JOIN, 1, 60));   // already in
    CHECK(!S.apply_membership(LockstepSession::MEMBER_JOIN, 0, 60));   // the host never joins
    CHECK(S.ready(61) && S.ready(62) && !S.ready(63));       // 61, 62 bootstrap; 63 waits on slot 1
    CHECK(S.waiting_tick() == 63);
    S.begin_tick(61);
    // slot 1 goes away: the host covers it through the leave's tick, nobody stalls
    S.out_clear();
    S.host_cover(1, 62, 64);
    CHECK(S.ready(62));
    S.begin_tick(62);                                        // (the host's own blob for 64)
    CHECK(S.ready(63) && S.ready(64));
    u32 cmds = 0;
    for (u32 i = 0; i < S.out_count(); ++i) { u32 len = 0; const u8* d = S.out_data(i, &len); if (d[0] == LockstepSession::PKT_CMD && d[1] == 1) ++cmds; }
    CHECK(cmds == 3);                                        // 62, 63, 64 — broadcast as slot 1's
    CHECK(S.apply_membership(LockstepSession::MEMBER_LEAVE, 1, 64));
    CHECK(!S.required(1, 65) && S.member_count() == 1);
    // a packet for a tick past the ring is handed back, not stored over a live slot
    u8 far[8] = { LockstepSession::PKT_CMD, 2, 0, 0, 0, 0, 0, 0 };
    const u32 t_far = u32(S.last_tick()) + LockstepSession::WINDOW + 1;
    far[2] = u8(t_far); far[3] = u8(t_far >> 8);
    CHECK(S.on_packet(far, 8) == LockstepSession::PACKET_DEFER);
    far[2] = u8(40);  far[3] = 0;                            // long executed: a harmless copy
    CHECK(S.on_packet(far, 8) == LockstepSession::PACKET_DROPPED && S.drops() == 0);
    // leaving: what this peer said and the session has not run yet comes back, in order
    const u8 K[3] = { 7, 7, 7 }, K2[2] = { 9, 9 };
    S.queue_local(K, 3);
    S.begin_tick(63);                                        // K stamped for 65
    S.queue_local(K2, 2);                                    // K2 still staged
    u8 got[16] = {};
    CHECK(S.take_local(got, sizeof(got)) == 5 && got[0] == 7 && got[2] == 7 && got[3] == 9 && got[4] == 9);
    CHECK(S.take_local(got, sizeof(got)) == 0);              // …and is forgotten
}

// ---- BlissUI: user interface as scene objects --------------------------------
// The fixture is a real scene: pool + component system + string table. UI
// "nodes" are entity ids, and the widgets are component compositions.
struct UiFixture {
    Heaps heaps;
    EntityPool pool;
    ComponentSystem comps;
    DataTable table;
    UiSystem ui;
    static constexpr u32 CAP = 256, UI_CAP = 128;
    u8 table_region[DataTable::storage_bytes(64, 4096)];
    UiFixture() {
        heaps.init(HeapConfig::dev_small());
        u8* region = static_cast<u8*>(
            heaps.sim().alloc(EntityPool::storage_bytes(CAP)));
        pool.init(region, CAP, UI_CAP);
        comps.init(&heaps.sim(), &pool, CAP);
        table.init(table_region, 64, 4096);
        ui.register_types(comps);
        ui.init(&pool, &comps, &table);
    }
    ~UiFixture() { heaps.shutdown(); }
    const float* rect(int n) { return ui.rect_of(n); }
    void update() { pool.update_world(); }
};

// ---- rich text ------------------------------------------------------------------
namespace {
struct TestSheet : RichStyleSheet {
    const char* lookup(const char* n, int len) const override {
        if (len == 2 && !std::strncmp(n, "h1", 2)) return "align=center size=28 b after=4";
        if (len == 4 && !std::strncmp(n, "quot", 4)) return "i color=#808080";
        return nullptr;
    }
};
// a fixed-advance measurer: 0.5 em per byte, so layouts can be checked by arithmetic
int g_measure_calls = 0;
float fixed_measure(const RichFont& f, const char*, int len, void*) { ++g_measure_calls; return 0.5f * f.size * float(len); }
std::string frag_text(const RichLayout& L, const RichFrag& f) { return L.plain.substr(size_t(f.start), size_t(f.len)); }
const char* LOREM =
    "The archive keeps what the river brings down: ledgers swollen with water, letters folded "
    "into boats, a psalter whose clasp has rusted shut. Each one is dried on the long tables, "
    "catalogued by hand, and racked where its kind is kept. Nothing is thrown away, because "
    "nothing here is only what it seems to be at first reading.";
}

static void test_rich_markup() {
    TEST("rich text: inline markup resolves to styles; unknown tags and entities are literal or decoded");
    RichLayout L; RichBase b; b.size = 10.f;
    rich_layout("<b>Bold</b> and <i>it <size=20>big</size></i> <color=#ff0000>red</color> "
                "<font=\"Book Face\">f</font> <u>u</u> <w=300>w</w>",
                b, 1000.f, 1000.f, nullptr, fixed_measure, nullptr, L);
    CHECK(L.plain == "Bold and it big red f u w");
    auto style_of = [&](const char* word) -> const RichStyle* {
        for (const RichFrag& f : L.frags) if (frag_text(L, f).find(word) != std::string::npos) return &L.styles[size_t(f.style)];
        return nullptr;
    };
    const RichStyle* s;
    CHECK((s = style_of("Bold")) && s->weight == 700 && !s->italic);
    CHECK((s = style_of("it")) && s->italic && s->size == 10.f);
    CHECK((s = style_of("big")) && s->italic && s->size == 20.f);     // nested, and the italic still holds
    CHECK((s = style_of("red")) && s->r == 1.f && s->g == 0.f && !s->italic);
    CHECK((s = style_of("f")) && L.families[size_t(s->family)] == "Book Face");
    CHECK((s = style_of("u")) && s->underline);
    CHECK((s = style_of("w")) && s->weight == 300);
    RichLayout E;
    rich_layout("a < b &amp; c &lt;tag&gt; <unknown> x&nbsp;y &#65;&#x42;", b, 1000.f, 1000.f, nullptr, fixed_measure, nullptr, E);
    CHECK(E.plain == "a < b & c <tag> <unknown> x\xC2\xA0y AB");
    // white space collapses; paragraphs and line breaks
    RichLayout P;
    rich_layout("  One   two\n\n\n  Three\nFour", b, 1000.f, 1000.f, nullptr, fixed_measure, nullptr, P);
    CHECK(P.plain == "One two\nThree\nFour");
    float y_two = -1, y_three = -1, y_four = -1;
    for (const RichFrag& f : P.frags) {
        const std::string t = frag_text(P, f);
        if (t == "One two") y_two = f.y;
        if (t == "Three") y_three = f.y;
        if (t == "Four") y_four = f.y;
    }
    CHECK(y_two >= 0 && y_three > y_two && y_four > y_three);
    CHECK(std::fabs((y_three - y_two) - (y_four - y_three) - b.para_after) < 0.01f);   // the paragraph gap
}

static void test_rich_icon() {
    TEST("rich text: <icon=NAME scale= tint=> is an inline sprite: U+FFFC in the plain text, its own fragment, a square of the size in force");
    RichBase b; b.size = 10.f;                      // fixed_measure: 5 px per byte
    RichLayout L;
    rich_layout("Spend <icon=icon_res_gold> gold and <size=20><icon=\"icon res silver\" scale=1.5 tint=0></size>silver",
                b, 1000.f, 1000.f, nullptr, fixed_measure, nullptr, L);
    CHECK(L.plain == "Spend \xEF\xBF\xBC gold and \xEF\xBF\xBCsilver");
    CHECK(L.icons.size() == 2);
    const RichIcon* a = L.icons.size() > 0 ? &L.icons[0] : nullptr;
    const RichIcon* c = L.icons.size() > 1 ? &L.icons[1] : nullptr;
    CHECK(a && a->name == "icon_res_gold" && a->scale == 1.f && a->tint && a->byte == 6);
    CHECK(c && c->name == "icon res silver" && c->scale == 1.5f && !c->tint);
    CHECK(L.icon_at(6) == a && !L.icon_at(7));
    int icons = 0;
    float ax = -1, aw = -1, gold_x = -1, cw = -1;
    for (const RichFrag& f : L.frags) {
        if (f.flags & RICH_FRAG_ICON) {
            ++icons;
            CHECK(f.len == 3 && L.icon_at(f.start));
            if (f.start == 6) { ax = f.x; aw = f.w; }
            else cw = f.w;
        }
        if (frag_text(L, f).find("gold") != std::string::npos) gold_x = f.x;
    }
    CHECK(icons == 2);
    CHECK(std::fabs(aw - 10.f) < 0.01f);            // a square the size in force (10 px), not three bytes of text
    CHECK(std::fabs(cw - 30.f) < 0.01f);            // scale 1.5 x size 20
    CHECK(ax > 0.f && gold_x > ax + aw);           // the text after it runs on past it (a space between)
    // a taller icon makes its line taller: the next line drops further than a plain line would
    RichLayout T, U;
    b.align = RICH_LEFT;
    rich_layout("one<br>two", b, 1000.f, 1000.f, nullptr, fixed_measure, nullptr, U);
    rich_layout("one <icon=x scale=3><br>two", b, 1000.f, 1000.f, nullptr, fixed_measure, nullptr, T);
    float u2 = 0, t2 = 0;
    for (const RichFrag& f : U.frags) if (frag_text(U, f) == "two") u2 = f.y;
    for (const RichFrag& f : T.frags) if (frag_text(T, f) == "two") t2 = f.y;
    CHECK(t2 > u2 + 5.f);
    // a tag with no name is nothing; an unknown key is ignored
    RichLayout N;
    rich_layout("a<icon=>b <icon=k bogus=7>", b, 1000.f, 1000.f, nullptr, fixed_measure, nullptr, N);
    CHECK(N.icons.size() == 1 && N.icons[0].name == "k" && N.plain == "ab \xEF\xBF\xBC");
    // <img=NAME> is the same tag (fp-art-ui's spelling); size=N is px, size=N% is of the size in force
    RichLayout I;
    rich_layout("<img=icon_journal_note> a <img=b size=24> c <img=d size=150%>", b, 1000.f, 1000.f, nullptr, fixed_measure, nullptr, I);
    CHECK(I.icons.size() == 3);
    float w0 = -1, w1 = -1, w2 = -1;
    for (const RichFrag& f : I.frags) if (f.flags & RICH_FRAG_ICON) {
        const RichIcon* ic = I.icon_at(f.start);
        if (ic && ic->name == "icon_journal_note") w0 = f.w;
        if (ic && ic->name == "b") w1 = f.w;
        if (ic && ic->name == "d") w2 = f.w;
    }
    CHECK(std::fabs(w0 - 10.f) < 0.01f && std::fabs(w1 - 24.f) < 0.01f && std::fabs(w2 - 15.f) < 0.01f);
}

static void test_rich_lines() {
    TEST("rich text: lines wrap inside the box; justify fills it; center/right align; long words split; soft hyphens");
    RichBase b; b.size = 10.f;                      // 5 px per byte with fixed_measure
    const float W = 200.f;
    RichLayout L;
    b.align = RICH_JUSTIFY;
    rich_layout(LOREM, b, W, 2000.f, nullptr, fixed_measure, nullptr, L);
    int lines = 0, justified_ok = 0, max_line = 0;
    for (const RichFrag& f : L.frags) { CHECK(f.x >= -0.01f && f.x + f.w <= W + 0.01f); if (f.line > max_line) max_line = f.line; }
    lines = max_line + 1;
    CHECK(lines > 5);
    for (int ln = 0; ln < lines - 1; ++ln) {         // every line but the last ends at the edge
        float right = 0;
        for (const RichFrag& f : L.frags) if (f.line == ln && f.x + f.w > right) right = f.x + f.w;
        if (std::fabs(right - W) < 0.05f) ++justified_ok;
    }
    CHECK(justified_ok == lines - 1);
    float last_right = 0;
    for (const RichFrag& f : L.frags) if (f.line == lines - 1 && f.x + f.w > last_right) last_right = f.x + f.w;
    CHECK(last_right < W - 1.f);                    // the last line is not stretched
    // center and right
    RichLayout C, R;
    b.align = RICH_CENTER; rich_layout("abcd", b, W, 100.f, nullptr, fixed_measure, nullptr, C);
    b.align = RICH_RIGHT;  rich_layout("abcd", b, W, 100.f, nullptr, fixed_measure, nullptr, R);
    CHECK(C.frags.size() == 1 && std::fabs(C.frags[0].x - (W - 20.f) / 2.f) < 0.01f);
    CHECK(R.frags.size() == 1 && std::fabs(R.frags[0].x - (W - 20.f)) < 0.01f);
    // a word wider than the line breaks by characters: 30 bytes x 5 px into 50 px lines
    RichLayout S; b.align = RICH_LEFT;
    rich_layout("abcdefghijklmnopqrstuvwxyz0123", b, 50.f, 1000.f, nullptr, fixed_measure, nullptr, S);
    CHECK(S.frags.size() == 3);
    for (const RichFrag& f : S.frags) CHECK(f.w <= 50.f + 0.01f);
    // a soft hyphen is where a word may break, with a hyphen drawn there
    RichLayout H;
    rich_layout("aaaa bbbbbb&shy;cccccc", b, 60.f, 1000.f, nullptr, fixed_measure, nullptr, H);
    bool hy = false;
    for (const RichFrag& f : H.frags) if ((f.flags & RICH_FRAG_HYPHEN) && frag_text(H, f).find("bbbbbb") != std::string::npos) hy = true;
    CHECK(hy);
    for (const RichFrag& f : H.frags) CHECK(frag_text(H, f).find("\xC2\xAD") == std::string::npos);   // never drawn
    // the measurer is asked (and the approximation used when there is none)
    g_measure_calls = 0;
    RichLayout Q; rich_layout("one two", b, W, 100.f, nullptr, fixed_measure, nullptr, Q);
    CHECK(g_measure_calls > 0);
    RichLayout A; rich_layout("one two", b, W, 100.f, nullptr, nullptr, nullptr, A);
    CHECK(A.frags.size() == 1 && A.frags[0].w > 0.f);
}

static void test_rich_paragraph_styles() {
    TEST("rich text: paragraph attributes, named styles, and drop caps");
    RichBase b; b.size = 10.f;
    TestSheet sheet;
    RichLayout L;
    rich_layout("<p=h1>Title</p><p indent=20>Body text here.</p><p><s=quot>quoted</s> plain</p>",
                b, 300.f, 1000.f, &sheet, fixed_measure, nullptr, L);
    const RichFrag* title = nullptr; const RichFrag* body = nullptr; const RichFrag* q = nullptr; const RichFrag* pl = nullptr;
    for (const RichFrag& f : L.frags) {
        const std::string t = frag_text(L, f);
        if (t == "Title") title = &f;
        if (t == "Body text here.") body = &f;
        if (t == "quoted") q = &f;
        if (t == "plain") pl = &f;
    }
    CHECK(title && L.styles[size_t(title->style)].size == 28.f && L.styles[size_t(title->style)].weight == 700);
    CHECK(title && std::fabs(title->x - (300.f - 5 * 14.f) / 2.f) < 0.01f);            // centred, 14 px a byte at 28
    CHECK(body && body->x == 20.f && L.styles[size_t(body->style)].size == 10.f);       // the h1 does not leak
    CHECK(q && L.styles[size_t(q->style)].italic && pl && !L.styles[size_t(pl->style)].italic);
    // a three-line drop cap: the letter is out of the text, big, and the first three lines step around it
    RichLayout D;
    rich_layout("<p drop=3 dropcolor=#8b1a1a>Once there was a player of the bodies who never slept and never left the "
                "long region, and the region was full of bodies.</p>", b, 160.f, 1000.f, nullptr, fixed_measure, nullptr, D);
    CHECK(!D.frags.empty() && (D.frags[0].flags & RICH_FRAG_DROP) && frag_text(D, D.frags[0]) == "O");
    const RichStyle& ds = D.styles[size_t(D.frags[0].style)];
    CHECK(ds.size > 30.f && std::fabs(ds.r - 0x8b / 255.f) < 0.01f);
    const float drop_w = D.frags[0].w;
    float baseline3 = -1;
    for (size_t k = 1; k < D.frags.size(); ++k) {
        const RichFrag& f = D.frags[k];
        if (f.line < 3) CHECK(f.x >= drop_w);
        if (f.line == 3) CHECK(f.x < drop_w);
        if (f.line == 2) baseline3 = f.y;
    }
    CHECK(std::fabs(D.frags[0].y - baseline3) < 0.01f);       // its baseline sits on the third line's
    CHECK(frag_text(D, D.frags[1]).rfind("nce", 0) == 0);    // the rest of the word follows the cap
}

static void test_rich_pages() {
    TEST("rich text: pagination — boxes fill, forced page breaks, no orphans or widows, byte -> page");
    RichBase b; b.size = 10.f; b.line_height = 1.0f; b.para_after = 0.f;   // 10 px lines
    // 4 lines a page
    RichLayout L;
    std::string text;
    for (int i = 0; i < 12; ++i) { if (i) text += "\n\n"; text += LOREM; }
    rich_layout(text.c_str(), b, 200.f, 40.f, nullptr, fixed_measure, nullptr, L);
    CHECK(L.pages.size() > 10);
    for (const RichPage& pg : L.pages) {
        CHECK(pg.lines >= 1 && pg.lines <= 4);
        for (int f = pg.frag_begin; f < pg.frag_end; ++f) CHECK(L.frags[size_t(f)].y <= 40.f);
    }
    for (size_t k = 1; k < L.pages.size(); ++k) CHECK(L.pages[k].byte_begin >= L.pages[k - 1].byte_end);
    const int mid = L.pages[3].byte_begin + 1;
    CHECK(L.page_of_byte(mid) == 3 && L.page_of_byte(0) == 0 && L.page_of_byte(int(L.plain.size())) == int(L.pages.size()) - 1);
    // a forced page break
    RichLayout B;
    rich_layout("First.<pagebreak>Second.\fThird.", b, 200.f, 400.f, nullptr, fixed_measure, nullptr, B);
    CHECK(B.pages.size() == 3);
    // ORPHAN: a 3-line paragraph, then one whose first line alone would end the page: it moves
    RichLayout O;
    rich_layout("aaaa bbbb cccc dddd eeee ffff\n\naaaa bbbb cccc dddd eeee ffff", b, 50.f, 40.f, nullptr, fixed_measure, nullptr, O);
    CHECK(O.pages.size() == 2 && O.pages[0].lines == 3 && O.pages[1].lines == 3);
    // ...and with keep=0 it does not
    RichLayout O2;
    rich_layout("aaaa bbbb cccc dddd eeee ffff\n\n<p keep=0>aaaa bbbb cccc dddd eeee ffff", b, 50.f, 40.f, nullptr, fixed_measure, nullptr, O2);
    CHECK(O2.pages.size() == 2 && O2.pages[0].lines == 4 && O2.pages[1].lines == 2);
    // WIDOW: five lines in four-line pages end 3 + 2, never 4 + 1
    RichLayout Wd;
    rich_layout("aaaa bbbb cccc dddd eeee ffff gggg hhhh iiii jjjj", b, 50.f, 40.f, nullptr, fixed_measure, nullptr, Wd);
    CHECK(Wd.pages.size() == 2 && Wd.pages[0].lines == 3 && Wd.pages[1].lines == 2);
    // no text: one empty page
    RichLayout N;
    rich_layout("", b, 100.f, 100.f, nullptr, fixed_measure, nullptr, N);
    CHECK(N.pages.size() == 1 && N.frags.empty());
}

static void test_ui_rich_icon_relayout() {
    TEST("ui: a rich node re-lays out when only an icon's name changes (the plain text the same), live or authored");
    UiFixture f;
    f.ui.set_measure(fixed_measure, nullptr);
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    int page = f.ui.add(cv, UI_RICH);
    f.ui.set(page, UIF_RICH_SIZE, 10);
    auto icon_name = [&]() -> std::string {
        const RichLayout* L = f.ui.rich_layout_of(page);
        if (!L) return "(no layout)";
        for (const RichFrag& fr : L->frags) if (fr.flags & RICH_FRAG_ICON) { const RichIcon* ic = L->icon_at(fr.start); return ic ? ic->name : "(none)"; }
        return "(no icon frag)";
    };
    // the live path (a script's world_ui_set_text)
    f.ui.set_text(page, "Before <icon=no_such scale=2> after");
    f.ui.solve(1000, 1000);
    CHECK(icon_name() == "no_such");
    f.ui.set_text(page, "Before <icon=circle scale=2> after");
    f.ui.solve(1000, 1000);
    const std::string live = icon_name();
    CHECK(live == "circle");
    if (live != "circle") std::printf("    live path: the icon is still '%s'\n", live.c_str());
    // the authored path (an editor's edit: the component's text_idx moves to a new string)
    int page2 = f.ui.add(cv, UI_RICH);
    f.ui.set(page2, UIF_RICH_SIZE, 10);
    auto icon_name2 = [&]() -> std::string {
        const RichLayout* L = f.ui.rich_layout_of(page2);
        if (!L) return "(no layout)";
        for (const RichFrag& fr : L->frags) if (fr.flags & RICH_FRAG_ICON) { const RichIcon* ic = L->icon_at(fr.start); return ic ? ic->name : "(none)"; }
        return "(no icon frag)";
    };
    const u32 tr = u32(f.ui.type_rich());
    const u32 text_field = 0;                            // UiRichTextState::text_idx (its first field)
    {
        f.comps.set_field(tr, page2, text_field, i32(f.table.add_str("Before <icon=no_such scale=2> after")));
        f.ui.solve(1000, 1000);
        CHECK(icon_name2() == "no_such");
        f.comps.set_field(tr, page2, text_field, i32(f.table.add_str("Before <icon=circle scale=2> after")));
        f.ui.solve(1000, 1000);
        const std::string authored = icon_name2();
        CHECK(authored == "circle");
        if (authored != "circle") std::printf("    authored path: the icon is still '%s'\n", authored.c_str());
    }
}

static void test_rich_links() {
    TEST("rich text: <a href=..> is a link span: its value kept, styled as a link (or the sheet's \"link\"), found by link_at on its page");
    RichBase b; b.size = 10; b.line_height = 1.f; b.para_after = 0;
    RichLayout L;
    rich_layout("Read <a href=\"https://example.org/a b\">the notice</a> or <a=go:menu>open the menu</a> now.", b, 1000.f, 1000.f,
                nullptr, fixed_measure, nullptr, L);
    CHECK(L.links.size() == 2 && L.links[0] == "https://example.org/a b" && L.links[1] == "go:menu");
    CHECK(L.plain == "Read the notice or open the menu now.");
    int link0 = -1, link1 = -1, plain = -1;
    float lx = 0, ly = 0;
    for (const RichFrag& f : L.frags) {
        const RichStyle& st = L.styles[size_t(f.style)];
        const std::string t = frag_text(L, f);
        if (t.find("notice") != std::string::npos) { link0 = st.link; CHECK(st.underline && std::fabs(st.b - 0xf7 / 255.f) < 0.01f); lx = f.x + f.w * 0.5f; ly = f.y - 3.f; }
        if (t.find("menu") != std::string::npos) link1 = st.link;
        if (t.find("Read") != std::string::npos) { plain = st.link; CHECK(!st.underline); }
    }
    CHECK(link0 == 0 && link1 == 1 && plain == -1);
    CHECK(L.link_at(0, lx, ly) == 0);                            // on the words
    CHECK(L.link_at(0, 1.f, ly) == -1);                          // on "Read"
    CHECK(L.link_at(0, lx, ly + 30.f) == -1);                    // below the line
    CHECK(L.link_at(1, lx, ly) == -1);                           // no such page
    // the game's own link style (a named "link"): its attributes, not the default
    struct LinkSheet : RichStyleSheet {
        const char* lookup(const char* n, int len) const override { return (len == 4 && !std::strncmp(n, "link", 4)) ? "color=#ff0000 b" : nullptr; }
    } sheet;
    RichLayout S;
    rich_layout("A <a href=https://example.org>link</a>.", b, 1000.f, 1000.f, &sheet, fixed_measure, nullptr, S);
    bool styled = false;
    for (const RichFrag& f : S.frags)
        if (S.styles[size_t(f.style)].link == 0) { const RichStyle& st = S.styles[size_t(f.style)]; styled = st.r > 0.99f && st.g < 0.01f && st.weight == 700 && !st.underline; }
    CHECK(styled);
    // an unclosed link runs to the end; a stray </a> is nothing
    RichLayout U;
    rich_layout("x </a> y <a=z>w", b, 1000.f, 1000.f, nullptr, fixed_measure, nullptr, U);
    CHECK(U.links.size() == 1 && U.plain == "x y w");
}

static void test_ui_links() {
    TEST("ui: a link in a rich node is hovered under the pointer, a press and release on it clicks it once (an event, its value, one open for the shell); a widget over it takes the point");
    UiFixture f;
    f.ui.set_measure(fixed_measure, nullptr);
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    int page = f.ui.add(cv, UI_RICH);
    f.ui.set(page, UIF_RICH_SIZE, 10); f.ui.set(page, UIF_RICH_LINE_HEIGHT, 1); f.ui.set(page, UIF_RICH_PARA_SPACE, 0);
    f.ui.set_text(page, "First visit? <a href=https://example.org/notice>Read the notice</a>, then play.");
    f.ui.solve(1000, 1000);
    const RichLayout* L = f.ui.rich_layout_of(page);
    const float* r = f.rect(page);
    CHECK(L && r && L->links.size() == 1);
    if (!L || !r) return;
    float lx = 0, ly = 0, px = 0;
    for (const RichFrag& fr : L->frags) {
        if (L->styles[size_t(fr.style)].link == 0) { lx = r[0] + fr.x + fr.w * 0.5f; ly = r[1] + fr.y - 3.f; }
        else if (frag_text(*L, fr).find("First") != std::string::npos) px = r[0] + fr.x + 2.f;
    }
    char ev[32];
    while (f.ui.poll_event(ev, sizeof ev)) {}
    // hover
    CHECK(f.ui.pointer_move(lx, ly) && f.ui.link_hovered() == page);
    CHECK(!f.ui.pointer_move(px, ly) && f.ui.link_hovered() == -1);
    // a click: down and up on it
    f.ui.pointer_move(lx, ly);
    CHECK(f.ui.pointer_button(true, lx, ly));
    CHECK(f.ui.take_link_open() == nullptr);                    // (nothing until the release)
    CHECK(f.ui.pointer_button(false, lx, ly));
    char want[32]; std::snprintf(want, sizeof want, "link:%d", page);
    CHECK(f.ui.poll_event(ev, sizeof ev) > 0 && std::string(ev) == want);
    const char* open = f.ui.take_link_open();
    CHECK(open && std::string(open) == "https://example.org/notice");
    CHECK(f.ui.take_link_open() == nullptr);                    // once
    CHECK(std::string(f.ui.link_last()) == "https://example.org/notice" && f.ui.link_last_node() == page);
    // pressed on it, released off it: no click
    CHECK(f.ui.pointer_button(true, lx, ly));
    f.ui.pointer_move(px, ly);
    f.ui.pointer_button(false, px, ly);
    CHECK(f.ui.poll_event(ev, sizeof ev) == 0 && f.ui.take_link_open() == nullptr);
    // a button over the link takes the point: no hover, no click
    int btn = f.ui.add(cv, UI_BUTTON);
    f.ui.set(btn, UIF_ANCHOR_MIN_X, 0); f.ui.set(btn, UIF_ANCHOR_MIN_Y, 0); f.ui.set(btn, UIF_ANCHOR_MAX_X, 0); f.ui.set(btn, UIF_ANCHOR_MAX_Y, 0);
    f.ui.set(btn, UIF_OFFSET_L, lx - 5); f.ui.set(btn, UIF_OFFSET_T, ly - 5); f.ui.set(btn, UIF_OFFSET_R, -(lx + 5)); f.ui.set(btn, UIF_OFFSET_B, -(ly + 5));
    f.ui.solve(1000, 1000);
    f.ui.pointer_move(lx, ly);
    CHECK(f.ui.link_hovered() == -1 && f.ui.hovered() == btn);
}

static void test_ui_rich_node() {
    TEST("ui: a UiRichText node — unbounded text, pages, styles from a UiTextStyle, interned on save");
    UiFixture f;
    f.ui.set_measure(fixed_measure, nullptr);
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    int page = f.ui.add(cv, UI_RICH);
    CHECK(page >= 0 && f.ui.type_of(page) == UI_RICH && f.comps.has(u32(f.ui.type_rich()), page));
    f.ui.set(page, UIF_RICH_SIZE, 10); f.ui.set(page, UIF_RICH_LINE_HEIGHT, 1); f.ui.set(page, UIF_RICH_PARA_SPACE, 0);
    // longer than a label's 256-byte buffer, and it survives whole
    std::string text = std::string(LOREM) + "\n\n" + LOREM;
    CHECK(text.size() > 600);
    f.ui.set_text(page, text.c_str());
    CHECK(std::string(f.ui.text_of(page)) == text);
    f.ui.solve(1000, 1000);                          // 400 x 300 box: one page
    CHECK(f.ui.rich_page_count(page) == 1);
    const u32 rev = f.ui.rich_rev(page);
    f.ui.solve(1000, 1000);
    CHECK(f.ui.rich_rev(page) == rev);              // nothing changed: no re-layout
    // a 100 x 40 box: many pages; the page is clamped and turns
    f.ui.set(page, UIF_OFFSET_R, -100); f.ui.set(page, UIF_OFFSET_B, -40);
    f.ui.solve(1000, 1000);
    const int n = f.ui.rich_page_count(page);
    CHECK(n > 5 && f.ui.rich_rev(page) != rev);
    f.ui.rich_set_page(page, 3);
    CHECK(f.ui.rich_page(page) == 3 && std::lround(f.ui.get(page, UIF_RICH_PAGE)) == 3);
    f.ui.rich_set_page(page, 999);
    CHECK(f.ui.rich_page(page) == n - 1);
    const int b3 = f.ui.rich_page_start(page, 3);
    CHECK(b3 > 0 && f.ui.rich_page_of_byte(page, b3) == 3);
    // the window size does not change the pagination (reference px)
    f.ui.set(cv, UIF_SCALE_MODE, 1); f.ui.set(cv, UIF_REF_H, 500);
    f.ui.solve(2000, 1000);                          // scale 2
    CHECK(f.ui.rich_page_count(page) == n);
    // a scene's named style
    i32 holder = f.pool.create(ENTITY_NONE);
    f.comps.attach(u32(f.ui.type_text_style()), holder);
    f.comps.set_field(u32(f.ui.type_text_style()), holder, 0, i32(f.table.add_str("big")));
    f.comps.set_field(u32(f.ui.type_text_style()), holder, 1, i32(f.table.add_str("size=20")));
    f.ui.set_text(page, "<p=big>Hi</p>");
    const RichLayout* L = f.ui.rich_layout_of(page);
    CHECK(L && !L->frags.empty() && L->styles[size_t(L->frags[0].style)].size == 20.f);
    // game-defined styles win over a scene's
    f.ui.define_text_style("big", "size=30");
    L = f.ui.rich_layout_of(page);
    CHECK(L && L->styles[size_t(L->frags[0].style)].size == 30.f);
    // saving interns the script's text into the authored field
    f.ui.set_text(page, "<i>kept</i> on save");
    f.ui.intern_strings();
    const i32 idx = f.comps.get_field(u32(f.ui.type_rich()), page, 0);
    CHECK(std::string(f.table.get_str(u32(idx))) == "<i>kept</i> on save");
    // and it is presentation: nothing here moves the sim hash
    const u64 h = f.comps.hash(HASH_SEED);
    f.ui.rich_set_page(page, 0); f.ui.set_text(page, LOREM); f.ui.solve(1000, 1000);
    CHECK(f.comps.hash(HASH_SEED) == h);
}

// PROJECT FONTS: UiText's "font" family, appended last (older scenes get ""), presentation only
static void test_ui_font_field() {
    TEST("ui: UiText's \"font\" family is an appended string field, \"\" by default, set and read back, never hashed");
    UiFixture f;
    f.table.add_str("");                               // the scene table's invariant: "" at 0
    const int cv = f.ui.add(-1, UI_CANVAS), label = f.ui.add(cv, UI_TEXT), plain = f.ui.add(cv, UI_TEXT);
    const ComponentTypeDef& d = f.comps.type(u32(f.ui.type_text()));
    CHECK(d.field_count == 10 && std::strcmp(d.fields[8].name, "font") == 0 && d.fields[8].kind == FIELD_STRING);
    CHECK(std::strcmp(d.fields[7].name, "text_weight") == 0);       // every older field where it was
    CHECK(std::strcmp(f.ui.font_of(label), "") == 0);
    const u64 h = f.comps.hash(HASH_SEED);
    const u32 rev = f.ui.text_rev();
    f.ui.set_font(label, "Test Serif");
    CHECK(std::strcmp(f.ui.font_of(label), "Test Serif") == 0 && std::strcmp(f.ui.font_of(plain), "") == 0);
    CHECK(f.ui.text_rev() == rev + 1);                  // a shell caching labels re-reads the family
    f.ui.set_font(label, "Test Serif");
    CHECK(f.ui.text_rev() == rev + 1);                  // the same family again: no change
    CHECK(std::strcmp(f.table.get_str(u32(f.comps.get_field(u32(f.ui.type_text()), label, 8))), "Test Serif") == 0);
    f.ui.set_font(label, "");
    CHECK(std::strcmp(f.ui.font_of(label), "") == 0);
    CHECK(f.comps.hash(HASH_SEED) == h);               // the interface never reaches the tick hash
}

static void test_ui_letter_spacing() {
    TEST("ui: letter spacing on a label and in rich text (ls=) reaches the measurer, the width and the draw list");
    // 10 px a character whatever the font, plus its spacing
    struct M { static float fn(const RichFont& f, const char*, int len, void*) { return (10.f + f.spacing) * float(len); } };
    UiFixture f;
    f.table.add_str("");
    f.ui.set_measure(&M::fn, nullptr);
    const int cv = f.ui.add(-1, UI_CANVAS), a = f.ui.add(cv, UI_TEXT), b = f.ui.add(cv, UI_BUTTON), p = f.ui.add(cv, UI_PANEL);
    const ComponentTypeDef& d = f.comps.type(u32(f.ui.type_text()));
    CHECK(std::strcmp(d.fields[9].name, "letter_spacing") == 0 && f.ui.get(a, UIF_LETTER_SPACING) == 0.f);
    f.ui.set_text(a, "abcd"); f.ui.set_text(b, "abcd");
    f.ui.set(a, UIF_TEXT_SIZE, 20); f.ui.set(b, UIF_TEXT_SIZE, 20);
    CHECK(f.ui.text_width(a) == 40.f);
    const u64 h = f.comps.hash(HASH_SEED);
    f.ui.set(a, UIF_LETTER_SPACING, 0.1f);                              // 2 px a character at 20 px
    CHECK(std::fabs(f.ui.text_width(a) - 48.f) < 0.01f && f.ui.text_width(b) == 40.f);
    CHECK(f.ui.text_width(p) == 0.f && f.ui.text_width(-1) == 0.f);     // not a label
    f.ui.set_text(b, "");
    CHECK(f.ui.text_width(b) == 0.f);
    CHECK(f.comps.hash(HASH_SEED) == h);
    f.ui.solve(800, 600);
    static float draw[UiSystem::DEFAULT_MAX_NODES * UI_DRAW_FLOATS];
    const int n = f.ui.build_draw_list(draw, UiSystem::DEFAULT_MAX_NODES);
    bool saw = false;
    for (int i = 0; i < n; ++i) if (int(draw[i * UI_DRAW_FLOATS + 22]) == a) saw = std::fabs(draw[i * UI_DRAW_FLOATS + 47] - 0.1f) < 1e-6f;
    CHECK(saw);
    // the player's minimum text size: the label is drawn larger, and its width says so
    const float s = static_cast<const RectTransformState*>(f.comps.state_c(u32(f.ui.type_rect()), a))->scale;
    f.ui.set_min_text_px(40.f * s);
    CHECK(std::fabs(f.ui.text_width(a) - 56.f) < 0.05f);                // 4 px a character at 40 px
    // rich text: an inline attribute, in a paragraph's and in a named style's
    RichBase rb; rb.size = 20.f;
    RichLayout L;
    rich_layout("ab<s=title>cd</s> <p ls=9>ef</p>", rb, 1000.f, 1000.f, nullptr, &M::fn, nullptr, L);
    float widest = 0.f, clamped = 0.f;
    for (const RichStyle& st : L.styles) if (st.spacing > clamped) clamped = st.spacing;
    CHECK(clamped == 2.f);
    RichLayout W;
    rich_layout("<p ls=0.1>abcd</p>", rb, 1000.f, 1000.f, nullptr, &M::fn, nullptr, W);
    for (const RichFrag& fr : W.frags) if (fr.w > widest) widest = fr.w;
    CHECK(std::fabs(widest - 48.f) < 0.01f);
    // and the approximation counts characters, not bytes
    RichFont rf{ "", 20.f, 400, false };
    const float w0 = rich_measure_approx(rf, "\xC3\xA9\xC3\xA9", 4, nullptr);
    rf.spacing = 3.f;
    CHECK(std::fabs(rich_measure_approx(rf, "\xC3\xA9\xC3\xA9", 4, nullptr) - w0 - 6.f) < 0.01f);
}

static void test_ui_dash_and_plain() {
    TEST("ui: a border's dash length reaches the draw list, scaled; a plain button hovers and clicks but is drawn as at rest");
    UiFixture f;
    f.table.add_str("");
    const int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_REF_H, 300);                                       // drawn at 2x in a 600 px window
    const int b = f.ui.add(cv, UI_BUTTON);
    f.ui.set_event(b, "go");
    f.ui.set(b, UIF_OFFSET_L, 10); f.ui.set(b, UIF_OFFSET_T, 10); f.ui.set(b, UIF_OFFSET_R, -110); f.ui.set(b, UIF_OFFSET_B, -50);
    CHECK(f.ui.get(b, UIF_BORDER_DASH) == 0.f && f.ui.get(b, UIF_BUTTON_PLAIN) == 0.f);
    static float draw[UiSystem::DEFAULT_MAX_NODES * UI_DRAW_FLOATS];
    auto slot = [&](int s) {
        const int n = f.ui.build_draw_list(draw, UiSystem::DEFAULT_MAX_NODES);
        for (int i = 0; i < n; ++i) if (int(draw[i * UI_DRAW_FLOATS + 22]) == b) return draw[i * UI_DRAW_FLOATS + s];
        return -1.f;
    };
    f.ui.solve(800, 600);
    CHECK(slot(48) == 0.f);
    f.ui.set(b, UIF_BORDER_DASH, 5);
    CHECK(slot(48) == 10.f);
    f.ui.pointer_move(100, 60);
    CHECK(f.ui.hovered() == b && slot(21) == float(UI_HOVER));
    f.ui.set(b, UIF_BUTTON_PLAIN, 1);
    CHECK(f.ui.hovered() == b && slot(21) == float(UI_NORMAL) && f.ui.navigable(b));
    f.ui.pointer_button(true, 100, 60);
    CHECK(f.ui.pressed() == b && slot(21) == float(UI_NORMAL));
    f.ui.pointer_button(false, 100, 60);
    char ev[24];
    CHECK(f.ui.poll_event(ev, 24) > 0 && std::strcmp(ev, "go") == 0);
}

static void test_ui_is_scene_objects() {
    TEST("ui: canvases and widgets are ORDINARY objects with components");
    UiFixture f;
    int cv = f.ui.add(-1, UI_CANVAS);
    int btn = f.ui.add(cv, UI_BUTTON);
    CHECK(cv >= 0 && btn >= 0);
    // real objects in the one hierarchy, parented normally
    CHECK(f.pool.is_object(cv) && f.pool.is_object(btn));
    CHECK(f.pool.parent(btn) == cv);
    CHECK(f.pool.parent(cv) == EntityPool::ROOT);
    // widgets are component COMPOSITIONS, not a class hierarchy
    CHECK(f.comps.has(u32(f.ui.type_canvas()), cv));
    CHECK(f.comps.has(u32(f.ui.type_rect()), btn));
    CHECK(f.comps.has(u32(f.ui.type_image()), btn));
    CHECK(f.comps.has(u32(f.ui.type_text()), btn));
    CHECK(f.comps.has(u32(f.ui.type_button()), btn));
    CHECK(f.ui.type_of(cv) == UI_CANVAS && f.ui.type_of(btn) == UI_BUTTON);
    // UI allocates from the PRESENTATION BAND so per-user interface can
    // never shift the ids sim spawns take
    CHECK(f.pool.is_ui(cv) && f.pool.is_ui(btn));
    i32 sim_obj = f.pool.create(ENTITY_NONE);
    CHECK(!f.pool.is_ui(sim_obj) && sim_obj < i32(f.pool.ui_base()));
    // UI churn leaves the sim allocator exactly where it was
    i32 next_sim = f.pool.create(ENTITY_NONE);
    f.ui.add(cv, UI_PANEL);
    f.pool.destroy(next_sim);
    CHECK(f.pool.create(ENTITY_NONE) == next_sim);   // same slot, UI irrelevant
    // none of the UI components is sim-hashed: the interface can never
    // desync a match
    u64 h = f.comps.hash(HASH_SEED);
    f.ui.set(btn, UIF_BG_R, 0.9f);
    f.ui.set_text(btn, "PRESS");
    CHECK(f.comps.hash(HASH_SEED) == h);
}

static void test_ui_rect_solve() {
    TEST("ui: rect-transform solve (anchors + offsets + pivot model)");
    UiFixture f;
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);                   // constant pixels
    // stretched panel: 10 px margins on every side
    int panel = f.ui.add(cv, UI_PANEL);
    f.ui.set(panel, UIF_ANCHOR_MIN_X, 0); f.ui.set(panel, UIF_ANCHOR_MIN_Y, 0);
    f.ui.set(panel, UIF_ANCHOR_MAX_X, 1); f.ui.set(panel, UIF_ANCHOR_MAX_Y, 1);
    f.ui.set(panel, UIF_OFFSET_L, 10); f.ui.set(panel, UIF_OFFSET_T, 10);
    f.ui.set(panel, UIF_OFFSET_R, 10); f.ui.set(panel, UIF_OFFSET_B, 10);
    // fixed 200x50 box hung off the panel's center anchor
    int btn = f.ui.add(panel, UI_BUTTON);
    f.ui.set(btn, UIF_ANCHOR_MIN_X, 0.5f); f.ui.set(btn, UIF_ANCHOR_MAX_X, 0.5f);
    f.ui.set(btn, UIF_ANCHOR_MIN_Y, 0.5f); f.ui.set(btn, UIF_ANCHOR_MAX_Y, 0.5f);
    f.ui.set(btn, UIF_OFFSET_L, -100); f.ui.set(btn, UIF_OFFSET_R, -100);
    f.ui.set(btn, UIF_OFFSET_T, -25);  f.ui.set(btn, UIF_OFFSET_B, -25);
    f.ui.solve(1000, 600);
    CHECK(f.rect(cv)[2] == 1000 && f.rect(cv)[3] == 600);
    CHECK(f.rect(panel)[0] == 10 && f.rect(panel)[1] == 10);
    CHECK(f.rect(panel)[2] == 980 && f.rect(panel)[3] == 580);
    // panel center = (500, 300); box = 200x50 centered there
    CHECK(f.rect(btn)[0] == 400 && f.rect(btn)[1] == 275);
    CHECK(f.rect(btn)[2] == 200 && f.rect(btn)[3] == 50);
    // resize: anchors track the new viewport
    f.ui.solve(2000, 1000);
    CHECK(f.rect(panel)[2] == 1980);
    CHECK(f.rect(btn)[2] == 200);                       // fixed box stays fixed
}

static void test_ui_interaction() {
    TEST("ui: pointer capture, hover/press states, click events");
    UiFixture f;
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    int btn = f.ui.add(cv, UI_BUTTON);
    f.ui.set(btn, UIF_OFFSET_L, 100); f.ui.set(btn, UIF_OFFSET_T, 100);
    f.ui.set(btn, UIF_OFFSET_R, -300); f.ui.set(btn, UIF_OFFSET_B, -140);
    f.ui.set_event(btn, "menu.new");
    f.update();
    f.ui.solve(800, 600);
    CHECK(!f.ui.pointer_move(50, 50));                  // empty space: declined
    CHECK(f.ui.pointer_move(150, 120));                 // over the button
    CHECK(f.ui.get(btn, UIF_VISIBLE) > 0.5f);
    CHECK(f.ui.pointer_button(true, 150, 120));         // press captured
    CHECK(f.ui.pointer_button(false, 150, 120));        // release inside = click
    char ev[24];
    CHECK(f.ui.poll_event(ev, sizeof(ev)) > 0 && std::strcmp(ev, "menu.new") == 0);
    CHECK(f.ui.poll_event(ev, sizeof(ev)) == 0);        // queue drained
    // press inside, release OUTSIDE = no click
    f.ui.pointer_button(true, 150, 120);
    f.ui.pointer_button(false, 500, 500);
    CHECK(f.ui.poll_event(ev, sizeof(ev)) == 0);
    CHECK(f.ui.find_by_event("menu.new") == btn);
    // A FAST TAP between two frames (down and up before the frame): pressed() has forgotten it,
    // pressed_since() holds it for the next frame, then lets it go
    f.ui.latch_frame();                                 // (the presses above: this frame's)
    CHECK(f.ui.pressed_since() == btn);
    f.ui.latch_frame();                                 // a frame with no press
    CHECK(f.ui.pressed_since() == -1);
    f.ui.pointer_button(true, 150, 120); f.ui.pointer_button(false, 150, 120);
    CHECK(f.ui.pressed() == -1);
    f.ui.latch_frame();
    CHECK(f.ui.pressed_since() == btn);
    CHECK(f.ui.pressed_since() == btn);                 // the whole frame
    f.ui.latch_frame();
    CHECK(f.ui.pressed_since() == -1);                  // one frame only
    f.ui.pointer_button(true, 500, 500); f.ui.pointer_button(false, 500, 500);   // a press on nothing
    f.ui.latch_frame();
    CHECK(f.ui.pressed_since() == -1);
    // invisible chain blocks interaction
    f.ui.set(cv, UIF_VISIBLE, 0);
    CHECK(!f.ui.pointer_move(150, 120));
    f.ui.set(cv, UIF_VISIBLE, 1);
    CHECK(f.ui.pointer_move(150, 120));
    // deactivating the OBJECT hides its interface, like any scene content
    f.pool.set_active(cv, false);
    f.update();
    CHECK(!f.ui.pointer_move(150, 120));
}

static void test_ui_rotation() {
    TEST("ui: rotation turns a node and its subtree about the pivot; hits follow the drawing");
    UiFixture f;
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    // a 200x40 bar centred at (400, 300), turned a quarter clockwise about its centre:
    // drawn, it stands 40 wide and 200 tall
    int bar = f.ui.add(cv, UI_BUTTON);
    f.ui.set(bar, UIF_ANCHOR_MIN_X, 0.5f); f.ui.set(bar, UIF_ANCHOR_MAX_X, 0.5f);
    f.ui.set(bar, UIF_ANCHOR_MIN_Y, 0.5f); f.ui.set(bar, UIF_ANCHOR_MAX_Y, 0.5f);
    f.ui.set(bar, UIF_OFFSET_L, -100); f.ui.set(bar, UIF_OFFSET_R, -100);
    f.ui.set(bar, UIF_OFFSET_T, -20);  f.ui.set(bar, UIF_OFFSET_B, -20);
    f.ui.set_event(bar, "bar");
    // a child hung off the bar's right end: it turns with the bar, down below it
    int tip = f.ui.add(bar, UI_BUTTON);
    f.ui.set(tip, UIF_ANCHOR_MIN_X, 1); f.ui.set(tip, UIF_ANCHOR_MAX_X, 1);
    f.ui.set(tip, UIF_ANCHOR_MIN_Y, 0.5f); f.ui.set(tip, UIF_ANCHOR_MAX_Y, 0.5f);
    f.ui.set(tip, UIF_OFFSET_L, -10); f.ui.set(tip, UIF_OFFSET_R, -10);
    f.ui.set(tip, UIF_OFFSET_T, -10); f.ui.set(tip, UIF_OFFSET_B, -10);
    f.ui.set_event(tip, "tip");
    f.update();
    f.ui.solve(800, 600);
    // what a click at (x, y) lands on, by the event it raises ("" for nothing)
    static char ev[24];
    auto click = [&](float x, float y) -> const char* {
        ev[0] = 0; f.ui.pointer_button(true, x, y); f.ui.pointer_button(false, x, y);
        if (f.ui.poll_event(ev, sizeof(ev)) <= 0) ev[0] = 0;
        return ev;
    };
    // unrotated: the bar's far right is hit, its "turned" extent is not
    CHECK(std::strcmp(click(480, 300), "bar") == 0);
    CHECK(click(400, 380)[0] == 0);
    f.ui.set(bar, UIF_ROTATION, 90);
    CHECK(f.ui.get(bar, UIF_ROTATION) == 90.f);
    f.ui.solve(800, 600);
    // LAYOUT is unchanged: the rect is still the unturned 200x40
    CHECK(f.rect(bar)[2] == 200 && f.rect(bar)[3] == 40);
    // the hit follows the drawing: 80 px BELOW centre is on the bar now, 80 px right is not
    CHECK(std::strcmp(click(400, 360), "bar") == 0);
    CHECK(click(480, 300)[0] == 0);
    // the child rides the turn: the bar's right end is now at its bottom
    CHECK(std::strcmp(click(400, 400), "tip") == 0);
    // the draw list carries the transform (slots 41..46), and a clockwise quarter
    // maps the bar's right end (500, 300) onto (400, 400)
    static float draw[UiSystem::DEFAULT_MAX_NODES * UI_DRAW_FLOATS];
    const int n = f.ui.build_draw_list(draw, UiSystem::DEFAULT_MAX_NODES);
    bool saw = false;
    for (int i = 0; i < n; ++i) {
        const float* o = draw + i * UI_DRAW_FLOATS;
        if (int(o[22]) != bar) continue;
        saw = true;
        const float x = o[41] * 500 + o[43] * 300 + o[45], y = o[42] * 500 + o[44] * 300 + o[46];
        CHECK(std::fabs(x - 400) < 0.01f && std::fabs(y - 400) < 0.01f);
    }
    CHECK(saw);
    // and an unturned node draws under the identity
    f.ui.set(bar, UIF_ROTATION, 0);
    f.ui.solve(800, 600);
    f.ui.build_draw_list(draw, UiSystem::DEFAULT_MAX_NODES);
    CHECK(draw[41] == 1 && draw[42] == 0 && draw[43] == 0 && draw[44] == 1 && draw[45] == 0 && draw[46] == 0);
}

static void test_ui_scaling() {
    TEST("ui: reference-resolution scaling (scale with viewport height)");
    UiFixture f;
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 1);
    f.ui.set(cv, UIF_REF_H, 900);
    int box = f.ui.add(cv, UI_PANEL);                   // 160x40 at anchor (0,0)
    f.ui.set(box, UIF_OFFSET_L, 20); f.ui.set(box, UIF_OFFSET_T, 20);
    f.ui.set(box, UIF_OFFSET_R, -180); f.ui.set(box, UIF_OFFSET_B, -60);
    f.ui.solve(1600, 900);                              // 1:1 at reference
    CHECK(f.rect(box)[0] == 20 && f.rect(box)[2] == 160);
    f.ui.solve(800, 450);                               // half-height viewport
    CHECK(f.rect(box)[0] == 10 && f.rect(box)[2] == 80);
    CHECK(f.rect(box)[3] == 20);
}

static void test_ui_text_weight() {
    TEST("ui: text weight is authored, defaults to normal, and reaches the draw list");
    UiFixture f;
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    int label = f.ui.add(cv, UI_TEXT);
    int btn = f.ui.add(cv, UI_BUTTON);
    f.ui.set_text(label, "HIGH SCORES");
    f.ui.set_text(btn, "PLAY");
    // A UI authored before this field existed has no weight in it, so the
    // default has to be the one thing the old renderer drew: normal.
    CHECK(f.ui.get(label, UIF_TEXT_WEIGHT) == 400.f);
    CHECK(f.ui.get(btn, UIF_TEXT_WEIGHT) == 400.f);
    // it lives on UiText, as a real reflected field — not a side table
    int t = f.ui.type_text();
    CHECK(f.comps.type(u32(t)).field_count >= 8);       // ("font" was appended after it, 2026-11-27)
    CHECK(std::strcmp(f.comps.type(u32(t)).fields[7].name, "text_weight") == 0);
    CHECK(f.comps.get_field(u32(t), label, 7) == 400000);
    // authoring it either way — flat id or the component field — agrees
    f.ui.set(label, UIF_TEXT_WEIGHT, 700);
    CHECK(f.comps.get_field(u32(t), label, 7) == 700000);
    f.comps.set_field(u32(t), btn, 7, 600000);
    CHECK(f.ui.get(btn, UIF_TEXT_WEIGHT) == 600.f);
    // clamped to the CSS range by the FieldDef, like every other field
    f.ui.set(label, UIF_TEXT_WEIGHT, 5000);
    CHECK(f.ui.get(label, UIF_TEXT_WEIGHT) == 900.f);
    f.ui.set(label, UIF_TEXT_WEIGHT, 700);
    // the shells draw from the draw list and nothing else, so it must be there
    f.update();
    f.ui.solve(1000, 600);
    static float draw[UiSystem::DEFAULT_MAX_NODES * UI_DRAW_FLOATS];
    int n = f.ui.build_draw_list(draw, UiSystem::DEFAULT_MAX_NODES);
    CHECK(n == 2);
    bool seen_label = false, seen_btn = false;
    for (int i = 0; i < n; ++i) {
        const float* o = draw + i * UI_DRAW_FLOATS;
        if (int(o[22]) == label) { seen_label = true; CHECK(o[23] == 700.f); }
        if (int(o[22]) == btn)   { seen_btn = true;   CHECK(o[23] == 600.f); }
        // a weight is not a pixel measurement: canvas scaling must not touch it
        CHECK(o[23] >= 100.f && o[23] <= 900.f);
    }
    CHECK(seen_label && seen_btn);
    // presentation, never simulation — the same rule the rest of the UI keeps
    u64 h = f.comps.hash(HASH_SEED);
    f.ui.set(label, UIF_TEXT_WEIGHT, 300);
    CHECK(f.comps.hash(HASH_SEED) == h);
}

// A UiImage that cannot show an image is a rounded rectangle with an
// aspirational name. These tests pin the three things that were missing: the
// texture reaches the draw list, "no texture" stays distinguishable from
// "the texture whose name landed at index 0", and none of it is simulation.
static void test_ui_image_texture() {
    TEST("ui: a UiImage carries a TEXTURE, tinted, fitted, and off by default");
    UiFixture f;
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    int plate = f.ui.add(cv, UI_PANEL);
    int icon = f.ui.add(cv, UI_PANEL);

    // it lives on UiImage as real reflected fields, APPENDED after radius so
    // every .bsb written before them still reads back correctly
    int t = f.ui.type_image();
    CHECK(f.comps.type(u32(t)).field_count == 17);
    CHECK(std::strcmp(f.comps.type(u32(t)).fields[10].name, "sprite") == 0);
    CHECK(std::strcmp(f.comps.type(u32(t)).fields[11].name, "img_fit") == 0);
    CHECK(std::strcmp(f.comps.type(u32(t)).fields[15].name, "img_a") == 0);

    // NOTHING by default, and the tint starts white so art arrives as painted
    CHECK(std::strcmp(f.ui.image_of(plate), "") == 0);
    CHECK(f.ui.get(plate, UIF_IMG_R) == 1.f && f.ui.get(plate, UIF_IMG_A) == 1.f);
    CHECK(f.ui.get(plate, UIF_IMG_FIT) == 0.f);

    f.ui.set_image(icon, "icon_green");
    f.ui.set(icon, UIF_IMG_FIT, float(UI_FIT_CONTAIN));
    f.ui.set(icon, UIF_IMG_A, 0.5f);
    CHECK(std::strcmp(f.ui.image_of(icon), "icon_green") == 0);

    f.update();
    f.ui.solve(1000, 600);
    static float draw[UiSystem::DEFAULT_MAX_NODES * UI_DRAW_FLOATS];
    int n = f.ui.build_draw_list(draw, UiSystem::DEFAULT_MAX_NODES);
    CHECK(n == 2);
    bool saw_plate = false, saw_icon = false;
    for (int i = 0; i < n; ++i) {
        const float* o = draw + i * UI_DRAW_FLOATS;
        if (int(o[22]) == plate) {
            saw_plate = true;
            CHECK(o[24] == -1.f);              // untextured says so, plainly
        }
        if (int(o[22]) == icon) {
            saw_icon = true;
            CHECK(o[24] >= 0.f);
            CHECK(std::strcmp(f.table.get_str(u32(o[24])), "icon_green") == 0);
            CHECK(o[25] == float(UI_FIT_CONTAIN));
            CHECK(o[26] == 1.f && o[29] == 0.5f);
        }
    }
    // Assert we actually LOOKED. Without this the loop above passes by taking
    // zero samples, which is the failure mode that reports a product bug
    // having measured nothing.
    CHECK(saw_plate && saw_icon);

    // Clearing it goes back to -1 rather than to index 0 — index 0 is a real
    // string in any loaded scene, and "no texture" must not collide with it.
    f.ui.set_image(icon, "");
    CHECK(std::strcmp(f.ui.image_of(icon), "") == 0);
    CHECK(f.comps.get_field(u32(t), icon, 10) == -1);

    // presentation, never simulation
    u64 h = f.comps.hash(HASH_SEED);
    f.ui.set_image(icon, "icon_green");
    f.ui.set(icon, UIF_IMG_B, 0.25f);
    CHECK(f.comps.hash(HASH_SEED) == h);
}

// A text field is all edge cases, so these are the edges: where the caret goes,
// what a selection replaces, that a code point is never cut in half, that a
// full buffer refuses rather than overruns, and that a focused field owns the
// keyboard so a game binding cannot steal a letter out of a word.
static void test_ui_text_input() {
    TEST("ui: a text input has focus, a caret, a selection and a commit event");
    UiFixture f;
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    int box = f.ui.add(cv, UI_INPUT);
    int other = f.ui.add(cv, UI_BUTTON);
    // Move the button off the input: both default to a 160x40 box at the
    // origin, and the later sibling wins a hit test, so an overlapping pair
    // would make the focus assertions below test stacking order instead.
    f.ui.set(other, UIF_OFFSET_T, 200); f.ui.set(other, UIF_OFFSET_B, -240);
    f.update();
    f.ui.solve(1000, 600);

    // COMPOSITION: an input is Rect + Image + Text + Input, so it reports as
    // an input and not as the label it also carries
    CHECK(f.ui.type_of(box) == UI_INPUT);
    CHECK(f.comps.has(u32(f.ui.type_text()), box));
    CHECK(f.comps.has(u32(f.ui.type_image()), box));
    CHECK(f.comps.type(u32(f.ui.type_input())).field_count == 4);
    CHECK(std::strcmp(f.comps.type(u32(f.ui.type_input())).fields[0].name,
                      "placeholder") == 0);

    // FOCUS. Nothing is focused until something is, only an input can be, and
    // a key that lands with no focus is not consumed — so it stays the game's.
    CHECK(f.ui.focus() == -1);
    CHECK(!f.ui.key(UIK_BACKSPACE, false, false));
    CHECK(!f.ui.insert_text("x"));
    f.ui.set_focus(other);
    CHECK(f.ui.focus() == -1);                  // a button is not a text field
    f.ui.set_focus(box);
    CHECK(f.ui.focus() == box);

    // TYPING, and the value IS the label — read back through the ordinary door
    CHECK(f.ui.insert_text("hello"));
    CHECK(std::strcmp(f.ui.text_of(box), "hello") == 0);
    CHECK(f.ui.caret_of(box) == 5);

    // caret movement, then insertion at the caret rather than the end
    CHECK(f.ui.key(UIK_HOME, false, false));
    CHECK(f.ui.caret_of(box) == 0);
    CHECK(f.ui.insert_text("say "));
    CHECK(std::strcmp(f.ui.text_of(box), "say hello") == 0);

    // SELECTION: shift-End selects to the end, copy sees it, typing replaces it
    CHECK(f.ui.key(UIK_HOME, false, false));
    CHECK(f.ui.key(UIK_RIGHT, true, true));      // shift+ctrl → one word
    char sel[64];
    CHECK(f.ui.selection_text(sel, int(sizeof(sel))) == 4);
    CHECK(std::strcmp(sel, "say ") == 0);
    CHECK(f.ui.insert_text("shout "));
    CHECK(std::strcmp(f.ui.text_of(box), "shout hello") == 0);

    // Left with a selection collapses to its START, not one back from the
    // caret — the behaviour every text field has.
    CHECK(f.ui.key(UIK_END, false, false));
    CHECK(f.ui.key(UIK_HOME, true, false));      // select all of it
    CHECK(f.ui.key(UIK_LEFT, false, false));
    CHECK(f.ui.caret_of(box) == 0);

    // BACKSPACE over a selection deletes the selection, not one character
    CHECK(f.ui.key(UIK_SELECT_ALL, false, false));
    CHECK(f.ui.key(UIK_BACKSPACE, false, false));
    CHECK(std::strcmp(f.ui.text_of(box), "") == 0);
    CHECK(f.ui.caret_of(box) == 0);
    // …and on an empty field it is consumed and does nothing, rather than
    // walking the caret negative
    CHECK(f.ui.key(UIK_BACKSPACE, false, false));
    CHECK(f.ui.caret_of(box) == 0);

    // UTF-8: a caret moves a WHOLE code point and Backspace never leaves half
    // a sequence behind. "é" is two bytes; "☃" is three.
    CHECK(f.ui.insert_text("a\xC3\xA9\xE2\x98\x83z"));
    CHECK(int(std::strlen(f.ui.text_of(box))) == 7);
    CHECK(f.ui.key(UIK_LEFT, false, false));     // before 'z'
    CHECK(f.ui.caret_of(box) == 6);
    CHECK(f.ui.key(UIK_LEFT, false, false));     // before the snowman, 3 bytes
    CHECK(f.ui.caret_of(box) == 3);
    CHECK(f.ui.key(UIK_BACKSPACE, false, false));// eats "é" whole
    CHECK(std::strcmp(f.ui.text_of(box), "a\xE2\x98\x83z") == 0);

    // MAX LENGTH refuses rather than overruns, and a paste that would not fit
    // is truncated on a code-point boundary
    f.ui.set(box, UIF_MAX_LEN, 6);
    CHECK(f.ui.key(UIK_SELECT_ALL, false, false));
    CHECK(f.ui.key(UIK_BACKSPACE, false, false));
    CHECK(f.ui.insert_text("abcdefghij"));
    CHECK(std::strcmp(f.ui.text_of(box), "abcdef") == 0);
    CHECK(!f.ui.insert_text("k"));               // full: refused, not truncated
    f.ui.set(box, UIF_MAX_LEN, 5);
    CHECK(f.ui.key(UIK_SELECT_ALL, false, false));
    CHECK(f.ui.key(UIK_BACKSPACE, false, false));
    CHECK(f.ui.insert_text("ab\xE2\x98\x83\xE2\x98\x83"));   // 2 + 3 + 3 bytes
    CHECK(std::strcmp(f.ui.text_of(box), "ab\xE2\x98\x83") == 0);

    // CONTROL BYTES never reach the buffer: a shell hands over whatever the
    // platform produced, and a stray newline in a single-line field draws as a
    // box the caret cannot step over.
    CHECK(f.ui.key(UIK_SELECT_ALL, false, false));
    CHECK(f.ui.key(UIK_BACKSPACE, false, false));
    f.ui.set(box, UIF_MAX_LEN, 64);
    CHECK(f.ui.insert_text("a\nb\tc"));
    CHECK(std::strcmp(f.ui.text_of(box), "abc") == 0);

    // READONLY shows and selects but refuses edits — and still CONSUMES the
    // key, so a Backspace in a read-only field cannot fall through to the game
    // and be read as "go back".
    f.ui.set(box, UIF_READONLY, 1);
    CHECK(!f.ui.insert_text("x"));
    CHECK(f.ui.key(UIK_BACKSPACE, false, false));
    CHECK(std::strcmp(f.ui.text_of(box), "abc") == 0);
    f.ui.set(box, UIF_READONLY, 0);

    // ENTER COMMITS through the SAME queue a button click uses
    f.comps.set_field(u32(f.ui.type_input()), box, 1,
                      i32(f.table.add_str("level.save")));
    CHECK(f.ui.key(UIK_ENTER, false, false));
    char ev[24];
    CHECK(f.ui.poll_event(ev, int(sizeof(ev))) == 10);
    CHECK(std::strcmp(ev, "level.save") == 0);

    // ESCAPE hands the keyboard back, so a field cannot trap every key on a
    // page whose only other exit is a mouse
    CHECK(f.ui.key(UIK_ESCAPE, false, false));
    CHECK(f.ui.focus() == -1);

    // THE DRAW LIST carries the caret, and -1 means "not focused" so a shell
    // has one number to read and nothing that can disagree with it
    f.ui.set_focus(box);
    f.ui.set_caret(box, 1, false);
    f.ui.key(UIK_END, true, false);              // select 1..3
    f.ui.solve(1000, 600);
    static float draw[UiSystem::DEFAULT_MAX_NODES * UI_DRAW_FLOATS];
    int n = f.ui.build_draw_list(draw, UiSystem::DEFAULT_MAX_NODES);
    bool saw_input = false, saw_button = false;
    for (int i = 0; i < n; ++i) {
        const float* o = draw + i * UI_DRAW_FLOATS;
        if (int(o[22]) == box) {
            saw_input = true;
            CHECK(o[0] == float(UI_INPUT));
            CHECK(o[30] == 3.f && o[31] == 1.f && o[32] == 3.f);
        }
        if (int(o[22]) == other) {
            saw_button = true;
            CHECK(o[30] == -1.f);                // never focused, says so
        }
    }
    CHECK(saw_input && saw_button);              // we actually looked

    // set_caret SNAPS to a code-point boundary: a shell measuring glyphs can
    // ask for any byte and must never be able to split one
    f.ui.key(UIK_SELECT_ALL, false, false);
    f.ui.key(UIK_BACKSPACE, false, false);
    CHECK(f.ui.insert_text("\xE2\x98\x83x"));
    f.ui.set_caret(box, 2, false);               // inside the snowman
    CHECK(f.ui.caret_of(box) == 0);

    // FOCUS FOLLOWS THE PRESS, including the click-away that ends editing
    f.ui.solve(1000, 600);
    const float* r = f.ui.rect_of(box);
    f.ui.pointer_button(true, r[0] + 2, r[1] + 2);
    CHECK(f.ui.focus() == box);
    f.ui.pointer_button(true, r[0] + r[2] + 400, r[1] + r[3] + 400);
    CHECK(f.ui.focus() == -1);

    // presentation, never simulation
    f.ui.set_focus(box);
    u64 h = f.comps.hash(HASH_SEED);
    f.ui.insert_text("typed while hashed");
    CHECK(f.comps.hash(HASH_SEED) == h);
}

// The TEXT AREA (UiTextArea, 2026-11-28): a journal's notes. Multi-line, wrapped, scrolled, with
// Up/Down by visual line, a change event at most once a frame, and none of it sim state.
static void test_ui_text_area() {
    TEST("ui: a text area wraps, scrolls, edits by line, and says when the player changed it");
    UiFixture f;
    const int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    const int ta = f.ui.add(cv, UI_TEXTAREA);
    f.ui.set(ta, UIF_OFFSET_R, -220);                // 220 x 120: an 8 px inset leaves 204 x 104
    f.ui.set(ta, UIF_OFFSET_B, -120);
    const int btn = f.ui.add(cv, UI_BUTTON);
    f.ui.set(btn, UIF_OFFSET_T, 300); f.ui.set(btn, UIF_OFFSET_B, -340);
    const u32 tt = u32(f.ui.type_text_area());
    f.comps.set_field(tt, ta, 1, i32(f.table.add_str_side("note.changed")));
    f.comps.set_field(tt, ta, 2, i32(f.table.add_str_side("note.done")));
    f.comps.set_field(tt, ta, 0, i32(f.table.add_str_side("Notes on this region")));
    f.comps.set_field(tt, ta, 8, i32(f.table.add_str_side("note.commit")));
    f.update();
    f.ui.solve(1000, 600);
    char ev[32];
    while (f.ui.poll_event(ev, int(sizeof ev))) {}

    // COMPOSITION, and what it is
    CHECK(f.ui.type_of(ta) == UI_TEXTAREA);
    CHECK(f.comps.has(u32(f.ui.type_text()), ta) && f.comps.has(u32(f.ui.type_image()), ta));
    CHECK(f.comps.type(tt).field_count == 12);
    CHECK(std::strcmp(f.ui.placeholder_of(ta), "Notes on this region") == 0);
    {   // ONE MADE AT RUN TIME: its hint, its events and its selection's colour set from code
        const int t2 = f.ui.add(cv, UI_TEXTAREA);
        f.ui.set(t2, UIF_OFFSET_T, 400); f.ui.set(t2, UIF_OFFSET_R, -220); f.ui.set(t2, UIF_OFFSET_B, -500);
        f.ui.set_placeholder(t2, "Write here.");
        CHECK(std::strcmp(f.ui.placeholder_of(t2), "Write here.") == 0);
        f.ui.set_event_of(t2, 0, "t2.commit"); f.ui.set_event_of(t2, 1, "t2.change"); f.ui.set_event_of(t2, 2, "t2.submit");
        f.ui.solve(1000, 600);
        f.ui.set_focus(t2);
        f.ui.insert_text("a");
        CHECK(f.ui.key(UIK_ENTER, false, true));
        f.ui.solve(1000, 600);
        f.ui.set_focus(-1);
        f.ui.solve(1000, 600);
        bool change = false, submit = false, commit = false;
        while (f.ui.poll_event(ev, int(sizeof ev))) {
            change |= !std::strcmp(ev, "t2.change"); submit |= !std::strcmp(ev, "t2.submit"); commit |= !std::strcmp(ev, "t2.commit");
        }
        CHECK(change && submit && commit);
        f.ui.set_event_of(btn, 0, "btn.go");
        CHECK(std::strcmp(f.ui.event_of(btn), "btn.go") == 0);
        f.ui.set(t2, UIF_SEL_R, 0.8f);
        static float dl[UiSystem::DEFAULT_MAX_NODES * UI_DRAW_FLOATS];
        const int n = f.ui.build_draw_list(dl, UiSystem::DEFAULT_MAX_NODES);
        for (int i = 0; i < n; ++i) {
            const float* o = dl + i * UI_DRAW_FLOATS;
            if (int(o[22]) == t2) CHECK(o[49] == 0.8f && std::fabs(o[50] - 0.565f) < 1e-6f && std::fabs(o[51] - 0.886f) < 1e-6f);
            if (int(o[22]) == btn) CHECK(o[49] == 0.f && o[51] == 0.f);
        }
        f.ui.remove(t2);
        f.ui.solve(1000, 600);
    }
    CHECK(f.ui.focusable(ta) && f.ui.navigable(ta) && !f.ui.focusable(btn));
    CHECK(std::strcmp(f.ui.text_of(ta), "") == 0);

    // THE VALUE is unbounded (a label's is 255 bytes), set by a script with no change event
    std::string long_text;
    for (int i = 0; i < 40; ++i) long_text += "word" + std::to_string(i) + " ";
    f.ui.set_text(ta, long_text.c_str());
    CHECK(std::strlen(f.ui.text_of(ta)) == long_text.size() && long_text.size() > 255);
    f.ui.solve(1000, 600);
    CHECK(!f.ui.poll_event(ev, int(sizeof ev)));
    // WRAPPED: every line fits the 204 px box, the lines cover the text in order, all but the last wrap
    const TaLayout* L = f.ui.text_area_layout(ta);
    CHECK(L && L->lines.size() > 3);
    bool fits = true, ordered = true;
    for (usize i = 0; L && i < L->lines.size(); ++i) {
        fits &= L->lines[i].w <= 204.f + 0.01f;
        if (i) ordered &= L->lines[i].start == L->lines[i - 1].end;
        if (i + 1 < L->lines.size()) ordered &= L->lines[i].wrapped;
    }
    CHECK(fits && ordered && L->lines.back().end == int(long_text.size()));
    // a word wider than the box alone is broken between characters, never left overflowing
    f.ui.set_text(ta, std::string(120, 'm').c_str());
    f.ui.solve(1000, 600);
    L = f.ui.text_area_layout(ta);
    CHECK(L && L->lines.size() >= 2);
    for (usize i = 0; L && i < L->lines.size(); ++i) CHECK(L->lines[i].w <= 204.f + 0.01f);
    // wrap off: one line per hard line, however long
    f.ui.set(ta, UIF_TA_WRAP, 0);
    f.ui.set_text(ta, (long_text + "\nsecond").c_str());
    f.ui.solve(1000, 600);
    CHECK(f.ui.text_area_layout(ta)->lines.size() == 2);
    f.ui.set(ta, UIF_TA_WRAP, 1);

    // TYPING: focus by a press, characters land at the caret, Enter is a new line, and the
    // `change` event comes ONCE for a frame of edits
    f.ui.set_text(ta, "");
    f.ui.solve(1000, 600);
    const float* r = f.ui.rect_of(ta);
    f.ui.pointer_button(true, r[0] + 20, r[1] + 20);
    f.ui.pointer_button(false, r[0] + 20, r[1] + 20);
    CHECK(f.ui.focus() == ta);
    CHECK(f.ui.insert_text("abcdef"));
    CHECK(f.ui.key(UIK_ENTER, false, false));
    CHECK(f.ui.insert_text("ab"));
    CHECK(f.ui.insert_text("\r\nabcdef"));             // a paste's CRLF is one new line
    CHECK(std::strcmp(f.ui.text_of(ta), "abcdef\nab\nabcdef") == 0);
    f.ui.solve(1000, 600);
    int changes = 0;
    while (f.ui.poll_event(ev, int(sizeof ev))) changes += !std::strcmp(ev, "note.changed");
    CHECK(changes == 1);
    f.ui.solve(1000, 600);
    CHECK(!f.ui.poll_event(ev, int(sizeof ev)));       // no edit, no event

    // UP AND DOWN by line, keeping the column across a shorter line
    f.ui.set_caret(ta, 4, false);                       // line 0, after "abcd"
    CHECK(f.ui.key(UIK_DOWN, false, false) && f.ui.caret_of(ta) == 9);    // "ab|" (short line: its end)
    CHECK(f.ui.key(UIK_DOWN, false, false) && f.ui.caret_of(ta) == 14);   // line 2, column 4 again
    CHECK(f.ui.key(UIK_UP, false, false) && f.ui.key(UIK_UP, false, false) && f.ui.caret_of(ta) == 4);
    CHECK(f.ui.key(UIK_UP, false, false) && f.ui.caret_of(ta) == 0);      // above the first: its start
    // HOME/END are the line's; with Ctrl, the text's
    f.ui.set_caret(ta, 8, false);
    CHECK(f.ui.key(UIK_END, false, false) && f.ui.caret_of(ta) == 9);
    CHECK(f.ui.key(UIK_HOME, false, false) && f.ui.caret_of(ta) == 7);
    CHECK(f.ui.key(UIK_END, false, true) && f.ui.caret_of(ta) == 16);
    // SELECTION across lines, copied whole, typed over
    CHECK(f.ui.key(UIK_HOME, true, true));
    std::string sel;
    CHECK(f.ui.selection_string(sel) && sel == "abcdef\nab\nabcdef");
    CHECK(f.ui.key(UIK_BACKSPACE, false, false) && std::strcmp(f.ui.text_of(ta), "") == 0);
    // ctrl+Enter is the commit; Esc gives the keyboard back
    CHECK(f.ui.key(UIK_ENTER, false, true));
    bool done = false;
    f.ui.solve(1000, 600);
    while (f.ui.poll_event(ev, int(sizeof ev))) done |= !std::strcmp(ev, "note.done");
    CHECK(done);
    CHECK(f.ui.key(UIK_ESCAPE, false, false) && f.ui.focus() == -1);
    CHECK(!f.ui.insert_text("x"));
    // COMMIT: losing focus, any way, says so once, at the next solve (after the last change)
    auto commits = [&]() { int c = 0; f.ui.solve(1000, 600); while (f.ui.poll_event(ev, int(sizeof ev))) c += !std::strcmp(ev, "note.commit"); return c; };
    CHECK(commits() == 1);                              // the Esc above
    CHECK(commits() == 0);                              // and only once
    f.ui.set_focus(ta); CHECK(commits() == 0);          // gaining focus is not a commit
    f.ui.pointer_button(true, r[0] + r[2] + 300, r[1] + r[3] + 300);   // a click away
    f.ui.pointer_button(false, r[0] + r[2] + 300, r[1] + r[3] + 300);
    CHECK(f.ui.focus() == -1 && commits() == 1);
    f.ui.set_focus(ta); commits();
    f.ui.set_focus(-1); CHECK(commits() == 1);          // a script taking focus away
    // READ-ONLY at run time (a journal locked when it is closed): still focusable, refuses edits
    f.ui.set(ta, UIF_READONLY, 1);
    CHECK(f.ui.get(ta, UIF_READONLY) == 1.f);
    f.ui.set_focus(ta);
    CHECK(f.ui.focus() == ta && !f.ui.insert_text("locked"));
    f.ui.set(ta, UIF_READONLY, 0);
    f.ui.set_focus(-1); commits();

    // MAX LENGTH in characters, not bytes: three snowmen fit a limit of 3, a fourth does not
    f.ui.set_focus(ta);
    f.ui.set(ta, UIF_MAX_LEN, 3);
    CHECK(f.ui.get(ta, UIF_MAX_LEN) == 3.f);
    CHECK(f.ui.insert_text("\xE2\x98\x83\xE2\x98\x83\xE2\x98\x83\xE2\x98\x83"));
    CHECK(std::strlen(f.ui.text_of(ta)) == 9);
    CHECK(!f.ui.insert_text("z"));
    f.ui.set(ta, UIF_MAX_LEN, 4000);
    // READ-ONLY: shows and moves, refuses edits
    f.ui.set(ta, UIF_READONLY, 1);
    CHECK(!f.ui.insert_text("z") && f.ui.key(UIK_BACKSPACE, false, false));
    CHECK(std::strlen(f.ui.text_of(ta)) == 9);
    CHECK(f.ui.key(UIK_LEFT, false, false) && f.ui.caret_of(ta) == 6);
    f.ui.set(ta, UIF_READONLY, 0);

    // THE VIEW follows the caret: forty lines in a 104 px view scroll to the end, Ctrl+Home goes
    // back to the top, and the wheel scrolls without moving the caret
    std::string many;
    for (int i = 0; i < 40; ++i) many += "line " + std::to_string(i) + "\n";
    f.ui.set_text(ta, "");
    CHECK(f.ui.insert_text(many.c_str()));
    f.ui.solve(1000, 600);
    CHECK(f.ui.get(ta, UIF_TA_SCROLL_Y) > 300.f);
    float m[8];
    CHECK(f.ui.text_area_metrics(ta, m));
    CHECK(m[6] >= r[1] && m[6] + m[1] <= r[1] + r[3] + 0.5f);   // the caret is in view
    CHECK(f.ui.key(UIK_HOME, false, true));
    f.ui.solve(1000, 600);
    CHECK(f.ui.get(ta, UIF_TA_SCROLL_Y) == 0.f);
    CHECK(f.ui.wheel(r[0] + 10, r[1] + 10, 0, 100));
    f.ui.solve(1000, 600);
    CHECK(f.ui.get(ta, UIF_TA_SCROLL_Y) > 0.f && f.ui.caret_of(ta) == 0);
    // PageDown moves by a view of lines
    f.ui.set(ta, UIF_TA_SCROLL_Y, 0);
    f.ui.solve(1000, 600);
    CHECK(f.ui.key(UIK_PAGE_DOWN, false, false));
    CHECK(f.ui.caret_of(ta) > 0 && f.ui.caret_of(ta) < int(many.size()));

    // a script's set_text puts the view at the top, even with an edit's follow still pending
    CHECK(f.ui.insert_text("one more line\n"));
    f.ui.set_text(ta, many.c_str());
    f.ui.solve(1000, 600);
    CHECK(f.ui.get(ta, UIF_TA_SCROLL_Y) == 0.f);

    // A CLICK lands on the line and the glyph under it
    f.ui.set(ta, UIF_TA_SCROLL_Y, 0);
    f.ui.set_text(ta, "first\nsecond\nthird");
    f.ui.solve(1000, 600);
    CHECK(f.ui.text_area_metrics(ta, m));
    f.ui.text_area_hit(ta, r[0] + m[2] + 1.f, r[1] + m[2] + m[1] * 1.5f, false);
    CHECK(f.ui.caret_of(ta) == 6);                       // the start of "second"
    f.ui.text_area_hit(ta, r[0] + r[2] - 2.f, r[1] + m[2] + m[1] * 2.5f, true);
    CHECK(f.ui.caret_of(ta) == 18 && f.ui.selection_string(sel) && sel == "second\nthird");

    // SAVED WITH THE SCENE as the node's authored text, whole
    f.ui.set_text(ta, long_text.c_str());
    f.ui.intern_strings();
    const auto* txt = static_cast<const UiTextState*>(f.comps.state_c(u32(f.ui.type_text()), ta));
    CHECK(txt && long_text == f.table.get_str(u32(txt->text_idx)));

    // PRESENTATION, never simulation
    const u64 h = f.comps.hash(HASH_SEED);
    f.ui.set_focus(ta);
    f.ui.insert_text("typed while hashed\nand more");
    f.ui.key(UIK_UP, false, false);
    f.ui.solve(1000, 600);
    CHECK(f.comps.hash(HASH_SEED) == h);

    // gone with its node: a focus on it is dropped
    f.ui.remove(ta);
    CHECK(f.ui.focus() == -1 && !f.ui.insert_text("x"));
}

// Clipping and scrolling. The habitat that motivated this is a tank the width
// of the window with a chest and a trust meter BELOW THE FOLD; with no scroll
// container the port shrank the tank to about two-thirds width and put the
// care panel beside it, which is a visible loss of fidelity that a person
// noticed. These tests pin the four facts that make the original layout
// possible: the scissor nests, content is measured and not authored, the
// scroll position is clamped to the content, and a widget scrolled out of
// sight cannot be clicked.
static void test_ui_clip_and_scroll() {
    TEST("ui: a clip container scissors its children, and nesting intersects");
    UiFixture f;
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    // a 200x100 box at (50,50) that clips
    int box = f.ui.add(cv, UI_PANEL);
    f.ui.set(box, UIF_OFFSET_L, 50);  f.ui.set(box, UIF_OFFSET_T, 50);
    f.ui.set(box, UIF_OFFSET_R, -250); f.ui.set(box, UIF_OFFSET_B, -150);
    f.ui.set(box, UIF_CLIP, 1);
    // a child that pokes well outside it
    int wide = f.ui.add(box, UI_PANEL);
    f.ui.set(wide, UIF_OFFSET_L, 0);  f.ui.set(wide, UIF_OFFSET_T, 0);
    f.ui.set(wide, UIF_OFFSET_R, -600); f.ui.set(wide, UIF_OFFSET_B, -400);
    f.ui.set(wide, UIF_INTERACTIVE, 1);
    f.update();
    f.ui.solve(1000, 600);

    // it is an appended RectTransform field, and OFF by default so nothing
    // that already exists starts clipping
    CHECK(f.comps.type(u32(f.ui.type_rect())).field_count >= 13);   // rotation was appended after it
    CHECK(std::strcmp(f.comps.type(u32(f.ui.type_rect())).fields[12].name, "clip") == 0);
    CHECK(f.ui.get(cv, UIF_CLIP) == 0.f);

    static float draw[UiSystem::DEFAULT_MAX_NODES * UI_DRAW_FLOATS];
    int n = f.ui.build_draw_list(draw, UiSystem::DEFAULT_MAX_NODES);
    bool saw_box = false, saw_wide = false;
    for (int i = 0; i < n; ++i) {
        const float* o = draw + i * UI_DRAW_FLOATS;
        if (int(o[22]) == box) {
            saw_box = true;
            CHECK(o[35] < 0.f);           // the CLIPPER itself is not clipped
        }
        if (int(o[22]) == wide) {
            saw_wide = true;
            CHECK(o[33] == 50.f && o[34] == 50.f);
            CHECK(o[35] == 200.f && o[36] == 100.f);
            CHECK(o[3] == 600.f);         // its own rect is untouched...
        }
    }
    CHECK(saw_box && saw_wide);           // we actually looked

    // ...and a click OUTSIDE the scissor misses, even though it is inside the
    // widget's own rectangle
    CHECK(f.ui.pointer_move(120, 80));            // inside both
    CHECK(!f.ui.pointer_move(400, 80));           // inside `wide`, outside the clip

    // NESTING INTERSECTS. An inner clip cannot escape an outer one.
    int inner = f.ui.add(box, UI_PANEL);
    f.ui.set(inner, UIF_OFFSET_L, 100); f.ui.set(inner, UIF_OFFSET_T, -20);
    f.ui.set(inner, UIF_OFFSET_R, -400); f.ui.set(inner, UIF_OFFSET_B, -300);
    f.ui.set(inner, UIF_CLIP, 1);
    int deep = f.ui.add(inner, UI_PANEL);
    f.update();
    f.ui.solve(1000, 600);
    n = f.ui.build_draw_list(draw, UiSystem::DEFAULT_MAX_NODES);
    bool saw_deep = false;
    for (int i = 0; i < n; ++i) {
        const float* o = draw + i * UI_DRAW_FLOATS;
        if (int(o[22]) != deep) continue;
        saw_deep = true;
        // outer is x 50..250, inner starts at 150 and would run to 450;
        // the meet is 150..250 horizontally, and vertically the inner box
        // starts above the outer one so the top stays the outer's 50.
        CHECK(o[33] == 150.f && o[35] == 100.f);
        CHECK(o[34] == 50.f);
    }
    CHECK(saw_deep);
}


static int ui_box(UiFixture& f, int parent, int type, float x, float y, float w, float h) {
    const int n = f.ui.add(parent, type);
    f.ui.set(n, UIF_OFFSET_L, x); f.ui.set(n, UIF_OFFSET_T, y);
    f.ui.set(n, UIF_OFFSET_R, -(x + w)); f.ui.set(n, UIF_OFFSET_B, -(y + h));
    return n;
}
static void test_ui_navigation() {
    TEST("ui nav: focus snaps between stops; hover and click through the hooks; scroll into view");
    UiFixture f;
    UiNav nav; nav.init(&f.ui, &f.pool);
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    // a window: an interactive PANEL (catches clicks, not a stop) holding a 3x2 grid of slots,
    // a label that is not interactive, a tab row above, and an interactive tooltip label
    int win = ui_box(f, cv, UI_PANEL, 100, 100, 400, 300);
    f.ui.set(win, UIF_INTERACTIVE, 1);
    int tab[2]; for (int i = 0; i < 2; ++i) tab[i] = ui_box(f, win, UI_BUTTON, 10 + i * 110, 10, 100, 30);
    int slot[6]; for (int i = 0; i < 6; ++i) slot[i] = ui_box(f, win, UI_BUTTON, 10 + (i % 3) * 60, 60 + (i / 3) * 60, 50, 50);
    int label = ui_box(f, win, UI_TEXT, 250, 60, 140, 20);               // not interactive: not a stop
    int tip = ui_box(f, win, UI_TEXT, 250, 120, 140, 20);
    f.ui.set(tip, UIF_INTERACTIVE, 1);                                     // a tooltip row: a stop
    int hidden = ui_box(f, win, UI_BUTTON, 250, 200, 50, 50);
    f.ui.set(hidden, UIF_VISIBLE, 0);
    f.ui.set_event(slot[4], "inv.s4");
    f.update(); f.ui.solve(1000, 600);

    CHECK(!f.ui.navigable(win) && !f.ui.navigable(label) && f.ui.navigable(tip) && !f.ui.navigable(hidden));
    CHECK(f.ui.navigable(slot[0]) && f.ui.navigable(tab[1]));
    const i32 roots[1] = { win };
    CHECK(nav.count(roots, 1) == 9);                                      // 2 tabs, 6 slots, 1 tooltip row
    // the scope opens on the top-left stop
    CHECK(nav.first(roots, 1, -1) == tab[0]);
    // the grid: right along a row, down a column, never diagonally across
    CHECK(nav.step(roots, 1, slot[0], NAV_RIGHT, false) == slot[1]);
    CHECK(nav.step(roots, 1, slot[1], NAV_DOWN, false) == slot[4]);
    CHECK(nav.step(roots, 1, slot[4], NAV_UP, false) == slot[1]);
    CHECK(nav.step(roots, 1, slot[0], NAV_UP, false) == tab[0]);
    CHECK(nav.step(roots, 1, slot[2], NAV_RIGHT, false) == tip);          // the tooltip row beside the grid
    CHECK(nav.step(roots, 1, slot[3], NAV_DOWN, false) == -1);            // nothing below, no wrap
    CHECK(nav.step(roots, 1, slot[3], NAV_DOWN, true) == tab[0]);         // wrap comes round from the top
    CHECK(nav.step(roots, 1, slot[3], NAV_LEFT, true) == tip);            // ...and from the far side of the row
    // overrides: an explicit neighbour wins; an excluded node is never a stop
    nav.link(slot[0], NAV_RIGHT, slot[2]);
    CHECK(nav.step(roots, 1, slot[0], NAV_RIGHT, false) == slot[2]);
    nav.exclude(slot[1], true);
    CHECK(nav.step(roots, 1, slot[4], NAV_UP, false) != slot[1]);
    nav.clear_overrides();

    // HOVER: the nav focus is the UI's hover, the state a pointer would set
    f.ui.nav_hover(slot[4]);
    CHECK(f.ui.hovered() == slot[4] && f.ui.nav_hovered() == slot[4]);
    f.ui.pointer_move(900, 500);
    CHECK(f.ui.nav_hovered() == -1);                                        // the moved pointer takes it back
    f.ui.nav_hover(slot[4]);
    f.ui.pointer_move(900, 500);                                            // the same place again: nav keeps it
    CHECK(f.ui.nav_hovered() == slot[4]);
    // ACTIVATE: the click's event, as a press and release would push it
    CHECK(f.ui.activate(slot[4]));
    char ev[32]; CHECK(f.ui.poll_event(ev, sizeof(ev)) > 0 && std::strcmp(ev, "inv.s4") == 0);
    CHECK(!f.ui.activate(label) && !f.ui.activate(hidden));
    // a text field takes focus on activate
    int field = ui_box(f, cv, UI_INPUT, 600, 100, 200, 40);
    f.ui.set(field, UIF_INTERACTIVE, 1);
    f.update(); f.ui.solve(1000, 600);
    CHECK(f.ui.activate(field) && f.ui.focus() == field);
    CHECK(f.ui.activate(slot[0]) && f.ui.focus() == -1);

    // SCROLL INTO VIEW: a 100-tall list of 60-tall rows; row 3 comes in, then row 0
    int view = ui_box(f, cv, UI_SCROLL, 600, 300, 200, 100);
    int rows[4];
    for (int i = 0; i < 4; ++i) rows[i] = ui_box(f, view, UI_BUTTON, 0, float(i * 60), 200, 60);
    f.update(); f.ui.solve(1000, 600);
    const i32 vroots[1] = { view };
    float r[4];
    CHECK(!f.ui.visible_rect(rows[3], r));                                  // clipped out entirely
    CHECK(nav.count(vroots, 1) == 2);                                       // rows 0 and 1 (part-shown) only
    f.ui.scroll_into_view(rows[3]); f.ui.solve(1000, 600);
    CHECK(f.ui.get(view, UIF_SCROLL_Y) == 140.f && f.ui.visible_rect(rows[3], r) && r[1] + r[3] <= 400.5f);
    f.ui.scroll_into_view(rows[0]); f.ui.solve(1000, 600);
    CHECK(f.ui.get(view, UIF_SCROLL_Y) == 0.f);

    // a TURNED node's visible box is the bounds of where it is drawn
    int turned = ui_box(f, cv, UI_BUTTON, 600, 500, 100, 20);
    f.ui.set(turned, UIF_ROTATION, 90);
    f.update(); f.ui.solve(1000, 600);
    CHECK(f.ui.visible_rect(turned, r) && std::fabs(r[2] - 20.f) < 0.5f && std::fabs(r[3] - 100.f) < 0.5f);

    // FIT scaling: a 1600x900 canvas on a 390x844 portrait screen scales by width
    int fit = f.ui.add(-1, UI_CANVAS);
    f.ui.set(fit, UIF_REF_W, 1600); f.ui.set(fit, UIF_REF_H, 900); f.ui.set(fit, UIF_SCALE_MODE, 2);
    int b = ui_box(f, fit, UI_BUTTON, 0, 0, 1600, 100);
    f.update(); f.ui.solve(390, 844);
    CHECK(std::fabs(f.ui.rect_of(b)[2] - 390.f) < 0.5f);
}

static void test_ui_scroll_container() {
    TEST("ui: a scroll viewport measures its content, clamps, and takes the wheel");
    UiFixture f;
    int cv = f.ui.add(-1, UI_CANVAS);
    f.ui.set(cv, UIF_SCALE_MODE, 0);
    // a 200x100 viewport at (0,0) holding four 200x60 rows = 240 tall
    int view = f.ui.add(cv, UI_SCROLL);
    f.ui.set(view, UIF_OFFSET_R, -200); f.ui.set(view, UIF_OFFSET_B, -100);
    int rows[4];
    for (int i = 0; i < 4; ++i) {
        rows[i] = f.ui.add(view, UI_BUTTON);
        f.ui.set(rows[i], UIF_OFFSET_T, float(i * 60));
        f.ui.set(rows[i], UIF_OFFSET_B, float(-(i * 60 + 60)));
        f.ui.set(rows[i], UIF_OFFSET_R, -200);
    }
    f.update();
    f.ui.solve(1000, 600);

    // The preset clips, because a viewport that does not is a panel spilling
    // over its neighbours.
    CHECK(f.ui.type_of(view) == UI_SCROLL);
    CHECK(f.ui.get(view, UIF_CLIP) == 1.f);

    // CONTENT IS MEASURED, never authored: four 60px rows.
    CHECK(f.ui.content_size(view, 1) == 240.f);
    CHECK(f.ui.content_size(view, 0) == 200.f);

    // the wheel moves it, and the last row comes into view
    CHECK(f.ui.rect_of(rows[3])[1] == 180.f);
    CHECK(f.ui.wheel(50, 50, 0, 1));
    f.ui.solve(1000, 600);
    CHECK(f.ui.get(view, UIF_SCROLL_Y) == 60.f);
    CHECK(f.ui.rect_of(rows[3])[1] == 120.f);

    // CLAMPED TO THE CONTENT, and the limit is content minus the view, so the
    // last row lands flush with the bottom rather than scrolling into space.
    for (int i = 0; i < 20; ++i) f.ui.wheel(50, 50, 0, 1);
    f.ui.solve(1000, 600);
    CHECK(f.ui.get(view, UIF_SCROLL_Y) == 140.f);      // 240 content - 100 view
    CHECK(f.ui.rect_of(rows[3])[1] == 40.f);
    // and it cannot go above the top either
    for (int i = 0; i < 20; ++i) f.ui.wheel(50, 50, 0, -1);
    f.ui.solve(1000, 600);
    CHECK(f.ui.get(view, UIF_SCROLL_Y) == 0.f);

    // A ROW SCROLLED OUT OF SIGHT IS NOT CLICKABLE. Row 3 sits at y 180..240,
    // outside the 100px viewport, so a press there must miss even though the
    // row's own rect contains the point.
    CHECK(!f.ui.pointer_move(50, 190));
    CHECK(f.ui.pointer_move(50, 30));                  // row 0 is visible
    f.ui.set(view, UIF_SCROLL_Y, 140);
    f.ui.solve(1000, 600);
    CHECK(f.ui.pointer_move(50, 90));                  // now row 3 is under it
    CHECK(f.ui.rect_of(rows[3])[1] == 40.f);

    // the bar's colour: white unless it is set, in the draw list's fg slots
    {
        static float dl[UiSystem::DEFAULT_MAX_NODES * UI_DRAW_FLOATS];
        auto fg = [&](int s) {
            const int n = f.ui.build_draw_list(dl, UiSystem::DEFAULT_MAX_NODES);
            for (int i = 0; i < n; ++i) if (int(dl[i * UI_DRAW_FLOATS + 22]) == view) return dl[i * UI_DRAW_FLOATS + 9 + s];
            return -1.f;
        };
        CHECK(fg(0) == 1.f && fg(1) == 1.f && fg(2) == 1.f);
        f.ui.set(view, UIF_BAR_R, 0.2f); f.ui.set(view, UIF_BAR_B, 0);
        CHECK(fg(0) == 0.2f && fg(1) == 1.f && fg(2) == 0.f);
    }
    // A WHEEL WITH NOTHING TO SCROLL IS NOT CONSUMED, so a list that fits does
    // not silently swallow the camera's zoom.
    int fits = f.ui.add(cv, UI_SCROLL);
    f.ui.set(fits, UIF_OFFSET_T, 300); f.ui.set(fits, UIF_OFFSET_B, -400);
    f.ui.set(fits, UIF_OFFSET_R, -200);
    int small = f.ui.add(fits, UI_PANEL);
    f.ui.set(small, UIF_OFFSET_R, -100); f.ui.set(small, UIF_OFFSET_B, -20);
    f.update();
    f.ui.solve(1000, 600);
    CHECK(!f.ui.wheel(50, 350, 0, 1));
    // A FINGER DRAGS IT, pixel for pixel: up shows what is below. Asked with no motion, it only answers
    CHECK(!f.ui.pan(50, 350, 0, 0));                        // all of it shows: nothing to drag
    CHECK(f.ui.pan(50, 50, 0, 0));
    CHECK(f.ui.pan(50, 50, 0, 30)); f.ui.solve(1000, 600);
    CHECK(f.ui.get(view, UIF_SCROLL_Y) == 110.f);
    CHECK(f.ui.pan(50, 50, 0, -90)); f.ui.solve(1000, 600);
    CHECK(f.ui.get(view, UIF_SCROLL_Y) == 140.f);           // (no farther than its end)

    // the draw list carries what a scrollbar needs, and zero for everything
    // that is not a viewport
    static float draw[UiSystem::DEFAULT_MAX_NODES * UI_DRAW_FLOATS];
    int n = f.ui.build_draw_list(draw, UiSystem::DEFAULT_MAX_NODES);
    bool saw_view = false, saw_row = false;
    for (int i = 0; i < n; ++i) {
        const float* o = draw + i * UI_DRAW_FLOATS;
        if (int(o[22]) == view) {
            saw_view = true;
            CHECK(o[38] == 240.f && o[40] == 140.f);
        }
        if (int(o[22]) == rows[0]) { saw_row = true; CHECK(o[38] == 0.f); }
    }
    CHECK(saw_view && saw_row);

    // presentation, never simulation
    u64 h = f.comps.hash(HASH_SEED);
    f.ui.wheel(50, 50, 0, -1);
    CHECK(f.comps.hash(HASH_SEED) == h);
}

// ---- collision (engine/sim/collision.h) -------------------------------------
// The whole physics contract lives in these tests, because the whole physics
// contract is "move each object back along its own trajectory in proportion to
// how far it moved". Every case below is one reading of that sentence.
static Vec3fp V(i32 x, i32 y, i32 z) {
    return { fp::from_int(x), fp::from_int(y), fp::from_int(z) };
}
// A body on the X axis: was at `from`, is at `to`, radius `r` (all in halves,
// so the interesting fractions are writable as exact integers).
static ColliderBody bodyx(i64 from_h, i64 to_h, i64 r_h, bool allow = false) {
    ColliderBody b;
    b.prev = { fp::from_ratio(from_h, 2), fp_zero, fp_zero };
    b.pos = { fp::from_ratio(to_h, 2), fp_zero, fp_zero };
    b.radius = fp::from_ratio(r_h, 2);
    b.allow_overlap = allow;
    return b;
}
static bool near_fp(fp v, fp want, i64 slop_raw) {
    i64 d = v.raw - want.raw;
    return (d < 0 ? -d : d) <= slop_raw;
}
static constexpr i64 SLOP = 1 << 14;   // ~4e-6 world units

static void test_collision_detect() {
    TEST("collision: sphere overlap test and naive pair order");
    ColliderBody b[4];
    b[0] = bodyx(0, 0, 2);          // at 0, r 1
    b[1] = bodyx(0, 3, 2);          // at 1.5, r 1 — overlaps 0
    b[2] = bodyx(0, 20, 2);         // at 10, r 1 — alone
    b[3] = bodyx(0, 4, 2);          // at 2, r 1 — exactly touching 0, overlaps 1
    CHECK(collide_overlapping(b[0], b[1]));
    CHECK(!collide_overlapping(b[0], b[2]));
    CHECK(!collide_overlapping(b[0], b[3]));       // touching is NOT overlapping
    ContactPair pairs[8];
    u32 n = collide_detect(b, 4, pairs, 8);
    CHECK(n == 2);
    // (i, j) index order with i < j — a total order the sim can rely on
    CHECK(pairs[0].a == 0 && pairs[0].b == 1);
    CHECK(pairs[1].a == 1 && pairs[1].b == 3);
    CHECK(collide_detect(b, 4, pairs, 1) == 1);    // cap respected, no overrun
}

static void test_collision_allow_overlap() {
    TEST("collision: AllowOverlap on EITHER side makes the pair report-only");
    ColliderBody a = bodyx(0, 0, 2), b = bodyx(8, 3, 2);
    CHECK(collide_resolves(a, b));
    a.allow_overlap = true;
    CHECK(!collide_resolves(a, b));
    a.allow_overlap = false; b.allow_overlap = true;
    CHECK(!collide_resolves(a, b));
    a.allow_overlap = true;
    CHECK(!collide_resolves(a, b));
    // a collision GROUP: two people in the same nonzero group pass; a person and a wall do not
    a.allow_overlap = b.allow_overlap = false;
    a.group = b.group = 1;
    CHECK(!collide_resolves(a, b));
    b.group = 0;
    CHECK(collide_resolves(a, b));
    b.group = 2;
    CHECK(collide_resolves(a, b));
}

static void test_collision_asymmetric() {
    TEST("collision: a mover hitting a stationary body pushes only ITSELF back");
    // A never moved. B flew from x=4 to x=1.5. Radii 1 + 1, so they must end
    // exactly 2 apart — and every millimetre of that must come out of B.
    ColliderBody a = bodyx(0, 0, 2);
    ColliderBody b = bodyx(8, 3, 2);
    const Vec3fp a_before = a.pos;
    CHECK(collide_overlapping(a, b));
    collide_resolve(a, b);
    CHECK(a.pos == a_before);                       // BIT-exact: it did not move
    CHECK(near_fp(b.pos.x, fp::from_int(2), SLOP));
    CHECK(!collide_overlapping(a, b));
}

static void test_collision_proportional() {
    TEST("collision: two movers give way in proportion to how far each moved");
    // A moved +1 (from −1 to 0); B moved −3 (from 4 to 1). Ratio 1:3, and the
    // arithmetic lands on exact binary fractions, so this is a bit-exact check.
    ColliderBody a = bodyx(-2, 0, 2);
    ColliderBody b = bodyx(8, 2, 2);
    collide_resolve(a, b);
    CHECK(a.pos.x == fp::from_ratio(-1, 4));        // backed off 0.25
    CHECK(b.pos.x == fp::from_ratio(7, 4));         // backed off 0.75 — 3×
    CHECK(fp_length(b.pos - a.pos) == fp::from_int(2));
    CHECK(a.pos.y == fp_zero && a.pos.z == fp_zero);
}

static void test_collision_head_on() {
    TEST("collision: equal speeds split the correction evenly");
    ColliderBody a = bodyx(-4, -1, 2);              // −2 → −0.5
    ColliderBody b = bodyx(4, 1, 2);                //  2 →  0.5
    collide_resolve(a, b);
    CHECK(near_fp(a.pos.x, fp::from_int(-1), SLOP));
    CHECK(near_fp(b.pos.x, fp::from_int(1), SLOP));
    CHECK(!collide_overlapping(a, b));
}

// ---- boxes -------------------------------------------------------------
static ColliderBody boxb(i64 x_h, i64 z_h, i64 hx_h, i64 hy_h, i64 hz_h) {
    ColliderBody b;
    b.shape = SHAPE_BOX;
    b.pos = b.prev = { fp::from_ratio(x_h, 2), fp_zero, fp::from_ratio(z_h, 2) };
    b.half = { fp::from_ratio(hx_h, 2), fp::from_ratio(hy_h, 2), fp::from_ratio(hz_h, 2) };
    return b;
}

static void test_collision_box_detect() {
    TEST("collision: sphere vs box detects by the closest surface point");
    ColliderBody wall = boxb(0, 0, 1, 2, 6);            // half (0.5, 1, 3) at origin
    ColliderBody s = bodyx(6, 6, 1);                    // r 0.5 at x=3: clear
    CHECK(!collide_overlapping(s, wall));
    CHECK(collide_gap(s, wall) == fp::from_int(2));    // 3 - 0.5 - 0.5, exact
    s = bodyx(6, 2, 1);                                 // at x=1: exactly touching
    CHECK(!collide_overlapping(s, wall));
    CHECK(collide_gap(s, wall) == fp_zero);
    s = bodyx(6, 1, 1);                                 // at x=0.5: 0.5 in
    CHECK(collide_overlapping(s, wall));
    CHECK(collide_overlapping(wall, s));                // either order
    // inside the box the gap goes negative by the depth to the nearest face
    s = bodyx(6, 0, 1);                                 // centre in the middle
    CHECK(collide_gap(s, wall) == fp::from_ratio(-2, 2));   // -(0.5 depth) - 0.5 r
    // a corner: the closest point is the corner, distance is diagonal
    s.pos = { fp::from_int(1), fp_zero, fp::from_ratio(7, 2) };  // (1, 0, 3.5)
    // corner at (0.5, 0, 3): d = (0.5, 0, 0.5), |d| = sqrt(0.5) ~ 0.7071
    CHECK(near_fp(collide_gap(s, wall), fp_sqrt(fp::from_ratio(1, 2)) - fp::from_ratio(1, 2), 1 << 12));
}

static void test_collision_box_wall_holds() {
    TEST("collision: a sphere driven into a stationary wall stops AT the wall");
    ColliderBody wall = boxb(0, 0, 1, 2, 6);
    ColliderBody s = bodyx(6, 1, 1);                    // 3 -> 0.5, r 0.5
    const Vec3fp wall_at = wall.pos;
    collide_resolve(s, wall);
    CHECK(wall.pos == wall_at);                         // did not move, bit-exact
    CHECK(near_fp(s.pos.x, fp::from_int(1), SLOP));    // face 0.5 + r 0.5
    CHECK(!collide_overlapping(s, wall));
    // the other argument order gives the same answer
    wall = boxb(0, 0, 1, 2, 6); s = bodyx(6, 1, 1);
    collide_resolve(wall, s);
    CHECK(wall.pos == wall_at);
    CHECK(near_fp(s.pos.x, fp::from_int(1), SLOP));
}

static void test_collision_box_tunnel_rewind() {
    TEST("collision: a sphere that tunnelled INSIDE a box is rewound to the face it entered");
    ColliderBody wall = boxb(0, 0, 1, 2, 6);
    ColliderBody s = bodyx(4, 0, 1);                    // 2 -> 0 (dead centre), r 0.5
    collide_resolve(s, wall);
    CHECK(near_fp(s.pos.x, fp::from_int(1), SLOP));    // back out through +X
    CHECK(!collide_overlapping(s, wall));
    // a pre-existing overlap with NO trajectory stays put (authored data)
    ColliderBody stuck = bodyx(0, 0, 1);
    collide_resolve(stuck, wall);
    CHECK(stuck.pos.x == fp_zero);
}

static void test_collision_doorway() {
    TEST("collision: two boxes with a gap are a doorway a sphere fits through");
    // walls either side of z=0, each half (0.5, 1, 1.5): faces at z=+-0.5
    ColliderBody left = boxb(0, -4, 1, 2, 3), right = boxb(0, 4, 1, 2, 3);
    ColliderBody s = bodyx(6, 0, 1);                    // r 0.5: EXACTLY fits
    s.radius = fp::from_ratio(4, 10);                   // r 0.4: fits with room
    CHECK(!collide_overlapping(s, left));
    CHECK(!collide_overlapping(s, right));
    ColliderBody b[3] = { left, right, s };
    ContactPair p[4];
    CHECK(collide_detect(b, 3, p, 4) == 0);
    // drift toward one jamb: the jamb pushes it back to the gap, the other
    // wall is untouched, and the sphere keeps its forward progress
    s.prev = { fp::from_int(3), fp_zero, fp_zero };
    s.pos = { fp_zero, fp_zero, fp::from_ratio(3, 10) };  // z 0.3 + r 0.4 > 0.5
    CHECK(collide_overlapping(s, right));
    const Vec3fp right_at = right.pos;
    collide_resolve(s, right);
    CHECK(right.pos == right_at);
    CHECK(!collide_overlapping(s, right));
    CHECK(!collide_overlapping(s, left));
    // THE REWIND IS ALONG THE BODY'S OWN TRAJECTORY, so a diagonal step into a
    // jamb gives back some forward progress too: the sphere ends up back along
    // the line it travelled, not slid along the wall. Sliding is a CONTROLLER
    // decision (step per axis, or steer along the face) and lives in game code;
    // the engine's answer is only "not inside the wall, and the wall did not
    // move". This pins that the rewind happened along the trajectory.
    CHECK(s.pos.x > fp_zero);
    CHECK(s.pos.z < fp::from_ratio(3, 10));
}

static void test_collision_box_box_bounds() {
    TEST("collision: box vs box falls back to bounding spheres");
    ColliderBody a = boxb(0, 0, 2, 2, 2);               // half 1: bound sqrt(3)
    ColliderBody m = boxb(8, 0, 2, 2, 2);               // at x 4: clear (2*1.732 < 4)
    CHECK(collide_bound_radius(a) == fp_sqrt(fp::from_int(3)));
    CHECK(!collide_overlapping(a, m));
    m.pos.x = fp::from_int(2);                          // moved 4 -> 2: overlap
    CHECK(collide_overlapping(a, m));
    collide_resolve(a, m);
    CHECK(a.pos == boxb(0, 0, 2, 2, 2).pos);
    CHECK(!collide_overlapping(a, m));
    // held at the bounding-sphere contact, 2*sqrt(3) apart
    CHECK(near_fp(m.pos.x, fp_sqrt(fp::from_int(3)) * fp::from_int(2), SLOP));
}

static void test_collision_rewind_cannot_separate() {
    TEST("collision: identical trajectories fall back to a proportional push");
    // Both bodies moved +1 this tick, so no amount of rewinding changes the
    // gap between them — and they were already overlapping when the tick
    // started. The residual push has to finish the job, still 50/50 because
    // both moved the same distance.
    ColliderBody a = bodyx(0, 2, 2);                // 0 → 1
    ColliderBody b = bodyx(1, 3, 2);                // 0.5 → 1.5
    collide_resolve(a, b);
    CHECK(!collide_overlapping(a, b));
    CHECK(near_fp(a.pos.x, fp::from_ratio(-3, 4), SLOP));
    CHECK(near_fp(b.pos.x, fp::from_ratio(5, 4), SLOP));
}

static void test_collision_nobody_moved() {
    TEST("collision: two stationary overlapping bodies are LEFT alone");
    // Nothing that happened this tick caused this overlap. The engine has no
    // trajectory to work from, and inventing one would mean silently rewriting
    // whatever a designer authored.
    ColliderBody a = bodyx(0, 0, 2);
    ColliderBody b = bodyx(1, 1, 2);
    const Vec3fp pa = a.pos, pb = b.pos;
    CHECK(collide_overlapping(a, b));
    collide_resolve(a, b);
    CHECK(a.pos == pa && b.pos == pb);
}

static void test_collision_concentric() {
    TEST("collision: concentric bodies pick ONE arbitrary axis, identically");
    ColliderBody a = bodyx(0, 0, 2);
    ColliderBody b = bodyx(4, 0, 2);                // flew from x=2 onto x=0
    collide_resolve(a, b);
    CHECK(a.pos == V(0, 0, 0));                     // a never moved
    CHECK(!collide_overlapping(a, b));
    // Repeat from scratch: same inputs, same bits. No address, no iteration
    // order and no libm anywhere in the path.
    ColliderBody a2 = bodyx(0, 0, 2), b2 = bodyx(4, 0, 2);
    collide_resolve(a2, b2);
    CHECK(b2.pos == b.pos);
}

static void test_collision_separates_everything() {
    TEST("collision: a randomized sweep always ends non-overlapping");
    // The property that matters: whatever the geometry, a resolved pair is
    // clear afterwards. Positions and trajectories come from the seeded PRNG,
    // so this is the same 400 cases on every machine.
    Pcg32 rng; rng.seed(0x51ede1a, 7);
    // ±4 world units, milli-resolution — the scale editor input actually
    // arrives at.
    auto coord = [&rng]() {
        return fp::from_ratio(i64(i32(rng.next() % 8001)) - 4000, 1000);
    };
    int checked = 0;
    for (int k = 0; k < 400; ++k) {
        ColliderBody a, b;
        a.prev = { coord(), coord(), coord() };
        a.pos = { coord(), coord(), coord() };
        b.prev = { coord(), coord(), coord() };
        b.pos = { coord(), coord(), coord() };
        a.radius = fp::from_ratio(i64(rng.next() % 2000) + 1, 1000);
        b.radius = fp::from_ratio(i64(rng.next() % 2000) + 1, 1000);
        if (!collide_overlapping(a, b)) continue;
        const Vec3fp ta = collide_trajectory(a), tb = collide_trajectory(b);
        const bool stuck = (ta.x.raw | ta.y.raw | ta.z.raw |
                            tb.x.raw | tb.y.raw | tb.z.raw) == 0;
        collide_resolve(a, b);
        ++checked;
        if (!stuck) CHECK(!collide_overlapping(a, b));
    }
    CHECK(checked > 20);   // the sweep actually generated overlaps to resolve
}


// ---- raycast: screen -> world (BE-54) ---------------------------------------
// The camera used throughout: eye at (0, 10, -20) looking along +Z with no
// roll, 50 degrees vertical, an 800x400 viewport. Written out rather than
// derived, so the expected numbers below are arithmetic anyone can redo.
static void ray_test_camera(float* eye, float* basis) {
    eye[0] = 0.f; eye[1] = 10.f; eye[2] = -20.f;
    basis[0] = 1.f; basis[1] = 0.f; basis[2] = 0.f;    // right = +X
    basis[3] = 0.f; basis[4] = 1.f; basis[5] = 0.f;    // up    = +Y
    basis[6] = 0.f; basis[7] = 0.f; basis[8] = 1.f;    // fwd   = +Z
}
static bool near_f(float a, float b, float slop) {
    float d = a - b; if (d < 0) d = -d; return d <= slop;
}

static void test_ray_from_screen_centre() {
    TEST("raycast: the centre of the screen is the camera's forward axis");
    float eye[3], basis[9];
    ray_test_camera(eye, basis);
    const Ray r = ray_from_screen(eye, basis, 50.f * 3.14159265f / 180.f,
                                  800.f, 400.f, 400.f, 200.f);
    CHECK(near_f(r.ox, 0.f, 1e-5f) && near_f(r.oy, 10.f, 1e-5f) &&
          near_f(r.oz, -20.f, 1e-5f));
    CHECK(near_f(r.dx, 0.f, 1e-5f));
    CHECK(near_f(r.dy, 0.f, 1e-5f));
    CHECK(near_f(r.dz, 1.f, 1e-5f));
}

static void test_ray_from_screen_edges() {
    TEST("raycast: the frustum edges land at the half-angle, aspect included");
    float eye[3], basis[9];
    ray_test_camera(eye, basis);
    const float fov = 50.f * 3.14159265f / 180.f;
    const float t = std::tan(fov * 0.5f);
    // TOP edge: +up by exactly tan(fov/2) before normalization, so the
    // direction's y/z ratio is that tangent. y is UP in the world and DOWN on
    // the screen -- a screen y of 0 is the TOP -- which is the sign convention
    // that is easy to get backwards and impossible to see in a 3D scene.
    const Ray top = ray_from_screen(eye, basis, fov, 800.f, 400.f, 400.f, 0.f);
    CHECK(top.dy > 0.f);
    CHECK(near_f(top.dy / top.dz, t, 1e-5f));
    const Ray bottom = ray_from_screen(eye, basis, fov, 800.f, 400.f, 400.f, 400.f);
    CHECK(bottom.dy < 0.f);
    // RIGHT edge: the same tangent scaled by the aspect ratio (800/400 = 2).
    const Ray right = ray_from_screen(eye, basis, fov, 800.f, 400.f, 800.f, 200.f);
    CHECK(right.dx > 0.f);
    CHECK(near_f(right.dx / right.dz, t * 2.f, 1e-5f));
    // Unit length, every time -- `distance` in a pick is only a distance if so.
    const float len = std::sqrt(right.dx*right.dx + right.dy*right.dy + right.dz*right.dz);
    CHECK(near_f(len, 1.f, 1e-6f));
}

static void test_ray_plane() {
    TEST("raycast: the ground query, including the two cases with no answer");
    Ray r;
    r.ox = 0; r.oy = 10; r.oz = 0;
    r.dx = 0; r.dy = -1; r.dz = 0;            // straight down
    const float t = ray_plane_y(r, 0.f);
    CHECK(near_f(t, 10.f, 1e-5f));
    float p[3];
    ray_at(r, t, p);
    CHECK(near_f(p[0], 0.f, 1e-5f) && near_f(p[1], 0.f, 1e-5f) &&
          near_f(p[2], 0.f, 1e-5f));
    // A 45-degree ray travels sqrt(2) x the drop.
    Ray d45;
    d45.ox = 0; d45.oy = 10; d45.oz = 0;
    d45.dx = 0; d45.dy = -0.70710678f; d45.dz = 0.70710678f;
    const float t45 = ray_plane_y(d45, 0.f);
    CHECK(near_f(t45, 14.1421356f, 1e-3f));
    ray_at(d45, t45, p);
    CHECK(near_f(p[2], 10.f, 1e-3f));
    // PARALLEL: no answer, and it must not be reported as a hit at infinity.
    Ray flat;
    flat.ox = 0; flat.oy = 10; flat.oz = 0;
    flat.dx = 0; flat.dy = 0; flat.dz = 1;
    CHECK(ray_plane_y(flat, 0.f) < 0.f);
    // BEHIND: looking up at a floor below is a miss, not a negative distance
    // every caller has to remember to check.
    Ray up;
    up.ox = 0; up.oy = 10; up.oz = 0;
    up.dx = 0; up.dy = 1; up.dz = 0;
    CHECK(ray_plane_y(up, 0.f) < 0.f);
}

static void test_ray_sphere() {
    TEST("raycast: ray vs sphere -- near face, tangent, miss, and inside");
    Ray r;
    r.ox = 0; r.oy = 0; r.oz = -10;
    r.dx = 0; r.dy = 0; r.dz = 1;
    const float c[3] = { 0.f, 0.f, 0.f };
    // The NEAR face at 9, not the far face at 11: a pick wants the surface
    // facing the viewer.
    CHECK(near_f(ray_sphere(r, c, 1.f), 9.f, 1e-4f));
    // Offset by just inside the radius grazes it; offset past it misses.
    Ray graze = r; graze.ox = 0.999f;
    CHECK(ray_sphere(graze, c, 1.f) > 0.f);
    Ray past = r; past.ox = 1.001f;
    CHECK(ray_sphere(past, c, 1.f) < 0.f);
    // Pointing AWAY is a miss even though the infinite line would hit.
    Ray away = r; away.dz = -1.f;
    CHECK(ray_sphere(away, c, 1.f) < 0.f);
    // Eye INSIDE the sphere: the exit point, which is the one in front of you.
    Ray inside;
    inside.ox = 0; inside.oy = 0; inside.oz = 0;
    inside.dx = 0; inside.dy = 0; inside.dz = 1;
    CHECK(near_f(ray_sphere(inside, c, 2.f), 2.f, 1e-4f));
    // A zero radius is not a sphere and cannot be hit -- the guard that keeps
    // a collider nobody configured from swallowing every click.
    CHECK(ray_sphere(r, c, 0.f) < 0.f);
}

// ---- stable draw-order sort (BE-58) -----------------------------------------
static void test_sort_key_total_order() {
    TEST("sort: the key is a total order, negatives included");
    // Two elements with the SAME order keep their original sequence, which is
    // the whole definition of stable.
    CHECK(sort_key(0, 3) < sort_key(0, 4));
    // A negative order really does sort first -- the bias, not two's-complement
    // bit patterns, decides.
    CHECK(sort_key(-4096, 0) < sort_key(0, 0));
    CHECK(sort_key(0, 0) < sort_key(1, 0));
    CHECK(sort_key(-1, 999999) < sort_key(0, 0));
    CHECK(sort_key_index(sort_key(-7, 12345)) == 12345u);
}

static void test_sort_u64_stable_and_free_when_ordered() {
    TEST("sort: equal keys keep attach order; an ordered list is already done");
    // Five sprites, three of them at order 0. Stability says 0, 1, 3 come out
    // in that sequence and not in whatever order a comparison sort happened to
    // leave them.
    const i32 orders[5] = { 0, 0, -1, 0, 5 };
    u64 keys[5], scratch[5];
    for (u32 i = 0; i < 5; ++i) keys[i] = sort_key(orders[i], i);
    CHECK(!sorted_u64(keys, 5));
    sort_u64(keys, 5, scratch);
    CHECK(sorted_u64(keys, 5));
    const u32 expect[5] = { 2, 0, 1, 3, 4 };
    for (u32 i = 0; i < 5; ++i) CHECK(sort_key_index(keys[i]) == expect[i]);

    // THE COST CLAIM, PINNED. A scene that does not use the field produces
    // keys that are already ascending, so the renderer's guard short-circuits
    // and the sort is never entered. If that ever stops being true, a
    // benchmark number in a log would be the only symptom.
    u64 flat[64];
    for (u32 i = 0; i < 64; ++i) flat[i] = sort_key(0, i);
    CHECK(sorted_u64(flat, 64));
}

static void test_sort_u64_large_and_deterministic() {
    TEST("sort: 1000 elements, seeded, and the answer is a permutation");
    Pcg32 rng; rng.seed(0x50257, 3);
    static u64 keys[1000], scratch[1000], again[1000];
    static i32 ord[1000];
    for (u32 i = 0; i < 1000; ++i) {
        ord[i] = i32(rng.next() % 8193) - 4096;      // the field's full range
        keys[i] = sort_key(ord[i], i);
    }
    for (u32 i = 0; i < 1000; ++i) again[i] = keys[i];
    sort_u64(keys, 1000, scratch);
    CHECK(sorted_u64(keys, 1000));
    // Every index appears exactly once: nothing lost, nothing duplicated by
    // the odd-pass buffer swap.
    static u8 seen[1000];
    std::memset(seen, 0, sizeof(seen));
    int dupes = 0;
    for (u32 i = 0; i < 1000; ++i) {
        const u32 idx = sort_key_index(keys[i]);
        if (idx >= 1000 || seen[idx]) ++dupes; else seen[idx] = 1;
    }
    CHECK(dupes == 0);
    // The order values themselves come out non-decreasing.
    int inversions = 0;
    for (u32 i = 1; i < 1000; ++i)
        if (ord[sort_key_index(keys[i])] < ord[sort_key_index(keys[i-1])]) ++inversions;
    CHECK(inversions == 0);
    // Same input, same output -- sorted twice from an untouched copy.
    sort_u64(again, 1000, scratch);
    int diffs = 0;
    for (u32 i = 0; i < 1000; ++i) if (again[i] != keys[i]) ++diffs;
    CHECK(diffs == 0);
    // An odd element count exercises the ragged tail of the last merge pass.
    sort_u64(keys, 999, scratch);
    CHECK(sorted_u64(keys, 999));
}

// REGIONS (2026-11-26): the occupancy box turns, moves and scales with its room, faces count as
// inside; and the tree's structure version moves for exactly the changes a frozen-set cache needs.
static void test_region_box_and_structure_version() {
    TEST("regions: the occupancy box is in the region's frame; structure_version tracks the tree");
    auto M = [](i64 milli) { return fp::from_ratio(milli, 1000); };
    Transform region{};
    region.pos = { M(100000), M(0), M(-50000) };
    region.rot = q_from_axis_angle({ fp_zero, fp_one, fp_zero }, 0x40000000u);   // a quarter turn about +Y
    const Vec3fp c = { M(0), M(2500), M(0) }, h = { M(8000), M(2500), M(3000) };
    // the room's local +X (8 m half) lies along world -Z after the turn; local +Z (3 m) along +X
    CHECK(region_box_contains(region, c, h, { M(100000), M(1000), M(-57900) }));
    CHECK(!region_box_contains(region, c, h, { M(107900), M(1000), M(-50000) }));
    CHECK(region_box_contains(region, c, h, { M(102900), M(1000), M(-50000) }));
    CHECK(region_box_contains(region, c, h, { M(100000), M(5000), M(-50000) }));    // the ceiling counts
    CHECK(!region_box_contains(region, c, h, { M(100000), M(5001), M(-50000) }));
    CHECK(!region_box_contains(region, c, h, { M(0), M(1000), M(0) }));              // another room entirely
    region.scale = M(2000);                                                          // a room drawn twice as big
    CHECK(region_box_contains(region, c, h, { M(100000), M(9000), M(-50000) }));
    CHECK(!region_box_contains(region, c, h, { M(100000), M(10001), M(-50000) }));

    alignas(16) static u8 mem[(sizeof(EntityPool::Slot) + sizeof(i32)) * 64];
    EntityPool pool;
    pool.init(mem, 64);
    const u32 v0 = pool.structure_version();
    const i32 a = pool.create(EntityPool::ROOT), b = pool.create(a);
    CHECK(pool.structure_version() != v0);
    u32 v = pool.structure_version();
    pool.local(b).pos = { M(5000), fp_zero, fp_zero };
    pool.set_active(b, false);
    pool.update_world();
    CHECK(pool.structure_version() == v);                                          // moving is not restructuring
    CHECK(pool.reparent(b, EntityPool::ROOT));
    CHECK(pool.structure_version() != v);
    v = pool.structure_version();
    pool.destroy(a);
    CHECK(pool.structure_version() != v);
}

static void test_names_version() {
    TEST("entities: names_version moves on a rename, a reset and a restore -- never on a make, destroy, move or reparent");
    alignas(16) static u8 mem[(sizeof(EntityPool::Slot) + sizeof(i32)) * 64];
    EntityPool pool;
    pool.init(mem, 64);
    u32 n = pool.names_version();
    const i32 a = pool.create(EntityPool::ROOT), b = pool.create(a);
    CHECK(pool.names_version() == n);                                              // new objects are nameless
    pool.local(b).pos = { fp_one, fp_zero, fp_zero };
    pool.set_active(b, false);
    pool.update_world();
    CHECK(pool.reparent(b, EntityPool::ROOT));
    CHECK(pool.names_version() == n);                                              // moving a book keeps every name
    pool.set_name_idx(b, 7);
    CHECK(pool.names_version() != n); n = pool.names_version();
    pool.set_name_idx(b, 7);
    CHECK(pool.names_version() == n);                                              // the same name again is no change
    pool.destroy(b);
    CHECK(pool.names_version() == n);
    const i32 c = pool.create(EntityPool::ROOT);                                   // b's slot again, same counts as before
    CHECK(c == b && pool.names_version() == n);
    pool.set_name_idx(c, 9);                                                       // ... and renamed: the case a name cache must see
    CHECK(pool.names_version() != n); n = pool.names_version();
    pool.raw_begin(2, 64); (void)a;
    CHECK(pool.names_version() != n); n = pool.names_version();
    CHECK(pool.raw_place(1, 1, EntityPool::ROOT, 1, 3, Transform{}));
    CHECK(pool.names_version() != n);
}

int main() {
    test_fp_basics();
    test_fp_wide_division();
    test_fp_sqrt();
    test_fp_trig();
    test_fp_determinism_golden();
    test_pcg32();
    test_quat_basics();
    test_quat_composition();
    test_scene_hierarchy();
    test_scene_lifecycle_determinism();
    test_datatable();
    test_datatable_scale();
    test_datatable_grows();
    test_lz();
    test_delta();
    test_save_file();
    test_sealed_subtrees();
    test_change_log();
    test_component_maps();
    test_component_system();
    test_frame_hook_determinism();
    test_frame_hook_purity_guard();
    test_hashed_bytes();
    test_hash_type_parts();
    test_q_from_forward();
    test_profiler();
    test_capture_ring();
    test_heaps_lifecycle();
    test_pool_determinism();
    test_freelist();
    test_handles();
    test_bus_deferred_fifo();
    test_bus_publish_during_drain();
    test_bus_channel_order();
    test_input_generic_events();
    test_input_one_function_per_input();
    test_input_contexts();
    test_input_pads();
    test_input_touch_zones();
    test_input_touch_taps();
    test_input_nav_layer();
    test_input_pad_tuning();
    test_input_axes();
    test_input_axes_routing();
    test_input_pointer_lock();
    test_serial_mapping();
    test_engine_tick_cadence();
    test_engine_negative_dt();
    test_engine_tick_rate_setting();
    test_lockstep_gating_and_merge();
    test_lockstep_hash_exchange();
    test_lockstep_solo();
    test_lockstep_join_bootstrap();
    test_lockstep_dropin();
    test_ui_is_scene_objects();
    test_ui_font_field();
    test_ui_letter_spacing();
    test_ui_dash_and_plain();
    test_ui_rect_solve();
    test_ui_interaction();
    test_ui_rotation();
    test_rich_markup();
    test_rich_lines();
    test_rich_icon();
    test_rich_paragraph_styles();
    test_rich_pages();
    test_rich_links();
    test_ui_links();
    test_ui_rich_node();
    test_ui_rich_icon_relayout();
    test_ui_scaling();
    test_ui_text_weight();
    test_ui_image_texture();
    test_ui_text_input();
    test_ui_text_area();
    test_ui_clip_and_scroll();
    test_ui_scroll_container();
    test_ui_navigation();
    test_collision_detect();
    test_collision_allow_overlap();
    test_collision_asymmetric();
    test_collision_proportional();
    test_collision_head_on();
    test_collision_box_detect();
    test_collision_box_wall_holds();
    test_collision_box_tunnel_rewind();
    test_collision_doorway();
    test_collision_box_box_bounds();
    test_collision_rewind_cannot_separate();
    test_collision_nobody_moved();
    test_collision_concentric();
    test_collision_separates_everything();
    test_ray_from_screen_centre();
    test_ray_from_screen_edges();
    test_ray_plane();
    test_ray_sphere();
    test_sort_key_total_order();
    test_sort_u64_stable_and_free_when_ordered();
    test_sort_u64_large_and_deterministic();
    test_region_box_and_structure_version();
    test_names_version();

    rigid_test::run_all();
    if (g_failures) { std::printf("\n%d FAILURE(S)\n", g_failures); return 1; }
    std::printf("\nall tests passed\n");
    return 0;
}
