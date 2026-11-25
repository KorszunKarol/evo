#include "evolution/sim/components/biomechanics_v2.h"
#include "founder_genomes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "evolution/genetics/body_plan.h"
#include "evolution/genetics/brain_affinity.h"
#include "evolution/genetics/rng.h"
#include "evolution/sim/components/physics.h"

namespace evolution::genetics {

namespace {

constexpr float kBodyScale = static_cast<float>(evolution::genetics::kBodyLengthScale);
constexpr float kMinRadius = 0.25f * kBodyScale;
constexpr float kMaxRadius = 1.5f * kBodyScale;
constexpr float kMinDensity = 250.0f;
constexpr float kMaxDensity = 900.0f;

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
}  // namespace

evolution::genome::GenomeT BuildFounderGenome(std::uint64_t seed, FounderPriorOptions options) {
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
    genome.affinity = std::make_unique<evolution::genome::AffinityBrainT>(
        CreateFounderAffinityBrain(rng, options.scent_seeded, genome.body->mass_density > 780.0f,
                                  options.raw_optics));
    if (options.biomechanics_v2) {
        Pcg32 body_rng(seed ^ 0xC448EAD59238E071ULL);
        auto allocation = sim::biomechanics_v2::reference_genome();
        allocation.adult_kg *= std::exp(body_rng.normal(0.0, 0.35));
        for (double& share : allocation.f) share *= std::exp(body_rng.normal(0.0, 0.2));
        // The same two-catalyst gut has complementary founder allocations for
        // the two diet priors. Both can still evolve either catalyst share.
        if (genome.body->mass_density > 780.0f) allocation.fibre = 1.0 - allocation.fibre;
        allocation.fibre = std::clamp(allocation.fibre + body_rng.normal(0.0, 0.10), 0.0, 1.0);
        sim::biomechanics_v2::allocate(allocation.f);
        genome.biomechanics = std::make_unique<evolution::genome::BiomechanicsGenomeV2T>();
        genome.biomechanics->adult_kg = allocation.adult_kg;
        genome.biomechanics->shares.assign(allocation.f.begin(), allocation.f.end());
        genome.biomechanics->fibre = allocation.fibre;
    }
    if (options.raw_optics) {
        Pcg32 optical_rng(seed ^ 0xFA7A29ADCB1ACB57ULL);
        genome.optics = std::make_unique<evolution::genome::OpticalGenomeV1T>();
        genome.optics->red_pigment = RandomBetween(optical_rng, 0.0f, 1.0f);
        genome.optics->middle_albedo = 0.5f + 0.38f * static_cast<float>(
            optical_rng.next_unit() - optical_rng.next_unit());
        genome.optics->stripe_contrast = RandomBetween(optical_rng, 0.0f, 1.0f);
        genome.optics->red_receptor = RandomBetween(optical_rng, 0.0f, 1.0f);
    }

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
    juvenile->energy_scale = static_cast<float>(rng.uniform(0.7, 0.9));
    juvenile->size_scale = static_cast<float>(rng.uniform(0.75, 0.9));
    juvenile->reproduction_allowed = false;
    genome.life_stages.push_back(std::move(juvenile));

    auto adult = std::make_unique<evolution::genome::LifeStageT>();
    adult->age = static_cast<float>(rng.uniform(18.0, 32.0));
    adult->energy_scale = 1.0f;
    adult->size_scale = 1.0f;
    adult->reproduction_allowed = true;
    genome.life_stages.push_back(std::move(adult));

    return genome;
}

}  // namespace evolution::genetics
