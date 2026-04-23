#include "evolution/sim/reproduction_system.h"

#include <algorithm>
#include <cmath>
#include <span>

#include <entt/entt.hpp>
#include <flatbuffers/flatbuffers.h>
#include <spdlog/spdlog.h>

#include "genome_generated.h"
#include "evolution/genetics/trait_extraction.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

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
    auto* counters = world.population_event_counters();

    auto view = registry.view<ReproductionComponent,
                              GenomeHandleComponent,
                              MetabolismComponent,
                              TransformComponent>();

    std::vector<entt::entity> ready_parents;
    ready_parents.reserve(view.size_hint());

    // Collect eligible parents
    for (auto entity : view) {
        auto& repro = view.get<ReproductionComponent>(entity);
        const auto& metabolism = view.get<MetabolismComponent>(entity);
        const auto& transform = view.get<TransformComponent>(entity);

        repro.timer = std::max(0.0, repro.timer - dt);

        const double density_pressure =
            ComputeDensityPressure(registry, creature_index, entity, transform.position, repro);
        if (density_pressure >= repro.critical_density_pressure) {
            continue;
        }
        const double effective_threshold =
            EffectiveEnergyThreshold(registry, creature_index, entity, transform.position, repro);
        if (repro.timer <= 0.0 && metabolism.energy >= effective_threshold) {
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
        auto candidates = FindCandidates(registry, parent_a, transform_a.position, repro_a.mate_radius, creature_index);

        if (candidates.empty()) {
            if (asexual_fallback_) {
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
                         parent_a,
                         parent_a_genome = handle_a.id,
                         world = &context.world(),
                         telemetry,
                         species_index,
                         counters,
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
                                if (species_index != nullptr) {
                                    spawn_d.species_id = species_index->get_species(child_id);
                                }
                                telemetry->emit_spawn(sim_time, spawn_d);
                                telemetry->emit_lineage(
                                    sim_time, child_id, parent_a_genome, 0, true);
                                if (!traits_vec.empty()) {
                                    telemetry->emit_traits(
                                        sim_time, child_id, traits_vec);
                                }
                            }
                            return true;
                        });

                    auto& parent_metabolism = view.get<MetabolismComponent>(parent_a);
                    parent_metabolism.energy -= repro_a.energy_threshold * 0.5;
                    repro_a.timer = repro_a.cooldown;
                }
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
            if (candidate.acceptance_prob > 0.1 && rng.next_unit() < candidate.acceptance_prob) {
                if (AttemptReproduction(context,
                                        parent_a,
                                        candidate.entity,
                                        rng.next_u64(),
                                        context.simulation_time())) {
                    break;  // Successfully reproduced
                }
            }
        }
    }
}

std::vector<ReproductionSystem::CandidateMate> ReproductionSystem::FindCandidates(
    entt::registry& registry,
    entt::entity seeker,
    const Vec3& seeker_pos,
    double radius,
    const CreatureSpatialIndex* creature_index) const {

    std::vector<CandidateMate> candidates;
    const double radius_sq = radius * radius;

    const auto& handle_seeker = registry.get<GenomeHandleComponent>(seeker);
    const auto* genome_seeker = storage_.get(handle_seeker.id);
    if (genome_seeker == nullptr) {
        return candidates;
    }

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

        const auto& repro_candidate = registry.get<ReproductionComponent>(candidate_entity);
        const auto& metabolism_candidate = registry.get<MetabolismComponent>(candidate_entity);
        const auto& transform_candidate = registry.get<TransformComponent>(candidate_entity);

        // Check cooldown and energy
        const double density_pressure = ComputeDensityPressure(registry,
                                                               creature_index,
                                                               candidate_entity,
                                                               transform_candidate.position,
                                                               repro_candidate);
        if (density_pressure >= repro_candidate.critical_density_pressure) {
            return;
        }
        const double effective_threshold = EffectiveEnergyThreshold(registry,
                                                                    creature_index,
                                                                    candidate_entity,
                                                                    transform_candidate.position,
                                                                    repro_candidate);
        if (repro_candidate.timer > 0.0 || metabolism_candidate.energy < effective_threshold) {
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
        const double energy_factor = metabolism_candidate.energy / std::max(1.0, effective_threshold);
        acceptance *= std::min(energy_factor, 1.5);

        // Fitness weighting: higher lifetime fitness = higher acceptance
        double fitness_factor = 1.0;
        if (const auto* fitness = registry.try_get<FitnessComponent>(candidate_entity)) {
            fitness_factor = 1.0 + std::log1p(std::max(0.0, fitness->last_fitness)) * 0.05;
        }
        acceptance *= fitness_factor;

        candidates.push_back(CandidateMate{
            .entity = candidate_entity,
            .distance = distance,
            .acceptance_prob = std::clamp(acceptance, 0.0, 1.0)
        });
    };

    // Use spatial index when available — O(N) → O(K)
    if (creature_index != nullptr) {
        creature_index->for_each_in_radius(
            registry, seeker_pos, radius,
            [&](entt::entity candidate_entity, double dist_sq) {
                evaluate_candidate(candidate_entity, dist_sq);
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

    context.commands().queue_creature_spawn(
        [this,
         child_id,
         midpoint,
         sim_time,
         parent_a,
         parent_b,
         parent_a_genome = handle_a.id,
         parent_b_genome = handle_b.id,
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
                if (species_index != nullptr) {
                    spawn_d.species_id = species_index->get_species(child_id);
                }
                telemetry->emit_spawn(sim_time, spawn_d);
                telemetry->emit_lineage(sim_time, child_id, parent_a_genome, parent_b_genome, false);
                if (!traits_vec.empty()) {
                    telemetry->emit_traits(sim_time, child_id, traits_vec);
                }
            }
            return true;
        });

    return true;
}

}  // namespace evolution::sim
