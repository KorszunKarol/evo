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

    auto mlp = std::make_unique<evolution::genome::MLPT>();
    mlp->input_count = 150;
    mlp->output_count = 16;
    mlp->update_rate_hz = 60.0f;
    mlp->weights.assign(static_cast<std::size_t>(mlp->input_count) * mlp->output_count, 0.0f);
    mlp->biases.assign(mlp->output_count, 0.0f);
    constexpr std::size_t kEatOutput = 3;
    constexpr std::size_t kReproductionReadinessInput = 130;
    mlp->biases[kEatOutput] = -1.0f;
    mlp->weights[kEatOutput * static_cast<std::size_t>(mlp->input_count) +
                 kReproductionReadinessInput] = 2.0f;
    genome.brain_kind = evolution::genome::BrainKind::MLP;
    genome.mlp = std::move(mlp);
    return storage.insert(std::move(genome));
}

[[nodiscard]] std::vector<GenomeId> run_asexual_sequence(std::size_t entity_padding) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();
    for (std::size_t i = 0; i < entity_padding; ++i) {
        (void)registry.create();
    }

    const GenomeId parent_genome = fixture.create_test_genome(11111);
    const entt::entity parent = fixture.spawn_herbivore(Vec3{0, 0, 0}, parent_genome);
    registry.emplace_or_replace<EntityStableIdComponent>(
        parent, EntityStableIdComponent{.id = 101});
    mark_reproductively_mature(registry, parent);

    ReproductionSystem system(fixture.storage(), sequence_test_config(), 12345);
    system.set_asexual_fallback(true);

    std::vector<GenomeId> offspring;
    for (std::uint64_t birth = 0; birth < 2; ++birth) {
        auto& reproduction = registry.get<ReproductionComponent>(parent);
        reproduction.timer = 0.0;
        registry.get<MetabolismComponent>(parent).energy = 10000.0;

        const auto previous_entities = genome_entity_ids(registry);
        SimulationContext context(registry, 0.016, static_cast<double>(birth));
        system.tick(context);
        append_new_genome_ids(registry, previous_entities, offspring);

        EXPECT_EQ(offspring.size(), birth + 1);
        EXPECT_EQ(registry.get<ReproductionComponent>(parent).successful_birth_sequence,
                  birth + 1);
    }
    return offspring;
}

[[nodiscard]] std::vector<GenomeId> run_sexual_sequence(std::size_t entity_padding) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();
    for (std::size_t i = 0; i < entity_padding; ++i) {
        (void)registry.create();
    }

    const GenomeId parent_a_genome = fixture.create_test_genome(11111);
    const GenomeId parent_b_genome = fixture.create_test_genome(22222);
    const entt::entity parent_a =
        fixture.spawn_herbivore(Vec3{0, 0, 0}, parent_a_genome);
    const entt::entity parent_b =
        fixture.spawn_herbivore(Vec3{1, 0, 0}, parent_b_genome);
    registry.emplace_or_replace<EntityStableIdComponent>(
        parent_a, EntityStableIdComponent{.id = 201});
    registry.emplace_or_replace<EntityStableIdComponent>(
        parent_b, EntityStableIdComponent{.id = 202});
    mark_reproductively_mature(registry, parent_a);
    mark_reproductively_mature(registry, parent_b);

    ReproductionSystem system(fixture.storage(), sequence_test_config(), 12345);

    std::vector<GenomeId> offspring;
    for (std::uint64_t birth = 0; birth < 2; ++birth) {
        for (const entt::entity parent : {parent_a, parent_b}) {
            auto& reproduction = registry.get<ReproductionComponent>(parent);
            reproduction.timer = 0.0;
            registry.get<MetabolismComponent>(parent).energy = 10000.0;
        }

        const auto previous_entities = genome_entity_ids(registry);
        SimulationContext context(registry, 0.016, static_cast<double>(birth));
        system.tick(context);
        append_new_genome_ids(registry, previous_entities, offspring);

        EXPECT_EQ(offspring.size(), birth + 1);
        EXPECT_EQ(registry.get<ReproductionComponent>(parent_a).successful_birth_sequence,
                  birth + 1);
        EXPECT_EQ(registry.get<ReproductionComponent>(parent_b).successful_birth_sequence,
                  birth + 1);
    }
    return offspring;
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

