#include "evolution/sim/perception/vision_system.h"

#include "raw_optics_geometry.h"

namespace evolution::sim {

void VisionSystem::tick(SimulationContext &context) {
  sample_raw_optics(context, timing_.interval_ticks, timing_.bucket_salt,
                    2 * timing_.parallel_grain_size, timing_.parallel_grain_size);
}

} // namespace evolution::sim
