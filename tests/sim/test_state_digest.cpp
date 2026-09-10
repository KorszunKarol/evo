#include <gtest/gtest.h>

#include <cmath>
#include <limits>

#include "evolution/sim/components.h"
#include "evolution/sim/frame_ai_state.h"
#include "evolution/sim/state_digest.h"

using namespace evolution::sim;

TEST(StateDigest, PreservesExactFloatingPointAndSequenceBoundaries) {
    StateDigestBuilder original, changed, positive_zero, negative_zero;
    original.add(1.0);
    changed.add(std::nextafter(1.0, 2.0));
    EXPECT_NE(original.finish(), changed.finish());
    positive_zero.add(0.0);
    negative_zero.add(-0.0);
    EXPECT_NE(positive_zero.finish(), negative_zero.finish());

    StateDigestBuilder left, right;
    left.fields(std::string("ab"), std::string("c"));
    right.fields(std::string("a"), std::string("bc"));
    EXPECT_NE(left.finish(), right.finish());
    EXPECT_EQ(left.finish().hex().size(), 32U);
}

TEST(StateDigest, IgnoresCapacityButDetectsNestedMemoryChanges) {
    entt::registry registry;
    const auto entity = registry.create();
    registry.emplace<EntityStableIdComponent>(entity, EntityStableId{42});
    auto& lifecycle = registry.emplace<LifecycleComponent>(entity);
    lifecycle.gate_multipliers = {0.1, 0.2};
    auto& memory = registry.emplace<PatchMemoryComponent>(entity);
    memory.slots[3].last_position.x = 0.1;
    auto& brain = registry.emplace<BrainRuntimeMemoryComponent>(entity);
    brain.hidden[7] = 0.3;
    const auto expected = digest_registry_state(registry);
    lifecycle.gate_multipliers.reserve(100);
    EXPECT_EQ(digest_registry_state(registry), expected);
    brain.hidden[7] = std::nextafter(0.3, 1.0);
    EXPECT_NE(digest_registry_state(registry), expected);
    brain.hidden[7] = 0.3;
    memory.slots[3].last_position.x = std::nextafter(0.1, 1.0);
    EXPECT_NE(digest_registry_state(registry), expected);
}

TEST(StateDigest, DetectsTagPresenceAndDeadPlantState) {
    entt::registry registry;
    const auto entity = registry.create();
    auto& plant = registry.emplace<PlantComponent>(entity);
    plant.alive = false;
    const auto expected = digest_registry_state(registry);
    plant.resprout_reserve_nitrogen += 0.1;
    EXPECT_NE(digest_registry_state(registry), expected);
    plant.resprout_reserve_nitrogen -= 0.1;
    registry.emplace<HerbivoreTag>(entity);
    EXPECT_NE(digest_registry_state(registry), expected);
    registry.remove<HerbivoreTag>(entity);
    EXPECT_EQ(digest_registry_state(registry), expected);
}

TEST(StateDigest, RejectsUnknownPopulatedComponents) {
    struct UnregisteredScientificState { double energy; };
    entt::registry registry;
    const auto entity = registry.create();
    registry.emplace<UnregisteredScientificState>(entity, 1.0);
    EXPECT_THROW(digest_registry_state(registry), std::runtime_error);
    registry.remove<UnregisteredScientificState>(entity);
    EXPECT_NO_THROW(digest_registry_state(registry));
}

TEST(StateDigest, DetectsPoolOrderThatCanChangeReductionResults) {
    entt::registry registry;
    const auto a = registry.create();
    const auto b = registry.create();
    registry.emplace<TransformComponent>(a, Vec3{0.1, 0.2, 0.3});
    registry.emplace<TransformComponent>(b, Vec3{0.4, 0.5, 0.6});
    const auto expected = digest_registry_state(registry);
    registry.sort<TransformComponent>([](entt::entity left, entt::entity right) {
        return entt::to_integral(left) < entt::to_integral(right);
    });
    EXPECT_NE(digest_registry_state(registry), expected);
}

TEST(StateDigest, DetectsLiveDecisionAndPerceptionCacheChanges) {
    entt::registry registry;
    const auto entity = registry.create();
    RuntimeAiState ai;
    const auto empty = digest_live_ai_state(registry, ai);
    auto& decision = ai.decisions.get_or_create(entity);
    EXPECT_NE(digest_live_ai_state(registry, ai), empty);
    auto& perception = ai.perception.get_or_create(entity);
    const auto expected = digest_live_ai_state(registry, ai);
    decision.meta.age_s = std::nextafter(0.0, 1.0);
    EXPECT_NE(digest_live_ai_state(registry, ai), expected);
    decision.meta.age_s = 0.0;
    perception.memory_danger_gradient_magnitude = 0.1;
    EXPECT_NE(digest_live_ai_state(registry, ai), expected);
    registry.destroy(entity);
    EXPECT_EQ(digest_live_ai_state(registry, ai), digest_live_ai_state(registry, RuntimeAiState{}));
}
