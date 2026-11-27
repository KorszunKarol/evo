#include "test_fixtures.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/reproduction.h"

#include <unordered_set>
#include <vector>

#include "evolution/genetics/genome_ops.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/reproduction_system.h"
#include "evolution/genetics/brain_affinity.h"
#include "genome_generated.h"

using namespace evolution::sim::test;
using namespace evolution::sim;
using namespace evolution::genetics;

namespace {

void mark_reproductively_mature(entt::registry& registry, entt::entity entity) {
    registry.get_or_emplace<LifecycleComponent>(entity).reproduction_allowed = true;
}

[[nodiscard]] std::unordered_set<std::uint32_t> genome_entity_ids(entt::registry& registry) {
    std::unordered_set<std::uint32_t> ids;
    for (const entt::entity entity : registry.view<GenomeHandleComponent>()) {
        ids.insert(static_cast<std::uint32_t>(entt::to_integral(entity)));
    }
    return ids;
}

void append_new_genome_ids(entt::registry& registry,
                           const std::unordered_set<std::uint32_t>& previous_entities,
                           std::vector<GenomeId>& genome_ids) {
    auto view = registry.view<GenomeHandleComponent>();
    for (const entt::entity entity : view) {
        const auto entity_id = static_cast<std::uint32_t>(entt::to_integral(entity));
        if (!previous_entities.contains(entity_id)) {
            genome_ids.push_back(view.get<GenomeHandleComponent>(entity).id);
        }
    }
}

[[nodiscard]] ReproConfig sequence_test_config() {
    ReproConfig config{};
    config.mutation_rate_scale = 100.0;
    config.mutation_sigma_scale = 2.0;
    return config;
}

[[nodiscard]] GenomeId create_reproduction_readiness_brain(GenomeStorage& storage) {
    evolution::genome::GenomeT genome{};
    genome.version = 1;
    genome.rng_seed = 0xB4EAD1U;
    genome.body = std::make_unique<evolution::genome::BodyT>();
    genome.body->shape = evolution::genome::ShapeType::CapsuleY;
    genome.body->size = std::make_unique<evolution::genome::Vec3FT>();
    genome.body->size->x = static_cast<float>(0.45 * evolution::genetics::kBodyLengthScale);
    genome.body->size->y = static_cast<float>(0.60 * evolution::genetics::kBodyLengthScale);
    genome.body->mass_density = 500.0f;
    genome.body->color = std::make_unique<evolution::genome::Vec3FT>();
    genome.body->color->x = 0.35f;
    genome.body->color->y = 0.65f;
    genome.body->color->z = 0.25f;

    evolution::genetics::Pcg32 rng(genome.rng_seed);
    genome.affinity = std::make_unique<evolution::genome::AffinityBrainT>(
        evolution::genetics::CreateFounderAffinityBrain(rng, false));
    return storage.insert(std::move(genome));
}

}  // namespace

