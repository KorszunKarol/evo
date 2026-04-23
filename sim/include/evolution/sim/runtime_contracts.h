#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <entt/entity/entity.hpp>

namespace evolution::sim {

class ISoilField {
public:
    virtual ~ISoilField() = default;
    [[nodiscard]] virtual double sample_nutrient(double x, double z) const noexcept = 0;
    virtual void consume_nutrient(double x, double z, double amount) noexcept = 0;
};

class IPlantIndex {
public:
    virtual ~IPlantIndex() = default;
    [[nodiscard]] virtual std::vector<entt::entity> query_radius(double x,
                                                                  double z,
                                                                  double radius) const = 0;
};

class IWorldTime {
public:
    virtual ~IWorldTime() = default;
    [[nodiscard]] virtual double fixed_dt() const noexcept = 0;
    [[nodiscard]] virtual double simulation_time() const noexcept = 0;
    [[nodiscard]] virtual std::size_t tick_count() const noexcept = 0;
};

}  // namespace evolution::sim
