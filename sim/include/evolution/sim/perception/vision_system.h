#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "evolution/sim/math_types.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class VisionSystem final : public ISystem {
public:
  struct Timing {
    std::uint32_t interval_ticks{1};
    std::uint32_t bucket_salt{0xA11CEU};
    double max_snapshot_age_s{0.25};
    std::uint32_t parallel_min_entities{96};
    std::uint32_t parallel_grain_size{16};
  };

  VisionSystem() = default;
  explicit VisionSystem(Timing timing) noexcept : timing_(timing) {}

  void tick(SimulationContext &context) override;
  StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;

  [[nodiscard]] std::string_view name() const noexcept override {
    return name_;
  }

private:
  static constexpr std::string_view name_ = "vision";
  Timing timing_{};
  std::vector<double> patch_cover_{};  ///< canopy cover per patch, rebuilt each tick (scratch)
  std::vector<double> target_cover_{};  ///< cover per creature frame row under game trails (scratch)
};

} // namespace evolution::sim
