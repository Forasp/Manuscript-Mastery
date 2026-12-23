#include <vector>
#include <algorithm>
#include "components.h"
#include "../core/prof.h"
#include "entity.h"
#include "../core/heap.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace bliss {

void ComponentSystem::init(BumpAllocator* pool_heap, EntityPool* entities, u32 entity_cap) {
    heap_ = pool_heap;
    entities_ = entities;
    entity_cap_ = entity_cap;
    type_count_ = 0;
}

struct CapOverride { char name[48]; u32 capacity; };
static CapOverride g_cap_overrides[64];
static u32 g_cap_override_count = 0;

bool ComponentSystem::set_capacity_override(const char* type_name, u32 capacity) {
    if (!type_name || !*type_name || std::strlen(type_name) >= sizeof(g_cap_overrides[0].name)) return false;
    for (u32 i = 0; i < g_cap_override_count; ++i)
        if (std::strcmp(g_cap_overrides[i].name, type_name) == 0) {
            g_cap_overrides[i].capacity = capacity;
            return true;
        }
    if (g_cap_override_count >= 64) return false;
    std::strcpy(g_cap_overrides[g_cap_override_count].name, type_name);
    g_cap_overrides[g_cap_override_count].capacity = capacity;
    ++g_cap_override_count;
    return true;
}
u32 ComponentSystem::capacity_override(const char* type_name) {
    if (!type_name) return 0;
    for (u32 i = 0; i < g_cap_override_count; ++i)
        if (std::strcmp(g_cap_overrides[i].name, type_name) == 0) return g_cap_overrides[i].capacity;
    return 0;
}

bool ComponentSystem::describe_serial(const char* type_name, const SerialDescription* d) {
    const int t = find_type(type_name);
    if (t < 0) return false;
    defs_[t].serial = d;
    return true;
}

// ---- serialization: packing, unpacking, the baseline hash (serialize.h) ----
// is `saved_name` one of the names in `was` ("old, older")?
static bool was_named(const char* was, const char* saved_name) {
    if (!was) return false;
    const usize n = std::strlen(saved_name);
    for (const char* p = was; *p;) {
        while (*p == ' ' || *p == ',') ++p;
        const char* q = p;
        while (*q && *q != ',' && *q != ' ') ++q;
        if (q > p && usize(q - p) == n && std::strncmp(p, saved_name, n) == 0) return true;
        p = q;
    }
    return false;
}
static bool name_matches(const SerialField& c, const char* saved_name) {
    return std::strcmp(c.name, saved_name) == 0 || was_named(c.was, saved_name);
}
void serial_pack(u8* out, const u8* state, const SerialDescription& desc, const SerialLinks& links) {
    u32 at = 0;
    for (u32 i = 0; i < desc.field_count; ++i) {
        const SerialField& f = desc.fields[i];
        if (!(f.flags & SER_KEEP)) continue;
        if (f.flags & SER_REF) {
            for (u32 k = 0; k < f.size / 4; ++k) {
                i32 e; std::memcpy(&e, state + f.offset + k * 4, 4);
                const u64 uid = (e >= 0 && links.uid_of) ? links.uid_of(e, links.ctx) : 0;
                std::memcpy(out + at + k * 8, &uid, 8);
            }
        } else if (f.flags & SER_STR) {
            for (u32 k = 0; k < f.size / 4; ++k) {
                i32 idx; std::memcpy(&idx, state + f.offset + k * 4, 4);
                const u32 li = links.str_out ? links.str_out(idx, links.ctx) : 0;
                std::memcpy(out + at + k * 4, &li, 4);
            }
        } else {
            std::memcpy(out + at, state + f.offset, f.size);
        }
        at += serial_packed_size(f);
    }
}
void serial_unpack(u8* dst, const SerialDescription& desc, const u8* rec, u32 rec_size,
                   const SavedField* saved, u32 nsaved, const SerialLinks& links) {
    for (u32 i = 0; i < desc.field_count; ++i) {
        const SerialField& c = desc.fields[i];
        if (!(c.flags & SER_KEEP)) continue;
        const u8 kind = c.flags & (SER_REF | SER_STR);
        for (u32 k = 0; k < nsaved; ++k) {
            const SavedField& s = saved[k];
            if (!name_matches(c, s.name)) continue;
            // a field whose KIND changed (a number that became an object id): the build's value stands
            if ((s.flags & (SER_REF | SER_STR)) != kind || s.at + s.size > rec_size) break;
            const u8* src = rec + s.at;
            if (kind == SER_REF) {
                const u32 n = (s.size / 8 < c.size / 4) ? s.size / 8 : c.size / 4;
                for (u32 j = 0; j < n; ++j) {
                    u64 uid; std::memcpy(&uid, src + j * 8, 8);
                    const i32 e = (uid && links.entity_of) ? links.entity_of(uid, links.ctx) : -1;
                    std::memcpy(dst + c.offset + j * 4, &e, 4);
                }
            } else if (kind == SER_STR) {
                const u32 n = (s.size < c.size ? s.size : c.size) / 4;
                for (u32 j = 0; j < n; ++j) {
                    u32 li; std::memcpy(&li, src + j * 4, 4);
                    const i32 idx = links.str_in ? links.str_in(li, links.ctx) : 0;
                    std::memcpy(dst + c.offset + j * 4, &idx, 4);
                }
            } else {
                std::memcpy(dst + c.offset, src, s.size < c.size ? s.size : c.size);   // an array that grew keeps the saved part
            }
            break;
        }
    }
}
u64 serial_hash(const u8* state, const SerialDescription& desc) {
    u64 h = 1469598103934665603ULL;
    for (u32 i = 0; i < desc.field_count; ++i) {
        const SerialField& f = desc.fields[i];
        if (!(f.flags & SER_KEEP)) continue;
        for (u32 k = 0; k < f.size; ++k) { h ^= state[f.offset + k]; h *= 1099511628211ULL; }
    }
    return h ? h : 1;                                       // 0 means "no baseline"
}
const u8* SavedState::field(const char* name, u32* size_out) const {
    for (u32 i = 0; i < field_count; ++i)
        if (std::strcmp(fields[i].name, name) == 0 && fields[i].at + fields[i].size <= size) {
            if (size_out) *size_out = fields[i].size;
            return bytes + fields[i].at;
        }
    return nullptr;
}
i32 SavedState::i32_or(const char* name, i32 fallback) const {
    for (u32 i = 0; i < field_count; ++i)
        if (std::strcmp(fields[i].name, name) == 0 && (fields[i].flags & (SER_REF | SER_STR))) return fallback;
    u32 n = 0;
    const u8* p = field(name, &n);
    if (!p || n < sizeof(i32)) return fallback;
    i32 v; std::memcpy(&v, p, sizeof(v));
    return v;
}

