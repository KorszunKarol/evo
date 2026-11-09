#include <algorithm>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/locomotion.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "evolution/genetics/body_plan.h"
#include "evolution/genetics/genome_ops.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::genetics;

namespace {

BodyPlanGenes Plan(std::uint8_t segments, bool legs, float leg_length, float leg_thickness, float girth,
                   float neck = 0.15f, float tail = 0.15f, float armour = 0.15f, float mouth = 0.5f) {
    BodyPlanGenes genes{};
    genes.segment_count = segments;
    for (std::size_t i = 0; i < segments; ++i) {
        genes.segments[i] = SegmentGenes{0.285f, girth, legs, leg_length, leg_thickness};
    }
    genes.neck_length = neck;
    genes.tail_length = tail;
    genes.armour = armour;
    genes.mouth = mouth;
    SanitizeBodyPlan(genes);
    return genes;
}

double Quantile(std::vector<double> values, double p) {
    std::sort(values.begin(), values.end());
    return values[static_cast<std::size_t>(p * static_cast<double>(values.size() - 1))];
}

}  // namespace

TEST(BodyPlan, DevelopmentIsDeterministicAndBounded) {
    GenomeStorage storage;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        const auto* body = storage.get(storage.create_random(seed * 977))->body();
        const auto a = DevelopBody(PlanGenes(*body), body->mass_density());
        const auto b = DevelopBody(PlanGenes(*body), body->mass_density());
        EXPECT_EQ(a.mass, b.mass);
        EXPECT_EQ(a.length, b.length);
        EXPECT_GE(a.segment_count, 1);
        EXPECT_LE(a.segment_count, kMaxBodySegments);
        EXPECT_LE(a.leg_pairs, a.segment_count);
        EXPECT_GT(a.length, 0.0);
        EXPECT_GT(a.height, 0.0);
        EXPECT_GE(a.mass, 0.5);
        EXPECT_GE(a.com_height, a.hip_height);
    }
}

TEST(BodyPlan, SpeedFollowsFroudeScalingWithLegLength) {
    // Equal Froude number: v ~ sqrt(hip height), checked below the planar speed cap.
    const auto base = ComputeConsequences(DevelopBody(Plan(2, true, 0.10f, 0.06f, 0.4f), 600.0));
    for (const float leg : {0.05f, 0.15f, 0.20f, 0.30f, 0.40f}) {
        const auto other = ComputeConsequences(DevelopBody(Plan(2, true, leg, 0.06f, 0.4f), 600.0));
        if (other.max_speed >= 12.0) continue;
        const double expected = std::sqrt(static_cast<double>(leg) / 0.10);
        EXPECT_NEAR(other.max_speed / base.max_speed, expected, 0.10 * expected) << "leg=" << leg;
    }
}

TEST(BodyPlan, TransportCostFollowsTaylorMassScaling) {
    // Energy per metre ~ mass^0.68 (mass-specific cost of transport ~ mass^-0.32).
    std::vector<double> log_mass;
    std::vector<double> log_cost;
    for (const float girth : {0.30f, 0.38f, 0.46f, 0.54f, 0.60f}) {
        const auto body = DevelopBody(Plan(2, true, 0.3f, 0.06f, girth), 600.0);
        log_mass.push_back(std::log(body.mass));
        log_cost.push_back(std::log(ComputeConsequences(body).transport_cost_scale));
    }
    const double slope = (log_cost.back() - log_cost.front()) / (log_mass.back() - log_mass.front());
    EXPECT_NEAR(slope, 0.68, 0.068);
}

TEST(BodyPlan, StabilityAndWadingTradeOffAgainstLegLength) {
    const auto short_legs = ComputeConsequences(DevelopBody(Plan(2, true, 0.12f, 0.06f, 0.4f), 600.0));
    const auto long_legs = ComputeConsequences(DevelopBody(Plan(2, true, 0.9f, 0.06f, 0.4f), 600.0));
    EXPECT_GT(long_legs.wading_depth, short_legs.wading_depth);
    EXPECT_GT(long_legs.max_speed, short_legs.max_speed);
    EXPECT_GT(long_legs.slope_penalty, short_legs.slope_penalty);
    const auto legless = ComputeConsequences(DevelopBody(Plan(5, false, 0.3f, 0.06f, 0.2f, 0.0f, 0.6f), 600.0));
    EXPECT_GT(legless.aquatic_mobility, short_legs.aquatic_mobility);
    EXPECT_LT(legless.max_speed, short_legs.max_speed);
}

