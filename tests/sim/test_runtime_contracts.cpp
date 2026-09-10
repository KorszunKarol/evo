#include <algorithm>
#include <cmath>
#include <memory>

#include <gtest/gtest.h>

#include "evolution/sim/brain_inference_system.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/service_adapters.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/temporal_bucketer.h"
#include "genome_generated.h"
#include "test_fixtures.h"

using namespace evolution::sim;
using namespace evolution::sim::test;

class RuntimeContractsFixture final : public SimulationFixture {
public:
    void Initialize() { SetUp(); }
};

namespace {

evolution::genetics::GenomeId create_evornn_genome(evolution::genetics::GenomeStorage& storage) {
    for (std::uint64_t seed = 1; seed < 500; ++seed) {
        const auto id = storage.create_random(1'200'000 + seed);
        const auto* genome = storage.get(id);
        if (genome != nullptr && genome->brain_kind() == evolution::genome::BrainKind::EvoRnn) {
            return id;
        }
    }
    return 0;
}

void refresh_derived_state(entt::registry& registry, SimulationWorld* world = nullptr) {
    DerivedStateRefreshSystem refresh;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, world);
    refresh.tick(context);
}

}  // namespace

TEST(RuntimeContracts, WorldTimeFromSimulationApp) {
    SimulationApp app;
    EXPECT_EQ(app.tick_count(), 0u);
    app.tick();
    EXPECT_EQ(app.tick_count(), 1u);
    EXPECT_GT(app.simulation_time(), 0.0);
}

TEST(RuntimeContracts, SimulationAppCapturesRuntimePerformanceSnapshot) {
    SimulationConfig config{};
    config.jobs.worker_count = 1;
    config.performance.summary_interval_ticks = 100;
    SimulationApp app(config);

    app.tick();

    const auto& snapshot = app.latest_performance();
    EXPECT_EQ(snapshot.tick, 0u);
    EXPECT_EQ(snapshot.jobs.worker_count, 1U);
    EXPECT_GE(snapshot.frame_ms, 0.0);
}

