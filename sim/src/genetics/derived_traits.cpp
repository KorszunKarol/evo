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

    const auto brain = ComputeAffinityBrainStats(genome.affinity());

    double preference_params = 0.0;
    double preference_cost = 0.0;
    if (const auto* preference = genome.preference()) {
        preference_params += CountMlpParams(preference->mlp());
        preference_cost += EstimateBrainCost(preference->mlp()) * 0.1;
    }

    traits.module_count = 1;
    traits.brain_params = static_cast<double>(brain.physical_synapses + brain.hidden_units) + preference_params;
    traits.brain_cost = brain.metabolic_cost + preference_cost;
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

    const auto brain = ComputeAffinityBrainStats(genome.affinity.get());

    double preference_params = 0.0;
    double preference_cost = 0.0;
    if (genome.preference && genome.preference->mlp) {
        preference_params += CountMlpParams(genome.preference->mlp.get());
        preference_cost += EstimateBrainCost(genome.preference->mlp.get()) * 0.1;
    }

    traits.module_count = 1;
    traits.brain_params = static_cast<double>(brain.physical_synapses + brain.hidden_units) + preference_params;
    traits.brain_cost = brain.metabolic_cost + preference_cost;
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
