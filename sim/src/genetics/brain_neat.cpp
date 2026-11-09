#include "evolution/sim/state_digest.h"
#include "evolution/genetics/brain_neat.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <queue>
#include <unordered_map>

namespace evolution::genetics {

void BrainNeat::append_state_digest(sim::StateDigestBuilder& digest) const {
    const auto& [nodes, output_indices, previous_values, scratch, inputs, outputs] = *this;
    digest.fields(output_indices, previous_values, inputs, outputs);
    // Values are overwritten at evaluate entry; its size controls initialization.
    digest.add(scratch.size());
    digest.add(nodes.size());
    for (const auto& node : nodes) {
        const auto& [type, activation, bias, incoming] = node;
        digest.fields(type, activation, bias, incoming.size());
        for (const auto& edge : incoming) {
            const auto& [source, weight, recurrent] = edge;
            digest.fields(source, weight, recurrent);
        }
    }
}


namespace {

constexpr double kSignalAbsClamp = 1.0e3;

[[nodiscard]] double sanitize_signal(double value) noexcept {
    if (!std::isfinite(value)) {
        return 0.0;
    }
    return std::clamp(value, -kSignalAbsClamp, kSignalAbsClamp);
}

double ActivationFunction(evolution::genome::Activation act, double value) noexcept {
    const double safe_value = sanitize_signal(value);
    switch (act) {
        case evolution::genome::Activation::Linear:
            return safe_value;
        case evolution::genome::Activation::Relu:
            return std::max(0.0, safe_value);
        case evolution::genome::Activation::Sigmoid:
            return 1.0 / (1.0 + std::exp(-std::clamp(safe_value, -60.0, 60.0)));
        case evolution::genome::Activation::Tanh:
        default:
            return std::tanh(safe_value);
    }
}

}  // namespace

BrainNeat::BrainNeat(const evolution::genome::NEAT& neat) {
    const auto* nodes = neat.nodes();
    const auto* conns = neat.conns();
    input_count_ = neat.input_count();
    output_count_ = neat.output_count();

    if (nodes == nullptr) {
        return;
    }

    const std::size_t count = nodes->size();
    std::vector<Node> genome_nodes(count);
    std::unordered_map<std::uint32_t, std::size_t> id_to_index;
    id_to_index.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto* node = nodes->Get(i);
        genome_nodes[i].type = node->type();
        genome_nodes[i].activation = node->act();
        genome_nodes[i].bias = static_cast<double>(node->bias());
        id_to_index[node->id()] = i;
    }

    // Edges into inputs are ignored (inputs are set from sensors), so every input is a source.
    std::vector<std::vector<std::size_t>> forward_targets(count);
    std::vector<std::uint32_t> indegree(count, 0);
    if (conns != nullptr) {
        for (std::size_t i = 0; i < conns->size(); ++i) {
            const auto* conn = conns->Get(i);
            if (!conn->enabled()) {
                continue;
            }
            const auto out_it = id_to_index.find(conn->out());
            const auto in_it = id_to_index.find(conn->in());
            if (out_it == id_to_index.end() || in_it == id_to_index.end() ||
                genome_nodes[out_it->second].type == evolution::genome::NodeType::Input) {
                continue;
            }
            genome_nodes[out_it->second].incoming.push_back(
                Edge{in_it->second, static_cast<double>(conn->weight()), conn->recurrent()});
            if (!conn->recurrent() && in_it->second != out_it->second) {
                forward_targets[in_it->second].push_back(out_it->second);
                ++indegree[out_it->second];
            }
        }
    }

    // Evaluation order: Kahn over feed-forward edges, ties broken by genome index, so inputs
    // keep their order and grown hidden nodes run before the nodes they feed. Nodes left on a
    // feed-forward cycle follow in genome order; any edge that still points backwards reads
    // the previous frame, exactly like a recurrent edge.
    std::vector<std::size_t> order;
    order.reserve(count);
    std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<>> ready;
    for (std::size_t i = 0; i < count; ++i) {
        if (indegree[i] == 0) {
            ready.push(i);
        }
    }
    std::vector<bool> placed(count, false);
    while (!ready.empty()) {
        const std::size_t i = ready.top();
        ready.pop();
        placed[i] = true;
        order.push_back(i);
        for (const std::size_t target : forward_targets[i]) {
            if (--indegree[target] == 0) {
                ready.push(target);
            }
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (!placed[i]) {
            order.push_back(i);
        }
    }

    std::vector<std::size_t> position(count);
    for (std::size_t p = 0; p < count; ++p) {
        position[order[p]] = p;
    }
    nodes_.resize(count);
    for (std::size_t p = 0; p < count; ++p) {
        Node node = std::move(genome_nodes[order[p]]);
        for (auto& edge : node.incoming) {
            edge.recurrent = edge.recurrent || position[edge.source_index] >= p;
            edge.source_index = position[edge.source_index];
        }
        nodes_[p] = std::move(node);
    }
    // Output k is the k-th Output node in genome order, whatever its evaluation position.
    for (std::size_t i = 0; i < count; ++i) {
        if (nodes->Get(i)->type() == evolution::genome::NodeType::Output) {
            output_indices_.push_back(position[i]);
        }
    }

    previous_values_.assign(nodes_.size(), 0.0);
    scratch_.assign(nodes_.size(), 0.0);
}

void BrainNeat::evaluate(std::span<const double> inputs, std::span<double> outputs) noexcept {
    if (outputs.size() != output_count_) {
        return;
    }

    if (nodes_.empty()) {
        std::fill(outputs.begin(), outputs.end(), 0.0);
        return;
    }

    scratch_.assign(scratch_.size(), 0.0);

    // Set inputs.
    std::size_t input_written = 0;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        if (nodes_[i].type == evolution::genome::NodeType::Input) {
            scratch_[i] = sanitize_signal((input_written < inputs.size()) ? inputs[input_written] : 0.0);
            ++input_written;
        }
    }

    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        const auto& node = nodes_[i];
        if (node.type == evolution::genome::NodeType::Input) {
            continue;
        }
        double sum = node.bias;
        for (const auto& edge : node.incoming) {
            const double source_value = sanitize_signal(edge.recurrent ? previous_values_[edge.source_index]
                                                                       : scratch_[edge.source_index]);
            const double safe_weight = sanitize_signal(edge.weight);
            sum = sanitize_signal(sum + source_value * safe_weight);
        }
        scratch_[i] = sanitize_signal(ActivationFunction(node.activation, sum));
    }

    std::size_t out_index = 0;
    for (const auto node_index : output_indices_) {
        if (out_index >= outputs.size()) {
            break;
        }
        outputs[out_index++] = sanitize_signal(scratch_[node_index]);
    }
    while (out_index < outputs.size()) {
        outputs[out_index++] = 0.0;
    }

    for (std::size_t i = 0; i < previous_values_.size(); ++i) {
        previous_values_[i] = sanitize_signal(scratch_[i]);
    }
}

void BrainNeat::reset_state() noexcept {
    std::fill(previous_values_.begin(), previous_values_.end(), 0.0);
    std::fill(scratch_.begin(), scratch_.end(), 0.0);
}

}  // namespace evolution::genetics

