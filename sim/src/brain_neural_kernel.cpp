#include "evolution/sim/brain_neural_kernel.h"
#include "evolution/sim/components/brain.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace evolution::sim {

std::pair<double, double> ComputePlasticityAdjust(const evolution::genome::ModulePlasticity* plasticity,
                                                  const std::array<double, 6>& features) noexcept {
    if (plasticity == nullptr) return {0.0, 1.0};
    double bias_adjust = 0.0;
    if (const auto* bias = plasticity->bias_coeffs()) {
        for (std::size_t i = 0; i < std::min<std::size_t>(bias->size(), features.size()); ++i) {
            bias_adjust += static_cast<double>((*bias)[i]) * features[i];
        }
    }
    double scale_delta = 0.0;
    if (const auto* scale = plasticity->scale_coeffs()) {
        for (std::size_t i = 0; i < std::min<std::size_t>(scale->size(), features.size()); ++i) {
            scale_delta += static_cast<double>((*scale)[i]) * features[i];
        }
    }
    return {bias_adjust, std::clamp(1.0 + scale_delta, 0.1, 3.0)};
}

namespace {

// Gated recurrent unit: hidden[h] = (1 - u) * previous[h] + u * tanh(candidate), with the update
// gate u = sigmoid(gate). Outputs read the inputs and the new hidden state.
void EvaluateEvoRnn(const evolution::genome::EvoRnn& rnn,
                    std::span<const double> inputs,
                    BrainRuntimeMemoryComponent& runtime,
                    std::span<double> outputs) noexcept {
    const auto* input_weights = rnn.input_weights();
    const auto* recurrent_weights = rnn.recurrent_weights();
    const auto* gate_input_weights = rnn.gate_input_weights();
    const auto* gate_hidden_weights = rnn.gate_hidden_weights();
    const auto* hidden_biases = rnn.hidden_biases();
    const auto* gate_biases = rnn.gate_biases();
    const auto* output_weights = rnn.output_weights();
    const auto* output_biases = rnn.output_biases();
    if (!input_weights || !recurrent_weights || !gate_input_weights || !gate_hidden_weights ||
        !hidden_biases || !gate_biases || !output_weights || !output_biases) {
        return;
    }

    const auto hidden_count =
        std::min<std::size_t>(runtime.hidden.size(), std::max<std::uint32_t>(1U, rnn.hidden_count()));
    const auto input_count = std::min<std::size_t>(inputs.size(), rnn.input_count());
    const auto output_count = std::min<std::size_t>(outputs.size(), rnn.output_count());
    if (!hidden_count || !output_count) return;

    const auto previous = runtime.hidden;
    for (std::size_t h = 0; h < hidden_count; ++h) {
        double candidate = h < hidden_biases->size() ? hidden_biases->Get(h) : 0.;
        double gate = h < gate_biases->size() ? gate_biases->Get(h) : -1.;
        const auto input_row = h * static_cast<std::size_t>(rnn.input_count());
        for (std::size_t i = 0; i < input_count; ++i) {
            if (input_row + i < input_weights->size()) candidate += input_weights->Get(input_row + i) * inputs[i];
            if (input_row + i < gate_input_weights->size()) gate += gate_input_weights->Get(input_row + i) * inputs[i];
        }
        const auto hidden_row = h * static_cast<std::size_t>(rnn.hidden_count());
        for (std::size_t j = 0; j < hidden_count; ++j) {
            if (hidden_row + j < recurrent_weights->size()) {
                candidate += recurrent_weights->Get(hidden_row + j) * previous[j];
            }
            if (hidden_row + j < gate_hidden_weights->size()) {
                gate += gate_hidden_weights->Get(hidden_row + j) * previous[j];
            }
        }
        const double update = 1. / (1. + std::exp(-gate));
        runtime.hidden[h] = std::clamp((1. - update) * previous[h] + update * std::tanh(candidate), -1., 1.);
    }

    const auto stride = static_cast<std::size_t>(rnn.input_count() + rnn.hidden_count());
    for (std::size_t o = 0; o < output_count; ++o) {
        double value = o < output_biases->size() ? output_biases->Get(o) : 0.;
        const auto row = o * stride;
        for (std::size_t i = 0; i < input_count; ++i) {
            if (row + i < output_weights->size()) value += output_weights->Get(row + i) * inputs[i];
        }
        const auto hidden_offset = row + static_cast<std::size_t>(rnn.input_count());
        for (std::size_t h = 0; h < hidden_count; ++h) {
            if (hidden_offset + h < output_weights->size()) {
                value += output_weights->Get(hidden_offset + h) * runtime.hidden[h];
            }
        }
        outputs[o] = std::tanh(value);
    }
}

}  // namespace

void EvaluatePreparedNeuralModules(std::span<const PreparedNeuralModule> modules,
                                   std::span<const double> inputs,
                                   std::span<double> outputs,
                                   BrainRuntimeMemoryComponent* recurrent,
                                   bool blend,
                                   std::vector<double>& buffer,
                                   std::vector<double>& weights) {
    std::fill(outputs.begin(), outputs.end(), 0.);
    weights.assign(outputs.size(), 0.);
    for (const auto& module : modules) {
        std::span<double> destination = outputs;
        if (blend) {
            buffer.assign(module.output_count, 0.);
            destination = buffer;
        }
        if (module.mlp) {
            genetics::BrainMlp::Evaluate(*module.mlp, inputs, destination);
        } else if (module.neat) {
            module.neat->evaluate(inputs, destination);
        } else if (module.rnn && recurrent) {
            EvaluateEvoRnn(*module.rnn, inputs, *recurrent, destination);
        }
        if (blend) {
            for (std::size_t o = 0; o < std::min(outputs.size(), destination.size()); ++o) {
                outputs[o] += module.gate * (destination[o] + module.plasticity.first) * module.plasticity.second;
                weights[o] += module.gate;
            }
        }
    }
    if (blend) {
        for (std::size_t o = 0; o < outputs.size(); ++o) outputs[o] /= std::max(1., weights[o]);
    }
}

}  // namespace evolution::sim