TEST(BodyPlan, NoHandMadePlanDominatesEveryAxis) {
    struct Named {
        const char* name;
        BodyPlanGenes genes;
    };
    const std::array<Named, 8> plans{{
        {"reference quadruped", ReferenceBodyPlan()},
        {"stilt wader", Plan(1, true, 1.0f, 0.05f, 0.30f, 0.6f, 0.2f, 0.0f, 0.5f)},
        {"armoured hexapod", Plan(3, true, 0.15f, 0.07f, 0.45f, 0.0f, 0.1f, 0.9f, 0.4f)},
        {"legless swimmer", Plan(6, false, 0.3f, 0.05f, 0.16f, 0.05f, 0.7f, 0.0f, 0.4f)},
        {"heavy grazer", Plan(2, true, 0.4f, 0.12f, 0.60f, 0.3f, 0.2f, 0.3f, 0.9f)},
        {"small sprinter", Plan(2, true, 0.35f, 0.05f, 0.20f, 0.1f, 0.2f, 0.0f, 0.3f)},
        {"long-necked browser", Plan(2, true, 0.5f, 0.07f, 0.40f, 0.8f, 0.1f, 0.1f, 0.6f)},
        {"centipede", Plan(8, true, 0.12f, 0.03f, 0.16f, 0.0f, 0.1f, 0.4f, 0.4f)},
    }};
    // Axes oriented so larger is better.
    std::vector<std::array<double, 9>> scores;
    std::printf("%-22s %6s %6s %6s %6s %6s %6s %6s %6s %6s %6s\n", "plan", "mass", "speed", "accel", "wade", "swim",
                "slope", "armour", "reach", "cost", "basal");
    for (const auto& plan : plans) {
        const auto body = DevelopBody(plan.genes, 600.0);
        const auto c = ComputeConsequences(body);
        std::printf("%-22s %6.2f %6.2f %6.2f %6.2f %6.2f %6.2f %6.2f %6.2f %6.2f %6.2f\n", plan.name, body.mass,
                    c.max_speed, c.acceleration, c.wading_depth, c.aquatic_mobility, c.slope_penalty,
                    c.damage_taken_scale, c.feeding_reach, c.transport_cost_scale, c.structural_basal_scale);
        scores.push_back({c.max_speed, c.acceleration, c.wading_depth, c.aquatic_mobility, -c.slope_penalty,
                          -c.damage_taken_scale, c.feeding_reach, -c.transport_cost_scale,
                          -c.structural_basal_scale});
    }
    for (std::size_t i = 0; i < scores.size(); ++i) {
        bool dominates_all = true;
        for (std::size_t j = 0; j < scores.size() && dominates_all; ++j) {
            if (i == j) continue;
            for (std::size_t axis = 0; axis < scores[i].size(); ++axis) {
                if (scores[i][axis] < scores[j][axis]) {
                    dominates_all = false;
                    break;
                }
            }
        }
        EXPECT_FALSE(dominates_all) << plans[i].name << " is at least as good as every plan on every axis";
    }
}

