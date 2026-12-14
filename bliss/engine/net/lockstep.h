// Bliss Engine — deterministic lockstep session (architecture doc §8).
//
// The sim never sees the network. It sees exactly what it saw in single
// player: per-tick command blobs, applied in player order at tick
// boundaries. This module owns the lockstep bookkeeping that makes that
// safe across peers:
//
//   * input delay D: commands captured during tick T execute at T+D, so
//     the packet has D ticks of wire-time to arrive before anyone stalls
//   * tick gating: tick T may run only when EVERY member's blob for T is
//     present. A member's first D ticks after it joined carry no commands
//     (the bootstrap that starts its pipeline — at session start that is
//     ticks 1..D for everyone, exactly as before membership existed)
//   * deterministic merge: blobs apply in player-index order, always
//   * hash exchange: every peer broadcasts its post-tick state hash; the
//     first mismatching tick is latched as the desync tripwire, and which
//     peers disagreed is kept as a mask (what a host resyncs)
//
// MEMBERSHIP (drop-in co-op, docs/networking.md ▸ Drop-in sessions). Slots
// 0..MAX_NET_PLAYERS-1; slot 0 is the HOST. A slot joins and leaves at a TICK,
// and that tick is decided in-band: the host queues a membership command into
// its own blob like any other command, so every peer — including one still
// replaying its way up to the present — applies it while executing the same
// tick. The sim calls apply_membership() when it meets one; the session never
// parses commands itself (they stay opaque bytes).
//
// LATE JOIN = a snapshot of the host's world at tick N + write_state(N): the
// roster and every blob the host holds for ticks after N. The joiner restores
// both, runs as a SPECTATOR (gated by everyone, gating nobody) through the
// relayed command stream, catches up, and is admitted. RESYNC is the same
// package handed to a member that disagreed, which keeps its own blobs.
//
// TRANSPORT-AGNOSTIC by design: packets go out through a drainable outbox
// and come in through on_packet(). The browser shell moves the bytes
// (shell/bliss_net.js: WebRTC DataChannels in a star around the host; a
// Photon adapter is just another mover). Commands are opaque byte blobs — the
// engine does not know or care what a "move order" is.
#pragma once

#include "../core/bliss.h"

namespace bliss {

struct LockstepConfig {
    u8 player_count = 1;    // slots 0..count-1 present from the origin tick (1 = solo / a host alone)
    u8 local_player = 0;
    u8 input_delay = 2;     // ticks (200 ms at 10 Hz — genre standard)
    // An OPEN session takes late joiners, so it broadcasts even while it is the
    // only member: a spectator catching up listens to everything the host says.
    // A closed one-player session (solo lockstep) has nobody to tell.
    bool open = false;
};

// Published on the SIM bus (deterministic: it is emitted while a tick executes,
// from a command every peer has) when a slot joins or leaves. Slot 0 is the
// host and is present for the whole session, so it never appears here.
struct NetPeerEvent {
    u8 slot;
    u8 joined;          // 1 joined, 0 left
    u8 reason;          // a leave's: 0 said goodbye, 1 connection lost (world_net_leave_reason)
    u8 pad_;
    u32 generation;     // how many times this slot has been joined, this one included
    u64 tick;
};
inline constexpr u16 CH_NET_PEER = 2;

class LockstepSession {
public:
    static constexpr u32 MAX_NET_PLAYERS = 4;
    static constexpr u32 WINDOW = 16;            // tick ring depth
    static constexpr u32 BLOB_CAP = 64 * KB;     // commands per player per tick
    static constexpr u32 OUTBOX_CAP = 256 * KB;  // pending outgoing packets
    static constexpr u32 OUT_MAX = 512;          // outgoing packet table (a catch-up runs many ticks a frame)
    static constexpr u32 HASH_RING = 64;         // hashes kept for comparison

    // packet type bytes (wire format, little-endian)
    static constexpr u8 PKT_CMD = 1;   // [1][player][tick u32][len u16][bytes]
    static constexpr u8 PKT_HASH = 2;  // [2][player][tick u32][hash u64]

    // membership ops (the sim decodes them from the host's blob and calls apply_membership)
    static constexpr u8 MEMBER_JOIN = 1;
    static constexpr u8 MEMBER_LEAVE = 2;

