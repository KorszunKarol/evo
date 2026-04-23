#include <span>
#include <utility>

#include <gtest/gtest.h>

#include "evolution/genetics/brain_mlp.h"

TEST(BrainMlp, EvaluateIsNotNoexcept) {
    EXPECT_FALSE(noexcept(evolution::genetics::BrainMlp::Evaluate(
        std::declval<const evolution::genome::MLP&>(),
        std::declval<std::span<const double>>(),
        std::declval<std::span<double>>())));
}
