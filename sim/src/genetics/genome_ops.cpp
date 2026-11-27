#include "evolution/sim/components/biomechanics_v2.h"
#include "evolution/genetics/genome_ops.h"
#include "evolution/genetics/brain_affinity.h"
#include "evolution/sim/components/physics.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>
#include <unordered_set>

#include <spdlog/spdlog.h>

#include "evolution/genetics/body_plan.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/trait_extraction.h"

namespace evolution::genetics {

namespace {

[[nodiscard]] constexpr std::uint64_t mix_seed(std::uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}

[[nodiscard]] HostImmunityGenes LegacyImmunity(std::uint64_t id, std::uint64_t rng_seed) noexcept {
    const auto seed = mix_seed((id != 0 ? id : rng_seed) ^ 0xD89A3C67B1E2054FULL);
    return {{static_cast<std::uint32_t>(seed),
             static_cast<std::uint32_t>(mix_seed(seed))}, 0.2F};
}

[[nodiscard]] float ImmuneInvestment(float value) noexcept {
    return std::isfinite(value) ? std::clamp(value, 0.0F, 1.0F) : 0.2F;
}

// Event-local SplitMix stream: adding immune draws never shifts body or brain draws.
struct ImmuneRng {
    std::uint64_t state;
    [[nodiscard]] double unit() noexcept {
        state = mix_seed(state);
        return static_cast<double>(state >> 11U) * 0x1.0p-53;
    }
    [[nodiscard]] double normal() noexcept {
        const double u = std::max(unit(), 0x1.0p-53);
        return std::sqrt(-2.0 * std::log(u)) * std::cos(6.2831853071795864769 * unit());
    }
};

[[nodiscard]] std::unique_ptr<evolution::genome::Vec3FT> CloneVec3(
    const std::unique_ptr<evolution::genome::Vec3FT>& vec) {
    if (!vec) {
        return nullptr;
    }
    auto clone = std::make_unique<evolution::genome::Vec3FT>();
    clone->x = vec->x;
    clone->y = vec->y;
    clone->z = vec->z;
    return clone;
}

[[nodiscard]] std::unique_ptr<evolution::genome::BodyT> CloneBody(
    const std::unique_ptr<evolution::genome::BodyT>& body) {
    if (!body) {
        return nullptr;
    }
    auto clone = std::make_unique<evolution::genome::BodyT>();
    clone->shape = body->shape;
    clone->size = CloneVec3(body->size);
    clone->mass_density = body->mass_density;
    clone->color = CloneVec3(body->color);
    if (body->plan) {
        clone->plan = MakeBodyPlanT(PlanGenes(*body));
    }
    return clone;
}

void JitterColor(evolution::genome::BodyT& body, Pcg32& rng, double sigma) noexcept {
    if (!body.color) {
        return;
    }
    const auto jitter = [&](float value) {
        const double mutated = static_cast<double>(value) + rng.normal(0.0, sigma);
        return static_cast<float>(std::clamp(mutated, 0.0, 1.0));
    };
    body.color->x = jitter(body.color->x);
    body.color->y = jitter(body.color->y);
    body.color->z = jitter(body.color->z);
}

}  // namespace

HostImmunityGenes ReadImmunityGenes(const evolution::genome::Genome& genome) noexcept {
    auto genes = LegacyImmunity(genome.id(), genome.rng_seed());
    if (const auto* immunity = genome.immunity()) {
        if (const auto* words = immunity->receptors()) {
            for (std::size_t i = 0; i < std::min<std::size_t>(words->size(), 2); ++i) {
                genes.receptors[i] = words->Get(static_cast<flatbuffers::uoffset_t>(i));
            }
        }
        genes.investment = ImmuneInvestment(immunity->investment());
    }
    return genes;
}

HostImmunityGenes ReadImmunityGenes(const evolution::genome::GenomeT& genome) noexcept {
    auto genes = LegacyImmunity(genome.id, genome.rng_seed);
    if (genome.immunity) {
        for (std::size_t i = 0; i < std::min<std::size_t>(genome.immunity->receptors.size(), 2); ++i) {
            genes.receptors[i] = genome.immunity->receptors[i];
        }
        genes.investment = ImmuneInvestment(genome.immunity->investment);
    }
    return genes;
}

void EnsureImmunityGenes(evolution::genome::GenomeT& genome) {
    const auto genes = ReadImmunityGenes(genome);
    if (!genome.immunity) {
        genome.immunity = std::make_unique<evolution::genome::ImmunityT>();
    }
    genome.immunity->receptors.assign(genes.receptors.begin(), genes.receptors.end());
    genome.immunity->investment = genes.investment;
}

evolution::genome::GenomeT mutate(evolution::genome::GenomeT genome,
                                  const ReproConfig& config,
    std::uint64_t seed) noexcept {
    if (genome.immunity) EnsureImmunityGenes(genome);
    genome.id = 0;
    Pcg32 rng(seed ^ 0xB5AD4ECEDA1CE2A9ULL);

    // Use mutator gene if present, otherwise fall back to config
    double mutate_rate_struct = config.mutate_rate_struct;
    double mutate_rate_param = config.mutate_rate_param;
    double weight_sigma = config.weight_sigma;

    if (genome.mutator) {
        mutate_rate_struct = static_cast<double>(genome.mutator->mutate_rate_struct);
        mutate_rate_param = static_cast<double>(genome.mutator->mutate_rate_param);
        weight_sigma = static_cast<double>(genome.mutator->weight_sigma);
    }
    mutate_rate_struct = std::clamp(mutate_rate_struct * config.mutation_rate_scale, 0.0, 1.0);
    mutate_rate_param = std::clamp(mutate_rate_param * config.mutation_rate_scale, 0.0, 1.0);
    weight_sigma = std::max(0.0, weight_sigma * config.mutation_sigma_scale);

    if (genome.immunity) {
        ImmuneRng immune_rng{seed ^ 0x8D4F7B21C369A5E0ULL};
        const double bit_probability = std::clamp(
            config.immune_receptor_bit_mutation_probability * config.mutation_rate_scale, 0.0, 1.0);
        for (auto& receptor : genome.immunity->receptors) {
            for (unsigned bit = 0; bit < 32; ++bit) {
                if (immune_rng.unit() < bit_probability) receptor ^= std::uint32_t{1} << bit;
            }
        }
        const double investment_probability = std::clamp(
            config.immune_investment_mutation_probability * config.mutation_rate_scale, 0.0, 1.0);
        if (immune_rng.unit() < investment_probability) {
            genome.immunity->investment = static_cast<float>(std::clamp(
                static_cast<double>(genome.immunity->investment) + immune_rng.normal() *
                    std::max(0.0, config.immune_investment_mutation_sigma * config.mutation_sigma_scale),
                0.0, 1.0));
        }
    }

    if (genome.reserve_horizon_s >= 0.0f && config.reserve_horizon_mutation_sd_s > 0.0) {
        Pcg32 reserve_rng(seed ^ 0x3C6EF372FE94F82BULL);
        genome.reserve_horizon_s = static_cast<float>(std::abs(
            static_cast<double>(genome.reserve_horizon_s) +
            reserve_rng.normal(0.0, config.reserve_horizon_mutation_sd_s)));
    }

    if (genome.optics) {
        Pcg32 optical_rng(seed ^ 0xFA7A29ADCB1ACB57ULL);
        auto& optical = *genome.optics;
        for (auto* allele : {&optical.red_pigment, &optical.middle_albedo,
                             &optical.stripe_contrast, &optical.red_receptor}) {
            if (optical_rng.next_unit() < mutate_rate_param) {
                *allele = static_cast<float>(std::clamp(
                    *allele + optical_rng.normal(0.0, weight_sigma), 0.0, 1.0));
            }
        }
        const auto mutate_step = [&](std::uint8_t& allele, int upper) {
            if (optical_rng.next_unit() < mutate_rate_struct) {
                const int step = optical_rng.next_unit() < 0.5 ? -1 : 1;
                allele = static_cast<std::uint8_t>(std::clamp(allele + step, 0, upper));
            }
        };
        mutate_step(optical.tolerance, 4);
        mutate_step(optical.gland_capacity, 2);
    }

    if (genome.biomechanics) {
        Pcg32 body_rng(seed ^ 0xC448EAD59238E071ULL);
        auto& genes = *genome.biomechanics;
        if (body_rng.next_unit() < mutate_rate_param) {
            genes.adult_kg = std::clamp(genes.adult_kg * std::exp(body_rng.normal(0.0, weight_sigma)),
                                       0.125, 64.0);
        }
        if (body_rng.next_unit() < mutate_rate_param) {
            genes.fibre = std::clamp(genes.fibre + body_rng.normal(0.0, weight_sigma), 0.0, 1.0);
        }
        if (genes.shares.size() == sim::biomechanics_v2::tissues) {
            std::array<double, sim::biomechanics_v2::tissues> shares;
            std::copy(genes.shares.begin(), genes.shares.end(), shares.begin());
            for (double& share : shares) {
                if (body_rng.next_unit() < mutate_rate_param) {
                    share *= std::exp(body_rng.normal(0.0, weight_sigma));
                }
            }
            sim::biomechanics_v2::allocate(shares);
            genes.shares.assign(shares.begin(), shares.end());
        }
    }

    // Body mutations
    if (genome.body) {
        if (rng.next_unit() < mutate_rate_struct) {
            const double delta = rng.normal(0.0, weight_sigma * 0.5);
            genome.body->mass_density = static_cast<float>(std::clamp(
                static_cast<double>(genome.body->mass_density) * (1.0 + delta),
                150.0,
                1500.0));
        }
        if (rng.next_unit() < mutate_rate_struct * 0.3) {
            // Shape flip mutation
            if (genome.body->shape == evolution::genome::ShapeType::Sphere) {
                genome.body->shape = rng.next_unit() < 0.5 ?
                    evolution::genome::ShapeType::CapsuleY : evolution::genome::ShapeType::Box;
            } else if (genome.body->shape == evolution::genome::ShapeType::CapsuleY) {
                genome.body->shape = rng.next_unit() < 0.5 ?
                    evolution::genome::ShapeType::Sphere : evolution::genome::ShapeType::Box;
            } else {
                genome.body->shape = rng.next_unit() < 0.5 ?
                    evolution::genome::ShapeType::Sphere : evolution::genome::ShapeType::CapsuleY;
            }
        }
        JitterColor(*genome.body, rng, weight_sigma * 0.2);
        // Own stream so body-plan mutation does not shift the brain mutation draws.
        Pcg32 plan_rng(seed ^ 0x6A09E667F3BCC909ULL);
        auto plan = PlanGenes(*genome.body);
        MutateBodyPlan(plan, plan_rng, mutate_rate_struct, weight_sigma * 0.5);
        genome.body->plan = MakeBodyPlanT(plan);
    }

    // AffinityBrain mutations (compact bilateral developmental encoding)
    if (genome.affinity) {
        MutateAffinityBrain(*genome.affinity, config.mutation_rate_scale, config.mutation_sigma_scale, rng,
                            config.affinity_curl);
    }

    // Preference network mutations
    if (genome.preference && genome.preference->mlp) {
        if (!genome.preference->mlp->weights.empty()) {
            for (auto& weight : genome.preference->mlp->weights) {
                if (rng.next_unit() < mutate_rate_param) {
                    weight = static_cast<float>(weight + rng.normal(0.0, weight_sigma * 0.3));
                }
            }
        }
        if (!genome.preference->mlp->biases.empty()) {
            for (auto& bias : genome.preference->mlp->biases) {
                if (rng.next_unit() < mutate_rate_param) {
                    bias = static_cast<float>(bias + rng.normal(0.0, weight_sigma * 0.2));
                }
            }
        }
    }

    genome.cached.reset();
    return genome;
}

namespace {

[[nodiscard]] std::unique_ptr<evolution::genome::MLPT> BlendMlp(
    const evolution::genome::MLPT* mlp_a,
    const evolution::genome::MLPT* mlp_b,
    Pcg32& rng) {
    if (!mlp_a && !mlp_b) {
        return nullptr;
    }
    if (!mlp_a) {
        return std::make_unique<evolution::genome::MLPT>(*mlp_b);
    }
    if (!mlp_b) {
        return std::make_unique<evolution::genome::MLPT>(*mlp_a);
    }

    if (mlp_a->input_count != mlp_b->input_count ||
        mlp_a->output_count != mlp_b->output_count ||
        mlp_a->hidden_layers.size() != mlp_b->hidden_layers.size()) {
        // Structural mismatch: choose randomly
        return rng.next_unit() < 0.5 ?
            std::make_unique<evolution::genome::MLPT>(*mlp_a) :
            std::make_unique<evolution::genome::MLPT>(*mlp_b);
    }

    auto blended = std::make_unique<evolution::genome::MLPT>();
    blended->input_count = mlp_a->input_count;
    blended->output_count = mlp_a->output_count;
    blended->hidden_layers = mlp_a->hidden_layers;
    blended->update_rate_hz = (mlp_a->update_rate_hz + mlp_b->update_rate_hz) * 0.5f;

    // Random parent per weight, averaged biases
    blended->weights.resize(mlp_a->weights.size());
    for (std::size_t i = 0; i < mlp_a->weights.size(); ++i) {
        blended->weights[i] = rng.next_unit() < 0.5 ? mlp_a->weights[i] : mlp_b->weights[i];
    }

    blended->biases.resize(mlp_a->biases.size());
    for (std::size_t i = 0; i < mlp_a->biases.size(); ++i) {
        blended->biases[i] = (mlp_a->biases[i] + mlp_b->biases[i]) * 0.5f;
    }

    return blended;
}

}  // namespace

evolution::genome::GenomeT crossover(const evolution::genome::GenomeT& a,
                                     const evolution::genome::GenomeT& b,
                                     const ReproConfig&,
                                     std::uint64_t seed) noexcept {
    Pcg32 rng(seed ^ 0xC6BC279692B5CC83ULL);

    // Seeded coin, never a fitness score: the primary parent supplies the body
    // plan base and controller shape.
    const bool a_is_primary = rng.next_unit() < 0.5;
    const evolution::genome::GenomeT& primary = a_is_primary ? a : b;
    const evolution::genome::GenomeT& other = a_is_primary ? b : a;

    evolution::genome::GenomeT child{};
    child.version = std::max(a.version, b.version);
    child.id = 0;
    child.generation = std::max(a.generation, b.generation) + 1;
    child.rng_seed = seed;
    child.parents = {a.id, b.id};

    if (a.immunity || b.immunity) {
        const auto immune_a = ReadImmunityGenes(a);
        const auto immune_b = ReadImmunityGenes(b);
        ImmuneRng immune_rng{seed ^ 0xC24B19E738AD650FULL};
        child.immunity = std::make_unique<evolution::genome::ImmunityT>();
        for (std::size_t i = 0; i < 2; ++i) {
            child.immunity->receptors.push_back(
                immune_rng.unit() < 0.5 ? immune_a.receptors[i] : immune_b.receptors[i]);
        }
        child.immunity->investment =
            immune_rng.unit() < 0.5 ? immune_a.investment : immune_b.investment;
    }
    if (a.reserve_horizon_s >= 0.0f || b.reserve_horizon_s >= 0.0f) {
        Pcg32 reserve_rng(seed ^ 0xA54FF53A5F1D36F1ULL);
        child.reserve_horizon_s =
            reserve_rng.next_unit() < 0.5 ? a.reserve_horizon_s : b.reserve_horizon_s;
    }

    if (a.optics || b.optics) {
        Pcg32 optical_rng(seed ^ 0x6F5CE2F11653B64DULL);
        const auto& left = a.optics ? *a.optics : *b.optics;
        const auto& right = b.optics ? *b.optics : *a.optics;
        const auto inherit = [&](auto member) {
            return (optical_rng.next_unit() < 0.5 ? left : right).*member;
        };
        using Optics = evolution::genome::OpticalGenomeV1T;
        child.optics = std::make_unique<Optics>();
        child.optics->red_pigment = inherit(&Optics::red_pigment);
        child.optics->middle_albedo = inherit(&Optics::middle_albedo);
        child.optics->stripe_contrast = inherit(&Optics::stripe_contrast);
        child.optics->red_receptor = inherit(&Optics::red_receptor);
        child.optics->tolerance = inherit(&Optics::tolerance);
        child.optics->gland_capacity = inherit(&Optics::gland_capacity);
    }

    if (a.biomechanics || b.biomechanics) {
        Pcg32 body_rng(seed ^ 0x345CB521A1D04277ULL);
        const auto& left = a.biomechanics ? *a.biomechanics : *b.biomechanics;
        const auto& right = b.biomechanics ? *b.biomechanics : *a.biomechanics;
        child.biomechanics = std::make_unique<evolution::genome::BiomechanicsGenomeV2T>(
            body_rng.next_unit() < 0.5 ? left : right);
        child.biomechanics->adult_kg = body_rng.next_unit() < 0.5 ? left.adult_kg : right.adult_kg;
        child.biomechanics->fibre = body_rng.next_unit() < 0.5 ? left.fibre : right.fibre;
    }

    // Body: primary parent
    child.body = CloneBody(primary.body);
    if (!child.body) {
        child.body = CloneBody(other.body);
    } else if (other.body) {
        // The donor fixes the segment count; aligned segments and head/limb genes recombine.
        Pcg32 plan_rng(seed ^ 0xBB67AE8584CAA73BULL);
        child.body->plan = MakeBodyPlanT(
            CrossBodyPlans(PlanGenes(*primary.body), PlanGenes(*other.body), plan_rng));
    }

    // Own stream so brain crossover does not shift the mate preference draws.
    Pcg32 brain_rng(seed ^ 0xA54FF53A5F1D36F1ULL);
    if (primary.affinity && other.affinity) {
        child.affinity = std::make_unique<evolution::genome::AffinityBrainT>(
            CrossoverAffinityBrain(*primary.affinity, *other.affinity, brain_rng));
    } else if (primary.affinity || other.affinity) {
        child.affinity = std::make_unique<evolution::genome::AffinityBrainT>(
            primary.affinity ? *primary.affinity : *other.affinity);
    }

    // Preference: blend
    if (primary.preference && other.preference && primary.preference->mlp && other.preference->mlp) {
        auto blended_mlp = BlendMlp(primary.preference->mlp.get(), other.preference->mlp.get(), rng);
        if (blended_mlp) {
            child.preference = std::make_unique<evolution::genome::PreferenceNetT>(*primary.preference);
            child.preference->mlp = std::move(blended_mlp);
        } else {
            child.preference = std::make_unique<evolution::genome::PreferenceNetT>(*primary.preference);
        }
    } else {
        child.preference = primary.preference ?
            std::make_unique<evolution::genome::PreferenceNetT>(*primary.preference) :
            (other.preference ? std::make_unique<evolution::genome::PreferenceNetT>(*other.preference) : nullptr);
    }

    // Mutator: inherit from the primary parent
    child.mutator = primary.mutator ? std::make_unique<evolution::genome::MutatorT>(*primary.mutator) :
        (other.mutator ? std::make_unique<evolution::genome::MutatorT>(*other.mutator) : nullptr);

    // Hotspots: merge from both parents (up to limit)
    if (!primary.hotspots.empty() || !other.hotspots.empty()) {
        child.hotspots.reserve(std::min(primary.hotspots.size() + other.hotspots.size(), static_cast<size_t>(5)));
        for (const auto h : primary.hotspots) {
            child.hotspots.push_back(h);
        }
        for (const auto h : other.hotspots) {
            if (std::find(child.hotspots.begin(), child.hotspots.end(), h) == child.hotspots.end()) {
                child.hotspots.push_back(h);
            }
        }
        if (child.hotspots.size() > 5) {
            child.hotspots.resize(5);
        }
    }

    // Life stages: inherit from the primary parent
    if (!primary.life_stages.empty()) {
        for (const auto& stage : primary.life_stages) {
            if (stage) {
                auto cloned = std::make_unique<evolution::genome::LifeStageT>(*stage);
                child.life_stages.push_back(std::move(cloned));
            }
        }
    } else if (!other.life_stages.empty()) {
        for (const auto& stage : other.life_stages) {
            if (stage) {
                auto cloned = std::make_unique<evolution::genome::LifeStageT>(*stage);
                child.life_stages.push_back(std::move(cloned));
            }
        }
    }

    child.cached.reset();
    return child;
}

namespace {

[[nodiscard]] double BodyDistance(const evolution::genome::Body* body_a,
                                  const evolution::genome::Body* body_b) noexcept {
    if (!body_a || !body_b) {
        return body_a == body_b ? 0.0 : 1.0;
    }

    // Developed envelope in reference units plus segment and leg-pair counts.
    const auto ma = DevelopBody(PlanGenes(*body_a), body_a->mass_density());
    const auto mb = DevelopBody(PlanGenes(*body_b), body_b->mass_density());
    const double dl = (ma.length - mb.length) / kBodyLengthScale;
    const double dh = (ma.height - mb.height) / kBodyLengthScale;
    const double dw = (ma.width - mb.width) / kBodyLengthScale;
    double dist_sq = dl * dl + dh * dh + dw * dw;

    const double density_diff = static_cast<double>(body_a->mass_density()) -
                                static_cast<double>(body_b->mass_density());
    dist_sq += density_diff * density_diff * 1e-6;  // Normalize density scale

    const double segment_diff = 0.25 * (static_cast<int>(ma.segment_count) - static_cast<int>(mb.segment_count));
    const double leg_diff = 0.5 * (static_cast<int>(ma.leg_pairs) - static_cast<int>(mb.leg_pairs));
    dist_sq += segment_diff * segment_diff + leg_diff * leg_diff;

    return std::sqrt(dist_sq);
}

}  // namespace

double compatibility_distance(const evolution::genome::Genome& a,
                              const evolution::genome::Genome& b,
                              const ReproConfig& config,
                              std::optional<double> affinity_brain_distance) noexcept {
    if (a.id() == b.id()) {
        return 0.0;  // Identical genomes
    }

    double distance = 0.0;

    // Body distance
    const double body_dist = BodyDistance(a.body(), b.body());
    distance += config.body_distance_weight * body_dist;

    if (const auto* brain_a = a.affinity(), *brain_b = b.affinity(); brain_a && brain_b) {
        distance += affinity_brain_distance
            ? *affinity_brain_distance : AffinityBrainDistance(*brain_a, *brain_b);
    }

    // Trait latent cosine distance
    const auto traits_a = ExtractTraitVector(a);
    const auto traits_b = ExtractTraitVector(b);
    const double trait_dist = TraitCosineDistance(traits_a, traits_b);
    distance += trait_dist * 0.3;

    // Plant trait extraction and creation
    return distance;
}


}  // namespace evolution::genetics
