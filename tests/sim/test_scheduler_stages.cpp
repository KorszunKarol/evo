#include <memory>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/plant.h"
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/scheduler.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {
namespace {

class RecordingSystem final : public ISystem {
public:
    RecordingSystem(int id, std::vector<int>* out) : id_(id), out_(out) {}

    void tick(SimulationContext&) override { out_->push_back(id_); }
    [[nodiscard]] std::string_view name() const override { return "recording"; }

private:
    int id_{0};
    std::vector<int>* out_{nullptr};
};

class RecordingDtSystem final : public ISystem {
public:
    explicit RecordingDtSystem(std::vector<double>* out) : out_(out) {}

    void tick(SimulationContext& context) override { out_->push_back(context.effective_dt()); }
    [[nodiscard]] std::string_view name() const override { return "recording_dt"; }

private:
    std::vector<double>* out_{nullptr};
};

class DestroyAtResolveSystem final : public ISystem {
public:
    explicit DestroyAtResolveSystem(entt::entity target) : target_(target) {}

    void tick(SimulationContext& context) override { context.commands().queue_destroy(target_); }
    [[nodiscard]] std::string_view name() const override { return "destroy_at_resolve"; }

private:
    entt::entity target_{entt::null};
};

class AssertEntityStateSystem final : public ISystem {
public:
    AssertEntityStateSystem(entt::entity target, bool expected_alive)
        : target_(target), expected_alive_(expected_alive) {}

    void tick(SimulationContext& context) override {
        EXPECT_EQ(context.registry().valid(target_), expected_alive_);
    }

    [[nodiscard]] std::string_view name() const override { return "assert_entity_state"; }

private:
    entt::entity target_{entt::null};
    bool expected_alive_{false};
};

}  // namespace

TEST(SchedulerStages, StageOrderIsRespected) {
    entt::registry registry;
    SimulationContext context{registry, 1.0 / 60.0, 0.0};
    Scheduler scheduler;
    std::vector<int> order;

    scheduler.add_system(Scheduler::SystemStage::Accounting,
                         std::make_unique<RecordingSystem>(9, &order));
    scheduler.add_system(Scheduler::SystemStage::WorldUpdate,
                         std::make_unique<RecordingSystem>(2, &order));
    scheduler.add_system(Scheduler::SystemStage::RefreshDerivedState,
                         std::make_unique<RecordingSystem>(4, &order));
    scheduler.add_system(Scheduler::SystemStage::Decide,
                         std::make_unique<RecordingSystem>(5, &order));
    scheduler.add_system(Scheduler::SystemStage::ResolvePopulationControl,
                         std::make_unique<RecordingSystem>(6, &order));
    scheduler.add_system(Scheduler::SystemStage::Physics,
                         std::make_unique<RecordingSystem>(7, &order));
    scheduler.add_system(Scheduler::SystemStage::RefreshPopulationState,
                         std::make_unique<RecordingSystem>(8, &order));
    scheduler.add_system(Scheduler::SystemStage::Bootstrap,
                         std::make_unique<RecordingSystem>(1, &order));
    scheduler.add_system(std::make_unique<RecordingSystem>(3, &order));  // default ResolveEcology

    scheduler.tick_systems(context);

    const std::vector<int> expected{1, 2, 4, 5, 3, 7, 8, 6, 9};
    EXPECT_EQ(order, expected);
}

TEST(SchedulerStages, ResolveStageFlushesAtCommitBarrier) {
    entt::registry registry;
    const entt::entity target = registry.create();
    FrameCommandBuffer deferred_commands;
    SimulationContext context{
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::Bootstrap, &deferred_commands};
    Scheduler scheduler;

    scheduler.add_system(Scheduler::SystemStage::ResolveEcology,
                         std::make_unique<DestroyAtResolveSystem>(target));
    scheduler.add_system(Scheduler::SystemStage::ResolveEcology,
                         std::make_unique<AssertEntityStateSystem>(target, true));
    scheduler.add_system(Scheduler::SystemStage::Accounting,
                         std::make_unique<AssertEntityStateSystem>(target, false));

    scheduler.tick_systems(context);
}

TEST(FrameCommandBuffer, DeferredSpawnHasStableNonReusedIdBeforeMaterialization) {
    entt::registry registry;
    FrameCommandBuffer deferred_commands;
    bool identity_observed = false;
    EntityStableId failed_spawn_id = 0;

    deferred_commands.queue_plant_spawn(
        [&](entt::registry& target, entt::entity entity) {
            failed_spawn_id = target.get<EntityStableIdComponent>(entity).id;
            return false;
        });

    deferred_commands.queue_plant_spawn(
        [&](entt::registry& target, entt::entity entity) {
            const auto* stable = target.try_get<EntityStableIdComponent>(entity);
            identity_observed = stable != nullptr && stable->id != 0;
            target.emplace<TransformComponent>(entity);
            target.emplace<PlantComponent>(entity);
            return true;
        });

    deferred_commands.apply(registry);

    EXPECT_TRUE(identity_observed);
    EXPECT_EQ(failed_spawn_id, 1U);
    auto plants = registry.view<EntityStableIdComponent, PlantComponent>();
    ASSERT_EQ(plants.size_hint(), 1U);
    EXPECT_EQ(plants.get<EntityStableIdComponent>(*plants.begin()).id, 2U);
}

TEST(SchedulerStages, FixedIntervalSkipsUntilDueAndAccumulatesEffectiveDt) {
    entt::registry registry;
    FrameCommandBuffer deferred_commands;
    SimulationContext context{
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::Bootstrap, &deferred_commands};
    Scheduler scheduler;
    std::vector<double> effective_dts;

    scheduler.add_system(Scheduler::SystemStage::WorldUpdate,
                         std::make_unique<RecordingDtSystem>(&effective_dts),
                         SystemTimingPolicy{
                             .mode = CadenceMode::FixedIntervalTicks,
                             .interval_ticks = 3,
                             .phase_offset = 0,
                             .accumulate_dt = true,
                             .max_effective_dt_s = 1.0,
                         });

    scheduler.tick_systems(context);
    EXPECT_EQ(effective_dts.size(), 1U);
    EXPECT_NEAR(effective_dts.back(), 1.0 / 60.0, 1e-12);

    SimulationContext skipped{
        registry, 1.0 / 60.0, 1.0 / 60.0, 1, FramePhase::Bootstrap, &deferred_commands};
    scheduler.tick_systems(skipped);
    EXPECT_EQ(effective_dts.size(), 1U);

    SimulationContext due{
        registry, 1.0 / 60.0, 3.0 / 60.0, 3, FramePhase::Bootstrap, &deferred_commands};
    scheduler.tick_systems(due);
    ASSERT_EQ(effective_dts.size(), 2U);
    EXPECT_NEAR(effective_dts.back(), 3.0 / 60.0, 1e-12);
}

}  // namespace evolution::sim