// ---- the entity -> instance map: dense (an array over every object) or sparse (a small table) ----
// Linear probing with backward-shift deletion (no tombstones); the table is never more than half full
// (count <= capacity, size >= 2 x capacity), so a probe ends at an empty slot quickly.
static inline u32 smap_home(u32 sshift, i32 e) { return (u32(e) * 2654435761u) >> sshift; }
inline i32 ComponentSystem::map_get(const TypePool& p, i32 e) {
    if (p.by_entity) return p.by_entity[e];
    if (!p.skeys) return -1;
    for (u32 h = smap_home(p.sshift, e);; h = (h + 1) & p.smask) {
        const i32 k = p.skeys[h];
        if (k == e) return p.svals[h];
        if (k < 0) return -1;
    }
}
inline void ComponentSystem::map_set(TypePool& p, i32 e, i32 i) {
    if (p.by_entity) { p.by_entity[e] = i; return; }
    if (!p.skeys) return;
    for (u32 h = smap_home(p.sshift, e);; h = (h + 1) & p.smask) {
        const i32 k = p.skeys[h];
        if (k == e || k < 0) { p.skeys[h] = e; p.svals[h] = i; return; }
    }
}
inline void ComponentSystem::map_del(TypePool& p, i32 e) {
    if (p.by_entity) { p.by_entity[e] = -1; return; }
    if (!p.skeys) return;
    u32 j = smap_home(p.sshift, e);
    for (;; j = (j + 1) & p.smask) { const i32 k = p.skeys[j]; if (k == e) break; if (k < 0) return; }
    p.skeys[j] = -1;
    for (u32 k = (j + 1) & p.smask; p.skeys[k] >= 0; k = (k + 1) & p.smask) {
        const u32 home = smap_home(p.sshift, p.skeys[k]);
        // the entry at k may move back to the hole at j when j lies between its home and k (cyclically)
        if (((k - home) & p.smask) >= ((k - j) & p.smask)) {
            p.skeys[j] = p.skeys[k]; p.svals[j] = p.svals[k]; p.skeys[k] = -1; j = k;
        }
    }
}

void ComponentSystem::capture_bases(const i32* objects, u32 n) {
    for (u32 t = 0; t < type_count_; ++t) {
        const SerialDescription* sd = defs_[t].serial;
        TypePool& p = pools_[t];
        for (u32 k = 0; k < n; ++k) {
            const i32 e = objects[k];
            if (e < 0 || u32(e) >= entity_cap_) continue;
            const i32 i = map_get(p, e);
            if (i < 0) continue;
            p.base[i] = sd ? serial_hash(p.states + usize(i) * defs_[t].state_size, *sd) : 1;
        }
    }
}