TEST(ReproductionDeterminism, AsexualOffspringAdvanceDeterministicParentSequence) {
    const std::vector<GenomeId> first_run = run_asexual_sequence(0);
    const std::vector<GenomeId> second_run = run_asexual_sequence(3);

    ASSERT_EQ(first_run.size(), 2U);
    ASSERT_EQ(second_run.size(), 2U);
    EXPECT_NE(first_run[0], first_run[1]);
    EXPECT_EQ(first_run, second_run);
}

TEST(ReproductionDeterminism, SexualOffspringAdvanceDeterministicPairSequence) {
    const std::vector<GenomeId> first_run = run_sexual_sequence(0);
    const std::vector<GenomeId> second_run = run_sexual_sequence(3);

    ASSERT_EQ(first_run.size(), 2U);
    ASSERT_EQ(second_run.size(), 2U);
    EXPECT_NE(first_run[0], first_run[1]);
    EXPECT_EQ(first_run, second_run);
}

TEST(ReproductionDeterminism, EnergyCostDeducted) {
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
    const double initial_energy_a = 1000.0;
    const double initial_energy_b = 1000.0;
    metab_a.energy = initial_energy_a;
    metab_b.energy = initial_energy_b;

    ReproductionSystem repro_system(fixture.storage(), config, global_seed);
    SimulationContext context(registry, 0.016, 0.0);

    const std::size_t initial_entities = registry.storage<entt::entity>().in_use();

    repro_system.tick(context);

    // Energy should be deducted
    EXPECT_LT(metab_a.energy, initial_energy_a);
    EXPECT_LT(metab_b.energy, initial_energy_b);

    // Offspring should be created
    EXPECT_GT(registry.storage<entt::entity>().in_use(), initial_entities);

    bool found_child = false;
    auto child_view = registry.view<GenomeHandleComponent, MetabolismComponent>();
    for (auto entity : child_view) {
        if (entity == parent_a || entity == parent_b) {
            continue;
        }
        found_child = true;
        const auto& child_metabolism = child_view.get<MetabolismComponent>(entity);
        EXPECT_NEAR(child_metabolism.energy, child_metabolism.max_energy * 0.45, 1e-5)
            << "Offspring starting energy should come from child-centric parent investment";
        EXPECT_LE(child_metabolism.energy, child_metabolism.max_energy);
    }
    EXPECT_TRUE(found_child);
}

TEST(ReproductionDeterminism, CooldownRespected) {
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

    const std::size_t initial_count = registry.storage<entt::entity>().in_use();

    // First reproduction
    SimulationContext context1(registry, 0.016, 0.0);
    repro_system.tick(context1);

    const std::size_t after_first = registry.storage<entt::entity>().in_use();
    EXPECT_GT(after_first, initial_count);

    // Immediately try again - should be blocked by cooldown
    SimulationContext context2(registry, 0.016, 0.016);
    repro_system.tick(context2);

    const std::size_t after_second = registry.storage<entt::entity>().in_use();
    EXPECT_EQ(after_second, after_first) << "Cooldown should prevent immediate reproduction";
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

TEST(ReproductionDeterminism, FreezeEvolutionClonesOneParentGenome) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();

    const std::uint64_t global_seed = 12345;
    ReproConfig config{};

    const GenomeId parent_a_id = fixture.create_test_genome(11111);
    const GenomeId parent_b_id = fixture.create_test_genome(22222);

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

    registry.get<MetabolismComponent>(parent_a).energy = 1000.0;
    registry.get<MetabolismComponent>(parent_b).energy = 1000.0;

    ReproductionSystem repro_system(fixture.storage(), config, global_seed);
    repro_system.set_freeze_evolution(true);
    SimulationContext context(registry, 0.016, 0.0);
    repro_system.tick(context);

    bool found_child = false;
    auto view = registry.view<GenomeHandleComponent>();
    for (auto entity : view) {
        if (entity == parent_a || entity == parent_b) {
            continue;
        }
        found_child = true;
        const auto& handle = view.get<GenomeHandleComponent>(entity);
        EXPECT_EQ(handle.id, parent_a_id);
    }
    EXPECT_TRUE(found_child);
}