TEST(RuntimeContracts, EvoRnnPhenotypeBuildsAndRunsBrainInference) {
    entt::registry registry;
    evolution::genetics::GenomeStorage storage;
    SimulationWorld world(registry);
    const auto genome_id = create_evornn_genome(storage);
    ASSERT_NE(genome_id, 0U);

    const auto entity = registry.create();
    const auto build = evolution::genetics::PhenotypeBuilder::build(genome_id, registry, entity, storage, &world);
    ASSERT_TRUE(build.ok) << build.msg;
    const bool has_memory_components =
        registry.all_of<BrainRuntimeMemoryComponent, BrainOptionStateComponent, PatchMemoryComponent>(entity);
    ASSERT_TRUE(has_memory_components);
    auto& brain = registry.get<BrainComponent>(entity);
    EXPECT_EQ(brain.kind, BrainComponent::Kind::EvoRnn);
    brain.update_interval = 0.0;

    auto& transform = registry.get<TransformComponent>(entity);
    transform.position = Vec3{2.0, 0.0, 2.0};
    registry.get<MetabolismComponent>(entity).energy =
        registry.get<MetabolismComponent>(entity).max_energy * 0.35;
    registry.get<HeadingComponent>(entity).forward = Vec3{1.0, 0.0, 0.0};

    const auto plant = registry.create();
    registry.emplace<TransformComponent>(plant, TransformComponent{Vec3{4.0, 0.0, 2.0}});
    registry.emplace<PlantComponent>(plant).energy = 10.0;

    SimulationContext refresh_context(registry, 0.1, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
    DerivedStateRefreshSystem refresh;
    refresh.tick(refresh_context);

    SimulationContext decide_context(registry, 0.1, 0.0, 0, FramePhase::Decide, nullptr, &world);
    BrainInferenceSystem brain_system(
        storage,
        BrainInferenceSystem::ForagingScaffoldMode::InputOnly,
        BrainInferenceSystem::Timing{.interval_ticks = 1, .bucket_salt = 7, .max_perception_age_s = 0.25});
    brain_system.tick(decide_context);

    const auto* decision = decide_context.decisions().try_get(entity);
    ASSERT_NE(decision, nullptr);
    EXPECT_TRUE(decision->valid);
    const auto& runtime = registry.get<BrainRuntimeMemoryComponent>(entity);
    const bool any_hidden_nonzero = std::any_of(runtime.hidden.begin(), runtime.hidden.end(), [](double value) {
        return std::abs(value) > 1e-6;
    });
    EXPECT_TRUE(any_hidden_nonzero);
    const auto& option = registry.get<BrainOptionStateComponent>(entity);
    EXPECT_GE(option.forage_here, 0.0);
    EXPECT_LE(option.forage_here, 1.0);
}

TEST(RuntimeContracts, EvoRnnCognitionAblationsRemoveRuntimeComponents) {
    entt::registry registry;
    evolution::genetics::GenomeStorage storage;
    SimulationWorld world(registry);
    EvolutionTuning tuning{};
    tuning.enable_personal_patch_memory = false;
    tuning.enable_option_persistence = false;
    world.set_evolution_tuning(std::make_unique<EvolutionTuning>(tuning));

    const auto genome_id = create_evornn_genome(storage);
    ASSERT_NE(genome_id, 0U);

    const auto entity = registry.create();
    const auto build = evolution::genetics::PhenotypeBuilder::build(genome_id, registry, entity, storage, &world);
    ASSERT_TRUE(build.ok) << build.msg;
    const bool has_runtime_prediction =
        registry.all_of<BrainRuntimeMemoryComponent, BrainPredictionMemoryComponent>(entity);
    EXPECT_TRUE(has_runtime_prediction);
    EXPECT_FALSE(registry.all_of<BrainOptionStateComponent>(entity));
    EXPECT_FALSE(registry.all_of<PatchMemoryComponent>(entity));
}

TEST(RuntimeContracts, SoilGridFieldSampleAndConsume) {
    SoilConfig config{};
    config.width_cells = 8;
    config.height_cells = 8;
    config.cell_size = 1.0;
    config.baseline_nutrient = 5.0F;
    SoilGrid grid(config);
    SoilGridField field(&grid);

    const double before = field.sample_nutrient(2.0, 3.0);
    field.consume_nutrient(2.0, 3.0, 1.25);
    const double after = field.sample_nutrient(2.0, 3.0);

    EXPECT_GT(before, after);
}

TEST(RuntimeContracts, SoilVolumeFieldSampleAndConsume) {
    SoilVolumeConfig config{};
    config.width = 8;
    config.height = 4;
    config.depth = 8;
    config.voxel_size = 1.0;
    SoilVolume volume(config);
    volume.at(2, 0, 3).nitrogen = 4.0F;
    SoilVolumeField field(&volume);

    const double before = field.sample_nutrient(2.0, 3.0);
    field.consume_nutrient(2.0, 3.0, 1.5);
    const double after = field.sample_nutrient(2.0, 3.0);

    EXPECT_GT(before, after);
}

TEST(RuntimeContracts, SoilGridParallelDiffuseMatchesSerial) {
    SoilConfig config{};
    config.width_cells = 17;
    config.height_cells = 13;
    config.cell_size = 1.0;
    config.baseline_nutrient = 3.0F;
    config.max_nutrient = 20.0F;
    config.diffusion_rate = 0.2F;
    SoilGrid serial(config);
    SoilGrid parallel(config);

    for (int z = 0; z < config.height_cells; ++z) {
        for (int x = 0; x < config.width_cells; ++x) {
            const float value = static_cast<float>((x * 7 + z * 11) % 19);
            serial.at(x, z) = value;
            parallel.at(x, z) = value;
        }
    }

    JobSystem jobs(JobSystemConfig{.worker_count = 3});
    serial.diffuse(0.1);
    parallel.diffuse(0.1, jobs);

    for (int z = 0; z < config.height_cells; ++z) {
        for (int x = 0; x < config.width_cells; ++x) {
            EXPECT_FLOAT_EQ(parallel.at(x, z), serial.at(x, z));
        }
    }
}

TEST(RuntimeContracts, SoilGridParallelRegenerateMatchesSerial) {
    SoilConfig config{};
    config.width_cells = 19;
    config.height_cells = 11;
    config.cell_size = 1.0;
    config.baseline_nutrient = 4.0F;
    config.max_nutrient = 20.0F;
    config.regeneration_rate = 0.4F;
    SoilGrid serial(config);
    SoilGrid parallel(config);

    for (int z = 0; z < config.height_cells; ++z) {
        for (int x = 0; x < config.width_cells; ++x) {
            const float value = static_cast<float>((x * 5 + z * 3) % 13) * 0.5F;
            serial.at(x, z) = value;
            parallel.at(x, z) = value;
        }
    }

    JobSystem jobs(JobSystemConfig{.worker_count = 4});
    serial.regenerate(0.25);
    parallel.regenerate(0.25, jobs);

    for (int z = 0; z < config.height_cells; ++z) {
        for (int x = 0; x < config.width_cells; ++x) {
            EXPECT_FLOAT_EQ(parallel.at(x, z), serial.at(x, z));
        }
    }
}

TEST(RuntimeContracts, SoilVolumeParallelDiffuseMatchesSerial) {
    SoilVolumeConfig config{};
    config.width = 256;
    config.height = 16;
    config.depth = 256;
    config.voxel_size = 1.0;
    config.diffusion_rate = 0.12F;
    SoilVolume serial(config);
    SoilVolume parallel(config);

    for (int y = 0; y < config.height; ++y) {
        for (int z = 0; z < config.depth; ++z) {
            for (int x = 0; x < config.width; ++x) {
                const float value = 1.0F + static_cast<float>((x * 3 + y * 5 + z * 7) % 31) * 0.125F;
                serial.at(x, y, z).nitrogen = value;
                parallel.at(x, y, z).nitrogen = value;
            }
        }
    }

    JobSystem jobs(JobSystemConfig{.worker_count = 4});
    serial.diffuse(0.1);
    parallel.diffuse(0.1, jobs);

    for (int y = 0; y < config.height; ++y) {
        for (int z = 0; z < config.depth; ++z) {
            for (int x = 0; x < config.width; ++x) {
                EXPECT_FLOAT_EQ(parallel.at(x, y, z).nitrogen, serial.at(x, y, z).nitrogen);
            }
        }
    }
}

TEST(RuntimeContracts, SoilVolumeParallelRegenerateMatchesSerial) {
    SoilVolumeConfig config{};
    config.width = 9;
    config.height = 5;
    config.depth = 7;
    config.voxel_size = 1.0;
    SoilVolume serial(config);
    SoilVolume parallel(config);

    for (int y = 0; y < config.height; ++y) {
        for (int z = 0; z < config.depth; ++z) {
            for (int x = 0; x < config.width; ++x) {
                const float value = static_cast<float>((x * 3 + y * 5 + z * 7) % 11) * 0.25F;
                serial.at(x, y, z).nitrogen = value;
                parallel.at(x, y, z).nitrogen = value;
            }
        }
    }

    JobSystem jobs(JobSystemConfig{.worker_count = 3});
    serial.regenerate(0.25, nullptr, 1.0);
    parallel.regenerate(0.25, nullptr, 1.0, jobs);

    for (int y = 0; y < config.height; ++y) {
        for (int z = 0; z < config.depth; ++z) {
            for (int x = 0; x < config.width; ++x) {
                EXPECT_FLOAT_EQ(parallel.at(x, y, z).nitrogen, serial.at(x, y, z).nitrogen);
            }
        }
    }
}

TEST(RuntimeContracts, PlantSpatialQueryAdapterFindsNearbyPlant) {
    RuntimeContractsFixture fixture;
    fixture.Initialize();
    auto& registry = fixture.app().registry();

    const entt::entity plant = fixture.spawn_plant(Vec3{10.0, 0.0, 10.0}, 0, 10.0);
    refresh_derived_state(registry, &fixture.app().world());
    auto* index = fixture.app().world().plant_spatial_index();
    ASSERT_NE(index, nullptr);

    PlantSpatialQueryAdapter adapter(index, &registry);
    const auto near = adapter.query_radius(10.0, 10.0, 2.0);
    const auto far = adapter.query_radius(100.0, 100.0, 2.0);

    EXPECT_FALSE(near.empty());
    EXPECT_NE(std::find(near.begin(), near.end(), plant), near.end());
    EXPECT_TRUE(far.empty());
}

TEST(RuntimeContracts, BrainInferenceStaggeringKeepsCachedDecisionAndAgesIt) {
    RuntimeContractsFixture fixture;
    fixture.Initialize();
    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();

    const auto genome_id = fixture.create_test_genome(424242);
    const entt::entity creature = fixture.spawn_herbivore(Vec3{0.0, 0.0, 0.0}, genome_id);

    RuntimeAiState ai_state;
    constexpr std::uint32_t kInterval = 3;
    constexpr std::uint32_t kSalt = 0xB0A17U;
    const std::size_t due_tick =
        TemporalBucketer::bucket_for_entity(creature, registry.try_get<GenomeHandleComponent>(creature), kInterval, kSalt);
    const std::size_t skipped_tick = due_tick + 1;

    BrainInferenceSystem system(fixture.storage(),
                                false,
                                BrainInferenceSystem::Timing{
                                    .interval_ticks = kInterval,
                                    .bucket_salt = kSalt,
                                    .max_perception_age_s = 0.25,
                                });

    SimulationContext due_context(registry,
                                  1.0 / 60.0,
                                  static_cast<double>(due_tick) / 60.0,
                                  due_tick,
                                  FramePhase::Decide,
                                  nullptr,
                                  &world,
                                  &ai_state);
    due_context.prepare_caches();
    due_context.begin_ai_tick();
    system.tick(due_context);

    const auto* fresh = ai_state.decisions.try_get(creature);
    ASSERT_NE(fresh, nullptr);
    EXPECT_TRUE(fresh->valid);
    EXPECT_TRUE(fresh->fresh_this_tick);
    EXPECT_EQ(fresh->last_update_tick, due_tick);
    EXPECT_DOUBLE_EQ(fresh->age_s, 0.0);

    SimulationContext skipped_context(registry,
                                      1.0 / 60.0,
                                      static_cast<double>(skipped_tick) / 60.0,
                                      skipped_tick,
                                      FramePhase::Decide,
                                      nullptr,
                                      &world,
                                      &ai_state);
    skipped_context.prepare_caches();
    skipped_context.begin_ai_tick();
    system.tick(skipped_context);

    const auto* cached = ai_state.decisions.try_get(creature);
    ASSERT_NE(cached, nullptr);
    EXPECT_TRUE(cached->valid);
    EXPECT_FALSE(cached->fresh_this_tick);
    EXPECT_EQ(cached->last_update_tick, due_tick);
    EXPECT_NEAR(cached->age_s, 1.0 / 60.0, 1e-12);
}

TEST(RuntimeContracts, SelectedRecurrentModulesComposeStateInOrderAcrossTicks) {
    entt::registry registry;
    evolution::genetics::GenomeStorage storage;
    SimulationWorld world(registry);
    const auto original = create_evornn_genome(storage);
    ASSERT_NE(original, 0U);
    std::unique_ptr<evolution::genome::GenomeT> genome(storage.get(original)->UnPack());
    genome->modules.clear();
    genome->gating.reset();
    for (const float bias : {0.4F, 10.0F, -0.2F}) {
        auto module = std::make_unique<evolution::genome::BrainModuleT>();
        module->kind = evolution::genome::BrainKind::EvoRnn;
        auto& rnn = module->evornn = std::make_unique<evolution::genome::EvoRnnT>();
        rnn->input_count = 1;
        rnn->hidden_count = 1;
        rnn->output_count = 16;
        rnn->update_rate_hz = 60.0F;
        rnn->input_weights.assign(1, 0.0F);
        rnn->recurrent_weights.assign(1, 0.0F);
        rnn->gate_input_weights.assign(1, 0.0F);
        rnn->gate_hidden_weights.assign(1, 0.0F);
        rnn->hidden_biases.assign(1, bias);
        rnn->gate_biases.assign(1, 0.0F);
        rnn->output_weights.assign(32, 0.0F);
        rnn->output_biases.assign(16, 0.0F);
        genome->modules.push_back(std::move(module));
    }
    const auto id = storage.insert(std::move(*genome));
    ASSERT_NE(id, 0U);
    const auto entity = registry.create();
    const auto built = evolution::genetics::PhenotypeBuilder::build(id, registry, entity, storage, &world);
    ASSERT_TRUE(built.ok) << built.msg;
    registry.get<BrainComponent>(entity).update_interval = 0.0;
    registry.get<LifecycleComponent>(entity).gate_multipliers = {1.0, 0.0, 1.0};
    auto& runtime = registry.get_or_emplace<BrainRuntimeMemoryComponent>(entity);
    runtime.hidden.fill(0.0);
    runtime.hidden[0] = 0.125;
    runtime.hidden[1] = 0.75;
    BrainInferenceSystem system(storage, BrainInferenceSystem::ForagingScaffoldMode::Off);
    double expected = 0.125;
    for (std::uint64_t tick = 0; tick < 3; ++tick) {
        SimulationContext context(registry, 1.0 / 60.0, tick / 60.0, tick,
                                  FramePhase::Decide, nullptr, &world);
        system.tick(context);
        // Zero gate logits give update=1/2. The middle module is closed;
        // the last module must consume the first module's newly written state.
        expected = 0.5 * expected + 0.5 * std::tanh(static_cast<double>(0.4F));
        expected = 0.5 * expected + 0.5 * std::tanh(static_cast<double>(-0.2F));
        EXPECT_DOUBLE_EQ(runtime.hidden[0], expected);
        EXPECT_DOUBLE_EQ(runtime.hidden[1], 0.75);
    }
}
