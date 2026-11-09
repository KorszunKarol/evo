#include <algorithm>
#include "evolution/sim/components/physics.h"
#include <cmath>
#include <limits>

#include <gtest/gtest.h>

#include "evolution/genetics/derived_traits.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/body_plan.h"
#include "evolution/genetics/genome_ops.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/components/disease.h"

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

TEST(HostImmunity, LegacyFallbackAgreesAcrossRepresentationsAndIsHeritable) {
    GenomeStorage storage;
    const auto id = storage.create_random(0xD15EA5E);
    const auto* packed = storage.get(id);
    ASSERT_NE(packed, nullptr);
    ASSERT_EQ(packed->immunity(), nullptr);
    auto native = packed->UnPack();
    const auto expected = ReadImmunityGenes(*packed);
    EXPECT_EQ(ReadImmunityGenes(*native).receptors, expected.receptors);
    EXPECT_EQ(ReadImmunityGenes(*native).investment, expected.investment);
    EnsureImmunityGenes(*native);
    ASSERT_NE(native->immunity, nullptr);
    EXPECT_EQ(native->id, id);
    EXPECT_EQ(native->immunity->receptors,
              (std::vector<std::uint32_t>{expected.receptors[0], expected.receptors[1]}));
    const auto child_id = storage.insert(*native);
    EXPECT_EQ(ReadImmunityGenes(*storage.get(child_id)).receptors, expected.receptors);
    EXPECT_NE(ReadImmunityGenes(*storage.get(storage.create_random(0xD15EA5F))).receptors,
              expected.receptors);
}

TEST(HostImmunity, MutationIsDeterministicBoundedAndDoesNotShiftLegacyDraws) {
    GenomeStorage storage;
    const auto id = storage.create_random(0x1AA);
    auto legacy = storage.get(id)->UnPack();
    auto immune = *legacy;
    EnsureImmunityGenes(immune);
    ReproConfig config{};
    config.immune_receptor_bit_mutation_probability = 1.0;
    config.immune_investment_mutation_probability = 1.0;
    config.immune_investment_mutation_sigma = 4.0;
    for (std::uint64_t seed = 0; seed < 32; ++seed) {
        auto child = mutate(immune, config, seed);
        const auto repeat = mutate(immune, config, seed);
        ASSERT_NE(child.immunity, nullptr);
        EXPECT_EQ(child.immunity->receptors, repeat.immunity->receptors);
        EXPECT_EQ(child.immunity->investment, repeat.immunity->investment);
        EXPECT_GE(child.immunity->investment, 0.0F);
        EXPECT_LE(child.immunity->investment, 1.0F);
        for (std::size_t i = 0; i < 2; ++i) {
            EXPECT_EQ(child.immunity->receptors[i], ~immune.immunity->receptors[i]);
        }
        child.immunity.reset();
        EXPECT_EQ(storage.insert(std::move(child)), storage.insert(mutate(*legacy, config, seed)));
    }
    config.mutation_rate_scale = 0.0;
    const auto unchanged = mutate(immune, config, 999);
    EXPECT_EQ(unchanged.immunity->receptors, immune.immunity->receptors);
    EXPECT_EQ(unchanged.immunity->investment, immune.immunity->investment);
    EXPECT_EQ(mutate(*legacy, config, 999).immunity, nullptr);
}

TEST(HostImmunity, StorageNormalizesMalformedPresentGenesWithoutAddingLegacyGenes) {
    GenomeStorage storage;
    auto genome = storage.get(storage.create_random(0xBAD))->UnPack();
    genome->immunity = std::make_unique<evolution::genome::ImmunityT>();
    genome->immunity->receptors = {123U};
    genome->immunity->investment = std::numeric_limits<float>::quiet_NaN();
    const auto expected = ReadImmunityGenes(*genome);
    const auto* packed = storage.get(storage.insert(*genome));
    ASSERT_NE(packed->immunity(), nullptr);
    ASSERT_EQ(packed->immunity()->receptors()->size(), 2U);
    EXPECT_EQ(ReadImmunityGenes(*packed).receptors, expected.receptors);
    EXPECT_EQ(packed->immunity()->investment(), 0.2F);
}

