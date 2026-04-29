#pragma once

#include <cstdint>

namespace evolution::sim_api {

enum class RuntimeMode {
    ProductRealtime,
    ProductEcologyAccelerated,
    ProductPaused,
    ProductStep,
    HeadlessDeterministic,
    HeadlessMaxThroughput,
};

struct ProductTimePolicy {
    RuntimeMode mode{RuntimeMode::ProductRealtime};

    double fixed_dt_s{1.0 / 60.0};
    double target_sim_ticks_per_second{60.0};
    std::uint32_t max_catchup_ticks_per_loop{4};

    double locomotion_rate{1.0};
    double physics_rate{1.0};
    double brain_rate{1.0};

    double life_history_rate{6.0};
    double ecology_rate{4.0};
    double reproduction_rate{6.0};
    double plant_growth_rate{4.0};
    double soil_rate{2.0};
    double water_rate{2.0};

    std::uint32_t snapshot_every_n_ticks{1};
    std::uint32_t max_snapshot_hz{60};

    bool sleep_to_realtime{true};
    bool publish_snapshots{true};
};

}  // namespace evolution::sim_api