TEST(BodyPlan, MutationEffectsAreMostlySmallWithRareLargeSteps) {
    GenomeStorage storage;
    const auto* parent = storage.get(storage.create_random(424242));
    const auto parent_body = DevelopBody(PlanGenes(*parent->body()), parent->body()->mass_density());
    const auto parent_speed = ComputeConsequences(parent_body).max_speed;
    std::vector<double> speed_change;
    std::vector<double> mass_change;
    ReproConfig config{};
    for (std::uint64_t seed = 0; seed < 10000; ++seed) {
        const auto child = mutate(*parent->UnPack(), config, seed);
        const auto body = DevelopBody(PlanGenes(*child.body), child.body->mass_density);
        speed_change.push_back(std::abs(ComputeConsequences(body).max_speed / parent_speed - 1.0));
        mass_change.push_back(std::abs(body.mass / parent_body.mass - 1.0));
    }
    std::printf("|d speed| p50 %.4f p90 %.4f p99 %.4f max %.4f\n", Quantile(speed_change, 0.5),
                Quantile(speed_change, 0.9), Quantile(speed_change, 0.99), Quantile(speed_change, 1.0));
    std::printf("|d mass|  p50 %.4f p90 %.4f p99 %.4f max %.4f\n", Quantile(mass_change, 0.5),
                Quantile(mass_change, 0.9), Quantile(mass_change, 0.99), Quantile(mass_change, 1.0));
    EXPECT_LT(Quantile(mass_change, 0.5), 0.05);
    EXPECT_GT(Quantile(mass_change, 0.99), 0.20);
}

TEST(BodyPlan, DuplicationLossAndCrossoverRespectSegmentLimits) {
    Pcg32 rng(7);
    BodyPlanGenes genes = ReferenceBodyPlan();
    for (int i = 0; i < 2000; ++i) {
        MutateBodyPlan(genes, rng, 1.0, 0.3);
        ASSERT_GE(genes.segment_count, 1);
        ASSERT_LE(genes.segment_count, kMaxBodySegments);
    }
    const auto donor = Plan(5, true, 0.3f, 0.06f, 0.3f);
    const auto other = Plan(2, false, 0.6f, 0.04f, 0.5f);
    for (int i = 0; i < 50; ++i) {
        const auto child = CrossBodyPlans(donor, other, rng);
        EXPECT_EQ(child.segment_count, donor.segment_count);
    }
}

TEST(BodyPlan, NeutralModeRemovesPhysicalEffectsOfThePlan) {
    GenomeStorage storage;
    auto genome = *storage.get(storage.create_random(99))->UnPack();
    auto variant = genome;
    variant.body = std::make_unique<evolution::genome::BodyT>(*genome.body);
    variant.body->size = std::make_unique<evolution::genome::Vec3FT>(*genome.body->size);
    variant.body->color = std::make_unique<evolution::genome::Vec3FT>(*genome.body->color);
    variant.body->plan = MakeBodyPlanT(Plan(6, false, 0.3f, 0.05f, 0.16f, 0.0f, 0.7f, 0.9f, 0.2f));
    const GenomeId id_a = storage.insert(std::move(genome));
    const GenomeId id_b = storage.insert(std::move(variant));
    ASSERT_NE(id_a, id_b);

    for (const bool neutral : {false, true}) {
        evolution::sim::SimulationApp app;
        auto tuning = std::make_unique<evolution::sim::EvolutionTuning>();
        tuning->morphology_neutral = neutral;
        app.world().set_evolution_tuning(std::move(tuning));
        auto& registry = app.registry();
        const auto a = registry.create();
        const auto b = registry.create();
        ASSERT_TRUE(PhenotypeBuilder::build(id_a, registry, a, storage, &app.world()).ok);
        ASSERT_TRUE(PhenotypeBuilder::build(id_b, registry, b, storage, &app.world()).ok);
        const auto& la = registry.get<evolution::sim::LocomotionTraitsComponent>(a);
        const auto& lb = registry.get<evolution::sim::LocomotionTraitsComponent>(b);
        const bool same_physics = la.max_speed == lb.max_speed && la.aquatic_mobility == lb.aquatic_mobility &&
                                  la.wading_depth == lb.wading_depth &&
                                  registry.get<evolution::sim::KinematicsComponent>(a).inverse_mass ==
                                      registry.get<evolution::sim::KinematicsComponent>(b).inverse_mass &&
                                  registry.get<evolution::sim::MorphologyComponent>(a).damage_taken_scale ==
                                      registry.get<evolution::sim::MorphologyComponent>(b).damage_taken_scale;
        EXPECT_EQ(same_physics, neutral);
        // The creature's own plan is always reported.
        EXPECT_NE(registry.get<evolution::sim::MorphologyComponent>(a).segment_count,
                  registry.get<evolution::sim::MorphologyComponent>(b).segment_count);
    }
}
