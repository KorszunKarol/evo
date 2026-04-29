#pragma once

namespace evolution::sim {

struct EvolutionTuning {
    double basal_rate_scale{2.0};
    double max_age_seconds{160.0};
    double starting_energy_fraction{0.70};
    bool heritable_diet{true};
    double forage_radius{128.0};
    double niche_competition_alpha{0.08};
    bool enable_personal_patch_memory{true};
    bool enable_option_persistence{true};
};

}  // namespace evolution::sim
