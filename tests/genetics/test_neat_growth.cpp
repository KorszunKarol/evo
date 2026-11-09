#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "evolution/genetics/brain_neat.h"
#include "evolution/genetics/derived_traits.h"
#include "evolution/genetics/genome_ops.h"
#include "evolution/genetics/genome_storage.h"

using namespace evolution::genetics;
using evolution::genome::Activation;
using evolution::genome::NodeType;

namespace {

std::unique_ptr<evolution::genome::NeatNodeT> Node(std::uint32_t id, NodeType type) {
    auto node = std::make_unique<evolution::genome::NeatNodeT>();
    node->id = id;
    node->type = type;
    node->act = Activation::Linear;
    return node;
}

std::unique_ptr<evolution::genome::NeatConnT> Link(std::uint32_t in, std::uint32_t out, float weight,
                                                   bool recurrent = false) {
    auto conn = std::make_unique<evolution::genome::NeatConnT>();
    conn->in = in;
    conn->out = out;
    conn->weight = weight;
    conn->enabled = true;
    conn->recurrent = recurrent;
    return conn;
}

// Packs a native NEAT table so BrainNeat sees exactly what the sim compiles.
struct PackedNeat {
    flatbuffers::FlatBufferBuilder builder;
    const evolution::genome::NEAT* view{nullptr};
    explicit PackedNeat(const evolution::genome::NEATT& neat) {
        builder.Finish(evolution::genome::NEAT::Pack(builder, &neat));
        view = flatbuffers::GetRoot<evolution::genome::NEAT>(builder.GetBufferPointer());
    }
};

evolution::genome::GenomeT NeatFounder(std::uint64_t base_seed) {
    GenomeStorage storage;
    for (std::uint64_t seed = base_seed; seed < base_seed + 500; ++seed) {
        auto genome = storage.get(storage.create_random(seed))->UnPack();
        if (!genome->modules.empty() && genome->modules[0]->neat) {
            return std::move(*genome);
        }
    }
    ADD_FAILURE() << "no founder with a NEAT first module";
    return {};
}

std::size_t HiddenCount(const evolution::genome::NEATT& neat) {
    std::size_t hidden = 0;
    for (const auto& node : neat.nodes) {
        hidden += node->type == NodeType::Hidden ? 1U : 0U;
    }
    return hidden;
}

}  // namespace

TEST(BrainNeatEvaluation, HiddenNodeListedAfterOutputsFeedsThemInTheSameFrame) {
    evolution::genome::NEATT neat;
    neat.input_count = 1;
    neat.output_count = 1;
    neat.nodes.push_back(Node(0, NodeType::Input));
    neat.nodes.push_back(Node(1, NodeType::Output));
    neat.nodes.push_back(Node(2, NodeType::Hidden));  // grown nodes are appended
    neat.conns.push_back(Link(0, 2, 2.0f));
    neat.conns.push_back(Link(2, 1, 1.5f));
    const PackedNeat packed(neat);

    BrainNeat brain(*packed.view);
    const std::vector<double> inputs{0.5};
    std::vector<double> outputs(1);
    brain.evaluate(inputs, outputs);
    EXPECT_DOUBLE_EQ(outputs[0], 1.5);
}

TEST(BrainNeatEvaluation, FeedForwardCycleReadsThePreviousFrame) {
    evolution::genome::NEATT neat;
    neat.input_count = 1;
    neat.output_count = 1;
    neat.nodes.push_back(Node(0, NodeType::Input));
    neat.nodes.push_back(Node(1, NodeType::Output));
    neat.conns.push_back(Link(0, 1, 1.0f));
    neat.conns.push_back(Link(1, 1, 1.0f));  // unflagged self-loop
    const PackedNeat packed(neat);

    BrainNeat brain(*packed.view);
    const std::vector<double> inputs{0.25};
    std::vector<double> outputs(1);
    brain.evaluate(inputs, outputs);
    EXPECT_DOUBLE_EQ(outputs[0], 0.25);
    brain.evaluate(inputs, outputs);
    EXPECT_DOUBLE_EQ(outputs[0], 0.5);
}

