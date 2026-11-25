#include "evolution/genetics/derived_traits.h"

#include "evolution/genetics/body_plan.h"
#include "evolution/genetics/brain_affinity.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace evolution::genetics {

double ComputeImmuneMaintenance(double investment) noexcept {
    return 0.05 * std::clamp(std::isfinite(investment) ? investment : 0.2, 0.0, 1.0);
}

namespace {

// Neural maintenance is linear in expressed brain size, so every grown link and neuron has a
// selectable cost. Calibrated on evolved populations, not founders: surviving genomes after 10
// simulated minutes carry raw cost ~6.7 (founder median 4.1), and pay the 0.05/s the former
// cap (half the 0.1 body floor) charged every creature regardless of brain size. Calibrating
// on founders (0.012) raised typical upkeep ~20% and cut populations in every seed.
constexpr double kNeuralMaintenancePerCostUnit = 0.0075;

[[nodiscard]] double ComputeBasalMaintenance(double mass,
                                             double raw_brain_cost) noexcept {
    const double body_maintenance =
        std::max(0.1, 0.025 * std::pow(std::max(0.05, mass), 0.75));
    return body_maintenance + std::max(0.0, raw_brain_cost) * kNeuralMaintenancePerCostUnit;
}

[[nodiscard]] double MassDensity(const evolution::genome::Body& body) noexcept {
    return static_cast<double>(body.mass_density());
}

[[nodiscard]] double MassDensity(const evolution::genome::BodyT& body) noexcept {
    return static_cast<double>(body.mass_density);
}


[[nodiscard]] double EstimateBrainCost(const evolution::genome::MLP* mlp) noexcept {
    if (mlp == nullptr) {
        return 0.0;
    }
    const auto* weights = mlp->weights();
    const auto* biases = mlp->biases();
    const double weight_count = weights ? static_cast<double>(weights->size()) : 0.0;
    const double bias_count = biases ? static_cast<double>(biases->size()) : 0.0;
    const double base_cost = weight_count * 0.0006 + bias_count * 0.0003;
    const double update_scale = std::max(mlp->update_rate_hz(), 1.0f) / 5.0;
    return base_cost * static_cast<double>(update_scale);
}

// NEAT cost counts what is expressed: enabled links (recurrent ones carry state, so cost
// more) and hidden nodes, at the EvoRnn per-hidden-unit rate.
[[nodiscard]] double NeatCost(double enabled, double recurrent, double hidden, float update_rate_hz) noexcept {
    const double base_cost = enabled * 0.0008 + recurrent * 0.0005 + hidden * 0.0006;
    return base_cost * static_cast<double>(std::max(update_rate_hz, 1.0f) / 5.0);
}

[[nodiscard]] double EstimateBrainCost(const evolution::genome::NEAT* neat) noexcept {
    if (neat == nullptr) {
        return 0.0;
    }
    double enabled = 0.0;
    double recurrent = 0.0;
    double hidden = 0.0;
    if (const auto* conns = neat->conns()) {
        for (const auto* conn : *conns) {
            if (conn != nullptr && conn->enabled()) {
                enabled += 1.0;
                recurrent += conn->recurrent() ? 1.0 : 0.0;
            }
        }
    }
    if (const auto* nodes = neat->nodes()) {
        for (const auto* node : *nodes) {
            hidden += node != nullptr && node->type() == evolution::genome::NodeType::Hidden ? 1.0 : 0.0;
        }
    }
    return NeatCost(enabled, recurrent, hidden, neat->update_rate_hz());
}

[[nodiscard]] double EstimateBrainCost(const evolution::genome::EvoRnn* rnn) noexcept {
    if (rnn == nullptr) {
        return 0.0;
    }
    const double param_count =
        static_cast<double>((rnn->input_weights() ? rnn->input_weights()->size() : 0) +
                            (rnn->recurrent_weights() ? rnn->recurrent_weights()->size() : 0) +
                            (rnn->gate_input_weights() ? rnn->gate_input_weights()->size() : 0) +
                            (rnn->gate_hidden_weights() ? rnn->gate_hidden_weights()->size() : 0) +
                            (rnn->hidden_biases() ? rnn->hidden_biases()->size() : 0) +
                            (rnn->gate_biases() ? rnn->gate_biases()->size() : 0) +
                            (rnn->output_weights() ? rnn->output_weights()->size() : 0) +
                            (rnn->output_biases() ? rnn->output_biases()->size() : 0));
    const double hidden_cost = static_cast<double>(rnn->hidden_count()) * 0.0006;
    const double update_scale = std::max(rnn->update_rate_hz(), 1.0f) / 5.0;
    return (param_count * 0.00015 + hidden_cost) * static_cast<double>(update_scale);
}

[[nodiscard]] double EstimateBrainCost(const evolution::genome::MLPT* mlp) noexcept {
    if (mlp == nullptr) {
        return 0.0;
    }
    const double weight_count = static_cast<double>(mlp->weights.size());
    const double bias_count = static_cast<double>(mlp->biases.size());
    const double base_cost = weight_count * 0.0006 + bias_count * 0.0003;
    const double update_scale = std::max(mlp->update_rate_hz, 1.0f) / 5.0;
    return base_cost * static_cast<double>(update_scale);
}

[[nodiscard]] double EstimateBrainCost(const evolution::genome::NEATT* neat) noexcept {
    if (!neat) {
        return 0.0;
    }
    double enabled = 0.0;
    double recurrent = 0.0;
    double hidden = 0.0;
    for (const auto& conn : neat->conns) {
        if (conn && conn->enabled) {
            enabled += 1.0;
            recurrent += conn->recurrent ? 1.0 : 0.0;
        }
    }
    for (const auto& node : neat->nodes) {
        hidden += node && node->type == evolution::genome::NodeType::Hidden ? 1.0 : 0.0;
    }
    return NeatCost(enabled, recurrent, hidden, neat->update_rate_hz);
}

[[nodiscard]] double EstimateBrainCost(const evolution::genome::EvoRnnT* rnn) noexcept {
    if (!rnn) {
        return 0.0;
    }
    const double param_count = static_cast<double>(rnn->input_weights.size() +
                                                  rnn->recurrent_weights.size() +
                                                  rnn->gate_input_weights.size() +
                                                  rnn->gate_hidden_weights.size() +
                                                  rnn->hidden_biases.size() +
                                                  rnn->gate_biases.size() +
                                                  rnn->output_weights.size() +
                                                  rnn->output_biases.size());
    const double hidden_cost = static_cast<double>(rnn->hidden_count) * 0.0006;
    const double update_scale = std::max(rnn->update_rate_hz, 1.0f) / 5.0;
    return (param_count * 0.00015 + hidden_cost) * static_cast<double>(update_scale);
}

[[nodiscard]] double CountMlpParams(const evolution::genome::MLP* mlp) noexcept {
    if (mlp == nullptr) {
        return 0.0;
    }
    const double weight_count = mlp->weights() ? static_cast<double>(mlp->weights()->size()) : 0.0;
    const double bias_count = mlp->biases() ? static_cast<double>(mlp->biases()->size()) : 0.0;
    return weight_count + bias_count;
}

[[nodiscard]] double CountMlpParams(const evolution::genome::MLPT* mlp) noexcept {
    if (mlp == nullptr) {
        return 0.0;
    }
    return static_cast<double>(mlp->weights.size() + mlp->biases.size());
}

[[nodiscard]] double CountNeatParams(const evolution::genome::NEAT* neat) noexcept {
    if (neat == nullptr) {
        return 0.0;
    }
    const double weight_count = neat->conns() ? static_cast<double>(neat->conns()->size()) : 0.0;
    double bias_count = 0.0;
    if (const auto* nodes = neat->nodes()) {
        for (const auto* node : *nodes) {
            if (node != nullptr && node->type() != evolution::genome::NodeType::Input) {
                bias_count += 1.0;
            }
        }
    }
    return weight_count + bias_count;
}

[[nodiscard]] double CountNeatParams(const evolution::genome::NEATT* neat) noexcept {
    if (neat == nullptr) {
        return 0.0;
    }
    const double weight_count = static_cast<double>(neat->conns.size());
    double bias_count = 0.0;
    for (const auto& node : neat->nodes) {
        if (node && node->type != evolution::genome::NodeType::Input) {
            bias_count += 1.0;
        }
    }
    return weight_count + bias_count;
}

[[nodiscard]] double CountEvoRnnParams(const evolution::genome::EvoRnn* rnn) noexcept {
    if (rnn == nullptr) {
        return 0.0;
    }
    return static_cast<double>((rnn->input_weights() ? rnn->input_weights()->size() : 0) +
                               (rnn->recurrent_weights() ? rnn->recurrent_weights()->size() : 0) +
                               (rnn->gate_input_weights() ? rnn->gate_input_weights()->size() : 0) +
                               (rnn->gate_hidden_weights() ? rnn->gate_hidden_weights()->size() : 0) +
                               (rnn->hidden_biases() ? rnn->hidden_biases()->size() : 0) +
                               (rnn->gate_biases() ? rnn->gate_biases()->size() : 0) +
                               (rnn->output_weights() ? rnn->output_weights()->size() : 0) +
                               (rnn->output_biases() ? rnn->output_biases()->size() : 0));
}

[[nodiscard]] double CountEvoRnnParams(const evolution::genome::EvoRnnT* rnn) noexcept {
    if (rnn == nullptr) {
        return 0.0;
    }
    return static_cast<double>(rnn->input_weights.size() +
                               rnn->recurrent_weights.size() +
                               rnn->gate_input_weights.size() +
                               rnn->gate_hidden_weights.size() +
                               rnn->hidden_biases.size() +
                               rnn->gate_biases.size() +
                               rnn->output_weights.size() +
                               rnn->output_biases.size());
}

[[nodiscard]] double PlasticityParamCount(const evolution::genome::ModulePlasticity* plasticity) noexcept {
    if (plasticity == nullptr) {
        return 0.0;
    }
    const double bias_coeffs =
        plasticity->bias_coeffs() ? static_cast<double>(plasticity->bias_coeffs()->size()) : 0.0;
    const double scale_coeffs =
        plasticity->scale_coeffs() ? static_cast<double>(plasticity->scale_coeffs()->size()) : 0.0;
    // Always count trace gain/decay scalars when plasticity node is present.
    return bias_coeffs + scale_coeffs + 2.0;
}

[[nodiscard]] double PlasticityParamCount(const evolution::genome::ModulePlasticityT* plasticity) noexcept {
    if (plasticity == nullptr) {
        return 0.0;
    }
    const double bias_coeffs = static_cast<double>(plasticity->bias_coeffs.size());
    const double scale_coeffs = static_cast<double>(plasticity->scale_coeffs.size());
    return bias_coeffs + scale_coeffs + 2.0;
}

[[nodiscard]] double ModuleParamCount(const evolution::genome::BrainModule& module) noexcept {
    double total = 0.0;
    switch (module.kind()) {
        case evolution::genome::BrainKind::MLP:
            total += CountMlpParams(module.mlp());
            break;
        case evolution::genome::BrainKind::NEAT:
            total += CountNeatParams(module.neat());
            break;
        case evolution::genome::BrainKind::EvoRnn:
            total += CountEvoRnnParams(module.evornn());
            break;
        default:
            break;
    }
    total += PlasticityParamCount(module.plasticity());
    return total;
}

[[nodiscard]] double ModuleParamCount(const evolution::genome::BrainModuleT& module) noexcept {
    double total = 0.0;
    switch (module.kind) {
        case evolution::genome::BrainKind::MLP:
            total += CountMlpParams(module.mlp.get());
            break;
        case evolution::genome::BrainKind::NEAT:
            total += CountNeatParams(module.neat.get());
            break;
        case evolution::genome::BrainKind::EvoRnn:
            total += CountEvoRnnParams(module.evornn.get());
            break;
        default:
            break;
    }
    total += PlasticityParamCount(module.plasticity.get());
    return total;
}

[[nodiscard]] double ModuleBrainCost(const evolution::genome::BrainModule& module) noexcept {
    switch (module.kind()) {
        case evolution::genome::BrainKind::MLP:
            return EstimateBrainCost(module.mlp());
        case evolution::genome::BrainKind::NEAT:
            return EstimateBrainCost(module.neat());
        case evolution::genome::BrainKind::EvoRnn:
            return EstimateBrainCost(module.evornn());
        default:
            return 0.0;
    }
}

[[nodiscard]] double ModuleBrainCost(const evolution::genome::BrainModuleT& module) noexcept {
    switch (module.kind) {
        case evolution::genome::BrainKind::MLP:
            return EstimateBrainCost(module.mlp.get());
        case evolution::genome::BrainKind::NEAT:
            return EstimateBrainCost(module.neat.get());
        case evolution::genome::BrainKind::EvoRnn:
            return EstimateBrainCost(module.evornn.get());
        default:
            return 0.0;
    }
}

[[nodiscard]] std::array<double, 8> BuildTraitLatent(const evolution::genome::Body* body,
                                                    double brain_params,
                                                    std::size_t module_count) noexcept {
    std::array<double, 8> latent{};
    const auto normalise = [](double value, double min_v, double max_v) noexcept {
        const double clamped = std::clamp(value, min_v, max_v);
        const double t = (clamped - min_v) / (max_v - min_v);
        return std::clamp(t * 2.0 - 1.0, -1.0, 1.0);
    };
    if (body != nullptr) {
        // Envelope half-extents in reference (pre-kBodyLengthScale) units.
        const auto morph = DevelopBody(PlanGenes(*body), MassDensity(*body));
        const double primary = std::max(0.1, 0.5 * std::max(morph.length, morph.width) / kBodyLengthScale);
        const double secondary = std::max(0.1, 0.5 * morph.height / kBodyLengthScale);
        latent[0] = normalise(primary, 0.1, 4.0);
        latent[1] = normalise(secondary, 0.1, 5.0);
        latent[2] = normalise(static_cast<double>(body->mass_density()), 100.0, 1500.0);
        if (const auto* color = body->color()) {
            latent[3] = std::clamp(static_cast<double>(color->x()) * 2.0 - 1.0, -1.0, 1.0);
            latent[4] = std::clamp(static_cast<double>(color->y()) * 2.0 - 1.0, -1.0, 1.0);
            latent[5] = std::clamp(static_cast<double>(color->z()) * 2.0 - 1.0, -1.0, 1.0);
        }
    }
    latent[6] = std::tanh(std::log1p(std::max(0.0, brain_params)) * 0.35);
    latent[7] = std::tanh(static_cast<double>(std::max<std::size_t>(1, module_count)) * 0.3);
    return latent;
}

[[nodiscard]] std::array<double, 8> BuildTraitLatent(const evolution::genome::BodyT* body,
                                                    double brain_params,
                                                    std::size_t module_count) noexcept {
    std::array<double, 8> latent{};
    const auto normalise = [](double value, double min_v, double max_v) noexcept {
        const double clamped = std::clamp(value, min_v, max_v);
        const double t = (clamped - min_v) / (max_v - min_v);
        return std::clamp(t * 2.0 - 1.0, -1.0, 1.0);
    };
    if (body != nullptr) {
        // Envelope half-extents in reference (pre-kBodyLengthScale) units.
        const auto morph = DevelopBody(PlanGenes(*body), MassDensity(*body));
        const double primary = std::max(0.1, 0.5 * std::max(morph.length, morph.width) / kBodyLengthScale);
        const double secondary = std::max(0.1, 0.5 * morph.height / kBodyLengthScale);
        latent[0] = normalise(primary, 0.1, 4.0);
        latent[1] = normalise(secondary, 0.1, 5.0);
        latent[2] = normalise(static_cast<double>(body->mass_density), 100.0, 1500.0);
        if (const auto* color = body->color.get()) {
            latent[3] = std::clamp(static_cast<double>(color->x) * 2.0 - 1.0, -1.0, 1.0);
            latent[4] = std::clamp(static_cast<double>(color->y) * 2.0 - 1.0, -1.0, 1.0);
            latent[5] = std::clamp(static_cast<double>(color->z) * 2.0 - 1.0, -1.0, 1.0);
        }
    }
    latent[6] = std::tanh(std::log1p(std::max(0.0, brain_params)) * 0.35);
    latent[7] = std::tanh(static_cast<double>(std::max<std::size_t>(1, module_count)) * 0.3);
    return latent;
}

[[nodiscard]] double ComputeMass(const evolution::genome::Body& body) noexcept {
    return DevelopBody(PlanGenes(body), MassDensity(body)).mass;
}

[[nodiscard]] double ComputeMass(const evolution::genome::BodyT& body) noexcept {
    return DevelopBody(PlanGenes(body), MassDensity(body)).mass;
}

}  // namespace

