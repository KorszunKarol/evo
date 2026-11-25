#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/brain_affinity.h"
#include "evolution/sim/components/physics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "evolution/genetics/body_plan.h"
#include "evolution/genetics/derived_traits.h"
#include "evolution/genetics/genome_ops.h"

namespace evolution::genetics {

namespace {

constexpr float kBodyScale = static_cast<float>(evolution::genetics::kBodyLengthScale);
constexpr float kMinRadius = 0.25f * kBodyScale;
constexpr float kMaxRadius = 1.5f * kBodyScale;
constexpr float kMinDensity = 250.0f;
constexpr float kMaxDensity = 900.0f;
constexpr std::array<char, 8> kCohortMagic{'E', 'V', 'O', 'G', 'C', 'O', 'H', '1'};
constexpr std::uint32_t kCohortVersion = 1;

[[nodiscard]] float RandomBetween(Pcg32& rng, float min, float max) noexcept {
    return static_cast<float>(rng.uniform(min, max));
}

[[nodiscard]] std::unique_ptr<evolution::genome::Vec3FT> MakeVec3Ptr(float x, float y, float z) {
    auto vec = std::make_unique<evolution::genome::Vec3FT>();
    vec->x = x;
    vec->y = y;
    vec->z = z;
    return vec;
}

void PopulateBody(evolution::genome::BodyT& body, Pcg32& rng) {
    const double choice = rng.next_unit();
    if (choice < 0.34) {
        body.shape = evolution::genome::ShapeType::Sphere;
        const float radius = RandomBetween(rng, kMinRadius, kMaxRadius);
        body.size = MakeVec3Ptr(radius, 0.0f, 0.0f);
    } else if (choice < 0.67) {
        body.shape = evolution::genome::ShapeType::CapsuleY;
        const float radius = RandomBetween(rng, kMinRadius * 0.75f, kMaxRadius * 0.8f);
        const float half_height = RandomBetween(rng, 0.4f * kBodyScale, 2.5f * kBodyScale);
        body.size = MakeVec3Ptr(radius, half_height, 0.0f);
    } else {
        body.shape = evolution::genome::ShapeType::Box;
        const float hx = RandomBetween(rng, 0.3f * kBodyScale, 1.0f * kBodyScale);
        const float hy = RandomBetween(rng, 0.3f * kBodyScale, 1.2f * kBodyScale);
        const float hz = RandomBetween(rng, 0.3f * kBodyScale, 1.0f * kBodyScale);
        body.size = MakeVec3Ptr(hx, hy, hz);
    }

    body.mass_density = RandomBetween(rng, kMinDensity, kMaxDensity);
    body.color = MakeVec3Ptr(RandomBetween(rng, 0.1f, 0.9f),
                             RandomBetween(rng, 0.1f, 0.9f),
                             RandomBetween(rng, 0.1f, 0.9f));
}

// Genome input budget must cover the maximum phenotype sensor configuration.
// 8 proprio + 4 contact + 1 threat + 2 pursuit + 16 rays*3 + 24 aggregates +
// 18 memory features + 8 personal patch memory + 10 patch ecology features +
// 8 eco-informational signals + 2 boundary-return signals +
// 15 water/navigation ecology signals + 2 patch food-gradient vector signals +
// 2 brain-gated ready-mate navigation signals + 2 hunger-gated distant-food
// navigation and locomotion feedback signals = 156.
constexpr std::uint32_t kMinBrainInputs = 156;
// Scent layout (sim/include/evolution/sim/scent_sensing.h): 20 features after the 156.
constexpr std::uint32_t kScentBrainInputs = 176;
constexpr std::uint32_t kScentBrainOutputs = 18;
constexpr std::size_t kGroundPlantLateralInput = 157;
constexpr std::size_t kAirPlantLateralInput = 163;
constexpr std::size_t kAirPlantTemporalInput = 164;
constexpr std::size_t kAirMeatMeanInput = 165;
constexpr std::size_t kAirMeatLateralInput = 166;

/// What a founder brain's prior is built from: the scenario's options and the founder's diet.
struct FounderBrainPrior {
    FounderPriorOptions options{};
    bool carnivore{false};
    [[nodiscard]] std::uint32_t input_count() const noexcept { return options.scent_inputs ? kScentBrainInputs : kMinBrainInputs; }
    [[nodiscard]] std::uint32_t output_count() const noexcept { return options.scent_inputs ? kScentBrainOutputs : 16U; }
};
constexpr std::size_t kFoodPayoffBearingInput = 79;
constexpr std::size_t kFoodPayoffStrengthInput = 80;
constexpr std::size_t kPositiveFoodConfidenceInput = 82;
constexpr std::size_t kReachableFoodBearingInput = 83;
constexpr std::size_t kReachableFoodStrengthInput = 84;
constexpr std::size_t kReachableFoodDistInput = 85;
constexpr std::size_t kReachableFoodConfidenceInput = 86;
constexpr std::size_t kHungerInput = 1;
// Pursuit target as an egocentric vector (proximity x cos/sin of bearing), like the mate
// and distant-food senses, so a linear instinct points the desired direction at the prey.
constexpr std::size_t kPursuitForwardInput = 13;
constexpr std::size_t kPursuitLateralInput = 14;
constexpr std::size_t kAttackOutput = 4;
constexpr std::size_t kLocalPatchCapacityInput = 113;
constexpr std::size_t kLocalPatchGrazingInput = 114;
constexpr std::size_t kPatchRecoveryInput = 119;
constexpr std::size_t kPatchBearingInput = 120;
constexpr std::size_t kPatchDistanceInput = 121;
constexpr std::size_t kPatchScoreInput = 122;
constexpr std::size_t kInformationGainInput = 124;
constexpr std::size_t kNoveltyInput = 125;
constexpr std::size_t kEcologicalDepletionCostInput = 127;
constexpr std::size_t kBoundaryReturnBearingInput = 131;
constexpr std::size_t kBoundaryProximityInput = 132;
constexpr std::size_t kReadyMateForwardInput = 150;
constexpr std::size_t kReadyMateLateralInput = 151;
constexpr std::size_t kDistantFoodForwardInput = 152;
constexpr std::size_t kDistantFoodLateralInput = 153;

// `layer` follows the weight-layer convention: it connects sizes[layer] -> sizes[layer+1].
// Biases exist for every non-input layer (sizes[1..]). bias_offsets[layer] gives the
// start index in mlp.biases for the nodes of sizes[layer + 1].
struct MlpLayout {
    std::vector<std::uint32_t> sizes{};
    std::vector<std::size_t> weight_offsets{};
    std::vector<std::size_t> bias_offsets{};
};

[[nodiscard]] MlpLayout BuildMlpLayout(const evolution::genome::MLPT& mlp) {
    MlpLayout layout{};
    layout.sizes.push_back(mlp.input_count);
    layout.sizes.insert(layout.sizes.end(), mlp.hidden_layers.begin(), mlp.hidden_layers.end());
    layout.sizes.push_back(mlp.output_count);
    if (layout.sizes.size() < 2) {
        return layout;
    }

    layout.weight_offsets.reserve(layout.sizes.size() - 1);
    std::size_t offset = 0;
    for (std::size_t layer = 0; layer + 1 < layout.sizes.size(); ++layer) {
        layout.weight_offsets.push_back(offset);
        offset += static_cast<std::size_t>(layout.sizes[layer]) *
                  static_cast<std::size_t>(layout.sizes[layer + 1]);
    }

    // Biases are stored contiguously for layers sizes[1..]. bias_offsets mirrors the
    // weight-layer indexing so bias_offsets[layer] is the base for sizes[layer + 1].
    layout.bias_offsets.reserve(layout.sizes.size() - 1);
    std::size_t bias_offset = 0;
    for (std::size_t layer = 0; layer + 1 < layout.sizes.size(); ++layer) {
        layout.bias_offsets.push_back(bias_offset);
        bias_offset += static_cast<std::size_t>(layout.sizes[layer + 1]);
    }
    return layout;
}

// The scent layout's new inputs (156+) and signal outputs (16, 17) start unconnected and
// silent: zero weights (still mutable) and a negative signal bias, so the "discover" founders
// neither sense scent nor pay for signals until mutation wires them (Astra review 2, P1).
constexpr std::size_t kFirstScentInput = kMinBrainInputs;
constexpr std::size_t kFirstSignalOutput = 16;
constexpr float kSilentSignalBias = -1.0f;

void UnwireScentLayout(evolution::genome::MLPT& mlp) {
    const MlpLayout layout = BuildMlpLayout(mlp);
    if (layout.weight_offsets.empty()) return;
    const std::size_t out_layer = layout.weight_offsets.size() - 1;
    for (std::size_t to = 0; to < layout.sizes[1]; ++to) {
        for (std::size_t from = kFirstScentInput; from < layout.sizes[0]; ++from) {
            mlp.weights[layout.weight_offsets[0] + to * layout.sizes[0] + from] = 0.0f;
        }
    }
    for (std::size_t to = kFirstSignalOutput; to < layout.sizes[out_layer + 1]; ++to) {
        for (std::size_t from = 0; from < layout.sizes[out_layer]; ++from) {
            mlp.weights[layout.weight_offsets[out_layer] + to * layout.sizes[out_layer] + from] = 0.0f;
        }
        mlp.biases[layout.bias_offsets[out_layer] + to] = kSilentSignalBias;
    }
}

void UnwireScentLayout(evolution::genome::NEATT& neat) {
    for (auto& conn : neat.conns) {
        if (conn && (conn->in >= kFirstScentInput || conn->out >= neat.input_count + kFirstSignalOutput)) {
            conn->weight = 0.0f;
        }
    }
    for (auto& node : neat.nodes) {
        if (node && node->id >= neat.input_count + kFirstSignalOutput && node->id < neat.input_count + neat.output_count) {
            node->bias = kSilentSignalBias;
        }
    }
}

void UnwireScentLayout(evolution::genome::EvoRnnT& rnn) {
    const std::size_t inputs = rnn.input_count;
    const std::size_t stride = inputs + rnn.hidden_count;
    for (std::size_t h = 0; h < rnn.hidden_count; ++h) {
        for (std::size_t i = kFirstScentInput; i < inputs; ++i) {
            rnn.input_weights[h * inputs + i] = 0.0f;
            rnn.gate_input_weights[h * inputs + i] = 0.0f;
        }
    }
    for (std::size_t o = 0; o < rnn.output_count; ++o) {
        for (std::size_t i = 0; i < stride; ++i) {
            if (o >= kFirstSignalOutput || (i >= kFirstScentInput && i < inputs)) rnn.output_weights[o * stride + i] = 0.0f;
        }
        if (o >= kFirstSignalOutput) rnn.output_biases[o] = kSilentSignalBias;
    }
}

void AddMlpFounderForagingPrior(evolution::genome::MLPT& mlp, const FounderBrainPrior& prior) {
    const bool search = prior.options.search;
    const MlpLayout layout = BuildMlpLayout(mlp);
    if (layout.sizes.size() < 2 || layout.weight_offsets.empty()) {
        return;
    }

    auto add_weight = [&](std::size_t layer, std::size_t to, std::size_t from, float delta) {
        if (layer >= layout.weight_offsets.size() ||
            layer + 1 >= layout.sizes.size() ||
            from >= layout.sizes[layer] ||
            to >= layout.sizes[layer + 1]) {
            return;
        }
        const std::size_t index = layout.weight_offsets[layer] +
                                  to * static_cast<std::size_t>(layout.sizes[layer]) + from;
        if (index < mlp.weights.size()) {
            mlp.weights[index] += delta;
        }
    };

    // Adjust the bias of a node in non-input layer (layer + 1). Used to give the hunger
    // hidden channel a negative bias so it only activates for genuine hunger, turning the
    // eat output into a hunger-gated reflex rather than a food-presence reflex.
    auto adjust_bias = [&](std::size_t layer, std::size_t node, float delta) {
        if (layer >= layout.bias_offsets.size() ||
            layer + 1 >= layout.sizes.size() ||
            node >= layout.sizes[layer + 1]) {
            return;
        }
        const std::size_t index = layout.bias_offsets[layer] + node;
        if (index < mlp.biases.size()) {
            mlp.biases[index] += delta;
        }
    };

    const std::size_t output_layer = layout.weight_offsets.size() - 1;
    const bool has_hidden = layout.sizes.size() > 2;
    if (!has_hidden) {
        if (search) add_weight(output_layer, 0, kHungerInput, 0.549306f);  // tanh(o) = 0.5 at full hunger
        if (prior.options.scent_inputs && prior.options.scent_seeded) {
            if (prior.carnivore) {  // prey smell of plants: turn up that gradient, go where it rises
                add_weight(output_layer, 1, kGroundPlantLateralInput, 4.0f);
                add_weight(output_layer, 1, kAirPlantLateralInput, 4.0f);
                add_weight(output_layer, 0, kAirPlantTemporalInput, 3.0f);
            } else {  // predators smell of meat: turn away from it, move off
                add_weight(output_layer, 1, kAirMeatLateralInput, -4.0f);
                add_weight(output_layer, 0, kAirMeatMeanInput, 1.0f);
            }
        }
        add_weight(output_layer, 0, kReadyMateForwardInput, 3.50f);
        add_weight(output_layer, 1, kReadyMateLateralInput, 5.00f);
        // Eat intent is hunger-driven: hunger is the dominant term, food presence is a
        // secondary enabler. Satiated creatures do not default to eating.
        add_weight(output_layer, 3, kHungerInput, 2.10f);
        add_weight(output_layer, 3, kReachableFoodConfidenceInput, 0.90f);
        add_weight(output_layer, 3, kPositiveFoodConfidenceInput, 0.50f);
        add_weight(output_layer, 3, kReachableFoodStrengthInput, 0.30f);
        add_weight(output_layer, 0, kDistantFoodForwardInput, 4.00f);
        add_weight(output_layer, 1, kDistantFoodLateralInput, 6.00f);
        adjust_bias(output_layer, 3, -0.50f);
        add_weight(output_layer, 5, kPatchScoreInput, 0.55f);
        add_weight(output_layer, 6, kEcologicalDepletionCostInput, 0.65f);
        add_weight(output_layer, 7, kPatchScoreInput, 0.75f);
        // Hunting instinct, mirroring the foraging one: hunger plus a close target ahead
        // raise attack intent; the target vector steers (forward and lateral components).
        add_weight(output_layer, kAttackOutput, kPursuitForwardInput, 3.00f);
        add_weight(output_layer, kAttackOutput, kHungerInput, 1.50f);
        adjust_bias(output_layer, kAttackOutput, -2.40f);
        add_weight(output_layer, 0, kPursuitForwardInput, 3.00f);
        add_weight(output_layer, 1, kPursuitLateralInput, 6.00f);
        return;
    }

    constexpr std::size_t kGradientForwardChannel = 0;
    constexpr std::size_t kGradientLateralChannel = 1;
    constexpr std::size_t kFoodBearingChannel = 2;
    constexpr std::size_t kFoodStrengthChannel = 3;
    constexpr std::size_t kPatchBearingChannel = 4;
    constexpr std::size_t kPatchScoreChannel = 5;
    constexpr std::size_t kBoundaryBearingChannel = 6;
    constexpr std::size_t kBoundaryProximityChannel = 7;
    constexpr std::size_t kGrazingChannel = 8;
    constexpr std::size_t kDepletionChannel = 9;
    // Dedicated hidden channels that carry the hunger drive and the food-enabler signal
    // through to the eat output. Channel 10 is given a negative bias so it acts as a
    // high-hunger detector; channel 11 aggregates reachable-food presence.
    constexpr std::size_t kHungerChannel = 10;
    constexpr std::size_t kFoodEnablerChannel = 11;
    constexpr std::size_t kMateBearingChannel = 12;
    constexpr std::size_t kMateStrengthChannel = 13;
    constexpr std::size_t kDistantFoodBearingChannel = 14;
    constexpr std::size_t kDistantFoodStrengthChannel = 15;

    add_weight(0, kFoodBearingChannel, kFoodPayoffBearingInput, 0.85f);
    add_weight(0, kFoodStrengthChannel, kFoodPayoffStrengthInput, 1.20f);
    add_weight(0, kFoodStrengthChannel, kReachableFoodConfidenceInput, 0.80f);
    add_weight(0, kPatchBearingChannel, kPatchBearingInput, 0.80f);
    add_weight(0, kPatchScoreChannel, kPatchScoreInput, 1.10f);
    add_weight(0, kPatchScoreChannel, kPatchDistanceInput, -0.45f);
    add_weight(0, kBoundaryBearingChannel, kBoundaryReturnBearingInput, 1.10f);
    add_weight(0, kBoundaryProximityChannel, kBoundaryProximityInput, 1.00f);
    add_weight(0, kGrazingChannel, kLocalPatchGrazingInput, 1.00f);
    add_weight(0, kDepletionChannel, kEcologicalDepletionCostInput, 1.00f);

    // Hunger drive channel: strongly driven by the hunger sensory input, with a negative
    // bias so the channel stays negative until energy is genuinely low (crossover near
    // hunger 0.5, well above the telemetry low-hunger bucket boundary). When satiated the
    // channel is negative and actively suppresses the eat output, so a satiated creature
    // does not eat even when standing on food -- robust to multiple summed modules.
    add_weight(0, kHungerChannel, kHungerInput, 2.40f);
    adjust_bias(0, kHungerChannel, -0.75f);
    // Food-enabler channel: aggregates reachable/positive food presence.
    add_weight(0, kFoodEnablerChannel, kReachableFoodConfidenceInput, 1.00f);
    add_weight(0, kFoodEnablerChannel, kPositiveFoodConfidenceInput, 0.50f);
    add_weight(0, kFoodEnablerChannel, kFoodPayoffStrengthInput, 0.30f);
    add_weight(0, kMateBearingChannel, kReadyMateLateralInput, 2.50f);
    add_weight(0, kMateStrengthChannel, kReadyMateForwardInput, 2.25f);
    add_weight(0, kDistantFoodBearingChannel, kDistantFoodLateralInput, 3.50f);
    add_weight(0, kDistantFoodStrengthChannel, kDistantFoodForwardInput, 3.00f);
    // The pursuit vector is 0 without a target, so the negative bias makes channel 0 a
    // near-prey-ahead detector for the hunting instinct below.
    add_weight(0, kGradientForwardChannel, kPursuitForwardInput, 3.00f);
    adjust_bias(0, kGradientForwardChannel, -1.80f);
    add_weight(0, kGradientLateralChannel, kPursuitLateralInput, 1.40f);

    for (std::size_t layer = 1; layer < output_layer; ++layer) {
        for (std::size_t channel = 0; channel <= kDepletionChannel; ++channel) {
            add_weight(layer, channel, channel, 1.15f);
        }
        add_weight(layer, kHungerChannel, kHungerChannel, 1.15f);
        add_weight(layer, kFoodEnablerChannel, kFoodEnablerChannel, 1.15f);
        add_weight(layer, kMateBearingChannel, kMateBearingChannel, 1.15f);
        add_weight(layer, kMateStrengthChannel, kMateStrengthChannel, 1.15f);
        add_weight(layer, kDistantFoodBearingChannel, kDistantFoodBearingChannel, 1.15f);
        add_weight(layer, kDistantFoodStrengthChannel, kDistantFoodStrengthChannel, 1.15f);
    }

    // Founder locomotion magnitude is driven only by homeostatically gated navigation
    // vectors (food hunger and mate readiness). Proximal food, patch, and pursuit channels
    // remain available to mutation, but are not an unconditional drive prior.
    add_weight(output_layer, 0, kBoundaryProximityChannel, 0.50f);
    add_weight(output_layer, 0, kMateStrengthChannel, 2.75f);
    add_weight(output_layer, 0, kDistantFoodStrengthChannel, 3.50f);

    add_weight(output_layer, 1, kBoundaryBearingChannel, 1.25f);
    add_weight(output_layer, 1, kMateBearingChannel, 3.75f);
    add_weight(output_layer, 1, kDistantFoodBearingChannel, 5.00f);

    // Eat output (3) is hunger-dominant: the hunger channel is the primary driver, the
    // food-enabler channel is a secondary co-signal. A satiated creature (hunger channel
    // near zero) does not emit eat intent even when standing on food, so eat intent becomes
    // a meaningful function of hunger rather than of food proximity alone.
    add_weight(output_layer, 3, kHungerChannel, 5.00f);
    add_weight(output_layer, 3, kFoodEnablerChannel, 1.50f);

    add_weight(output_layer, 5, kFoodStrengthChannel, 0.65f);
    add_weight(output_layer, 5, kPatchScoreChannel, 0.45f);

    add_weight(output_layer, 6, kDepletionChannel, 0.70f);
    add_weight(output_layer, 6, kGrazingChannel, 0.65f);

    add_weight(output_layer, 7, kPatchScoreChannel, 0.90f);

    // Hunting instinct, mirroring the foraging one: a hungry creature with a close
    // pursuit target emits attack intent and turns toward the target. Herbivores
    // never hold a pursuit target, so these weights are inert for them.
    add_weight(output_layer, kAttackOutput, kGradientForwardChannel, 3.00f);
    add_weight(output_layer, kAttackOutput, kHungerChannel, 1.50f);
    adjust_bias(output_layer, kAttackOutput, -0.60f);
    add_weight(output_layer, 0, kGradientForwardChannel, 2.00f);
    add_weight(output_layer, 1, kGradientLateralChannel, 4.00f);
    if (search) {
        // With no prey the detector channel sits near tanh(1.15 tanh(-1.8)) = -0.79 at the last
        // hidden layer, so the 2.0 weight above brakes every founder (measured: starving idle
        // predators throttle 0, brake 0.3-0.7). +1.58 cancels it. The hunger channel runs from
        // -0.62 (sated) to 0.79 (starving) there: 0.39 x channel + 0.24 gives 0 when sated and
        // 0.55 (tanh 0.5) when starving.
        adjust_bias(output_layer, 0, 1.58f + 0.24f);
        add_weight(output_layer, 0, kHungerChannel, 0.39f);
    }
    if (prior.options.scent_inputs && prior.options.scent_seeded) {
        // Hidden channels are all in use: scent rides the unbiased lateral pursuit channel and the
        // distant-food strength channel, which already reach the steering outputs.
        if (prior.carnivore) {
            add_weight(0, kGradientLateralChannel, kGroundPlantLateralInput, 2.0f);
            add_weight(0, kGradientLateralChannel, kAirPlantLateralInput, 2.0f);
            add_weight(0, kDistantFoodStrengthChannel, kAirPlantTemporalInput, 2.0f);
        } else {
            add_weight(0, kGradientLateralChannel, kAirMeatLateralInput, -2.0f);
            add_weight(0, kDistantFoodStrengthChannel, kAirMeatMeanInput, 1.0f);
        }
    }
}

void AddNeatFounderForagingPrior(evolution::genome::NEATT& neat, const FounderBrainPrior& prior) {
    const bool search = prior.options.search;
    auto add_conn_weight = [&](std::size_t output, std::size_t input, float delta) {
        if (input >= neat.input_count || output >= neat.output_count) {
            return;
        }
        const std::uint32_t out_id = neat.input_count + static_cast<std::uint32_t>(output);
        const std::uint32_t in_id = static_cast<std::uint32_t>(input);
        for (auto& conn : neat.conns) {
            if (conn && conn->in == in_id && conn->out == out_id) {
                conn->weight += delta;
                return;
            }
        }
    };

    add_conn_weight(0, kBoundaryProximityInput, 0.55f);
    add_conn_weight(0, kReadyMateForwardInput, 3.50f);

    add_conn_weight(1, kBoundaryReturnBearingInput, 1.35f);
    add_conn_weight(1, kReadyMateLateralInput, 5.00f);

    add_conn_weight(3, kHungerInput, 5.00f);
    add_conn_weight(3, kReachableFoodConfidenceInput, 1.00f);
    add_conn_weight(3, kPositiveFoodConfidenceInput, 0.30f);
    add_conn_weight(3, kReachableFoodStrengthInput, 0.15f);
    add_conn_weight(3, kFoodPayoffStrengthInput, 0.10f);
    add_conn_weight(0, kDistantFoodForwardInput, 4.00f);
    add_conn_weight(1, kDistantFoodLateralInput, 6.00f);

    add_conn_weight(5, kPositiveFoodConfidenceInput, 0.75f);
    add_conn_weight(5, kFoodPayoffStrengthInput, 0.65f);
    add_conn_weight(5, kPatchScoreInput, 0.40f);

    add_conn_weight(6, kHungerInput, 0.30f);
    add_conn_weight(6, kLocalPatchGrazingInput, 0.75f);
    add_conn_weight(6, kEcologicalDepletionCostInput, 0.65f);
    add_conn_weight(6, kPositiveFoodConfidenceInput, -0.50f);

    add_conn_weight(7, kPatchScoreInput, 0.95f);
    add_conn_weight(7, kPatchRecoveryInput, 0.65f);
    add_conn_weight(7, kPatchDistanceInput, -0.45f);
    add_conn_weight(7, kHungerInput, 0.35f);

    // Hunting instinct (attack output bias is set in PopulateNeat).
    add_conn_weight(kAttackOutput, kPursuitForwardInput, 3.00f);
    add_conn_weight(kAttackOutput, kHungerInput, 1.50f);
    add_conn_weight(0, kPursuitForwardInput, 3.00f);
    add_conn_weight(1, kPursuitLateralInput, 6.00f);
    if (search) add_conn_weight(0, kHungerInput, 0.549306f);  // tanh(o) = 0.5 at full hunger
    if (prior.options.scent_inputs && prior.options.scent_seeded) {
        if (prior.carnivore) {
            add_conn_weight(1, kGroundPlantLateralInput, 4.0f);
            add_conn_weight(1, kAirPlantLateralInput, 4.0f);
            add_conn_weight(0, kAirPlantTemporalInput, 3.0f);
        } else {
            add_conn_weight(1, kAirMeatLateralInput, -4.0f);
            add_conn_weight(0, kAirMeatMeanInput, 1.0f);
        }
    }
}

void AddEvoRnnFounderForagingPrior(evolution::genome::EvoRnnT& rnn, const FounderBrainPrior& prior) {
    const bool search = prior.options.search;
    const std::size_t input_count = rnn.input_count;
    const std::size_t hidden_count = rnn.hidden_count;
    const std::size_t stride = input_count + hidden_count;
    auto add_output_weight = [&](std::size_t output, std::size_t input, float delta) {
        const std::size_t index = output * stride + input;
        if (input < input_count && index < rnn.output_weights.size()) {
            rnn.output_weights[index] += delta;
        }
    };

    // Outputs 0/1 are interpreted as egocentric forward/lateral commands for
    // LocomotionV1. This is a weak, mutable founder prior, not a runtime steer.
    add_output_weight(0, kBoundaryProximityInput, 0.75f);
    add_output_weight(0, kReadyMateForwardInput, 3.50f);

    add_output_weight(1, kBoundaryReturnBearingInput, 1.65f);
    add_output_weight(1, kReadyMateLateralInput, 5.00f);

    // Eat output (3) is hunger-dominant. Hunger is the primary driver of eat intent so
    // that a creature emits eat intent when it is genuinely energy-depleted; reachable/
    // positive food presence is a secondary enabler (and drives actual feeding conversion).
    // The harmful negative distance weights are removed: in autonomous (off) mode those
    // distance inputs are clamped to 1.0 and would suppress eat regardless of hunger,
    // which previously produced an inverse hunger/eat correlation.
    add_output_weight(3, kHungerInput, 6.00f);
    add_output_weight(3, kReachableFoodConfidenceInput, 1.40f);
    add_output_weight(3, kPositiveFoodConfidenceInput, 0.55f);
    add_output_weight(3, kReachableFoodStrengthInput, 0.45f);
    add_output_weight(3, kFoodPayoffStrengthInput, 0.30f);
    add_output_weight(0, kDistantFoodForwardInput, 4.00f);
    add_output_weight(1, kDistantFoodLateralInput, 6.00f);

    add_output_weight(5, kPositiveFoodConfidenceInput, 0.90f);
    add_output_weight(5, kFoodPayoffStrengthInput, 0.75f);
    add_output_weight(5, kReachableFoodConfidenceInput, 0.35f);
    add_output_weight(5, kPatchScoreInput, 0.45f);

    add_output_weight(6, kHungerInput, 0.35f);
    add_output_weight(6, kLocalPatchGrazingInput, 0.90f);
    add_output_weight(6, kEcologicalDepletionCostInput, 0.75f);
    add_output_weight(6, kLocalPatchCapacityInput, -0.35f);
    add_output_weight(6, kPositiveFoodConfidenceInput, -0.65f);
    add_output_weight(6, kReachableFoodConfidenceInput, -0.45f);

    add_output_weight(7, kPatchScoreInput, 1.20f);
    add_output_weight(7, kPatchRecoveryInput, 0.85f);
    add_output_weight(7, kPatchDistanceInput, -0.55f);
    add_output_weight(7, kHungerInput, 0.45f);
    add_output_weight(7, kEcologicalDepletionCostInput, 0.40f);
    add_output_weight(7, kInformationGainInput, 0.25f);
    add_output_weight(7, kReachableFoodConfidenceInput, -0.60f);

    add_output_weight(9, kNoveltyInput, 0.55f);
    add_output_weight(9, kInformationGainInput, 0.35f);
    add_output_weight(9, kHungerInput, 0.20f);
    add_output_weight(9, kPositiveFoodConfidenceInput, -0.25f);

    // Hunting instinct (attack output bias is set in PopulateEvoRnn).
    add_output_weight(kAttackOutput, kPursuitForwardInput, 3.00f);
    add_output_weight(kAttackOutput, kHungerInput, 1.50f);
    add_output_weight(0, kPursuitForwardInput, 3.00f);
    add_output_weight(1, kPursuitLateralInput, 6.00f);
    if (search) add_output_weight(0, kHungerInput, 0.549306f);  // tanh(o) = 0.5 at full hunger
    if (prior.options.scent_inputs && prior.options.scent_seeded) {
        if (prior.carnivore) {
            add_output_weight(1, kGroundPlantLateralInput, 4.0f);
            add_output_weight(1, kAirPlantLateralInput, 4.0f);
            add_output_weight(0, kAirPlantTemporalInput, 3.0f);
        } else {
            add_output_weight(1, kAirMeatLateralInput, -4.0f);
            add_output_weight(0, kAirMeatMeanInput, 1.0f);
        }
    }
}

void PopulateMlp(evolution::genome::MLPT& mlp, Pcg32& rng, const FounderBrainPrior& prior = {}) {
    mlp.input_count = prior.input_count();
    mlp.output_count = prior.output_count();
    mlp.hidden_layers = {16, 16};
    mlp.update_rate_hz = RandomBetween(rng, 3.0f, 10.0f);

    const auto layer_sizes = [&]() {
        std::vector<std::uint32_t> layers;
        layers.push_back(mlp.input_count);
        layers.insert(layers.end(), mlp.hidden_layers.begin(), mlp.hidden_layers.end());
        layers.push_back(mlp.output_count);
        return layers;
    }();

    std::size_t total_weights = 0;
    for (std::size_t i = 0; i + 1 < layer_sizes.size(); ++i) {
        total_weights += static_cast<std::size_t>(layer_sizes[i]) *
                         static_cast<std::size_t>(layer_sizes[i + 1]);
    }
    mlp.weights.resize(total_weights);

    std::size_t total_biases = 0;
    for (std::size_t i = 1; i < layer_sizes.size(); ++i) {
        total_biases += static_cast<std::size_t>(layer_sizes[i]);
    }
    mlp.biases.resize(total_biases);

    for (auto& weight : mlp.weights) {
        weight = static_cast<float>(rng.normal(0.0, 0.05));
    }
    for (auto& bias : mlp.biases) {
        bias = static_cast<float>(rng.normal(0.0, 0.03));
    }
    if (prior.options.scent_inputs) UnwireScentLayout(mlp);
    AddMlpFounderForagingPrior(mlp, prior);
}

void PopulateNeat(evolution::genome::NEATT& neat, Pcg32& rng, const FounderBrainPrior& prior = {}) {
    neat.input_count = prior.input_count();
    neat.output_count = prior.output_count();
    neat.update_rate_hz = RandomBetween(rng, 3.0f, 10.0f);

    std::uint32_t next_id = 0;
    neat.nodes.reserve(static_cast<std::size_t>(neat.input_count + neat.output_count));

    for (std::uint32_t i = 0; i < neat.input_count; ++i) {
        auto node = std::make_unique<evolution::genome::NeatNodeT>();
        node->id = next_id++;
        node->type = evolution::genome::NodeType::Input;
        node->bias = 0.0f;
        node->act = evolution::genome::Activation::Linear;
        neat.nodes.push_back(std::move(node));
    }

    for (std::uint32_t i = 0; i < neat.output_count; ++i) {
        auto node = std::make_unique<evolution::genome::NeatNodeT>();
        node->id = next_id++;
        node->type = evolution::genome::NodeType::Output;
        node->bias = static_cast<float>(rng.normal(0.0, 0.03));
        node->act = evolution::genome::Activation::Tanh;
        neat.nodes.push_back(std::move(node));
    }

    std::uint32_t innovation = 1;
    for (std::uint32_t in = 0; in < neat.input_count; ++in) {
        for (std::uint32_t out = neat.input_count; out < neat.input_count + neat.output_count; ++out) {
            auto conn = std::make_unique<evolution::genome::NeatConnT>();
            conn->in = in;
            conn->out = out;
            conn->weight = static_cast<float>(rng.normal(0.0, 0.08));
            conn->enabled = true;
            conn->innovation = innovation++;
            conn->recurrent = false;
            neat.conns.push_back(std::move(conn));
        }
    }
    if (prior.options.scent_inputs) UnwireScentLayout(neat);
    AddNeatFounderForagingPrior(neat, prior);

    // Eat output node bias: strongly negative so that, even when reachable_food_confidence
    // saturates near 1.0 and several gated modules sum together, a satiated creature's
    // per-module eat activation stays below the tanh threshold (so it does not eat just
    // because food is present). The large positive hunger weight then raises eat intent as
    // energy depletes. Deterministic offset (no extra RNG draw) so the genome RNG stream is
    // unchanged.
    const std::uint32_t kEatOutputNode = neat.input_count + 3U;
    if (kEatOutputNode < neat.nodes.size() && neat.nodes[kEatOutputNode]) {
        neat.nodes[kEatOutputNode]->bias -= 1.25f;
    }
    // Attack fires only for a hungry creature near a pursuit target.
    const std::uint32_t attack_node = neat.input_count + static_cast<std::uint32_t>(kAttackOutput);
    if (attack_node < neat.nodes.size() && neat.nodes[attack_node]) {
        neat.nodes[attack_node]->bias -= 2.40f;
    }
}

void PopulateEvoRnn(evolution::genome::EvoRnnT& rnn, Pcg32& rng, const FounderBrainPrior& prior = {}) {
    rnn.input_count = prior.input_count();
    rnn.output_count = prior.output_count();
    rnn.hidden_count = 12;
    rnn.update_rate_hz = RandomBetween(rng, 3.0f, 10.0f);

    const std::size_t input_count = rnn.input_count;
    const std::size_t hidden_count = rnn.hidden_count;
    const std::size_t output_count = rnn.output_count;
    rnn.input_weights.resize(hidden_count * input_count);
    rnn.recurrent_weights.resize(hidden_count * hidden_count);
    rnn.gate_input_weights.resize(hidden_count * input_count);
    rnn.gate_hidden_weights.resize(hidden_count * hidden_count);
    rnn.hidden_biases.resize(hidden_count);
    rnn.gate_biases.resize(hidden_count);
    rnn.output_weights.resize(output_count * (input_count + hidden_count));
    rnn.output_biases.resize(output_count);

    for (auto& weight : rnn.input_weights) {
        weight = static_cast<float>(rng.normal(0.0, 0.22));
    }
    for (auto& weight : rnn.recurrent_weights) {
        weight = static_cast<float>(rng.normal(0.0, 0.10));
    }
    for (auto& weight : rnn.gate_input_weights) {
        weight = static_cast<float>(rng.normal(0.0, 0.16));
    }
    for (auto& weight : rnn.gate_hidden_weights) {
        weight = static_cast<float>(rng.normal(0.0, 0.03));
    }
    for (auto& bias : rnn.hidden_biases) {
        bias = static_cast<float>(rng.normal(0.0, 0.05));
    }
    for (auto& bias : rnn.gate_biases) {
        bias = static_cast<float>(rng.normal(-1.0, 0.15));
    }
    for (auto& weight : rnn.output_weights) {
        weight = static_cast<float>(rng.normal(0.0, 0.08));
    }
    for (auto& bias : rnn.output_biases) {
        bias = static_cast<float>(rng.normal(0.0, 0.08));
    }
    if (rnn.output_biases.size() > 3) {
        // Eat bias is strongly negative so that, even when reachable_food_confidence
        // saturates near 1.0 and several gated modules sum together, a satiated creature's
        // per-module eat activation stays below the tanh threshold: it does not eat just
        // because food is present. The large positive hunger weight then raises eat intent
        // as energy depletes. In autonomous (off) mode the food inputs are neutralized, so
        // this also ensures only genuinely hungry creatures emit eat intent (limiting
        // eat-intent samples that cannot convert into feeding). Same RNG draw count as the
        // original, preserving determinism.
        rnn.output_biases[3] = static_cast<float>(rng.normal(-1.25, 0.12));  // eat
    }
    if (rnn.output_biases.size() > kAttackOutput) {
        // Attack fires only for a hungry creature near a pursuit target (no extra draw).
        rnn.output_biases[kAttackOutput] -= 2.40f;
    }
    if (rnn.output_biases.size() > 5) {
        rnn.output_biases[5] = static_cast<float>(rng.normal(0.85, 0.12));  // forage_here
    }
    if (rnn.output_biases.size() > 6) {
        rnn.output_biases[6] = static_cast<float>(rng.normal(-0.15, 0.10));  // leave_patch
    }
    if (rnn.output_biases.size() > 7) {
        rnn.output_biases[7] = static_cast<float>(rng.normal(0.55, 0.12));  // travel_to_memory
    }
    if (rnn.output_biases.size() > 8) {
        rnn.output_biases[8] = static_cast<float>(rng.normal(0.25, 0.10));  // avoid_danger
    }
    if (rnn.output_biases.size() > 9) {
        rnn.output_biases[9] = static_cast<float>(rng.normal(0.35, 0.12));  // explore
    }
    if (prior.options.scent_inputs) UnwireScentLayout(rnn);
    AddEvoRnnFounderForagingPrior(rnn, prior);
}

flatbuffers::DetachedBuffer PackGenome(const evolution::genome::GenomeT& genome) {
    flatbuffers::FlatBufferBuilder builder(2048);
    const auto offset = evolution::genome::Genome::Pack(builder, &genome);
    builder.Finish(offset);
    return builder.Release();
}

void WriteU32(std::ostream& out, std::uint32_t value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void WriteU64(std::ostream& out, std::uint64_t value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

[[nodiscard]] std::uint32_t ReadU32(std::istream& in) {
    std::uint32_t value = 0;
    in.read(reinterpret_cast<char*>(&value), sizeof(value));
    if (!in) {
        throw std::runtime_error("truncated genome cohort header");
    }
    return value;
}

[[nodiscard]] std::uint64_t ReadU64(std::istream& in) {
    std::uint64_t value = 0;
    in.read(reinterpret_cast<char*>(&value), sizeof(value));
    if (!in) {
        throw std::runtime_error("truncated genome cohort entry");
    }
    return value;
}

evolution::genome::TraitsCacheT MakeTraitsCache(const DerivedTraits& traits) {
    evolution::genome::TraitsCacheT cache{};
    cache.mass = static_cast<float>(traits.mass);
    cache.basal_rate = static_cast<float>(traits.basal_rate);
    cache.brain_cost = static_cast<float>(traits.brain_cost);
    cache.brain_params = static_cast<float>(traits.brain_params);
    cache.module_count =
        static_cast<std::uint16_t>(std::min<std::size_t>(std::numeric_limits<std::uint16_t>::max(),
                                                         traits.module_count));
    cache.trait_latent.clear();
    cache.trait_latent.reserve(traits.trait_latent.size());
    for (double value : traits.trait_latent) {
        cache.trait_latent.push_back(static_cast<float>(value));
    }
    return cache;
}

}  // namespace

GenomeId HashGenomeBuffer(std::span<const std::uint8_t> buffer) noexcept {
    constexpr GenomeId kOffset = 1469598103934665603ULL;
    constexpr GenomeId kPrime = 1099511628211ULL;
    GenomeId hash = kOffset;
    for (const auto byte : buffer) {
        hash ^= static_cast<GenomeId>(byte);
        hash *= kPrime;
    }
    return hash;
}

GenomeId GenomeStorage::create_random(std::uint64_t seed, FounderPriorOptions options) {
    evolution::genome::GenomeT genome{};
    genome.version = 1;
    genome.id = 0;
    genome.generation = 0;
    genome.rng_seed = seed;
    genome.parents.clear();

    Pcg32 rng(seed);

    genome.body = std::make_unique<evolution::genome::BodyT>();
    PopulateBody(*genome.body, rng);
    {
        // Founder body plan: the legacy primitive's plan with independent variation,
        // drawn from its own stream so the founder brain draws are unchanged.
        Pcg32 plan_rng(seed ^ 0x3C6EF372FE94F82BULL);
        auto plan = PlanGenes(*genome.body);
        JitterFounderPlan(plan, plan_rng);
        genome.body->plan = MakeBodyPlanT(plan);
    }
    // Heritable diet: carnivore when body mass density exceeds 780 (as founder seeding reads it).
    const FounderBrainPrior founder_prior{options, genome.body->mass_density > 780.0f};

    if (options.affinity_brain) {
        genome.brain_kind = evolution::genome::BrainKind::Affinity;
        genome.affinity = std::make_unique<evolution::genome::AffinityBrainT>(
            CreateFounderAffinityBrain(rng, options.scent_seeded, founder_prior.carnivore));
        genome.mlp.reset();
        genome.neat.reset();
        genome.evornn.reset();
        genome.modules.clear();
        genome.gating.reset();
    } else {
    constexpr std::uint32_t kContextSize = 6;
    const std::size_t module_count = 1 + static_cast<std::size_t>(rng.next_u32() % 3);

    genome.modules.clear();
    genome.modules.reserve(module_count);

    for (std::size_t i = 0; i < module_count; ++i) {
        auto module = std::make_unique<evolution::genome::BrainModuleT>();
        const double brain_choice = rng.next_unit();
        module->kind = brain_choice < 0.45 ? evolution::genome::BrainKind::MLP
                     : brain_choice < 0.70 ? evolution::genome::BrainKind::NEAT
                                           : evolution::genome::BrainKind::EvoRnn;
        if (module->kind == evolution::genome::BrainKind::MLP) {
            auto mlp = std::make_unique<evolution::genome::MLPT>();
            PopulateMlp(*mlp, rng, founder_prior);
            module->mlp = std::move(mlp);
            module->neat.reset();
            module->evornn.reset();
        } else if (module->kind == evolution::genome::BrainKind::NEAT) {
            auto neat = std::make_unique<evolution::genome::NEATT>();
            PopulateNeat(*neat, rng, founder_prior);
            module->neat = std::move(neat);
            module->mlp.reset();
            module->evornn.reset();
        } else {
            auto rnn = std::make_unique<evolution::genome::EvoRnnT>();
            PopulateEvoRnn(*rnn, rng, founder_prior);
            module->evornn = std::move(rnn);
            module->mlp.reset();
            module->neat.reset();
        }
        module->plasticity = std::make_unique<evolution::genome::ModulePlasticityT>();
        auto& plasticity = *module->plasticity;
        plasticity.bias_coeffs.assign(kContextSize,
                                      static_cast<float>(rng.normal(0.0, 0.05)));
        plasticity.scale_coeffs.assign(kContextSize,
                                       static_cast<float>(rng.normal(0.0, 0.02)));
        plasticity.trace_gain = static_cast<float>(rng.uniform(0.0, 0.35));
        plasticity.trace_decay = static_cast<float>(rng.uniform(0.02, 0.15));
        genome.modules.push_back(std::move(module));
    }

    if (!genome.modules.empty()) {
        const auto* first = genome.modules.front().get();
        if (first->kind == evolution::genome::BrainKind::MLP && first->mlp) {
            genome.brain_kind = evolution::genome::BrainKind::MLP;
            genome.mlp = std::make_unique<evolution::genome::MLPT>(*first->mlp);
            genome.neat.reset();
            genome.evornn.reset();
        } else if (first->kind == evolution::genome::BrainKind::NEAT && first->neat) {
            genome.brain_kind = evolution::genome::BrainKind::NEAT;
            genome.neat = std::make_unique<evolution::genome::NEATT>(*first->neat);
            genome.mlp.reset();
            genome.evornn.reset();
        } else if (first->kind == evolution::genome::BrainKind::EvoRnn && first->evornn) {
            genome.brain_kind = evolution::genome::BrainKind::EvoRnn;
            genome.evornn = std::make_unique<evolution::genome::EvoRnnT>(*first->evornn);
            genome.mlp.reset();
            genome.neat.reset();
        } else {
            genome.brain_kind = evolution::genome::BrainKind::MLP;
            genome.mlp = std::make_unique<evolution::genome::MLPT>();
            PopulateMlp(*genome.mlp, rng);
            genome.neat.reset();
            genome.evornn.reset();
        }
    } else {
        genome.brain_kind = evolution::genome::BrainKind::MLP;
        genome.mlp = std::make_unique<evolution::genome::MLPT>();
        PopulateMlp(*genome.mlp, rng);
        genome.neat.reset();
        genome.evornn.reset();
        auto module = std::make_unique<evolution::genome::BrainModuleT>();
        module->kind = evolution::genome::BrainKind::MLP;
        module->mlp = std::make_unique<evolution::genome::MLPT>(*genome.mlp);
        module->neat.reset();
        module->evornn.reset();
        module->plasticity = std::make_unique<evolution::genome::ModulePlasticityT>();
        module->plasticity->bias_coeffs.assign(kContextSize, 0.0f);
        module->plasticity->scale_coeffs.assign(kContextSize, 0.0f);
        module->plasticity->trace_gain = 0.0f;
        module->plasticity->trace_decay = 0.0f;
        genome.modules.push_back(std::move(module));
    }

    genome.gating = std::make_unique<evolution::genome::BrainGatingT>();
    genome.gating->context_size = kContextSize;
    genome.gating->epsilon = 0.05f;
    genome.gating->mlp = std::make_unique<evolution::genome::MLPT>();
    auto& gating_mlp = *genome.gating->mlp;
    gating_mlp.input_count = kContextSize;
    gating_mlp.output_count = static_cast<std::uint32_t>(genome.modules.size());
    gating_mlp.hidden_layers = {8};
    gating_mlp.update_rate_hz = 18.0f;
    const auto gating_layers = [&]() {
        std::vector<std::uint32_t> sizes;
        sizes.push_back(gating_mlp.input_count);
        sizes.insert(sizes.end(), gating_mlp.hidden_layers.begin(), gating_mlp.hidden_layers.end());
        sizes.push_back(gating_mlp.output_count);
        return sizes;
    }();
    std::size_t gating_weight_count = 0;
    for (std::size_t i = 0; i + 1 < gating_layers.size(); ++i) {
        gating_weight_count += static_cast<std::size_t>(gating_layers[i]) *
                               static_cast<std::size_t>(gating_layers[i + 1]);
    }
    gating_mlp.weights.resize(gating_weight_count);
    for (auto& weight : gating_mlp.weights) {
        weight = static_cast<float>(rng.normal(0.0, 0.08));
    }
    std::size_t gating_bias_count = 0;
    for (std::size_t i = 1; i < gating_layers.size(); ++i) {
        gating_bias_count += static_cast<std::size_t>(gating_layers[i]);
    }
    gating_mlp.biases.resize(gating_bias_count);
    const std::size_t output_bias_offset = gating_bias_count - gating_mlp.output_count;
    for (std::size_t i = 0; i < output_bias_offset; ++i) {
        gating_mlp.biases[i] = static_cast<float>(rng.normal(0.0, 0.05));
    }
    for (std::size_t i = 0; i < gating_mlp.output_count; ++i) {
        gating_mlp.biases[output_bias_offset + i] = 1.25f;
    }
    }  // end legacy multi-module brain path

    genome.preference = std::make_unique<evolution::genome::PreferenceNetT>();
    genome.preference->trait_scale = 1.0f;
    genome.preference->mlp = std::make_unique<evolution::genome::MLPT>();
    auto& preference_mlp = *genome.preference->mlp;
    preference_mlp.input_count = 8;
    preference_mlp.output_count = 1;
    preference_mlp.hidden_layers = {12};
    preference_mlp.update_rate_hz = 6.0f;
    const auto preference_layers = [&]() {
        std::vector<std::uint32_t> sizes;
        sizes.push_back(preference_mlp.input_count);
        sizes.insert(sizes.end(), preference_mlp.hidden_layers.begin(), preference_mlp.hidden_layers.end());
        sizes.push_back(preference_mlp.output_count);
        return sizes;
    }();
    std::size_t preference_weight_count = 0;
    for (std::size_t i = 0; i + 1 < preference_layers.size(); ++i) {
        preference_weight_count += static_cast<std::size_t>(preference_layers[i]) *
                                   static_cast<std::size_t>(preference_layers[i + 1]);
    }
    preference_mlp.weights.resize(preference_weight_count);
    for (auto& weight : preference_mlp.weights) {
        weight = static_cast<float>(rng.normal(0.0, 0.07));
    }
    std::size_t preference_bias_count = 0;
    for (std::size_t i = 1; i < preference_layers.size(); ++i) {
        preference_bias_count += static_cast<std::size_t>(preference_layers[i]);
    }
    preference_mlp.biases.resize(preference_bias_count);
    const std::size_t pref_output_offset = preference_bias_count - preference_mlp.output_count;
    for (std::size_t i = 0; i < pref_output_offset; ++i) {
        preference_mlp.biases[i] = static_cast<float>(rng.normal(0.0, 0.04));
    }
    preference_mlp.biases[pref_output_offset] = -0.35f;

    genome.mutator = std::make_unique<evolution::genome::MutatorT>();
    genome.mutator->mutate_rate_struct = static_cast<float>(rng.uniform(0.02, 0.08));
    genome.mutator->mutate_rate_param = static_cast<float>(rng.uniform(0.15, 0.3));
    genome.mutator->weight_sigma = static_cast<float>(rng.uniform(0.15, 0.35));
    genome.mutator->module_duplication_rate = static_cast<float>(rng.uniform(0.005, 0.03));

    genome.hotspots.clear();
    const std::uint32_t hotspot_base = static_cast<std::uint32_t>(rng.uniform(16.0, 64.0));
    genome.hotspots.push_back(hotspot_base);
    genome.hotspots.push_back(hotspot_base + 96U);
    genome.hotspots.push_back(hotspot_base + 192U);

    genome.life_stages.clear();
    auto juvenile = std::make_unique<evolution::genome::LifeStageT>();
    juvenile->age = 0.0f;
    juvenile->gate_multipliers.assign(genome.modules.size(),
                                      static_cast<float>(rng.uniform(0.5, 0.75)));
    juvenile->energy_scale = static_cast<float>(rng.uniform(0.7, 0.9));
    juvenile->size_scale = static_cast<float>(rng.uniform(0.75, 0.9));
    juvenile->reproduction_allowed = false;
    genome.life_stages.push_back(std::move(juvenile));

    auto adult = std::make_unique<evolution::genome::LifeStageT>();
    adult->age = static_cast<float>(rng.uniform(18.0, 32.0));
    adult->gate_multipliers.assign(genome.modules.size(), 1.0f);
    adult->energy_scale = 1.0f;
    adult->size_scale = 1.0f;
    adult->reproduction_allowed = true;
    genome.life_stages.push_back(std::move(adult));

    return insert(std::move(genome));
}

GenomeId GenomeStorage::insert(evolution::genome::GenomeT genome_obj) {
    if (genome_obj.immunity) EnsureImmunityGenes(genome_obj);
    // The genome is authoritative and TraitsCache is only a packed hot-path
    // projection. Always rebuild it at the storage boundary so imported cohorts
    // and descendants cannot retain values produced by an obsolete derivation.
    genome_obj.cached.reset();
    const auto traits = ComputeDerivedTraits(genome_obj);
    genome_obj.cached =
        std::make_unique<evolution::genome::TraitsCacheT>(MakeTraitsCache(traits));

    genome_obj.id = 0;
    auto zero_buffer = PackGenome(genome_obj);
    const GenomeId hash = HashGenomeBuffer(
        std::span{zero_buffer.data(), zero_buffer.size()});
    genome_obj.id = hash;

    auto final_buffer = PackGenome(genome_obj);
    return insert_buffer(std::move(final_buffer));
}

const evolution::genome::Genome* GenomeStorage::get(GenomeId id) const noexcept {
    const auto it = genomes_.find(id);
    if (it == genomes_.end()) {
        return nullptr;
    }
    return flatbuffers::GetRoot<evolution::genome::Genome>(it->second.data());
}

std::span<const std::uint8_t> GenomeStorage::serialized(GenomeId id) const noexcept {
    const auto it = genomes_.find(id);
    if (it == genomes_.end()) {
        return {};
    }
    return std::span<const std::uint8_t>{it->second.data(), it->second.size()};
}

bool GenomeStorage::contains(GenomeId id) const noexcept {
    return genomes_.find(id) != genomes_.end();
}

std::vector<GenomeId> GenomeStorage::ids() const {
    return insertion_order_;
}

std::size_t GenomeStorage::export_genomes(const std::filesystem::path& path,
                                          std::span<const GenomeId> ids) const {
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("failed to open genome cohort for writing: " + path.string());
    }

    out.write(kCohortMagic.data(), static_cast<std::streamsize>(kCohortMagic.size()));
    WriteU32(out, kCohortVersion);
    WriteU64(out, static_cast<std::uint64_t>(ids.size()));
    for (GenomeId id : ids) {
        const auto buffer = serialized(id);
        if (buffer.empty()) {
            throw std::runtime_error("cannot export missing genome id " + std::to_string(id));
        }
        WriteU64(out, id);
        WriteU64(out, static_cast<std::uint64_t>(buffer.size()));
        out.write(reinterpret_cast<const char*>(buffer.data()),
                  static_cast<std::streamsize>(buffer.size()));
        if (!out) {
            throw std::runtime_error("failed while writing genome cohort: " + path.string());
        }
    }
    return ids.size();
}

std::vector<GenomeId> GenomeStorage::import_genomes(const std::filesystem::path& path,
                                                    std::size_t max_count) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("failed to open genome cohort for reading: " + path.string());
    }

