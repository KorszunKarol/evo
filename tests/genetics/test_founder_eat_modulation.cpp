// Tests that the founder foraging prior makes the brain's eat output (action index 3)
// a meaningful, positive function of the hunger sensory input.
//
// Background: telemetry (`patch_ecology.py` -> `hunger_eat_unmodulated`) previously showed
// that the founder population's eat intent was INVERSELY correlated with hunger, because the
// eat output was driven by food-proximity signals rather than by hunger. The founder prior in
// `genome_storage.cpp` was restructured so hunger is the dominant driver of the eat output and
// food presence is a secondary enabler. These tests lock in that contract directly at the
// brain-evaluation level so a future regression of the prior is caught without needing a full
// live telemetry run.
//
// MLP and NEAT founders are exercised through their public evaluators. EvoRnn has no public
// evaluator, so its eat-output weights are inspected directly to confirm the hunger input is
// the dominant positive driver (the live autonomous-control matrix covers EvoRnn behaviorally).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include "evolution/genetics/brain_mlp.h"
#include "evolution/genetics/brain_neat.h"
#include "evolution/genetics/genome_storage.h"
#include "genome_generated.h"

namespace {

// Input layout mirrors sim/src/brain_inference_system.cpp write_feature order and the
// k*Input constants in sim/src/genetics/genome_storage.cpp.
constexpr std::size_t kFounderBrainInputs = 154;
constexpr std::size_t kEnergyFracInput = 0;
constexpr std::size_t kHungerInput = 1;
constexpr std::size_t kFoodPayoffStrengthInput = 80;
constexpr std::size_t kPositiveFoodConfidenceInput = 82;
constexpr std::size_t kReachableFoodStrengthInput = 84;
constexpr std::size_t kReachableFoodConfidenceInput = 86;
constexpr std::size_t kDistantFoodForwardInput = 152;
constexpr std::size_t kDistantFoodLateralInput = 153;
constexpr std::size_t kEatOutput = 3;
constexpr std::size_t kForwardOutput = 0;
constexpr std::size_t kLateralOutput = 1;

constexpr std::size_t kEatActionOutputCount = 16;

// Build a neutral sensor vector with hunger and a food-proximity envelope set. food_conf in
// [0,1] drives the reachable/positive food confidence + strength signals together so the
// "food present" condition is coherent across the food inputs the prior reads.
std::vector<double> MakeInputs(double hunger, double food_conf) {
    std::vector<double> inputs(kFounderBrainInputs, 0.0);
    const double h = std::clamp(hunger, 0.0, 1.0);
    inputs[kEnergyFracInput] = 1.0 - h;
    inputs[kHungerInput] = h;
    const double f = std::clamp(food_conf, 0.0, 1.0);
    inputs[kReachableFoodConfidenceInput] = f;
    inputs[kPositiveFoodConfidenceInput] = f;
    inputs[kReachableFoodStrengthInput] = 0.8 * f;
    inputs[kFoodPayoffStrengthInput] = 0.8 * f;
    return inputs;
}

double EvaluateMlpEat(const evolution::genome::MLP& mlp, double hunger, double food_conf) {
    const auto inputs = MakeInputs(hunger, food_conf);
    std::vector<double> outputs(kEatActionOutputCount, 0.0);
    evolution::genetics::BrainMlp::Evaluate(
        mlp, std::span<const double>(inputs), std::span<double>(outputs));
    return outputs.size() > kEatOutput ? outputs[kEatOutput] : 0.0;
}

double EvaluateNeatEat(evolution::genetics::BrainNeat& runtime,
                       double hunger,
                       double food_conf) {
    const auto inputs = MakeInputs(hunger, food_conf);
    std::vector<double> outputs(kEatActionOutputCount, 0.0);
    runtime.evaluate(std::span<const double>(inputs), std::span<double>(outputs));
    return outputs.size() > kEatOutput ? outputs[kEatOutput] : 0.0;
}

std::vector<double> MakeDistantFoodInputs(double strength, double bearing) {
    std::vector<double> inputs(kFounderBrainInputs, 0.0);
    inputs[kEnergyFracInput] = 0.35;
    inputs[kHungerInput] = 0.65;
    const double approach = std::clamp(strength, 0.0, 1.0);
    const double angle = std::clamp(bearing, -1.0, 1.0) * std::acos(-1.0);
    inputs[kDistantFoodForwardInput] = approach * std::cos(angle);
    inputs[kDistantFoodLateralInput] = approach * std::sin(angle);
    return inputs;
}

}  // namespace

