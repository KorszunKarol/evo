#include "evolution/sim/reproduction_system.h"
#include "evolution/sim/hot/creature_frame_query.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <span>

#include <entt/entt.hpp>
#include <flatbuffers/flatbuffers.h>
#include <spdlog/spdlog.h>

#include "genome_generated.h"
#include "evolution/genetics/trait_extraction.h"
#include "evolution/sim/evolution_pressure_system.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

constexpr double kOffspringInvestmentEfficiency = 1.00;
constexpr double kAsexualOffspringInvestmentFraction = 0.65;

[[nodiscard]] double ComputeDensityPressure(entt::registry& registry,
                                            const CreatureFrameTable& table,
                                            entt::entity entity,
                                            const ReproductionComponent& repro) {
    const auto index = static_cast<std::size_t>(entt::to_entity(entity));
    if (index >= table.row_by_entity_index.size()) return 0.0;
    const auto row = table.row_by_entity_index[index];
    if (row >= table.size() || table.entity[row] != entity) return 0.0;
    std::size_t local_count = 0;
    for_each_frame_creature_in_radius(table, row, repro.density_query_radius,
        [&](const CreatureFrameCandidate& other, double) {
            // Reproduction commits can change energy before the next parent.
            if (registry.get<MetabolismComponent>(other.entity).energy <= 0.0) return;
            ++local_count;
        });

    const double ideal = std::max(1.0, repro.ideal_local_density);
    return std::max(0.0, (static_cast<double>(local_count) / ideal) - 1.0);
}

[[nodiscard]] double ComputeDensityPressure(entt::registry& registry,
                                            const CreatureSpatialIndex* index,
                                            entt::entity entity,
                                            const Vec3& position,
                                            const ReproductionComponent& repro) {
    if (index == nullptr) {
        return 0.0;
    }
    std::size_t local_count = 0;
    index->for_each_in_radius(registry, position, repro.density_query_radius, [&](entt::entity other, double) {
        if (other != entity) {
            ++local_count;
        }
    });

    const double ideal = std::max(1.0, repro.ideal_local_density);
    return std::max(0.0, (static_cast<double>(local_count) / ideal) - 1.0);
}

[[nodiscard]] double EffectiveEnergyThreshold(entt::registry& registry,
                                              const CreatureSpatialIndex* index,
                                              entt::entity entity,
                                              const Vec3& position,
                                              const ReproductionComponent& repro) {
    const double pressure = ComputeDensityPressure(registry, index, entity, position, repro);
    return repro.energy_threshold * (1.0 + repro.density_sensitivity * pressure);
}

[[nodiscard]] double ApplySelectionEnergyGate(entt::registry& registry,
                                              entt::entity entity,
                                              double threshold,
                                              const EcologicalSelectionConfig& selection_config) {
    if (selection_config.mode != EcologicalSelectionMode::Active) {
        return threshold;
    }
    const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity);
    if (ledger == nullptr || !std::isfinite(ledger->selection_multiplier)) {
        return threshold;
    }
    const double multiplier = std::clamp(ledger->selection_multiplier,
                                         selection_config.min_multiplier,
                                         selection_config.max_multiplier);
    return threshold / std::max(0.05, multiplier);
}

[[nodiscard]] bool MeetsFeedingExperienceGate(entt::registry& registry,
                                              entt::entity entity,
                                              const ReproductionComponent& repro,
                                              std::uint32_t system_min_successful_feeds,
                                              std::uint32_t system_min_recent_successful_feeds,
                                              std::uint32_t system_feed_window_ticks,
                                              std::uint64_t current_tick) {
    const std::uint32_t required = std::max(repro.min_successful_feeds, system_min_successful_feeds);
    const std::uint32_t recent_required =
        std::max(repro.min_recent_successful_feeds, system_min_recent_successful_feeds);
    const std::uint32_t window_ticks =
        repro.successful_feed_window_ticks != 0 ? repro.successful_feed_window_ticks : system_feed_window_ticks;
    if (required == 0 && (recent_required == 0 || window_ticks == 0)) {
        return true;
    }
    const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity);
    if (ledger == nullptr || ledger->successful_feeds < required) {
        return false;
    }
    if (recent_required == 0 || window_ticks == 0) {
        return true;
    }
    return ledger->recent_successful_feeds(current_tick, window_ticks) >= recent_required;
}