TEST(ReproductionDeterminism, RealizedChildIsFundedAtomicallyFromUsableParentalEnergy) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();

    const GenomeId genome_a = fixture.create_test_genome(11111);
    const GenomeId genome_b = fixture.create_test_genome(22222);
    entt::entity smaller = fixture.spawn_herbivore(Vec3{0, 0, 0}, genome_a);
    entt::entity larger = fixture.spawn_herbivore(Vec3{1, 0, 0}, genome_b);
    if (registry.get<MetabolismComponent>(smaller).max_energy >
        registry.get<MetabolismComponent>(larger).max_energy) {
        std::swap(smaller, larger);
    }
    mark_reproductively_mature(registry, smaller);
    mark_reproductively_mature(registry, larger);

    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->sexual_offspring_start_energy_fraction = 0.40;
    fixture.app().world().set_evolution_tuning(std::move(tuning));

    const double smaller_max = registry.get<MetabolismComponent>(smaller).max_energy;
    const double larger_max = registry.get<MetabolismComponent>(larger).max_energy;
    ASSERT_LT(smaller_max, larger_max);

    for (const entt::entity parent : {smaller, larger}) {
        auto& reproduction = registry.get<ReproductionComponent>(parent);
        reproduction.timer = 0.0;
        reproduction.mate_radius = 10.0;
        const double max_energy = registry.get<MetabolismComponent>(parent).max_energy;
        registry.get<MetabolismComponent>(parent).energy = 0.31 * max_energy;
    }

    const double opening_parent_storage = 0.31 * (smaller_max + larger_max);
    const double realized_target = 0.40 * larger_max;

    ReproductionSystem system(fixture.storage(), ReproConfig{}, 12345);
    system.set_freeze_evolution(true);
    SimulationContext context(registry,
                              0.016,
                              0.0,
                              0,
                              FramePhase::ResolveEcology,
                              nullptr,
                              &fixture.app().world());
    system.tick(context);

    entt::entity child = entt::null;
    for (const entt::entity entity : registry.view<GenomeHandleComponent>()) {
        if (entity != smaller && entity != larger) {
            ASSERT_TRUE(child == entt::null);
            child = entity;
        }
    }
    ASSERT_FALSE(child == entt::null);
    EXPECT_EQ(registry.get<GenomeHandleComponent>(child).id,
              registry.get<GenomeHandleComponent>(larger).id);
    const double actual_parent_debit =
        opening_parent_storage -
        registry.get<MetabolismComponent>(smaller).energy -
        registry.get<MetabolismComponent>(larger).energy;
    EXPECT_GT(actual_parent_debit, 0.0);
    EXPECT_LT(actual_parent_debit, realized_target);
    EXPECT_LE(0.31 * smaller_max - registry.get<MetabolismComponent>(smaller).energy,
              0.5 * realized_target + 1e-8);
    EXPECT_LE(0.31 * larger_max - registry.get<MetabolismComponent>(larger).energy,
              0.5 * realized_target + 1e-8);
    EXPECT_NEAR(registry.get<MetabolismComponent>(child).energy,
                actual_parent_debit,
                1e-8);

    double closing_storage = registry.get<MetabolismComponent>(child).energy;
    for (const entt::entity parent : {smaller, larger}) {
        closing_storage += registry.get<MetabolismComponent>(parent).energy;
        EXPECT_GT(registry.get<ReproductionComponent>(parent).timer, 0.0);
        EXPECT_EQ(registry.get<ReproductionComponent>(parent).successful_birth_sequence, 1U);
    }
    EXPECT_NEAR(closing_storage, opening_parent_storage, 1e-8);
}

