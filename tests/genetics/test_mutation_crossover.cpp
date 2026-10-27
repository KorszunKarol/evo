#include <algorithm>
#include <cmath>

#include <gtest/gtest.h>

#include "evolution/genetics/derived_traits.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/body_plan.h"
#include "evolution/genetics/genome_ops.h"

using namespace evolution::genetics;

namespace {

GenomeId create_evornn_genome(GenomeStorage& storage, std::uint64_t base_seed) {
    for (std::uint64_t seed = 1; seed < 500; ++seed) {
        const GenomeId id = storage.create_random(base_seed + seed);
        const auto* genome = storage.get(id);
        if (genome != nullptr && genome->brain_kind() == evolution::genome::BrainKind::EvoRnn) {
            return id;
        }
    }
    return 0;
}

}  // namespace

TEST(DerivedTraits, NativeAndPackedRepresentationsAgreeWithinCachePrecision) {
    GenomeStorage storage;
    const GenomeId id = storage.create_random(0xD3A1B3DULL);
    const auto* packed = storage.get(id);
    ASSERT_NE(packed, nullptr);

    const auto native = packed->UnPack();
    ASSERT_NE(native, nullptr);
    const DerivedTraits packed_traits = ComputeDerivedTraits(*packed);
    const DerivedTraits native_traits = ComputeDerivedTraits(*native);

    EXPECT_NEAR(native_traits.mass, packed_traits.mass, 1e-6);
    EXPECT_NEAR(native_traits.basal_rate, packed_traits.basal_rate, 1e-6);
    EXPECT_NEAR(native_traits.brain_cost, packed_traits.brain_cost, 1e-6);
    EXPECT_NEAR(native_traits.brain_params, packed_traits.brain_params, 1e-6);
    EXPECT_EQ(native_traits.module_count, packed_traits.module_count);
    for (std::size_t i = 0; i < native_traits.trait_latent.size(); ++i) {
        EXPECT_NEAR(native_traits.trait_latent[i], packed_traits.trait_latent[i], 1e-6);
    }

    const double body_maintenance =
        std::max(0.1, 0.025 * std::pow(std::max(0.05, packed_traits.mass), 0.75));
    EXPECT_GE(packed_traits.basal_rate, body_maintenance);
    EXPECT_LE(packed_traits.basal_rate, body_maintenance * 1.5 + 1e-6);
    EXPECT_GT(packed_traits.brain_cost, 0.0);
}

TEST(Mutation, Determinism) {
    GenomeStorage storage;
    const GenomeId id = storage.create_random(123456);

    const auto* genome = storage.get(id);
    ASSERT_NE(genome, nullptr);

    auto genome_obj = genome->UnPack();
    const std::uint64_t seed = 999999;

    ReproConfig config{};
    auto mutated1 = mutate(*genome_obj, config, seed);
    genome_obj = genome->UnPack();  // Reset
    auto mutated2 = mutate(*genome_obj, config, seed);

    // Same seed should produce same mutation
    EXPECT_EQ(mutated1.brain_kind, mutated2.brain_kind);
    if (mutated1.mlp && mutated2.mlp) {
        EXPECT_EQ(mutated1.mlp->weights.size(), mutated2.mlp->weights.size());
        for (std::size_t i = 0; i < mutated1.mlp->weights.size(); ++i) {
            EXPECT_FLOAT_EQ(mutated1.mlp->weights[i], mutated2.mlp->weights[i]);
        }
    }
}

TEST(Mutation, BodyPlanMutatesWhileLegacyPrimitiveStaysInert) {
    // Body size evolves through the body plan (documentation/simulation/body_plan.md);
    // the legacy shape/size fields only seed plans for genomes that lack one.
    GenomeStorage storage;
    const auto id = storage.create_random(123456);
    const auto* genome = storage.get(id);
    ASSERT_NE(genome, nullptr);
    ReproConfig config{};
    config.mutation_rate_scale = 20.0;
    const auto parent_body = DevelopBody(PlanGenes(*genome->body()), genome->body()->mass_density());
    bool observed_envelope_change = false;
    bool observed_structural_change = false;
    for (std::uint64_t seed = 0; seed < 32; ++seed) {
        const auto child = mutate(*genome->UnPack(), config, seed);
        ASSERT_NE(child.body, nullptr);
        ASSERT_NE(child.body->plan, nullptr);
        EXPECT_FLOAT_EQ(child.body->size->x, genome->body()->size()->x());
        const auto child_body = DevelopBody(PlanGenes(*child.body), child.body->mass_density);
        observed_envelope_change |= child_body.length != parent_body.length;
        observed_structural_change |= child_body.segment_count != parent_body.segment_count ||
                                      child_body.leg_pairs != parent_body.leg_pairs;
    }
    EXPECT_TRUE(observed_envelope_change);
    EXPECT_TRUE(observed_structural_change);
}

