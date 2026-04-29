#pragma once

#include <cstdint>
#include <vector>

#include <entt/entt.hpp>

namespace evolution::sim {

struct BrainWorkingSet {
    std::vector<entt::entity> entity;
    std::vector<std::uint32_t> input_offset;
    std::vector<std::uint32_t> output_offset;
    std::vector<double> inputs;
    std::vector<double> outputs;

    void clear_keep_capacity() {
        entity.clear();
        input_offset.clear();
        output_offset.clear();
        inputs.clear();
        outputs.clear();
    }
};

}  // namespace evolution::sim
