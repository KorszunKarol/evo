#pragma once

#include <cstdint>

namespace evolution::sim_api {

struct RuntimeStats {
    bool running{false};
    bool paused{false};
    std::uint64_t tick_count{0};
    std::uint64_t published_snapshots{0};
    std::uint64_t skipped_snapshots{0};
    std::uint64_t submitted_commands{0};
    double sim_time_s{0.0};
};

}  // namespace evolution::sim_api
