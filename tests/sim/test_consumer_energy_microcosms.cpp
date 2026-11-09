#include "test_fixtures.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"

#include <iostream>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/digestion_system.h"
#include "evolution/sim/energy_accounting_system.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/motor_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/physics/simple_backend.h"
#include "evolution/sim/physics_system.h"
#include "evolution/sim/reproduction_system.h"

namespace evolution::sim {
namespace {

constexpr double kDt = 1.0 / 60.0;

class ConsumerEnergyMicrocosm final : public test::SimulationFixture {
public:
    void initialize() { SetUp(); }
};

struct ConsumerResult {
    genetics::GenomeId genome_id{0};
    double initial_reserve{0.0};
    double final_reserve{0.0};
    double assimilated{0.0};
    double expenditure{0.0};
    double minimum_food_distance{std::numeric_limits<double>::infinity()};
    std::uint64_t first_feed_tick{std::numeric_limits<std::uint64_t>::max()};
    double max_energy_closure_error{0.0};
    double max_nitrogen_closure_error{0.0};
    double final_food_distance{0.0};
    double approach_alignment_sum{0.0};
    std::uint64_t distant_food_seen_ticks{0};
    std::uint64_t positive_approach_ticks{0};
    std::uint64_t brain_eat_ticks{0};
    bool first_feed_recorded{false};
};

[[nodiscard]] SimulationContext make_context(ConsumerEnergyMicrocosm& fixture,
                                             RuntimeAiState& ai,
                                             FrameCommandBuffer& commands,
                                             std::uint64_t tick,
                                             FramePhase phase) {
    return SimulationContext(fixture.app().registry(),
                             kDt,
                             static_cast<double>(tick) * kDt,
                             tick,
                             phase,
                             &commands,
                             &fixture.app().world(),
                             &ai,
                             &fixture.app().jobs());
}

[[nodiscard]] entt::entity create_paid_child(ConsumerEnergyMicrocosm& fixture,
                                             RuntimeAiState& ai,
                                             FrameCommandBuffer& commands) {
    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();
    // Heritable diet makes bodies denser than 780 kg/m^3 carnivores; pick a
    // herbivore genome so the paid child is a grazer by inheritance.
    const auto is_herbivore_genome = [&](genetics::GenomeId id) {
        const auto* genome = fixture.storage().get(id);
        return genome != nullptr && genome->body() != nullptr &&
               genome->body()->mass_density() <= 780.0f;
    };
    genetics::GenomeId genome_a = 0;
    for (std::uint64_t seed = 0xC011EC7U;
         genome_a == 0 || !is_herbivore_genome(genome_a);
         ++seed) {
        genome_a = fixture.create_test_genome(seed);
    }
    const auto genome_b = genome_a;
    const entt::entity parent_a =
        fixture.spawn_herbivore({20.0, 0.0, 20.0}, genome_a);
    const entt::entity parent_b =
        fixture.spawn_herbivore({21.0, 0.0, 20.0}, genome_b);

    for (const entt::entity parent : {parent_a, parent_b}) {
        auto& metabolism = registry.get<MetabolismComponent>(parent);
        metabolism.energy = metabolism.max_energy;
        registry.get<LifecycleComponent>(parent).reproduction_allowed = true;
        auto& reproduction = registry.get<ReproductionComponent>(parent);
        reproduction.timer = 0.0;
        reproduction.mate_radius = 4.0;
        auto& intent = registry.get<FeedingIntent>(parent);
        intent.request_eat = true;
        intent.reach = 1.5;
        intent.rate = 24.0;
        [[maybe_unused]] const entt::entity plant = fixture.spawn_plant(
            registry.get<TransformComponent>(parent).position, 0, 20.0);
    }
    world.plant_spatial_index()->rebuild(registry);

    EnergyAccountingSystem accounting_begin(
        EnergyAccountingSystem::Pass::BeginTick);
    EnergyAccountingSystem accounting_finalize(
        EnergyAccountingSystem::Pass::FinalizeTick);
    FeedingSystem feeding(FeedingSystem::Tuning{.enable_debug = false});
    auto feed_context = make_context(
        fixture, ai, commands, 1, FramePhase::ResolveEcology);
    feed_context.prepare_caches();
    feed_context.begin_ai_tick();
    for (const entt::entity parent : {parent_a, parent_b}) {
        auto& decision = ai.decisions.get_or_create(parent);
        decision.valid = true;
        decision.fresh_this_tick = true;
        decision.meta.valid = true;
        decision.meta.fresh_this_tick = true;
        decision.eat = true;
        decision.eat_source = ActionSource::Brain;
    }
    accounting_begin.tick(feed_context);
    feeding.tick(feed_context);
    accounting_finalize.tick(feed_context);
    for (const entt::entity parent : {parent_a, parent_b}) {
        EXPECT_GT(registry.get<FeedingExperienceComponent>(parent)
                      .brain_attributed_successful_feeds,
                  0U);
    }

    DerivedStateRefreshSystem refresh;
    auto refresh_context = make_context(
        fixture, ai, commands, 2, FramePhase::RefreshDerivedState);
    refresh_context.prepare_caches();
    refresh.tick(refresh_context);

    ReproductionSystem reproduction(
        fixture.storage(), genetics::ReproConfig{}, 0x5EEDU);
    reproduction.set_asexual_fallback(false);
    reproduction.set_freeze_evolution(true);
    reproduction.set_density_gate_enabled(false);
    reproduction.set_min_successful_feeds(1);
    reproduction.set_recent_successful_feed_gate(1, 1200);
    reproduction.set_require_brain_attributed_feeds(true);
    auto reproduction_context = make_context(
        fixture, ai, commands, 2, FramePhase::ResolveEcology);
    accounting_begin.tick(reproduction_context);
    reproduction.tick(reproduction_context);
    commands.apply(registry);
    accounting_finalize.tick(reproduction_context);

    entt::entity child = entt::null;
    for (const entt::entity entity : registry.view<LineageComponent>()) {
        if (registry.get<LineageComponent>(entity).generation > 0) {
            if (child != entt::null) {
                ADD_FAILURE() << "sexual microcosm produced multiple children";
                return entt::null;
            }
            child = entity;
        }
    }
    EXPECT_TRUE(child != entt::null);
    if (child == entt::null) {
        return child;
    }
    const auto& history = registry.get<PatchLifeHistoryComponent>(child);
    EXPECT_EQ(registry.get<DietComponent>(child).type, DietType::Herbivore);
    EXPECT_TRUE(registry.all_of<DigestionComponent>(child));
    EXPECT_GT(registry.get<DigestionComponent>(child).capacity, 0.0);
    EXPECT_GT(history.offspring_investment_energy, 0.0);
    EXPECT_NEAR(registry.get<MetabolismComponent>(child).energy,
                history.offspring_investment_energy,
                1e-8);
    EXPECT_LE(std::abs(world.energy_economy().frame()->closure_error), 1e-8);
    return child;
}

[[nodiscard]] double nearest_plant_distance(entt::registry& registry,
                                            entt::entity consumer) {
    const Vec3 origin = registry.get<TransformComponent>(consumer).position;
    double nearest_sq = std::numeric_limits<double>::infinity();
    for (const entt::entity plant_entity :
         registry.view<const TransformComponent, const PlantComponent>()) {
        const auto& plant = registry.get<PlantComponent>(plant_entity);
        if (!plant.alive || plant.energy <= 0.0) {
            continue;
        }
        const Vec3 position =
            registry.get<TransformComponent>(plant_entity).position;
        const double dx = position.x - origin.x;
        const double dz = position.z - origin.z;
        nearest_sq = std::min(nearest_sq, dx * dx + dz * dz);
    }
    return std::sqrt(nearest_sq);
}

[[nodiscard]] ConsumerResult run_paid_descendant_branch(bool contact_control,
                                                        double forage_radius) {
    ConsumerEnergyMicrocosm fixture;
    fixture.initialize();
    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();
    world.set_forage_radius(forage_radius);
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->enable_food_payoff_sensors = true;
    world.set_evolution_tuning(std::move(tuning));
    PatchEcologyConfig patch_config{};
    patch_config.enabled = true;
    patch_config.cell_size = 8.0;
    auto patch_grid = std::make_unique<EcoPatchGrid>(patch_config);
    patch_grid->resize_for_world(128.0, 128.0);
    world.set_eco_patch_grid(std::move(patch_grid));

    RuntimeAiState ai;
    FrameCommandBuffer commands(&registry);
    const entt::entity child = create_paid_child(fixture, ai, commands);
    if (child == entt::null) {
        return {};
    }

    std::vector<entt::entity> remove;
    for (const auto [entity] : registry.storage<entt::entity>().each()) {
        if (entity != child) {
            remove.push_back(entity);
        }
    }
    for (const entt::entity entity : remove) {
        registry.destroy(entity);
    }

    auto& transform = registry.get<TransformComponent>(child);
    transform.position = {32.0, 0.0, 32.0};
    registry.get<HeadingComponent>(child).forward = {1.0, 0.0, 0.0};
    registry.get<KinematicsComponent>(child).linear_velocity = {};
    registry.get<BrainComponent>(child).update_interval = 0.0;
    auto& intent = registry.get<FeedingIntent>(child);
    intent.request_eat = true;
    intent.reach = 1.5;
    intent.rate = 24.0;
    const double food_center_x = contact_control ? 32.0 : 36.0;
    for (std::size_t i = 0; i < 8; ++i) {
        const double angle =
            static_cast<double>(i) * 2.0 * std::acos(-1.0) / 8.0;
        [[maybe_unused]] const entt::entity plant = fixture.spawn_plant(
            {food_center_x + 0.45 * std::cos(angle),
             0.0,
             32.0 + 0.45 * std::sin(angle)},
            0,
            20.0);
    }
    world.plant_spatial_index()->rebuild(registry);
    world.eco_patch_grid()->refresh_plant_aggregates(registry);

    ConsumerResult result{};
    result.genome_id = registry.get<GenomeHandleComponent>(child).id;
    result.initial_reserve = registry.get<MetabolismComponent>(child).energy;

    DerivedStateRefreshSystem refresh;
    VisionSystem vision;
    LifecycleUpdateSystem lifecycle(fixture.storage());
    BrainInferenceSystem brain(
        fixture.storage(),
        BrainInferenceSystem::Timing{
            .interval_ticks = 1,
            .bucket_salt = 0xB0A17U,
            .max_perception_age_s = 0.25});
    MotorSystem motor(90.0, 0.0);
    FeedingSystem feeding(FeedingSystem::Tuning{.enable_debug = false});
    DigestionSystem digestion;
    MetabolismSystem metabolism(false);
    SimplePhysicsConfig physics_config{};
    physics_config.enable_heightfield = true;
    PhysicsSystem physics(std::make_unique<SimplePhysicsBackend>(physics_config));
    EnergyAccountingSystem accounting_begin(
        EnergyAccountingSystem::Pass::BeginTick);
    EnergyAccountingSystem accounting_finalize(
        EnergyAccountingSystem::Pass::FinalizeTick);

    constexpr std::uint64_t kTicks = 1200;
    for (std::uint64_t tick = 3; tick < 3 + kTicks; ++tick) {
        auto accounting_context = make_context(
            fixture, ai, commands, tick, FramePhase::Bootstrap);
        accounting_begin.tick(accounting_context);

        auto refresh_context = make_context(
            fixture, ai, commands, tick, FramePhase::RefreshDerivedState);
        refresh_context.prepare_caches();
        refresh_context.begin_ai_tick();
        refresh.tick(refresh_context);
        vision.tick(refresh_context);

        auto decide_context = make_context(
            fixture, ai, commands, tick, FramePhase::Decide);
        lifecycle.tick(decide_context);
        if (contact_control) {
            auto& decision = ai.decisions.get_or_create(child);
            decision.valid = true;
            decision.fresh_this_tick = true;
            decision.meta.valid = true;
            decision.meta.fresh_this_tick = true;
            decision.eat = true;
            decision.eat_source = ActionSource::Brain;
            decision.throttle = 0.0;
            decision.desired_speed = 0.0;
            decision.brake = 1.0;
        } else {
            brain.tick(decide_context);
            const auto* perception = ai.perception.try_get(child);
            const auto* decision = ai.decisions.try_get(child);
            if (perception != nullptr && perception->distant_food_dist_norm < 1.0) {
                ++result.distant_food_seen_ticks;
            }
            if (decision != nullptr) {
                result.brain_eat_ticks += decision->eat ? 1U : 0U;
                const Vec3 origin = registry.get<TransformComponent>(child).position;
                const Vec3 to_food{food_center_x - origin.x, 0.0, 32.0 - origin.z};
                const double target_length = std::sqrt(
                    to_food.x * to_food.x + to_food.z * to_food.z);
                const double command_length = std::sqrt(
                    decision->impulse_x * decision->impulse_x +
                    decision->impulse_z * decision->impulse_z);
                if (target_length > 1e-9 && command_length > 1e-9) {
                    const double alignment =
                        (decision->impulse_x * to_food.x +
                         decision->impulse_z * to_food.z) /
                        (target_length * command_length);
                    result.approach_alignment_sum += alignment;
                    result.positive_approach_ticks += alignment > 0.5 ? 1U : 0U;
                }
            }
        }

        auto ecology_context = make_context(
            fixture, ai, commands, tick, FramePhase::ResolveEcology);
        motor.tick(ecology_context);
        feeding.tick(ecology_context);
        digestion.tick(ecology_context);
        metabolism.tick(ecology_context);
        commands.apply(registry);

        auto physics_context = make_context(
            fixture, ai, commands, tick, FramePhase::Physics);
        physics.tick(physics_context);

        auto finalize_context = make_context(
            fixture, ai, commands, tick, FramePhase::Accounting);
        accounting_finalize.tick(finalize_context);
        const EnergyAccountingFrame* frame = world.energy_economy().frame();
        if (frame == nullptr) {
            ADD_FAILURE() << "accounting frame missing at tick " << tick;
            return result;
        }
        result.assimilated += frame->assimilated_energy;
        result.expenditure += frame->metabolic_movement_expenditure;
        result.max_energy_closure_error = std::max(
            result.max_energy_closure_error, std::abs(frame->closure_error));
        result.max_nitrogen_closure_error = std::max(
            result.max_nitrogen_closure_error,
            std::abs(frame->nitrogen_closure_error));
        result.minimum_food_distance = std::min(
            result.minimum_food_distance,
            nearest_plant_distance(registry, child));
        const auto& history = registry.get<PatchLifeHistoryComponent>(child);
        if (history.first_feed_recorded &&
            result.first_feed_tick == std::numeric_limits<std::uint64_t>::max()) {
            result.first_feed_tick = tick;
        }
    }

    result.final_reserve = registry.get<MetabolismComponent>(child).energy;
    result.final_food_distance = nearest_plant_distance(registry, child);
    result.first_feed_recorded =
        registry.get<PatchLifeHistoryComponent>(child).first_feed_recorded;
    return result;
}

TEST(ConsumerEnergyMicrocosm,
     PaidDescendantCanAcquireAbundantFoodThroughInputOnlyProductPath) {
    const ConsumerResult contact = run_paid_descendant_branch(true, 128.0);

    ASSERT_NE(contact.genome_id, 0U);
    EXPECT_TRUE(contact.first_feed_recorded);
    EXPECT_GT(contact.assimilated, contact.expenditure);
    EXPECT_GT(contact.final_reserve, contact.initial_reserve);
    EXPECT_LE(contact.max_energy_closure_error, 1e-8);
    EXPECT_LE(contact.max_nitrogen_closure_error, 1e-5);

    for (const double forage_radius : {72.0, 128.0}) {
        const ConsumerResult product =
            run_paid_descendant_branch(false, forage_radius);
        SCOPED_TRACE(::testing::Message()
                     << "forage_radius=" << forage_radius);
        ASSERT_EQ(product.genome_id, contact.genome_id);
        EXPECT_TRUE(product.first_feed_recorded)
            << "minimum_food_distance=" << product.minimum_food_distance
            << " final_food_distance=" << product.final_food_distance
            << " food_seen_ticks=" << product.distant_food_seen_ticks
            << " positive_approach_ticks=" << product.positive_approach_ticks
            << " approach_alignment_sum=" << product.approach_alignment_sum
            << " brain_eat_ticks=" << product.brain_eat_ticks
            << " assimilated=" << product.assimilated
            << " expenditure=" << product.expenditure;
        EXPECT_GT(product.assimilated, product.expenditure);
        EXPECT_GT(product.final_reserve, product.initial_reserve);
        EXPECT_LE(product.max_energy_closure_error, 1e-8);
        EXPECT_LE(product.max_nitrogen_closure_error, 1e-5);
    }
}

struct RendezvousResult {
    double minimum_distance{16.0};
    std::uint64_t signal_ticks{0};
    bool born{false};
    double maximum_closure_error{0.0};
};

// One untrained founder pair walking the input-only product path toward each other.
RendezvousResult run_rendezvous(std::uint64_t first_seed) {
    ConsumerEnergyMicrocosm fixture;
    fixture.initialize();
    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();
    world.set_forage_radius(72.0);

    // Existence check: this founder's untrained brain approaches a ready mate.
    // Genome ids hash the whole genome, so schema changes (e.g. the body plan)
    // reshuffle which seed passes the id filter; re-pick a founder if so.
    genetics::GenomeId genome_id = 0;
    for (std::uint64_t seed = first_seed;
         genome_id == 0 || (genome_id & 0x3ULL) == 0ULL;
         ++seed) {
        genome_id = fixture.create_test_genome(seed);
    }
    const entt::entity parent_a =
        fixture.spawn_herbivore({24.0, 0.0, 32.0}, genome_id);
    const entt::entity parent_b =
        fixture.spawn_herbivore({40.0, 0.0, 32.0}, genome_id);
    registry.get<HeadingComponent>(parent_a).forward = {1.0, 0.0, 0.0};
    registry.get<HeadingComponent>(parent_b).forward = {-1.0, 0.0, 0.0};
    for (const entt::entity parent : {parent_a, parent_b}) {
        registry.get<LifecycleComponent>(parent).reproduction_allowed = true;
        auto& metabolism = registry.get<MetabolismComponent>(parent);
        metabolism.energy = metabolism.max_energy;
        auto& reproduction = registry.get<ReproductionComponent>(parent);
        reproduction.timer = 0.0;
        reproduction.mate_radius = 3.0;
        registry.get<BrainComponent>(parent).update_interval = 0.0;
    }

    RuntimeAiState ai;
    FrameCommandBuffer commands(&registry);
    DerivedStateRefreshSystem refresh;
    VisionSystem vision;
    LifecycleUpdateSystem lifecycle(fixture.storage());
    BrainInferenceSystem brain(
        fixture.storage(),
        BrainInferenceSystem::Timing{
            .interval_ticks = 1,
            .bucket_salt = 0xB0A17U,
            .max_perception_age_s = 0.25});
    MotorSystem motor(90.0, 0.0);
    MetabolismSystem metabolism(false);
    SimplePhysicsConfig physics_config{};
    physics_config.enable_heightfield = true;
    PhysicsSystem physics(std::make_unique<SimplePhysicsBackend>(physics_config));
    ReproductionSystem reproduction(
        fixture.storage(), genetics::ReproConfig{}, 0xB17A5U);
    reproduction.set_asexual_fallback(false);
    reproduction.set_freeze_evolution(true);
    reproduction.set_density_gate_enabled(false);
    EnergyAccountingSystem accounting_begin(
        EnergyAccountingSystem::Pass::BeginTick);
    EnergyAccountingSystem accounting_finalize(
        EnergyAccountingSystem::Pass::FinalizeTick);

    double minimum_distance = 16.0;
    std::uint64_t signal_ticks = 0;
    std::uint64_t birth_tick = std::numeric_limits<std::uint64_t>::max();
    double maximum_closure_error = 0.0;
    for (std::uint64_t tick = 0; tick < 1200; ++tick) {
        auto begin_context = make_context(
            fixture, ai, commands, tick, FramePhase::Bootstrap);
        accounting_begin.tick(begin_context);

        auto refresh_context = make_context(
            fixture, ai, commands, tick, FramePhase::RefreshDerivedState);
        refresh_context.prepare_caches();
        refresh_context.begin_ai_tick();
        refresh.tick(refresh_context);
        vision.tick(refresh_context);
        for (const entt::entity parent : {parent_a, parent_b}) {
            if (const auto* perception = ai.perception.try_get(parent);
                perception != nullptr &&
                perception->nearest_ready_mate_dist_norm < 1.0) {
                ++signal_ticks;
            }
        }

        auto decide_context = make_context(
            fixture, ai, commands, tick, FramePhase::Decide);
        lifecycle.tick(decide_context);
        brain.tick(decide_context);

        auto ecology_context = make_context(
            fixture, ai, commands, tick, FramePhase::ResolveEcology);
        motor.tick(ecology_context);
        metabolism.tick(ecology_context);
        reproduction.tick(ecology_context);
        commands.apply(registry);

        auto physics_context = make_context(
            fixture, ai, commands, tick, FramePhase::Physics);
        physics.tick(physics_context);

        auto finalize_context = make_context(
            fixture, ai, commands, tick, FramePhase::Accounting);
        accounting_finalize.tick(finalize_context);
        maximum_closure_error = std::max(
            maximum_closure_error,
            std::abs(world.energy_economy().frame()->closure_error));

        const Vec3 a = registry.get<TransformComponent>(parent_a).position;
        const Vec3 b = registry.get<TransformComponent>(parent_b).position;
        const double dx = b.x - a.x;
        const double dz = b.z - a.z;
        minimum_distance = std::min(
            minimum_distance, std::sqrt(dx * dx + dz * dz));
        for (const entt::entity entity : registry.view<LineageComponent>()) {
            if (entity != parent_a && entity != parent_b &&
                registry.get<LineageComponent>(entity).generation > 0) {
                birth_tick = tick;
                break;
            }
        }
        if (birth_tick != std::numeric_limits<std::uint64_t>::max()) {
            break;
        }
    }

    return RendezvousResult{minimum_distance, signal_ticks,
                            birth_tick != std::numeric_limits<std::uint64_t>::max(),
                            maximum_closure_error};
}

// Existence check: some untrained founder approaches a ready mate and funds a
// birth through the product path. Which random brain wanders the right way depends
// on body dynamics, so several founders are tried rather than one pinned seed.
TEST(ConsumerEnergyMicrocosm,
     FullyReadyAdultsRendezvousAndFundBirthThroughInputOnlyProductPath) {
    int successes = 0;
    double best_distance = 16.0;
    for (std::uint64_t founder = 0; founder < 32; ++founder) {
        const RendezvousResult result = run_rendezvous(0xA11F1U + founder * 0x1000U);
        EXPECT_GT(result.signal_ticks, 0U);
        EXPECT_LE(result.maximum_closure_error, 1e-8);
        best_distance = std::min(best_distance, result.minimum_distance);
        if (result.minimum_distance <= 3.0 && result.born) {
            ++successes;
        }
    }
    std::cout << "[rendezvous] founders that met and bred: " << successes << "/32\n";
    EXPECT_GE(successes, 1) << "closest approach=" << best_distance;
}

}  // namespace
}  // namespace evolution::sim
