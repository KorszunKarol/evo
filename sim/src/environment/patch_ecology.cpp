#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/plant_genetics.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/plant.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

#include "evolution/sim/simulation_context.h"
#include "evolution/sim/environment/plant_structure.h"
#include "evolution/sim/simulation_world.h"

namespace evolution::sim {

namespace {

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
    nutrient_fast_.assign(count, 0.0F);
    nutrient_slow_.assign(count, 0.0F);
    moisture_.assign(count, 0.0F);
    grazing_short_.assign(count, 0.0F);
    grazing_long_.assign(count, 0.0F);
    traffic_.assign(count, 0.0F);
    danger_.assign(count, 0.0F);
    corpse_nutrients_.assign(count, 0.0F);
    disturbance_.assign(count, 0.0F);
    for (std::size_t guild = 0; guild < kEcoPatchGuildCount; ++guild) {
        biomass_[guild].assign(count, 0.0);
    }
    for (auto& band : canopy_) band.assign(count, 0.0);
    food_field_.assign(count, 0.0);
    food_field_scratch_.assign(count, 0.0);
    food_field_prefix_.assign(
        static_cast<std::size_t>(std::max(width_, height_)) + 1U, 0.0);
    plant_count_.assign(count, 0U);
    consumer_demand_by_patch_.assign(count, 0.0);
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
    const bool all_guilds =
        plant_species_id == std::numeric_limits<std::uint8_t>::max();
    const std::uint8_t guild =
        all_guilds ? 0U : guild_for_species(plant_species_id);
    const double biomass = total_biomass(i);
    const double capacity = std::max(1.0, config_.carrying_capacity_per_patch);
    const double crowding = std::clamp(biomass / capacity, 0.0, 1.5);
    // Actual plants own edible energy. Patch policy only represents local
    // light/space competition; soil and water are read from their own fields.
    const double growth = std::clamp(1.0 - crowding, 0.0, 1.0);
    const double seeding = std::clamp(1.0 - crowding, 0.0, 1.0);
    return PatchGrowthFactors{
        .growth_multiplier = growth,
        .seeding_multiplier = seeding,
        .stage = config_.enable_succession_stage ? stage_[i] : EcoPatchStage::Pioneer,
        .total_biomass = biomass,
        .guild_biomass = all_guilds ? biomass : biomass_[guild][i],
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

double CanopyOpticalDepth::cover(double flattened_low_fraction) const noexcept {
    return 1.0 - std::exp(-((1.0 - flattened_low_fraction) * low + mid + upper));
}

CanopyOpticalDepth EcoPatchGrid::canopy_optical_depth(EcoPatchId patch_id) const noexcept {
    if (patch_id >= plant_count_.size()) return {};
    return {canopy_[0][patch_id], canopy_[1][patch_id], canopy_[2][patch_id]};
}

double EcoPatchGrid::canopy_cover(EcoPatchId patch_id) const noexcept {
    if (patch_id >= plant_count_.size()) return 0.0;
    return canopy_optical_depth(patch_id).cover();
}

double EcoPatchGrid::light_availability(const Vec3& position, double height,
                                       double own_leaf_area) const noexcept {
    if (!config_.enable_canopy_competition) return 1.0;
    const auto id = patch_at(position);
    if (id == kInvalidEcoPatchId) return 1.0;
    const int band = height < 0.5 ? 0 : (height < 1.2 ? 1 : 2);
    double optical_depth = 0.4 * std::max(0.0, canopy_[band][id] -
        own_leaf_area / (config_.cell_size * config_.cell_size));
    for (int upper = band + 1; upper < 3; ++upper) optical_depth += 1.4 * canopy_[upper][id];
    return std::exp(-optical_depth);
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
                    corpse_nutrients_[i] = clamp_float(
                        corpse_nutrients_[i] + std::max(0.0, amount),
                        0.0,
                        30.0);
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
    const double elapsed_dt = dt * static_cast<double>(
        std::max<std::uint32_t>(1, config_.update_interval_ticks));
    const double g_short_decay = config_.enable_recovery_lag ? decay_factor(elapsed_dt, config_.grazing_short_half_life_s) : 0.0;
    const double g_long_decay = config_.enable_recovery_lag ? decay_factor(elapsed_dt, config_.grazing_long_half_life_s) : 0.0;
    const double corpse_decay = decay_factor(elapsed_dt, config_.corpse_half_life_s);
    const double danger_decay = decay_factor(elapsed_dt, config_.danger_half_life_s);
    const double traffic_decay = decay_factor(elapsed_dt, config_.traffic_half_life_s);
    const double disturbance_decay = decay_factor(elapsed_dt, config_.disturbance_half_life_s);
    for (std::size_t i = 0; i < nutrient_fast_.size(); ++i) {
        grazing_short_[i] = clamp_float(grazing_short_[i] * g_short_decay, 0.0, 20.0);
        grazing_long_[i] = clamp_float(grazing_long_[i] * g_long_decay, 0.0, 20.0);
        corpse_nutrients_[i] = config_.enable_corpse_nutrients
                                   ? clamp_float(corpse_nutrients_[i] * corpse_decay, 0.0, 30.0)
                                   : 0.0F;
        danger_[i] = clamp_float(danger_[i] * danger_decay, 0.0, 25.0);
        traffic_[i] = clamp_float(traffic_[i] * traffic_decay, 0.0, 20.0);
        disturbance_[i] = clamp_float(disturbance_[i] * disturbance_decay, 0.0, 20.0);
        // Legacy telemetry channels are no longer material stocks. SoilVolume
        // and the water field are the sole nutrient and water authorities.
        nutrient_fast_[i] = 0.0F;
        nutrient_slow_[i] = 0.0F;
        moisture_[i] = 0.0F;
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
        row.plant_count = plant_count_[id];
        row.recent_food_gain = recent_food_gain_[id];
        row.recent_births = recent_births_[id];
        row.recent_deaths = recent_deaths_[id];
        row.version = version_[id];
        for (std::size_t guild = 0; guild < kEcoPatchGuildCount; ++guild) {
            row.biomass[guild] = biomass_[guild][id];
            row.seed_bank[guild] = 0.0;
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

void EcoPatchGrid::refresh_plant_aggregates(const entt::registry& registry,
                                            double sensory_support_radius,
                                            const PlantSpeciesRegistry* species_registry) {
    if (!enabled() || nutrient_fast_.empty()) {
        return;
    }
    for (auto& guild : biomass_) {
        std::fill(guild.begin(), guild.end(), 0.0);
    }
    for (auto& band : canopy_) std::fill(band.begin(), band.end(), 0.0);
    std::fill(plant_count_.begin(), plant_count_.end(), 0U);

    const auto plants = registry.view<const TransformComponent, const PlantComponent>();
    for (const entt::entity entity : plants) {
        const auto& plant = plants.get<const PlantComponent>(entity);
        if (!plant.alive || plant.energy <= 0.0) {
            continue;
        }
        const EcoPatchId patch_id =
            patch_at(plants.get<const TransformComponent>(entity).position);
        if (patch_id == kInvalidEcoPatchId) {
            continue;
        }
        biomass_[guild_for_species(plant.species_id)][patch_id] += plant.energy;
        ++plant_count_[patch_id];
        if (species_registry != nullptr) {
            const auto& form = species_registry->get(plant.species_id);
            const auto dimensions = plant_dimensions(plant, form, plant_ecology_traits(registry, entity, form).height);
            const int band = dimensions.height < 0.5 ? 0 : (dimensions.height < 1.2 ? 1 : 2);
            canopy_[band][patch_id] += dimensions.leaf_area / (config_.cell_size * config_.cell_size);
        }
    }

    const std::uint32_t kernel_radius = static_cast<std::uint32_t>(std::clamp(
        std::ceil(std::max(0.0, sensory_support_radius) /
                  (2.0 * std::max(1e-6, config_.cell_size))),
        1.0,
        static_cast<double>(std::max(width_, height_))));
    food_field_support_cells_ = 2U * kernel_radius;
    const std::uint32_t radius = kernel_radius;
    const double kernel_width = static_cast<double>(2U * radius + 1U);
    const double capacity = std::max(1.0, config_.carrying_capacity_per_patch);
    for (std::uint32_t z = 0; z < height_; ++z) {
        food_field_prefix_[0] = 0.0;
        for (std::uint32_t x = 0; x < width_; ++x) {
            food_field_prefix_[x + 1U] =
                food_field_prefix_[x] +
                std::clamp(total_biomass(index(x, z)) / capacity, 0.0, 1.0);
        }
        for (std::uint32_t x = 0; x < width_; ++x) {
            const std::uint32_t lo = x > radius ? x - radius : 0U;
            const std::uint32_t hi = std::min(width_ - 1U, x + radius);
            food_field_scratch_[index(x, z)] =
                (food_field_prefix_[hi + 1U] - food_field_prefix_[lo]) /
                kernel_width;
        }
    }
    for (std::uint32_t x = 0; x < width_; ++x) {
        food_field_prefix_[0] = 0.0;
        for (std::uint32_t z = 0; z < height_; ++z) {
            food_field_prefix_[z + 1U] =
                food_field_prefix_[z] + food_field_scratch_[index(x, z)];
        }
        for (std::uint32_t z = 0; z < height_; ++z) {
            const std::uint32_t lo = z > radius ? z - radius : 0U;
            const std::uint32_t hi = std::min(height_ - 1U, z + radius);
            food_field_[index(x, z)] =
                (food_field_prefix_[hi + 1U] - food_field_prefix_[lo]) /
                kernel_width;
        }
    }
    // A second separable box pass yields a compact triangular kernel. Unlike a
    // single box, its interior retains a directional slope toward biomass.
    for (std::uint32_t z = 0; z < height_; ++z) {
        food_field_prefix_[0] = 0.0;
        for (std::uint32_t x = 0; x < width_; ++x) {
            food_field_prefix_[x + 1U] =
                food_field_prefix_[x] + food_field_[index(x, z)];
        }
        for (std::uint32_t x = 0; x < width_; ++x) {
            const std::uint32_t lo = x > radius ? x - radius : 0U;
            const std::uint32_t hi = std::min(width_ - 1U, x + radius);
            food_field_scratch_[index(x, z)] =
                (food_field_prefix_[hi + 1U] - food_field_prefix_[lo]) /
                kernel_width;
        }
    }
    for (std::uint32_t x = 0; x < width_; ++x) {
        food_field_prefix_[0] = 0.0;
        for (std::uint32_t z = 0; z < height_; ++z) {
            food_field_prefix_[z + 1U] =
                food_field_prefix_[z] + food_field_scratch_[index(x, z)];
        }
        for (std::uint32_t z = 0; z < height_; ++z) {
            const std::uint32_t lo = z > radius ? z - radius : 0U;
            const std::uint32_t hi = std::min(height_ - 1U, z + radius);
            food_field_[index(x, z)] =
                (food_field_prefix_[hi + 1U] - food_field_prefix_[lo]) /
                kernel_width;
        }
    }

    for (std::size_t i = 0; i < nutrient_fast_.size(); ++i) {
        if (config_.enable_succession_stage) {
            classify_stage(i);
        }
    }
}

PatchFoodGradientSignal EcoPatchGrid::food_field_gradient(
    const Vec3& position) const noexcept {
    PatchFoodGradientSignal out{};
    const EcoPatchId center_id = patch_at(position);
    if (center_id == kInvalidEcoPatchId || food_field_.empty()) {
        return out;
    }
    const auto [cx, cz] = coords(center_id);
    const std::uint32_t x0 = cx > 0U ? cx - 1U : cx;
    const std::uint32_t x1 = std::min(width_ - 1U, cx + 1U);
    const std::uint32_t z0 = cz > 0U ? cz - 1U : cz;
    const std::uint32_t z1 = std::min(height_ - 1U, cz + 1U);
    const double gx = (food_field_[index(x1, cz)] -
                       food_field_[index(x0, cz)]) /
                      static_cast<double>(std::max(1U, x1 - x0));
    const double gz = (food_field_[index(cx, z1)] -
                       food_field_[index(cx, z0)]) /
                      static_cast<double>(std::max(1U, z1 - z0));
    const double gradient = std::sqrt(gx * gx + gz * gz);
    out.target_patch_id = center_id;
    out.local_opportunity = food_field_[center_id];
    out.target_opportunity = std::clamp(
        out.local_opportunity + gradient * food_field_support_cells_, 0.0, 1.0);
    out.improvement =
        std::max(0.0, out.target_opportunity - out.local_opportunity);
    out.strength = std::clamp(
        gradient * static_cast<double>(food_field_support_cells_), 0.0, 1.0);
    out.distance_norm = 1.0 - out.strength;
    if (gradient > 1e-12) {
        out.direction = Vec3{gx / gradient, 0.0, gz / gradient};
    }
    return out;
}

void EcoPatchGrid::begin_consumer_demand_window() noexcept {
    std::fill(consumer_demand_by_patch_.begin(),
              consumer_demand_by_patch_.end(),
              0.0);
}

void EcoPatchGrid::record_consumer_demand(const Vec3& position,
                                          double energy) noexcept {
    if (!std::isfinite(energy) || energy <= 0.0) {
        return;
    }
    const EcoPatchId patch_id = patch_at(position);
    if (patch_id == kInvalidEcoPatchId ||
        patch_id >= consumer_demand_by_patch_.size()) {
        return;
    }
    consumer_demand_by_patch_[patch_id] += energy;
}

double EcoPatchGrid::edible_biomass_local_demand_ratio(
    const entt::registry& registry) const noexcept {
    if (!enabled() || consumer_demand_by_patch_.empty()) {
        return 0.0;
    }

    double total_demand = 0.0;
    for (const double demand : consumer_demand_by_patch_) {
        total_demand += demand;
    }
    if (total_demand <= 0.0) {
        return 0.0;
    }

    double local_edible_biomass = 0.0;
    const auto plants =
        registry.view<const TransformComponent, const PlantComponent>();
    for (const entt::entity entity : plants) {
        const auto& plant = plants.get<const PlantComponent>(entity);
        if (!plant.alive || plant.energy <= 0.0) {
            continue;
        }
        const EcoPatchId patch_id = patch_at(
            plants.get<const TransformComponent>(entity).position);
        if (patch_id != kInvalidEcoPatchId &&
            patch_id < consumer_demand_by_patch_.size() &&
            consumer_demand_by_patch_[patch_id] > 0.0) {
            local_edible_biomass += plant.energy;
        }
    }
    return local_edible_biomass / total_demand;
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
    grid->refresh_plant_aggregates(context.registry(),
                                   context.world().forage_radius(), context.world().plant_species_registry());
}

void PatchImpactResolveSystem::tick(SimulationContext& context) {
    auto* grid = context.world().eco_patch_grid();
    if (grid == nullptr || !grid->enabled()) {
        return;
    }
    grid->apply_queued_impacts();
}

}  // namespace evolution::sim
