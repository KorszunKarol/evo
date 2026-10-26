#include "evolution/sim/evolution_pressure_system.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <numeric>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

using Json = nlohmann::json;

struct EligibleSample {
    entt::entity entity{entt::null};
    double competition_adjusted_return{0.0};
    double efficiency{0.0};
    double alignment{0.0};
    double offspring_credit{0.0};
    double energy_return{0.0};
    double damage_burden{0.0};
    std::size_t dominant_bucket{0};
};

[[nodiscard]] double env_double(const char* name, double fallback) {
    if (const char* value = std::getenv(name); value != nullptr && *value != '\0') {
        try {
            return std::stod(value);
        } catch (...) {
        }
    }
    return fallback;
}

[[nodiscard]] std::uint32_t env_u32(const char* name, std::uint32_t fallback) {
    if (const char* value = std::getenv(name); value != nullptr && *value != '\0') {
        try {
            return static_cast<std::uint32_t>(std::stoul(value));
        } catch (...) {
        }
    }
    return fallback;
}

[[nodiscard]] EcologicalSelectionMode parse_mode(std::string mode, EcologicalSelectionMode fallback) {
    std::transform(mode.begin(), mode.end(), mode.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (mode == "off") {
        return EcologicalSelectionMode::Off;
    }
    if (mode == "shadow") {
        return EcologicalSelectionMode::Shadow;
    }
    if (mode == "active") {
        return EcologicalSelectionMode::Active;
    }
    return fallback;
}

[[nodiscard]] double sum_array(const std::array<double, kMaxEcologyResourceBuckets>& values) noexcept {
    return std::accumulate(values.begin(), values.end(), 0.0);
}

[[nodiscard]] std::size_t dominant_bucket(const EcologicalFitnessLedgerComponent& ledger) noexcept {
    return static_cast<std::size_t>(std::distance(
        ledger.net_resource_energy.begin(),
        std::max_element(ledger.net_resource_energy.begin(), ledger.net_resource_energy.end())));
}

[[nodiscard]] double alignment_trait(std::size_t bucket,
                                     const EcologicalTraitComponent* traits) noexcept {
    if (traits == nullptr) {
        return 0.0;
    }
    if (bucket == static_cast<std::size_t>(EcologyResourceBucket::Shoreline) ||
        bucket == static_cast<std::size_t>(EcologyResourceBucket::Aquatic)) {
        return std::max(0.0, traits->water_mobility);
    }
    if (bucket == static_cast<std::size_t>(EcologyResourceBucket::TallFruit)) {
        return std::max(0.0, traits->reach);
    }
    if (bucket == static_cast<std::size_t>(EcologyResourceBucket::HardShrub)) {
        return 0.5 * (std::max(0.0, traits->bite_force) + std::max(0.0, traits->reach));
    }
    if (bucket == static_cast<std::size_t>(EcologyResourceBucket::ToxicFern)) {
        return std::max(0.0, traits->detox_capacity);
    }
    if (bucket == static_cast<std::size_t>(EcologyResourceBucket::ThornBush)) {
        return std::max(0.0, traits->armor);
    }
    return 0.5 * (std::max(0.0, traits->gut_efficiency) + std::max(0.0, traits->niche_width));
}

[[nodiscard]] double mean_of(const std::vector<double>& values) noexcept {
    if (values.empty()) {
        return 0.0;
    }
    return std::accumulate(values.begin(), values.end(), 0.0) / static_cast<double>(values.size());
}

[[nodiscard]] double stddev_of(const std::vector<double>& values, double mean) noexcept {
    if (values.size() < 2) {
        return 0.0;
    }
    double sum_sq = 0.0;
    for (const double value : values) {
        const double delta = value - mean;
        sum_sq += delta * delta;
    }
    return std::sqrt(sum_sq / static_cast<double>(values.size()));
}

[[nodiscard]] double zscore(double value, double mean, double stddev) noexcept {
    return stddev > 1e-9 ? (value - mean) / stddev : 0.0;
}

void apply_parent_credit(entt::registry& registry,
                         entt::entity parent,
                         LineageId expected_lineage,
                         const EcologicalSelectionConfig& config,
                         LineageRegistry* lineage_registry) {
    if (parent == entt::null || !registry.valid(parent)) {
        return;
    }
    auto* lineage = registry.try_get<LineageComponent>(parent);
    auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(parent);
    if (lineage == nullptr || ledger == nullptr || lineage->lineage_id != expected_lineage) {
        return;
    }
    ledger->offspring_survival_credit = std::min(
        config.max_offspring_survival_credit,
        ledger->offspring_survival_credit + config.offspring_survival_credit_value);
    if (lineage_registry != nullptr) {
        lineage_registry->record_offspring_survival(expected_lineage);
    }
}

}  // namespace