[[nodiscard]] double OffspringStartingEnergy(double investment_energy, double child_max_energy) noexcept {
    return std::clamp(investment_energy * kOffspringInvestmentEfficiency,
                      0.0,
                      std::max(0.0, child_max_energy));
}

[[nodiscard]] double MatureFounderShare(entt::registry& registry,
                                        entt::entity entity,
                                        double min_age_s) {
    const auto* target_lineage = registry.try_get<LineageComponent>(entity);
    if (target_lineage == nullptr) {
        return 0.0;
    }
    const LineageId target_founder = target_lineage->founder_lineage != 0
                                         ? target_lineage->founder_lineage
                                         : target_lineage->lineage_id;
    std::uint32_t population = 0;
    std::uint32_t founder_count = 0;
    auto view = registry.view<LineageComponent, MetabolismComponent>();
    for (auto current : view) {
        const auto& metabolism = view.get<MetabolismComponent>(current);
        if (metabolism.age < min_age_s) {
            continue;
        }
        const auto& lineage = view.get<LineageComponent>(current);
        const LineageId founder = lineage.founder_lineage != 0 ? lineage.founder_lineage
                                                               : lineage.lineage_id;
        ++population;
        if (founder == target_founder) {
            ++founder_count;
        }
    }
    return population > 0 ? static_cast<double>(founder_count) / static_cast<double>(population) : 0.0;
}

}  // namespace

ReproductionSystem::ReproductionSystem(genetics::GenomeStorage& storage,
                                       const genetics::ReproConfig& config,
                                       std::uint64_t global_seed) noexcept
    : storage_(storage)
    , config_(config)
    , global_seed_(global_seed) {}

void ReproductionSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    const double dt = context.fixed_dt();
    auto& world = context.world();
    const auto* creature_index = world.creature_spatial_index();
    auto* telemetry = world.telemetry_system();
    const auto* species_index = world.species_index_system();
    const auto* population_monitor = world.population_monitor();
    auto* counters = world.population_event_counters();
    const auto& selection_config = world.ecological_selection_config();

    auto view = registry.view<ReproductionComponent,
                              GenomeHandleComponent,
                              MetabolismComponent,
                              TransformComponent>();

    std::vector<LineageId> founder_ids;
    std::vector<std::uint32_t> founder_counts;
    std::uint32_t founder_population = 0;
    if (selection_config.mode == EcologicalSelectionMode::Active) {
        auto lineage_view = registry.view<LineageComponent, MetabolismComponent>();
        for (auto entity : lineage_view) {
            const auto& metabolism = lineage_view.get<MetabolismComponent>(entity);
            if (metabolism.age < selection_config.min_selection_age_s) {
                continue;
            }
            const auto& lineage = lineage_view.get<LineageComponent>(entity);
            const LineageId founder =
                lineage.founder_lineage != 0 ? lineage.founder_lineage : lineage.lineage_id;
            auto it = std::find(founder_ids.begin(), founder_ids.end(), founder);
            if (it == founder_ids.end()) {
                founder_ids.push_back(founder);
                founder_counts.push_back(1);
            } else {
                const auto idx = static_cast<std::size_t>(std::distance(founder_ids.begin(), it));
                ++founder_counts[idx];
            }
            ++founder_population;
        }
    }

    auto founder_share = [&](entt::entity entity) {
        if (founder_population == 0) {
            return 0.0;
        }
        const auto* lineage = registry.try_get<LineageComponent>(entity);
        if (lineage == nullptr) {
            return 0.0;
        }
        const LineageId founder =
            lineage->founder_lineage != 0 ? lineage->founder_lineage : lineage->lineage_id;
        auto it = std::find(founder_ids.begin(), founder_ids.end(), founder);
        if (it == founder_ids.end()) {
            return 0.0;
        }
        const auto idx = static_cast<std::size_t>(std::distance(founder_ids.begin(), it));
        return static_cast<double>(founder_counts[idx]) / static_cast<double>(founder_population);
    };
    const bool founder_diversity_gate_active =
        selection_config.mode == EcologicalSelectionMode::Active &&
        founder_ids.size() > 2 &&
        founder_population >= std::max<std::uint32_t>(
                                 16U,
                                 population_monitor != nullptr
                                     ? static_cast<std::uint32_t>(
                                           std::max<std::size_t>(1, population_monitor->config.min_viable_population) * 2U)
                                     : 16U);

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
    if (creature_index != nullptr) {
        rebuild_creature_frame_table(registry, creature_queries_, 1, 1, creature_index);
    } else {
        creature_queries_.clear_keep_capacity();
    }

    // Collect eligible parents
    for (auto entity : view) {
        if (const auto* lifecycle = registry.try_get<LifecycleComponent>(entity);
            lifecycle != nullptr && !lifecycle->reproduction_allowed) {
            continue;
        }
        auto& repro = view.get<ReproductionComponent>(entity);
        const auto& metabolism = view.get<MetabolismComponent>(entity);
        const auto& transform = view.get<TransformComponent>(entity);

        repro.timer = std::max(0.0, repro.timer - dt);

        double global_capacity_pressure = 0.0;
        if (density_gate_enabled_ && population_monitor != nullptr && population_monitor->config.max_carry_capacity > 0) {
            const double count = static_cast<double>(population_monitor->latest.creature_count);
            const double target = static_cast<double>(std::max<std::size_t>(1, population_monitor->config.target_cap));
            const double carrying =
                static_cast<double>(std::max(population_monitor->config.max_carry_capacity,
                                             population_monitor->config.target_cap + 1));
            if (count >= carrying) {
                ++blocked_density_count;
                continue;
            }
            global_capacity_pressure = std::clamp((count - target) / std::max(1.0, carrying - target), 0.0, 1.0);
        }

        const double density_pressure = density_gate_enabled_
                                            ? ComputeDensityPressure(registry, creature_queries_, entity, repro)
                                            : 0.0;
        if (density_pressure >= repro.critical_density_pressure) {
            ++blocked_density_count;
            continue;
        }
        if (founder_diversity_gate_active &&
            founder_share(entity) > selection_config.founder_dominance_target + 0.02) {
            continue;
        }
        double effective_threshold = density_gate_enabled_
                                         ? EffectiveEnergyThreshold(registry, creature_index, entity, transform.position, repro)
                                         : repro.energy_threshold;
        effective_threshold *= 1.0 + 3.0 * global_capacity_pressure;
        if (selection_config.mode == EcologicalSelectionMode::Active) {
            const double share = founder_share(entity);
            const double dominance_excess =
                std::max(0.0, share - selection_config.founder_dominance_target);
            const double underuse =
                std::max(0.0, selection_config.founder_dominance_target - share);
            effective_threshold *= 1.0 + 8.0 * selection_config.founder_diversity_gamma * dominance_excess;
            effective_threshold *= std::clamp(
                1.0 - 1.5 * selection_config.founder_diversity_gamma * underuse,
                0.4,
                1.0);
        }
        effective_threshold =
            ApplySelectionEnergyGate(registry, entity, effective_threshold, selection_config);
        const bool has_timer = repro.timer <= 0.0;
        const bool has_energy = metabolism.energy >= effective_threshold;
        const bool has_feeding_experience =
            MeetsFeedingExperienceGate(registry,
                                       entity,
                                       repro,
                                       min_successful_feeds_,
                                       min_recent_successful_feeds_,
                                       successful_feed_window_ticks_,
                                       context.tick_count());
        timer_ok_count += has_timer ? 1U : 0U;
        energy_ok_count += has_energy ? 1U : 0U;
        if (!has_energy) {
            ++blocked_energy_count;
        }
        if (has_timer && has_energy && !has_feeding_experience) {
            ++blocked_feeding_count;
        }
        if (has_timer && has_energy && has_feeding_experience) {
            ++ready_count;
            ready_parents.push_back(entity);
        }
    }

    // Process each eligible parent
    for (entt::entity parent_a : ready_parents) {
        auto& repro_a = view.get<ReproductionComponent>(parent_a);
        const auto& transform_a = view.get<TransformComponent>(parent_a);
        const auto& handle_a = view.get<GenomeHandleComponent>(parent_a);

        const auto* genome_a = storage_.get(handle_a.id);
        if (genome_a == nullptr) {
            continue;
        }

        // Find candidate mates
        auto candidates = FindCandidates(
            registry,
            parent_a,
            transform_a.position,
            repro_a.mate_radius,
            creature_index,
            selection_config,
            context.tick_count());

        if (candidates.empty()) {
            if (asexual_fallback_) {
                ++attempt_count;
                const std::uint64_t seed = genetics::derive_seed(
                    global_seed_, handle_a.id, 0x4550524FU, static_cast<std::uint32_t>(parent_a));
                if (const auto* genome_ptr = storage_.get(handle_a.id)) {
                    auto genome_obj = genome_ptr->UnPack();
                    auto mutated = genetics::mutate(std::move(*genome_obj), config_, seed);
                    const genetics::GenomeId child_id = storage_.insert(std::move(mutated));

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
                         parent_a_genome = handle_a.id,
                         world = &context.world(),
                         telemetry,
                         species_index,
                         counters,
                         offspring_investment_energy =
                             repro_a.energy_threshold * kAsexualOffspringInvestmentFraction,
                         parent_lineage_a = registry.try_get<LineageComponent>(parent_a) != nullptr
                                                ? registry.get<LineageComponent>(parent_a).lineage_id
                                                : LineageId{0},
                         founder_lineage = registry.try_get<LineageComponent>(parent_a) != nullptr
                                               ? registry.get<LineageComponent>(parent_a).founder_lineage
                                               : LineageId{0},
                         split_founder = selection_config.mode == EcologicalSelectionMode::Active &&
                                          MatureFounderShare(registry,
                                                             parent_a,
                                                             selection_config.min_selection_age_s) >
                                              selection_config.founder_dominance_target,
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
	                            auto& child_repro =
	                                apply_registry.get<ReproductionComponent>(child_entity);
	                            child_repro.timer = child_repro.cooldown;
	                            if (auto* child_metabolism =
	                                    apply_registry.try_get<MetabolismComponent>(child_entity)) {
	                                child_metabolism->energy =
	                                    OffspringStartingEnergy(offspring_investment_energy,
	                                                            child_metabolism->max_energy);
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
                                                 .founder_lineage = split_founder || founder_lineage == 0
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

                            if (telemetry != nullptr) {
                                SpawnEventData spawn_d;
                                spawn_d.entity_id =
                                    static_cast<std::uint32_t>(child_entity);
                                spawn_d.genome_id = child_id;
                                spawn_d.parent_a =
                                    static_cast<std::uint32_t>(parent_a);
                                spawn_d.asexual = true;
                                spawn_d.x = static_cast<float>(position.x);
                                spawn_d.z = static_cast<float>(position.z);
                                spawn_d.offspring_investment_energy = offspring_investment_energy;
                                spawn_d.lineage_id = child_lineage;
                                spawn_d.founder_lineage = split_founder || founder_lineage == 0
                                                             ? child_lineage
                                                             : founder_lineage;
                                spawn_d.generation = parent_generation + 1;
                                if (world != nullptr && world->eco_patch_grid() != nullptr &&
                                    world->eco_patch_grid()->enabled()) {
                                    auto* patch_grid = world->eco_patch_grid();
                                    const EcoPatchId patch_id = patch_grid->patch_at(position);
                                    const auto sample = patch_grid->sample(patch_id, 0);
                                    spawn_d.birth_patch_id = patch_id == kInvalidEcoPatchId ? 0 : patch_id;
                                    spawn_d.parent_a_patch_id = spawn_d.birth_patch_id;
                                    spawn_d.birth_patch_stage = static_cast<std::uint8_t>(sample.stage);
                                    spawn_d.birth_patch_food_density = sample.total_biomass;
                                    spawn_d.birth_patch_grazing = sample.grazing_short + sample.grazing_long;
                                    spawn_d.birth_patch_danger = sample.danger;
                                    apply_registry.emplace_or_replace<PatchLifeHistoryComponent>(
                                        child_entity,
                                        PatchLifeHistoryComponent{
                                            .birth_patch_id = spawn_d.birth_patch_id,
                                            .birth_patch_stage = spawn_d.birth_patch_stage,
                                            .birth_patch_food_density = spawn_d.birth_patch_food_density,
                                            .birth_patch_grazing = spawn_d.birth_patch_grazing,
                                            .birth_patch_danger = spawn_d.birth_patch_danger,
                                            .offspring_investment_energy = offspring_investment_energy});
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
                            }
                            return true;
                        });

                    auto& parent_metabolism = view.get<MetabolismComponent>(parent_a);
                    parent_metabolism.energy -=
                        repro_a.energy_threshold * kAsexualOffspringInvestmentFraction;
                    repro_a.timer = repro_a.cooldown;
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

        for (const auto& candidate : candidates) {
            if (candidate.acceptance_prob > 0.1) {
                ++attempt_count;
                if (AttemptReproduction(context,
                                        parent_a,
                                        candidate.entity,
                                        rng.next_u64(),
                                        context.simulation_time())) {
                    ++success_count;
                    break;  // Successfully reproduced
                }
            }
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
}

std::vector<ReproductionSystem::CandidateMate> ReproductionSystem::FindCandidates(
    entt::registry& registry,
    entt::entity seeker,
    const Vec3& seeker_pos,
    double radius,
    const CreatureSpatialIndex* creature_index,
    const EcologicalSelectionConfig& selection_config,
    std::uint64_t current_tick) const {

    std::vector<CandidateMate> candidates;
    const double radius_sq = radius * radius;

    const auto& handle_seeker = registry.get<GenomeHandleComponent>(seeker);
    const auto* genome_seeker = storage_.get(handle_seeker.id);
    if (genome_seeker == nullptr) {
        return candidates;
    }
    double credit_mean = 0.0;
    double credit_std = 0.0;
    std::vector<LineageId> founder_ids;
    std::vector<std::uint32_t> founder_counts;
    std::uint32_t founder_population = 0;
    if (selection_config.mode == EcologicalSelectionMode::Active) {
        std::vector<double> credits;
        auto credit_view = registry.view<EcologicalFitnessLedgerComponent, MetabolismComponent>();
        for (auto entity : credit_view) {
            const auto& ledger = credit_view.get<EcologicalFitnessLedgerComponent>(entity);
            const auto& metabolism = credit_view.get<MetabolismComponent>(entity);
            if (metabolism.age >= selection_config.min_selection_age_s &&
                ledger.feeding_events >= selection_config.min_feeding_events_for_score) {
                credits.push_back(ledger.offspring_survival_credit);
            }
        }
        if (!credits.empty()) {
            credit_mean = std::accumulate(credits.begin(), credits.end(), 0.0) /
                          static_cast<double>(credits.size());
            double sum_sq = 0.0;
            for (const double credit : credits) {
                const double delta = credit - credit_mean;
                sum_sq += delta * delta;
            }
            credit_std = std::sqrt(sum_sq / static_cast<double>(credits.size()));
        }
        auto lineage_view = registry.view<LineageComponent, MetabolismComponent>();
        for (auto entity : lineage_view) {
            const auto& metabolism = lineage_view.get<MetabolismComponent>(entity);
            if (metabolism.age < selection_config.min_selection_age_s) {
                continue;
            }
            const auto& lineage = lineage_view.get<LineageComponent>(entity);
            const LineageId founder = lineage.founder_lineage != 0 ? lineage.founder_lineage
                                                                   : lineage.lineage_id;
            auto it = std::find(founder_ids.begin(), founder_ids.end(), founder);
            if (it == founder_ids.end()) {
                founder_ids.push_back(founder);
                founder_counts.push_back(1);
            } else {
                const auto idx = static_cast<std::size_t>(std::distance(founder_ids.begin(), it));
                ++founder_counts[idx];
            }
            ++founder_population;
        }
    }

    auto founder_share = [&](entt::entity entity) {
        if (founder_population == 0) {
            return 0.0;
        }
        const auto* lineage = registry.try_get<LineageComponent>(entity);
        if (lineage == nullptr) {
            return 0.0;
        }
        const LineageId founder = lineage->founder_lineage != 0 ? lineage->founder_lineage
                                                                : lineage->lineage_id;
        auto it = std::find(founder_ids.begin(), founder_ids.end(), founder);
        if (it == founder_ids.end()) {
            return 0.0;
        }
        const auto idx = static_cast<std::size_t>(std::distance(founder_ids.begin(), it));
        return static_cast<double>(founder_counts[idx]) / static_cast<double>(founder_population);
    };

    auto evaluate_candidate = [&](entt::entity candidate_entity, double dist_sq) {
        if (candidate_entity == seeker) {
            return;
        }
        if (!registry.all_of<ReproductionComponent,
                             GenomeHandleComponent,
                             MetabolismComponent,
                             TransformComponent>(candidate_entity)) {
            return;
        }
        if (const auto* lifecycle = registry.try_get<LifecycleComponent>(candidate_entity);
            lifecycle != nullptr && !lifecycle->reproduction_allowed) {
            return;
        }

        const auto& repro_candidate = registry.get<ReproductionComponent>(candidate_entity);
        const auto& metabolism_candidate = registry.get<MetabolismComponent>(candidate_entity);
        const auto& transform_candidate = registry.get<TransformComponent>(candidate_entity);
        if (!MeetsFeedingExperienceGate(registry,
                                        candidate_entity,
                                        repro_candidate,
                                        min_successful_feeds_,
                                        min_recent_successful_feeds_,
                                        successful_feed_window_ticks_,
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
        const double effective_threshold = density_gate_enabled_
                                               ? EffectiveEnergyThreshold(registry,
                                                                          creature_index,
                                                                          candidate_entity,
                                                                          transform_candidate.position,
                                                                          repro_candidate)
                                               : repro_candidate.energy_threshold;
        const double selected_threshold =
            ApplySelectionEnergyGate(registry, candidate_entity, effective_threshold, selection_config);
        if (repro_candidate.timer > 0.0 || metabolism_candidate.energy < selected_threshold) {
            return;
        }

        const auto& handle_candidate = registry.get<GenomeHandleComponent>(candidate_entity);
        const auto* genome_candidate = storage_.get(handle_candidate.id);
        if (genome_candidate == nullptr) {
            return;
        }

        double acceptance = EvaluatePreference(*genome_seeker, *genome_candidate);

        // Distance weighting: closer = higher acceptance
        const double distance = std::sqrt(dist_sq);
        const double distance_factor = 1.0 / (1.0 + distance * 0.2);
        acceptance *= distance_factor;

        // Energy weighting: higher energy = higher acceptance
        const double energy_factor = metabolism_candidate.energy / std::max(1.0, selected_threshold);
        acceptance *= std::min(energy_factor, 1.5);

        // Fitness weighting: higher lifetime fitness = higher acceptance
        double fitness_factor = 1.0;
        if (const auto* fitness = registry.try_get<FitnessComponent>(candidate_entity)) {
            fitness_factor = 1.0 + std::log1p(std::max(0.0, fitness->last_fitness)) * 0.05;
        }
        acceptance *= fitness_factor;
        acceptance = std::clamp(acceptance, 0.0, 1.0);

        if (selection_config.mode == EcologicalSelectionMode::Active) {
            if (const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(candidate_entity)) {
                if (founder_ids.size() > 2 &&
                    founder_share(candidate_entity) > selection_config.founder_dominance_target + 0.02) {
                    return;
                }
                const double credit_z =
                    credit_std > 1e-9 ? (ledger->offspring_survival_credit - credit_mean) / credit_std : 0.0;
                const double share = founder_share(candidate_entity);
                const double dominance_excess =
                    std::max(0.0, share - selection_config.founder_dominance_target);
                const double underuse =
                    std::max(0.0, selection_config.founder_dominance_target - share);
                const double bias = selection_config.alpha * ledger->ecological_score +
                                    selection_config.offspring_credit_gamma * credit_z -
                                    selection_config.founder_diversity_gamma * dominance_excess +
                                    0.5 * selection_config.founder_diversity_gamma * underuse;
                const double biased = apply_selection_bias(acceptance, bias);
                acceptance = clamp_selection_ratio(acceptance,
                                                   biased,
                                                   selection_config.min_multiplier,
                                                   selection_config.max_multiplier);
            }
        }

        candidates.push_back(CandidateMate{
            .entity = candidate_entity,
            .distance = distance,
            .acceptance_prob = std::clamp(acceptance, 0.0, 1.0)
        });
    };

    // Use spatial index when available — O(N) → O(K)
    if (creature_index != nullptr) {
        const auto row = creature_queries_.row_by_entity_index[entt::to_entity(seeker)];
        for_each_frame_creature_in_radius(
            creature_queries_, row, radius,
            [&](const CreatureFrameCandidate& candidate, double dist_sq) {
                if (registry.get<MetabolismComponent>(candidate.entity).energy <= 0.0) return;
                evaluate_candidate(candidate.entity, dist_sq);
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

bool ReproductionSystem::AttemptReproduction(
    SimulationContext& context,
    entt::entity parent_a,
    entt::entity parent_b,
    std::uint64_t seed,
    double sim_time) const {

    auto& registry = context.registry();

    auto view = registry.view<ReproductionComponent,
                              GenomeHandleComponent,
                              MetabolismComponent,
                              TransformComponent>();

    const auto& handle_a = view.get<GenomeHandleComponent>(parent_a);
    const auto& handle_b = view.get<GenomeHandleComponent>(parent_b);
    const auto& transform_a = view.get<TransformComponent>(parent_a);
    const auto& repro_a = view.get<ReproductionComponent>(parent_a);
    const auto& repro_b = view.get<ReproductionComponent>(parent_b);

    const auto* genome_a = storage_.get(handle_a.id);
    const auto* genome_b = storage_.get(handle_b.id);

    if (genome_a == nullptr || genome_b == nullptr) {
        return false;
    }

    // Crossover — pass parent fitness so fitter parent contributes more traits
    auto genome_a_obj = genome_a->UnPack();
    auto genome_b_obj = genome_b->UnPack();
    float fitness_a_val = 0.0f;
    float fitness_b_val = 0.0f;
    if (auto* fitness_a_comp = registry.try_get<FitnessComponent>(parent_a)) {
        fitness_a_val = static_cast<float>(fitness_a_comp->last_fitness);
    }
    if (auto* fitness_b_comp = registry.try_get<FitnessComponent>(parent_b)) {
        fitness_b_val = static_cast<float>(fitness_b_comp->last_fitness);
    }
    auto offspring = genetics::crossover(
        *genome_a_obj, *genome_b_obj, config_, seed, fitness_a_val, fitness_b_val);

    // Mutate
    const std::uint64_t mutate_seed = genetics::derive_seed(
        global_seed_, handle_a.id ^ handle_b.id, 0x4D555441, 0);
    offspring = genetics::mutate(std::move(offspring), config_, mutate_seed);

    // Insert into storage
    const genetics::GenomeId child_id = storage_.insert(std::move(offspring));

    const Vec3 midpoint = (transform_a.position + view.get<TransformComponent>(parent_b).position) * 0.5;

    auto& repro_a_mut = view.get<ReproductionComponent>(parent_a);
    auto& repro_b_mut = view.get<ReproductionComponent>(parent_b);
    repro_a_mut.timer = repro_a.cooldown;
    repro_b_mut.timer = repro_b.cooldown;

    // Deduct energy costs
    auto& metabolism_a = view.get<MetabolismComponent>(parent_a);
    auto& metabolism_b = view.get<MetabolismComponent>(parent_b);
    const double cost_a = repro_a.energy_threshold * 0.4;
    const double cost_b = repro_b.energy_threshold * 0.4;
    metabolism_a.energy = std::max(0.0, metabolism_a.energy - cost_a);
    metabolism_b.energy = std::max(0.0, metabolism_b.energy - cost_b);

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
    const auto& selection_config = context.world().ecological_selection_config();
    const bool split_founder =
        selection_config.mode == EcologicalSelectionMode::Active &&
        std::max(MatureFounderShare(registry, parent_a, selection_config.min_selection_age_s),
                 MatureFounderShare(registry, parent_b, selection_config.min_selection_age_s)) >
            selection_config.founder_dominance_target;

    context.commands().queue_creature_spawn(
        [this,
         child_id,
         midpoint,
         sim_time,
         tick = context.tick_count(),
         parent_a,
         parent_b,
         parent_a_position = transform_a.position,
         parent_b_position = view.get<TransformComponent>(parent_b).position,
         offspring_investment_energy = cost_a + cost_b,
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
         split_founder,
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
            auto& child_repro = apply_registry.get<ReproductionComponent>(child_entity);
            child_repro.timer = child_repro.cooldown;
            if (auto* child_metabolism = apply_registry.try_get<MetabolismComponent>(child_entity)) {
                child_metabolism->energy =
                    OffspringStartingEnergy(offspring_investment_energy, child_metabolism->max_energy);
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
                                 .founder_lineage = split_founder || founder_lineage == 0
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

            if (telemetry != nullptr) {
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
                spawn_d.founder_lineage = split_founder || founder_lineage == 0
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
                    apply_registry.emplace_or_replace<PatchLifeHistoryComponent>(
                        child_entity,
                        PatchLifeHistoryComponent{
                            .birth_patch_id = spawn_d.birth_patch_id,
                            .birth_patch_stage = spawn_d.birth_patch_stage,
                            .birth_patch_food_density = spawn_d.birth_patch_food_density,
                            .birth_patch_grazing = spawn_d.birth_patch_grazing,
                            .birth_patch_danger = spawn_d.birth_patch_danger,
                            .offspring_investment_energy = offspring_investment_energy});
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
            }
            return true;
        });

    return true;
}

}  // namespace evolution::sim
