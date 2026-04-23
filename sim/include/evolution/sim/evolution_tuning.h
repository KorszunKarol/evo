#pragma once

namespace evolution::sim {

struct EvolutionTuning {
    double basal_rate_scale{8.0};
    double max_age_seconds{160.0};
    double starting_energy_fraction{0.40};
    bool heritable_diet{true};
    double forage_radius{128.0};
};

}  // namespace evolution::sim