    std::array<char, kCohortMagic.size()> magic{};
    in.read(magic.data(), static_cast<std::streamsize>(magic.size()));
    if (!in || magic != kCohortMagic) {
        throw std::runtime_error("invalid genome cohort magic: " + path.string());
    }
    const std::uint32_t version = ReadU32(in);
    if (version != kCohortVersion) {
        throw std::runtime_error("unsupported genome cohort version " + std::to_string(version));
    }

    const std::uint64_t file_count = ReadU64(in);
    const std::uint64_t import_count =
        max_count == 0
            ? file_count
            : std::min<std::uint64_t>(file_count, static_cast<std::uint64_t>(max_count));
    std::vector<GenomeId> imported;
    imported.reserve(static_cast<std::size_t>(import_count));

    for (std::uint64_t i = 0; i < file_count; ++i) {
        [[maybe_unused]] const GenomeId stored_id = ReadU64(in);
        const std::uint64_t size = ReadU64(in);
        if (size == 0 || size > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
            throw std::runtime_error("invalid genome buffer size in cohort: " + path.string());
        }
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!in) {
            throw std::runtime_error("truncated genome buffer in cohort: " + path.string());
        }
        if (i >= import_count) {
            continue;
        }
        flatbuffers::Verifier verifier(bytes.data(), bytes.size());
        if (!evolution::genome::VerifyGenomeBuffer(verifier)) {
            throw std::runtime_error("invalid serialized genome in cohort: " + path.string());
        }
        const auto* genome = flatbuffers::GetRoot<evolution::genome::Genome>(bytes.data());
        std::unique_ptr<evolution::genome::GenomeT> genome_obj(genome->UnPack());
        imported.push_back(insert(std::move(*genome_obj)));
    }
    return imported;
}

GenomeId GenomeStorage::insert_buffer(Buffer buffer) {
    const auto* genome = flatbuffers::GetRoot<evolution::genome::Genome>(buffer.data());
    const GenomeId id = genome->id();
    const auto [it, inserted] = genomes_.insert_or_assign(id, std::move(buffer));
    if (inserted) {
        insertion_order_.push_back(id);
    }
    (void)it;
    return id;
}

}  // namespace evolution::genetics
