#pragma once

#include "evolution/sim/brain_contract.h"

namespace evolution::sim {

/// Plant evolution (sim/src/environment/plant_genetics.cpp). Starting values; Codex's
/// defence-allocation model calibrates the trade-off strengths.
struct PlantEvolutionConfig {
    bool enabled{true};               ///< false: founders only, no mutation, no fruit (fixed species).
    double mutation_probability{0.35};///< Per gene per seed.
    double mutation_scale{0.06};      ///< Gaussian sigma as a fraction of each gene's range.
    /// Growth cost of defence: production x (1 - cost * load), load in [0,1] = 0.40 toxicity +
    /// 0.25 thorns + 0.20 hardness + 0.15 indigestibility, each normalised to its gene range
    /// (growth-defence trade-off; full defence ~halves growth).
    double defence_growth_cost{0.5};
    double toxin_nitrogen_cost{0.6};  ///< Tissue N per energy x (1 + cost * toxicity).
    /// Production x (height/template height)^-exponent: taller plants pay for structure and
    /// are repaid by light through canopy competition.
    double stature_growth_exponent{0.35};
    double fruit_cap_fraction{0.35};  ///< Fruit stock cap as a share of max shoot energy.
    double fruit_seed_energy_share{0.25}; ///< Share of eaten fruit energy that is seed.
    double gut_transit_s{35.0};       ///< Seconds in a gut, x (1 + seed_coat).
    double gut_survival_base{0.25};   ///< Seed survives the gut with base + (1-base) * coat.
    double coat_germination_penalty{0.5}; ///< Establishment x (1 - penalty * coat).
};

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
    bool enable_patch_sensors{true};
    bool enable_patch_food_gradient_sensors{true};
    bool enable_food_payoff_sensors{false};
    bool enable_plant_defense_costs{true};
    PlantEvolutionConfig plant_evolution{};
    /// false: no animal develops the carnivore diet (founders or mutants). Herbivore-only control.
    bool carnivores_allowed{true};
    bool ray_prey_sense{false};  ///< prey and threat come from the animal's own rays
    bool juveniles_are_prey{false};  ///< ray sense: a juvenile herbivore is a target, not cover
    bool ray_mate_cue{false};    ///< the ready-mate cue comes from the animal's own rays
    double repair_rate_per_min{0.0};  ///< health regained per minute, paid at body-building cost
    BrainContractVersion brain_contract{BrainContractVersion::SemanticV0};
    bool ray_food_sense{false};  ///< plant traits only from plants in view or reach; no biomass compass
    bool scripted_drives{true};  ///< hand-written steering drives and the graze brace
    bool paid_bodies{false};     ///< tissue is built from the reserve; children's tissue is paid by parents
    bool biomechanics_v2_enabled{false};
    bool canopy_stealth{false};  ///< a predator or prey under canopy cover c is seen only within R(1-c)
    bool flora_v2{false};        ///< EVOL_FLORA_V2: gut seeds stay on the energy and N ledgers
    bool flora_v3{false};        ///< EVOL_FLORA_V3: gut seeds are native packets on the V3 ledger
};

}  // namespace evolution::sim