TEST(Crossover, Determinism) {
    GenomeStorage storage;
    const GenomeId id_a = storage.create_random(111111);
    const GenomeId id_b = storage.create_random(222222);

    const auto* genome_a = storage.get(id_a);
    const auto* genome_b = storage.get(id_b);
    ASSERT_NE(genome_a, nullptr);
    ASSERT_NE(genome_b, nullptr);

    auto obj_a = genome_a->UnPack();
    auto obj_b = genome_b->UnPack();
    const std::uint64_t seed = 333333;

    ReproConfig config{};
    auto child1 = crossover(*obj_a, *obj_b, config, seed);
    obj_a = genome_a->UnPack();  // Reset
    obj_b = genome_b->UnPack();
    auto child2 = crossover(*obj_a, *obj_b, config, seed);

    // Same parents + seed should produce same child
    EXPECT_EQ(child1.brain_kind, child2.brain_kind);
    EXPECT_EQ(child1.generation, child2.generation);
}

TEST(Crossover, ParentIds) {
    GenomeStorage storage;
    const GenomeId id_a = storage.create_random(444444);
    const GenomeId id_b = storage.create_random(555555);

    const auto* genome_a = storage.get(id_a);
    const auto* genome_b = storage.get(id_b);
    ASSERT_NE(genome_a, nullptr);
    ASSERT_NE(genome_b, nullptr);

    auto obj_a = genome_a->UnPack();
    auto obj_b = genome_b->UnPack();

    ReproConfig config{};
    auto child = crossover(*obj_a, *obj_b, config, 666666);

    EXPECT_EQ(child.parents.size(), 2u);
    EXPECT_EQ(child.parents[0], id_a);
    EXPECT_EQ(child.parents[1], id_b);
    EXPECT_GT(child.generation, std::max(obj_a->generation, obj_b->generation));
}

TEST(Mutation, PreservesPedigreeMetadata) {
    evolution::genome::GenomeT genome;
    genome.id = 999;
    genome.generation = 7;
    genome.parents = {101, 202};

    ReproConfig config{};
    config.mutation_rate_scale = 0.0;
    config.mutation_sigma_scale = 0.0;
    const auto mutated = mutate(std::move(genome), config, 303);

    EXPECT_EQ(mutated.id, 0U);
    EXPECT_EQ(mutated.generation, 7U);
    ASSERT_EQ(mutated.parents.size(), 2U);
    EXPECT_EQ(mutated.parents[0], 101U);
    EXPECT_EQ(mutated.parents[1], 202U);
}

TEST(Mutation, MutatorGene) {
    GenomeStorage storage;
    const GenomeId id = storage.create_random(777777);

    const auto* genome = storage.get(id);
    ASSERT_NE(genome, nullptr);

    auto genome_obj = genome->UnPack();

    // Add mutator gene
    genome_obj->mutator = std::make_unique<evolution::genome::MutatorT>();
    genome_obj->mutator->mutate_rate_struct = 0.1f;
    genome_obj->mutator->mutate_rate_param = 0.3f;
    genome_obj->mutator->weight_sigma = 0.25f;

    ReproConfig default_config{};
    auto mutated = mutate(std::move(*genome_obj), default_config, 888888);

    // Mutator gene should be preserved
    ASSERT_NE(mutated.mutator, nullptr);
    EXPECT_FLOAT_EQ(mutated.mutator->mutate_rate_struct, 0.1f);
}