EcologicalSelectionConfig resolve_ecological_selection_config_from_env(EcologicalSelectionConfig config) {
    if (const char* value = std::getenv("EVOL_SELECTION_MODE"); value != nullptr && *value != '\0') {
        config.mode = parse_mode(value, config.mode);
    }
    config.alpha = env_double("EVOL_SELECTION_ALPHA", config.alpha);
    config.founder_diversity_gamma =
        env_double("EVOL_SELECTION_FOUNDER_DIVERSITY_GAMMA", config.founder_diversity_gamma);
    config.founder_dominance_target =
        env_double("EVOL_SELECTION_FOUNDER_DOMINANCE_TARGET", config.founder_dominance_target);
    config.rarity_beta = env_double("EVOL_SELECTION_RARITY_BETA", config.rarity_beta);
    config.common_niche_penalty =
        env_double("EVOL_SELECTION_COMMON_NICHE_PENALTY", config.common_niche_penalty);
    config.alignment_gamma = env_double("EVOL_SELECTION_ALIGNMENT_GAMMA", config.alignment_gamma);
    config.damage_to_energy_weight =
        env_double("EVOL_SELECTION_DAMAGE_TO_ENERGY", config.damage_to_energy_weight);
    config.min_selection_age_s = env_double("EVOL_SELECTION_MIN_AGE", config.min_selection_age_s);
    config.min_feeding_events_for_score =
        env_u32("EVOL_SELECTION_MIN_FEEDING_EVENTS", config.min_feeding_events_for_score);
    config.offspring_credit_age_s =
        env_double("EVOL_SELECTION_OFFSPRING_CREDIT_AGE", config.offspring_credit_age_s);
    return config;
}

double apply_selection_bias(double probability, double bias) noexcept {
    const double p = std::clamp(probability, 1e-6, 1.0 - 1e-6);
    const double logit = std::log(p / (1.0 - p));
    const double shifted = std::clamp(logit + bias, -40.0, 40.0);
    return 1.0 / (1.0 + std::exp(-shifted));
}

double clamp_selection_ratio(double base_probability,
                             double biased_probability,
                             double min_multiplier,
                             double max_multiplier) noexcept {
    const double p = std::clamp(base_probability, 1e-6, 1.0);
    const double lo = std::clamp(p * min_multiplier, 0.0, 1.0);
    const double hi = std::clamp(p * max_multiplier, 0.0, 1.0);
    return std::clamp(biased_probability, lo, hi);
}

EvolutionPressureSystem::EvolutionPressureSystem(EcologicalSelectionConfig config)
    : config_(config) {}

void EvolutionPressureSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    world.ensure_lineage_registry();
    auto* lineage_registry = world.lineage_registry();

    auto lineage_view = registry.view<GenomeHandleComponent, MetabolismComponent>();
    for (auto entity : lineage_view) {
        const auto& genome = lineage_view.get<GenomeHandleComponent>(entity);
        const auto& metabolism = lineage_view.get<MetabolismComponent>(entity);
        auto& ledger = registry.get_or_emplace<EcologicalFitnessLedgerComponent>(entity);
        ledger.offspring_survival_credit = std::max(
            0.0,
            ledger.offspring_survival_credit -
                config_.offspring_credit_decay_per_second * context.fixed_dt());

        if (!registry.all_of<LineageComponent>(entity)) {
            const LineageId lineage_id =
                lineage_registry != nullptr ? lineage_registry->create_founder(genome.id) : genome.id;
            registry.emplace<LineageComponent>(
                entity,
                LineageComponent{.lineage_id = lineage_id,
                                 .founder_lineage = lineage_id,
                                 .genome_id = genome.id,
                                 .founder_genome = genome.id,
                                 .birth_time = context.simulation_time() - metabolism.age});
            if (lineage_registry != nullptr) {
                lineage_registry->record_birth(lineage_id);
            }
        }
    }

    auto parentage_view = registry.view<ParentageComponent, MetabolismComponent>();
    TelemetrySystem* telemetry = context.world().telemetry_system();
    for (auto entity : parentage_view) {
        auto& parentage = parentage_view.get<ParentageComponent>(entity);
        const auto& metabolism = parentage_view.get<MetabolismComponent>(entity);
        if (parentage.survival_credit_applied || metabolism.age < config_.offspring_credit_age_s) {
            continue;
        }
        apply_parent_credit(registry, parentage.parent_a, parentage.parent_lineage_a, config_, lineage_registry);
        apply_parent_credit(registry, parentage.parent_b, parentage.parent_lineage_b, config_, lineage_registry);
        if (auto* life_history = registry.try_get<PatchLifeHistoryComponent>(entity);
            life_history != nullptr && !life_history->survived_to_maturity) {
            life_history->survived_to_maturity = true;
            life_history->age_at_maturity = metabolism.age;
            life_history->energy_at_maturity = metabolism.energy;
            if (telemetry != nullptr) {
                const auto* genome = registry.try_get<GenomeHandleComponent>(entity);
                const auto* lineage = registry.try_get<LineageComponent>(entity);
                telemetry->emit_offspring_matured(
                    context.simulation_time(),
                    OffspringMaturedEventData{
                        .entity_id = static_cast<std::uint32_t>(entt::to_integral(entity)),
                        .genome_id = genome != nullptr ? genome->id : genetics::GenomeId{0},
                        .lineage_id = lineage != nullptr ? lineage->lineage_id : 0,
                        .founder_lineage = lineage != nullptr ? lineage->founder_lineage : 0,
                        .generation = lineage != nullptr ? lineage->generation : 0,
                        .birth_patch_id = life_history->birth_patch_id,
                        .birth_patch_stage = life_history->birth_patch_stage,
                        .birth_patch_food_density = life_history->birth_patch_food_density,
                        .birth_patch_grazing = life_history->birth_patch_grazing,
                        .birth_patch_danger = life_history->birth_patch_danger,
                        .offspring_investment_energy = life_history->offspring_investment_energy,
                        .age_at_maturity = life_history->age_at_maturity,
                        .energy_at_maturity = life_history->energy_at_maturity,
                    });
            }
        }
        parentage.survival_credit_applied = true;
    }

    if (config_.mode == EcologicalSelectionMode::Off) {
        auto ledger_view = registry.view<EcologicalFitnessLedgerComponent>();
        for (auto entity : ledger_view) {
            auto& ledger = ledger_view.get<EcologicalFitnessLedgerComponent>(entity);
            ledger.ecological_score = 0.0;
            ledger.selection_multiplier = 1.0;
        }
        return;
    }

    std::vector<EligibleSample> eligible;
    std::vector<double> returns;
    std::vector<double> efficiencies;
    std::vector<double> alignments;
    std::vector<double> credits;

    auto scoring_view = registry.view<EcologicalFitnessLedgerComponent, MetabolismComponent>();
    for (auto entity : scoring_view) {
        const auto& ledger = scoring_view.get<EcologicalFitnessLedgerComponent>(entity);
        const auto& metabolism = scoring_view.get<MetabolismComponent>(entity);
        if (metabolism.age < config_.min_selection_age_s ||
            ledger.feeding_events < config_.min_feeding_events_for_score) {
            continue;
        }

        const double energy_return =
            sum_array(ledger.net_resource_energy) + ledger.prey_energy_gained - ledger.movement_cost;
        const double damage_burden =
            ledger.toxin_damage + ledger.thorn_damage + ledger.predation_damage_taken;
        const double mean_competition =
            ledger.competition_integral / static_cast<double>(std::max<std::uint32_t>(1, ledger.feeding_events));
        const double efficiency =
            energy_return / static_cast<double>(std::max<std::uint32_t>(1, ledger.feeding_events));
        const double risk_adjusted_return =
            energy_return - config_.damage_to_energy_weight * damage_burden;
        const double competition_adjusted_return =
            risk_adjusted_return / (1.0 + std::max(0.0, mean_competition));

        const std::size_t bucket = dominant_bucket(ledger);
        const double alignment = alignment_trait(bucket, registry.try_get<EcologicalTraitComponent>(entity));
        eligible.push_back(EligibleSample{.entity = entity,
                                          .competition_adjusted_return = competition_adjusted_return,
                                          .efficiency = efficiency,
                                          .alignment = alignment,
                                          .offspring_credit = ledger.offspring_survival_credit,
                                          .energy_return = energy_return,
                                          .damage_burden = damage_burden,
                                          .dominant_bucket = bucket});
        returns.push_back(competition_adjusted_return);
        efficiencies.push_back(efficiency);
        alignments.push_back(alignment);
        credits.push_back(ledger.offspring_survival_credit);
    }

    const double return_mean = mean_of(returns);
    const double return_std = stddev_of(returns, return_mean);
    const double efficiency_mean = mean_of(efficiencies);
    const double efficiency_std = stddev_of(efficiencies, efficiency_mean);
    const double alignment_mean = mean_of(alignments);
    const double alignment_std = stddev_of(alignments, alignment_mean);
    const double credit_mean = mean_of(credits);
    const double credit_std = stddev_of(credits, credit_mean);

    std::array<std::size_t, kMaxEcologyResourceBuckets> bucket_counts{};
    double rarity_raw_max = 0.0;
    std::vector<double> rarity_raw(eligible.size(), 0.0);
    for (const auto& sample : eligible) {
        if (sample.dominant_bucket < bucket_counts.size()) {
            ++bucket_counts[sample.dominant_bucket];
        }
    }
    for (std::size_t i = 0; i < eligible.size(); ++i) {
        const auto& sample = eligible[i];
        const double viable_success = std::max(0.0, sample.energy_return - config_.min_net_return_for_rarity);
        const double niche_population = static_cast<double>(bucket_counts[sample.dominant_bucket]);
        const double underuse_factor = 1.0 / std::sqrt(1.0 + niche_population);
        rarity_raw[i] = viable_success * underuse_factor;
        rarity_raw_max = std::max(rarity_raw_max, rarity_raw[i]);
    }

    for (std::size_t i = 0; i < eligible.size(); ++i) {
        const auto& sample = eligible[i];
        auto& ledger = registry.get<EcologicalFitnessLedgerComponent>(sample.entity);
        const double base_score =
            0.60 * zscore(sample.competition_adjusted_return, return_mean, return_std) +
            0.25 * zscore(sample.efficiency, efficiency_mean, efficiency_std) +
            config_.alignment_gamma * zscore(sample.alignment, alignment_mean, alignment_std) +
            0.15 * zscore(sample.offspring_credit, credit_mean, credit_std);
        const double rarity_normalized = rarity_raw_max > 1e-9 ? rarity_raw[i] / rarity_raw_max : 0.0;
        const double rarity_score =
            std::clamp(config_.rarity_beta * rarity_normalized, 0.0, config_.max_rarity_score);
        const double common_share = eligible.empty()
                                        ? 0.0
                                        : static_cast<double>(bucket_counts[sample.dominant_bucket]) /
                                              static_cast<double>(eligible.size());
        const double common_penalty =
            config_.common_niche_penalty * std::sqrt(std::max(0.0, common_share));
        ledger.ecological_score = std::clamp(base_score + rarity_score - common_penalty, -3.0, 3.0);
        ledger.selection_multiplier = std::clamp(std::exp(config_.alpha * ledger.ecological_score),
                                                 config_.min_multiplier,
                                                 config_.max_multiplier);
        if (const auto* lineage = registry.try_get<LineageComponent>(sample.entity);
            lineage != nullptr && lineage_registry != nullptr) {
            lineage_registry->record_maturity(lineage->lineage_id);
        }
    }

    for (auto entity : scoring_view) {
        auto& ledger = scoring_view.get<EcologicalFitnessLedgerComponent>(entity);
        const auto& metabolism = scoring_view.get<MetabolismComponent>(entity);
        if (metabolism.age < config_.min_selection_age_s ||
            ledger.feeding_events < config_.min_feeding_events_for_score) {
            ledger.ecological_score = 0.0;
            ledger.selection_multiplier = 1.0;
        }
    }

    if (auto* telemetry = world.telemetry_system(); telemetry != nullptr) {
        std::vector<double> multipliers;
        multipliers.reserve(eligible.size());
        double score_sum = 0.0;
        for (const auto& sample : eligible) {
            const auto& ledger = registry.get<EcologicalFitnessLedgerComponent>(sample.entity);
            multipliers.push_back(ledger.selection_multiplier);
            score_sum += ledger.ecological_score;
        }
        std::sort(multipliers.begin(), multipliers.end());
        auto percentile = [&](double p) {
            if (multipliers.empty()) {
                return 1.0;
            }
            const std::size_t idx = std::min<std::size_t>(
                multipliers.size() - 1,
                static_cast<std::size_t>(std::floor(p * static_cast<double>(multipliers.size() - 1))));
            return multipliers[idx];
        };
        Json payload;
        payload["mode"] = config_.mode == EcologicalSelectionMode::Active ? "active" : "shadow";
        payload["eligible_count"] = eligible.size();
        payload["score_mean"] = eligible.empty() ? 0.0 : score_sum / static_cast<double>(eligible.size());
        payload["score_std"] = return_std;
        payload["multiplier_p05"] = percentile(0.05);
        payload["multiplier_p50"] = percentile(0.50);
        payload["multiplier_p95"] = percentile(0.95);
        payload["bucket_counts"] = bucket_counts;
        telemetry->record_event(TelemetryEventType::SELECTION_SUMMARY,
                                context.tick_count(),
                                context.simulation_time(),
                                0,
                                0,
                                0,
                                0,
                                "debug",
                                payload.dump());
    }
}

}  // namespace evolution::sim
