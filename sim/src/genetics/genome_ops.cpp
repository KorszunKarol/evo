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
#include "evolution/sim/environment/plant_genetics.h"

namespace evolution::genetics {

namespace {

[[nodiscard]] HostImmunityGenes LegacyImmunity(std::uint64_t id, std::uint64_t rng_seed) noexcept {
    const auto seed = sim::mix_seed((id != 0 ? id : rng_seed) ^ 0xD89A3C67B1E2054FULL);
    return {{static_cast<std::uint32_t>(seed),
             static_cast<std::uint32_t>(sim::mix_seed(seed))}, 0.2F};
}

[[nodiscard]] float ImmuneInvestment(float value) noexcept {
    return std::isfinite(value) ? std::clamp(value, 0.0F, 1.0F) : 0.2F;
}

// Event-local SplitMix stream: adding immune draws never shifts body or brain draws.
struct ImmuneRng {
    std::uint64_t state;
    [[nodiscard]] double unit() noexcept {
        state = sim::mix_seed(state);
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

[[nodiscard]] std::unique_ptr<evolution::genome::NEATT> CloneNeat(
    const std::unique_ptr<evolution::genome::NEATT>& neat) {
    if (!neat) {
        return nullptr;
    }
    auto clone = std::make_unique<evolution::genome::NEATT>();
    clone->input_count = neat->input_count;
    clone->output_count = neat->output_count;
    clone->update_rate_hz = neat->update_rate_hz;

    clone->nodes.reserve(neat->nodes.size());
    for (const auto& node : neat->nodes) {
        if (!node) {
            continue;
        }
        auto clone_node = std::make_unique<evolution::genome::NeatNodeT>();
        clone_node->id = node->id;
        clone_node->type = node->type;
        clone_node->bias = node->bias;
        clone_node->act = node->act;
        clone->nodes.push_back(std::move(clone_node));
    }

    clone->conns.reserve(neat->conns.size());
    for (const auto& conn : neat->conns) {
        if (!conn) {
            continue;
        }
        auto clone_conn = std::make_unique<evolution::genome::NeatConnT>();
        clone_conn->in = conn->in;
        clone_conn->out = conn->out;
        clone_conn->weight = conn->weight;
        clone_conn->enabled = conn->enabled;
        clone_conn->innovation = conn->innovation;
        clone_conn->recurrent = conn->recurrent;
        clone->conns.push_back(std::move(clone_conn));
    }
    return clone;
}

// Grown NEAT genes are labelled by what they connect, never by a shared counter: the same
// link or the same split gets the same innovation / node id in every lineage, so crossover
// aligns genes with no global registry and runs stay deterministic. Founder genes keep their
// small sequential labels; grown labels start at kGrownLabelBase.
constexpr std::uint32_t kGrownLabelBase = 0x00100000U;
constexpr std::uint64_t kSplitNodeSalt = 0x9E3779B97F4A7C15ULL;

[[nodiscard]] constexpr std::uint64_t LinkKey(std::uint32_t in, std::uint32_t out) noexcept {
    return (std::uint64_t{in} << 32U) | out;
}

[[nodiscard]] std::uint32_t GrownLabel(std::uint64_t key) noexcept {
    key ^= key >> 33U;
    key *= 0xFF51AFD7ED558CCDULL;
    key ^= key >> 33U;
    key *= 0xC4CEB9FE1A85EC53ULL;
    key ^= key >> 33U;
    return kGrownLabelBase + static_cast<std::uint32_t>(key % (0xFFFFFFFFULL - kGrownLabelBase));
}

// True when `to` is reachable from `from` over enabled feed-forward links.
[[nodiscard]] bool NeatReaches(const evolution::genome::NEATT& neat, std::uint32_t from, std::uint32_t to) {
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> next;
    for (const auto& conn : neat.conns) {
        if (conn && conn->enabled && !conn->recurrent) {
            next[conn->in].push_back(conn->out);
        }
    }
    std::vector<std::uint32_t> stack{from};
    std::unordered_set<std::uint32_t> seen{from};
    while (!stack.empty()) {
        const std::uint32_t id = stack.back();
        stack.pop_back();
        if (id == to) {
            return true;
        }
        if (const auto it = next.find(id); it != next.end()) {
            for (const std::uint32_t target : it->second) {
                if (seen.insert(target).second) {
                    stack.push_back(target);
                }
            }
        }
    }
    return false;
}

// Links two unlinked nodes (or re-expresses a silenced link). A link that would close a
// feed-forward cycle is marked recurrent: it reads the previous frame.
void AddNeatConnection(evolution::genome::NEATT& neat, Pcg32& rng, double weight_sigma) {
    using evolution::genome::NodeType;
    if (neat.nodes.empty()) {
        return;
    }
    std::unordered_map<std::uint64_t, evolution::genome::NeatConnT*> existing;
    existing.reserve(neat.conns.size());
    for (const auto& conn : neat.conns) {
        if (conn) {
            existing.emplace(LinkKey(conn->in, conn->out), conn.get());
        }
    }
    constexpr int kAttempts = 20;
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        const auto* source = neat.nodes[rng.next_u32() % neat.nodes.size()].get();
        const auto* target = neat.nodes[rng.next_u32() % neat.nodes.size()].get();
        if (source == nullptr || target == nullptr || target->type == NodeType::Input) {
            continue;
        }
        if (const auto it = existing.find(LinkKey(source->id, target->id)); it != existing.end()) {
            if (it->second->enabled) {
                continue;
            }
            it->second->enabled = true;
            return;
        }
        auto conn = std::make_unique<evolution::genome::NeatConnT>();
        conn->in = source->id;
        conn->out = target->id;
        conn->weight = static_cast<float>(rng.normal(0.0, weight_sigma));
        conn->enabled = true;
        conn->innovation = GrownLabel(LinkKey(source->id, target->id));
        conn->recurrent = source->id == target->id || NeatReaches(neat, target->id, source->id);
        neat.conns.push_back(std::move(conn));
        return;
    }
}

// Splits an enabled link a->b into a->new->b (weights 1 and the old weight), so the new
// hidden node starts close to neutral and selection decides what it becomes.
void AddNeatNode(evolution::genome::NEATT& neat, Pcg32& rng) {
    if (neat.conns.empty()) {
        return;
    }
    const std::size_t start = rng.next_u32() % neat.conns.size();
    evolution::genome::NeatConnT* split = nullptr;
    for (std::size_t k = 0; k < neat.conns.size() && split == nullptr; ++k) {
        const auto& conn = neat.conns[(start + k) % neat.conns.size()];
        if (conn && conn->enabled) {
            split = conn.get();
        }
    }
    if (split == nullptr) {
        return;
    }
    std::unordered_set<std::uint32_t> ids;
    ids.reserve(neat.nodes.size());
    for (const auto& node : neat.nodes) {
        if (node) {
            ids.insert(node->id);
        }
    }
    const std::uint32_t in = split->in;
    const std::uint32_t out = split->out;
    const float weight = split->weight;
    const bool recurrent = split->recurrent;
    // Re-splitting the same link in one genome probes to a fresh id.
    std::uint32_t id = GrownLabel(LinkKey(in, out) ^ kSplitNodeSalt);
    while (ids.contains(id)) {
        id = id == 0xFFFFFFFFU ? kGrownLabelBase : id + 1U;
    }
    split->enabled = false;

    auto node = std::make_unique<evolution::genome::NeatNodeT>();
    node->id = id;
    node->type = evolution::genome::NodeType::Hidden;
    node->bias = 0.0f;
    node->act = evolution::genome::Activation::Tanh;
    neat.nodes.push_back(std::move(node));

    auto into = std::make_unique<evolution::genome::NeatConnT>();
    into->in = in;
    into->out = id;
    into->weight = 1.0f;
    into->enabled = true;
    into->innovation = GrownLabel(LinkKey(in, id));
    into->recurrent = recurrent;
    neat.conns.push_back(std::move(into));

    auto from = std::make_unique<evolution::genome::NeatConnT>();
    from->in = id;
    from->out = out;
    from->weight = weight;
    from->enabled = true;
    from->innovation = GrownLabel(LinkKey(id, out));
    from->recurrent = false;
    neat.conns.push_back(std::move(from));
}

// Hidden-node biases drift; links and nodes are added at the heritable structural rate
// (classic NEAT ratio: add-node at 0.6x add-link).
void MutateNeatStructure(evolution::genome::NEATT& neat,
                         Pcg32& rng,
                         double rate_struct,
                         double rate_param,
                         double weight_sigma) {
    for (auto& node : neat.nodes) {
        if (node && node->type == evolution::genome::NodeType::Hidden && rng.next_unit() < rate_param) {
            node->bias = static_cast<float>(node->bias + rng.normal(0.0, weight_sigma * 0.5));
        }
    }
    if (rng.next_unit() < rate_struct) {
        AddNeatConnection(neat, rng, weight_sigma);
    }
    if (rng.next_unit() < rate_struct * 0.6) {
        AddNeatNode(neat, rng);
    }
}

// NEAT crossover: structure (nodes, disjoint and excess genes) comes from `base`; a gene both
// parents carry (same innovation and same link) takes either parent's weight, and stays
// disabled with probability 0.75 when either parent silenced it. Matching hidden nodes take
// either parent's bias.
[[nodiscard]] std::unique_ptr<evolution::genome::NEATT> CrossNeat(const evolution::genome::NEATT& base,
                                                                  const evolution::genome::NEATT* donor,
                                                                  Pcg32& rng) {
    auto child = std::make_unique<evolution::genome::NEATT>(base);
    if (donor == nullptr || donor->input_count != base.input_count || donor->output_count != base.output_count) {
        return child;
    }
    std::unordered_map<std::uint32_t, const evolution::genome::NeatConnT*> donor_genes;
    donor_genes.reserve(donor->conns.size());
    for (const auto& conn : donor->conns) {
        if (conn) {
            donor_genes.emplace(conn->innovation, conn.get());
        }
    }
    for (auto& conn : child->conns) {
        if (!conn) {
            continue;
        }
        const auto it = donor_genes.find(conn->innovation);
        if (it == donor_genes.end() || it->second->in != conn->in || it->second->out != conn->out) {
            continue;
        }
        const auto& match = *it->second;
        if (rng.next_unit() < 0.5) {
            conn->weight = match.weight;
        }
        if (!conn->enabled || !match.enabled) {
            conn->enabled = rng.next_unit() >= 0.75;
        }
    }
    std::unordered_map<std::uint32_t, float> donor_bias;
    for (const auto& node : donor->nodes) {
        if (node && node->type == evolution::genome::NodeType::Hidden) {
            donor_bias.emplace(node->id, node->bias);
        }
    }
    for (auto& node : child->nodes) {
        if (!node || node->type != evolution::genome::NodeType::Hidden) {
            continue;
        }
        if (const auto it = donor_bias.find(node->id); it != donor_bias.end() && rng.next_unit() < 0.5) {
            node->bias = it->second;
        }
    }
    return child;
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
    if (genome.brain_kind == evolution::genome::BrainKind::Affinity && genome.affinity) {
        MutateAffinityBrain(*genome.affinity, config.mutation_rate_scale, config.mutation_sigma_scale, rng,
                            config.affinity_curl);
    }

    // MLP mutations
    if (genome.mlp) {
        for (auto& weight : genome.mlp->weights) {
            if (rng.next_unit() < mutate_rate_param) {
                weight = static_cast<float>(weight + rng.normal(0.0, weight_sigma));
            }
        }
        for (auto& bias : genome.mlp->biases) {
            if (rng.next_unit() < mutate_rate_param) {
                bias = static_cast<float>(bias + rng.normal(0.0, weight_sigma * 0.5));
            }
        }
        if (rng.next_unit() < mutate_rate_param * 0.1) {
            genome.mlp->update_rate_hz = static_cast<float>(
                std::clamp(static_cast<double>(genome.mlp->update_rate_hz) +
                               rng.normal(0.0, weight_sigma),
                           1.0,
                           20.0));
        }
    }

    // Own stream so structural growth does not shift the other mutation draws.
    Pcg32 neat_rng(seed ^ 0x3C6EF372FE94F82BULL);

    // NEAT mutations
    if (genome.neat) {
        MutateNeatStructure(*genome.neat, neat_rng, mutate_rate_struct, mutate_rate_param, weight_sigma);
        for (auto& conn : genome.neat->conns) {
            if (!conn) {
                continue;
            }
            if (rng.next_unit() < mutate_rate_param) {
                conn->weight = static_cast<float>(conn->weight + rng.normal(0.0, weight_sigma));
            }
            if (rng.next_unit() < mutate_rate_struct * 0.05) {
                conn->enabled = !conn->enabled;  // Toggle connection
            }
        }
        if (rng.next_unit() < mutate_rate_param * 0.1) {
            genome.neat->update_rate_hz = static_cast<float>(
                std::clamp(static_cast<double>(genome.neat->update_rate_hz) +
                               rng.normal(0.0, weight_sigma),
                           1.0,
                           20.0));
        }
    }

    if (genome.evornn) {
        auto mutate_weights = [&](std::vector<float>& weights, double scale) {
            for (auto& weight : weights) {
                if (rng.next_unit() < mutate_rate_param) {
                    weight = static_cast<float>(std::clamp(static_cast<double>(weight) +
                                                               rng.normal(0.0, weight_sigma * scale),
                                                           -5.0,
                                                           5.0));
                }
            }
        };
        mutate_weights(genome.evornn->input_weights, 0.7);
        mutate_weights(genome.evornn->recurrent_weights, 0.45);
        mutate_weights(genome.evornn->gate_input_weights, 0.55);
        mutate_weights(genome.evornn->gate_hidden_weights, 0.35);
        mutate_weights(genome.evornn->output_weights, 0.65);
        mutate_weights(genome.evornn->hidden_biases, 0.35);
        mutate_weights(genome.evornn->gate_biases, 0.25);
        mutate_weights(genome.evornn->output_biases, 0.35);
        if (rng.next_unit() < mutate_rate_param * 0.1) {
            genome.evornn->update_rate_hz = static_cast<float>(
                std::clamp(static_cast<double>(genome.evornn->update_rate_hz) +
                               rng.normal(0.0, weight_sigma),
                           1.0,
                           20.0));
        }
    }

    auto mutate_rnn_weights = [&](evolution::genome::EvoRnnT& rnn, double scale) {
        auto mutate_weights = [&](std::vector<float>& weights, double local_scale) {
            for (auto& weight : weights) {
                if (rng.next_unit() < mutate_rate_param) {
                    weight = static_cast<float>(std::clamp(static_cast<double>(weight) +
                                                               rng.normal(0.0, weight_sigma * scale * local_scale),
                                                           -5.0,
                                                           5.0));
                }
            }
        };
        mutate_weights(rnn.input_weights, 0.7);
        mutate_weights(rnn.recurrent_weights, 0.45);
        mutate_weights(rnn.gate_input_weights, 0.55);
        mutate_weights(rnn.gate_hidden_weights, 0.35);
        mutate_weights(rnn.output_weights, 0.65);
        mutate_weights(rnn.hidden_biases, 0.35);
        mutate_weights(rnn.gate_biases, 0.25);
        mutate_weights(rnn.output_biases, 0.35);
    };

    for (auto& module : genome.modules) {
        if (module == nullptr) {
            continue;
        }
        if (module->mlp) {
            for (auto& weight : module->mlp->weights) {
                if (rng.next_unit() < mutate_rate_param) {
                    weight = static_cast<float>(weight + rng.normal(0.0, weight_sigma * 0.65));
                }
            }
            for (auto& bias : module->mlp->biases) {
                if (rng.next_unit() < mutate_rate_param) {
                    bias = static_cast<float>(bias + rng.normal(0.0, weight_sigma * 0.35));
                }
            }
        }
        if (module->neat) {
            for (auto& conn : module->neat->conns) {
                if (conn && rng.next_unit() < mutate_rate_param) {
                    conn->weight = static_cast<float>(conn->weight + rng.normal(0.0, weight_sigma * 0.65));
                }
            }
            MutateNeatStructure(*module->neat, neat_rng, mutate_rate_struct, mutate_rate_param, weight_sigma);
        }
        if (module->evornn) {
            mutate_rnn_weights(*module->evornn, 1.0);
        }
    }

    // Module mutations (rare structural changes)
    if (!genome.modules.empty() && rng.next_unit() < mutate_rate_struct * 0.02) {
        // Module duplication
        const std::size_t src_idx = rng.next_u32() % genome.modules.size();
        auto dup = std::make_unique<evolution::genome::BrainModuleT>(*genome.modules[src_idx]);
        if (dup->mlp) {
            dup->mlp = std::make_unique<evolution::genome::MLPT>(*dup->mlp);
        }
        if (dup->neat) {
            dup->neat = std::make_unique<evolution::genome::NEATT>(*dup->neat);
        }
        if (dup->evornn) {
            dup->evornn = std::make_unique<evolution::genome::EvoRnnT>(*dup->evornn);
        }
        genome.modules.push_back(std::move(dup));
    }

    // Gating network mutations
    if (genome.gating && genome.gating->mlp) {
        if (!genome.gating->mlp->weights.empty()) {
            for (auto& weight : genome.gating->mlp->weights) {
                if (rng.next_unit() < mutate_rate_param) {
                    weight = static_cast<float>(weight + rng.normal(0.0, weight_sigma * 0.3));
                }
            }
        }
        if (!genome.gating->mlp->biases.empty()) {
            for (auto& bias : genome.gating->mlp->biases) {
                if (rng.next_unit() < mutate_rate_param) {
                    bias = static_cast<float>(bias + rng.normal(0.0, weight_sigma * 0.2));
                }
            }
        }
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

[[nodiscard]] std::unique_ptr<evolution::genome::EvoRnnT> BlendEvoRnn(
    const evolution::genome::EvoRnnT* rnn_a,
    const evolution::genome::EvoRnnT* rnn_b,
    Pcg32& rng) {
    if (!rnn_a && !rnn_b) {
        return nullptr;
    }
    if (!rnn_a) {
        return std::make_unique<evolution::genome::EvoRnnT>(*rnn_b);
    }
    if (!rnn_b) {
        return std::make_unique<evolution::genome::EvoRnnT>(*rnn_a);
    }
    if (rnn_a->input_count != rnn_b->input_count ||
        rnn_a->output_count != rnn_b->output_count ||
        rnn_a->hidden_count != rnn_b->hidden_count ||
        rnn_a->input_weights.size() != rnn_b->input_weights.size() ||
        rnn_a->output_weights.size() != rnn_b->output_weights.size()) {
        return rng.next_unit() < 0.5 ? std::make_unique<evolution::genome::EvoRnnT>(*rnn_a)
                                     : std::make_unique<evolution::genome::EvoRnnT>(*rnn_b);
    }
    auto blended = std::make_unique<evolution::genome::EvoRnnT>();
    *blended = *rnn_a;
    blended->update_rate_hz = (rnn_a->update_rate_hz + rnn_b->update_rate_hz) * 0.5f;
    auto blend_vec = [&](std::vector<float>& dst,
                         const std::vector<float>& a_vec,
                         const std::vector<float>& b_vec) {
        dst.resize(a_vec.size());
        for (std::size_t i = 0; i < a_vec.size(); ++i) {
            dst[i] = rng.next_unit() < 0.5 ? a_vec[i] : b_vec[i];
        }
    };
    blend_vec(blended->input_weights, rnn_a->input_weights, rnn_b->input_weights);
    blend_vec(blended->recurrent_weights, rnn_a->recurrent_weights, rnn_b->recurrent_weights);
    blend_vec(blended->gate_input_weights, rnn_a->gate_input_weights, rnn_b->gate_input_weights);
    blend_vec(blended->gate_hidden_weights, rnn_a->gate_hidden_weights, rnn_b->gate_hidden_weights);
    blend_vec(blended->hidden_biases, rnn_a->hidden_biases, rnn_b->hidden_biases);
    blend_vec(blended->gate_biases, rnn_a->gate_biases, rnn_b->gate_biases);
    blend_vec(blended->output_weights, rnn_a->output_weights, rnn_b->output_weights);
    blend_vec(blended->output_biases, rnn_a->output_biases, rnn_b->output_biases);
    return blended;
}

}  // namespace

evolution::genome::GenomeT crossover(const evolution::genome::GenomeT& a,
                                     const evolution::genome::GenomeT& b,
                                     const ReproConfig& config,
                                     std::uint64_t seed) noexcept {
    Pcg32 rng(seed ^ 0xC6BC279692B5CC83ULL);

    // Seeded coin, never a fitness score: the primary parent supplies the body
    // plan base, brain kind and NEAT topology.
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

    // Own stream so NEAT gene alignment does not shift the other crossover draws.
    Pcg32 neat_rng(seed ^ 0xA54FF53A5F1D36F1ULL);

    // Brain kind: primary parent, fallback to other
    child.brain_kind = primary.brain_kind;
    if (child.brain_kind == evolution::genome::BrainKind::Affinity) {
        if (primary.affinity && other.affinity) {
            child.affinity = std::make_unique<evolution::genome::AffinityBrainT>(
                CrossoverAffinityBrain(*primary.affinity, *other.affinity, neat_rng));
        } else if (primary.affinity) {
            child.affinity = std::make_unique<evolution::genome::AffinityBrainT>(*primary.affinity);
        } else if (other.affinity) {
            child.affinity = std::make_unique<evolution::genome::AffinityBrainT>(*other.affinity);
        }
        child.mlp = nullptr;
        child.neat = nullptr;
        child.evornn = nullptr;
    } else if (child.brain_kind == evolution::genome::BrainKind::MLP) {
        child.mlp = BlendMlp(primary.mlp.get(), other.mlp.get(), rng);
        child.neat = nullptr;
        child.evornn = nullptr;
        child.affinity = nullptr;
    } else if (child.brain_kind == evolution::genome::BrainKind::NEAT) {
        child.neat = primary.neat ? CrossNeat(*primary.neat, other.neat.get(), neat_rng) : CloneNeat(other.neat);
        child.mlp = nullptr;
        child.evornn = nullptr;
        child.affinity = nullptr;
    } else {
        child.evornn = BlendEvoRnn(primary.evornn.get(), other.evornn.get(), rng);
        child.mlp = nullptr;
        child.neat = nullptr;
        child.affinity = nullptr;
    }

    // Module crossover: per-module selection
    if (!primary.modules.empty() || !other.modules.empty()) {
        const std::size_t max_modules = std::max(primary.modules.size(), other.modules.size());
        child.modules.reserve(max_modules);

        for (std::size_t i = 0; i < max_modules; ++i) {
            const bool has_a = i < primary.modules.size() && primary.modules[i];
            const bool has_b = i < other.modules.size() && other.modules[i];

            if (has_a && has_b) {
                const bool primary_slot = rng.next_unit() < 0.6;
                const auto& chosen = primary_slot ? primary.modules[i] : other.modules[i];
                const auto& donor = primary_slot ? other.modules[i] : primary.modules[i];
                auto module = std::make_unique<evolution::genome::BrainModuleT>(*chosen);
                if (module->mlp) {
                    module->mlp = std::make_unique<evolution::genome::MLPT>(*module->mlp);
                }
                if (module->neat) {
                    module->neat = CrossNeat(*module->neat, donor->neat.get(), neat_rng);
                }
                if (module->evornn) {
                    module->evornn = std::make_unique<evolution::genome::EvoRnnT>(*module->evornn);
                }
                child.modules.push_back(std::move(module));
            } else if (has_a) {
                auto module = std::make_unique<evolution::genome::BrainModuleT>(*primary.modules[i]);
                if (module->mlp) {
                    module->mlp = std::make_unique<evolution::genome::MLPT>(*module->mlp);
                }
                if (module->neat) {
                    module->neat = std::make_unique<evolution::genome::NEATT>(*module->neat);
                }
                if (module->evornn) {
                    module->evornn = std::make_unique<evolution::genome::EvoRnnT>(*module->evornn);
                }
                child.modules.push_back(std::move(module));
            } else if (has_b) {
                auto module = std::make_unique<evolution::genome::BrainModuleT>(*other.modules[i]);
                if (module->mlp) {
                    module->mlp = std::make_unique<evolution::genome::MLPT>(*module->mlp);
                }
                if (module->neat) {
                    module->neat = std::make_unique<evolution::genome::NEATT>(*module->neat);
                }
                if (module->evornn) {
                    module->evornn = std::make_unique<evolution::genome::EvoRnnT>(*module->evornn);
                }
                child.modules.push_back(std::move(module));
            }
        }
    }

    // Gating: blend from both parents
    if (primary.gating && other.gating && primary.gating->mlp && other.gating->mlp) {
        auto blended_mlp = BlendMlp(primary.gating->mlp.get(), other.gating->mlp.get(), rng);
        if (blended_mlp) {
            child.gating = std::make_unique<evolution::genome::BrainGatingT>(*primary.gating);
            child.gating->mlp = std::move(blended_mlp);
        } else {
            child.gating = std::make_unique<evolution::genome::BrainGatingT>(*primary.gating);
        }
    } else {
        child.gating = primary.gating ? std::make_unique<evolution::genome::BrainGatingT>(*primary.gating) :
            (other.gating ? std::make_unique<evolution::genome::BrainGatingT>(*other.gating) : nullptr);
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

[[nodiscard]] double MlpDistance(const evolution::genome::MLP* mlp_a,
                                 const evolution::genome::MLP* mlp_b) noexcept {
    if (!mlp_a || !mlp_b) {
        return mlp_a == mlp_b ? 0.0 : 1.0;
    }

    if (mlp_a->input_count() != mlp_b->input_count() ||
        mlp_a->output_count() != mlp_b->output_count() ||
        mlp_a->hidden_layers()->size() != mlp_b->hidden_layers()->size()) {
        return 1.0;  // Structural mismatch
    }

    const auto* weights_a = mlp_a->weights();
    const auto* weights_b = mlp_b->weights();
    if (!weights_a || !weights_b || weights_a->size() != weights_b->size()) {
        return 1.0;
    }

    double total_diff = 0.0;
    const std::size_t weight_count = weights_a->size();
    for (std::size_t i = 0; i < weight_count; ++i) {
        const double diff = static_cast<double>(weights_a->Get(i)) -
                            static_cast<double>(weights_b->Get(i));
        total_diff += std::abs(diff);
    }

    return weight_count > 0 ? total_diff / static_cast<double>(weight_count) : 0.0;
}

[[nodiscard]] double NeatDistance(const evolution::genome::NEAT* neat_a,
                                  const evolution::genome::NEAT* neat_b,
                                  const ReproConfig& config) noexcept {
    if (!neat_a || !neat_b) {
        return neat_a == neat_b ? 0.0 : 1.0;
    }

    const auto* conns_a = neat_a->conns();
    const auto* conns_b = neat_b->conns();
    if (!conns_a || !conns_b) {
        return 1.0;
    }

    // Enabled genes as (innovation, weight), sorted, then merged: no per-comparison hash maps
    // (two fresh unordered_maps per call were 36% of a post-extinction profile, Codex C).
    thread_local std::vector<std::pair<std::uint32_t, float>> genes_a;
    thread_local std::vector<std::pair<std::uint32_t, float>> genes_b;
    const auto collect = [](const auto& conns, std::vector<std::pair<std::uint32_t, float>>& out) {
        out.clear();
        out.reserve(conns.size());
        for (const auto* conn : conns) {
            if (conn && conn->enabled()) out.emplace_back(conn->innovation(), conn->weight());
        }
        std::sort(out.begin(), out.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    };
    collect(*conns_a, genes_a);
    collect(*conns_b, genes_b);

    std::size_t excess = 0;
    std::size_t disjoint = 0;
    double weight_diff_sum = 0.0;
    std::size_t matching = 0;
    const std::uint32_t max_innov_a = genes_a.empty() ? 0 : genes_a.back().first;
    const std::uint32_t max_innov_b = genes_b.empty() ? 0 : genes_b.back().first;
    std::size_t ia = 0;
    std::size_t ib = 0;
    while (ia < genes_a.size() || ib < genes_b.size()) {
        if (ib == genes_b.size() || (ia < genes_a.size() && genes_a[ia].first < genes_b[ib].first)) {
            (genes_a[ia].first > max_innov_b ? excess : disjoint) += 1;
            ++ia;
        } else if (ia == genes_a.size() || genes_b[ib].first < genes_a[ia].first) {
            (genes_b[ib].first > max_innov_a ? excess : disjoint) += 1;
            ++ib;
        } else {
            weight_diff_sum += std::abs(static_cast<double>(genes_a[ia].second - genes_b[ib].second));
            ++matching;
            ++ia;
            ++ib;
        }
    }

    const double n = static_cast<double>(std::max(genes_a.size(), genes_b.size()));
    const double excess_term = config.neat_excess_weight * static_cast<double>(excess) / std::max(n, 1.0);
    const double disjoint_term = config.neat_disjoint_weight * static_cast<double>(disjoint) / std::max(n, 1.0);
    const double weight_term = matching > 0 ?
        config.neat_weight_diff_weight * (weight_diff_sum / static_cast<double>(matching)) : 0.0;

    return excess_term + disjoint_term + weight_term;
}

[[nodiscard]] double EvoRnnDistance(const evolution::genome::EvoRnn* rnn_a,
                                    const evolution::genome::EvoRnn* rnn_b) noexcept {
    if (!rnn_a || !rnn_b) {
        return rnn_a == rnn_b ? 0.0 : 1.0;
    }
    if (rnn_a->input_count() != rnn_b->input_count() ||
        rnn_a->output_count() != rnn_b->output_count() ||
        rnn_a->hidden_count() != rnn_b->hidden_count()) {
        return 1.0;
    }
    auto vec_distance = [](const auto* a_vec, const auto* b_vec) noexcept {
        if (a_vec == nullptr || b_vec == nullptr || a_vec->size() != b_vec->size()) {
            return 1.0;
        }
        if (a_vec->size() == 0) {
            return 0.0;
        }
        double total = 0.0;
        for (std::size_t i = 0; i < a_vec->size(); ++i) {
            total += std::abs(static_cast<double>(a_vec->Get(i)) -
                              static_cast<double>(b_vec->Get(i)));
        }
        return total / static_cast<double>(a_vec->size());
    };
    return (vec_distance(rnn_a->input_weights(), rnn_b->input_weights()) +
            vec_distance(rnn_a->recurrent_weights(), rnn_b->recurrent_weights()) +
            vec_distance(rnn_a->gate_input_weights(), rnn_b->gate_input_weights()) +
            vec_distance(rnn_a->gate_hidden_weights(), rnn_b->gate_hidden_weights()) +
            vec_distance(rnn_a->output_weights(), rnn_b->output_weights())) / 5.0;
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
    distance += config.neat_body_weight * body_dist;

    // Brain distance over the expressed brain: the module table when present (the top-level
    // brain is then an unexpressed founder copy that drifts), averaged per slot so the scale
    // matches a single brain. A kind mismatch or a missing slot costs 2.0.
    const auto brain_distance = [&](evolution::genome::BrainKind kind_a, evolution::genome::BrainKind kind_b,
                                    const evolution::genome::MLP* mlp_a, const evolution::genome::MLP* mlp_b,
                                    const evolution::genome::NEAT* neat_a, const evolution::genome::NEAT* neat_b,
                                    const evolution::genome::EvoRnn* rnn_a, const evolution::genome::EvoRnn* rnn_b,
                                    const evolution::genome::AffinityBrain* aff_a,
                                    const evolution::genome::AffinityBrain* aff_b) {
        if (kind_a != kind_b) {
            return 2.0;
        }
        switch (kind_a) {
            case evolution::genome::BrainKind::MLP: return MlpDistance(mlp_a, mlp_b) * 0.5;
            case evolution::genome::BrainKind::NEAT: return NeatDistance(neat_a, neat_b, config);
            case evolution::genome::BrainKind::Affinity:
                if (aff_a == nullptr || aff_b == nullptr) return 0.0;
                return affinity_brain_distance ? *affinity_brain_distance : AffinityBrainDistance(*aff_a, *aff_b);
            default: return EvoRnnDistance(rnn_a, rnn_b) * 0.8;
        }
    };
    const auto* modules_a = a.modules();
    const auto* modules_b = b.modules();
    if (modules_a != nullptr && modules_b != nullptr && modules_a->size() > 0 && modules_b->size() > 0) {
        const std::size_t slots = std::max(modules_a->size(), modules_b->size());
        double brain = 0.0;
        for (std::size_t i = 0; i < slots; ++i) {
            const auto* ma = i < modules_a->size() ? modules_a->Get(i) : nullptr;
            const auto* mb = i < modules_b->size() ? modules_b->Get(i) : nullptr;
            brain += ma == nullptr || mb == nullptr
                         ? 2.0
                         : brain_distance(ma->kind(), mb->kind(), ma->mlp(), mb->mlp(), ma->neat(), mb->neat(),
                                          ma->evornn(), mb->evornn(), nullptr, nullptr);
        }
        distance += brain / static_cast<double>(slots);
    } else {
        distance += brain_distance(a.brain_kind(), b.brain_kind(), a.mlp(), b.mlp(), a.neat(), b.neat(),
                                   a.evornn(), b.evornn(), a.affinity(), b.affinity());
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
