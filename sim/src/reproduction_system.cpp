#include "evolution/sim/reproduction_system.h"
#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/environment/plant_spatial_query.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/disease_system.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/optics.h"
#include "perception/raw_optics_geometry.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/hot/creature_frame_query.h"
#include "diagnostics/reproduction_diagnostics.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <span>

#include <entt/entt.hpp>
#include <flatbuffers/flatbuffers.h>
#include <spdlog/spdlog.h>

#include "genome_generated.h"
#include "evolution/genetics/derived_traits.h"
#include "evolution/genetics/trait_extraction.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

namespace {

constexpr double kOffspringInvestmentEfficiency = 1.00;
constexpr double kMaxReserveFractionOfMaxEnergy = 0.60;
constexpr double kMinOffspringStartEnergyFraction = 0.05;
constexpr double kMaxOffspringStartEnergyFraction = 1.00;
constexpr double kMaximumWaterLocomotionCostMultiplier = 1.35;
constexpr std::uint32_t kSexualFirstParentSeedTag = 0x53504131U;
constexpr std::uint32_t kSexualFirstSequenceSeedTag = 0x53535131U;
constexpr std::uint32_t kSexualSecondParentSeedTag = 0x53504132U;
constexpr std::uint32_t kSexualSecondSequenceSeedTag = 0x53535132U;
constexpr std::uint32_t kCrossoverSeedTag = 0x43524F53U;
constexpr std::uint32_t kMutationSeedTag = 0x4D555441U;

// Snapshot infection at conception: parents can die before the deferred birth commits.
[[nodiscard]] std::optional<InfectionComponent> BirthInfection(
    const entt::registry& registry, entt::entity parent) {
    const auto* disease = registry.ctx().find<DiseaseConfig>();
    if (disease != nullptr && disease->enabled) {
        if (const auto* infection = registry.try_get<InfectionComponent>(parent)) {
            return *infection;
        }
    }
    return std::nullopt;
}

void ApplyVerticalExposure(entt::registry& registry,
                           entt::entity child,
                           const std::optional<InfectionComponent>& infection,
                           std::uint64_t event_seed) {
    if (!infection) return;
    const auto* disease = registry.ctx().find<DiseaseConfig>();
    if (disease == nullptr || !disease->enabled) return;
    (void)expose_to_pathogen(registry, child, infection->strain,
                       disease->vertical_probability * infection->load,
                       event_seed);
}

struct ReproductionEnergyBudget {
    double offspring_investment_energy{0.0};
    double parent_share_energy{0.0};
    double parent_reserve_energy{0.0};
    double parent_required_energy{0.0};
};

struct FundedOffspringInvestment {
    double investment_energy{0.0};
    double contribution_a{0.0};
    double contribution_b{0.0};
};

struct ParentSeedState {
    EntityStableId identity{0};
    std::uint64_t sequence{0};
};

[[nodiscard]] EntityStableId StableParentIdentity(const entt::registry& registry,
                                                  entt::entity parent) noexcept {
    const auto* stable = registry.try_get<EntityStableIdComponent>(parent);
    if (stable != nullptr && stable->id != 0) {
        return stable->id;
    }
    return static_cast<EntityStableId>(entt::to_integral(parent));
}

[[nodiscard]] std::uint64_t MixSeedValue(std::uint64_t seed,
                                         std::uint64_t value,
                                         std::uint32_t tag) noexcept {
    return genetics::derive_seed(seed, value, tag, static_cast<std::uint32_t>(value >> 32U));
}

[[nodiscard]] std::uint64_t DeriveSexualEventSeed(const entt::registry& registry,
                                                  entt::entity parent_a,
                                                  const ReproductionComponent& reproduction_a,
                                                  entt::entity parent_b,
                                                  const ReproductionComponent& reproduction_b,
                                                  std::uint64_t global_seed) noexcept {
    ParentSeedState first{
        .identity = StableParentIdentity(registry, parent_a),
        .sequence = reproduction_a.successful_birth_sequence,
    };
    ParentSeedState second{
        .identity = StableParentIdentity(registry, parent_b),
        .sequence = reproduction_b.successful_birth_sequence,
    };
    if (second.identity < first.identity) {
        std::swap(first, second);
    }

    std::uint64_t event_seed =
        MixSeedValue(global_seed, first.identity, kSexualFirstParentSeedTag);
    event_seed = MixSeedValue(event_seed, first.sequence, kSexualFirstSequenceSeedTag);
    event_seed = MixSeedValue(event_seed, second.identity, kSexualSecondParentSeedTag);
    return MixSeedValue(event_seed, second.sequence, kSexualSecondSequenceSeedTag);
}

[[nodiscard]] double ComputeDensityPressure(entt::registry& registry,
                                            const CreaturePhaseQueries& queries,
                                            entt::entity entity,
                                            const ReproductionComponent& repro) {
    std::size_t local_count = 0;
    queries.for_each(registry.get<TransformComponent>(entity).position, entity, repro.density_query_radius,
        [&](std::size_t, entt::entity other, double) {
            // Reproduction commits can change energy before the next parent.
            if (registry.get<MetabolismComponent>(other).energy <= 0.0) return;
            ++local_count;
        });

    const double ideal = std::max(1.0, repro.ideal_local_density);
    return std::max(0.0, (static_cast<double>(local_count) / ideal) - 1.0);
}

[[nodiscard]] bool MeetsFeedingExperienceGate(entt::registry& registry,
                                              entt::entity entity,
                                              const ReproductionComponent& repro,
                                              std::uint32_t system_min_successful_feeds,
                                              std::uint32_t system_min_recent_successful_feeds,
                                              std::uint32_t system_feed_window_ticks,
                                              bool require_brain_attributed_feeds,
                                              std::uint64_t current_tick) {
    const std::uint32_t required = std::max(repro.min_successful_feeds, system_min_successful_feeds);
    const std::uint32_t recent_required =
        std::max(repro.min_recent_successful_feeds, system_min_recent_successful_feeds);
    const std::uint32_t window_ticks =
        repro.successful_feed_window_ticks != 0 ? repro.successful_feed_window_ticks : system_feed_window_ticks;
    if (required == 0 && (recent_required == 0 || window_ticks == 0)) {
        return true;
    }
    const auto* experience = registry.try_get<FeedingExperienceComponent>(entity);
    if (experience == nullptr) {
        return false;
    }
    const std::uint32_t lifetime_feeds = require_brain_attributed_feeds
                                             ? experience->brain_attributed_successful_feeds
                                             : experience->successful_feeds;
    if (lifetime_feeds < required) {
        return false;
    }
    if (recent_required == 0 || window_ticks == 0) {
        return true;
    }
    const std::uint32_t recent_feeds = require_brain_attributed_feeds
                                           ? experience->recent_brain_attributed_successful_feeds(
                                                 current_tick, window_ticks)
                                           : experience->recent_successful_feeds(current_tick,
                                                                                 window_ticks);
    return recent_feeds >= recent_required;
}

[[nodiscard]] std::uint32_t EffectiveFeedWindowTicks(
    const ReproductionComponent& reproduction,
    std::uint32_t system_feed_window_ticks) noexcept {
    return reproduction.successful_feed_window_ticks != 0
               ? reproduction.successful_feed_window_ticks
               : system_feed_window_ticks;
}

[[nodiscard]] double EnergyFraction(const MetabolismComponent* metabolism) noexcept {
    if (metabolism == nullptr || metabolism->max_energy <= 0.0) {
        return 0.0;
    }
    return std::clamp(metabolism->energy / metabolism->max_energy, 0.0, 1.0);
}

[[nodiscard]] double HungerFraction(const MetabolismComponent* metabolism) noexcept {
    return 1.0 - EnergyFraction(metabolism);
}

[[nodiscard]] double BrainAttributedFeedFraction(const FeedingExperienceComponent* experience) noexcept {
    if (experience == nullptr || experience->successful_feeds == 0) {
        return 0.0;
    }
    return static_cast<double>(experience->brain_attributed_successful_feeds) /
           static_cast<double>(experience->successful_feeds);
}

[[nodiscard]] std::uint32_t SuccessfulFeedCount(const FeedingExperienceComponent* experience) noexcept {
    return experience != nullptr ? experience->successful_feeds : 0U;
}

[[nodiscard]] double JuvenileEnergyScale(const evolution::genome::GenomeT& genome) noexcept {
    if (genome.life_stages.empty() || genome.life_stages.front() == nullptr) {
        return 1.0;
    }
    return std::clamp(static_cast<double>(genome.life_stages.front()->energy_scale), 0.05, 4.0);
}

[[nodiscard]] double EstimateJuvenileMaxEnergy(const evolution::genome::GenomeT& genome) noexcept {
    if (genome.biomechanics && genome.biomechanics->shares.size() == biomechanics_v2::tissues) {
        return std::max(0.01, genome.biomechanics->adult_kg *
            genome.biomechanics->shares[biomechanics_v2::reserve] * 600.0 * JuvenileEnergyScale(genome));
    }
    const auto traits = genetics::ComputeDerivedTraits(genome);
    return std::max(50.0, traits.mass * 140.0) * JuvenileEnergyScale(genome);
}

[[nodiscard]] double JuvenileEnergyScale(const evolution::genome::Genome& genome) noexcept {
    const auto* stages = genome.life_stages();
    if (stages == nullptr || stages->size() == 0 || stages->Get(0) == nullptr) {
        return 1.0;
    }
    return std::clamp(static_cast<double>(stages->Get(0)->energy_scale()), 0.05, 4.0);
}

[[nodiscard]] double EstimateJuvenileMaxEnergy(const evolution::genome::Genome& genome) noexcept {
    if (const auto* genes = genome.biomechanics(); genes != nullptr && genes->shares() != nullptr &&
        genes->shares()->size() == biomechanics_v2::tissues) {
        return std::max(0.01, genes->adult_kg() *
            genes->shares()->Get(biomechanics_v2::reserve) * 600.0 * JuvenileEnergyScale(genome));
    }
    const double mass = genome.cached() != nullptr
                            ? static_cast<double>(genome.cached()->mass())
                            : genetics::ComputeDerivedTraits(genome).mass;
    return std::max(50.0, mass * 140.0) * JuvenileEnergyScale(genome);
}

[[nodiscard]] double ParentSurvivalReserveEnergy(
    const entt::registry& registry,
    entt::entity parent,
    const ReproductionComponent& reproduction,
    const MetabolismComponent& metabolism,
    std::uint32_t system_feed_window_ticks,
    double fixed_dt) noexcept {
    const bool heritable_horizon = reproduction.reserve_horizon_s >= 0.0;
    const double feed_horizon_s =
        static_cast<double>(EffectiveFeedWindowTicks(reproduction, system_feed_window_ticks)) *
        std::max(0.0, fixed_dt);
    const double survival_horizon_s =
        heritable_horizon ? reproduction.reserve_horizon_s
                          : std::max(std::max(0.0, reproduction.cooldown), feed_horizon_s);

    double locomotion_cost_rate = 0.0;
    if (const auto* body = registry.try_get<BiomechanicsV2>(parent)) {
        locomotion_cost_rate = body->shape.power / (biomechanics_v2::efficiency * 1000.0);
    } else if (const auto* locomotion = registry.try_get<LocomotionTraitsComponent>(parent)) {
        const double maximum_effort =
            std::max(std::max(0.0, locomotion->acceleration),
                     std::max(0.0, locomotion->braking));
        const double efficiency =
            std::clamp(locomotion->movement_efficiency, 0.25, 2.0);
        locomotion_cost_rate = maximum_effort *
                               kLocomotionEnergyPerEffortSecond *
                               kMaximumWaterLocomotionCostMultiplier / efficiency;
    }
    const double computed = survival_horizon_s *
           (std::max(0.0, metabolism.basal_rate) + locomotion_cost_rate);
    if (heritable_horizon) {
        // Breeding needs the reserve plus a parent share of about 0.2 Cmax; a reserve above 0.6 Cmax
        // would put that past 0.8 Cmax, where an animal practically never breeds.
        return std::min(computed, kMaxReserveFractionOfMaxEnergy * std::max(0.0, metabolism.max_energy));
    }
    // Preserve the genome's explicit energy gate as the upper bound for protected reserve.
    // This keeps reserve protection proportional to the declared reproductive contract.
    return std::min(computed, std::max(0.0, reproduction.energy_threshold));
}

[[nodiscard]] double OffspringStartEnergyFraction(const EvolutionTuning* tuning, bool asexual) noexcept {
    const double fraction =
        tuning != nullptr
            ? (asexual ? tuning->asexual_offspring_start_energy_fraction
                       : tuning->sexual_offspring_start_energy_fraction)
            : (asexual ? 0.40 : 0.45);
    return std::clamp(fraction, kMinOffspringStartEnergyFraction, kMaxOffspringStartEnergyFraction);
}

[[nodiscard]] double OffspringTargetEnergy(const EvolutionTuning* tuning,
                                           bool asexual,
                                           double child_max_energy) noexcept {
    return std::max(0.0, child_max_energy) * OffspringStartEnergyFraction(tuning, asexual);
}

[[nodiscard]] ReproductionEnergyBudget MakeReproductionEnergyBudget(
    const EvolutionTuning* tuning,
    bool asexual,
    double child_max_energy,
    double parent_reserve_energy,
    double parent_share_fraction = 1.0) noexcept {
    double offspring_investment_energy =
        OffspringTargetEnergy(tuning, asexual, child_max_energy) /
        std::max(0.05, kOffspringInvestmentEfficiency);
    const double parent_share_energy =
        std::max(0.0, offspring_investment_energy) *
        std::clamp(parent_share_fraction, 0.0, 1.0);
    return ReproductionEnergyBudget{
        .offspring_investment_energy = offspring_investment_energy,
        .parent_share_energy = parent_share_energy,
        .parent_reserve_energy = parent_reserve_energy,
        .parent_required_energy = parent_reserve_energy,
    };
}

[[nodiscard]] double AvailableReproductiveEnergy(
    const MetabolismComponent& metabolism,
    double protected_reserve) noexcept {
    return std::max(0.0, metabolism.energy - std::max(0.0, protected_reserve));
}

[[nodiscard]] FundedOffspringInvestment FundFromParentalEnergy(
    double target_energy,
    double available_a,
    double available_b) noexcept {
    const double target = std::max(0.0, target_energy);
    const double capacity_a = std::max(0.0, available_a);
    const double capacity_b = std::max(0.0, available_b);
    // Fund sexual offspring from both parents when possible. A sequential
    // greedy debit lets the first parent pay the entire investment and makes
    // contribution symmetry depend on entity ordering.
    const double total_capacity = capacity_a + capacity_b;
    const double funded = std::min(target, total_capacity);
    const double nominal_share = funded * 0.5;
    double contribution_a = std::min(capacity_a, nominal_share);
    double contribution_b = std::min(capacity_b, nominal_share);
    double remainder = funded - contribution_a - contribution_b;
    if (remainder > 0.0) {
        const double extra_a = std::min(remainder, capacity_a - contribution_a);
        contribution_a += extra_a;
        remainder -= extra_a;
        contribution_b += std::min(remainder, capacity_b - contribution_b);
    }
    return FundedOffspringInvestment{
        .investment_energy = contribution_a + contribution_b,
        .contribution_a = contribution_a,
        .contribution_b = contribution_b,
    };
}


[[nodiscard]] double NearestPlantDistance(entt::registry& registry,
                                          const SimulationWorld* world,
                                          const Vec3& position) {
    const auto* plant_index = world != nullptr ? world->plant_spatial_index() : nullptr;
    if (plant_index == nullptr) {
        return -1.0;
    }
    double nearest_dist_sq = std::numeric_limits<double>::infinity();
    plant_index->for_each_in_radius(registry, position, 256.0, [&](entt::entity plant_entity, double dist_sq) {
        const auto* plant = registry.try_get<PlantComponent>(plant_entity);
        if (plant != nullptr && plant->alive && plant->energy > 0.0) {
            nearest_dist_sq = std::min(nearest_dist_sq, dist_sq);
        }
    });
    return std::isfinite(nearest_dist_sq) ? std::sqrt(std::max(0.0, nearest_dist_sq)) : -1.0;
}

void FillColdStartDiagnostics(entt::registry& registry,
                              entt::entity child_entity,
                              entt::entity parent_entity,
                              SimulationWorld* world,
                              PatchLifeHistoryComponent& life_history) {
    const auto* child_metabolism = registry.try_get<MetabolismComponent>(child_entity);
    life_history.spawn_energy_fraction = EnergyFraction(child_metabolism);
    life_history.child_start_energy_fraction = life_history.spawn_energy_fraction;
    life_history.spawn_hunger = HungerFraction(child_metabolism);
    life_history.child_max_energy = child_metabolism != nullptr ? child_metabolism->max_energy : 0.0;
    if (const auto* transform = registry.try_get<TransformComponent>(child_entity)) {
        life_history.birth_nearest_plant_distance = NearestPlantDistance(registry, world, transform->position);
    }
    if (const auto* parent_experience =
            registry.try_get<FeedingExperienceComponent>(parent_entity)) {
        life_history.parent_lifetime_feed_count = parent_experience->successful_feeds;
        life_history.parent_brain_attributed_feed_fraction =
            BrainAttributedFeedFraction(parent_experience);
    }
}

void EmitOffspringColdStart(TelemetrySystem* telemetry,
                            double sim_time,
                            entt::registry& registry,
                            entt::entity child_entity,
                            genetics::GenomeId child_id,
                            SpeciesId species_id,
                            const PatchLifeHistoryComponent& life_history,
                            LineageId child_lineage,
                            LineageId founder_lineage,
                            std::uint32_t generation) {
    if (telemetry == nullptr) {
        return;
    }
    telemetry->emit_offspring_cold_start(
        sim_time,
        OffspringColdStartEventData{
            .entity_id = static_cast<std::uint32_t>(child_entity),
            .genome_id = child_id,
            .species_id = species_id,
            .lineage_id = child_lineage,
            .founder_lineage = founder_lineage,
            .generation = generation,
            .birth_patch_id = life_history.birth_patch_id,
            .birth_patch_stage = life_history.birth_patch_stage,
            .birth_patch_food_density = life_history.birth_patch_food_density,
            .birth_patch_grazing = life_history.birth_patch_grazing,
            .birth_patch_danger = life_history.birth_patch_danger,
            .offspring_investment_energy = life_history.offspring_investment_energy,
            .spawn_energy_fraction = life_history.spawn_energy_fraction,
            .spawn_hunger = life_history.spawn_hunger,
            .child_max_energy = life_history.child_max_energy,
            .child_start_energy_fraction = life_history.child_start_energy_fraction,
            .parent_energy_before = life_history.parent_energy_before,
            .parent_energy_after = life_history.parent_energy_after,
            .parent_successful_feeds = life_history.parent_successful_feeds,
            .effective_reproduction_threshold = life_history.effective_reproduction_threshold,
            .nearest_reachable_plant_distance = life_history.birth_nearest_plant_distance,
            .parent_lifetime_feed_count = life_history.parent_lifetime_feed_count,
            .parent_brain_attributed_feed_fraction =
                life_history.parent_brain_attributed_feed_fraction,
        });
}

}  // namespace