TEST(ReproductionDeterminism, SameSeedSameOffspring) {
    SimulationFixture fixture1, fixture2;
    auto& registry1 = fixture1.app().registry();
    auto& registry2 = fixture2.app().registry();

    const std::uint64_t global_seed = 12345;
    ReproConfig config{};

    // Create identical parent genomes
    const GenomeId parent_a_id1 = fixture1.create_test_genome(11111);
    const GenomeId parent_b_id1 = fixture1.create_test_genome(22222);
    const GenomeId parent_a_id2 = fixture2.create_test_genome(11111);
    const GenomeId parent_b_id2 = fixture2.create_test_genome(22222);

    const entt::entity parent_a1 = fixture1.spawn_herbivore(Vec3{0, 0, 0}, parent_a_id1);
    const entt::entity parent_b1 = fixture1.spawn_herbivore(Vec3{1, 0, 0}, parent_b_id1);
    const entt::entity parent_a2 = fixture2.spawn_herbivore(Vec3{0, 0, 0}, parent_a_id2);
    const entt::entity parent_b2 = fixture2.spawn_herbivore(Vec3{1, 0, 0}, parent_b_id2);
    mark_reproductively_mature(registry1, parent_a1);
    mark_reproductively_mature(registry1, parent_b1);
    mark_reproductively_mature(registry2, parent_a2);
    mark_reproductively_mature(registry2, parent_b2);

    // Set up reproduction components
    auto& repro_a1 = registry1.get<ReproductionComponent>(parent_a1);
    auto& repro_b1 = registry1.get<ReproductionComponent>(parent_b1);
    repro_a1.timer = 0.0;
    repro_b1.timer = 0.0;
    repro_a1.energy_threshold = 50.0;
    repro_b1.energy_threshold = 50.0;

    auto& metab_a1 = registry1.get<MetabolismComponent>(parent_a1);
    auto& metab_b1 = registry1.get<MetabolismComponent>(parent_b1);
    metab_a1.energy = 100.0;
    metab_b1.energy = 100.0;

    auto& repro_a2 = registry2.get<ReproductionComponent>(parent_a2);
    auto& repro_b2 = registry2.get<ReproductionComponent>(parent_b2);
    repro_a2.timer = 0.0;
    repro_b2.timer = 0.0;
    repro_a2.energy_threshold = 50.0;
    repro_b2.energy_threshold = 50.0;

    auto& metab_a2 = registry2.get<MetabolismComponent>(parent_a2);
    auto& metab_b2 = registry2.get<MetabolismComponent>(parent_b2);
    metab_a2.energy = 100.0;
    metab_b2.energy = 100.0;

    ReproductionSystem repro_system1(fixture1.storage(), config, global_seed);
    ReproductionSystem repro_system2(fixture2.storage(), config, global_seed);

    SimulationContext ctx1(registry1, 0.016, 0.0);
    SimulationContext ctx2(registry2, 0.016, 0.0);

    repro_system1.tick(ctx1);
    repro_system2.tick(ctx2);

    // Count offspring
    auto view1 = registry1.view<GenomeHandleComponent>();
    auto view2 = registry2.view<GenomeHandleComponent>();

    std::unordered_set<GenomeId> offspring_ids1, offspring_ids2;
    for (auto entity : view1) {
        if (entity != parent_a1 && entity != parent_b1) {
            const auto& handle = view1.get<GenomeHandleComponent>(entity);
            offspring_ids1.insert(handle.id);
        }
    }
    for (auto entity : view2) {
        if (entity != parent_a2 && entity != parent_b2) {
            const auto& handle = view2.get<GenomeHandleComponent>(entity);
            offspring_ids2.insert(handle.id);
        }
    }

    EXPECT_EQ(offspring_ids1.size(), offspring_ids2.size())
        << "Same seed should produce same number of offspring";
}

TEST(ReproductionDeterminism, InsufficientEnergyBlocks) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();

    const std::uint64_t global_seed = 12345;
    ReproConfig config{};

    const GenomeId parent_a_id = fixture.create_test_genome(11111);
    const GenomeId parent_b_id = parent_a_id;

    const entt::entity parent_a = fixture.spawn_herbivore(Vec3{0, 0, 0}, parent_a_id);
    const entt::entity parent_b = fixture.spawn_herbivore(Vec3{1, 0, 0}, parent_b_id);
    mark_reproductively_mature(registry, parent_a);
    mark_reproductively_mature(registry, parent_b);

    auto& repro_a = registry.get<ReproductionComponent>(parent_a);
    auto& repro_b = registry.get<ReproductionComponent>(parent_b);
    repro_a.timer = 0.0;
    repro_b.timer = 0.0;
    repro_a.energy_threshold = 100.0;
    repro_b.energy_threshold = 100.0;

    auto& metab_a = registry.get<MetabolismComponent>(parent_a);
    auto& metab_b = registry.get<MetabolismComponent>(parent_b);
    // Below any child's funding need: the minimum juvenile max energy is 50.
    metab_a.energy = 5.0;
    metab_b.energy = 5.0;

    ReproductionSystem repro_system(fixture.storage(), config, global_seed);
    SimulationContext context(registry, 0.016, 0.0);

    const std::size_t initial_count = registry.storage<entt::entity>().in_use();

    repro_system.tick(context);

    EXPECT_EQ(registry.storage<entt::entity>().in_use(), initial_count)
        << "Insufficient energy should block reproduction";
    EXPECT_EQ(repro_a.successful_birth_sequence, 0U);
    EXPECT_EQ(repro_b.successful_birth_sequence, 0U);
}