TEST(BrainNeatEvaluation, OutputsKeepGenomeOrderWhateverTheEvaluationOrder) {
    evolution::genome::NEATT neat;
    neat.input_count = 1;
    neat.output_count = 2;
    neat.nodes.push_back(Node(0, NodeType::Input));
    neat.nodes.push_back(Node(1, NodeType::Output));
    neat.nodes.push_back(Node(2, NodeType::Output));
    neat.conns.push_back(Link(0, 2, 3.0f));
    neat.conns.push_back(Link(2, 1, 2.0f));  // output 0 depends on output 1
    const PackedNeat packed(neat);

    BrainNeat brain(*packed.view);
    const std::vector<double> inputs{0.1};
    std::vector<double> outputs(2);
    brain.evaluate(inputs, outputs);
    EXPECT_NEAR(outputs[0], 0.6, 1e-6);
    EXPECT_NEAR(outputs[1], 0.3, 1e-6);
}

TEST(NeatGrowth, StructuralMutationGrowsWellFormedNetworksDeterministically) {
    const auto founder = NeatFounder(1000);
    const auto founder_conns = founder.modules[0]->neat->conns.size();
    ReproConfig config{};

    const auto grow = [&](std::uint64_t seed) {
        evolution::genome::GenomeT genome = founder;
        for (std::uint64_t generation = 0; generation < 300; ++generation) {
            genome = mutate(std::move(genome), config, seed * 7919U + generation);
        }
        return genome;
    };
    const auto grown = grow(3);
    const auto again = grow(3);
    const auto& neat = *grown.modules[0]->neat;

    EXPECT_GT(HiddenCount(neat), 0U);
    EXPECT_GT(neat.conns.size(), founder_conns);
    ASSERT_EQ(neat.conns.size(), again.modules[0]->neat->conns.size());
    for (std::size_t i = 0; i < neat.conns.size(); ++i) {
        EXPECT_EQ(neat.conns[i]->innovation, again.modules[0]->neat->conns[i]->innovation);
        EXPECT_EQ(neat.conns[i]->weight, again.modules[0]->neat->conns[i]->weight);
    }

    std::set<std::uint32_t> ids;
    for (const auto& node : neat.nodes) {
        EXPECT_TRUE(ids.insert(node->id).second) << "duplicate node id " << node->id;
    }
    std::set<std::pair<std::uint32_t, std::uint32_t>> links;
    for (const auto& conn : neat.conns) {
        EXPECT_TRUE(ids.contains(conn->in));
        EXPECT_TRUE(ids.contains(conn->out));
        EXPECT_TRUE(links.emplace(conn->in, conn->out).second) << "duplicate link";
    }

    const PackedNeat packed(neat);
    BrainNeat brain(*packed.view);
    const std::vector<double> inputs(neat.input_count, 0.3);
    std::vector<double> outputs(neat.output_count);
    for (int frame = 0; frame < 4; ++frame) {
        brain.evaluate(inputs, outputs);
    }
    for (const double value : outputs) {
        EXPECT_TRUE(std::isfinite(value));
    }
}

TEST(NeatGrowth, InnovationLabelsAreAFunctionOfTheLinkAcrossLineages) {
    const auto founder = NeatFounder(2000);
    ReproConfig config{};
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> link_to_innovation;
    std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> innovation_to_link;
    for (std::uint64_t lineage = 1; lineage <= 6; ++lineage) {
        evolution::genome::GenomeT genome = founder;
        for (std::uint64_t generation = 0; generation < 150; ++generation) {
            genome = mutate(std::move(genome), config, lineage * 104729U + generation);
        }
        for (const auto& conn : genome.modules[0]->neat->conns) {
            const auto link = std::make_pair(conn->in, conn->out);
            const auto [it, inserted] = link_to_innovation.emplace(link, conn->innovation);
            EXPECT_EQ(it->second, conn->innovation);
            const auto [back, back_inserted] = innovation_to_link.emplace(conn->innovation, link);
            EXPECT_EQ(back->second, link);
        }
    }
}

