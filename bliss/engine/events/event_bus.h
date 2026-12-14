// Bliss Engine — event bus (subscriber/listener, deferred dispatch).
//
// Decoupling layer, never a hot-path data channel. Publishers append POD
// event structs to per-channel queues; subscribers drain at defined points.
// NO synchronous dispatch — deferred delivery keeps sim ordering
// deterministic and kills callback-reentrancy bugs.
//
// Two instances exist (engine.h): the SIM bus (deterministic — events are game
// state, drained once per sim tick; delivery order is part of the lockstep
// contract) and the APP bus (UI / audio / editor — drained once per frame,
// allowed to be sloppy). Same implementation.
//
// Storage: each bus owns two bump buffers carved from the persistent heap and
// swaps them at drain time. Payloads published since the last drain live in
// the pending buffer; during drain they become the delivering buffer, which
// stays intact until the *next* drain. This makes payload lifetime synced to
// the bus's own drain cadence — a 10 Hz sim bus is safe under a 60 fps frame
// heap (which is why the frame heap is NOT used here).
//
// Determinism rules baked in:
//   * events are delivered in publish order (FIFO per channel),
//   * subscribers fire in registration order (registration happens at boot,
//     which is itself deterministic),
//   * channels are drained in channel-ID order,
//   * events published during a drain (from callbacks) are delivered on the
//     next drain — never recursively, regardless of channel.
#pragma once

#include "../core/bliss.h"
#include "../core/heap.h"

namespace bliss {

using ChannelId = u16;
using EventCallback = void (*)(void* context, const void* event_data);

class EventBus {
public:
    static constexpr u32 MAX_CHANNELS = 128;
    static constexpr u32 MAX_SUBSCRIBERS_PER_CHANNEL = 16;

    // Subscriber tables and both event-storage buffers come from `persistent`.
    // `buffer_size` bounds the bytes of events queued between two drains.
    void init(const char* name, BumpAllocator& persistent, usize buffer_size);

    // Register a channel with a fixed payload type. Call at boot only.
    template <typename T>
    void register_channel(ChannelId id) { register_channel_raw(id, sizeof(T)); }
    void register_channel_raw(ChannelId id, usize payload_size);

    // Subscribe at boot (or editor load). Order of calls = delivery order.
    void subscribe(ChannelId id, EventCallback cb, void* context);

    // Publish: copies the payload into the pending buffer.
    template <typename T>
    void publish(ChannelId id, const T& event) { publish_raw(id, &event, sizeof(T)); }
    void publish_raw(ChannelId id, const void* data, usize size);

    // Deliver everything published since the last drain, in channel-ID order
    // then FIFO. Sim bus: once per sim tick. App bus: once per frame.
    void drain();

    u32 pending_count() const { return pending_total_; }
    u64 published_total() const { return published_total_; }

private:
    struct Subscriber { EventCallback cb; void* context; };
    struct QueuedEvent { void* data; QueuedEvent* next; };
    struct Channel {
        usize payload_size = 0;
        bool registered = false;
        u16 subscriber_count = 0;
        Subscriber subs[MAX_SUBSCRIBERS_PER_CHANNEL];
        QueuedEvent* head = nullptr;     // FIFO
        QueuedEvent* tail = nullptr;
    };

    const char* name_ = "?";
    Channel* channels_ = nullptr;        // [MAX_CHANNELS], persistent heap
    BumpAllocator storage_[2];           // pending / delivering, swapped at drain
    u32 pending_buffer_ = 0;
    u32 pending_total_ = 0;
    u64 published_total_ = 0;
    bool draining_ = false;
};

} // namespace bliss
