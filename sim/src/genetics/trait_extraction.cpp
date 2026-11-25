#include "evolution/genetics/trait_extraction.h"

#include "evolution/genetics/body_plan.h"

#include "evolution/genetics/genome_types.h"

#include <algorithm>
#include <cmath>

namespace evolution::genetics {

namespace {

constexpr double kMinSize = 0.1;
constexpr double kMaxSize = 10.0;
constexpr double kMinDensity = 100.0;
constexpr double kMaxDensity = 5000.0;
constexpr double kMinBrainParams = 10.0;
constexpr double kMaxBrainParams = 10000.0;

[[nodiscard]] double Normalize(double value, double min_val, double max_val) noexcept {
    const double range = max_val - min_val;
    if (range < 1e-9) {
        return 0.5;
    }
    const double clamped = std::clamp(value, min_val, max_val);
    return (clamped - min_val) / range;
}

[[nodiscard]] double ExtractBrainSize(const evolution::genome::Genome& genome) noexcept {
    double params = 0.0;
    if (const auto* cache = genome.cached()) {
        params = static_cast<double>(cache->brain_params());
    } else {
        // Fallback: estimate from brain structure
        if (genome.brain_kind() == evolution::genome::BrainKind::MLP) {
            if (const auto* mlp = genome.mlp()) {
                const auto* weights = mlp->weights();
                const auto* biases = mlp->biases();
                params = static_cast<double>((weights ? weights->size() : 0) +
                                             (biases ? biases->size() : 0));
            }
        } else if (genome.brain_kind() == evolution::genome::BrainKind::EvoRnn) {
            if (const auto* rnn = genome.evornn()) {
                params = static_cast<double>(
                    (rnn->input_weights() ? rnn->input_weights()->size() : 0) +
                    (rnn->recurrent_weights() ? rnn->recurrent_weights()->size() : 0) +
                    (rnn->gate_input_weights() ? rnn->gate_input_weights()->size() : 0) +
                    (rnn->gate_hidden_weights() ? rnn->gate_hidden_weights()->size() : 0) +
                    (rnn->hidden_biases() ? rnn->hidden_biases()->size() : 0) +
                    (rnn->gate_biases() ? rnn->gate_biases()->size() : 0) +
                    (rnn->output_weights() ? rnn->output_weights()->size() : 0) +
                    (rnn->output_biases() ? rnn->output_biases()->size() : 0));
            }
        } else if (genome.brain_kind() == evolution::genome::BrainKind::Affinity) {
            if (const auto* aff = genome.affinity()) {
                params = static_cast<double>((aff->in_tx() ? aff->in_tx()->size() : 0) +
                                             (aff->hid_tx() ? aff->hid_tx()->size() : 0) +
                                             (aff->hid_rx() ? aff->hid_rx()->size() : 0) +
                                             (aff->out_rx() ? aff->out_rx()->size() : 0));
            }
        } else if (const auto* neat = genome.neat()) {
            const auto* conns = neat->conns();
            const auto* nodes = neat->nodes();
            params = static_cast<double>((conns ? conns->size() : 0) +
                                         (nodes ? nodes->size() : 0));
        }
    }
    return Normalize(params, kMinBrainParams, kMaxBrainParams);
}

}  // namespace

std::array<double, 8> ExtractTraitVector(const evolution::genome::Genome& genome) noexcept {
    std::array<double, 8> traits{0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5};

    if (const auto* body = genome.body()) {
        const auto morph = DevelopBody(PlanGenes(*body), body->mass_density());
        traits[0] = Normalize(0.5 * morph.length / kBodyLengthScale, kMinSize, kMaxSize);
        traits[1] = Normalize(0.5 * morph.height / kBodyLengthScale, kMinSize, kMaxSize);
        traits[2] = Normalize(0.5 * morph.width / kBodyLengthScale, kMinSize, kMaxSize);
        traits[3] = Normalize(static_cast<double>(body->mass_density()), kMinDensity, kMaxDensity);
        if (const auto* color = body->color()) {
            traits[4] = std::clamp(static_cast<double>(color->x()), 0.0, 1.0);
            traits[5] = std::clamp(static_cast<double>(color->y()), 0.0, 1.0);
            traits[6] = std::clamp(static_cast<double>(color->z()), 0.0, 1.0);
        }
    }

    traits[7] = ExtractBrainSize(genome);
    return traits;
}

std::array<double, 8> ExtractTraitVector(const evolution::genome::GenomeT& genome) noexcept {
    std::array<double, 8> traits{0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5};

    if (const auto* body = genome.body.get()) {
        const auto morph = DevelopBody(PlanGenes(*body), body->mass_density);
        traits[0] = Normalize(0.5 * morph.length / kBodyLengthScale, kMinSize, kMaxSize);
        traits[1] = Normalize(0.5 * morph.height / kBodyLengthScale, kMinSize, kMaxSize);
        traits[2] = Normalize(0.5 * morph.width / kBodyLengthScale, kMinSize, kMaxSize);
        traits[3] = Normalize(static_cast<double>(body->mass_density), kMinDensity, kMaxDensity);
        if (const auto* color = body->color.get()) {
            traits[4] = std::clamp(static_cast<double>(color->x), 0.0, 1.0);
            traits[5] = std::clamp(static_cast<double>(color->y), 0.0, 1.0);
            traits[6] = std::clamp(static_cast<double>(color->z), 0.0, 1.0);
        }
    }

    if (const auto* cache = genome.cached.get()) {
        traits[7] = Normalize(static_cast<double>(cache->brain_params), kMinBrainParams, kMaxBrainParams);
    } else {
        double params = 0.0;
        if (genome.brain_kind == evolution::genome::BrainKind::MLP && genome.mlp) {
            params = static_cast<double>(genome.mlp->weights.size() + genome.mlp->biases.size());
        } else if (genome.brain_kind == evolution::genome::BrainKind::EvoRnn && genome.evornn) {
            params = static_cast<double>(genome.evornn->input_weights.size() +
                                         genome.evornn->recurrent_weights.size() +
                                         genome.evornn->gate_input_weights.size() +
                                         genome.evornn->gate_hidden_weights.size() +
                                         genome.evornn->hidden_biases.size() +
                                         genome.evornn->gate_biases.size() +
                                         genome.evornn->output_weights.size() +
                                         genome.evornn->output_biases.size());
        } else if (genome.brain_kind == evolution::genome::BrainKind::Affinity && genome.affinity) {
            params = static_cast<double>(genome.affinity->in_tx.size() +
                                         genome.affinity->hid_tx.size() +
                                         genome.affinity->hid_rx.size() +
                                         genome.affinity->out_rx.size());
        } else if (genome.neat) {
            params = static_cast<double>(genome.neat->conns.size() + genome.neat->nodes.size());
        }
        traits[7] = Normalize(params, kMinBrainParams, kMaxBrainParams);
    }

    return traits;
}

double TraitCosineDistance(const std::array<double, 8>& a, const std::array<double, 8>& b) noexcept {
    double dot = 0.0;
    double norm_a = 0.0;
    double norm_b = 0.0;

    for (std::size_t i = 0; i < 8; ++i) {
        dot += a[i] * b[i];
        norm_a += a[i] * a[i];
        norm_b += b[i] * b[i];
    }

    const double norm_a_sqrt = std::sqrt(norm_a);
    const double norm_b_sqrt = std::sqrt(norm_b);

    if (norm_a_sqrt < 1e-9 || norm_b_sqrt < 1e-9) {
        return 1.0;  // Orthogonal or zero vectors
    }

    const double cosine = dot / (norm_a_sqrt * norm_b_sqrt);
    const double clamped_cosine = std::clamp(cosine, -1.0, 1.0);
    return 1.0 - clamped_cosine;  // Distance: 0 = identical, 2 = opposite
}

}  // namespace evolution::genetics