int ComponentSystem::register_type(const ComponentTypeDef& def) {
    if (type_count_ >= MAX_TYPES) {
        std::printf("[bliss] component type \"%s\" refused: %u types is the build's cap "
                    "(raise BLISS_MAX_COMPONENT_TYPES)\n", def.name ? def.name : "?", MAX_TYPES);
        return -1;
    }
    BLISS_ASSERT(def.state_size >= def.field_count * sizeof(i32) &&
                 "state must begin with the i32 field prefix");
    u32 t = type_count_++;
    defs_[t] = def;
    if (const u32 cap = capacity_override(def.name)) defs_[t].capacity = cap;   // the project's pool size
    // Registration is the only time this can change, so the display-rate pass
    // gets to skip itself — AND to skip its purity hash — in a build whose
    // components are all simulation. A scene with nothing to present pays
    // nothing for the hook existing.
    if (def.on_frame) has_frame_hooks_ = true;
    TypePool& p = pools_[t];
    p.states = static_cast<u8*>(heap_->alloc(usize(defs_[t].capacity) * def.state_size));
    p.entities = static_cast<i32*>(heap_->alloc(sizeof(i32) * defs_[t].capacity));
    p.started = static_cast<u8*>(heap_->alloc(defs_[t].capacity));
    p.was_active = static_cast<u8*>(heap_->alloc(defs_[t].capacity));
    p.base = static_cast<u64*>(heap_->alloc(sizeof(u64) * defs_[t].capacity));
    // a small pool takes a sparse map (2 x its capacity, a power of two) when that is at most a 16th of
    // the dense one; a big pool (meshes, items) keeps the dense array, the fastest lookup
    u32 sbits = 1;
    while ((1u << sbits) < 2 * defs_[t].capacity) ++sbits;
    const bool sparse = defs_[t].capacity > 0 && usize(2) * (usize(1) << sbits) * 16 <= usize(entity_cap_);
    if (sparse) {
        p.skeys = static_cast<i32*>(heap_->alloc(sizeof(i32) * (usize(1) << sbits)));
        p.svals = static_cast<i32*>(heap_->alloc(sizeof(i32) * (usize(1) << sbits)));
        p.smask = (1u << sbits) - 1; p.sshift = 32 - sbits;
        if (p.skeys) for (u32 i = 0; i <= p.smask; ++i) p.skeys[i] = -1;
    } else p.by_entity = static_cast<i32*>(heap_->alloc(sizeof(i32) * entity_cap_));
    const bool mapped = sparse ? (p.skeys && p.svals) : !!p.by_entity;
    p.count = 0;
    // A POOL THAT DID NOT FIT SAYS SO (2026-11-26). The sim heap's budget is an assert, which a
    // release build does not have: the allocations came back null, the type registered anyway,
    // and the first attach failed far away as "component cap?" (a 20,000-item level published
    // on the 32 MB dev heap). Now the type has no room at all, and the console names the heap.
    if (!p.states || !p.entities || !p.started || !p.was_active || !p.base || !mapped) {
        std::printf("[bliss] component type \"%s\": its pool of %u (%zu bytes each, and %u bytes of lookup) "
                    "does not fit the sim heap — raise project.json \"heaps\": {\"sim\": ...} or lower its cap; "
                    "it can hold nothing\n", def.name ? def.name : "?", defs_[t].capacity, usize(def.state_size),
                    unsigned(sizeof(i32) * entity_cap_));
        defs_[t].capacity = 0;                           // every attach refuses
        if (p.by_entity) for (u32 i = 0; i < entity_cap_; ++i) p.by_entity[i] = -1;
        if (!(p.skeys && p.svals)) { p.skeys = nullptr; p.svals = nullptr; }   // map_get: -1
        return int(t);
    }
    if (p.by_entity) for (u32 i = 0; i < entity_cap_; ++i) p.by_entity[i] = -1;
    return int(t);
}

const u32* ComponentSystem::live_instances(u32 t, int which, u32* n) const {
    *n = 0;
    if (t >= type_count_ || which < 0 || which > 1) return nullptr;
    bool (*test)(i32) = which == LIVE_TICK ? frozen_ : hash_skip_;
    if (!test || !frozen_gen_) return nullptr;
    const u64 gen = frozen_gen_();
    if (!gen) return nullptr;                            // nothing frozen: every instance passes
    TypePool& p = pools_[t];
    if (p.live_gen[which] != gen || p.live_layout[which] != layout_ver_) {
        if (!p.live[which]) {
            if (p.live_failed[which] || !defs_[t].capacity) return nullptr;
            p.live[which] = static_cast<u32*>(heap_->alloc(sizeof(u32) * defs_[t].capacity));
            if (!p.live[which]) { p.live_failed[which] = true; return nullptr; }   // the test per instance, as before
        }
        u32 k = 0;
        for (u32 i = 0; i < p.count; ++i) if (!test(p.entities[i])) p.live[which][k++] = i;
        p.live_n[which] = k;
        p.live_gen[which] = gen;
        p.live_layout[which] = layout_ver_;
    }
    *n = p.live_n[which];
    return p.live[which];
}

int ComponentSystem::find_type(const char* name) const {
    for (u32 t = 0; t < type_count_; ++t)
        if (std::strcmp(defs_[t].name, name) == 0) return int(t);
    for (u32 t = 0; t < type_count_; ++t)                  // (a name in use wins over an old one)
        if (was_named(defs_[t].was, name)) return int(t);
    return -1;
}

int ComponentSystem::attach(u32 t, i32 e) {
    if (t >= type_count_ || !entities_->is_object(e)) return -1;
    const ComponentTypeDef& d = defs_[t];
    TypePool& p = pools_[t];
    if (map_get(p, e) >= 0) return -1;                   // one per object
    if (p.count >= d.capacity) {
        // A FULL POOL SAYS SO (2026-11-28): an attach refused for room used to be silent. The slice's
        // ConvexHull pool (a project cap of 512) left 299 of 811 hull colliders without their hull, each
        // then read as its box: a grand stair's ramp became a 3 m block nobody could climb.
        static bool said[MAX_TYPES] = {};
        if (!said[t]) {
            said[t] = true;
            std::printf("[bliss] components: the %s pool is full (%u) — further attaches are refused; raise "
                        "project.json \"caps\": {\"components\": {\"%s\": ...}}\n", d.name ? d.name : "?", d.capacity,
                        d.name ? d.name : "?");
        }
        return -1;
    }
    if (d.unique_per_scene && p.count > 0) return -1;
    if (d.can_attach && !d.can_attach(e)) return -1;
    u32 i = p.count++;
    ++layout_ver_;
    ++p.layout;
    stamp(t, i);
    u8* st = p.states + usize(i) * d.state_size;
    std::memset(st, 0, d.state_size);
    i32* fields = reinterpret_cast<i32*>(st);
    for (u32 f = 0; f < d.field_count; ++f) fields[f] = d.fields[f].def;
    p.entities[i] = e;
    p.started[i] = 0;
    p.was_active[i] = 0;
    p.base[i] = 0;
    map_set(p, e, i32(i));
    if (d.on_attach) d.on_attach(e, st);
    return int(i);
}