DerivedTraits ComputeDerivedTraits(const evolution::genome::Genome& genome) noexcept {
    DerivedTraits traits{};

    if (const auto* body = genome.body()) {
        traits.mass = ComputeMass(*body);
    } else {
        traits.mass = 1.0;
    }

    const auto* modules_fb = genome.modules();
    const bool has_modules = modules_fb != nullptr && modules_fb->size() > 0;

    std::size_t module_count = 0;
    double module_params = 0.0;
    double module_cost = 0.0;

    if (has_modules) {
        module_count = modules_fb->size();
        for (const auto* module : *modules_fb) {
            if (module == nullptr) {
                continue;
            }
            module_params += ModuleParamCount(*module);
            module_cost += ModuleBrainCost(*module);
        }
    }

    if (!has_modules) {
        module_count = 1;
        switch (genome.brain_kind()) {
            case evolution::genome::BrainKind::MLP:
                module_params += CountMlpParams(genome.mlp());
                module_cost += EstimateBrainCost(genome.mlp());
                break;
            case evolution::genome::BrainKind::NEAT:
                module_params += CountNeatParams(genome.neat());
                module_cost += EstimateBrainCost(genome.neat());
                break;
            case evolution::genome::BrainKind::EvoRnn:
                module_params += CountEvoRnnParams(genome.evornn());
                module_cost += EstimateBrainCost(genome.evornn());
                break;
            case evolution::genome::BrainKind::Affinity: {
                const auto stats = ComputeAffinityBrainStats(genome.affinity());
                module_params += static_cast<double>(stats.physical_synapses + stats.hidden_units);
                module_cost += stats.metabolic_cost;
                break;
            }
            default:
                break;
        }
    }

    double gating_params = 0.0;
    double gating_cost = 0.0;
    if (const auto* gating = genome.gating()) {
        gating_params += CountMlpParams(gating->mlp());
        gating_cost += EstimateBrainCost(gating->mlp()) * 0.25;
    }

    double preference_params = 0.0;
    double preference_cost = 0.0;
    if (const auto* preference = genome.preference()) {
        preference_params += CountMlpParams(preference->mlp());
        preference_cost += EstimateBrainCost(preference->mlp()) * 0.1;
    }

    traits.module_count = std::max<std::size_t>(1, module_count);
    traits.brain_params = module_params + gating_params + preference_params;
    traits.brain_cost = module_cost + gating_cost + preference_cost;
    traits.basal_rate = ComputeBasalMaintenance(traits.mass, traits.brain_cost);
    traits.trait_latent = BuildTraitLatent(genome.body(), traits.brain_params, traits.module_count);
    return traits;
}