    // on_packet results
    static constexpr int PACKET_DROPPED = 0;
    static constexpr int PACKET_OK = 1;
    static constexpr int PACKET_DEFER = -1;   // too far ahead to hold yet: give it back later, in order

    static usize storage_bytes() {
        return usize(WINDOW) * MAX_NET_PLAYERS * BLOB_CAP + OUTBOX_CAP;
    }
    void init(u8* region);

    // Session begins after `origin_tick` (0 for a session that starts with its
    // world; the current tick for a host opening a game already running).
    void start(const LockstepConfig& c, u64 origin_tick = 0);
    void stop();
    // Leaving a session: this peer's own commands not yet executed — its blobs
    // for ticks after the last one begun, then its staging — concatenated into
    // `out` (as many as fit) and forgotten, so a caller ending the session can
    // run them locally instead of dropping up to `delay` ticks of input.
    u32 take_local(u8* out, u32 cap);
    bool active() const { return active_; }
    const LockstepConfig& config() const { return cfg_; }
    bool is_host() const { return active_ && cfg_.local_player == 0; }

    // Capture a local command between ticks (stamped for exec_tick+delay at
    // the next begin_tick). Returns false if the staging blob is full.
    bool queue_local(const u8* data, u32 len);

    // Gate for the engine's fixed-tick loop.
    bool ready(u64 tick) const;
    // How many ticks after `cur` could run right now, back to back (≤ WINDOW).
    // A live member never has more than input_delay; more means it is behind.
    u32 ready_ahead(u64 cur) const;
    bool behind(u64 cur) const { return active_ && ready_ahead(cur) > u32(cfg_.input_delay) + 1; }

    // Call at the START of executing tick T (before applying commands):
    // stamps staged local commands for T+delay, stores them in our own ring
    // slot, and emits the CMD packet for peers. A spectator says nothing, and
    // a member replaying ticks it already spoke for (a resync) keeps its
    // staging for the next tick it has not.
    void begin_tick(u64 tick);
    u64 last_tick() const { return last_tick_; }   // the last tick begun

    // Player command blob for tick T (apply players in order 0..MAX-1; null
    // for a slot that owes nothing that tick).
    const u8* commands(u64 tick, u32 player, u32* len) const;

    // Call AFTER the sim computed tick T's state hash.
    void note_hash(u64 tick, u64 hash);

    // Feed one wire packet: PACKET_OK, PACKET_DROPPED (counted in drops), or
    // PACKET_DEFER — a command for a tick past the ring, which the transport
    // must hand back later, in order (shell/bliss_net.js keeps a queue).
    int on_packet(const u8* data, u32 len);

    // Outbox: the transport drains these each frame, in order, then clears.
    u32 out_count() const { return out_count_; }
    const u8* out_data(u32 i, u32* len) const;
    void out_clear() { out_count_ = 0; out_used_ = 0; }

    // ---- membership ---------------------------------------------------------
    // Present as of the last tick executed (deterministic: every peer agrees at
    // the same tick). Slot 0 — the host — is present for the whole session.
    bool in_roster(u32 p) const { return p < MAX_NET_PLAYERS && in_[p]; }
    bool local_member() const { return active_ && in_roster(cfg_.local_player); }
    u32  member_count() const;
    u64  join_tick(u32 p) const { return p < MAX_NET_PLAYERS ? join_[p] : 0; }
    u32  generation(u32 p) const { return p < MAX_NET_PLAYERS ? joins_[p] : 0; }
    // Does `p` owe a command blob for tick `t`? (In the roster, and past its bootstrap.)
    bool required(u32 p, u64 t) const {
        return p < MAX_NET_PLAYERS && in_[p] && t > join_[p] + cfg_.input_delay;
    }
    // THE SIM calls this while executing tick `tick`, after that tick's
    // commands, for each membership command in the HOST's blob. True if the
    // roster changed (the sim then publishes NetPeerEvent).
    bool apply_membership(u8 op, u32 slot, u64 tick);
    // The host counts membership commands it queued and has not seen execute.
    void note_membership_queued() { ++pending_membership_; }
    u32  pending_membership() const { return pending_membership_; }
    // A host whose peer vanished speaks for it: an empty blob for every tick
    // in [from, to] the peer has not sent (stored and broadcast as that
    // slot's), so nobody waits on a peer that is never coming back. Because
    // every packet passes through the host, every peer ends up with the same
    // blobs: real ones up to where the peer stopped, empty ones after.
    void host_cover(u32 slot, u64 from, u64 to);

