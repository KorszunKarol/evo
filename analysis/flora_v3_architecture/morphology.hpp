#pragma once
#include "flora_v3.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace flora3 {
// Pure snapshot projection. Inputs are one committed plant, its current shape,
// and the moisture value at the anchor. Geometry and retinal queries share it.
inline PlantMorphologyV3 express(const Plant &p, const Footprint &f,
                                 double wetness) {
  PlantMorphologyV3 m{};
  if (!p.id)
    return m;
  const double l = (f.lma - 40) / 200.0, basal = p.g.basal / 255.0;
  const double wet = std::clamp(wetness, 0.0, 1.0);
  std::array<float, bands> area{};
  for (int b = 0; b < bands; ++b)
    area[std::min(b, f.top_band)] += float(p.leaf[b]) / f.lma;
  int bottom = 0;
  while (bottom < bands && !area[bottom])
    ++bottom;
  m.height = f.height;
  m.crown_radius = f.radius;
  m.browse_floor = bottom == bands ? 0 : levels[bottom];
  for (float a : area)
    m.leaf_area += a;
  m.stem_count = f.stems;
  if (f.stems) {
    constexpr double taper = 0.3;
    // Frustum volume with a dry structural density of 500 kg/m³.
    m.base_radius = std::sqrt(3 * 0.7 * p.wood /
                              (500000 * std::numbers::pi * f.height * f.stems *
                               (1 + taper + taper * taper)));
    m.tip_radius = taper * m.base_radius;
    m.stem_spread = f.stems == 1 ? 0 : std::min(f.radius, 0.20 * f.height);
  }
  m.lma = f.lma;
  m.basal_fraction = basal;
  m.dissection = (p.g.dissection / 255.0) * (1.0 - l);
  m.blade_aspect = 2 + 24 * l * l + (!p.wood ? 18 * basal * (1 - l) : 0);
  m.shade_disk_cells = f.disk;
  m.meristem_height = 0.025 + (1 - basal) * f.height;
  m.thorn_density = m.leaf_area > 0 ? p.thorn / m.leaf_area
                                    : 0; // foliage-associated prickle lots/m²
  if (p.flesh && p.embryo) {
    m.ripe_count = 1;
    m.fruit_radius = std::cbrt(
        3.0 * p.flesh / (4 * std::numbers::pi * 1000000)); // pulp volume proxy
    m.fruit_height = levels[f.top_band];
  }
  m.fruit_r = 0.73f;
  m.fruit_g = 0.12f;
  m.fruit_b = 0.035f;
  m.leaf_r = 0.095 - 0.035 * l;
  m.leaf_g = 0.23 - 0.10 * l;
  m.leaf_b = 0.065 - 0.020 * l;
  m.trans_r = 0.15 - 0.085 * l;
  m.trans_g = 0.24 - 0.135 * l;
  m.trans_b = 0.10 - 0.065 * l;
  m.bark_r = 0.16 - 0.05 * wet;
  m.bark_g = 0.105 - 0.03 * wet;
  m.bark_b = 0.065 - 0.018 * wet;
  // Ambient surface finish. This has no photosynthetic stock or energy credit.
  m.moss_fraction = p.wood ? 0.30 * wet * std::min(1.0, p.age / 100.0) : 0;
  m.moss_r = 0.066f;
  m.moss_g = 0.12f;
  m.moss_b = 0.045f;
  m.root_depth = 0.06 * std::sqrt(double(p.roots));
  m.leaf_0 = area[0];
  m.leaf_1 = area[1];
  m.leaf_2 = area[2];
  m.leaf_3 = area[3];
  m.leaf_4 = area[4];
  m.leaf_5 = area[5];
  m.leaf_6 = area[6];
  // Anchor is the centre of the home square, including when two bases coincide.
  m.anchor_dx = m.anchor_dz = 0;
  return m;
}
} // namespace flora3