TEST(ReproductionDeterminism, OffspringHasGenomeHandle) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();

    const std::uint64_t global_seed = 12345;
    ReproConfig config{};

    const GenomeId parent_a_id = fixture.create_test_genome(11111);
    const GenomeId parent_b_id = parent_a_id;

    const entt::entity parent_a = fixture.spawn_herbivore(Vec3{0, 0, 0}, parent_a_id);
    const entt::entity parent_b = fixture.spawn_herbivore(Vec3{1, 0, 0}, parent_b_id);
    mark_reproductively_mature(registry, parent_a);
    mark_reproductively_mature(registry, parent_b);

    auto& repro_a = registry.get<ReproductionComponent>(parent_a);
    auto& repro_b = registry.get<ReproductionComponent>(parent_b);
    repro_a.timer = 0.0;
    repro_b.timer = 0.0;
    repro_a.energy_threshold = 50.0;
    repro_b.energy_threshold = 50.0;

    auto& metab_a = registry.get<MetabolismComponent>(parent_a);
    auto& metab_b = registry.get<MetabolismComponent>(parent_b);
    metab_a.energy = 1000.0;
    metab_b.energy = 1000.0;

    ReproductionSystem repro_system(fixture.storage(), config, global_seed);
    SimulationContext context(registry, 0.016, 0.0);

    repro_system.tick(context);

    // Find offspring
    auto view = registry.view<GenomeHandleComponent>();
    for (auto entity : view) {
        if (entity != parent_a && entity != parent_b) {
            const auto& handle = view.get<GenomeHandleComponent>(entity);
            EXPECT_NE(handle.id, 0) << "Offspring should have valid genome ID";
            EXPECT_NE(handle.id, parent_a_id);
            EXPECT_NE(handle.id, parent_b_id);
        }
    }
}

TEST(ReproductionDeterminism, BrainAttributedFeedGateBlocksReflexOnlyParents) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();

    const GenomeId parent_id = fixture.create_test_genome(11111);
    const entt::entity parent_a = fixture.spawn_herbivore(Vec3{0, 0, 0}, parent_id);
    const entt::entity parent_b = fixture.spawn_herbivore(Vec3{1, 0, 0}, parent_id);
    mark_reproductively_mature(registry, parent_a);
    mark_reproductively_mature(registry, parent_b);

    for (entt::entity parent : {parent_a, parent_b}) {
        auto& repro = registry.get<ReproductionComponent>(parent);
        repro.timer = 0.0;
        repro.energy_threshold = 50.0;
        registry.get<MetabolismComponent>(parent).energy = 1000.0;
        auto& experience = registry.get_or_emplace<FeedingExperienceComponent>(parent);
        experience.record_successful_feed(1, ActionSource::MotorBlend);
        experience.record_successful_feed(2, ActionSource::MotorBlend);
    }

    ReproductionSystem repro_system(fixture.storage(), ReproConfig{}, 12345);
    repro_system.set_min_successful_feeds(2);
    repro_system.set_require_brain_attributed_feeds(true);

    const std::size_t initial_count = registry.storage<entt::entity>().in_use();
    SimulationContext context(registry, 0.016, 0.0);
    repro_system.tick(context);

    EXPECT_EQ(registry.storage<entt::entity>().in_use(), initial_count);
}

TEST(ReproductionDeterminism, NoMateLeavesMetabolicEnergyUsable) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();

    const GenomeId parent_id = fixture.create_test_genome(44444);
    const entt::entity parent =
        fixture.spawn_herbivore(Vec3{0, 0, 0}, parent_id);
    mark_reproductively_mature(registry, parent);
    auto& reproduction = registry.get<ReproductionComponent>(parent);
    reproduction.timer = 0.0;
    reproduction.mate_radius = 3.0;
    auto& metabolism = registry.get<MetabolismComponent>(parent);
    metabolism.energy = 1000.0;

    ReproductionSystem system(fixture.storage(), ReproConfig{}, 12345);
    const std::size_t initial_count = registry.storage<entt::entity>().in_use();
    SimulationContext context(
        registry, 0.016, 0.0, 17, FramePhase::ResolveEcology, nullptr);
    system.tick(context);

    EXPECT_DOUBLE_EQ(metabolism.energy, 1000.0);
    EXPECT_EQ(registry.storage<entt::entity>().in_use(), initial_count);
    EXPECT_EQ(reproduction.successful_birth_sequence, 0U);
    EXPECT_DOUBLE_EQ(reproduction.timer, 0.0);
    EXPECT_TRUE(registry.get<ReproductionReadinessComponent>(parent).ready);
}