    // ---- state transfer (late join, resync) --------------------------------
    // The session's half of a join package: delay, roster, and every blob held
    // for ticks after `base` (= the tick the world snapshot was taken at).
    u32 write_state(u8* out, u32 cap, u64 base) const;
    // Become the peer in slot `local_slot` of the session `in` describes,
    // positioned after `base`. keep_own (a resync): this peer's own blobs for
    // ticks after base are kept rather than replaced — some may still be in
    // flight to the host — and its staging and outbox survive.
    bool read_state(const u8* in, u32 len, u8 local_slot, bool keep_own, u64* base_out);

    // ---- diagnostics / desync ------------------------------------------------
    i64 desync_tick() const { return desync_tick_; }   // -1 = in sync
    u32 desync_mask() const { return desync_mask_; }   // slots whose hash disagreed with ours
    // Forget slot's disagreement: it has been resynced, and every hash it told
    // us before that belongs to the timeline it was taken off. Call it when the
    // peer ACKNOWLEDGES the resync, not when the package is sent — hashes it
    // sent from the bad timeline are still in flight until then, and the ack
    // arrives behind them on the same ordered channel.
    void clear_desync(u32 slot);
    u64 waiting_tick() const { return waiting_tick_; } // 0 = not stalled
    u64 local_hash(u64 tick) const;                    // 0 if evicted
    u32 packets_in() const { return packets_in_; }
    u32 packets_out() const { return packets_out_; }
    u32 drops() const { return drops_; }               // stale/malformed/overflow

private:
    struct Slot { u64 tick = 0; u32 len = 0; bool present = false; };

    u8* blob_at(u32 ring, u32 player) {
        return blobs_ + (usize(ring) * MAX_NET_PLAYERS + player) * BLOB_CAP;
    }
    const u8* blob_at(u32 ring, u32 player) const {
        return blobs_ + (usize(ring) * MAX_NET_PLAYERS + player) * BLOB_CAP;
    }
    bool have(u64 tick, u32 player) const {
        const Slot& s = slots_[tick % WINDOW][player];
        return s.present && s.tick == tick;
    }
    bool ready_at(u64 tick) const;
    void store_blob(u64 tick, u32 player, const u8* data, u32 len);
    void emit_cmd(u64 tick, u32 player, const u8* data, u32 len);
    void emit(const u8* data, u32 len);
    void check_desync(u64 tick);
    void reset_counters();

    u8* blobs_ = nullptr;      // WINDOW × MAX_NET_PLAYERS × BLOB_CAP
    u8* outbox_ = nullptr;     // OUTBOX_CAP
    Slot slots_[WINDOW][MAX_NET_PLAYERS];

    u8 staging_[BLOB_CAP];     // local commands awaiting the next tick
    u32 staging_len_ = 0;

    u32 out_off_[OUT_MAX], out_len_[OUT_MAX];
    u32 out_count_ = 0, out_used_ = 0;

    // hash rings: local, and one per remote slot (tick-tagged)
    u64 lh_tick_[HASH_RING] = {}, lh_val_[HASH_RING] = {};
    u64 rh_tick_[MAX_NET_PLAYERS][HASH_RING] = {};
    u64 rh_val_[MAX_NET_PLAYERS][HASH_RING] = {};

    // the roster
    bool in_[MAX_NET_PLAYERS] = {};
    u64 join_[MAX_NET_PLAYERS] = {};
    u32 joins_[MAX_NET_PLAYERS] = {};
    u32 pending_membership_ = 0;

    LockstepConfig cfg_;
    bool active_ = false;
    u64 last_tick_ = 0;
    mutable u64 waiting_tick_ = 0;
    i64 desync_tick_ = -1;
    u32 desync_mask_ = 0;
    u32 packets_in_ = 0, packets_out_ = 0, drops_ = 0;
};

} // namespace bliss