ReproductionSystem::ReproductionSystem(genetics::GenomeStorage& storage,
                                       const genetics::ReproConfig& config,
                                       std::uint64_t global_seed) noexcept
    : storage_(storage)
    , config_(config)
    , global_seed_(global_seed) {}

namespace {
diagnostics::ReproSectionTimes g_repro_times;
using diagnostics::MsSince;
}  // namespace

void ReproductionSystem::tick(SimulationContext& context) {
    auto tsec = std::chrono::steady_clock::now();
    auto& registry = context.registry();
    const double dt = context.fixed_dt();
    auto& world = context.world();
    const auto* creature_index = world.creature_spatial_index();
    const auto* population_monitor = world.population_monitor();
    auto* counters = world.population_event_counters();
    const auto* tuning = world.evolution_tuning();
    // A cached child energy stays valid until the pair breeds (genome ids hash content; the key
    // holds both birth sequences), so entries only age out. Rotating every tick dropped the entry
    // of any pair that left mate range for one tick: 4.3x more child genomes built (seed 12,
    // 10 min: 21141 vs 4921; never rotating: 4842), with identical outcomes.
    constexpr std::uint64_t kChildCacheRetentionTicks = 600;
    if (context.tick_count() >= child_cache_rotate_tick_) {
        child_energy_previous_ = std::move(child_energy_current_);
        child_energy_current_.clear();
        child_cache_rotate_tick_ = context.tick_count() + kChildCacheRetentionTicks;
    }

    auto view = registry.view<ReproductionComponent,
                              GenomeHandleComponent,
                              MetabolismComponent,
                              TransformComponent>();

    std::uint64_t energy_ok_count = 0;
    std::uint64_t timer_ok_count = 0;
    std::uint64_t ready_count = 0;
    std::uint64_t attempt_count = 0;
    std::uint64_t success_count = 0;
    std::uint64_t blocked_density_count = 0;
    std::uint64_t blocked_mate_count = 0;
    std::uint64_t blocked_energy_count = 0;
    std::uint64_t blocked_feeding_count = 0;

    // Capture current positions after motor/metabolism while preserving the
    // published cell membership. Readiness and energy stay live during commits.
    creature_queries_.refresh(registry, creature_index, world.creature_frame_table());
    g_repro_times.refresh += MsSince(tsec); tsec = std::chrono::steady_clock::now();

    const bool log_states = state_log_interval_s_ > 0.0;
    std::array<std::size_t, 2> funded_count{};
    const auto diet_of = [&](entt::entity e) -> std::size_t {
        return registry.all_of<CarnivoreTag>(e) ? 1U : 0U;
    };

    // Collect eligible parents
    for (auto entity : view) {
        auto& readiness = registry.get_or_emplace<ReproductionReadinessComponent>(entity);
        readiness = ReproductionReadinessComponent{.evaluation_tick = context.tick_count()};

        const auto* lifecycle = registry.try_get<LifecycleComponent>(entity);
        readiness.lifecycle_allowed =
            lifecycle == nullptr || lifecycle->reproduction_allowed;
        if (!readiness.lifecycle_allowed) {
            if (log_states) breed_log_.juvenile_s[diet_of(entity)] += dt;
            continue;
        }
        auto& repro = view.get<ReproductionComponent>(entity);
        auto& metabolism = view.get<MetabolismComponent>(entity);

        repro.timer = std::max(0.0, repro.timer - dt);
        readiness.timer_ready = repro.timer <= 0.0;

        if (density_gate_enabled_ && population_monitor != nullptr && population_monitor->config.max_carry_capacity > 0) {
            const double count = static_cast<double>(population_monitor->latest.creature_count);
            const double carrying =
                static_cast<double>(std::max(population_monitor->config.max_carry_capacity,
                                             population_monitor->config.target_cap + 1));
            if (count >= carrying) {
                ++blocked_density_count;
                continue;
            }
        }

        const double density_pressure = density_gate_enabled_
                                            ? ComputeDensityPressure(registry, creature_queries_, entity, repro)
                                            : 0.0;
        readiness.density_allowed = density_pressure < repro.critical_density_pressure;
        if (!readiness.density_allowed) {
            ++blocked_density_count;
            continue;
        }
        const auto& handle = view.get<GenomeHandleComponent>(entity);
        const auto* parent_genome = storage_.get(handle.id);
        if (parent_genome == nullptr) {
            continue;
        }
        const double estimated_child_max_energy =
            EstimateJuvenileMaxEnergy(*parent_genome);
        const double protected_reserve = ParentSurvivalReserveEnergy(
            registry,
            entity,
            repro,
            metabolism,
            successful_feed_window_ticks_,
            dt);
        const ReproductionEnergyBudget sexual_budget =
            MakeReproductionEnergyBudget(tuning,
                                         false,
                                         estimated_child_max_energy,
                                         protected_reserve,
                                         0.5);
        const double minimum_investment = sexual_budget.parent_share_energy;
        const double available_investment =
            AvailableReproductiveEnergy(metabolism, protected_reserve);
        const bool has_energy = available_investment + 1e-9 >= minimum_investment;
        const bool has_feeding_experience =
            MeetsFeedingExperienceGate(registry,
                                       entity,
                                       repro,
                                       min_successful_feeds_,
                                       min_recent_successful_feeds_,
                                       successful_feed_window_ticks_,
                                       require_brain_attributed_feeds_,
                                       context.tick_count());
        readiness.required_energy = protected_reserve + minimum_investment;
        readiness.available_energy = std::max(0.0, metabolism.energy);
        readiness.energy_ready = has_energy;
        readiness.feeding_ready = has_feeding_experience;
        readiness.mate_signal_ready = readiness.timer_ready && readiness.feeding_ready;
        readiness.ready = readiness.mate_signal_ready && readiness.energy_ready;

        timer_ok_count += readiness.timer_ready ? 1U : 0U;
        energy_ok_count += has_energy ? 1U : 0U;
        if (!has_energy) {
            ++blocked_energy_count;
        }
        if (readiness.timer_ready && has_energy && !has_feeding_experience) {
            ++blocked_feeding_count;
        }
        if (readiness.ready) {
            ++ready_count;
        }
        if (log_states) {
            const std::size_t diet = diet_of(entity);
            if (!readiness.timer_ready) breed_log_.seconds[diet][BreedStateLog::kCooldown] += dt;
            else if (!readiness.feeding_ready) breed_log_.seconds[diet][BreedStateLog::kFeedGate] += dt;
            else if (!readiness.energy_ready) {
                breed_log_.seconds[diet][BreedStateLog::kUnfunded] += dt;
                if (readiness.required_energy > metabolism.max_energy) breed_log_.unreachable_s[diet] += dt;
            }
            else ++funded_count[diet];  // classified when it seeks a mate below
        }
    }


    g_repro_times.readiness += MsSince(tsec); tsec = std::chrono::steady_clock::now();
    // Optical courtship: two ready, courting animals in close display range see each other for
    // four ticks; each accepts or rejects the other's coat.
    {
        auto presentation = registry.view<RawOpticsComponent, TransformComponent>();
        const auto tick = context.tick_count();
        const auto courting = [&](entt::entity entity) {
            const auto* readiness = registry.try_get<ReproductionReadinessComponent>(entity);
            const auto* decision = context.decisions().try_get(entity);
            const auto* health = registry.try_get<HealthComponent>(entity);
            return readiness != nullptr && readiness->ready && readiness->evaluation_tick == tick &&
                   (health == nullptr || health->health > 0.0) &&
                   decision != nullptr && decision->courtship;
        };

        for (auto entity : presentation) {
            auto& optics = presentation.get<RawOpticsComponent>(entity);
            entt::entity nearest = entt::null;
            double nearest_sq = std::numeric_limits<double>::infinity();
            if (courting(entity)) {
                const auto& position = presentation.get<TransformComponent>(entity).position;
                const double radius = optical_body_radius(registry, entity);
                const double entity_mate_r = registry.get<ReproductionComponent>(entity).mate_radius;
                const auto consider = [&](entt::entity other, double squared) {
                    if (other == entity || !presentation.contains(other) || !courting(other)) return;
                    const double other_radius = optical_body_radius(registry, other);
                    const double other_mate_r = registry.get<ReproductionComponent>(other).mate_radius;
                    // Optical courtship is a close-range visual display, not sphere-collider penetration:
                    // physics separates spheres to r1+r2, so requiring squared <= (r1+r2)^2 resets
                    // 4-tick courtship on collision resolution. Cap at 1.5 m while keeping LOS occlusion.
                    const double touch = std::max(
                        radius + other_radius,
                        std::min({entity_mate_r, other_mate_r, 3.0}));
                    if (squared > touch * touch || squared > nearest_sq ||
                        (squared == nearest_sq && entt::to_integral(other) >= entt::to_integral(nearest))) return;
                    const auto& recipient = presentation.get<TransformComponent>(other).position;
                    if (!optical_contact_visible(world.terrain(), position, recipient)) return;
                    nearest = other;
                    nearest_sq = squared;
                };
                if (creature_index != nullptr) {
                    creature_queries_.for_each(position, entity, std::max(radius + 2.0, 3.5),
                        [&](std::size_t, entt::entity other, double squared) { consider(other, squared); });
                } else {
                    for (auto other : presentation) {
                        const auto delta = presentation.get<TransformComponent>(other).position - position;
                        consider(other, delta.x * delta.x + delta.z * delta.z);
                    }
                }
            }
            if (nearest == entt::null || optics.partner != nearest || optics.last_presentation_frame + 1 != tick) {
                optics.courtship.reset();
            }
            optics.partner = nearest;
        }

        for (auto entity : presentation) {
            auto& optics = presentation.get<RawOpticsComponent>(entity);
            if (optics.partner == entt::null) continue;
            const auto other = optics.partner;
            auto& partner = presentation.get<RawOpticsComponent>(other);
            if (partner.partner != entity) {
                optics.courtship.reset();
                continue;
            }
            if (entt::to_integral(entity) > entt::to_integral(other)) continue;
            if (!courting(entity) || !courting(other)) continue;
            optics.courtship.sample(expose_contact(optics.genome, partner.genome,
                optical_tickets(optics.ticket_seed, tick, kMaxOpticalRays + 1)));
            partner.courtship.sample(expose_contact(partner.genome, optics.genome,
                optical_tickets(partner.ticket_seed, tick, kMaxOpticalRays + 1)));
            optics.last_presentation_frame = partner.last_presentation_frame = tick;
            if (!optics.courtship.complete() || !partner.courtship.complete()) continue;
            const bool accepts = optics.courtship.accepts() && partner.courtship.accepts();
            optics.courtship.reset();
            partner.courtship.reset();
            if (!accepts) continue;
            ++attempt_count;
            switch (AttemptReproduction(context, entity, other, 0, context.simulation_time())) {
                case ReproductionAttemptResult::Success: ++success_count; break;
                case ReproductionAttemptResult::BlockedEnergy: ++blocked_energy_count; break;
                case ReproductionAttemptResult::Failed: ++blocked_mate_count; break;
            }
        }
    }

    g_repro_times.parents += MsSince(tsec); tsec = std::chrono::steady_clock::now();
    if (log_states) {
        // Funded parents never classified above bred this tick as someone else's partner.
        for (std::size_t diet = 0; diet < 2; ++diet) {
            breed_log_.seconds[diet][BreedStateLog::kFundedBred] +=
                static_cast<double>(funded_count[diet]) * dt;
        }
        if (context.simulation_time() + 1e-9 >= next_state_log_s_) {
            diagnostics::LogBreedStates(registry, context, breed_log_);
            next_state_log_s_ = context.simulation_time() + state_log_interval_s_;
        }
    }

    if (counters != nullptr) {
        counters->reproduction_energy_ok_total += energy_ok_count;
        counters->reproduction_timer_ok_total += timer_ok_count;
        counters->reproduction_ready_total += ready_count;
        counters->reproduction_attempts_total += attempt_count;
        counters->reproduction_successes_total += success_count;
        counters->reproduction_blocked_density_total += blocked_density_count;
        counters->reproduction_blocked_mate_total += blocked_mate_count;
        counters->reproduction_blocked_energy_total += blocked_energy_count;
        counters->reproduction_blocked_feeding_total += blocked_feeding_count;
    }
    g_repro_times.rest += MsSince(tsec);
    diagnostics::LogReproTimingIfDue(context, g_repro_times, ready_count);
}