// Across many founder genomes, the MLP eat output must be higher when hungry than when
// satiated, both with food present (the converting case) and without food (the autonomous
// "off" case where food inputs are neutralized).
TEST(FounderEatModulation, MlpEatOutputIncreasesWithHunger) {
    evolution::genetics::GenomeStorage storage;
    int mlp_count = 0;
    double hungry_food_sum = 0.0;
    double satiated_food_sum = 0.0;
    double hungry_nofood_sum = 0.0;
    double satiated_nofood_sum = 0.0;

    for (std::uint64_t seed = 1; seed <= 400; ++seed) {
        const auto id = storage.create_random(seed);
        const auto* genome = storage.get(id);
        ASSERT_NE(genome, nullptr);
        if (genome->brain_kind() != evolution::genome::BrainKind::MLP || genome->mlp() == nullptr) {
            continue;
        }
        ++mlp_count;
        hungry_food_sum += EvaluateMlpEat(*genome->mlp(), 0.90, 0.80);
        satiated_food_sum += EvaluateMlpEat(*genome->mlp(), 0.10, 0.80);
        hungry_nofood_sum += EvaluateMlpEat(*genome->mlp(), 0.90, 0.0);
        satiated_nofood_sum += EvaluateMlpEat(*genome->mlp(), 0.10, 0.0);
    }

    ASSERT_GE(mlp_count, 20) << "expected a meaningful number of MLP founder brains";
    const double hungry_food = hungry_food_sum / mlp_count;
    const double satiated_food = satiated_food_sum / mlp_count;
    const double hungry_nofood = hungry_nofood_sum / mlp_count;
    const double satiated_nofood = satiated_nofood_sum / mlp_count;

    // Hunger must raise the eat output by a clear margin in both food conditions.
    EXPECT_GT(hungry_food - satiated_food, 0.20)
        << "hungry_food=" << hungry_food << " satiated_food=" << satiated_food;
    EXPECT_GT(hungry_nofood, satiated_nofood + 0.10)
        << "hungry_nofood=" << hungry_nofood << " satiated_nofood=" << satiated_nofood;
    // A satiated creature should not default to eating just because food is present.
    EXPECT_LT(satiated_food, 0.45) << "satiated_food=" << satiated_food;
}

// Same contract for NEAT founders (recurrent runtime reset between evaluations).
TEST(FounderEatModulation, NeatEatOutputIncreasesWithHunger) {
    evolution::genetics::GenomeStorage storage;
    int neat_count = 0;
    double hungry_food_sum = 0.0;
    double satiated_food_sum = 0.0;
    double hungry_nofood_sum = 0.0;
    double satiated_nofood_sum = 0.0;

    for (std::uint64_t seed = 1; seed <= 400; ++seed) {
        const auto id = storage.create_random(seed);
        const auto* genome = storage.get(id);
        ASSERT_NE(genome, nullptr);
        if (genome->brain_kind() != evolution::genome::BrainKind::NEAT || genome->neat() == nullptr) {
            continue;
        }
        evolution::genetics::BrainNeat runtime(*genome->neat());
        ++neat_count;
        runtime.reset_state();
        hungry_food_sum += EvaluateNeatEat(runtime, 0.90, 0.80);
        runtime.reset_state();
        satiated_food_sum += EvaluateNeatEat(runtime, 0.10, 0.80);
        runtime.reset_state();
        hungry_nofood_sum += EvaluateNeatEat(runtime, 0.90, 0.0);
        runtime.reset_state();
        satiated_nofood_sum += EvaluateNeatEat(runtime, 0.10, 0.0);
    }

    ASSERT_GE(neat_count, 10) << "expected a meaningful number of NEAT founder brains";
    const double hungry_food = hungry_food_sum / neat_count;
    const double satiated_food = satiated_food_sum / neat_count;
    const double hungry_nofood = hungry_nofood_sum / neat_count;
    const double satiated_nofood = satiated_nofood_sum / neat_count;

    EXPECT_GT(hungry_food - satiated_food, 0.20)
        << "hungry_food=" << hungry_food << " satiated_food=" << satiated_food;
    EXPECT_GT(hungry_nofood, satiated_nofood + 0.10)
        << "hungry_nofood=" << hungry_nofood << " satiated_nofood=" << satiated_nofood;
    EXPECT_LT(satiated_food, 0.45) << "satiated_food=" << satiated_food;
}