int ComponentSystem::attach_restored(u32 t, i32 e, const void* state, u8 started, u8 was_active, u64 base) {
    if (t >= type_count_ || !entities_->is_object(e) || !state) return -1;
    const ComponentTypeDef& d = defs_[t];
    TypePool& p = pools_[t];
    if (map_get(p, e) >= 0 || p.count >= d.capacity) return -1;
    u32 i = p.count++;
    ++layout_ver_;
    ++p.layout;                         // (type_layout_version: physics sees a stored room's colliders come back)
    stamp(t, i);
    std::memcpy(p.states + usize(i) * d.state_size, state, d.state_size);
    p.entities[i] = e;
    p.started[i] = started;
    p.was_active[i] = was_active;
    p.base[i] = base;
    map_set(p, e, i32(i));
    return int(i);
}

bool ComponentSystem::build_state(u32 t, i32 e, void* out) const {
    if (t >= type_count_ || !out) return false;
    const ComponentTypeDef& d = defs_[t];
    std::memset(out, 0, d.state_size);
    i32* fields = static_cast<i32*>(out);
    for (u32 f = 0; f < d.field_count; ++f) fields[f] = d.fields[f].def;
    if (d.on_attach) d.on_attach(e, out);
    return true;
}

void ComponentSystem::set_field_in(u32 t, i32 e, void* st, u32 f, i32 v) const {
    if (t >= type_count_ || !st || f >= defs_[t].field_count) return;
    const FieldDef& fd = defs_[t].fields[f];
    if (fd.kind == FIELD_I32 && !(fd.min == 0 && fd.max == 0)) {
        if (v < fd.min) v = fd.min;
        if (v > fd.max) v = fd.max;
    }
    static_cast<i32*>(st)[f] = v;
    if (defs_[t].on_field_changed) defs_[t].on_field_changed(e, st, f);
}

u64 ComponentSystem::state_base(u32 t, const void* st) const {
    if (t >= type_count_ || !st) return 0;
    const SerialDescription* sd = defs_[t].serial;
    return sd ? serial_hash(static_cast<const u8*>(st), *sd) : 1;
}

bool ComponentSystem::sort_by_entity(u32 t) {
    if (t >= type_count_) return false;
    TypePool& p = pools_[t];
    const u32 n = p.count;
    bool sorted = true;
    for (u32 i = 1; i < n && sorted; ++i) sorted = p.entities[i - 1] < p.entities[i];
    if (sorted) return false;
    const usize ss = defs_[t].state_size;
    std::vector<u32> ord(n);
    for (u32 i = 0; i < n; ++i) ord[i] = i;
    std::sort(ord.begin(), ord.end(), [&p](u32 a, u32 b) { return p.entities[a] < p.entities[b]; });
    std::vector<u8> st(usize(n) * ss);
    std::vector<i32> en(n); std::vector<u8> sa(n), wa(n); std::vector<u64> ba(n);
    for (u32 k = 0; k < n; ++k) {
        const u32 i = ord[k];
        std::memcpy(st.data() + usize(k) * ss, p.states + usize(i) * ss, ss);
        en[k] = p.entities[i]; sa[k] = p.started[i]; wa[k] = p.was_active[i]; ba[k] = p.base[i];
    }
    std::memcpy(p.states, st.data(), st.size());
    for (u32 k = 0; k < n; ++k) {
        p.entities[k] = en[k]; p.started[k] = sa[k]; p.was_active[k] = wa[k]; p.base[k] = ba[k];
        map_set(p, en[k], i32(k));
    }
    ++layout_ver_;
    ++p.layout;
    stamp_all(t);                                        // tracked-write digests per instance: taken again
    return true;
}

void ComponentSystem::detach_stored(u32 t, i32 e) { detach_impl(t, e, false); }
void ComponentSystem::detach(u32 t, i32 e) { detach_impl(t, e, true); }

void ComponentSystem::detach_impl(u32 t, i32 e, bool lifecycle) {
    if (t >= type_count_ || e < 0 || u32(e) >= entity_cap_) return;
    TypePool& p = pools_[t];
    i32 i = map_get(p, e);
    if (i < 0) return;
    const ComponentTypeDef& d = defs_[t];
    u8* st = p.states + usize(i) * d.state_size;
    if (lifecycle && p.started[i] && p.was_active[i] && d.on_disable) d.on_disable(e, st);
    if (lifecycle && d.on_destroy) d.on_destroy(e, st);
    // swap-remove keeps the instance list dense; both the detach and the
    // resulting order are tick-deterministic, so peers stay identical
    u32 last = p.count - 1;
    ++layout_ver_;
    ++p.layout;
    if (u32(i) != last) {
        std::memcpy(st, p.states + usize(last) * d.state_size, d.state_size);
        p.entities[i] = p.entities[last];
        p.started[i] = p.started[last];
        p.was_active[i] = p.was_active[last];
        p.base[i] = p.base[last];
        map_set(p, p.entities[i], i);
        stamp(t, u32(i));
    }
    p.count = last;
    map_del(p, e);
}

