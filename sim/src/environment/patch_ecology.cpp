#include "evolution/sim/environment/patch_ecology.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"

namespace evolution::sim {

namespace {

constexpr double kFoodGradientDistanceDiscount = 0.65;
constexpr double kFoodGradientDistancePenalty = 0.12;
constexpr double kFoodGradientStrengthScale = 0.30;

[[nodiscard]] double decay_factor(double dt, double half_life) noexcept {
    if (half_life <= 1e-9) {
        return 0.0;
    }
    return std::exp(-std::log(2.0) * dt / half_life);
}

[[nodiscard]] float clamp_float(double value, double lo, double hi) noexcept {
    return static_cast<float>(std::clamp(value, lo, hi));
}

[[nodiscard]] std::uint8_t guild_for_species(std::uint8_t species_id) noexcept {
    return static_cast<std::uint8_t>(species_id % kEcoPatchGuildCount);
}

[[nodiscard]] double recovery_score_for(const PatchGrowthFactors& factors,
                                        const PatchEcologyConfig& config) noexcept {
    return std::clamp(0.35 * factors.moisture +
                          0.25 * factors.corpse_nutrients +
                          0.20 * factors.total_biomass / std::max(1.0, config.carrying_capacity_per_patch) -
                          0.15 * factors.grazing_short -
                          0.10 * factors.grazing_long,
                      0.0,
                      1.0);
}

[[nodiscard]] double food_opportunity_score(const PatchGrowthFactors& factors,
                                            const PatchEcologyConfig& config) noexcept {
    const double capacity = std::max(1.0, config.carrying_capacity_per_patch);
    const double total_biomass_norm = std::clamp(factors.total_biomass / capacity, 0.0, 1.0);
    const double guild_biomass_norm = std::clamp(factors.guild_biomass / std::max(1.0, capacity * 0.45), 0.0, 1.0);
    const double growth_norm = std::clamp((factors.growth_multiplier - 0.25) / 1.50, 0.0, 1.0);
    const double recovery = recovery_score_for(factors, config);
    const double depletion_penalty = std::clamp(0.08 * factors.grazing_short +
                                                    0.06 * factors.grazing_long +
                                                    0.22 * factors.danger,
                                                0.0,
                                                1.0);
    return std::clamp(0.42 * guild_biomass_norm +
                          0.24 * total_biomass_norm +
                          0.20 * growth_norm +
                          0.14 * recovery -
                          depletion_penalty,
                      0.0,
                      1.0);
}

}  // namespace

std::string_view to_string(EcoPatchStage stage) noexcept {
    switch (stage) {
        case EcoPatchStage::Bare: return "bare";
        case EcoPatchStage::Pioneer: return "pioneer";
        case EcoPatchStage::GrassForb: return "grass_forb";
        case EcoPatchStage::ShrubDefended: return "shrub_defended";
        case EcoPatchStage::MatureMixed: return "mature_mixed";
        case EcoPatchStage::DegradedOvergrazed: return "degraded_overgrazed";
        case EcoPatchStage::CorpseBloom: return "corpse_bloom";
    }
    return "unknown";
}

std::string_view to_string(PatchImpactKind kind) noexcept {
    switch (kind) {
        case PatchImpactKind::Visit: return "visit";
        case PatchImpactKind::Graze: return "graze";
        case PatchImpactKind::PlantDepleted: return "plant_depleted";
        case PatchImpactKind::Death: return "death";
        case PatchImpactKind::CorpseNutrientPulse: return "corpse_nutrient_pulse";
        case PatchImpactKind::Birth: return "birth";
        case PatchImpactKind::ReproductionAttempt: return "reproduction_attempt";
        case PatchImpactKind::PredationDanger: return "predation_danger";
        case PatchImpactKind::Traffic: return "traffic";
        case PatchImpactKind::SeedDispersal: return "seed_dispersal";
        case PatchImpactKind::Colonization: return "colonization";
    }
    return "unknown";
}

EcoPatchGrid::EcoPatchGrid(PatchEcologyConfig config) : config_(config) {}

void EcoPatchGrid::resize_for_world(double world_width, double world_height) {
    if (!config_.enabled) {
        return;
    }
    width_ = config_.width_cells > 0 ? config_.width_cells
                                     : static_cast<std::uint32_t>(std::max(1.0, std::ceil(world_width / config_.cell_size)));
    height_ = config_.height_cells > 0 ? config_.height_cells
                                       : static_cast<std::uint32_t>(std::max(1.0, std::ceil(world_height / config_.cell_size)));
    const std::size_t count = static_cast<std::size_t>(width_) * height_;
    nutrient_fast_.assign(count, 0.55F);
    nutrient_slow_.assign(count, 0.70F);
    moisture_.assign(count, 0.55F);
    grazing_short_.assign(count, 0.0F);
    grazing_long_.assign(count, 0.0F);
    traffic_.assign(count, 0.0F);
    danger_.assign(count, 0.0F);
    corpse_nutrients_.assign(count, 0.0F);
    disturbance_.assign(count, 0.0F);
    const float capacity = static_cast<float>(std::max(1.0, config_.carrying_capacity_per_patch));
    for (std::size_t guild = 0; guild < kEcoPatchGuildCount; ++guild) {
        biomass_[guild].assign(count, (guild == 0 ? 0.35F : 0.08F) * capacity);
        seed_bank_[guild].assign(count, guild == 0 ? 0.40F : 0.12F);
    }
    recent_food_gain_.assign(count, 0.0F);
    recent_births_.assign(count, 0.0F);
    recent_deaths_.assign(count, 0.0F);
    stage_.assign(count, EcoPatchStage::Pioneer);
    dirty_.assign(count, 1);
    version_.assign(count, 1);
    dirty_indices_.clear();
    dirty_indices_.reserve(count);
    for (EcoPatchId id = 0; id < count; ++id) {
        dirty_indices_.push_back(id);
    }
}

EcoPatchId EcoPatchGrid::patch_at(const Vec3& position) const noexcept {
    if (!enabled() || width_ == 0 || height_ == 0 || nutrient_fast_.empty()) {
        return kInvalidEcoPatchId;
    }
    const auto ix = static_cast<std::uint32_t>(
        std::clamp(std::floor(position.x / config_.cell_size), 0.0, static_cast<double>(width_ - 1)));
    const auto iz = static_cast<std::uint32_t>(
        std::clamp(std::floor(position.z / config_.cell_size), 0.0, static_cast<double>(height_ - 1)));
    return static_cast<EcoPatchId>(index(ix, iz));
}

PatchGrowthFactors EcoPatchGrid::sample(EcoPatchId patch_id, std::uint8_t plant_species_id) const noexcept {
    if (patch_id == kInvalidEcoPatchId || patch_id >= nutrient_fast_.size()) {
        return {};
    }
    const std::size_t i = patch_id;
    const std::uint8_t guild = guild_for_species(plant_species_id);
    const double biomass = total_biomass(i);
    const double capacity = std::max(1.0, config_.carrying_capacity_per_patch);
    const double nutrient = 0.65 * nutrient_fast_[i] + 0.35 * nutrient_slow_[i];
    const double grazing_penalty = config_.enable_depletion
                                       ? 0.40 * grazing_short_[i] + 0.25 * grazing_long_[i]
                                       : 0.0;
    const double corpse_bonus = config_.enable_corpse_nutrients ? 0.25 * corpse_nutrients_[i] : 0.0;
    const double disturbance_penalty = 0.20 * disturbance_[i];
    const double crowding = std::clamp(biomass / capacity, 0.0, 1.5);
    const double guild_seed = seed_bank_[guild][i];
    double growth = 1.0 + nutrient * 0.45 + moisture_[i] * 0.20 + corpse_bonus + guild_seed * 0.12 -
                    grazing_penalty - disturbance_penalty - std::max(0.0, crowding - 1.0) * 0.5;
    growth = std::clamp(growth, 0.25, 1.75);
    double seeding = 0.85 + guild_seed * 0.40 + nutrient * 0.15 -
                     (config_.enable_depletion ? grazing_long_[i] * 0.25 : 0.0) -
                     danger_[i] * 0.10;
    seeding = std::clamp(seeding, 0.05, 1.50);
    return PatchGrowthFactors{
        .growth_multiplier = growth,
        .seeding_multiplier = seeding,
        .stage = config_.enable_succession_stage ? stage_[i] : EcoPatchStage::Pioneer,
        .total_biomass = biomass,
        .guild_biomass = biomass_[guild][i],
        .nutrient_fast = nutrient_fast_[i],
        .nutrient_slow = nutrient_slow_[i],
        .grazing_short = grazing_short_[i],
        .grazing_long = grazing_long_[i],
        .corpse_nutrients = corpse_nutrients_[i],
        .danger = danger_[i],
        .moisture = moisture_[i],
    };
}

PatchGrowthFactors EcoPatchGrid::sample(const Vec3& position, std::uint8_t plant_species_id) const noexcept {
    return sample(patch_at(position), plant_species_id);
}

PatchForageSignal EcoPatchGrid::best_patch_near(const Vec3& position,
                                                double search_radius,
                                                std::uint8_t plant_species_id) const noexcept {
    PatchForageSignal out{};
    if (!enabled() || nutrient_fast_.empty() || width_ == 0 || height_ == 0) {
        return out;
    }

    const EcoPatchId center_id = patch_at(position);
    if (center_id == kInvalidEcoPatchId) {
        return out;
    }
    const auto [cx, cz] = coords(center_id);
    const std::int32_t radius_cells = static_cast<std::int32_t>(
        std::max(1.0, std::ceil(search_radius / std::max(1e-6, config_.cell_size))));
    const double distance_scale = std::max(config_.cell_size, search_radius);
    double best_score = -std::numeric_limits<double>::infinity();

    for (std::int32_t dz = -radius_cells; dz <= radius_cells; ++dz) {
        const std::int32_t z = static_cast<std::int32_t>(cz) + dz;
        if (z < 0 || z >= static_cast<std::int32_t>(height_)) {
            continue;
        }
        for (std::int32_t dx = -radius_cells; dx <= radius_cells; ++dx) {
            const std::int32_t x = static_cast<std::int32_t>(cx) + dx;
            if (x < 0 || x >= static_cast<std::int32_t>(width_)) {
                continue;
            }
            const EcoPatchId id = static_cast<EcoPatchId>(index(static_cast<std::uint32_t>(x),
                                                               static_cast<std::uint32_t>(z)));
            const Vec3 center = patch_center(id);
            const Vec3 delta{center.x - position.x, 0.0, center.z - position.z};
            const double dist_sq = delta.x * delta.x + delta.z * delta.z;
            if (dist_sq > search_radius * search_radius && id != center_id) {
                continue;
            }
            const auto factors = sample(id, plant_species_id);
            const double recovery = recovery_score_for(factors, config_);
            const double distance_penalty = std::sqrt(dist_sq) / distance_scale;
            const double score = factors.growth_multiplier +
                                 0.015 * factors.total_biomass +
                                 0.30 * recovery -
                                 0.45 * factors.danger -
                                 0.20 * distance_penalty;
            if (score > best_score || (std::abs(score - best_score) <= 1e-9 && id < out.patch_id)) {
                best_score = score;
                out.patch_id = id;
                out.sample = factors;
                out.score = score;
                out.recovery_score = recovery;
                const double dist = std::sqrt(dist_sq);
                out.distance_norm = std::clamp(dist / distance_scale, 0.0, 1.0);
                out.direction = dist > 1e-9 ? Vec3{delta.x / dist, 0.0, delta.z / dist}
                                            : Vec3{0.0, 0.0, 0.0};
            }
        }
    }
    return out;
}

PatchFoodGradientSignal EcoPatchGrid::food_gradient_near(const Vec3& position,
                                                         double search_radius,
                                                         std::uint8_t plant_species_id) const noexcept {
    PatchFoodGradientSignal out{};
    if (!enabled() || nutrient_fast_.empty() || width_ == 0 || height_ == 0) {
        return out;
    }

    const EcoPatchId center_id = patch_at(position);
    if (center_id == kInvalidEcoPatchId) {
        return out;
    }

    const auto center_sample = sample(center_id, plant_species_id);
    const double local_opportunity = food_opportunity_score(center_sample, config_);
    out.target_patch_id = center_id;
    out.local_opportunity = local_opportunity;
    out.target_opportunity = local_opportunity;
    out.distance_norm = 0.0;

    const auto [cx, cz] = coords(center_id);
    const std::int32_t radius_cells = static_cast<std::int32_t>(
        std::max(1.0, std::ceil(search_radius / std::max(1e-6, config_.cell_size))));
    const double distance_scale = std::max(config_.cell_size, search_radius);
    double best_weighted_improvement = 0.0;

    for (std::int32_t dz = -radius_cells; dz <= radius_cells; ++dz) {
        const std::int32_t z = static_cast<std::int32_t>(cz) + dz;
        if (z < 0 || z >= static_cast<std::int32_t>(height_)) {
            continue;
        }
        for (std::int32_t dx = -radius_cells; dx <= radius_cells; ++dx) {
            const std::int32_t x = static_cast<std::int32_t>(cx) + dx;
            if (x < 0 || x >= static_cast<std::int32_t>(width_)) {
                continue;
            }
            const EcoPatchId id = static_cast<EcoPatchId>(index(static_cast<std::uint32_t>(x),
                                                               static_cast<std::uint32_t>(z)));
            if (id == center_id) {
                continue;
            }
            const Vec3 center = patch_center(id);
            const Vec3 delta{center.x - position.x, 0.0, center.z - position.z};
            const double dist_sq = delta.x * delta.x + delta.z * delta.z;
            if (dist_sq > search_radius * search_radius) {
                continue;
            }
            const double dist = std::sqrt(dist_sq);
            const double distance_norm = std::clamp(dist / distance_scale, 0.0, 1.0);
            const auto target_sample = sample(id, plant_species_id);
            const double target_opportunity = food_opportunity_score(target_sample, config_);
            const double improvement = std::max(0.0, target_opportunity - local_opportunity);
            const double distance_discount =
                std::clamp(1.0 - kFoodGradientDistanceDiscount * distance_norm, 0.20, 1.0);
            const double weighted_improvement =
                improvement * distance_discount - kFoodGradientDistancePenalty * distance_norm;
            if (weighted_improvement > best_weighted_improvement ||
                (std::abs(weighted_improvement - best_weighted_improvement) <= 1e-9 &&
                 improvement > 0.0 &&
                 id < out.target_patch_id)) {
                best_weighted_improvement = weighted_improvement;
                out.target_patch_id = id;
                out.target_opportunity = target_opportunity;
                out.improvement = improvement;
                out.distance_norm = distance_norm;
                out.direction = dist > 1e-9 ? Vec3{delta.x / dist, 0.0, delta.z / dist}
                                            : Vec3{0.0, 0.0, 0.0};
            }
        }
    }

    out.strength = std::clamp(best_weighted_improvement / kFoodGradientStrengthScale, 0.0, 1.0);
    if (out.strength <= 0.0) {
        out.target_patch_id = center_id;
        out.target_opportunity = local_opportunity;
        out.improvement = 0.0;
        out.distance_norm = 0.0;
        out.direction = Vec3{0.0, 0.0, 0.0};
    }
    return out;
}

void EcoPatchGrid::queue_impact(PatchImpact impact) {
    if (!enabled() || impact.patch_id == kInvalidEcoPatchId || impact.patch_id >= nutrient_fast_.size()) {
        return;
    }
    impact.sequence = sequence_counter_++;
    queued_impacts_.push_back(impact);
}

void EcoPatchGrid::apply_queued_impacts() {
    last_resolved_impacts_.clear();
    if (queued_impacts_.empty()) {
        return;
    }
    std::stable_sort(queued_impacts_.begin(), queued_impacts_.end(), [](const PatchImpact& a, const PatchImpact& b) {
        if (a.tick != b.tick) return a.tick < b.tick;
        if (a.patch_id != b.patch_id) return a.patch_id < b.patch_id;
        if (a.kind != b.kind) return static_cast<std::uint8_t>(a.kind) < static_cast<std::uint8_t>(b.kind);
        if (a.source_stable_id != b.source_stable_id) return a.source_stable_id < b.source_stable_id;
        if (a.target_stable_id != b.target_stable_id) return a.target_stable_id < b.target_stable_id;
        if (a.plant_species_id != b.plant_species_id) return a.plant_species_id < b.plant_species_id;
        return a.sequence < b.sequence;
    });
    last_resolved_impacts_.reserve(queued_impacts_.size());
    for (PatchImpact impact : queued_impacts_) {
        const std::size_t i = impact.patch_id;
        const double amount = static_cast<double>(impact.amount_milli) / 1000.0;
        const double energy = static_cast<double>(impact.energy_milli) / 1000.0;
        const double damage = static_cast<double>(impact.damage_milli) / 1000.0;
        const std::uint8_t guild = impact.resource_guild < kEcoPatchGuildCount
                                       ? impact.resource_guild
                                       : guild_for_species(impact.plant_species_id);
        impact.pre_stage = stage_[i];
        impact.pre_total_biomass = total_biomass(i);
        impact.pre_grazing = static_cast<double>(grazing_short_[i]) + static_cast<double>(grazing_long_[i]);
        impact.pre_corpse = corpse_nutrients_[i];
        switch (impact.kind) {
            case PatchImpactKind::Graze:
                if (config_.enable_depletion) {
                    grazing_short_[i] = clamp_float(grazing_short_[i] + amount * 0.12 + energy * 0.03, 0.0, 20.0);
                    grazing_long_[i] = clamp_float(grazing_long_[i] + amount * 0.025, 0.0, 20.0);
                    disturbance_[i] = clamp_float(disturbance_[i] + amount * 0.015, 0.0, 20.0);
                    biomass_[guild][i] = clamp_float(static_cast<double>(biomass_[guild][i]) - amount * 0.015, 0.0, 10'000.0);
                }
                recent_food_gain_[i] = clamp_float(recent_food_gain_[i] + std::max(0.0, energy), 0.0, 1'000'000.0);
                break;
            case PatchImpactKind::PlantDepleted:
                if (config_.enable_depletion) {
                    grazing_short_[i] = clamp_float(grazing_short_[i] + 0.35, 0.0, 20.0);
                    disturbance_[i] = clamp_float(disturbance_[i] + 0.20, 0.0, 20.0);
                }
                break;
            case PatchImpactKind::Death:
            case PatchImpactKind::CorpseNutrientPulse:
                if (config_.enable_corpse_nutrients) {
                    corpse_nutrients_[i] = clamp_float(corpse_nutrients_[i] + std::max(0.5, energy * 0.20), 0.0, 30.0);
                }
                recent_deaths_[i] = clamp_float(recent_deaths_[i] + 1.0, 0.0, 1'000'000.0);
                break;
            case PatchImpactKind::PredationDanger:
                danger_[i] = clamp_float(danger_[i] + std::max(0.15, damage * 0.20), 0.0, 25.0);
                break;
            case PatchImpactKind::Birth:
                recent_births_[i] = clamp_float(recent_births_[i] + 1.0, 0.0, 1'000'000.0);
                disturbance_[i] = clamp_float(disturbance_[i] + 0.04, 0.0, 20.0);
                break;
            case PatchImpactKind::Traffic:
            case PatchImpactKind::Visit:
                traffic_[i] = clamp_float(traffic_[i] + std::max(0.01, amount * 0.02), 0.0, 20.0);
                break;
            case PatchImpactKind::SeedDispersal:
            case PatchImpactKind::Colonization:
                seed_bank_[guild][i] = clamp_float(seed_bank_[guild][i] + std::max(0.05, amount * 0.01), 0.0, 30.0);
                break;
            case PatchImpactKind::ReproductionAttempt:
                disturbance_[i] = clamp_float(disturbance_[i] + 0.02, 0.0, 20.0);
                break;
        }
        mark_dirty(impact.patch_id);
        if (config_.enable_succession_stage) {
            classify_stage(i);
        } else if (stage_[i] != EcoPatchStage::Pioneer) {
            stage_[i] = EcoPatchStage::Pioneer;
            ++version_[i];
        }
        impact.post_stage = stage_[i];
        impact.post_total_biomass = total_biomass(i);
        impact.post_grazing = static_cast<double>(grazing_short_[i]) + static_cast<double>(grazing_long_[i]);
        impact.post_corpse = corpse_nutrients_[i];
        last_resolved_impacts_.push_back(impact);
    }
    queued_impacts_.clear();
}

void EcoPatchGrid::update_resources(double dt, std::uint64_t tick) {
    if (!enabled() || nutrient_fast_.empty()) {
        return;
    }
    if (config_.update_interval_ticks > 1 && tick % config_.update_interval_ticks != 0) {
        return;
    }
    const double g_short_decay = config_.enable_recovery_lag ? decay_factor(dt, config_.grazing_short_half_life_s) : 0.0;
    const double g_long_decay = config_.enable_recovery_lag ? decay_factor(dt, config_.grazing_long_half_life_s) : 0.0;
    const double corpse_decay = decay_factor(dt, config_.corpse_half_life_s);
    const double danger_decay = decay_factor(dt, config_.danger_half_life_s);
    const double traffic_decay = decay_factor(dt, config_.traffic_half_life_s);
    const double disturbance_decay = decay_factor(dt, config_.disturbance_half_life_s);
    std::vector<EcoPatchId> work = dirty_indices_;
    if (work.empty()) {
        const std::size_t stride = std::max<std::size_t>(1, nutrient_fast_.size() / 256);
        for (std::size_t i = tick % stride; i < nutrient_fast_.size(); i += stride) {
            work.push_back(static_cast<EcoPatchId>(i));
        }
    }
    for (EcoPatchId id : work) {
        if (id >= nutrient_fast_.size()) {
            continue;
        }
        const std::size_t i = id;
        grazing_short_[i] = clamp_float(grazing_short_[i] * g_short_decay, 0.0, 20.0);
        grazing_long_[i] = clamp_float(grazing_long_[i] * g_long_decay, 0.0, 20.0);
        corpse_nutrients_[i] = config_.enable_corpse_nutrients
                                   ? clamp_float(corpse_nutrients_[i] * corpse_decay, 0.0, 30.0)
                                   : 0.0F;
        danger_[i] = clamp_float(danger_[i] * danger_decay, 0.0, 25.0);
        traffic_[i] = clamp_float(traffic_[i] * traffic_decay, 0.0, 20.0);
        disturbance_[i] = clamp_float(disturbance_[i] * disturbance_decay, 0.0, 20.0);
        const double nutrient_gain = config_.nutrient_regen_rate * dt +
                                     (config_.enable_corpse_nutrients
                                          ? corpse_nutrients_[i] * config_.corpse_mineralization_rate * dt
                                          : 0.0);
        nutrient_fast_[i] = clamp_float(nutrient_fast_[i] + nutrient_gain -
                                            (config_.enable_depletion ? grazing_short_[i] * 0.002 * dt : 0.0),
                                        0.0,
                                        5.0);
        nutrient_slow_[i] = clamp_float(nutrient_slow_[i] + config_.nutrient_regen_rate * 0.25 * dt, 0.0, 5.0);
        moisture_[i] = clamp_float(moisture_[i] + config_.moisture_regen_rate * dt - disturbance_[i] * 0.001 * dt, 0.0, 2.0);
        for (std::size_t guild = 0; guild < kEcoPatchGuildCount; ++guild) {
            const double recovery = config_.biomass_regrowth_rate * seed_bank_[guild][i] *
                                    nutrient_fast_[i] * moisture_[i] * dt;
            biomass_[guild][i] = clamp_float(static_cast<double>(biomass_[guild][i]) + recovery, 0.0, 10'000.0);
            seed_bank_[guild][i] = clamp_float(seed_bank_[guild][i] * (1.0 - config_.seed_bank_decay_rate * dt),
                                               0.0,
                                               30.0);
        }
        if (config_.enable_succession_stage &&
            (config_.succession_interval_ticks <= 1 || tick % config_.succession_interval_ticks == 0)) {
            classify_stage(i);
        } else if (!config_.enable_succession_stage && stage_[i] != EcoPatchStage::Pioneer) {
            stage_[i] = EcoPatchStage::Pioneer;
        }
        dirty_[i] = 0;
    }
    dirty_indices_.clear();
}

std::vector<PatchTelemetrySnapshot> EcoPatchGrid::collect_telemetry(std::uint64_t tick,
                                                                    double sim_time,
                                                                    std::uint32_t max_rows) const {
    std::vector<PatchTelemetrySnapshot> rows;
    if (!enabled() || nutrient_fast_.empty() || max_rows == 0) {
        return rows;
    }
    std::vector<EcoPatchId> ids(nutrient_fast_.size());
    std::iota(ids.begin(), ids.end(), 0);
    std::stable_sort(ids.begin(), ids.end(), [&](EcoPatchId a, EcoPatchId b) {
        const double score_a = grazing_short_[a] + corpse_nutrients_[a] + recent_births_[a] + recent_deaths_[a] +
                               recent_food_gain_[a] * 0.01 + total_biomass(a) * 0.002;
        const double score_b = grazing_short_[b] + corpse_nutrients_[b] + recent_births_[b] + recent_deaths_[b] +
                               recent_food_gain_[b] * 0.01 + total_biomass(b) * 0.002;
        if (std::abs(score_a - score_b) > 1e-9) {
            return score_a > score_b;
        }
        return a < b;
    });
    const std::size_t limit = std::min<std::size_t>(max_rows, ids.size());
    rows.reserve(limit);
    for (std::size_t n = 0; n < limit; ++n) {
        const EcoPatchId id = ids[n];
        const auto [ix, iz] = coords(id);
        PatchTelemetrySnapshot row{};
        row.tick = tick;
        row.sim_time = sim_time;
        row.patch_id = id;
        row.ix = ix;
        row.iz = iz;
        row.stage = stage_[id];
        row.nutrient_fast = nutrient_fast_[id];
        row.nutrient_slow = nutrient_slow_[id];
        row.moisture = moisture_[id];
        row.grazing_short = grazing_short_[id];
        row.grazing_long = grazing_long_[id];
        row.traffic = traffic_[id];
        row.danger = danger_[id];
        row.corpse_nutrients = corpse_nutrients_[id];
        row.disturbance = disturbance_[id];
        row.total_biomass = total_biomass(id);
        row.recent_food_gain = recent_food_gain_[id];
        row.recent_births = recent_births_[id];
        row.recent_deaths = recent_deaths_[id];
        row.version = version_[id];
        for (std::size_t guild = 0; guild < kEcoPatchGuildCount; ++guild) {
            row.biomass[guild] = biomass_[guild][id];
            row.seed_bank[guild] = seed_bank_[guild][id];
        }
        rows.push_back(row);
    }
    return rows;
}

void EcoPatchGrid::clear_interval_counters() noexcept {
    std::fill(recent_food_gain_.begin(), recent_food_gain_.end(), 0.0F);
    std::fill(recent_births_.begin(), recent_births_.end(), 0.0F);
    std::fill(recent_deaths_.begin(), recent_deaths_.end(), 0.0F);
}

std::pair<std::uint32_t, std::uint32_t> EcoPatchGrid::coords(EcoPatchId patch_id) const noexcept {
    if (width_ == 0) {
        return {0, 0};
    }
    return {patch_id % width_, patch_id / width_};
}

Vec3 EcoPatchGrid::patch_center(EcoPatchId patch_id) const noexcept {
    const auto [ix, iz] = coords(patch_id);
    const double half = config_.cell_size * 0.5;
    return Vec3{static_cast<double>(ix) * config_.cell_size + half,
                0.0,
                static_cast<double>(iz) * config_.cell_size + half};
}

double EcoPatchGrid::total_biomass(std::size_t i) const noexcept {
    double total = 0.0;
    for (const auto& guild : biomass_) {
        total += guild[i];
    }
    return total;
}

void EcoPatchGrid::mark_dirty(EcoPatchId patch_id) noexcept {
    if (patch_id == kInvalidEcoPatchId || patch_id >= dirty_.size()) {
        return;
    }
    if (dirty_[patch_id] == 0) {
        dirty_indices_.push_back(patch_id);
    }
    dirty_[patch_id] = 1;
    ++version_[patch_id];
}

void EcoPatchGrid::classify_stage(std::size_t i) noexcept {
    const double biomass = total_biomass(i);
    const double capacity = std::max(1.0, config_.carrying_capacity_per_patch);
    EcoPatchStage next = EcoPatchStage::Pioneer;
    if (corpse_nutrients_[i] > 2.5) {
        next = EcoPatchStage::CorpseBloom;
    } else if (grazing_long_[i] > 2.5 &&
               (biomass < capacity * 0.35 || grazing_short_[i] > 3.0 || disturbance_[i] > 1.0)) {
        next = EcoPatchStage::DegradedOvergrazed;
    } else if (biomass < capacity * 0.08) {
        next = EcoPatchStage::Bare;
    } else if (biomass < capacity * 0.30) {
        next = EcoPatchStage::Pioneer;
    } else if (biomass < capacity * 0.65) {
        next = EcoPatchStage::GrassForb;
    } else if (grazing_short_[i] > 1.0 || disturbance_[i] > 1.0) {
        next = EcoPatchStage::ShrubDefended;
    } else {
        next = EcoPatchStage::MatureMixed;
    }
    if (stage_[i] != next) {
        stage_[i] = next;
        ++version_[i];
    }
}

void PatchResourceSystem::tick(SimulationContext& context) {
    auto* grid = context.world().eco_patch_grid();
    if (grid == nullptr || !grid->enabled()) {
        return;
    }
    grid->update_resources(context.effective_dt(), context.tick_count());
}

void PatchImpactResolveSystem::tick(SimulationContext& context) {
    auto* grid = context.world().eco_patch_grid();
    if (grid == nullptr || !grid->enabled()) {
        return;
    }
    grid->apply_queued_impacts();
}

}  // namespace evolution::sim