// EvoRnn has no public evaluator, so inspect the eat-output weights directly: the hunger
// input must be a positive driver of the eat output and must dominate the food-proximity
// inputs (which previously caused the inverse hunger/eat correlation).
TEST(FounderEatModulation, EvoRnnEatOutputHungerWeightDominates) {
    evolution::genetics::GenomeStorage storage;
    int rnn_count = 0;
    int hunger_dominant_count = 0;

    for (std::uint64_t seed = 1; seed <= 400; ++seed) {
        const auto id = storage.create_random(seed);
        const auto* genome = storage.get(id);
        ASSERT_NE(genome, nullptr);
        if (genome->brain_kind() != evolution::genome::BrainKind::EvoRnn || genome->evornn() == nullptr) {
            continue;
        }
        const auto* rnn = genome->evornn();
        const auto* w = rnn->output_weights();
        if (w == nullptr) {
            continue;
        }
        ++rnn_count;
        const std::size_t stride = static_cast<std::size_t>(rnn->input_count()) +
                                   static_cast<std::size_t>(rnn->hidden_count());
        const std::size_t eat_row = kEatOutput * stride;
        if (eat_row + kDistantFoodLateralInput >= w->size()) {
            continue;
        }
        const double hunger_w = static_cast<double>(w->Get(eat_row + kHungerInput));
        const double reach_conf_w = static_cast<double>(w->Get(eat_row + kReachableFoodConfidenceInput));
        const double pos_conf_w = static_cast<double>(w->Get(eat_row + kPositiveFoodConfidenceInput));
        // Hunger must be a positive driver and at least as strong as the food enablers.
        if (hunger_w > 0.5 && hunger_w >= reach_conf_w && hunger_w >= pos_conf_w) {
            ++hunger_dominant_count;
        }
    }

    ASSERT_GE(rnn_count, 10) << "expected a meaningful number of EvoRnn founder brains";
    // The vast majority of EvoRnn founders must have a hunger-dominant eat output.
    EXPECT_GT(hunger_dominant_count, rnn_count * 0.8)
        << "hunger_dominant=" << hunger_dominant_count << " of " << rnn_count;
}

TEST(FounderEatModulation, MlpDistantFoodPriorControlsLocomotionDirection) {
    evolution::genetics::GenomeStorage storage;
    int count = 0;
    int forward_correct = 0;
    int lateral_correct = 0;
    for (std::uint64_t seed = 1; seed <= 400; ++seed) {
        const auto id = storage.create_random(seed);
        const auto* genome = storage.get(id);
        if (genome == nullptr || genome->brain_kind() != evolution::genome::BrainKind::MLP ||
            genome->mlp() == nullptr) {
            continue;
        }
        ++count;
        std::vector<double> outputs(kEatActionOutputCount, 0.0);
        const auto neutral = MakeDistantFoodInputs(0.0, 0.0);
        std::vector<double> neutral_outputs(kEatActionOutputCount, 0.0);
        evolution::genetics::BrainMlp::Evaluate(*genome->mlp(), neutral, neutral_outputs);
        const auto forward = MakeDistantFoodInputs(1.0, 0.0);
        evolution::genetics::BrainMlp::Evaluate(*genome->mlp(), forward, outputs);
        forward_correct += outputs[kForwardOutput] > neutral_outputs[kForwardOutput] ? 1 : 0;
        const auto left = MakeDistantFoodInputs(1.0, 0.5);
        const auto right = MakeDistantFoodInputs(1.0, -0.5);
        std::vector<double> left_outputs(kEatActionOutputCount, 0.0);
        std::vector<double> right_outputs(kEatActionOutputCount, 0.0);
        evolution::genetics::BrainMlp::Evaluate(*genome->mlp(), left, left_outputs);
        evolution::genetics::BrainMlp::Evaluate(*genome->mlp(), right, right_outputs);
        lateral_correct += left_outputs[kLateralOutput] > right_outputs[kLateralOutput] ? 1 : 0;
    }
    ASSERT_GT(count, 20);
    // The prior biases a genetically varied cohort; it must not erase founder diversity.
    EXPECT_GT(forward_correct, count * 0.7)
        << "forward_correct=" << forward_correct << " of " << count;
    EXPECT_GT(lateral_correct, count * 0.7)
        << "lateral_correct=" << lateral_correct << " of " << count;
}

