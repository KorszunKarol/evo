#pragma once

#include <cstdint>
#include <vector>

namespace evolution::sim {

/// Per-cell canopy optics of one FloraV3 commit, projected from the published shadow CSR for the
/// viewer's canopy GI. Presentation only: it never feeds back into the simulation.
struct CanopyOptics {
    int width{0};
    int depth{0};
    double cell_m{1.0};
    std::uint64_t commit_tick{0};  ///< Completed-tick convention, as in WorldSnapshot.
    // Cell-major, seven bands per cell, from ground to crown.
    std::vector<float> band_lai;
    std::vector<float> band_lma_moment;  ///< Sum of LAI times (LMA - 40) / 200.
    std::vector<float> herb_area;        ///< Receiver LAI contributed by plants with zero stems.
};

}  // namespace evolution::sim
