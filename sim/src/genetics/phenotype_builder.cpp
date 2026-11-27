#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/scent_sensing.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"

#include <algorithm>
#include <limits>
#include <string>

#include <spdlog/spdlog.h>

#include "evolution/genetics/body_plan.h"
#include "evolution/genetics/brain_affinity.h"
#include "evolution/sim/components/optics.h"
#include "evolution/genetics/derived_traits.h"
#include "evolution/genetics/genome_ops.h"
#include "evolution/sim/action_observation.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/simulation_world.h"

namespace evolution::genetics {

namespace {

[[nodiscard]] DerivedTraits TraitsFromCache(const evolution::genome::TraitsCache* cache) noexcept {
    if (cache == nullptr) {
        return {};
    }
    DerivedTraits traits{};
    traits.mass = static_cast<double>(cache->mass());
    traits.basal_rate = static_cast<double>(cache->basal_rate());
    traits.brain_cost = static_cast<double>(cache->brain_cost());
    traits.brain_params = static_cast<double>(cache->brain_params());
    traits.module_count = static_cast<std::size_t>(cache->module_count());
    if (const auto* latent = cache->trait_latent()) {
        const auto count = std::min<std::size_t>(latent->size(), traits.trait_latent.size());
        for (std::size_t i = 0; i < count; ++i) {
            traits.trait_latent[i] = static_cast<double>((*latent)[i]);
        }
    }
    return traits;
}

void ConfigureCollider(sim::ColliderComponent& collider, const DerivedMorphology& body) {
    // Traction lives in the motor (drive and braking are grip-limited there); contact
    // friction under a walking body only fought the drive like a puck on a mat.
    collider.material.friction = 0.05;
    collider.material.restitution = 0.05;
    collider.filter = sim::CollisionFilter{};
    // Heading-invariant round footprint around trunk and head (a vertical capsule);
    // legs, neck and tail stay inside the vertical extent so contacts follow the
    // developed body. Was an axis-aligned box: every creature-creature contact
    // pushed along x or z, so crowds ejected bodies along grid lines at 6-11 m/s.
    const double footprint = 0.5 * std::max(body.trunk_length + 0.7 * body.max_girth, body.width);
    const double radius = std::max(0.1, footprint);
    const double half_height = std::max(0.1, 0.5 * body.height);
    collider.type = sim::ShapeType::CapsuleY;
    collider.capsule.radius = radius;
    collider.capsule.half_height = std::max(0.0, half_height - radius);
    // Flat wide bodies get a capsule taller than the body: lift it so the bottom
    // stays at the body's bottom (support clearance = half the body height).
    collider.offset.y = (collider.capsule.half_height + radius) - half_height;
}

void ConfigureBrainComponent(sim::BrainComponent& brain, const evolution::genome::Genome& genome) {
    const auto* affinity = genome.affinity();
    const auto stats = ComputeAffinityBrainStats(affinity);
    brain.input_count = affinity ? affinity->input_count() : sim::kBilateralInputCount;
    brain.output_count = affinity ? affinity->output_count() : sim::kBilateralOutputCount;
    brain.update_interval = 0.1;
    brain.accumulator = brain.update_interval;
    brain.modules = 1;
    brain.hidden_units = stats.hidden_units;
    brain.connections = stats.physical_synapses;
}

void ConfigureMetabolism(sim::MetabolismComponent& metabolism, const DerivedTraits& traits) {
    metabolism.max_energy = std::max(50.0, traits.mass * 140.0);
    metabolism.energy = metabolism.max_energy;
    metabolism.basal_rate = std::max(0.05, traits.basal_rate);
}

void ConfigureFeedingIntent(sim::FeedingIntent& feeding, const DerivedTraits& traits) {
    // This is current actuation state, not persistent appetite. MotorSystem refreshes it
    // from the brain decision each tick; a true default grants carnivores hidden intent.
    feeding.request_eat = false;
    feeding.reach = std::clamp(1.2 + traits.mass * 0.15 + traits.trait_latent[0] * 0.2, 1.0, 3.0);
    feeding.rate = std::clamp(4.0 + traits.mass * 0.6 + traits.trait_latent[1], 2.0, 14.0);
}

void ConfigureEcologicalTraits(sim::EcologicalTraitComponent& ecology,
                               const DerivedTraits& traits,
                               const DerivedMorphology& body,
                               const MorphologyConsequences& physics) {
    const double mass = std::clamp(traits.mass, 0.5, 20.0);
    const double mass_norm = std::clamp((mass - 0.5) / 19.5, 0.0, 1.0);
    const double primary = traits.trait_latent[0];
    const double elongation = traits.trait_latent[1];
    const double density = traits.trait_latent[2];
    const double color_r = traits.trait_latent[3];
    const double color_g = traits.trait_latent[4];
    const double color_b = traits.trait_latent[5];
    const double brain_complexity = traits.trait_latent[6];
    const double module_complexity = traits.trait_latent[7];

    // Physical traits follow the developed body plan, not colour or latent blends.
    ecology.reach = physics.feeding_reach;
    ecology.bite_force = std::clamp((0.35 + mass * 0.18 + density * 0.45) * physics.attack_power_scale, 0.15, 3.2);
    ecology.gut_efficiency = std::clamp(0.72 + color_g * 0.18 - mass_norm * 0.10 + module_complexity * 0.08,
                                        0.45,
                                        1.45);
    ecology.detox_capacity = std::clamp(0.45 + color_r * 0.55 - density * 0.08 - mass_norm * 0.05,
                                        0.0,
                                        1.8);
    ecology.armor = body.armour;
    ecology.water_mobility = physics.aquatic_mobility;
    // Mass-dependent transport cost is LocomotionTraitsComponent::transport_cost_scale.
    ecology.movement_efficiency = 1.0;
    ecology.sensory_acuity = std::clamp(0.75 + brain_complexity * 0.35 + module_complexity * 0.12,
                                        0.5,
                                        1.45);
    ecology.niche_width = std::clamp(0.8 + ecology.gut_efficiency * 0.18 + ecology.sensory_acuity * 0.10 -
                                         std::max({ecology.detox_capacity, ecology.water_mobility, ecology.armor}) * 0.08,
                                     0.45,
                                     1.55);
    const double defended_resource_drive =
        0.34 * (ecology.bite_force - 1.0) +
        0.34 * (ecology.detox_capacity - 0.8) +
        0.22 * (ecology.armor - 0.45) -
        0.28 * (ecology.gut_efficiency - 1.0) -
        0.18 * (ecology.niche_width - 1.0);
    ecology.resource_specialization = std::clamp(defended_resource_drive, -1.0, 1.0);
    ecology.danger_memory_sensitivity =
        std::clamp(1.0 + color_r * 0.42 + brain_complexity * 0.22 - density * 0.18 +
                       (ecology.detox_capacity - 0.8) * 0.10 - mass_norm * 0.08,
                   0.20,
                   1.90);
    ecology.grazing_memory_avoidance =
        std::clamp(1.0 + color_b * 0.34 + elongation * 0.20 + module_complexity * 0.16 -
                       color_g * 0.16 - mass_norm * 0.08,
                   0.20,
                   1.85);
    ecology.corpse_nutrient_attraction =
        std::clamp(1.0 + color_g * 0.42 + primary * 0.18 + (ecology.niche_width - 1.0) * 0.16 -
                       density * 0.12,
                   0.15,
                   1.90);
    ecology.traffic_following_bias =
        std::clamp(1.0 + module_complexity * 0.38 - color_r * 0.26 + brain_complexity * 0.14 -
                       (ecology.niche_width - 1.0) * 0.10,
                   0.15,
                   1.85);
    ecology.memory_gradient_following =
        std::clamp(1.0 + brain_complexity * 0.34 + color_b * 0.28 +
                       (ecology.sensory_acuity - 1.0) * 0.20 +
                       (ecology.movement_efficiency - 1.0) * 0.12,
                   0.20,
                   1.95);
    ecology.exploration_when_memory_flat =
        std::clamp(1.0 - ecology.traffic_following_bias * 0.22 - color_g * 0.24 +
                       primary * 0.18 + (ecology.movement_efficiency - 1.0) * 0.16,
                   0.15,
                   1.85);
}

void ConfigurePatchStrategyTraits(sim::PatchStrategyTraitsComponent& patch,
                                  const sim::EcologicalTraitComponent& ecology,
                                  const DerivedTraits& traits) {
    const double primary = traits.trait_latent[0];
    const double elongation = traits.trait_latent[1];
    const double density = traits.trait_latent[2];
    const double color_g = traits.trait_latent[4];
    const double color_b = traits.trait_latent[5];
    const double brain_complexity = traits.trait_latent[6];
    const double module_complexity = traits.trait_latent[7];

    patch.patch_memory_sensitivity = std::clamp(ecology.memory_gradient_following, 0.20, 2.25);
    patch.grazing_avoidance_bias = std::clamp(ecology.grazing_memory_avoidance, 0.20, 2.25);
    patch.corpse_bloom_attraction = std::clamp(ecology.corpse_nutrient_attraction, 0.15, 2.25);
    patch.danger_avoidance_bias = std::clamp(ecology.danger_memory_sensitivity, 0.20, 2.25);
    patch.traffic_following_bias = std::clamp(ecology.traffic_following_bias, 0.15, 2.25);
    patch.recovery_gradient_sensitivity =
        std::clamp(1.0 + brain_complexity * 0.28 + color_g * 0.20 + module_complexity * 0.12,
                   0.20,
                   2.25);
    patch.resource_selectivity =
        std::clamp(1.0 + (1.0 - ecology.niche_width) * 0.45 + primary * 0.16 - color_g * 0.08,
                   0.25,
                   2.0);
    patch.juvenile_resource_need =
        std::clamp(1.0 + std::max(0.0, density) * 0.18 - ecology.movement_efficiency * 0.08 +
                       elongation * 0.10,
                   0.50,
                   1.75);
    patch.offspring_investment_bias =
        std::clamp(1.0 + color_b * 0.18 + module_complexity * 0.14 - std::max(0.0, -primary) * 0.12,
                   0.50,
                   1.75);
}

void ConfigureLocomotionTraits(sim::LocomotionTraitsComponent& locomotion,
                               const sim::EcologicalTraitComponent& ecology,
                               const DerivedTraits& traits,
                               const MorphologyConsequences& physics) {
    const double mass = std::clamp(traits.mass, 0.5, 20.0);
    const double mass_norm = std::clamp((mass - 0.5) / 19.5, 0.0, 1.0);
    const double efficiency = std::clamp(ecology.movement_efficiency, 0.45, 1.55);
    const double aquatic = std::clamp(ecology.water_mobility, 0.0, 1.55);

    locomotion.max_speed = std::clamp(
        8.5 + efficiency * 2.8 - mass_norm * 2.5,
        4.0,
        sim::kMaximumPlanarSpeed);
    locomotion.acceleration = std::clamp(24.0 + efficiency * 8.0 - mass_norm * 9.0, 10.0, 42.0);
    locomotion.turn_rate = std::clamp(2.4 + efficiency * 0.9 - mass_norm * 0.75, 1.2, 4.8);
    locomotion.braking = std::clamp(28.0 + efficiency * 10.0 - mass_norm * 8.0, 12.0, 52.0);
    locomotion.traction = std::clamp(0.65 + efficiency * 0.35 - mass_norm * 0.15, 0.35, 1.45);
    locomotion.movement_efficiency = efficiency;
    locomotion.aquatic_mobility = aquatic;
    locomotion.slope_penalty = std::clamp(0.55 - efficiency * 0.12 + mass_norm * 0.18, 0.18, 0.85);
    locomotion.lateral_power = std::clamp(0.25 + efficiency * 0.12 - mass_norm * 0.08, 0.12, 0.55);
    locomotion.max_speed = physics.max_speed;
    locomotion.acceleration = physics.acceleration;
    // Braking from the same muscles and grip as acceleration.
    locomotion.braking = 1.5 * physics.acceleration;
    locomotion.turn_rate = physics.turn_rate;
    locomotion.traction = physics.traction;
    locomotion.slope_penalty = physics.slope_penalty;
    locomotion.aquatic_mobility = physics.aquatic_mobility;
    locomotion.wading_depth = physics.wading_depth;
    locomotion.transport_cost_scale = physics.transport_cost_scale;
}

void ConfigureReproduction(sim::ReproductionComponent& reproduction, const DerivedTraits& traits) {
    reproduction.cooldown = std::max(3.0, traits.mass * 1.0);
    reproduction.timer = reproduction.cooldown;
    reproduction.mate_radius = std::clamp(traits.mass * 1.5, 2.0, 8.0);
    reproduction.energy_threshold = std::max(60.0, traits.mass * 40.0);
    reproduction.density_sensitivity = std::clamp(0.9 + traits.trait_latent[6] * 0.4, 0.1, 2.0);
    reproduction.ideal_local_density =
        std::clamp(6.0 + traits.trait_latent[1] * 2.0 + traits.mass * 0.15, 2.0, 20.0);
    reproduction.density_query_radius =
        std::clamp(3.5 + traits.trait_latent[0] * 0.8 + traits.mass * 0.1, 2.0, 8.0);
    reproduction.critical_density_pressure = 3.0;
}

void ConfigureVision(sim::VisionComponent& vision, const DerivedTraits& traits) {
    const double latent0 = traits.trait_latent[0];
    const double latent1 = traits.trait_latent[1];
    const double latent6 = traits.trait_latent[6];
    const double latent7 = traits.trait_latent[7];

    vision.fov_degrees = std::clamp(120.0 + latent0 * 30.0, 70.0, 170.0);
    const double ray_real = 10.0 + (latent7 + 1.0) * 3.0;
    vision.num_rays = static_cast<std::uint32_t>(std::clamp(ray_real, 8.0, 16.0));
    vision.max_range = std::clamp(12.0 + latent6 * 4.0 + latent1 * 2.0, 8.0, 20.0);
    vision.eye_height_offset = std::clamp(0.25 + traits.mass * 0.03, 0.2, 1.2);
}

void ConfigureCombat(sim::CombatComponent& combat, const DerivedTraits& traits) {
    const double latent0 = traits.trait_latent[0];
    const double latent6 = traits.trait_latent[6];
    combat.attack_cooldown = std::clamp(0.9 - latent6 * 0.2, 0.2, 1.5);
    combat.attack_timer = 0.0;
    combat.attack_power = std::clamp(30.0 + traits.mass * 5.0 + latent6 * 10.0, 15.0, 120.0);
    combat.attack_reach = std::clamp(2.0 + latent0 * 1.0 + traits.mass * 0.2, 1.5, 5.0);
    combat.conversion_efficiency = std::clamp(0.6 + latent6 * 0.15, 0.35, 0.9);
}

void ConfigureHealth(sim::HealthComponent& health, const DerivedTraits& traits) {
    health.max_health = std::max(40.0, traits.mass * 80.0);
    health.health = health.max_health;
    health.regen_rate = 0.0;
}

}  // namespace

PhenotypeBuildResult PhenotypeBuilder::build(GenomeId id,
                                             entt::registry& registry,
                                             entt::entity entity,
                                             const GenomeStorage& storage,
                                             const evolution::sim::SimulationWorld* world) noexcept {
    PhenotypeBuildResult result{};

    const auto* genome = storage.get(id);
    if (genome == nullptr) {
        result.ok = false;
        result.msg = "Genome not found in storage";
        return result;
    }

    if (const auto* cache = genome->cached()) {
        result.traits = TraitsFromCache(cache);
    } else {
        result.traits = ComputeDerivedTraits(*genome);
    }

    const auto* body_genes = genome->body();
    const double mass_density = body_genes != nullptr ? static_cast<double>(body_genes->mass_density()) : 600.0;
    const DerivedMorphology own_body =
        DevelopBody(body_genes != nullptr ? PlanGenes(*body_genes) : ReferenceBodyPlan(), mass_density);
    const bool morphology_neutral =
        world != nullptr && world->evolution_tuning() != nullptr && world->evolution_tuning()->morphology_neutral;
    // Neutral control: the plan is inherited and reported but acts through the reference body.
    const DerivedMorphology physical_body =
        morphology_neutral ? DevelopBody(ReferenceBodyPlan(), mass_density) : own_body;
    if (morphology_neutral) {
        result.traits = WithReferenceBody(result.traits, mass_density);
    }
    const auto* disease = registry.ctx().find<sim::DiseaseConfig>();
    if (disease != nullptr && disease->enabled) {
        const auto genes = ReadImmunityGenes(*genome);
        registry.emplace_or_replace<sim::ImmunityComponent>(
            entity, sim::ImmunityComponent{genes.receptors, genes.investment});
        (void)registry.get_or_emplace<sim::ImmuneMemoryComponent>(entity);
        result.traits.basal_rate += ComputeImmuneMaintenance(genes.investment);
    }
    const MorphologyConsequences physics = ComputeConsequences(physical_body);

    auto& transform = registry.emplace_or_replace<sim::TransformComponent>(entity);
    transform.position = sim::Vec3{0.0, 0.0, 0.0};

    auto& kinematics = registry.emplace_or_replace<sim::KinematicsComponent>(entity);
    kinematics.linear_velocity = sim::Vec3{0.0, 0.0, 0.0};
    kinematics.accumulated_force = sim::Vec3{0.0, 0.0, 0.0};
    kinematics.inverse_mass = (result.traits.mass > 1e-6) ? 1.0 / result.traits.mass : 0.0;
    kinematics.linear_damping = 0.18;
    kinematics.restitution = 0.05;
    kinematics.friction = 0.6;

    auto& collider = registry.emplace_or_replace<sim::ColliderComponent>(entity);
    ConfigureCollider(collider, physical_body);
    auto& morphology = registry.emplace_or_replace<sim::MorphologyComponent>(entity);
    morphology.length = own_body.length;
    morphology.height = own_body.height;
    morphology.width = own_body.width;
    morphology.trunk_length = own_body.trunk_length;
    morphology.max_girth = own_body.max_girth;
    morphology.hip_height = own_body.hip_height;
    morphology.neck_length = own_body.neck_length;
    morphology.tail_length = own_body.tail_length;
    morphology.armour = own_body.armour;
    morphology.mouth = own_body.mouth;
    morphology.segment_count = own_body.segment_count;
    morphology.leg_pairs = own_body.leg_pairs;
    morphology.damage_taken_scale = physics.damage_taken_scale;

    registry.emplace_or_replace<sim::RigidbodyComponent>(entity);

    auto& metabolism = registry.emplace_or_replace<sim::MetabolismComponent>(entity);
    ConfigureMetabolism(metabolism, result.traits);

    if (const auto* tuning = world != nullptr ? world->evolution_tuning() : nullptr) {
        metabolism.basal_rate *= tuning->basal_rate_scale;
        metabolism.energy = metabolism.max_energy * tuning->starting_energy_fraction;
        if (tuning->max_age_seconds > 0.0) {
            metabolism.max_age = tuning->max_age_seconds;
        }
    }
    auto& feeding = registry.emplace_or_replace<sim::FeedingIntent>(entity);
    ConfigureFeedingIntent(feeding, result.traits);
    feeding.reach = physics.feeding_reach;
    feeding.rate *= physics.feeding_rate_scale;
    if (const auto* tuning = world != nullptr ? world->evolution_tuning() : nullptr) {
        feeding.rate *= std::clamp(tuning->feeding_rate_scale, 0.10, 8.0);
    }
    registry.emplace_or_replace<sim::HydrationComponent>(entity);
    registry.emplace_or_replace<sim::DrinkIntent>(entity);
    auto& ecology = registry.emplace_or_replace<sim::EcologicalTraitComponent>(entity);
    ConfigureEcologicalTraits(ecology, result.traits, physical_body, physics);
    {
        auto& digestion =
            registry.emplace_or_replace<sim::DigestionComponent>(entity);
        digestion.capacity = std::max(8.0, metabolism.max_energy * 0.35);
        const double normalized_gut_efficiency =
            std::clamp((ecology.gut_efficiency - 0.45) / 1.0, 0.0, 1.0);
        digestion.digestion_rate = std::max(
            1.0, feeding.rate * (0.38 + 0.22 * normalized_gut_efficiency));
    }
    auto& patch_strategy = registry.emplace_or_replace<sim::PatchStrategyTraitsComponent>(entity);
    ConfigurePatchStrategyTraits(patch_strategy, ecology, result.traits);
    registry.emplace_or_replace<sim::PatchLifeHistoryComponent>(entity);
    auto& locomotion_traits = registry.emplace_or_replace<sim::LocomotionTraitsComponent>(entity);
    ConfigureLocomotionTraits(locomotion_traits, ecology, result.traits, physics);
    registry.emplace_or_replace<sim::LocomotionIntentComponent>(entity);
    registry.emplace_or_replace<sim::LocomotionStateComponent>(entity);
    registry.emplace_or_replace<sim::EcologySignatureComponent>(entity);
    registry.emplace_or_replace<sim::EcologicalFitnessLedgerComponent>(entity);
    registry.emplace_or_replace<sim::FeedingExperienceComponent>(entity);
    registry.emplace_or_replace<sim::ActionObservationComponent>(entity);
    metabolism.basal_rate *= std::clamp(1.04 + ecology.armor * 0.05 + ecology.detox_capacity * 0.035 +
                                            ecology.water_mobility * 0.035 + ecology.sensory_acuity * 0.03 -
                                            (ecology.movement_efficiency - 1.0) * 0.04,
                                        0.85,
                                        1.25) *
                           physics.structural_basal_scale;

    registry.emplace_or_replace<sim::GenomeHandleComponent>(entity, sim::GenomeHandleComponent{id});
    registry.emplace_or_replace<sim::ActuationComponent>(entity);

    auto& brain = registry.emplace_or_replace<sim::BrainComponent>(entity);
    ConfigureBrainComponent(brain, *genome);
    auto& vision = registry.emplace_or_replace<sim::VisionComponent>(entity);
    ConfigureVision(vision, result.traits);
    vision.num_rays = std::min(vision.num_rays, 16U);
    registry.emplace_or_replace<sim::VisionResult>(entity);
    registry.emplace_or_replace<sim::HeadingComponent>(entity);
    registry.emplace_or_replace<sim::ContactSenseComponent>(entity);

    auto& reproduction = registry.emplace_or_replace<sim::ReproductionComponent>(entity);
    ConfigureReproduction(reproduction, result.traits);
    reproduction.reserve_horizon_s = static_cast<double>(genome->reserve_horizon_s());
    if (const auto* tuning = world != nullptr ? world->evolution_tuning() : nullptr) {
        reproduction.energy_threshold *= std::clamp(tuning->reproduction_energy_threshold_scale, 0.10, 4.0);
    }
    auto& health = registry.emplace_or_replace<sim::HealthComponent>(entity);
    ConfigureHealth(health, result.traits);
    if (const auto* tuning = world != nullptr ? world->evolution_tuning() : nullptr) {
        health.regen_rate = std::max(0.0, tuning->repair_rate_per_min) / 60.0;
    }

    auto& lifecycle = registry.emplace_or_replace<sim::LifecycleComponent>(entity);
    lifecycle.age = 0.0;
    lifecycle.base_max_energy = metabolism.max_energy;
    lifecycle.base_basal_rate = metabolism.basal_rate;
    lifecycle.energy_scale = 1.0;
    lifecycle.size_scale = 1.0;
    lifecycle.max_stage_age = 60.0;
    lifecycle.stage_index = 0;
    lifecycle.reproduction_allowed = true;

    const auto* life_stages = genome->life_stages();
    if (life_stages != nullptr && life_stages->size() > 0) {
        if (const auto* stage0 = life_stages->Get(0)) {
            lifecycle.energy_scale = stage0->energy_scale();
            lifecycle.size_scale = stage0->size_scale();
            lifecycle.reproduction_allowed = stage0->reproduction_allowed();
        }
        if (const auto* last_stage = life_stages->Get(life_stages->size() - 1)) {
            lifecycle.max_stage_age =
                std::max(60.0, static_cast<double>(last_stage->age()) + 10.0);
        }
    }

    metabolism.max_energy = lifecycle.base_max_energy * lifecycle.energy_scale;
    metabolism.basal_rate = std::max(
        0.01,
        lifecycle.base_basal_rate *
            std::clamp(lifecycle.energy_scale * lifecycle.size_scale, 0.35, 1.25));
    // Preserve starting_energy_fraction after lifecycle scaling
    double start_frac = 1.0;
    if (const auto* tuning = world != nullptr ? world->evolution_tuning() : nullptr) {
        start_frac = tuning->starting_energy_fraction;
    }
    metabolism.energy = metabolism.max_energy * start_frac;
    if (!lifecycle.reproduction_allowed) {
        reproduction.timer = std::numeric_limits<double>::infinity();
    }

    registry.emplace_or_replace<sim::MemoryComponent>(entity);
    if (genome->affinity() != nullptr) {
        registry.emplace_or_replace<sim::AffinityBrainStateComponent>(entity);
        registry.emplace_or_replace<sim::SignalEmissionComponent>(entity);
    }
    const auto* tuning = world != nullptr ? world->evolution_tuning() : nullptr;
    if (tuning != nullptr && tuning->brain_contract == sim::BrainContractVersion::RawOpticsV1) {
        auto& optics = registry.emplace_or_replace<sim::RawOpticsComponent>(entity);
        if (const auto* optical_genome = genome->optics()) {
            const auto unit = [](float allele) {
                return std::isfinite(allele) ? std::clamp(allele, 0.0f, 1.0f) : 0.5f;
            };
            optics.genome = {
                .red_pigment = unit(optical_genome->red_pigment()),
                .middle_albedo = unit(optical_genome->middle_albedo()),
                .stripe_contrast = unit(optical_genome->stripe_contrast()),
                .red_receptor = unit(optical_genome->red_receptor()),
                .tolerance = std::min<std::uint8_t>(4, optical_genome->tolerance()),
                .gland_capacity = std::min<std::uint8_t>(2, optical_genome->gland_capacity()),
            };
        }
        optics.courtship.tolerance = optics.genome.tolerance;
        optics.ticket_seed = genome->rng_seed() ^ static_cast<std::uint64_t>(entt::to_integral(entity));
    }
    if (tuning == nullptr || tuning->enable_personal_patch_memory) {
        registry.emplace_or_replace<sim::PatchMemoryComponent>(entity);
    } else {
        registry.remove<sim::PatchMemoryComponent>(entity);
    }

    auto& fitness = registry.emplace_or_replace<sim::FitnessComponent>(entity);
    fitness.offspring_count = 0;

    const bool is_carnivore = [&]() {
        const auto* tuning = world != nullptr ? world->evolution_tuning() : nullptr;
        if (tuning != nullptr && !tuning->carnivores_allowed) {
            return false;
        }
        if (tuning != nullptr && tuning->heritable_diet) {
            const auto* body = genome->body();
            return body != nullptr && body->mass_density() > 780.0f;
        }
        return (id & 0x3ULL) == 0ULL;
    }();
    if (is_carnivore) {
        registry.emplace_or_replace<sim::CarnivoreTag>(entity);
        registry.remove<sim::HerbivoreTag>(entity);
        registry.emplace_or_replace<sim::DietComponent>(entity,
                                                        sim::DietComponent{sim::DietType::Carnivore});
        auto& combat = registry.emplace_or_replace<sim::CombatComponent>(entity);
        ConfigureCombat(combat, result.traits);
        combat.attack_power *= physics.attack_power_scale;
        registry.emplace_or_replace<sim::PursuitComponent>(entity);
    } else {
        registry.emplace_or_replace<sim::HerbivoreTag>(entity);
        registry.remove<sim::CarnivoreTag>(entity);
        registry.emplace_or_replace<sim::DietComponent>(entity,
                                                        sim::DietComponent{sim::DietType::Herbivore});
        registry.remove<sim::CombatComponent>(entity);
        registry.remove<sim::PursuitComponent>(entity);
    }

    if (tuning != nullptr && (tuning->flora_v2 || tuning->flora_v3)) registry.emplace_or_replace<sim::GutSeedComponent>(entity);

    if (tuning != nullptr && tuning->biomechanics_v2_enabled) {
        auto& body = registry.emplace_or_replace<sim::BiomechanicsV2>(entity);
        auto& allocation = body.budget.allocation;
        allocation = sim::biomechanics_v2::reference_genome();
        if (const auto* genes = genome->biomechanics()) {
            if (std::isfinite(genes->adult_kg())) allocation.adult_kg = std::clamp(genes->adult_kg(), 0.125, 64.0);
            if (std::isfinite(genes->fibre())) allocation.fibre = std::clamp(genes->fibre(), 0.0, 1.0);
            if (const auto* shares = genes->shares(); shares != nullptr && shares->size() == allocation.f.size()) {
                std::copy(shares->begin(), shares->end(), allocation.f.begin());
            }
        }
        sim::biomechanics_v2::allocate(allocation.f);
        body.birth_g = std::max(1, static_cast<int>(std::round(
            1000.0 * allocation.adult_kg * std::clamp(lifecycle.energy_scale, 0.05, 1.0))));
        body.budget.grams = body.birth_g;
        body.budget.charge_uJ = static_cast<sim::biomechanics_v2::Count>(
            sim::biomechanics_v2::capacity(body.birth_g, allocation) * std::clamp(start_frac, 0.0, 1.0));
        metabolism.max_age = sim::biomechanics_v2::lifespan(metabolism.max_age, allocation.adult_kg);
        kinematics.linear_damping = 0.0;
        sim::refresh_biomechanics(registry, entity, body, tuning->basal_rate_scale);
    }

    result.ok = true;
    result.msg = "ok";
    return result;
}

}  // namespace evolution::genetics
