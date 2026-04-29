#pragma once

#include "evolution/sim_api/render_snapshot.h"

#include <cstdint>

namespace evolution::sim_api {

struct SnapshotHashOptions {
    bool include_diff{true};
};

[[nodiscard]] std::uint64_t hash_render_snapshot(
    const RenderSnapshot& snapshot,
    SnapshotHashOptions options = {}) noexcept;

}  // namespace evolution::sim_api
