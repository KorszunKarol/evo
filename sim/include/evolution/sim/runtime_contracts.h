#pragma once

#include <cstddef>

namespace evolution::sim {

class IWorldTime {
public:
    virtual ~IWorldTime() = default;
    [[nodiscard]] virtual double fixed_dt() const noexcept = 0;
    [[nodiscard]] virtual double simulation_time() const noexcept = 0;
    [[nodiscard]] virtual std::size_t tick_count() const noexcept = 0;
};

}  // namespace evolution::sim