TEST(ReproductionDeterminism, OffspringCountIncremented) {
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

    auto& fitness_a = registry.get<FitnessComponent>(parent_a);
    auto& fitness_b = registry.get<FitnessComponent>(parent_b);
    const std::uint32_t initial_offspring_a = fitness_a.offspring_count;
    const std::uint32_t initial_offspring_b = fitness_b.offspring_count;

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

    EXPECT_GT(fitness_a.offspring_count, initial_offspring_a);
    EXPECT_GT(fitness_b.offspring_count, initial_offspring_b);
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

TEST(ReproductionDeterminism, BrainAttributedRecentFeedGateAllowsBrainFedParents) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();

    const GenomeId parent_id = fixture.create_test_genome(22222);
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
        experience.record_successful_feed(8, ActionSource::Brain);
    }

    ReproductionSystem repro_system(fixture.storage(), ReproConfig{}, 12345);
    repro_system.set_min_successful_feeds(1);
    repro_system.set_recent_successful_feed_gate(1, 4);
    repro_system.set_require_brain_attributed_feeds(true);

    const std::size_t initial_count = registry.storage<entt::entity>().in_use();
    SimulationContext context(registry, 0.016, 0.0, 10, FramePhase::ResolveEcology, nullptr);
    repro_system.tick(context);

    EXPECT_GT(registry.storage<entt::entity>().in_use(), initial_count);
}

TEST(ReproductionDeterminism, PublishesActualReadinessWhenLegacyThresholdDisagrees) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();

    const GenomeId parent_id = fixture.create_test_genome(33333);
    const entt::entity parent = fixture.spawn_herbivore(Vec3{0, 0, 0}, parent_id);
    mark_reproductively_mature(registry, parent);
    auto& reproduction = registry.get<ReproductionComponent>(parent);
    reproduction.timer = 0.0;
    reproduction.energy_threshold = 1.0e12;
    registry.get<MetabolismComponent>(parent).energy = 1000.0;

    ReproductionSystem system(fixture.storage(), ReproConfig{}, 12345);
    system.set_asexual_fallback(false);
    SimulationContext context(
        registry, 0.016, 0.0, 17, FramePhase::ResolveEcology, nullptr);
    system.tick(context);

    const auto& readiness = registry.get<ReproductionReadinessComponent>(parent);
    EXPECT_EQ(readiness.evaluation_tick, 17U);
    EXPECT_TRUE(readiness.lifecycle_allowed);
    EXPECT_TRUE(readiness.density_allowed);
    EXPECT_TRUE(readiness.timer_ready);
    EXPECT_TRUE(readiness.energy_ready);
    EXPECT_TRUE(readiness.feeding_ready);
    EXPECT_TRUE(readiness.ready);
    EXPECT_GT(readiness.required_energy, 0.0);
    EXPECT_DOUBLE_EQ(readiness.available_energy, 1000.0);
    EXPECT_GT(readiness.available_energy, readiness.required_energy);
}

TEST(ReproductionDeterminism, SurvivalReserveTracksExpenditureHorizonNotCapacityFraction) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();

    const GenomeId genome_id = fixture.create_test_genome(515151);
    const entt::entity low_capacity =
        fixture.spawn_herbivore(Vec3{0, 0, 0}, genome_id);
    const entt::entity high_capacity =
        fixture.spawn_herbivore(Vec3{100, 0, 0}, genome_id);
    mark_reproductively_mature(registry, low_capacity);
    mark_reproductively_mature(registry, high_capacity);

    auto& low_metabolism = registry.get<MetabolismComponent>(low_capacity);
    auto& high_metabolism = registry.get<MetabolismComponent>(high_capacity);
    low_metabolism.max_energy = 200.0;
    high_metabolism.max_energy = 2000.0;
    low_metabolism.energy = 1000.0;
    high_metabolism.energy = 1000.0;
    low_metabolism.basal_rate = 0.10;
    high_metabolism.basal_rate = 0.20;
    registry.get<ReproductionComponent>(low_capacity).timer = 0.0;
    registry.get<ReproductionComponent>(high_capacity).timer = 0.0;

    ReproductionSystem system(fixture.storage(), ReproConfig{}, 12345);
    system.set_asexual_fallback(false);
    system.set_recent_successful_feed_gate(0, 1200);
    SimulationContext context(registry,
                              1.0 / 60.0,
                              0.0,
                              17,
                              FramePhase::ResolveEcology,
                              nullptr,
                              &fixture.app().world());
    system.tick(context);

    const auto& low =
        registry.get<ReproductionReadinessComponent>(low_capacity);
    const auto& high =
        registry.get<ReproductionReadinessComponent>(high_capacity);
    ASSERT_TRUE(low.ready);
    ASSERT_TRUE(high.ready);
    EXPECT_NEAR(high.required_energy - low.required_energy, 2.0, 1e-9);
    EXPECT_LT(std::abs(high.required_energy - low.required_energy),
              0.01 * (high_metabolism.max_energy - low_metabolism.max_energy));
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
    EXPECT_TRUE(decision->eat);
    EXPECT_EQ(decision->eat_source, ActionSource::Brain);
}