TEST(NeatCrossover, MatchingGenesMixParentWeightsAndKeepBaseStructure) {
    const auto a = NeatFounder(3000);
    auto b = NeatFounder(4000);
    ReproConfig config{};
    // Grow b so the parents also differ in structure.
    for (std::uint64_t generation = 0; generation < 200; ++generation) {
        b = mutate(std::move(b), config, 77U + generation);
    }
    ASSERT_GT(HiddenCount(*b.modules[0]->neat), 0U);

    std::size_t donor_weights = 0;
    std::size_t matching = 0;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        const auto child = crossover(a, b, config, seed);
        ASSERT_FALSE(child.modules.empty());
        const auto& neat = *child.modules[0]->neat;
        const bool from_a = neat.nodes.size() == a.modules[0]->neat->nodes.size();
        const auto& base = from_a ? *a.modules[0]->neat : *b.modules[0]->neat;
        const auto& donor = from_a ? *b.modules[0]->neat : *a.modules[0]->neat;
        ASSERT_EQ(neat.conns.size(), base.conns.size());
        std::map<std::uint32_t, float> donor_weight;
        for (const auto& conn : donor.conns) {
            donor_weight.emplace(conn->innovation, conn->weight);
        }
        for (std::size_t i = 0; i < neat.conns.size(); ++i) {
            const auto& conn = *neat.conns[i];
            EXPECT_EQ(conn.innovation, base.conns[i]->innovation);
            const auto it = donor_weight.find(conn.innovation);
            if (it == donor_weight.end()) {
                EXPECT_EQ(conn.weight, base.conns[i]->weight);
                continue;
            }
            ++matching;
            EXPECT_TRUE(conn.weight == base.conns[i]->weight || conn.weight == it->second);
            donor_weights += conn.weight == it->second && it->second != base.conns[i]->weight ? 1U : 0U;
        }
    }
    ASSERT_GT(matching, 0U);
    const double donor_share = static_cast<double>(donor_weights) / static_cast<double>(matching);
    EXPECT_GT(donor_share, 0.35);
    EXPECT_LT(donor_share, 0.65);
}

TEST(DerivedTraits, NeuralMaintenanceIsLinearInExpressedNeatStructure) {
    auto genome = NeatFounder(5000);
    const DerivedTraits before = ComputeDerivedTraits(genome);

    auto& neat = *genome.modules[0]->neat;
    auto node = Node(0x00200000U, NodeType::Hidden);
    neat.nodes.push_back(std::move(node));
    neat.conns.push_back(Link(0, 0x00200000U, 1.0f));
    neat.conns.push_back(Link(0x00200000U, neat.input_count, 1.0f));
    const DerivedTraits grown = ComputeDerivedTraits(genome);
    EXPECT_GT(grown.brain_cost, before.brain_cost);
    EXPECT_NEAR(grown.basal_rate - before.basal_rate, (grown.brain_cost - before.brain_cost) * 0.0075, 1e-12);

    neat.conns.back()->enabled = false;  // silenced genes cost nothing
    const DerivedTraits silenced = ComputeDerivedTraits(genome);
    EXPECT_LT(silenced.brain_cost, grown.brain_cost);
}

TEST(CompatibilityDistance, ComparesTheExpressedModuleBrainsNotTheTopLevelCopy) {
    const auto founder = NeatFounder(6000);
    const auto pack = [](evolution::genome::GenomeT genome, std::uint64_t id) {
        genome.id = id;
        auto builder = std::make_shared<flatbuffers::FlatBufferBuilder>();
        builder->Finish(evolution::genome::Genome::Pack(*builder, &genome));
        return builder;
    };
    const auto view = [](const std::shared_ptr<flatbuffers::FlatBufferBuilder>& b) {
        return flatbuffers::GetRoot<evolution::genome::Genome>(b->GetBufferPointer());
    };
    ReproConfig config{};
    const auto base = pack(founder, 1);

    evolution::genome::GenomeT top_drift = founder;
    ASSERT_TRUE(top_drift.neat || top_drift.mlp || top_drift.evornn);
    if (top_drift.neat) {
        for (auto& conn : top_drift.neat->conns) conn->weight += 0.5f;
    }
    const auto drifted = pack(top_drift, 2);
    EXPECT_NEAR(compatibility_distance(*view(base), *view(drifted), config), 0.0, 1e-9);

    evolution::genome::GenomeT module_drift = founder;
    for (auto& conn : module_drift.modules[0]->neat->conns) conn->weight += 0.5f;
    const auto expressed = pack(module_drift, 3);
    EXPECT_GT(compatibility_distance(*view(base), *view(expressed), config), 0.05);
}
