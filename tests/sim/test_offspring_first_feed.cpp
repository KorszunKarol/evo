#include "test_fixtures.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"

#include <algorithm>
#include <memory>
#include <vector>

#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/service_adapters.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/reproduction_system.h"
#include "genome_generated.h"

using namespace evolution::sim;
using namespace evolution::sim::test;

namespace {

class OffspringFirstFeedFixture final : public SimulationFixture {
public:
    void Initialize() { SetUp(); }
};

evolution::genetics::GenomeId create_reachable_food_eat_mlp_genome(
    evolution::genetics::GenomeStorage& storage) {
    evolution::genome::GenomeT genome{};
    genome.version = 1;
    genome.generation = 0;
    genome.rng_seed = 0xBADC0DEU;
    genome.body = std::make_unique<evolution::genome::BodyT>();
    genome.body->shape = evolution::genome::ShapeType::CapsuleY;
    genome.body->size = std::make_unique<evolution::genome::Vec3FT>();
    genome.body->size->x = static_cast<float>(0.45 * evolution::genetics::kBodyLengthScale);
    genome.body->size->y = static_cast<float>(0.60 * evolution::genetics::kBodyLengthScale);
    genome.body->size->z = 0.0f;
    genome.body->mass_density = 500.0f;
    genome.body->color = std::make_unique<evolution::genome::Vec3FT>();
    genome.body->color->x = 0.30f;
    genome.body->color->y = 0.70f;
    genome.body->color->z = 0.25f;

    auto mlp = std::make_unique<evolution::genome::MLPT>();
    mlp->input_count = 150;
    mlp->output_count = 16;
    mlp->update_rate_hz = 60.0f;
    mlp->weights.assign(static_cast<std::size_t>(mlp->input_count) * mlp->output_count, 0.0f);
    mlp->biases.assign(mlp->output_count, 0.0f);
    constexpr std::size_t kEatOutput = 3;
    constexpr std::size_t kReachableFoodConfidenceInput = 86;
    mlp->weights[kEatOutput * static_cast<std::size_t>(mlp->input_count) +
                 kReachableFoodConfidenceInput] = 4.0f;
    genome.brain_kind = evolution::genome::BrainKind::MLP;
    genome.mlp = std::move(mlp);

    auto juvenile = std::make_unique<evolution::genome::LifeStageT>();
    juvenile->age = 0.0f;
    juvenile->energy_scale = 1.0f;
    juvenile->size_scale = 1.0f;
    juvenile->reproduction_allowed = false;
    genome.life_stages.push_back(std::move(juvenile));

    auto adult = std::make_unique<evolution::genome::LifeStageT>();
    adult->age = 3.0f;
    adult->energy_scale = 1.0f;
    adult->size_scale = 1.0f;
    adult->reproduction_allowed = true;
    genome.life_stages.push_back(std::move(adult));

    return storage.insert(std::move(genome));
}

void add_plant_ring(OffspringFirstFeedFixture& fixture, const Vec3& center, double radius, int count) {
    for (int i = 0; i < count; ++i) {
        const double angle = static_cast<double>(i) * 6.283185307179586 / static_cast<double>(count);
        [[maybe_unused]] const entt::entity plant =
            fixture.spawn_plant(Vec3{center.x + std::cos(angle) * radius,
                                     0.0,
                                     center.z + std::sin(angle) * radius},
                                0,
                                80.0);
    }
}

SimulationContext make_context(OffspringFirstFeedFixture& fixture,
                               RuntimeAiState& ai_state,
                               FrameCommandBuffer& commands,
                               std::size_t tick,
                               FramePhase phase) {
    return SimulationContext(fixture.app().registry(),
                             fixture.app().fixed_dt(),
                             static_cast<double>(tick) * fixture.app().fixed_dt(),
                             tick,
                             phase,
                             &commands,
                             &fixture.app().world(),
                             &ai_state,
                             &fixture.app().jobs());
}

std::vector<entt::entity> offspring_entities(entt::registry& registry) {
    std::vector<entt::entity> out;
    auto view = registry.view<LineageComponent>();
    for (const entt::entity entity : view) {
        if (view.get<LineageComponent>(entity).generation > 0) {
            out.push_back(entity);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

TEST(OffspringFirstFeed, BrainAttributedFirstFeedRateStaysHealthyWithScaffoldOff) {
    OffspringFirstFeedFixture fixture;
    fixture.Initialize();
    auto& registry = fixture.app().registry();
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->enable_food_payoff_sensors = true;
    tuning->starting_energy_fraction = 0.75;
    fixture.app().world().set_evolution_tuning(std::move(tuning));

    const auto genome_id = create_reachable_food_eat_mlp_genome(fixture.storage());
    constexpr int kParents = 6;
    std::vector<entt::entity> parents;
    parents.reserve(kParents);
    for (int i = 0; i < kParents; ++i) {
        const Vec3 pos{10.0 + static_cast<double>(i) * 5.0, 0.0, 10.0};
        const entt::entity parent = fixture.spawn_herbivore(pos, genome_id);
        parents.push_back(parent);
        add_plant_ring(fixture, pos, 0.8, 4);

        registry.get_or_emplace<LifecycleComponent>(parent).reproduction_allowed = true;
        auto& metabolism = registry.get<MetabolismComponent>(parent);
        metabolism.energy = metabolism.max_energy;
        auto& intent = registry.get<FeedingIntent>(parent);
        intent.request_eat = true;
        intent.reach = 1.5;
        intent.rate = 24.0;
        auto& repro = registry.get<ReproductionComponent>(parent);
        repro.timer = 0.0;
        repro.cooldown = 1000.0;
        repro.energy_threshold = std::min(40.0, metabolism.max_energy * 0.35);
        repro.mate_radius = 0.0;
        auto& experience = registry.get_or_emplace<FeedingExperienceComponent>(parent);
        experience.record_successful_feed(0, ActionSource::Brain);
        experience.record_successful_feed(1, ActionSource::Brain);
        experience.record_successful_feed(2, ActionSource::Brain);
    }

    ReproductionSystem reproduction(fixture.storage(), evolution::genetics::ReproConfig{}, 0xF17EED);
    reproduction.set_asexual_fallback(true);
    reproduction.set_density_gate_enabled(false);
    reproduction.set_freeze_evolution(true);
    reproduction.set_require_brain_attributed_feeds(true);
    reproduction.set_min_successful_feeds(3);

    RuntimeAiState ai_state;
    FrameCommandBuffer commands(&registry);
    {
        auto context = make_context(fixture, ai_state, commands, 0, FramePhase::ResolveEcology);
        context.prepare_caches();
        context.begin_ai_tick();
        reproduction.tick(context);
        commands.apply(registry);
    }

    const auto children = offspring_entities(registry);
    ASSERT_GE(children.size(), 4U);
    for (const entt::entity child : children) {
        const auto& transform = registry.get<TransformComponent>(child);
        add_plant_ring(fixture, transform.position, 0.55, 3);
        auto& intent = registry.get<FeedingIntent>(child);
        intent.request_eat = true;
        intent.reach = 1.5;
        intent.rate = 28.0;
        registry.get<MetabolismComponent>(child).energy =
            registry.get<MetabolismComponent>(child).max_energy * 0.35;
        registry.get<HeadingComponent>(child).forward = Vec3{1.0, 0.0, 0.0};
    }

    DerivedStateRefreshSystem refresh;
    VisionSystem vision;
    BrainInferenceSystem brain(
        fixture.storage(),
        BrainInferenceSystem::Timing{.interval_ticks = 1, .bucket_salt = 7, .max_perception_age_s = 0.25});
    FeedingSystem feeding;

    for (std::size_t tick = 1; tick <= 60; ++tick) {
        for (const entt::entity child : children) {
            if (!registry.valid(child)) {
                continue;
            }
            const auto& transform = registry.get<TransformComponent>(child);
            [[maybe_unused]] const entt::entity plant =
                fixture.spawn_plant(Vec3{transform.position.x + 0.3, 0.0, transform.position.z}, 0, 20.0);
        }

        auto refresh_context = make_context(fixture, ai_state, commands, tick, FramePhase::RefreshDerivedState);
        refresh_context.prepare_caches();
        refresh_context.begin_ai_tick();
        refresh.tick(refresh_context);
        vision.tick(refresh_context);

        auto decide_context = make_context(fixture, ai_state, commands, tick, FramePhase::Decide);
        brain.tick(decide_context);

        auto ecology_context = make_context(fixture, ai_state, commands, tick, FramePhase::ResolveEcology);
        feeding.tick(ecology_context);
        commands.apply(registry);
    }

    std::size_t first_feed_count = 0;
    std::size_t brain_first_feed_count = 0;
    for (const entt::entity child : children) {
        const auto* history = registry.try_get<PatchLifeHistoryComponent>(child);
        if (history == nullptr) {
            continue;
        }
        first_feed_count += history->first_feed_recorded ? 1U : 0U;
        brain_first_feed_count +=
            history->first_feed_recorded && history->first_feed_eat_source == ActionSource::Brain ? 1U : 0U;
    }
    const double first_feed_rate =
        static_cast<double>(first_feed_count) / static_cast<double>(children.size());
    const double brain_first_feed_rate =
        static_cast<double>(brain_first_feed_count) / static_cast<double>(children.size());

    EXPECT_GE(first_feed_rate, 0.50);
    EXPECT_GE(brain_first_feed_rate, 0.50);
}
