#pragma once

#include <cstddef>

namespace evolution::sim {

enum class FramePhase : std::size_t {
  Bootstrap = 0,
  WorldUpdate = 1,
  ResolveWorld = 2,
  CommitWorld = 3,
  RefreshDerivedState = 4,
  Decide = 5,
  ResolveEcology = 6,
  CommitEcology = 7,
  Physics = 8,
  RefreshPopulationState = 9,
  ResolvePopulationControl = 10,
  CommitPopulationControl = 11,
  Accounting = 12,
  Count = 13
};

}  // namespace evolution::sim