TEST(ReproductionDeterminism, EnergyBlockedRetriesProduceTheSameChildAsAFirstFundedAttempt) {
    // Blocked attempts cache the child's energy need instead of rebuilding the
    // child each tick; once funded, the pair must still produce the same child.
    const auto run = [](int blocked_ticks) {
        SimulationFixture fixture;
        auto& registry = fixture.app().registry();
        const entt::entity parent_a =
            fixture.spawn_herbivore(Vec3{0, 0, 0}, fixture.create_test_genome(11111));
        const entt::entity parent_b =
            fixture.spawn_herbivore(Vec3{1, 0, 0}, fixture.create_test_genome(22222));
        registry.emplace_or_replace<EntityStableIdComponent>(parent_a, EntityStableIdComponent{.id = 301});
        registry.emplace_or_replace<EntityStableIdComponent>(parent_b, EntityStableIdComponent{.id = 302});
        mark_reproductively_mature(registry, parent_a);
        mark_reproductively_mature(registry, parent_b);
        ReproductionSystem system(fixture.storage(), sequence_test_config(), 12345);

        std::vector<GenomeId> offspring;
        for (int tick = 0; tick <= blocked_ticks; ++tick) {
            for (const entt::entity parent : {parent_a, parent_b}) {
                registry.get<ReproductionComponent>(parent).timer = 0.0;
                // Half the published requirement still attracts the mate but
                // cannot fund the child, so the pair retries while blocked.
                const auto* readiness = registry.try_get<ReproductionReadinessComponent>(parent);
                registry.get<MetabolismComponent>(parent).energy =
                    tick == blocked_ticks ? 10000.0
                    : readiness != nullptr ? 0.5 * readiness->required_energy
                                           : 1.0;
            }
            const auto previous_entities = genome_entity_ids(registry);
            SimulationContext context(registry, 0.016, static_cast<double>(tick));
            system.tick(context);
            append_new_genome_ids(registry, previous_entities, offspring);
            EXPECT_EQ(offspring.size(), tick < blocked_ticks ? 0U : 1U);
        }
        return offspring;
    };

    const auto funded_first = run(0);
    const auto funded_after_retries = run(4);
    ASSERT_EQ(funded_first.size(), 1U);
    ASSERT_EQ(funded_after_retries.size(), 1U);
    EXPECT_EQ(funded_first.front(), funded_after_retries.front());
}

