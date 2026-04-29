#include "evolution/sim_api/command_queue.h"

#include <algorithm>

namespace evolution::sim_api {

std::uint64_t CommandQueue::push(ProductCommand command) {
    command.sequence = next_sequence_.fetch_add(1, std::memory_order_relaxed);
    {
        std::lock_guard lock(mutex_);
        pending_.push_back(command);
    }
    return command.sequence;
}

void CommandQueue::drain_into(std::vector<ProductCommand>& out) {
    std::lock_guard lock(mutex_);
    out.insert(out.end(), pending_.begin(), pending_.end());
    pending_.clear();
    std::stable_sort(out.begin(), out.end(), [](const ProductCommand& a, const ProductCommand& b) {
        if (a.target_tick != b.target_tick) {
            return a.target_tick < b.target_tick;
        }
        return a.sequence < b.sequence;
    });
}

}  // namespace evolution::sim_api
