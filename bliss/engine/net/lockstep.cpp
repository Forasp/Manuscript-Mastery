#include "lockstep.h"

#include <cstring>

namespace bliss {

// little-endian helpers (wire format must not depend on host layout)
static inline void w32(u8* p, u32 v) {
    p[0] = u8(v); p[1] = u8(v >> 8); p[2] = u8(v >> 16); p[3] = u8(v >> 24);
}
static inline void w16(u8* p, u16 v) { p[0] = u8(v); p[1] = u8(v >> 8); }
static inline void w64(u8* p, u64 v) { w32(p, u32(v)); w32(p + 4, u32(v >> 32)); }
static inline u32 r32(const u8* p) {
    return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24);
}
static inline u16 r16(const u8* p) { return u16(p[0] | (p[1] << 8)); }
static inline u64 r64(const u8* p) { return u64(r32(p)) | (u64(r32(p + 4)) << 32); }

void LockstepSession::init(u8* region) {
    blobs_ = region;
    outbox_ = region + usize(WINDOW) * MAX_NET_PLAYERS * BLOB_CAP;
}

void LockstepSession::reset_counters() {
    desync_tick_ = -1;
    desync_mask_ = 0;
    waiting_tick_ = 0;
    packets_in_ = packets_out_ = drops_ = 0;
    std::memset(lh_tick_, 0, sizeof(lh_tick_));
    std::memset(rh_tick_, 0, sizeof(rh_tick_));
}

void LockstepSession::start(const LockstepConfig& c, u64 origin_tick) {
    BLISS_ASSERT(blobs_ && "init() before start()");
    BLISS_ASSERT(c.player_count >= 1 && c.player_count <= MAX_NET_PLAYERS);
    BLISS_ASSERT(c.local_player < c.player_count);
    BLISS_ASSERT(c.input_delay >= 1 && c.input_delay < WINDOW / 2);
    cfg_ = c;
    active_ = true;
    staging_len_ = 0;
    out_clear();
    reset_counters();
    std::memset(slots_, 0, sizeof(slots_));
    last_tick_ = origin_tick;
    pending_membership_ = 0;
    // The bootstrap everyone agrees on: a member owes nothing for the first
    // `delay` ticks after it joined (required() below). At a session start that
    // is ticks origin+1..origin+delay for every starting slot; exec of T then
    // sends inputs for T+delay, so inputs for every tick are in flight before
    // anyone needs them — no deadlock. A late joiner gets the same window.
    for (u32 p = 0; p < MAX_NET_PLAYERS; ++p) {
        in_[p] = p < c.player_count;
        join_[p] = origin_tick;
        joins_[p] = in_[p] ? 1 : 0;
    }
}

void LockstepSession::stop() { active_ = false; }

u32 LockstepSession::take_local(u8* out, u32 cap) {
    u32 n = 0;
    const u32 me = cfg_.local_player;
    for (u64 t = last_tick_ + 1; t <= last_tick_ + WINDOW; ++t) {
        if (!have(t, me)) continue;
        Slot& s = slots_[t % WINDOW][me];
        if (n + s.len <= cap) { std::memcpy(out + n, blob_at(t % WINDOW, me), s.len); n += s.len; }
        s = Slot{};
    }
    if (n + staging_len_ <= cap) { std::memcpy(out + n, staging_, staging_len_); n += staging_len_; }
    staging_len_ = 0;
    return n;
}

bool LockstepSession::queue_local(const u8* data, u32 len) {
    if (!active_ || len == 0) return false;
    if (staging_len_ + len > BLOB_CAP) { ++drops_; return false; }
    std::memcpy(staging_ + staging_len_, data, len);
    staging_len_ += len;
    return true;
}

bool LockstepSession::ready_at(u64 tick) const {
    for (u32 p = 0; p < MAX_NET_PLAYERS; ++p)
        if (required(p, tick) && !have(tick, p)) return false;
    return true;
}

bool LockstepSession::ready(u64 tick) const {
    if (!active_) return true;
    if (!ready_at(tick)) { waiting_tick_ = tick; return false; }
    waiting_tick_ = 0;
    return true;
}

u32 LockstepSession::ready_ahead(u64 cur) const {
    if (!active_) return 0;
    u32 n = 0;
    while (n < WINDOW && ready_at(cur + n + 1)) ++n;
    return n;
}

