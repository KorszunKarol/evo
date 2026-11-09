#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

#include "evolution/sim_api/sim_command.h"

namespace evolution::sim_api {

struct ProductCommand {
    std::uint64_t sequence{0};
    std::uint64_t target_tick{0};
    SimCommand sim_command{};
};

class CommandQueue {
public:
    [[nodiscard]] std::uint64_t push(ProductCommand command);
    void drain_into(std::vector<ProductCommand>& out);

private:
    std::atomic<std::uint64_t> next_sequence_{1};
    std::mutex mutex_{};
    std::vector<ProductCommand> pending_{};
};

}  // namespace evolution::sim_api
