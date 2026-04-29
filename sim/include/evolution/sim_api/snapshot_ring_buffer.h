#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>

#include "evolution/sim_api/render_snapshot.h"

namespace evolution::sim_api {

class SnapshotRingBuffer {
public:
    static constexpr std::size_t kSlotCount = 4;

    SnapshotRingBuffer();

    [[nodiscard]] std::shared_ptr<RenderSnapshot> acquire_write_slot();
    void publish(std::shared_ptr<RenderSnapshot> snapshot);
    [[nodiscard]] bool acquire_latest(RenderFrameView& out, double presentation_time_s = -1.0) const;
    [[nodiscard]] std::uint64_t published_sequence() const noexcept;

private:
    mutable std::mutex mutex_{};
    std::array<std::shared_ptr<RenderSnapshot>, kSlotCount> slots_{};
    std::shared_ptr<const RenderSnapshot> previous_{};
    std::shared_ptr<const RenderSnapshot> current_{};
    std::atomic<std::uint64_t> published_sequence_{0};
};

}  // namespace evolution::sim_api