std::size_t ReproductionSystem::ChildEnergyKeyHash::operator()(const ChildEnergyKey& key) const noexcept {
    const std::uint64_t hash = genetics::derive_seed(
        key.event_seed, key.genome_a, 0, 0);
    return static_cast<std::size_t>(genetics::derive_seed(hash, key.genome_b, 0, 0));
}

const double* ReproductionSystem::FindCachedChildEnergy(const ChildEnergyKey& key) const {
    if (const auto current = child_energy_current_.find(key); current != child_energy_current_.end()) {
        return &current->second;
    }
    const auto previous = child_energy_previous_.find(key);
    if (previous == child_energy_previous_.end()) {
        return nullptr;
    }
    return &child_energy_current_.emplace(key, previous->second).first->second;
}

ReproductionSystem::ReproductionAttemptResult ReproductionSystem::AttemptReproduction(
    SimulationContext& context,
    entt::entity parent_a,
    entt::entity parent_b,
    std::uint64_t /*seed*/,
    double sim_time) const {
    ++g_repro_times.attempts;

    auto& registry = context.registry();

    auto view = registry.view<ReproductionComponent,
                              GenomeHandleComponent,
                              MetabolismComponent,
                              TransformComponent>();
    const auto* readiness_a = registry.try_get<ReproductionReadinessComponent>(parent_a);
    const auto* readiness_b = registry.try_get<ReproductionReadinessComponent>(parent_b);
    if (readiness_a == nullptr || readiness_b == nullptr ||
        readiness_a->evaluation_tick != context.tick_count() ||
        readiness_b->evaluation_tick != context.tick_count() ||
        !readiness_a->mate_signal_ready || !readiness_b->mate_signal_ready) {
        return ReproductionAttemptResult::Failed;
    }

    const auto& handle_a = view.get<GenomeHandleComponent>(parent_a);
    const auto& handle_b = view.get<GenomeHandleComponent>(parent_b);
    const auto& transform_a = view.get<TransformComponent>(parent_a);
    auto& repro_a = view.get<ReproductionComponent>(parent_a);
    auto& repro_b = view.get<ReproductionComponent>(parent_b);

    const auto* genome_a = storage_.get(handle_a.id);
    const auto* genome_b = storage_.get(handle_b.id);

    if (genome_a == nullptr || genome_b == nullptr) {
        return ReproductionAttemptResult::Failed;
    }

    const std::uint64_t event_seed =
        DeriveSexualEventSeed(registry, parent_a, repro_a, parent_b, repro_b, global_seed_);
    const ChildEnergyKey child_key{
        .genome_a = handle_a.id,
        .genome_b = handle_b.id,
        .event_seed = event_seed,
    };

    const Vec3 midpoint = (transform_a.position + view.get<TransformComponent>(parent_b).position) * 0.5;
    auto& metabolism_a = view.get<MetabolismComponent>(parent_a);
    auto& metabolism_b = view.get<MetabolismComponent>(parent_b);
    const auto* tuning = context.world().evolution_tuning();
    const double parent_a_energy_before = metabolism_a.energy;
    const double parent_b_energy_before = metabolism_b.energy;
    const double reserve_a = ParentSurvivalReserveEnergy(
        registry,
        parent_a,
        repro_a,
        metabolism_a,
        successful_feed_window_ticks_,
        context.fixed_dt());
    const double reserve_b = ParentSurvivalReserveEnergy(
        registry,
        parent_b,
        repro_b,
        metabolism_b,
        successful_feed_window_ticks_,
        context.fixed_dt());
    // A pair blocked on energy retries every tick and would rebuild the same
    // child each time; its cached energy need decides the block without it.
    // The clone control's child is also a pure function of the key (a seeded coin picks the parent).
    if (const double* cached = FindCachedChildEnergy(child_key)) {
        const double target = MakeReproductionEnergyBudget(tuning, false, *cached, reserve_a, 0.5)
                                  .offspring_investment_energy;
        const FundedOffspringInvestment funded =
            FundFromParentalEnergy(target,
                                   AvailableReproductiveEnergy(metabolism_a, reserve_a),
                                   AvailableReproductiveEnergy(metabolism_b, reserve_b));
        if (funded.investment_energy + 1e-9 < target) {
            return ReproductionAttemptResult::BlockedEnergy;
        }
    }

    ++g_repro_times.builds;
    std::unique_ptr<evolution::genome::GenomeT> genome_a_obj(genome_a->UnPack());
    std::unique_ptr<evolution::genome::GenomeT> genome_b_obj(genome_b->UnPack());
    if (const auto* disease = registry.ctx().find<DiseaseConfig>();
        disease != nullptr && disease->enabled) {
        genetics::EnsureImmunityGenes(*genome_a_obj);
        genetics::EnsureImmunityGenes(*genome_b_obj);
    }
    evolution::genome::GenomeT child_genome;

    if (freeze_evolution_) {
        // Exact-clone control: a seeded coin picks which parent is cloned.
        const bool choose_a = (genetics::derive_seed(event_seed, 0, kCrossoverSeedTag, 1) & 1U) == 0U;
        child_genome = choose_a ? std::move(*genome_a_obj) : std::move(*genome_b_obj);
    } else {
        const std::uint64_t crossover_seed =
            genetics::derive_seed(event_seed, 0, kCrossoverSeedTag, 0);
        const std::uint64_t mutation_seed =
            genetics::derive_seed(event_seed, 0, kMutationSeedTag, 0);

        auto offspring = genetics::crossover(*genome_a_obj, *genome_b_obj, config_, crossover_seed);
        child_genome = genetics::mutate(std::move(offspring), config_, mutation_seed);
    }

    const double child_max_energy_estimate = EstimateJuvenileMaxEnergy(child_genome);
    const ReproductionEnergyBudget budget_a =
        MakeReproductionEnergyBudget(tuning,
                                     false,
                                     child_max_energy_estimate,
                                     reserve_a,
                                     0.5);
    const ReproductionEnergyBudget budget_b =
        MakeReproductionEnergyBudget(tuning,
                                     false,
                                     child_max_energy_estimate,
                                     reserve_b,
                                     0.5);
    const double target_investment_energy = budget_a.offspring_investment_energy;
    const FundedOffspringInvestment funded = FundFromParentalEnergy(
        target_investment_energy,
        AvailableReproductiveEnergy(metabolism_a, budget_a.parent_reserve_energy),
        AvailableReproductiveEnergy(metabolism_b, budget_b.parent_reserve_energy));
    const double offspring_investment_energy = funded.investment_energy;
    if (offspring_investment_energy + 1e-9 < target_investment_energy) {
        child_energy_current_.insert_or_assign(child_key, child_max_energy_estimate);
        return ReproductionAttemptResult::BlockedEnergy;
    }
    const double effective_reproduction_threshold =
        std::max(budget_a.parent_required_energy, budget_b.parent_required_energy) +
        offspring_investment_energy;
    const double parent_a_energy_after =
        parent_a_energy_before - funded.contribution_a;
    const double parent_b_energy_after =
        parent_b_energy_before - funded.contribution_b;
    const auto* parent_a_experience = registry.try_get<FeedingExperienceComponent>(parent_a);
    const auto* parent_b_experience = registry.try_get<FeedingExperienceComponent>(parent_b);
    const std::uint32_t parent_successful_feeds =
        SuccessfulFeedCount(parent_a_experience) +
        SuccessfulFeedCount(parent_b_experience);
    const genetics::GenomeId child_id = storage_.insert(std::move(child_genome));

    auto& repro_a_mut = view.get<ReproductionComponent>(parent_a);
    auto& repro_b_mut = view.get<ReproductionComponent>(parent_b);
    repro_a_mut.timer = repro_a_mut.cooldown;
    repro_b_mut.timer = repro_b_mut.cooldown;
    if (auto* readiness = registry.try_get<ReproductionReadinessComponent>(parent_a)) {
        readiness->ready = false;
        readiness->timer_ready = false;
        readiness->mate_signal_ready = false;
    }
    if (auto* readiness = registry.try_get<ReproductionReadinessComponent>(parent_b)) {
        readiness->ready = false;
        readiness->timer_ready = false;
        readiness->mate_signal_ready = false;
    }

    // Increment offspring count for parents
    if (auto* fitness_a = registry.try_get<FitnessComponent>(parent_a)) {
        fitness_a->offspring_count++;
    }
    if (auto* fitness_b = registry.try_get<FitnessComponent>(parent_b)) {
        fitness_b->offspring_count++;
    }
    std::vector<float> traits_vec;
    if (const auto* genome_ptr = storage_.get(child_id)) {
        const auto traits = genetics::ExtractTraitVector(*genome_ptr);
        traits_vec.assign(traits.begin(), traits.end());
    }

    context.commands().queue_creature_spawn(
        [this,
         child_id,
         midpoint,
         sim_time,
         tick = context.tick_count(),
         parent_a,
         parent_b,
         birth_infection_a = BirthInfection(registry, parent_a),
         birth_infection_b = BirthInfection(registry, parent_b),
         disease_seed_a = genetics::derive_seed(event_seed, 0, 0x56455254U, 1),
         disease_seed_b = genetics::derive_seed(event_seed, 0, 0x56455254U, 2),
         v2_contribution_a = funded.contribution_a,
         v2_contribution_b = funded.contribution_b,
         parent_a_position = transform_a.position,
         parent_b_position = view.get<TransformComponent>(parent_b).position,
         offspring_investment_energy,
         parent_energy_before = parent_a_energy_before + parent_b_energy_before,
         parent_energy_after = parent_a_energy_after + parent_b_energy_after,
         parent_successful_feeds,
         effective_reproduction_threshold,
         parent_a_genome = handle_a.id,
         parent_b_genome = handle_b.id,
         parent_lineage_a = registry.try_get<LineageComponent>(parent_a) != nullptr
                                ? registry.get<LineageComponent>(parent_a).lineage_id
                                : LineageId{0},
         parent_lineage_b = registry.try_get<LineageComponent>(parent_b) != nullptr
                                ? registry.get<LineageComponent>(parent_b).lineage_id
                                : LineageId{0},
         founder_lineage = registry.try_get<LineageComponent>(parent_a) != nullptr
                               ? registry.get<LineageComponent>(parent_a).founder_lineage
                               : (registry.try_get<LineageComponent>(parent_b) != nullptr
                                      ? registry.get<LineageComponent>(parent_b).founder_lineage
                                      : LineageId{0}),
         parent_generation = std::max(registry.try_get<LineageComponent>(parent_a) != nullptr
                                           ? registry.get<LineageComponent>(parent_a).generation
                                           : 0U,
                                       registry.try_get<LineageComponent>(parent_b) != nullptr
                                           ? registry.get<LineageComponent>(parent_b).generation
                                           : 0U),
         world = &context.world(),
         telemetry = context.world().telemetry_system(),
         species_index = context.world().species_index_system(),
         counters = context.world().population_event_counters(),
         traits_vec = std::move(traits_vec)](entt::registry& apply_registry, entt::entity child_entity) {
            auto result =
                genetics::PhenotypeBuilder::build(child_id, apply_registry, child_entity, storage_, world);
            if (!result.ok) {
                spdlog::warn("ReproductionSystem: failed to build phenotype: {}", result.msg);
                return false;
            }

            if (!fund_biomechanics_birth(apply_registry, *world, child_entity, parent_a, parent_b,
                                         v2_contribution_a, v2_contribution_b)) {
                return false;
            }
            auto& child_transform = apply_registry.get<TransformComponent>(child_entity);
            child_transform.position = midpoint;
            ApplyVerticalExposure(apply_registry, child_entity, birth_infection_a, disease_seed_a);
            ApplyVerticalExposure(apply_registry, child_entity, birth_infection_b, disease_seed_b);
            auto& child_repro = apply_registry.get<ReproductionComponent>(child_entity);
            child_repro.timer = child_repro.cooldown;
            LineageId child_lineage = 0;
            if (world != nullptr) {
                world->ensure_lineage_registry();
                if (auto* lineage_registry = world->lineage_registry()) {
                    child_lineage =
                        lineage_registry->create_child(parent_lineage_a, parent_lineage_b, child_id);
                    lineage_registry->record_birth(child_lineage);
                }
            }
            apply_registry.emplace_or_replace<LineageComponent>(
                child_entity,
                LineageComponent{.lineage_id = child_lineage,
                                 .founder_lineage = founder_lineage == 0
                                                      ? child_lineage
                                                      : founder_lineage,
                                 .parent_lineage_a = parent_lineage_a,
                                 .parent_lineage_b = parent_lineage_b,
                                 .genome_id = child_id,
                                 .parent_genome_a = parent_a_genome,
                                 .parent_genome_b = parent_b_genome,
                                 .founder_genome = child_id,
                                 .generation = parent_generation + 1,
                                 .birth_time = sim_time,
                                 .asexual = false});
            apply_registry.emplace_or_replace<ParentageComponent>(
                child_entity,
                ParentageComponent{.parent_a = parent_a,
                                   .parent_b = parent_b,
                                   .parent_lineage_a = parent_lineage_a,
                                   .parent_lineage_b = parent_lineage_b,
                                   .birth_time = sim_time,
                                   .survival_credit_applied = false});

            if (counters != nullptr) {
                ++counters->births_total;
            }

            SpawnEventData spawn_d;
            spawn_d.entity_id = static_cast<std::uint32_t>(child_entity);
            spawn_d.genome_id = child_id;
            spawn_d.parent_a = static_cast<std::uint32_t>(parent_a);
            spawn_d.parent_b = static_cast<std::uint32_t>(parent_b);
            spawn_d.asexual = false;
            spawn_d.x = static_cast<float>(child_transform.position.x);
            spawn_d.z = static_cast<float>(child_transform.position.z);
            spawn_d.offspring_investment_energy = offspring_investment_energy;
            spawn_d.lineage_id = child_lineage;
            spawn_d.founder_lineage = founder_lineage == 0
                                         ? child_lineage
                                         : founder_lineage;
            spawn_d.generation = parent_generation + 1;
            if (world != nullptr && world->eco_patch_grid() != nullptr &&
                world->eco_patch_grid()->enabled()) {
                auto* patch_grid = world->eco_patch_grid();
                const EcoPatchId patch_id = patch_grid->patch_at(child_transform.position);
                const auto sample = patch_grid->sample(patch_id, 0);
                spawn_d.birth_patch_id = patch_id == kInvalidEcoPatchId ? 0 : patch_id;
                const EcoPatchId parent_a_patch_id = patch_grid->patch_at(parent_a_position);
                const EcoPatchId parent_b_patch_id = patch_grid->patch_at(parent_b_position);
                spawn_d.parent_a_patch_id = parent_a_patch_id == kInvalidEcoPatchId ? 0 : parent_a_patch_id;
                spawn_d.parent_b_patch_id = parent_b_patch_id == kInvalidEcoPatchId ? 0 : parent_b_patch_id;
                spawn_d.birth_patch_stage = static_cast<std::uint8_t>(sample.stage);
                spawn_d.birth_patch_food_density = sample.total_biomass;
                spawn_d.birth_patch_grazing = sample.grazing_short + sample.grazing_long;
                spawn_d.birth_patch_danger = sample.danger;
                patch_grid->queue_impact(PatchImpact{
                    .tick = tick,
                    .patch_id = patch_id,
                    .kind = PatchImpactKind::Birth,
                    .source_entity_id = static_cast<std::uint64_t>(entt::to_integral(parent_a)),
                    .target_entity_id = static_cast<std::uint64_t>(entt::to_integral(child_entity)),
                    .lineage_id = child_lineage,
                    .founder_lineage = spawn_d.founder_lineage,
                    .generation = spawn_d.generation,
                    .energy_milli = static_cast<std::int32_t>(spawn_d.birth_patch_food_density * 1000.0),
                });
            }
            if (species_index != nullptr) {
                spawn_d.species_id = species_index->get_species(child_id);
            }
            auto& life_history = apply_registry.emplace_or_replace<PatchLifeHistoryComponent>(
                child_entity,
                PatchLifeHistoryComponent{
                    .birth_patch_id = spawn_d.birth_patch_id,
                    .birth_patch_stage = spawn_d.birth_patch_stage,
                    .birth_patch_food_density = spawn_d.birth_patch_food_density,
                    .birth_patch_grazing = spawn_d.birth_patch_grazing,
                    .birth_patch_danger = spawn_d.birth_patch_danger,
                    .offspring_investment_energy = offspring_investment_energy,
                    .parent_energy_before = parent_energy_before,
                    .parent_energy_after = parent_energy_after,
                    .parent_successful_feeds = parent_successful_feeds,
                    .effective_reproduction_threshold = effective_reproduction_threshold});
            FillColdStartDiagnostics(apply_registry, child_entity, parent_a, world, life_history);
            if (telemetry != nullptr) {
                telemetry->emit_spawn(sim_time, spawn_d);
                telemetry->emit_lineage(
                    sim_time,
                    LineageLinkEventData{
                        .child_genome_id = child_id,
                        .parent_a_genome_id = parent_a_genome,
                        .parent_b_genome_id = parent_b_genome,
                        .asexual = false,
                        .lineage_id = spawn_d.lineage_id,
                        .founder_lineage = spawn_d.founder_lineage,
                        .generation = spawn_d.generation,
                        .birth_patch_id = spawn_d.birth_patch_id,
                        .parent_a_patch_id = spawn_d.parent_a_patch_id,
                        .parent_b_patch_id = spawn_d.parent_b_patch_id,
                        .birth_patch_stage = spawn_d.birth_patch_stage,
                        .birth_patch_food_density = spawn_d.birth_patch_food_density,
                        .birth_patch_danger = spawn_d.birth_patch_danger,
                        .birth_patch_grazing = spawn_d.birth_patch_grazing,
                        .offspring_investment_energy = spawn_d.offspring_investment_energy,
                    });
                if (!traits_vec.empty()) {
                    telemetry->emit_traits(sim_time, child_id, traits_vec);
                }
                EmitOffspringColdStart(telemetry,
                                       sim_time,
                                       apply_registry,
                                       child_entity,
                                       child_id,
                                       spawn_d.species_id,
                                       life_history,
                                       child_lineage,
                                       spawn_d.founder_lineage,
                                       spawn_d.generation);
            }
            if (auto* parent_reproduction =
                    apply_registry.try_get<ReproductionComponent>(parent_a)) {
                ++parent_reproduction->successful_birth_sequence;
            }
            if (auto* parent_reproduction =
                    apply_registry.try_get<ReproductionComponent>(parent_b)) {
                ++parent_reproduction->successful_birth_sequence;
            }
            return true;
        });

    return ReproductionAttemptResult::Success;
}

}  // namespace evolution::sim