u32 LockstepSession::member_count() const {
    u32 n = 0;
    for (u32 p = 0; p < MAX_NET_PLAYERS; ++p) n += in_[p] ? 1 : 0;
    return n;
}

void LockstepSession::store_blob(u64 tick, u32 player, const u8* data, u32 len) {
    Slot& s = slots_[tick % WINDOW][player];
    s.tick = tick; s.len = len; s.present = true;
    if (len) std::memcpy(blob_at(tick % WINDOW, player), data, len);
}

void LockstepSession::emit_cmd(u64 tick, u32 player, const u8* data, u32 len) {
    if (!(cfg_.player_count > 1 || cfg_.open)) return;   // closed solo session: nobody to tell
    if (out_used_ + 8 + len > OUTBOX_CAP || out_count_ >= OUT_MAX) { ++drops_; return; }
    u8* dst = outbox_ + out_used_;
    dst[0] = PKT_CMD; dst[1] = u8(player);
    w32(dst + 2, u32(tick)); w16(dst + 6, u16(len));
    if (len) std::memcpy(dst + 8, data, len);
    out_off_[out_count_] = out_used_;
    out_len_[out_count_] = 8 + len;
    out_used_ += 8 + len;
    ++out_count_; ++packets_out_;
}

void LockstepSession::begin_tick(u64 tick) {
    if (!active_) return;
    last_tick_ = tick;
    const u64 target = tick + cfg_.input_delay;
    const u32 me = cfg_.local_player;
    // Nothing owed for that tick: a spectator, a bootstrap tick, or a slot that
    // has left. What was staged has nowhere to go and is dropped — a spectator
    // cannot command (its world is the host's, replayed).
    if (!required(me, target)) { staging_len_ = 0; return; }
    // Already spoken for — a resynced peer replaying ticks it had sent blobs
    // for before. Those blobs are what every other peer ran; they are kept, and
    // anything staged since waits for the first tick that is still open.
    if (have(target, me)) return;
    // our own slot fills directly (no self-routing through the wire)
    store_blob(target, me, staging_, staging_len_);
    emit_cmd(target, me, staging_, staging_len_);
    staging_len_ = 0;
}

const u8* LockstepSession::commands(u64 tick, u32 player, u32* len) const {
    *len = 0;
    if (!active_ || !required(player, tick) || !have(tick, player)) return nullptr;
    *len = slots_[tick % WINDOW][player].len;
    return blob_at(tick % WINDOW, player);
}

void LockstepSession::note_hash(u64 tick, u64 hash) {
    if (!active_) return;
    lh_tick_[tick % HASH_RING] = tick;
    lh_val_[tick % HASH_RING] = hash;
    if (cfg_.player_count > 1 || cfg_.open) {
        u8 pkt[14];
        pkt[0] = PKT_HASH; pkt[1] = cfg_.local_player;
        w32(pkt + 2, u32(tick)); w64(pkt + 6, hash);
        emit(pkt, sizeof(pkt));
    }
    check_desync(tick);
}

void LockstepSession::emit(const u8* data, u32 len) {
    if (out_used_ + len > OUTBOX_CAP || out_count_ >= OUT_MAX) { ++drops_; return; }
    std::memcpy(outbox_ + out_used_, data, len);
    out_off_[out_count_] = out_used_;
    out_len_[out_count_] = len;
    out_used_ += len;
    ++out_count_; ++packets_out_;
}

const u8* LockstepSession::out_data(u32 i, u32* len) const {
    if (i >= out_count_) { *len = 0; return nullptr; }
    *len = out_len_[i];
    return outbox_ + out_off_[i];
}

void LockstepSession::check_desync(u64 tick) {
    if (lh_tick_[tick % HASH_RING] != tick) return;   // we have not run it (or it is evicted)
    const u64 lh = lh_val_[tick % HASH_RING];
    // Every slot that told us a hash for this tick, member or spectator: a
    // joiner replaying its way up is checked tick for tick against the peers
    // who ran those ticks live, which is the proof a late join is exact.
    for (u32 p = 0; p < MAX_NET_PLAYERS; ++p) {
        if (p == cfg_.local_player) continue;
        if (rh_tick_[p][tick % HASH_RING] != tick) continue;   // not arrived yet
        if (rh_val_[p][tick % HASH_RING] != lh) {
            desync_mask_ |= 1u << p;
            if (desync_tick_ < 0) desync_tick_ = i64(tick);
        }
    }
}

