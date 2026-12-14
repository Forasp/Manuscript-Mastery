#include "event_bus.h"

namespace bliss {

void EventBus::init(const char* name, BumpAllocator& persistent, usize buffer_size) {
    name_ = name;
    channels_ = static_cast<Channel*>(
        persistent.alloc(sizeof(Channel) * MAX_CHANNELS, alignof(Channel)));
    for (u32 i = 0; i < MAX_CHANNELS; ++i) channels_[i] = Channel{};
    storage_[0].init(name, static_cast<u8*>(persistent.alloc(buffer_size)), buffer_size);
    storage_[1].init(name, static_cast<u8*>(persistent.alloc(buffer_size)), buffer_size);
    pending_buffer_ = 0;
}

void EventBus::register_channel_raw(ChannelId id, usize payload_size) {
    BLISS_ASSERT(id < MAX_CHANNELS);
    BLISS_ASSERT(!channels_[id].registered && "channel double-registered");
    channels_[id].registered = true;
    channels_[id].payload_size = payload_size;
}

void EventBus::subscribe(ChannelId id, EventCallback cb, void* context) {
    BLISS_ASSERT(id < MAX_CHANNELS && channels_[id].registered);
    Channel& ch = channels_[id];
    BLISS_ASSERT(ch.subscriber_count < MAX_SUBSCRIBERS_PER_CHANNEL);
    ch.subs[ch.subscriber_count++] = { cb, context };
}

void EventBus::publish_raw(ChannelId id, const void* data, usize size) {
    BLISS_ASSERT(id < MAX_CHANNELS && channels_[id].registered);
    Channel& ch = channels_[id];
    BLISS_ASSERT(size == ch.payload_size && "payload size mismatch");

    BumpAllocator& buf = storage_[pending_buffer_];
    void* payload = buf.alloc(size);
    std::memcpy(payload, data, size);
    auto* node = static_cast<QueuedEvent*>(buf.alloc(sizeof(QueuedEvent)));
    node->data = payload;
    node->next = nullptr;
    if (ch.tail) ch.tail->next = node; else ch.head = node;
    ch.tail = node;
    ++pending_total_;
    ++published_total_;
}

void EventBus::drain() {
    BLISS_ASSERT(!draining_ && "recursive drain");
    draining_ = true;

    // Snapshot ALL channel queues, then flip storage so publishes made from
    // callbacks land in the fresh pending buffer for the next drain. The
    // buffer we are delivering from stays untouched until the next drain.
    QueuedEvent* snapshot[MAX_CHANNELS];
    for (u32 id = 0; id < MAX_CHANNELS; ++id) {
        Channel& ch = channels_[id];
        snapshot[id] = ch.head;
        ch.head = ch.tail = nullptr;
    }
    pending_buffer_ ^= 1;
    storage_[pending_buffer_].reset();

    for (u32 id = 0; id < MAX_CHANNELS; ++id) {
        Channel& ch = channels_[id];
        for (QueuedEvent* ev = snapshot[id]; ev; ev = ev->next) {
            --pending_total_;
            for (u16 s = 0; s < ch.subscriber_count; ++s)
                ch.subs[s].cb(ch.subs[s].context, ev->data);
        }
    }
    draining_ = false;
}

} // namespace bliss