TEST(HostImmunity, CrossoverInheritsWholeWordsAndDoesNotShiftLegacyDraws) {
    GenomeStorage storage;
    auto a = storage.get(storage.create_random(0xABC))->UnPack();
    auto b = storage.get(storage.create_random(0xDEF))->UnPack();
    auto immune_a = *a;
    auto immune_b = *b;
    EnsureImmunityGenes(immune_a);
    EnsureImmunityGenes(immune_b);
    immune_a.immunity->receptors = {0xAAAAAAAAU, 0xCCCCCCCCU};
    immune_b.immunity->receptors = {0x55555555U, 0x33333333U};
    immune_a.immunity->investment = 0.1F;
    immune_b.immunity->investment = 0.9F;
    ReproConfig config{};
    unsigned observed_combinations = 0;
    for (std::uint64_t seed = 0; seed < 64; ++seed) {
        auto child = crossover(immune_a, immune_b, config, seed);
        const auto repeat = crossover(immune_a, immune_b, config, seed);
        ASSERT_NE(child.immunity, nullptr);
        EXPECT_EQ(child.immunity->receptors, repeat.immunity->receptors);
        EXPECT_EQ(child.immunity->investment, repeat.immunity->investment);
        unsigned combination = 0;
        for (std::size_t i = 0; i < 2; ++i) {
            const auto word = child.immunity->receptors[i];
            EXPECT_TRUE(word == immune_a.immunity->receptors[i] || word == immune_b.immunity->receptors[i]);
            if (word == immune_a.immunity->receptors[i]) combination |= 1U << i;
        }
        observed_combinations |= 1U << combination;
        EXPECT_TRUE(child.immunity->investment == 0.1F || child.immunity->investment == 0.9F);
        child.immunity.reset();
        EXPECT_EQ(storage.insert(std::move(child)), storage.insert(crossover(*a, *b, config, seed)));
    }
    EXPECT_EQ(observed_combinations, 15U);
    EXPECT_EQ(crossover(*a, *b, config, 1).immunity, nullptr);
}

TEST(HostImmunity, PhenotypeCostUsesFixedReferenceAndOnlyAppliesWhenEnabled) {
    EXPECT_DOUBLE_EQ(ComputeImmuneMaintenance(0.0), 0.0);
    EXPECT_DOUBLE_EQ(ComputeImmuneMaintenance(0.2), 0.01);
    EXPECT_DOUBLE_EQ(ComputeImmuneMaintenance(1.0), 0.05);
    GenomeStorage storage;
    const auto id = storage.create_random(0xCA57);
    entt::registry registry;
    const auto off_host = registry.create();
    const auto off = PhenotypeBuilder::build(id, registry, off_host, storage);
    ASSERT_TRUE(off.ok);
    EXPECT_FALSE(registry.all_of<evolution::sim::ImmunityComponent>(off_host));
    auto& config = registry.ctx().emplace<evolution::sim::DiseaseConfig>();
    config.enabled = true;
    const auto on_host = registry.create();
    const auto on = PhenotypeBuilder::build(id, registry, on_host, storage);
    ASSERT_TRUE(on.ok);
    ASSERT_TRUE((registry.all_of<evolution::sim::ImmunityComponent,
                                evolution::sim::ImmuneMemoryComponent>(on_host)));
    EXPECT_EQ(registry.get<evolution::sim::ImmunityComponent>(on_host).receptors,
              ReadImmunityGenes(*storage.get(id)).receptors);
    EXPECT_NEAR(on.traits.basal_rate - off.traits.basal_rate,
                ComputeImmuneMaintenance(0.2F), 1e-12);
    auto& memory = registry.get<evolution::sim::ImmuneMemoryComponent>(on_host);
    memory.antigens[0] = 0x12345678;
    memory.count = 1;
    memory.next = 1;
    ASSERT_TRUE(PhenotypeBuilder::build(id, registry, on_host, storage).ok);
    const auto& retained = registry.get<evolution::sim::ImmuneMemoryComponent>(on_host);
    EXPECT_EQ(retained.antigens[0], 0x12345678U);
    EXPECT_EQ(retained.count, 1);
    EXPECT_EQ(retained.next, 1);
}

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
    EXPECT_NEAR(packed_traits.basal_rate, body_maintenance + packed_traits.brain_cost * 0.0075, 1e-9);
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
    auto child = crossover(*obj_a, *obj_b, ReproConfig{}, 7654321);
    EXPECT_EQ(child.brain_kind, evolution::genome::BrainKind::EvoRnn);
    ASSERT_NE(child.evornn, nullptr);
    // The primary parent is a seeded coin flip, so the child matches one parent's shape.
    const auto& shape_parent =
        child.evornn->hidden_count == obj_a->evornn->hidden_count ? *obj_a->evornn : *obj_b->evornn;
    EXPECT_EQ(child.evornn->hidden_count, shape_parent.hidden_count);
    EXPECT_EQ(child.evornn->output_weights.size(), shape_parent.output_weights.size());
}
