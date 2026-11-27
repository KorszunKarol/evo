#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <vector>

namespace flora3 {
using Q = std::int64_t;
using Key = std::uint64_t;
inline constexpr int bands = 7, max_radius = 4, slots = 2;
inline constexpr std::array<float, bands> levels{0.05f, 0.20f, 0.55f, 1.2f,
                                                 2.7f,  5.0f,  8.0f};
using Layers = std::array<int, bands>;

// Metres, m², g dry mass / m², and linear RGB. Lanes 35 through 41 are the
// actual leaf areas at levels[], so a renderer never has to invent a lower
// collar.
struct PlantMorphologyV3 {
  float height, crown_radius, browse_floor, leaf_area;
  float stem_count, base_radius, tip_radius, stem_spread;
  float lma, dissection, blade_aspect, basal_fraction;
  float shade_disk_cells, meristem_height, thorn_density, ripe_count;
  float fruit_radius, fruit_height, fruit_r, fruit_g;
  float leaf_r, leaf_g, leaf_b, fruit_b;
  float bark_r, bark_g, bark_b, moss_fraction;
  float moss_r, moss_g, moss_b, trans_r;
  float trans_g, trans_b, root_depth, leaf_0;
  float leaf_1, leaf_2, leaf_3, leaf_4;
  float leaf_5, leaf_6, anchor_dx, anchor_dz;
};
static_assert(std::is_trivial_v<PlantMorphologyV3> &&
              std::is_standard_layout_v<PlantMorphologyV3>);
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
static_assert(sizeof(PlantMorphologyV3) == 44 * sizeof(float) &&
              offsetof(PlantMorphologyV3, leaf_0) == 35 * sizeof(float));

// All loci in [0,255]. Zero-valued expressed wood and pulp are accessible
// from either side of their developmental thresholds through additive mutation.
struct Genome {
  std::uint8_t lma, cambium, branching, basal, dissection, pulp, prickle;
};
struct Plant {
  Key id{}, lineage{};
  Genome g{};
  Layers leaf{}, turnover_carry{};
  int wood{}, roots{}, thorn{}, reserve{}, embryo{}, flesh{}, ripe_age{}, age{},
      generation{};
  int root_carry{}, wood_carry{}, thorn_carry{}, damage{};
};
struct Cell {
  Q air_c{4000000}, mineral{1500000}, water{2000}, vapour{5000000};
  Q litter{}, animal{}, heat{};
  int rain{}, visits{}, elevation_mm{};
};
struct Footprint {
  int count{}, disk{}, stems{}, top_band{}, lma{};
  double height{}, radius{};
  Layers area{}; // total optical area in 1/1024 m²
};
struct Edge {
  int seat{}, ordinal{};
  Layers credit{};
};
struct Package {
  Key id{}, lineage{};
  Genome genome{};
  int destination{}, lots{}, generation{}, due{};
  bool carried{}, fleshed{};
};
struct Grid {
  int width{}, round{};
  Key seed{};
  std::vector<Cell> cells;
  std::vector<Plant> plants;
  std::vector<Footprint> shapes;
  std::vector<Package>
      packets; // fixed one in-flight packet per source seat in this assay
  std::vector<int> offsets, cursor, ground_light;
  std::vector<Edge>
      edges; // persistent receiver-major CSR, unique writer per receiver
  std::vector<Layers> photons;
};
} // namespace flora3