void LockstepSession::clear_desync(u32 slot) {
    if (slot >= MAX_NET_PLAYERS) return;
    desync_mask_ &= ~(1u << slot);
    for (u32 i = 0; i < HASH_RING; ++i) rh_tick_[slot][i] = 0;
    if (!desync_mask_) desync_tick_ = -1;
}

int LockstepSession::on_packet(const u8* data, u32 len) {
    if (!active_ || len < 2) return PACKET_DROPPED;
    u8 type = data[0], player = data[1];
    if (player >= MAX_NET_PLAYERS || player == cfg_.local_player) { ++packets_in_; ++drops_; return PACKET_DROPPED; }
    if (type == PKT_CMD) {
        if (len < 8) { ++packets_in_; ++drops_; return PACKET_DROPPED; }
        u64 tick = r32(data + 2);
        u16 blen = r16(data + 6);
        if (8u + blen != len || blen > BLOB_CAP) { ++packets_in_; ++drops_; return PACKET_DROPPED; }
        // A tick already executed needs nothing more: this is a copy of a blob
        // we ran with (a relay overlapping a join package). Not an error.
        if (tick <= last_tick_) { ++packets_in_; return PACKET_DROPPED; }
        // Past the ring: the slot would alias a tick not yet run. A live peer
        // never gets here (gating keeps everyone within 2·delay); a spectator
        // replaying from a snapshot does constantly, and waits for it.
        if (tick > last_tick_ + WINDOW) return PACKET_DEFER;
        ++packets_in_;
        store_blob(tick, player, data + 8, blen);
        return PACKET_OK;
    }
    ++packets_in_;
    if (type == PKT_HASH) {
        if (len != 14) { ++drops_; return PACKET_DROPPED; }
        u64 tick = r32(data + 2);
        u64 h = r64(data + 6);
        rh_tick_[player][tick % HASH_RING] = tick;
        rh_val_[player][tick % HASH_RING] = h;
        check_desync(tick);
        return PACKET_OK;
    }
    ++drops_;
    return PACKET_DROPPED;
}

u64 LockstepSession::local_hash(u64 tick) const {
    return lh_tick_[tick % HASH_RING] == tick ? lh_val_[tick % HASH_RING] : 0;
}

// ---- membership ----------------------------------------------------------------
bool LockstepSession::apply_membership(u8 op, u32 slot, u64 tick) {
    if (!active_) return false;
    if (cfg_.local_player == 0 && pending_membership_) --pending_membership_;
    if (slot == 0 || slot >= MAX_NET_PLAYERS) return false;   // the host is not a joiner
    if (op == MEMBER_JOIN) {
        if (in_[slot]) return false;
        in_[slot] = true;
        join_[slot] = tick;        // owes nothing for tick+1..tick+delay: its bootstrap
        ++joins_[slot];
        return true;
    }
    if (op == MEMBER_LEAVE) {
        if (!in_[slot]) return false;
        in_[slot] = false;         // owes nothing after this tick
        return true;
    }
    return false;
}

void LockstepSession::host_cover(u32 slot, u64 from, u64 to) {
    if (!active_ || slot == 0 || slot >= MAX_NET_PLAYERS) return;
    if (from <= last_tick_) from = last_tick_ + 1;
    if (to > last_tick_ + WINDOW) to = last_tick_ + WINDOW;
    for (u64 t = from; t <= to; ++t) {
        if (have(t, slot)) continue;   // it did speak for this one, and everyone heard it
        store_blob(t, slot, nullptr, 0);
        emit_cmd(t, slot, nullptr, 0);
    }
}

// ---- state transfer -------------------------------------------------------------
static constexpr u32 NET_STATE_MAGIC = 0x534E4C42u;   // 'BLNS'
static constexpr u16 NET_STATE_VERSION = 1;