DerivedTraits ComputeDerivedTraits(const evolution::genome::GenomeT& genome) noexcept {
    DerivedTraits traits{};
    if (const auto* body = genome.body.get()) {
        traits.mass = ComputeMass(*body);
    } else {
        traits.mass = 1.0;
    }

    const bool has_modules = !genome.modules.empty();
    std::size_t module_count = 0;
    double module_params = 0.0;
    double module_cost = 0.0;

    if (has_modules) {
        module_count = genome.modules.size();
        for (const auto& module_ptr : genome.modules) {
            if (!module_ptr) {
                continue;
            }
            module_params += ModuleParamCount(*module_ptr);
            module_cost += ModuleBrainCost(*module_ptr);
        }
    }

    if (!has_modules) {
        module_count = 1;
        switch (genome.brain_kind) {
            case evolution::genome::BrainKind::MLP:
                module_params += CountMlpParams(genome.mlp.get());
                module_cost += EstimateBrainCost(genome.mlp.get());
                break;
            case evolution::genome::BrainKind::NEAT:
                module_params += CountNeatParams(genome.neat.get());
                module_cost += EstimateBrainCost(genome.neat.get());
                break;
            case evolution::genome::BrainKind::EvoRnn:
                module_params += CountEvoRnnParams(genome.evornn.get());
                module_cost += EstimateBrainCost(genome.evornn.get());
                break;
            case evolution::genome::BrainKind::Affinity: {
                const auto stats = ComputeAffinityBrainStats(genome.affinity.get());
                module_params += static_cast<double>(stats.physical_synapses + stats.hidden_units);
                module_cost += stats.metabolic_cost;
                break;
            }
            default:
                break;
        }
    }

    double gating_params = 0.0;
    double gating_cost = 0.0;
    if (genome.gating && genome.gating->mlp) {
        gating_params += CountMlpParams(genome.gating->mlp.get());
        gating_cost += EstimateBrainCost(genome.gating->mlp.get()) * 0.25;
    }

    double preference_params = 0.0;
    double preference_cost = 0.0;
    if (genome.preference && genome.preference->mlp) {
        preference_params += CountMlpParams(genome.preference->mlp.get());
        preference_cost += EstimateBrainCost(genome.preference->mlp.get()) * 0.1;
    }

    traits.module_count = std::max<std::size_t>(1, module_count);
    traits.brain_params = module_params + gating_params + preference_params;
    traits.brain_cost = module_cost + gating_cost + preference_cost;
    traits.basal_rate = ComputeBasalMaintenance(traits.mass, traits.brain_cost);
    traits.trait_latent =
        BuildTraitLatent(genome.body.get(), traits.brain_params, traits.module_count);
    return traits;
}

DerivedTraits WithReferenceBody(DerivedTraits traits, double mass_density) noexcept {
    const auto morph = DevelopBody(ReferenceBodyPlan(), mass_density);
    traits.mass = morph.mass;
    traits.basal_rate = ComputeBasalMaintenance(traits.mass, traits.brain_cost);
    const auto normalise = [](double value, double min_v, double max_v) noexcept {
        const double t = (std::clamp(value, min_v, max_v) - min_v) / (max_v - min_v);
        return std::clamp(t * 2.0 - 1.0, -1.0, 1.0);
    };
    traits.trait_latent[0] =
        normalise(std::max(0.1, 0.5 * std::max(morph.length, morph.width) / kBodyLengthScale), 0.1, 4.0);
    traits.trait_latent[1] = normalise(std::max(0.1, 0.5 * morph.height / kBodyLengthScale), 0.1, 5.0);
    return traits;
}

}  // namespace evolution::genetics