TEST(Mutation, ScenarioScalesMutatorGeneEffects) {
    evolution::genome::GenomeT genome;
    genome.body = std::make_unique<evolution::genome::BodyT>();
    genome.body->shape = evolution::genome::ShapeType::Sphere;
    genome.body->mass_density = 700.0f;
    genome.body->color = std::make_unique<evolution::genome::Vec3FT>();
    genome.body->color->x = 0.2f;
    genome.body->color->y = 0.4f;
    genome.body->color->z = 0.6f;
    genome.mutator = std::make_unique<evolution::genome::MutatorT>();
    genome.mutator->mutate_rate_struct = 1.0f;
    genome.mutator->mutate_rate_param = 1.0f;
    genome.mutator->weight_sigma = 1.0f;

    ReproConfig disabled{};
    disabled.mutation_rate_scale = 0.0;
    disabled.mutation_sigma_scale = 0.0;

    auto mutated = mutate(genome, disabled, 123456789);
    ASSERT_NE(mutated.body, nullptr);
    ASSERT_NE(mutated.body->color, nullptr);
    ASSERT_NE(mutated.mutator, nullptr);
    EXPECT_FLOAT_EQ(mutated.body->mass_density, 700.0f);
    EXPECT_FLOAT_EQ(mutated.body->color->x, 0.2f);
    EXPECT_FLOAT_EQ(mutated.body->color->y, 0.4f);
    EXPECT_FLOAT_EQ(mutated.body->color->z, 0.6f);
    EXPECT_FLOAT_EQ(mutated.mutator->mutate_rate_param, 1.0f);
}

TEST(EvoRnnGenome, GeneratedMutatedAndCrossedAsFirstClassBrainKind) {
    GenomeStorage storage;
    const GenomeId id_a = create_evornn_genome(storage, 900000);
    const GenomeId id_b = create_evornn_genome(storage, 910000);
    ASSERT_NE(id_a, 0U);
    ASSERT_NE(id_b, 0U);
    ASSERT_NE(id_a, id_b);

    const auto* genome_a = storage.get(id_a);
    const auto* genome_b = storage.get(id_b);
    ASSERT_NE(genome_a, nullptr);
    ASSERT_NE(genome_b, nullptr);
    ASSERT_EQ(genome_a->brain_kind(), evolution::genome::BrainKind::EvoRnn);
    ASSERT_NE(genome_a->evornn(), nullptr);
    EXPECT_EQ(genome_a->evornn()->output_count(), 16U);
    EXPECT_GT(genome_a->evornn()->hidden_count(), 0U);
    EXPECT_GT(genome_a->evornn()->input_weights()->size(), 0U);

    auto obj_a = genome_a->UnPack();
    auto mutated = mutate(*obj_a, ReproConfig{}, 1234567);
    ASSERT_NE(mutated.evornn, nullptr);
    EXPECT_EQ(mutated.brain_kind, evolution::genome::BrainKind::EvoRnn);
    EXPECT_EQ(mutated.evornn->output_count, 16U);

    auto obj_b = genome_b->UnPack();
    auto child = crossover(*obj_a, *obj_b, ReproConfig{}, 7654321, 10.0f, 5.0f);
    EXPECT_EQ(child.brain_kind, evolution::genome::BrainKind::EvoRnn);
    ASSERT_NE(child.evornn, nullptr);
    EXPECT_EQ(child.evornn->hidden_count, obj_a->evornn->hidden_count);
    EXPECT_EQ(child.evornn->output_weights.size(), obj_a->evornn->output_weights.size());
}

TEST(Crossover, ParentalFitnessActsOnlyThroughParentOrder) {
    EXPECT_EQ(crossover_parent_order(0.0f, 0.0f), CrossoverParentOrder::Random);
    EXPECT_EQ(crossover_parent_order(0.3f, 0.1f), CrossoverParentOrder::AFitter);
    EXPECT_EQ(crossover_parent_order(0.2f, 0.2f), CrossoverParentOrder::AFitter);
    EXPECT_EQ(crossover_parent_order(0.0f, 4.0f), CrossoverParentOrder::BFitter);

    // Reproduction reuses child estimates keyed on parent order, so different
    // fitness values with the same order must yield the same child.
    GenomeStorage storage;
    auto obj_a = storage.get(storage.create_random(0xA11CE))->UnPack();
    auto obj_b = storage.get(storage.create_random(0xB0B))->UnPack();
    const auto child_id = [&](float fitness_a, float fitness_b) {
        return storage.insert(crossover(*obj_a, *obj_b, ReproConfig{}, 424242, fitness_a, fitness_b));
    };
    EXPECT_EQ(child_id(0.3f, 0.1f), child_id(9.0f, 2.0f));
    EXPECT_EQ(child_id(0.1f, 0.3f), child_id(2.0f, 9.0f));
    EXPECT_EQ(child_id(0.0f, 0.0f), child_id(-1.0f, 0.0f));
}
