#include "evolution/sim_api/snapshot_ring_buffer.h"

#include <algorithm>

namespace evolution::sim_api {

SnapshotRingBuffer::SnapshotRingBuffer() {
    for (auto& slot : slots_) {
        slot = std::make_shared<RenderSnapshot>();
    }
}

std::shared_ptr<RenderSnapshot> SnapshotRingBuffer::acquire_write_slot() {
    std::lock_guard lock(mutex_);
    for (auto& slot : slots_) {
        if (slot.use_count() == 1) {
            slot->clear_keep_capacity();
            return slot;
        }
    }
    return {};
}

void SnapshotRingBuffer::publish(std::shared_ptr<RenderSnapshot> snapshot) {
    if (!snapshot) {
        return;
    }
    std::lock_guard lock(mutex_);
    previous_ = current_;
    current_ = std::move(snapshot);
    published_sequence_.fetch_add(1, std::memory_order_release);
}

bool SnapshotRingBuffer::acquire_latest(RenderFrameView& out, double presentation_time_s) const {
    std::lock_guard lock(mutex_);
    if (!current_) {
        out = {};
        return false;
    }
    out.previous = previous_;
    out.current = current_;
    out.has_pair = static_cast<bool>(previous_);
    out.alpha = 1.0F;
    if (previous_ && presentation_time_s >= 0.0) {
        const double prev_t = previous_->header.sim_time_s;
        const double curr_t = current_->header.sim_time_s;
        const double denom = curr_t - prev_t;
        if (denom > 0.0) {
            out.alpha = static_cast<float>(std::clamp((presentation_time_s - prev_t) / denom, 0.0, 1.0));
        }
    }
    return true;
}

std::uint64_t SnapshotRingBuffer::published_sequence() const noexcept {
    return published_sequence_.load(std::memory_order_acquire);
}

}  // namespace evolution::sim_api