TEST(FounderEatModulation, NeatDistantFoodPriorControlsLocomotionDirection) {
    evolution::genetics::GenomeStorage storage;
    int count = 0;
    int forward_correct = 0;
    int lateral_correct = 0;
    for (std::uint64_t seed = 1; seed <= 400; ++seed) {
        const auto id = storage.create_random(seed);
        const auto* genome = storage.get(id);
        if (genome == nullptr || genome->brain_kind() != evolution::genome::BrainKind::NEAT ||
            genome->neat() == nullptr) {
            continue;
        }
        ++count;
        evolution::genetics::BrainNeat runtime(*genome->neat());
        const auto neutral = MakeDistantFoodInputs(0.0, 0.0);
        std::vector<double> neutral_outputs(kEatActionOutputCount, 0.0);
        runtime.reset_state();
        runtime.evaluate(neutral, neutral_outputs);
        const auto forward = MakeDistantFoodInputs(1.0, 0.0);
        std::vector<double> outputs(kEatActionOutputCount, 0.0);
        runtime.reset_state();
        runtime.evaluate(forward, outputs);
        forward_correct += outputs[kForwardOutput] > neutral_outputs[kForwardOutput] ? 1 : 0;
        const auto left = MakeDistantFoodInputs(1.0, 0.5);
        const auto right = MakeDistantFoodInputs(1.0, -0.5);
        std::vector<double> left_outputs(kEatActionOutputCount, 0.0);
        std::vector<double> right_outputs(kEatActionOutputCount, 0.0);
        runtime.reset_state();
        runtime.evaluate(left, left_outputs);
        runtime.reset_state();
        runtime.evaluate(right, right_outputs);
        lateral_correct += left_outputs[kLateralOutput] > right_outputs[kLateralOutput] ? 1 : 0;
    }
    ASSERT_GT(count, 10);
    EXPECT_GT(forward_correct, count * 0.9)
        << "forward_correct=" << forward_correct << " of " << count;
    EXPECT_GT(lateral_correct, count * 0.9)
        << "lateral_correct=" << lateral_correct << " of " << count;
}

TEST(FounderEatModulation, FounderCohortContainsReachableEatIntent) {
    evolution::genetics::GenomeStorage storage;
    int mlp_count = 0;
    int mlp_eats = 0;
    int neat_count = 0;
    int neat_eats = 0;
    for (std::uint64_t seed = 1; seed <= 400; ++seed) {
        const auto id = storage.create_random(seed);
        const auto* genome = storage.get(id);
        ASSERT_NE(genome, nullptr);
        if (genome->brain_kind() == evolution::genome::BrainKind::MLP && genome->mlp() != nullptr) {
            ++mlp_count;
            mlp_eats += EvaluateMlpEat(*genome->mlp(), 0.65, 0.80) > 0.5 ? 1 : 0;
        } else if (genome->brain_kind() == evolution::genome::BrainKind::NEAT &&
                   genome->neat() != nullptr) {
            ++neat_count;
            evolution::genetics::BrainNeat runtime(*genome->neat());
            runtime.reset_state();
            neat_eats += EvaluateNeatEat(runtime, 0.65, 0.80) > 0.5 ? 1 : 0;
        }
    }
    ASSERT_GT(mlp_count, 20);
    ASSERT_GT(neat_count, 10);
    // Preserve meaningful founder variation while rejecting a cohort whose brain-controlled
    // eat action is effectively unreachable. Live closure validation determines whether the
    // distribution is ecologically sufficient; this unit test only owns pathway capability.
    EXPECT_GT(mlp_eats, mlp_count * 0.4) << "mlp_eats=" << mlp_eats << " of " << mlp_count;
    EXPECT_GT(neat_eats, neat_count * 0.4) << "neat_eats=" << neat_eats << " of " << neat_count;
}