u32 LockstepSession::write_state(u8* out, u32 cap, u64 base) const {
    // header: magic, version, delay, flags(open), base tick, roster
    u32 n = 0;
    auto room = [&](u32 k) { return n + k <= cap; };
    if (!room(4 + 2 + 1 + 1 + 8 + MAX_NET_PLAYERS * (1 + 8 + 4) + 4)) return 0;
    w32(out + n, NET_STATE_MAGIC); n += 4;
    w16(out + n, NET_STATE_VERSION); n += 2;
    out[n++] = cfg_.input_delay;
    out[n++] = cfg_.open ? 1 : 0;
    w64(out + n, base); n += 8;
    for (u32 p = 0; p < MAX_NET_PLAYERS; ++p) {
        out[n++] = in_[p] ? 1 : 0;
        w64(out + n, join_[p]); n += 8;
        w32(out + n, joins_[p]); n += 4;
    }
    const u32 count_at = n; n += 4;
    u32 count = 0;
    for (u32 i = 0; i < WINDOW; ++i)
        for (u32 p = 0; p < MAX_NET_PLAYERS; ++p) {
            const Slot& s = slots_[i][p];
            if (!s.present || s.tick <= base) continue;
            if (!room(1 + 8 + 4 + s.len)) return 0;
            out[n++] = u8(p);
            w64(out + n, s.tick); n += 8;
            w32(out + n, s.len); n += 4;
            if (s.len) std::memcpy(out + n, blob_at(i, p), s.len);
            n += s.len;
            ++count;
        }
    w32(out + count_at, count);
    return n;
}

bool LockstepSession::read_state(const u8* in, u32 len, u8 local_slot, bool keep_own, u64* base_out) {
    BLISS_ASSERT(blobs_ && "init() before read_state()");
    const u32 head = 4 + 2 + 1 + 1 + 8 + MAX_NET_PLAYERS * (1 + 8 + 4) + 4;
    if (len < head || r32(in) != NET_STATE_MAGIC || r16(in + 4) != NET_STATE_VERSION) return false;
    if (local_slot >= MAX_NET_PLAYERS) return false;
    u32 n = 6;
    const u8 delay = in[n++];
    const bool open = in[n++] != 0;
    const u64 base = r64(in + n); n += 8;
    if (delay < 1 || delay >= WINDOW / 2) return false;
    bool roster[MAX_NET_PLAYERS]; u64 join[MAX_NET_PLAYERS]; u32 joins[MAX_NET_PLAYERS];
    for (u32 p = 0; p < MAX_NET_PLAYERS; ++p) {
        roster[p] = in[n++] != 0;
        join[p] = r64(in + n); n += 8;
        joins[p] = r32(in + n); n += 4;
    }
    const u32 count = r32(in + n); n += 4;
    // validate the blob list before touching anything
    {
        u32 m = n;
        for (u32 k = 0; k < count; ++k) {
            if (m + 13 > len) return false;
            const u32 p = in[m];
            const u64 t = r64(in + m + 1);
            const u32 bl = r32(in + m + 9);
            if (p >= MAX_NET_PLAYERS || bl > BLOB_CAP || t <= base || t > base + WINDOW || m + 13 + bl > len) return false;
            m += 13 + bl;
        }
    }
    // the ring: everything goes, except — on a resync — our own blobs after base
    // (not gated on active_: restoring the world stops the session first)
    const bool resync = keep_own && cfg_.local_player == local_slot;
    for (u32 i = 0; i < WINDOW; ++i)
        for (u32 p = 0; p < MAX_NET_PLAYERS; ++p) {
            Slot& s = slots_[i][p];
            const bool keep = resync && p == local_slot && s.present && s.tick > base && s.tick <= base + WINDOW;
            if (!keep) s = Slot{};
        }
    for (u32 k = 0; k < count; ++k) {
        const u32 p = in[n];
        const u64 t = r64(in + n + 1);
        const u32 bl = r32(in + n + 9);
        n += 13;
        if (!(resync && p == local_slot && have(t, p))) store_blob(t, p, in + n, bl);
        n += bl;
    }
    cfg_.player_count = 1;          // membership is the roster from here on
    cfg_.local_player = local_slot;
    cfg_.input_delay = delay;
    cfg_.open = true;               // a session somebody joined is open by definition
    (void)open;
    for (u32 p = 0; p < MAX_NET_PLAYERS; ++p) { in_[p] = roster[p]; join_[p] = join[p]; joins_[p] = joins[p]; }
    if (!resync) { staging_len_ = 0; out_clear(); }
    reset_counters();
    pending_membership_ = 0;
    last_tick_ = base;
    active_ = true;
    if (base_out) *base_out = base;
    return true;
}

} // namespace bliss
