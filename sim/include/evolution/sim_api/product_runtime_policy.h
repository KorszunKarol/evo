#pragma once

#include <cstdint>

namespace evolution::sim_api {

// Fixed at runner start; the runner thread reads it without locking.
struct ProductTimePolicy {
    bool start_paused{false};

    double fixed_dt_s{1.0 / 60.0};
    double target_sim_ticks_per_second{60.0};
    std::uint32_t max_catchup_ticks_per_loop{4};

    std::uint32_t snapshot_every_n_ticks{1};

    // False runs ticks back to back (no realtime pacing).
    bool sleep_to_realtime{true};
    bool publish_snapshots{true};
};

}  // namespace evolution::sim_api