void ComponentSystem::detach_all(i32 e) {
    for (u32 t = 0; t < type_count_; ++t) detach(t, e);
}

bool ComponentSystem::has(u32 t, i32 e) const {
    return t < type_count_ && e >= 0 && u32(e) < entity_cap_ &&
           map_get(pools_[t], e) >= 0;
}
i32 ComponentSystem::instance_index(u32 t, i32 e) const {
    return (t < type_count_ && e >= 0 && u32(e) < entity_cap_) ? map_get(pools_[t], e) : -1;
}
void* ComponentSystem::state(u32 t, i32 e) {
    if (t >= type_count_ || e < 0 || u32(e) >= entity_cap_) return nullptr;
    const i32 k = map_get(pools_[t], e);
    if (k < 0) return nullptr;
    const u32 i = u32(k);
    stamp(t, i);
    return pools_[t].states + usize(i) * defs_[t].state_size;
}
const void* ComponentSystem::state_c(u32 t, i32 e) const {
    if (t >= type_count_ || e < 0 || u32(e) >= entity_cap_) return nullptr;
    const i32 k = map_get(pools_[t], e);
    return k < 0 ? nullptr : pools_[t].states + usize(k) * defs_[t].state_size;
}

u32 ComponentSystem::instance_count(u32 t) const {
    return t < type_count_ ? pools_[t].count : 0;
}
i32 ComponentSystem::instance_entity(u32 t, u32 i) const {
    return (t < type_count_ && i < pools_[t].count) ? pools_[t].entities[i] : -1;
}
void* ComponentSystem::instance_state(u32 t, u32 i) {
    if (t >= type_count_ || i >= pools_[t].count) return nullptr;
    stamp(t, i);
    return pools_[t].states + usize(i) * defs_[t].state_size;
}
const void* ComponentSystem::instance_state_c(u32 t, u32 i) const {
    if (t >= type_count_ || i >= pools_[t].count) return nullptr;
    return pools_[t].states + usize(i) * defs_[t].state_size;
}

// TRACKED STATE (ComponentTypeDef::track_writes)
void ComponentSystem::set_track_writes(u32 t, bool on) {
    if (t >= type_count_) return;
    TypePool& p = pools_[t];
    if (on && !p.wser && defs_[t].capacity) {
        p.wser = static_cast<u32*>(heap_->alloc(sizeof(u32) * defs_[t].capacity));
        p.digest = static_cast<u64*>(heap_->alloc(sizeof(u64) * defs_[t].capacity));
        p.dser = static_cast<u32*>(heap_->alloc(sizeof(u32) * defs_[t].capacity));
        if (!p.wser || !p.digest || !p.dser) { p.wser = nullptr; p.digest = nullptr; p.dser = nullptr; on = false; }
    }
    defs_[t].track_writes = on;
    if (on) stamp_all(t);
}
void ComponentSystem::stamp_all(u32 t) {
    if (t >= type_count_ || !pools_[t].wser) return;
    TypePool& p = pools_[t];
    ++write_serial_;
    for (u32 i = 0; i < defs_[t].capacity; ++i) { p.wser[i] = write_serial_; p.dser[i] = 0; }
}
// one instance's digest: its state's hash, taken again only when it was written since (a pure
// function of its bytes, so a kept digest and a fresh one are the same number)
u64 ComponentSystem::instance_digest(u32 t, u32 i) const {
    TypePool& p = pools_[t];
    if (p.dser[i] != 0 && p.dser[i] >= p.wser[i]) return p.digest[i];
    const ComponentTypeDef& d = defs_[t];
    const u8* st = p.states + usize(i) * d.state_size;
    const u32 n = (d.hashed_bytes && d.hashed_bytes < d.state_size) ? d.hashed_bytes : d.state_size;
    u64 h = 1469598103934665603ULL;
    u32 b = 0;
    if (d.hash_words)
        for (; b + 8 <= n; b += 8) { u64 w; std::memcpy(&w, st + b, 8); h = (h ^ w) * 1099511628211ULL; }
    for (; b < n; ++b) h = (h ^ st[b]) * 1099511628211ULL;
    p.digest[i] = h;
    p.dser[i] = write_serial_ ? write_serial_ : 1;
    return h;
}

i32 ComponentSystem::first_entity_with(u32 t) const {
    return instance_entity(t, 0);
}

i32 ComponentSystem::get_field(u32 t, i32 e, u32 f) const {
    const void* st = state_c(t, e);
    if (!st || f >= defs_[t].field_count) return 0;
    return reinterpret_cast<const i32*>(st)[f];
}

void ComponentSystem::set_field(u32 t, i32 e, u32 f, i32 v) {
    void* st = state(t, e);
    if (!st || f >= defs_[t].field_count) return;
    const FieldDef& fd = defs_[t].fields[f];
    if (fd.kind == FIELD_I32 && !(fd.min == 0 && fd.max == 0)) {
        if (v < fd.min) v = fd.min;
        if (v > fd.max) v = fd.max;
    }
    reinterpret_cast<i32*>(st)[f] = v;
    if (defs_[t].on_field_changed) defs_[t].on_field_changed(e, st, f);
}

