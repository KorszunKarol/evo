#pragma once
#include <cstddef>
#include <array>
#include <span>
#include <utility>
#include <vector>
#include "evolution/genetics/brain_neat.h"
#include "evolution/genetics/brain_mlp.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/components.h"
namespace evolution::sim {
struct PreparedNeuralModule {
    const evolution::genome::MLP* mlp{nullptr};
    genetics::BrainNeat* neat{nullptr};
    const evolution::genome::EvoRnn* rnn{nullptr};
    std::size_t output_count{0};
    double gate{1.0};
    std::pair<double, double> plasticity{0.0, 1.0};
};
[[nodiscard]] std::pair<double, double> ComputePlasticityAdjust(const evolution::genome::ModulePlasticity*, const std::array<double, 6>&) noexcept;
void EvaluatePreparedNeuralModules(std::span<const PreparedNeuralModule> modules, std::span<const double> inputs, std::span<double> outputs, BrainRuntimeMemoryComponent* recurrent, bool blend_modules, std::vector<double>& module_buffer, std::vector<double>& module_weights);
}
