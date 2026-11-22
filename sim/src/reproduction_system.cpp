#include "evolution/sim/reproduction_system.h"
#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/environment/plant_spatial_query.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/disease_system.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/hot/creature_frame_query.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <numeric>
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
constexpr std::uint32_t kAsexualParentSeedTag = 0x41504152U;
constexpr std::uint32_t kAsexualSequenceSeedTag = 0x41534551U;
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

[[nodiscard]] std::uint64_t DeriveAsexualEventSeed(const entt::registry& registry,
                                                   entt::entity parent,
                                                   const ReproductionComponent& reproduction,
                                                   std::uint64_t global_seed) noexcept {
    const std::uint64_t parent_seed = MixSeedValue(
        global_seed, StableParentIdentity(registry, parent), kAsexualParentSeedTag);
    return MixSeedValue(parent_seed,
                        reproduction.successful_birth_sequence,
                        kAsexualSequenceSeedTag);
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

/// Paid bodies: a newborn holds the tissue its juvenile capacity implies (1 kg per 140 EU), built
/// from the parents' investment at the construction efficiency.
[[nodiscard]] double ChildTissueKg(double child_max_energy) noexcept {
    return std::max(0.0, child_max_energy) / kCapacityPerTissueKg;
}
[[nodiscard]] double ChildTissueBuildCost(double child_max_energy) noexcept {
    return kTissueEnergyPerKg * ChildTissueKg(child_max_energy) / kTissueConstructionEfficiency;
}

[[nodiscard]] double OffspringStartingEnergy(double investment_energy, double child_max_energy) noexcept {
    return std::clamp(investment_energy * kOffspringInvestmentEfficiency,
                      0.0,
                      std::max(0.0, child_max_energy));
}

struct ChildEndowment {
    double tissue_kg{0.0};
    double reserve{0.0};
};

/// Splits a funded investment into the newborn's tissue and reserve. Tissue never exceeds what the
/// investment pays for, so the child's stock (reserve + tissue energy) never exceeds the investment.
[[nodiscard]] ChildEndowment EndowChild(double investment_energy, double child_max_energy, bool paid_body) noexcept {
    const double investment = std::max(0.0, investment_energy);
    const double tissue_kg =
        paid_body ? std::min(ChildTissueKg(child_max_energy),
                             investment * kTissueConstructionEfficiency / kTissueEnergyPerKg)
                  : 0.0;
    const double tissue_cost = kTissueEnergyPerKg * tissue_kg / kTissueConstructionEfficiency;
    return {.tissue_kg = tissue_kg,
            .reserve = OffspringStartingEnergy(std::max(0.0, investment - tissue_cost), child_max_energy)};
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
    if (const auto* locomotion = registry.try_get<LocomotionTraitsComponent>(parent)) {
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
    if (tuning != nullptr && tuning->paid_bodies) {
        offspring_investment_energy += ChildTissueBuildCost(child_max_energy);
    }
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

[[nodiscard]] double SumResourceEnergy(const std::array<double, kMaxEcologyResourceBuckets>& values) noexcept {
    return std::accumulate(values.begin(), values.end(), 0.0);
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
struct ReproSectionTimes { double refresh = 0, readiness = 0, parents = 0, rest = 0, find = 0; std::uint64_t start = 0, builds = 0, attempts = 0; };
ReproSectionTimes g_repro_times;
double MsSince(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}
}  // namespace

void ReproductionSystem::tick(SimulationContext& context) {
    auto tsec = std::chrono::steady_clock::now();
    auto& registry = context.registry();
    const double dt = context.fixed_dt();
    auto& world = context.world();
    const auto* creature_index = world.creature_spatial_index();
    auto* telemetry = world.telemetry_system();
    const auto* species_index = world.species_index_system();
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

    std::vector<entt::entity> ready_parents;
    ready_parents.reserve(view.size_hint());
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
    std::array<std::size_t, 2> funded_classified{};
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
            if (log_states) juvenile_s_[diet_of(entity)] += dt;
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
        const ReproductionEnergyBudget asexual_budget =
            MakeReproductionEnergyBudget(tuning,
                                         true,
                                         estimated_child_max_energy,
                                         protected_reserve,
                                         1.0);
        const ReproductionEnergyBudget sexual_budget =
            MakeReproductionEnergyBudget(tuning,
                                         false,
                                         estimated_child_max_energy,
                                         protected_reserve,
                                         0.5);
        const double minimum_investment = asexual_fallback_
                                              ? std::min(asexual_budget.parent_share_energy,
                                                         sexual_budget.parent_share_energy)
                                              : sexual_budget.parent_share_energy;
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
        if (readiness.mate_signal_ready) {
            ready_parents.push_back(entity);
        }
        if (log_states) {
            const std::size_t diet = diet_of(entity);
            if (!readiness.timer_ready) breed_state_s_[diet][kCooldown] += dt;
            else if (!readiness.feeding_ready) breed_state_s_[diet][kFeedGate] += dt;
            else if (!readiness.energy_ready) {
                breed_state_s_[diet][kUnfunded] += dt;
                if (readiness.required_energy > metabolism.max_energy) unreachable_s_[diet] += dt;
            }
            else ++funded_count[diet];  // classified when it seeks a mate below
        }
    }


    g_repro_times.readiness += MsSince(tsec); tsec = std::chrono::steady_clock::now();
    // Process each eligible parent
    for (entt::entity parent_a : ready_parents) {
        const auto* current_readiness =
            registry.try_get<ReproductionReadinessComponent>(parent_a);
        if (current_readiness == nullptr ||
            current_readiness->evaluation_tick != context.tick_count() ||
            !current_readiness->mate_signal_ready) {
            continue;
        }
        auto& repro_a = view.get<ReproductionComponent>(parent_a);
        const auto& transform_a = view.get<TransformComponent>(parent_a);
        const auto& handle_a = view.get<GenomeHandleComponent>(parent_a);

        const auto* genome_a = storage_.get(handle_a.id);
        if (genome_a == nullptr) {
            continue;
        }

        // Find candidate mates
        const auto tfind = std::chrono::steady_clock::now();
        auto candidates = FindCandidates(
            registry,
            parent_a,
            transform_a.position,
            repro_a.mate_radius,
            creature_index,
            context.tick_count());
        g_repro_times.find += MsSince(tfind);
        const bool classify = log_states && current_readiness->ready;
        const std::size_t diet_a = classify ? diet_of(parent_a) : 0U;
        if (classify) ++funded_classified[diet_a];

        if (candidates.empty()) {
            if (classify) breed_state_s_[diet_a][kFundedNoMateInReach] += dt;
            if (asexual_fallback_) {
                ++attempt_count;
                const std::uint64_t event_seed =
                    DeriveAsexualEventSeed(registry, parent_a, repro_a, global_seed_);
                const std::uint64_t mutation_seed =
                    genetics::derive_seed(event_seed, 0, kMutationSeedTag, 0);
                if (const auto* genome_ptr = storage_.get(handle_a.id)) {
                    std::unique_ptr<evolution::genome::GenomeT> genome_obj(genome_ptr->UnPack());
                    if (const auto* disease = registry.ctx().find<DiseaseConfig>();
                        disease != nullptr && disease->enabled) {
                        genetics::EnsureImmunityGenes(*genome_obj);
                    }
                    auto child_genome =
                        freeze_evolution_
                            ? std::move(*genome_obj)
                            : genetics::mutate(std::move(*genome_obj), config_, mutation_seed);
                    const auto* tuning = context.world().evolution_tuning();
                    auto& parent_metabolism = view.get<MetabolismComponent>(parent_a);
                    const double parent_energy_before = parent_metabolism.energy;
                    const double child_max_energy_estimate = EstimateJuvenileMaxEnergy(child_genome);
                    const double parent_reserve_energy = ParentSurvivalReserveEnergy(
                        registry,
                        parent_a,
                        repro_a,
                        parent_metabolism,
                        successful_feed_window_ticks_,
                        context.fixed_dt());
                    const ReproductionEnergyBudget energy_budget =
                        MakeReproductionEnergyBudget(tuning,
                                                     true,
                                                     child_max_energy_estimate,
                                                     parent_reserve_energy);
                    const double target_investment_energy =
                        energy_budget.offspring_investment_energy;
                    // Asexual births may be part-funded; EndowChild builds only the tissue paid for.
                    const double offspring_investment_energy =
                        std::min(target_investment_energy,
                                 AvailableReproductiveEnergy(
                                     parent_metabolism,
                                     energy_budget.parent_reserve_energy));
                    const double effective_reproduction_threshold =
                        energy_budget.parent_required_energy + offspring_investment_energy;
                    if (offspring_investment_energy <= 0.0) {
                        ++blocked_energy_count;
                        continue;
                    }
                    const auto* parent_experience =
                        registry.try_get<FeedingExperienceComponent>(parent_a);
                    const std::uint32_t parent_successful_feeds =
                        SuccessfulFeedCount(parent_experience);
                    const double parent_energy_after =
                        parent_energy_before - offspring_investment_energy;
                    const genetics::GenomeId child_id = storage_.insert(std::move(child_genome));

                    std::vector<float> traits_vec;
                    if (const auto* inserted_genome = storage_.get(child_id)) {
                        const auto traits = genetics::ExtractTraitVector(*inserted_genome);
                        traits_vec.assign(traits.begin(), traits.end());
                    }

                    context.commands().queue_creature_spawn(
                        [this,
                         child_id,
                         position = transform_a.position,
                         sim_time = context.simulation_time(),
                         tick = context.tick_count(),
                         parent_a,
                         birth_infection = BirthInfection(registry, parent_a),
                         disease_seed = genetics::derive_seed(event_seed, 0, 0x56455254U, 0),
                         parent_a_genome = handle_a.id,
                         world = &context.world(),
                         telemetry,
                         species_index,
                         counters,
                         offspring_investment_energy,
                         parent_energy_before,
                         parent_energy_after,
                         parent_successful_feeds,
                         effective_reproduction_threshold,
                         parent_lineage_a = registry.try_get<LineageComponent>(parent_a) != nullptr
                                                ? registry.get<LineageComponent>(parent_a).lineage_id
                                                : LineageId{0},
                         founder_lineage = registry.try_get<LineageComponent>(parent_a) != nullptr
                                               ? registry.get<LineageComponent>(parent_a).founder_lineage
                                               : LineageId{0},
                         parent_generation = registry.try_get<LineageComponent>(parent_a) != nullptr
                                                 ? registry.get<LineageComponent>(parent_a).generation
                                                 : 0U,
                         traits_vec = std::move(traits_vec)](entt::registry& apply_registry,
                                                             entt::entity child_entity) {
                            auto result = genetics::PhenotypeBuilder::build(
                                child_id, apply_registry, child_entity, storage_, world);
                            if (!result.ok) {
                                spdlog::warn("ReproductionSystem: failed to build phenotype: {}", result.msg);
                                return false;
                            }

                            auto& child_transform = apply_registry.get<TransformComponent>(child_entity);
                            child_transform.position = position;
                            ApplyVerticalExposure(apply_registry, child_entity,
                                                  birth_infection, disease_seed);
	                            auto& child_repro =
	                                apply_registry.get<ReproductionComponent>(child_entity);
	                            child_repro.timer = child_repro.cooldown;
                                if (auto* child_metabolism = apply_registry.try_get<MetabolismComponent>(child_entity)) {
                                    // Paid bodies: part of the investment builds the child's starting tissue.
                                    const bool paid_body = world != nullptr && world->evolution_tuning() != nullptr &&
                                                           world->evolution_tuning()->paid_bodies;
                                    const ChildEndowment endowment =
                                        EndowChild(offspring_investment_energy, child_metabolism->max_energy, paid_body);
                                    const double tissue_kg = endowment.tissue_kg;
                                    child_metabolism->energy = endowment.reserve;
                                    if (paid_body) {
                                        if (const auto* child_genome = storage_.get(child_id)) {
                                            InitPaidBody(apply_registry, child_entity, *child_genome, tissue_kg);
                                        }
                                    }
                                    if (world != nullptr) {
                                        world->energy_economy().record_storage_effect(
                                            EnergyFlowKind::ReproductionConversion, child_metabolism->energy + kTissueEnergyPerKg * tissue_kg);
                                    }
                                }
	                            LineageId child_lineage = 0;
                            if (world != nullptr) {
                                world->ensure_lineage_registry();
                                if (auto* lineage_registry = world->lineage_registry()) {
                                    child_lineage =
                                        lineage_registry->create_child(parent_lineage_a, 0, child_id);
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
                                                 .genome_id = child_id,
                                                 .parent_genome_a = parent_a_genome,
                                                 .founder_genome = child_id,
                                                 .generation = parent_generation + 1,
                                                 .birth_time = sim_time,
                                                 .asexual = true});
                            apply_registry.emplace_or_replace<ParentageComponent>(
                                child_entity,
                                ParentageComponent{.parent_a = parent_a,
                                                   .parent_lineage_a = parent_lineage_a,
                                                   .birth_time = sim_time,
                                                   .survival_credit_applied = false});

                            if (counters != nullptr) {
                                ++counters->births_total;
                            }

                            SpawnEventData spawn_d;
                            spawn_d.entity_id = static_cast<std::uint32_t>(child_entity);
                            spawn_d.genome_id = child_id;
                            spawn_d.parent_a = static_cast<std::uint32_t>(parent_a);
                            spawn_d.asexual = true;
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
                                spawn_d.parent_a_patch_id = spawn_d.birth_patch_id;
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
                                    .effective_reproduction_threshold =
                                        effective_reproduction_threshold});
                            FillColdStartDiagnostics(apply_registry, child_entity, parent_a, world, life_history);
                            if (telemetry != nullptr) {
                                telemetry->emit_spawn(sim_time, spawn_d);
                                telemetry->emit_lineage(
                                    sim_time,
                                    LineageLinkEventData{
                                        .child_genome_id = child_id,
                                        .parent_a_genome_id = parent_a_genome,
                                        .parent_b_genome_id = 0,
                                        .asexual = true,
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
                                    telemetry->emit_traits(
                                        sim_time, child_id, traits_vec);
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
                            return true;
                    });

                    parent_metabolism.energy = parent_energy_after;
                    world.energy_economy().record_reproductive_investment(
                        offspring_investment_energy);
                    world.energy_economy().record_storage_effect(
                        EnergyFlowKind::ReproductionConversion,
                        -offspring_investment_energy);
                    repro_a.timer = repro_a.cooldown;
                    if (auto* readiness =
                            registry.try_get<ReproductionReadinessComponent>(parent_a)) {
                        readiness->ready = false;
                        readiness->timer_ready = false;
                    }
                    ++success_count;
                } else {
                    ++blocked_mate_count;
                }
            } else {
                ++blocked_mate_count;
            }
            continue;
        }

        // Evaluate preferences and select mate
        std::sort(candidates.begin(), candidates.end(),
                  [](const CandidateMate& a, const CandidateMate& b) {
                      return a.acceptance_prob > b.acceptance_prob;
                  });

        genetics::Pcg32 rng(genetics::derive_seed(
            global_seed_, handle_a.id, 0x4D415445, static_cast<std::uint32_t>(parent_a)));

        bool bred = false;
        for (const auto& candidate : candidates) {
            if (candidate.acceptance_prob > 0.1) {
                ++attempt_count;
                const ReproductionAttemptResult result =
                    AttemptReproduction(context,
                                        parent_a,
                                        candidate.entity,
                                        rng.next_u64(),
                                        context.simulation_time());
                if (result == ReproductionAttemptResult::Success) {
                    ++success_count;
                    bred = true;
                    break;  // Successfully reproduced
                }
                if (result == ReproductionAttemptResult::BlockedEnergy) {
                    ++blocked_energy_count;
                }
            }
        }
        if (classify) breed_state_s_[diet_a][bred ? kFundedBred : kFundedMateInReach] += dt;
    }

    g_repro_times.parents += MsSince(tsec); tsec = std::chrono::steady_clock::now();
    if (log_states) {
        // Funded parents never classified above bred this tick as someone else's partner.
        for (std::size_t diet = 0; diet < 2; ++diet) {
            breed_state_s_[diet][kFundedBred] +=
                static_cast<double>(funded_count[diet] - funded_classified[diet]) * dt;
        }
        if (context.simulation_time() + 1e-9 >= next_state_log_s_) {
            LogBreedStates(registry, context);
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
    if (context.tick_count() >= g_repro_times.start + 1800) {
        spdlog::info("[repro-timing t={:.0f}s] refresh={:.0f} readiness={:.0f} parents={:.0f} (find={:.0f}) rest={:.0f} ready_parents={} attempts={} child_builds={}",
                     context.simulation_time(), g_repro_times.refresh, g_repro_times.readiness,
                     g_repro_times.parents, g_repro_times.find, g_repro_times.rest, ready_parents.size(),
                     g_repro_times.attempts, g_repro_times.builds);
        g_repro_times = {.start = context.tick_count()};
    }
}

void ReproductionSystem::LogBreedStates(entt::registry& registry, SimulationContext& context) {
    const double sim_time = context.simulation_time();
    // The ring keeps the last kCapacity deaths; only the ones since the previous log are new.
    const auto& ring = context.world().death_observations();
    death_buffer_.clear();
    ring.copy_after(0, death_buffer_);
    const auto fresh = std::min<std::uint64_t>(ring.total_recorded() - deaths_counted_, death_buffer_.size());
    for (auto it = death_buffer_.end() - static_cast<std::ptrdiff_t>(fresh); it != death_buffer_.end(); ++it) {
        const auto cause = std::min<std::size_t>(static_cast<std::size_t>(it->cause), 7U);
        ++deaths_by_cause_[it->diet == DietType::Carnivore ? 1U : 0U][cause];
    }
    deaths_counted_ = ring.total_recorded();

    // Current adults: mean body mass and energy capacity per diet (child cost scales with both).
    std::array<double, 2> adults{}, mass{}, capacity{};
    auto view = registry.view<ReproductionComponent, MetabolismComponent, KinematicsComponent>();
    for (auto entity : view) {
        const auto* lifecycle = registry.try_get<LifecycleComponent>(entity);
        if (lifecycle != nullptr && !lifecycle->reproduction_allowed) continue;
        const std::size_t d = registry.all_of<CarnivoreTag>(entity) ? 1U : 0U;
        adults[d] += 1.0;
        mass[d] += 1.0 / std::max(1e-9, view.get<KinematicsComponent>(entity).inverse_mass);
        capacity[d] += view.get<MetabolismComponent>(entity).max_energy;
    }
    // Predation funnel summed over living carnivores (lifetime ledgers), and the energy a kill
    // can pay: herbivores' current stored energy.
    double hunt_age = 0.0, hunt_target = 0.0, hunt_reach = 0.0, hunt_intent = 0.0;
    double kill_offered = 0.0, kill_retained = 0.0, carn_energy = 0.0, herb_energy = 0.0;
    std::uint64_t hunt_hits = 0, hunt_kills = 0;
    std::size_t carn_count = 0, herb_count = 0;
    for (auto [entity, metabolism] : registry.view<MetabolismComponent>().each()) {
        if (!registry.all_of<CarnivoreTag>(entity)) {
            herb_energy += metabolism.energy;
            ++herb_count;
            continue;
        }
        ++carn_count;
        carn_energy += metabolism.energy;
        hunt_age += metabolism.age;
        if (const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
            hunt_target += ledger->hunt_target_time;
            hunt_reach += ledger->hunt_reach_time;
            hunt_intent += ledger->hunt_intent_in_reach_time;
            hunt_hits += ledger->hunt_hits;
            hunt_kills += ledger->hunt_kills;
            kill_offered += ledger->kill_energy_offered;
            kill_retained += ledger->kill_energy_retained;
        }
    }
    // True distance from each carnivore to its nearest herbivore, ignoring senses: tells prey
    // that are near but unseen (cover, field of view) from prey that are far (separation).
    std::vector<Vec3> herb_positions;
    for (auto [entity, transform, metabolism] : registry.view<TransformComponent, MetabolismComponent>().each()) {
        (void)metabolism;
        if (!registry.all_of<CarnivoreTag>(entity)) herb_positions.push_back(transform.position);
    }
    double nearest_sum = 0.0;
    std::size_t prey_in_vision = 0;
    for (auto [entity, transform, metabolism] : registry.view<TransformComponent, MetabolismComponent>().each()) {
        (void)metabolism;
        if (!registry.all_of<CarnivoreTag>(entity)) continue;
        double best = std::numeric_limits<double>::infinity();
        for (const auto& p : herb_positions) {
            const double dx = p.x - transform.position.x;
            const double dz = p.z - transform.position.z;
            best = std::min(best, dx * dx + dz * dz);
        }
        best = std::sqrt(best);
        if (std::isfinite(best)) nearest_sum += best;
        const auto* vision = registry.try_get<VisionComponent>(entity);
        if (vision != nullptr && best <= vision->max_range) ++prey_in_vision;
    }
    // Net displacement over the log window of carnivores that had no prey in sight all window.
    std::unordered_map<std::uint64_t, SearchSample> next_samples;
    std::vector<double> idle_displacement;
    double idle_throttle = 0.0, idle_brake = 0.0, idle_energy_frac = 0.0;
    for (auto [entity, transform, metabolism] : registry.view<TransformComponent, MetabolismComponent>().each()) {
        const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
        const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity);
        if (!registry.all_of<CarnivoreTag>(entity) || stable == nullptr || ledger == nullptr) continue;
        if (const auto prev = search_samples_.find(stable->id);
            prev != search_samples_.end() && ledger->hunt_target_time == prev->second.target_time) {
            const double dx = transform.position.x - prev->second.position.x;
            const double dz = transform.position.z - prev->second.position.z;
            idle_displacement.push_back(std::sqrt(dx * dx + dz * dz));
            if (const auto* intent = registry.try_get<LocomotionIntentComponent>(entity)) {
                idle_throttle += intent->throttle;
                idle_brake += intent->brake;
            }
            idle_energy_frac += metabolism.energy / std::max(1e-9, metabolism.max_energy);
        }
        next_samples.emplace(stable->id, SearchSample{transform.position, ledger->hunt_target_time});
    }
    search_samples_ = std::move(next_samples);
    std::sort(idle_displacement.begin(), idle_displacement.end());
    const auto idle_n = idle_displacement.size();
    const auto idle_share = [&](double lo, double hi) {
        return idle_n == 0 ? 0.0
                           : static_cast<double>(std::count_if(idle_displacement.begin(), idle_displacement.end(),
                                                               [&](double d) { return d >= lo && d < hi; })) /
                                 static_cast<double>(idle_n);
    };
    const double idle_div = std::max<double>(1.0, static_cast<double>(idle_n));
    spdlog::info("[search t={:.1f}s] idle_carn={} median_disp_m={:.1f} under10={:.2f} over60={:.2f} "
                 "throttle={:.3f} brake={:.3f} energy_frac={:.3f}", sim_time,
                 idle_n, idle_n > 0 ? idle_displacement[idle_n / 2] : 0.0, idle_share(0.0, 10.0),
                 idle_share(60.0, 1e18), idle_throttle / idle_div, idle_brake / idle_div, idle_energy_frac / idle_div);
    spdlog::info("[prey-near t={:.1f}s] carn={} mean_nearest_m={:.1f} prey_in_vision_range={}", sim_time,
                 carn_count, carn_count > 0 ? nearest_sum / static_cast<double>(carn_count) : 0.0,
                 prey_in_vision);
    spdlog::info("[hunt t={:.1f}s] carn={} age_s={:.0f} target_s={:.0f} reach_s={:.0f} intent_s={:.0f} "
                 "hits={} kills={} offered={:.1f} retained={:.1f} carn_energy={:.1f} herb={} herb_energy={:.1f}",
                 sim_time, carn_count, hunt_age, hunt_target, hunt_reach, hunt_intent, hunt_hits,
                 hunt_kills, kill_offered, kill_retained, carn_energy, herb_count, herb_energy);
    const auto row = [&](std::size_t d) {
        const auto& s = breed_state_s_[d];
        const double n = std::max(1.0, adults[d]);
        return fmt::format("juvenile={:.0f} cooldown={:.0f} feed_gate={:.0f} unfunded={:.0f} "
                           "funded_no_mate={:.0f} funded_mate_near={:.0f} funded_bred={:.0f} "
                           "adult_mass={:.3f} adult_cmax={:.1f} "
                           "died_starve={} died_age={} died_prey={} died_other={} died_dehydration={} "
                           "died_toxin={} died_thorns={} died_unknown={} died_disease={} unreachable={:.0f}",
                           juvenile_s_[d], s[kCooldown], s[kFeedGate], s[kUnfunded],
                           s[kFundedNoMateInReach], s[kFundedMateInReach], s[kFundedBred],
                           mass[d] / n, capacity[d] / n, deaths_by_cause_[d][0], deaths_by_cause_[d][1],
                           deaths_by_cause_[d][2],
                           deaths_by_cause_[d][3] + deaths_by_cause_[d][4] + deaths_by_cause_[d][5] +
                               deaths_by_cause_[d][6] + deaths_by_cause_[d][7],
                           deaths_by_cause_[d][3], deaths_by_cause_[d][4], deaths_by_cause_[d][5],
                           deaths_by_cause_[d][6], deaths_by_cause_[d][7], unreachable_s_[d]);
    };
    spdlog::info("[repro-state t={:.1f}s] carn {} | herb {}", sim_time, row(1), row(0));
}

std::vector<ReproductionSystem::CandidateMate> ReproductionSystem::FindCandidates(
    entt::registry& registry,
    entt::entity seeker,
    const Vec3& seeker_pos,
    double radius,
    const CreatureSpatialIndex* creature_index,
    std::uint64_t current_tick) const {

    std::vector<CandidateMate> candidates;
    const double radius_sq = radius * radius;

    const auto& handle_seeker = registry.get<GenomeHandleComponent>(seeker);
    const auto* genome_seeker = storage_.get(handle_seeker.id);
    if (genome_seeker == nullptr) {
        return candidates;
    }
    const auto is_carnivore = [&registry](entt::entity entity) {
        const auto* diet = registry.try_get<DietComponent>(entity);
        return registry.all_of<CarnivoreTag>(entity) ||
               (diet != nullptr && diet->type == DietType::Carnivore);
    };
    const bool seeker_is_carnivore = !cross_diet_mating_ && is_carnivore(seeker);
    // Courtship action: both animals must have their brain's courtship output on.
    const auto courting = [&registry](entt::entity entity) {
        const auto* options = registry.try_get<BrainOptionStateComponent>(entity);
        return options != nullptr && options->forage_here > 0.5;
    };
    if (courtship_action_ && !courting(seeker)) {
        return candidates;
    }
    auto evaluate_candidate = [&](entt::entity candidate_entity, double dist_sq) {
        if (candidate_entity == seeker) {
            return;
        }
        if (courtship_action_ && !courting(candidate_entity)) {
            return;
        }
        if (!registry.all_of<ReproductionComponent,
                             GenomeHandleComponent,
                             MetabolismComponent,
                             TransformComponent>(candidate_entity)) {
            return;
        }
        if (!cross_diet_mating_ && is_carnivore(candidate_entity) != seeker_is_carnivore) {
            return;
        }
        const auto* readiness =
            registry.try_get<ReproductionReadinessComponent>(candidate_entity);
        if (readiness == nullptr ||
            readiness->evaluation_tick != current_tick ||
            !readiness->mate_signal_ready) {
            return;
        }
        const auto* candidate_lifecycle =
            registry.try_get<LifecycleComponent>(candidate_entity);
        if (candidate_lifecycle != nullptr && !candidate_lifecycle->reproduction_allowed) {
            return;
        }

        const auto& repro_candidate = registry.get<ReproductionComponent>(candidate_entity);
        const auto& metabolism_candidate = registry.get<MetabolismComponent>(candidate_entity);
        if (!MeetsFeedingExperienceGate(registry,
                                        candidate_entity,
                                        repro_candidate,
                                        min_successful_feeds_,
                                        min_recent_successful_feeds_,
                                        successful_feed_window_ticks_,
                                        require_brain_attributed_feeds_,
                                        current_tick)) {
            return;
        }

        // Check cooldown and energy
        const double density_pressure = density_gate_enabled_
                                            ? ComputeDensityPressure(registry,
                                                                     creature_queries_,
                                                                     candidate_entity,
                                                                     repro_candidate)
                                            : 0.0;
        if (density_pressure >= repro_candidate.critical_density_pressure) {
            return;
        }
        const auto& handle_candidate = registry.get<GenomeHandleComponent>(candidate_entity);
        const auto* genome_candidate = storage_.get(handle_candidate.id);
        if (genome_candidate == nullptr) {
            return;
        }
        if (repro_candidate.timer > 0.0) {
            return;
        }

        double acceptance = 0.0;
        {
            const auto key = std::make_pair(handle_seeker.id, handle_candidate.id);
            if (const auto hit = preference_cache_.find(key); hit != preference_cache_.end()) {
                acceptance = hit->second;
            } else {
                if (preference_cache_.size() > 200000) preference_cache_.clear();
                acceptance = EvaluatePreference(*genome_seeker, *genome_candidate);
                preference_cache_.emplace(key, acceptance);
            }
        }

        // Distance weighting: closer = higher acceptance
        const double distance = std::sqrt(dist_sq);
        const double distance_factor = 1.0 / (1.0 + distance * 0.2);
        acceptance *= distance_factor;

        // Energy weighting: higher energy = higher acceptance
        const double energy_factor =
            metabolism_candidate.energy / std::max(1.0, readiness->required_energy);
        acceptance *= std::min(energy_factor, 1.5);

        acceptance = std::clamp(acceptance, 0.0, 1.0);

        candidates.push_back(CandidateMate{
            .entity = candidate_entity,
            .distance = distance,
            .acceptance_prob = std::clamp(acceptance, 0.0, 1.0)
        });
    };

    // Use spatial index when available — O(N) → O(K)
    if (creature_index != nullptr) {
        creature_queries_.for_each(seeker_pos, seeker, radius,
            [&](std::size_t, entt::entity candidate, double dist_sq) {
                if (registry.get<MetabolismComponent>(candidate).energy <= 0.0) return;
                evaluate_candidate(candidate, dist_sq);
            });
    } else {
        // Fallback: scan all eligible entities (used in tests without spatial index)
        auto view = registry.view<ReproductionComponent,
                                  GenomeHandleComponent,
                                  MetabolismComponent,
                                  TransformComponent>();
        for (auto candidate_entity : view) {
            if (candidate_entity == seeker) {
                continue;
            }
            const auto& transform = view.get<TransformComponent>(candidate_entity);
            const double dx = transform.position.x - seeker_pos.x;
            const double dz = transform.position.z - seeker_pos.z;
            const double dist_sq = dx * dx + dz * dz;
            if (dist_sq <= radius_sq) {
                evaluate_candidate(candidate_entity, dist_sq);
            }
        }
    }

    return candidates;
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

double ReproductionSystem::EvaluatePreference(
    const evolution::genome::Genome& evaluator_genome,
    const evolution::genome::Genome& candidate_genome) const noexcept {

    const auto* preference = evaluator_genome.preference();
    if (preference == nullptr) {
        // Fallback: simple trait similarity
        const auto traits_eval = genetics::ExtractTraitVector(evaluator_genome);
        const auto traits_cand = genetics::ExtractTraitVector(candidate_genome);
        const double similarity = 1.0 - genetics::TraitCosineDistance(traits_eval, traits_cand);
        return std::max(0.3, similarity);  // Minimum 30% acceptance
    }

    const auto* mlp = preference->mlp();
    if (mlp == nullptr) {
        // Fallback if MLP is missing
        const auto traits_eval = genetics::ExtractTraitVector(evaluator_genome);
        const auto traits_cand = genetics::ExtractTraitVector(candidate_genome);
        const double similarity = 1.0 - genetics::TraitCosineDistance(traits_eval, traits_cand);
        return std::max(0.3, similarity);
    }

    // Extract candidate trait vector
    const auto traits = genetics::ExtractTraitVector(candidate_genome);

    // Prepare input buffer
    const std::size_t input_count = static_cast<std::size_t>(mlp->input_count());
    preference_input_buffer_.resize(std::max(input_count, traits.size()));
    std::fill(preference_input_buffer_.begin(), preference_input_buffer_.end(), 0.0);

    for (std::size_t i = 0; i < traits.size() && i < input_count; ++i) {
        preference_input_buffer_[i] = traits[i];
    }

    // Evaluate preference network
    preference_output_buffer_.resize(1);
    preference_output_buffer_[0] = 0.0;

    // Evaluate using BrainMlp directly with the MLP from preference
    const auto input_span = std::span<const double>(preference_input_buffer_.data(), input_count);
    auto output_span = std::span<double>(preference_output_buffer_.data(), 1);

    genetics::BrainMlp::Evaluate(*mlp, input_span, output_span);

    // Sigmoid to get probability
    const double raw_output = preference_output_buffer_[0];
    const double probability = 1.0 / (1.0 + std::exp(-raw_output));
    return std::clamp(probability, 0.0, 1.0);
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
    metabolism_a.energy = parent_a_energy_after;
    metabolism_b.energy = parent_b_energy_after;
    context.world().energy_economy().record_reproductive_investment(
        offspring_investment_energy);
    context.world().energy_economy().record_storage_effect(
        EnergyFlowKind::ReproductionConversion, -offspring_investment_energy);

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

            auto& child_transform = apply_registry.get<TransformComponent>(child_entity);
            child_transform.position = midpoint;
            ApplyVerticalExposure(apply_registry, child_entity, birth_infection_a, disease_seed_a);
            ApplyVerticalExposure(apply_registry, child_entity, birth_infection_b, disease_seed_b);
            auto& child_repro = apply_registry.get<ReproductionComponent>(child_entity);
            child_repro.timer = child_repro.cooldown;
            if (auto* child_metabolism = apply_registry.try_get<MetabolismComponent>(child_entity)) {
                // Paid bodies: part of the investment builds the child's starting tissue.
                const bool paid_body = world != nullptr && world->evolution_tuning() != nullptr &&
                                       world->evolution_tuning()->paid_bodies;
                const ChildEndowment endowment =
                    EndowChild(offspring_investment_energy, child_metabolism->max_energy, paid_body);
                const double tissue_kg = endowment.tissue_kg;
                child_metabolism->energy = endowment.reserve;
                if (paid_body) {
                    if (const auto* child_genome = storage_.get(child_id)) {
                        InitPaidBody(apply_registry, child_entity, *child_genome, tissue_kg);
                    }
                }
                if (world != nullptr) {
                    world->energy_economy().record_storage_effect(
                        EnergyFlowKind::ReproductionConversion, child_metabolism->energy + kTissueEnergyPerKg * tissue_kg);
                }
            }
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