void ComponentSystem::clear() {
    for (u32 t = 0; t < type_count_; ++t) {
        TypePool& p = pools_[t];
        // no lifecycle calls on scene teardown — the world is going away
        if (p.by_entity) for (u32 i = 0; i < p.count; ++i) p.by_entity[p.entities[i]] = -1;
        else if (p.skeys) for (u32 i = 0; i <= p.smask; ++i) p.skeys[i] = -1;
        p.count = 0;
        ++layout_ver_;
        ++p.layout;
    }
}

void ComponentSystem::tick_all(u64 tick) {
    for (u32 t = 0; t < type_count_; ++t) {
        const ComponentTypeDef& d = defs_[t];
        TypePool& p = pools_[t];
        // NOTHING of a game component runs while an editor holds the scene —
        // not on_tick, and not the startup callbacks either. This is Unity's
        // rule for MonoBehaviours: no Awake, no OnEnable, no Update in the
        // editor, and no per-component opt-in to change that, because the
        // opt-in is where the confusion lives. An object therefore looks
        // exactly like its authored data until someone edits that data by
        // hand or through the op protocol.
        //
        // The instance is left UNSTARTED rather than marked started-and-
        // skipped, so pressing Play runs on_start for real, in order, once.
        if (!game_ticks_ && is_game_type(t)) continue;
        // one profiler zone per component type ("comp.<Name>"), registered on
        // first use, so the editor's profiler shows WHICH component a slow tick is
        static u32 zone_of[MAX_TYPES];
        static bool zones_init = false;
        if (!zones_init) { for (u32 k = 0; k < MAX_TYPES; ++k) zone_of[k] = ~0u; zones_init = true; }
        if (zone_of[t] == ~0u) {
            static char names[MAX_TYPES][40];
            std::snprintf(names[t], sizeof(names[t]), "comp.%s", d.name ? d.name : "?");
            zone_of[t] = Profiler::instance().register_zone(names[t]);
        }
        ProfScope type_scope(zone_of[t]);

        // The instances not frozen, in attach order (live_instances), or all of them asked one
        // by one — `p.count` re-read every step, since a callback may attach. A callback that
        // changes the pools' layout mid-pass (an attach, a detach) ends the list: the pass goes
        // on from the next index exactly as the per-instance loop would have, which up to there
        // visited the same instances in the same order.
        u32 nlive = 0, k = 0, last = 0;
        const u32* live = live_instances(t, LIVE_TICK, &nlive);
        const u32 layout = layout_ver_;
        for (;;) {
            u32 i;
            if (live) {
                if (layout_ver_ != layout) { live = nullptr; k = last + 1; continue; }
                if (k >= nlive) break;
                i = live[k++];
            } else {
                if (k >= p.count) break;
                i = k++;
                if (frozen_ && frozen_(p.entities[i])) continue;   // in a dormant region: exactly as it was
            }
            last = i;
            i32 e = p.entities[i];
            u8* st = p.states + usize(i) * d.state_size;
            bool act = entities_->active_world(e);
            // a callback is handed the state to write: tracked, it is written
            if (d.track_writes && (d.on_start || d.on_enable || d.on_disable || (act && d.on_tick))) stamp(t, i);
            // The instance is left UNSTARTED, not started-and-skipped — the
            // same rule as the whole-type skip above, and for the same reason:
            // pressing Play must run on_start for real, in order, once. Getting
            // this wrong is silent. An earlier attempt put the check inside
            // AudioSource's own on_start, which returns without playing but
            // AFTER this line had already marked the instance started, so
            // pressing Play never called it again and a scene's music was
            // silent forever rather than early.
            if (!p.started[i] && (game_ticks_ || !d.start_needs_game)) {
                p.started[i] = 1;
                if (d.on_start) d.on_start(e, st);
            }
            if (act && !p.was_active[i]) {
                p.was_active[i] = 1;
                if (d.on_enable) d.on_enable(e, st);
            } else if (!act && p.was_active[i]) {
                p.was_active[i] = 0;
                if (d.on_disable) d.on_disable(e, st);
            }
            if (act && d.on_tick) d.on_tick(e, st, tick);
        }
    }
}