TEST(ReproductionDeterminism, InfectedParentCanTransmitAtBirth) {
    SimulationFixture fixture;
    auto& registry = fixture.app().registry();
    auto& disease = registry.ctx().emplace<DiseaseConfig>();
    disease.enabled = true;
    disease.vertical_probability = 1.0;
    disease.recognition_midpoint = 1000.0;
    disease.investment_resistance = 0.0;
    const auto parent_genome = fixture.create_test_genome(11111);
    const auto parent = fixture.spawn_herbivore(Vec3{0, 0, 0}, parent_genome);
    mark_reproductively_mature(registry, parent);
    registry.get<ReproductionComponent>(parent).timer = 0.0;
    registry.get<MetabolismComponent>(parent).energy = 10000.0;
    InfectionComponent infection{};
    infection.strain.antigen = 0xffffffffU;
    infection.load = 1.0;
    registry.emplace<InfectionComponent>(parent, infection);
    ReproductionSystem system(fixture.storage(), ReproConfig{}, 12345);
    system.set_asexual_fallback(true);
    FrameCommandBuffer commands;
    SimulationContext context(registry, 0.016, 0.0, 0,
                              FramePhase::ResolveEcology, &commands, &fixture.app().world());
    system.tick(context);
    // Birth uses the infection present at conception even if the parent recovers
    // before deferred materialization.
    registry.remove<InfectionComponent>(parent);
    commands.apply(registry);
    std::size_t children = 0;
    for (const auto child : registry.view<GenomeHandleComponent>()) {
        if (child == parent) continue;
        ++children;
        EXPECT_TRUE(registry.all_of<InfectionComponent>(child));
        EXPECT_TRUE(registry.all_of<ImmunityComponent>(child));
    }
    EXPECT_EQ(children, 1U);
}

TEST(ReproductionDeterminism, CrossDietPairMatesOnlyWhenCrossDietMatingIsAllowed) {
    for (const bool cross_diet_mating : {true, false}) {
        SimulationFixture fixture;
        auto& registry = fixture.app().registry();
        const entt::entity herbivore =
            fixture.spawn_herbivore(Vec3{0, 0, 0}, fixture.create_test_genome(11111));
        const entt::entity carnivore =
            fixture.spawn_herbivore(Vec3{1, 0, 0}, fixture.create_test_genome(22222));
        registry.emplace_or_replace<DietComponent>(carnivore, DietComponent{DietType::Carnivore});
        registry.emplace_or_replace<CarnivoreTag>(carnivore);
        for (const entt::entity parent : {herbivore, carnivore}) {
            mark_reproductively_mature(registry, parent);
            registry.get<ReproductionComponent>(parent).timer = 0.0;
            registry.get<MetabolismComponent>(parent).energy = 10000.0;
        }

        ReproductionSystem system(fixture.storage(), ReproConfig{}, 12345);
        system.set_cross_diet_mating(cross_diet_mating);
        const auto previous_entities = genome_entity_ids(registry);
        SimulationContext context(registry, 0.016, 0.0);
        system.tick(context);

        std::vector<GenomeId> offspring;
        append_new_genome_ids(registry, previous_entities, offspring);
        EXPECT_EQ(offspring.size(), cross_diet_mating ? 1U : 0U);
        EXPECT_EQ(registry.get<ReproductionComponent>(herbivore).successful_birth_sequence,
                  cross_diet_mating ? 1U : 0U);
    }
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

TEST(ReproductionDeterminism, CourtshipActionPairsOnlyWhenBothBrainsCourt) {
    // {first courts, second courts} -> expected births.
    for (const auto [a_courts, b_courts] : {std::pair{false, false}, std::pair{true, false},
                                           std::pair{true, true}}) {
        SimulationFixture fixture;
        auto& registry = fixture.app().registry();
        const entt::entity a = fixture.spawn_herbivore(Vec3{0, 0, 0}, fixture.create_test_genome(11111));
        const entt::entity b = fixture.spawn_herbivore(Vec3{1, 0, 0}, fixture.create_test_genome(22222));
        for (const auto [parent, courts] : {std::pair{a, a_courts}, std::pair{b, b_courts}}) {
            mark_reproductively_mature(registry, parent);
            registry.get<ReproductionComponent>(parent).timer = 0.0;
            registry.get<MetabolismComponent>(parent).energy = 10000.0;
        }
        ReproductionSystem system(fixture.storage(), ReproConfig{}, 12345);
        system.set_courtship_action(true);
        const auto previous_entities = genome_entity_ids(registry);
        SimulationContext context(registry, 0.016, 0.0);
        context.decisions().get_or_create(a).courtship = a_courts;
        context.decisions().get_or_create(b).courtship = b_courts;
        system.tick(context);
        std::vector<GenomeId> offspring;
        append_new_genome_ids(registry, previous_entities, offspring);
        EXPECT_EQ(offspring.size(), (a_courts && b_courts) ? 1U : 0U) << a_courts << b_courts;
    }
}
