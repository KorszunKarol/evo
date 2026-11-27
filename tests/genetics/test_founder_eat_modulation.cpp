#include <array>

#include <gtest/gtest.h>

#include "evolution/genetics/brain_affinity.h"
#include "evolution/genetics/genome_storage.h"

namespace {

using namespace evolution;

TEST(FounderEatModulation, FoodInReachDrivesEatingAcrossHungerLevels) {
    genetics::GenomeStorage storage;
    for (std::uint64_t seed = 1; seed <= 64; ++seed) {
        const auto* genome = storage.get(storage.create_random(seed));
        ASSERT_NE(genome->affinity(), nullptr);
        const auto brain = genetics::CompileAffinityBrain(*genome->affinity());
        // RawOptics founders eat at the mouth's touch: plants for herbivores, animals for carnivores.
        const bool carnivore = genome->body()->mass_density() > 780.0f;
        const auto reach = carnivore ? sim::InputPort::PreyInReach : sim::InputPort::FoodInReach;
        for (const float energy : {0.15f, 0.85f}) {
            std::array<float, sim::kBilateralInputCount> inputs{};
            inputs[static_cast<std::size_t>(sim::InputPort::Energy)] = energy;
            for (const float food_in_reach : {0.0f, 1.0f}) {
                inputs[static_cast<std::size_t>(reach)] = food_in_reach;
                genetics::AffinityBrainState state{};
                std::array<float, sim::kBilateralOutputCount> outputs{};
                genetics::StepAffinityBrain(brain, state, inputs, 0.1f, outputs);
                const auto eat = outputs[static_cast<std::size_t>(sim::OutputPort::Eat)];
                EXPECT_EQ(eat > 0.0f, food_in_reach > 0.0f) << "seed=" << seed << " energy=" << energy;
            }
        }
    }
}

}  // namespace