TEST(ReproductionDeterminism, BrainReadsPublishedReadinessInsteadOfLegacyThreshold) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();

    const GenomeId genome_id = create_reproduction_readiness_brain(fixture.storage());
    const entt::entity creature = fixture.spawn_herbivore(Vec3{0, 0, 0}, genome_id);
    auto& reproduction = registry.get<ReproductionComponent>(creature);
    reproduction.energy_threshold = 1.0e12;
    registry.get<MetabolismComponent>(creature).energy = 1.0;
    registry.emplace_or_replace<ReproductionReadinessComponent>(
        creature,
        ReproductionReadinessComponent{
            .evaluation_tick = 16,
            .required_energy = 80.0,
            .available_energy = 80.0,
            .lifecycle_allowed = true,
            .density_allowed = true,
            .timer_ready = true,
            .energy_ready = true,
            .feeding_ready = true,
            .ready = true,
        });

    RuntimeAiState ai_state;
    SimulationContext context(
        registry, 1.0 / 60.0, 17.0 / 60.0, 17, FramePhase::Decide,
        nullptr, &world, &ai_state);
    context.prepare_caches();
    context.begin_ai_tick();
    BrainInferenceSystem brain(
        fixture.storage(),
        BrainInferenceSystem::Timing{
            .interval_ticks = 1, .bucket_salt = 7, .max_perception_age_s = 0.25});
    brain.tick(context);

    const auto* decision = ai_state.decisions.try_get(creature);
    ASSERT_NE(decision, nullptr);
    EXPECT_TRUE(decision->valid);
    EXPECT_TRUE(decision->courtship);
}

TEST(ReproductionDeterminism, ReserveHorizonGeneSetsProtectedReserveUpToSixTenthsOfMaxEnergy) {
    // Required energy = protected reserve + parent share; only the reserve depends on the horizon.
    const auto required_energy = [](double horizon_s) {
        SimulationFixture fixture;
        auto& registry = fixture.app().registry();
        const entt::entity parent = fixture.spawn_herbivore(Vec3{0, 0, 0}, fixture.create_test_genome(33333));
        mark_reproductively_mature(registry, parent);
        registry.get<ReproductionComponent>(parent).reserve_horizon_s = horizon_s;
        ReproductionSystem system(fixture.storage(), ReproConfig{}, 12345);
        SimulationContext context(registry, 0.016, 0.0);
        system.tick(context);
        return std::pair{registry.get<ReproductionReadinessComponent>(parent).required_energy,
                         registry.get<MetabolismComponent>(parent).max_energy};
    };
    const auto [at_zero, max_energy] = required_energy(0.0);
    const auto [at_150, unused_a] = required_energy(150.0);
    const auto [at_huge, unused_b] = required_energy(1.0e6);
    EXPECT_GT(at_150, at_zero);
    EXPECT_NEAR(at_huge - at_zero, 0.6 * max_energy, 1e-9);
}

TEST(ReproductionDeterminism, ReserveHorizonGeneInheritsFromAParentAndMutatesReflectedAtZero) {
    SimulationFixture fixture;
    evolution::genome::GenomeT a;
    fixture.storage().get(fixture.create_test_genome(44444))->UnPackTo(&a);
    evolution::genome::GenomeT b;
    fixture.storage().get(fixture.create_test_genome(55555))->UnPackTo(&b);

    ReproConfig config;
    EXPECT_EQ(mutate(a, config, 1).reserve_horizon_s, -1.0f);  // legacy genome gains no gene

    a.reserve_horizon_s = 10.0f;
    b.reserve_horizon_s = 20.0f;
    config.reserve_horizon_mutation_sd_s = 0.0;
    std::unordered_set<float> inherited;
    for (std::uint64_t seed = 1; seed <= 64; ++seed) {
        const float child = crossover(a, b, config, seed).reserve_horizon_s;
        EXPECT_TRUE(child == 10.0f || child == 20.0f);
        inherited.insert(child);
        EXPECT_EQ(mutate(a, config, seed).reserve_horizon_s, 10.0f);
    }
    EXPECT_EQ(inherited.size(), 2U);

    config.reserve_horizon_mutation_sd_s = 50.0;
    a.reserve_horizon_s = 1.0f;
    bool changed = false;
    for (std::uint64_t seed = 1; seed <= 64; ++seed) {
        const float mutated = mutate(a, config, seed).reserve_horizon_s;
        EXPECT_GE(mutated, 0.0f);
        changed = changed || mutated != 1.0f;
    }
    EXPECT_TRUE(changed);
}