// THE DISPLAY-RATE PASS. Everything a player can SEE that a script drives runs
// from here, once per rendered frame, after that frame's 0..n sim ticks.
//
// It shares exactly two gates with tick_all and no others:
//
//   * game components do not run while an EDITOR holds the scene. Presentation
//     is still game code — an animation advancing under a designer who is
//     dragging a node is the same violation of "an object looks exactly like
//     its authored data" that a background track starting unbidden was.
//   * effective-active only, hierarchically. A hidden screen presents nothing,
//     which is the whole point of hiding it.
//
// And it deliberately does NOT share the lifecycle. Nothing is started here and
// no enable/disable transition fires here: an instance the sim has not started
// yet has no state worth drawing, so it is skipped and tick_all remains the one
// place a component's life begins. Two callbacks racing to call on_start —
// one at 10 Hz and one at 60 — is a bug factory, and the ORDER between them
// would depend on the monitor.
//
// The purity check is the point of the whole arrangement, so it is spelled out:
// a display-rate callback that writes simulation state desyncs every peer whose
// frame rate differs, and it does it silently, weeks later, in a multiplayer
// session nobody can reproduce. Checked builds hash the sim either side of the
// pass and latch the answer, which turns that into a native test failure.
u32 ComponentSystem::frame_all(float dt_ms) {
    if (!frame_hooks_ || !has_frame_hooks_) return 0;
    u32 ran = 0;
#if BLISS_CHECK_FRAME_PURITY
    const u64 before = hash(HASH_SEED);
#endif
#if BLISS_CHECK_FRAME_PURITY
    // (after a violation: each type's hash either side of each on_frame pass, until the one that moves it is named. "Moved" is by the real
    //  hash's own rules -- hashed_bytes, tracked digests, skips: hash_type_part -- so a write to a presentation tail is never named. A
    //  violation not seen again in 600 passes is said so, and the diagnosis stops)
    const bool diagnose = frame_hash_diagnose_ && !frame_hash_culprit_[0];
    if (diagnose && ++frame_hash_diagnosed_ > 600) {
        std::snprintf(frame_hash_culprit_, sizeof(frame_hash_culprit_), "not seen again in 600 frames");
        frame_hash_diagnose_ = false;
    }
    std::vector<u64> per;
    const auto hash_each = [&](std::vector<u64>& out) { out.resize(type_count_); for (u32 q = 0; q < type_count_; ++q) out[q] = hash_type_part(q, HASH_SEED, nullptr, nullptr); };
    if (diagnose) hash_each(per);
#endif
    for (u32 t = 0; t < type_count_; ++t) {
        const ComponentTypeDef& d = defs_[t];
        if (!d.on_frame) continue;
        if (!game_ticks_ && is_game_type(t)) continue;
#if BLISS_CHECK_FRAME_PURITY
        struct After { std::vector<u64>& per; u32 t; ComponentSystem* cs; bool on; decltype(hash_each)& each;
            ~After() {
                if (!on || cs->frame_hash_culprit_[0]) return;
                std::vector<u64> now;
                each(now);
                std::string moved;
                for (u32 q = 0; q < now.size(); ++q) if (now[q] != per[q]) moved += std::string(moved.empty() ? "" : ", ") + cs->defs_[q].name;
                if (!moved.empty()) {
                    std::snprintf(cs->frame_hash_culprit_, sizeof(cs->frame_hash_culprit_), "%s's on_frame moved %s", cs->defs_[t].name, moved.c_str());
                    std::fprintf(stderr, "[bliss] the on_frame that moved the sim hash: %s\n", cs->frame_hash_culprit_);
                }
                per.swap(now);
            } } after_{ per, t, this, diagnose, hash_each };
#endif
        TypePool& p = pools_[t];
        // as tick_all: the live list, ended by a layout change mid-pass
        u32 nlive = 0, k = 0, last = 0;
        const u32* live = live_instances(t, LIVE_TICK, &nlive);
        const u32 layout = layout_ver_;
        for (;;) {
            u32 i;
            if (live) {
                if (layout_ver_ != layout) { live = nullptr; k = last + 1; continue; }
                if (k >= nlive) break;
                i = live[k++];
            } else {
                if (k >= p.count) break;
                i = k++;
                if (frozen_ && frozen_(p.entities[i])) continue;   // a dormant region is not drawn either
            }
            last = i;
            if (!p.started[i]) continue;            // the sim has not begun it
            i32 e = p.entities[i];
            if (!entities_->active_world(e)) continue;
            d.on_frame(e, p.states + usize(i) * d.state_size, dt_ms);
            ++ran;
        }
    }
#if BLISS_CHECK_FRAME_PURITY
    if (hash(HASH_SEED) != before && !frame_hash_violation_) {
        frame_hash_violation_ = true;
        frame_hash_diagnose_ = true;
        std::fprintf(stderr,
                     "[bliss] FATAL DESIGN ERROR: an on_frame callback moved "
                     "the sim hash. Presentation must not write sim_hashed "
                     "state — move that write to on_tick.\n");
    }
#endif
    return ran;
}

u64 ComponentSystem::hash(u64 h) const { return hash_types(h, type_count_); }
u64 ComponentSystem::hash_engine_only(u64 h) const { return hash_types(h, engine_types_ ? engine_types_ : type_count_); }
u64 ComponentSystem::hash_types(u64 h, u32 ntypes) const {
    auto mix = [&h](u64 v) { h = (h ^ v) * 1099511628211ULL; };
    const bool skipping = hash_prepare_ && hash_skip_ && hash_prepare_();
    for (u32 t = 0; t < ntypes; ++t) {
        if (!defs_[t].sim_hashed) continue;
        const TypePool& p = pools_[t];
        if (p.count == 0 && defs_[t].hash_only_if_present) continue;
        mix(p.count);
        u32 nlive = 0;
        const u32* live = skipping ? live_instances(t, LIVE_HASH, &nlive) : nullptr;
        const u32 nrun = live ? nlive : p.count;
        for (u32 k = 0; k < nrun; ++k) {
            const u32 i = live ? live[k] : k;
            if (!live && skipping && hash_skip_(p.entities[i])) continue;   // folded once, elsewhere
            mix(u64(u32(p.entities[i])));
            if (defs_[t].track_writes && p.wser) { mix(instance_digest(t, i)); continue; }   // TRACKED STATE
            const u8* st = p.states + usize(i) * defs_[t].state_size;
            const u32 n = (defs_[t].hashed_bytes && defs_[t].hashed_bytes < defs_[t].state_size)
                        ? defs_[t].hashed_bytes : defs_[t].state_size;
            u32 b = 0;
            if (defs_[t].hash_words)
                for (; b + 8 <= n; b += 8) { u64 w; std::memcpy(&w, st + b, 8); mix(w); }
            for (; b < n; ++b) mix(st[b]);
        }
    }
    return h;
}

