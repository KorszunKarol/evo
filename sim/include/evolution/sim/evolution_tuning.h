#pragma once

namespace evolution::sim {

struct EvolutionTuning {
    double basal_rate_scale{2.0};
    double max_age_seconds{160.0};
    double starting_energy_fraction{0.70};
    double feeding_rate_scale{1.0};
    double reproduction_energy_threshold_scale{1.0};
    double asexual_offspring_start_energy_fraction{0.40};
    double sexual_offspring_start_energy_fraction{0.45};
    bool heritable_diet{true};
    bool morphology_neutral{false};
    double forage_radius{128.0};
    double niche_competition_alpha{0.08};
    bool enable_personal_patch_memory{true};
    bool enable_option_persistence{true};
    bool enable_patch_sensors{true};
    bool enable_patch_food_gradient_sensors{true};
    bool enable_food_payoff_sensors{false};
    bool enable_plant_defense_costs{true};
};

}  // namespace evolution::sim