u64 ComponentSystem::hash_type_part(u32 t, u64 h, void (*inst)(void*, i32, u64), void* ctx) const {
    if (t >= type_count_ || !defs_[t].sim_hashed) return 0;
    const TypePool& p = pools_[t];
    if (p.count == 0 && defs_[t].hash_only_if_present) return 0;
    auto mixi = [](u64& x, u64 v) { x = (x ^ v) * 1099511628211ULL; };
    const u64 seed = h;
    mixi(h, p.count);
    const bool skipping = hash_prepare_ && hash_skip_ && hash_prepare_();
    u32 nlive = 0;
    const u32* live = skipping ? live_instances(t, LIVE_HASH, &nlive) : nullptr;
    const u32 nrun = live ? nlive : p.count;
    for (u32 k = 0; k < nrun; ++k) {
        const u32 i = live ? live[k] : k;
        if (!live && skipping && hash_skip_(p.entities[i])) continue;
        u64 hi = seed;
        mixi(h, u64(u32(p.entities[i]))); mixi(hi, u64(u32(p.entities[i])));
        if (defs_[t].track_writes && p.wser) {                  // TRACKED STATE: its digest
            const u64 dg = instance_digest(t, i);
            mixi(h, dg); mixi(hi, dg);
            if (inst) inst(ctx, p.entities[i], hi);
            continue;
        }
        const u8* st = p.states + usize(i) * defs_[t].state_size;
        const u32 n = (defs_[t].hashed_bytes && defs_[t].hashed_bytes < defs_[t].state_size)
                    ? defs_[t].hashed_bytes : defs_[t].state_size;
        u32 b = 0;
        if (defs_[t].hash_words)
            for (; b + 8 <= n; b += 8) { u64 w; std::memcpy(&w, st + b, 8); mixi(h, w); mixi(hi, w); }
        for (; b < n; ++b) { mixi(h, st[b]); mixi(hi, st[b]); }
        if (inst) inst(ctx, p.entities[i], hi);
    }
    return h;
}

const char* ComponentSystem::schema_json() const {
    // 64 KB: 56 types with their fields ran past the old 16 KB, and snprintf
    // with a negative remaining size is undefined, so the writes below are
    // clamped as well. A truncated schema silently hides component types from
    // every tool that reads it — that is how it was found.
    // Sized by the build's type cap (about 1.5 KB a type with its fields).
    static char buf[1536 * MAX_TYPES];
    auto rem = [&](int used) { return used >= int(sizeof(buf)) ? size_t(0) : sizeof(buf) - size_t(used); };
    int n = std::snprintf(buf, sizeof(buf), "{\"components\":[");
    for (u32 t = 0; t < type_count_; ++t) {
        const ComponentTypeDef& d = defs_[t];
        n += std::snprintf(buf + n, rem(n),
            "%s{\"id\":%u,\"name\":\"%s\",\"unique\":%d,\"engine\":%d,"
            "\"fields\":[",
            t ? "," : "", t, d.name, d.unique_per_scene ? 1 : 0,
            is_game_type(t) ? 0 : 1);
        for (u32 f = 0; f < d.field_count; ++f) {
            const FieldDef& fd = d.fields[f];
            n += std::snprintf(buf + n, rem(n),
                "%s{\"name\":\"%s\",\"kind\":%d,\"def\":%d,"
                "\"min\":%d,\"max\":%d,\"step\":%d}",
                f ? "," : "", fd.name, fd.kind, fd.def, fd.min, fd.max, fd.step);
        }
        n += std::snprintf(buf + n, rem(n), "]");
        if (d.was) n += std::snprintf(buf + n, rem(n), ",\"was\":\"%s\"", d.was);   // its old names
        n += std::snprintf(buf + n, rem(n), "}");
        if (n > int(sizeof(buf)) - 512) break;
    }
    std::snprintf(buf + n, rem(n), "]}");
    return buf;
}

// MEMORY (2026-12-08, bliss_mem_report): one type's pool, as register_type and the lists made it
usize ComponentSystem::pool_bytes(u32 t) const {
    if (t >= type_count_) return 0;
    const TypePool& p = pools_[t];
    const usize c = defs_[t].capacity;
    usize b = c * defs_[t].state_size + c * (sizeof(i32) + 1 + 1 + sizeof(u64)) +
              (p.by_entity ? usize(entity_cap_) * sizeof(i32) : p.skeys ? usize(p.smask + 1) * 2 * sizeof(i32) : 0);
    for (int w = 0; w < 2; ++w) if (p.live[w]) b += c * sizeof(u32);
    if (p.wser) b += c * (sizeof(u32) + sizeof(u64) + sizeof(u32));
    return b;
}

} // namespace bliss
