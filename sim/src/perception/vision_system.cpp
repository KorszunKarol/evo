#include "raw_optics_geometry.h"

#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/biomechanics_v2.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"

#include <algorithm>
#include <cstring>
#include "evolution/sim/environment/plant_genetics.h"
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>
#include <unordered_map>

#include "evolution/sim/environment/compaction_grid.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/ecology.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/flora_v3.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/environment/plant_spatial_query.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/hot/creature_frame_query.h"
#include "evolution/sim/hot/plant_frame_query.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/temporal_bucketer.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

namespace {

constexpr double kPi = 3.14159265358979323846;

[[nodiscard]] double clamp01(double v) noexcept {
  return std::clamp(v, 0.0, 1.0);
}

[[nodiscard]] double hit_type_norm(VisionHitType type) noexcept {
  constexpr double denom = static_cast<double>(VisionHitType::Terrain);
  if (denom <= 0.0) {
    return 0.0;
  }
  return static_cast<double>(type) / denom;
}

[[nodiscard]] double wrap_angle(double angle) noexcept {
  while (angle > kPi) {
    angle -= 2.0 * kPi;
  }
  while (angle < -kPi) {
    angle += 2.0 * kPi;
  }
  return angle;
}

[[nodiscard]] double relative_bearing(const Vec3 &direction,
                                      double heading_angle) noexcept {
  const double len_sq = direction.x * direction.x + direction.z * direction.z;
  if (len_sq <= 1e-9) {
    return 0.0;
  }
  return std::clamp(
      wrap_angle(std::atan2(direction.z, direction.x) - heading_angle) / kPi,
      -1.0, 1.0);
}

bool try_set_hit(VisionRaySample &sample, VisionHitType hit_type,
                 double distance, double max_range, double energy_fraction) {
  if (distance < 0.0 || distance > max_range) {
    return false;
  }
  const double normalized_distance = distance / std::max(1e-6, max_range);
  if (normalized_distance >= sample.distance_normalized) {
    return false;
  }
  sample.distance_normalized = clamp01(normalized_distance);
  sample.hit_type = hit_type;
  sample.hit_energy_fraction = clamp01(energy_fraction);
  return true;
}

template <typename ApplyHit>
void apply_directional_hit_relative(double relative_angle, double fov_radians,
                                    double start_angle, double step_angle,
                                    double ray_half_width,
                                    std::size_t ray_count,
                                    ApplyHit &&apply_hit) {
  const double half_fov = 0.5 * fov_radians;
  if (relative_angle < start_angle - ray_half_width ||
      relative_angle >
          start_angle +
              step_angle *
                  static_cast<double>(std::max<std::size_t>(ray_count, 1) - 1) +
              ray_half_width) {
    return;
  }

  if (ray_count <= 1 || step_angle <= 1e-9) {
    if (std::abs(relative_angle) <= half_fov + ray_half_width) {
      apply_hit(0);
    }
    return;
  }

  const double real_index = (relative_angle - start_angle) / step_angle;
  const int min_index =
      std::max(0, static_cast<int>(std::floor(real_index - 0.6)));
  const int max_index = std::min(static_cast<int>(ray_count) - 1,
                                 static_cast<int>(std::ceil(real_index + 0.6)));
  for (int idx = min_index; idx <= max_index; ++idx) {
    const double ray_angle =
        start_angle + static_cast<double>(idx) * step_angle;
    if (std::abs(relative_angle - ray_angle) <= ray_half_width + 1e-9) {
      apply_hit(static_cast<std::size_t>(idx));
    }
  }
}

[[nodiscard]] double
relative_angle_from_unit_direction(const Vec3 &heading_forward, double dir_x,
                                   double dir_z) noexcept {
  const double cross = heading_forward.x * dir_z - heading_forward.z * dir_x;
  const double dot = heading_forward.x * dir_x + heading_forward.z * dir_z;
  return std::atan2(cross, dot);
}

struct VisionWorkItem {
  entt::entity entity{entt::null};
  TransformComponent transform{};
  VisionComponent vision{};
  HeadingComponent heading{};
  bool has_kinematics{false};
  Vec3 linear_velocity{0.0, 0.0, 0.0};
  bool has_debug_result{false};
  std::optional<EcologicalTraitComponent> ecology{};
  std::optional<DietComponent> diet{};
  std::optional<ContactSenseComponent> contact{};
  std::optional<ThreatComponent> threat{};
  double feeding_reach{1.5};
  double vertical_reach{1.0};
  std::optional<PursuitComponent> pursuit{};
  std::optional<TransformComponent> pursuit_transform{};
  std::optional<double> pursuit_engage_distance{};  ///< set whenever the observer can pursue
};

struct VisionWorkResult {
  entt::entity entity{entt::null};
  HeadingComponent heading{};
  PerceptionSnapshot snapshot{};
  bool has_debug_result{false};
  bool record_memory_sample{false};
};

[[nodiscard]] VisionWorkResult compute_vision_item(
    entt::registry &registry, const VisionWorkItem &item,
    const PlantSpatialIndex *plant_index, const PlantFrameTable *plant_table,
    const flora_v3::World *flora3,
    const CreatureSpatialIndex *creature_index, const Terrain *terrain,
    const WaterMap *water_map, const PlantSpeciesRegistry *species_registry,
    const EcologicalMemoryField *ecological_memory,
    const EcoPatchGrid *patch_grid, const CreatureFrameTable *frame_table,
    std::size_t frame_row, bool enable_food_payoff_sensors, bool plant_defences,
    std::size_t tick_count, bool ray_prey_sense, bool ray_mate_cue, bool ray_food_sense,
    bool juveniles_are_prey, const std::vector<double> *patch_cover,
    const std::vector<double> *target_cover) {
  const auto entity = item.entity;
  const auto &transform = item.transform;
  const auto &vision = item.vision;
  // Perceive along the body's heading, which the motor system owns (turn commands rotate
  // it). Vision used to replace it with the velocity direction and write that back, undoing
  // steering whenever velocity lagged heading (slow, turning or strafing bodies).
  const auto heading = item.heading;

  VisionWorkResult result{
      .entity = entity,
      .heading = heading,
      .snapshot = {},
      .has_debug_result = item.has_debug_result,
      .record_memory_sample = false,
  };
  auto &snap = result.snapshot;

  const std::uint32_t ray_count_u32 =
      std::clamp<std::uint32_t>(vision.num_rays, 1, 64);
  const std::size_t ray_count = static_cast<std::size_t>(ray_count_u32);
  const double max_range = std::max(0.1, vision.max_range);
  const double fov_radians =
      std::clamp(vision.fov_degrees, 5.0, 360.0) * (kPi / 180.0);
  const double step_angle =
      (ray_count > 1) ? (fov_radians / static_cast<double>(ray_count - 1))
                      : 0.0;
  const double start_angle = -0.5 * fov_radians;
  const double ray_half_width =
      (ray_count > 1) ? (step_angle * 0.6) : (fov_radians * 0.5);
  const double heading_angle = std::atan2(heading.forward.z, heading.forward.x);
  const double hit_coverage_angle = 0.5 * fov_radians + ray_half_width;
  const double hit_coverage_cos =
      hit_coverage_angle < kPi ? std::cos(hit_coverage_angle) : -1.0;

  snap.heading_forward = heading.forward;
  snap.active_ray_count = static_cast<std::uint32_t>(ray_count);
  snap.vision_rays.fill(VisionRaySample{});
  std::fill(snap.vision_buffer.begin(),
            snap.vision_buffer.begin() + ray_count * 3, 0.0);
  snap.nearest_easy_food_dist_norm = 1.0;
  snap.nearest_easy_food_bearing_rel = 0.0;
  snap.nearest_high_energy_food_dist_norm = 1.0;
  snap.nearest_high_energy_food_bearing_rel = 0.0;
  snap.nearest_toxic_food_dist_norm = 1.0;
  snap.nearest_toxic_food_bearing_rel = 0.0;
  snap.local_food_toxicity_mean = 0.0;
  snap.local_food_hardness_mean = 0.0;
  snap.local_food_energy_mean = 0.0;
  snap.local_competition_pressure = 0.0;
  snap.food_payoff_bearing_rel = 0.0;
  snap.food_payoff_strength = 0.0;
  snap.nearest_positive_food_dist_norm = 1.0;
  snap.positive_food_confidence = 0.0;
  snap.reachable_food_bearing_rel = 0.0;
  snap.reachable_food_strength = 0.0;
  snap.reachable_food_dist_norm = 1.0;
  snap.reachable_food_confidence = 0.0;
  snap.distant_food_bearing_rel = 0.0;
  snap.distant_food_dist_norm = 1.0;
  snap.memory_local_traffic = 0.0;
  snap.memory_local_grazing = 0.0;
  snap.memory_local_danger = 0.0;
  snap.memory_local_corpse_nutrients = 0.0;
  snap.memory_grazing_contrast = 0.0;
  snap.memory_danger_contrast = 0.0;
  snap.memory_corpse_nutrients_contrast = 0.0;
  snap.memory_danger_gradient_magnitude = 0.0;
  snap.memory_corpse_nutrients_gradient_magnitude = 0.0;
  snap.memory_nearest_grazing_bearing_rel = 0.0;
  snap.memory_nearest_grazing_dist_norm = 1.0;
  snap.memory_nearest_danger_bearing_rel = 0.0;
  snap.memory_nearest_danger_dist_norm = 1.0;
  snap.memory_nearest_corpse_bearing_rel = 0.0;
  snap.memory_nearest_corpse_dist_norm = 1.0;
  snap.local_water_zone_norm = 1.0;
  snap.local_water_depth_norm = 0.0;
  snap.shore_distance_norm = 1.0;
  snap.water_availability_norm = 0.0;
  snap.nearest_drinkable_water_bearing_rel = 0.0;
  snap.nearest_drinkable_water_dist_norm = 1.0;
  snap.nearest_drinkable_water_confidence = 0.0;
  snap.nearest_shoreline_bearing_rel = 0.0;
  snap.nearest_shoreline_dist_norm = 1.0;
  snap.water_gradient_bearing_rel = 0.0;
  snap.water_gradient_magnitude = 0.0;
  snap.terrain_slope_bearing_rel = 0.0;
  snap.terrain_slope_magnitude = 0.0;

  if (water_map != nullptr) {
    const WaterZone zone = classify_water_zone(*water_map, transform.position.x,
                                               transform.position.z);
    const double shore_distance =
        water_map->shore_distance(transform.position.x, transform.position.z);
    snap.local_water_zone_norm = static_cast<double>(zone) / 2.0;
    snap.local_water_depth_norm = clamp01(
        water_map->depth(transform.position.x, transform.position.z) / 2.5);
    snap.shore_distance_norm =
        clamp01(shore_distance / std::max(0.1, max_range));
    snap.water_availability_norm =
        zone == WaterZone::Aquatic || zone == WaterZone::Shoreline
            ? 1.0
            : 1.0 - snap.shore_distance_norm;

    const double sample_step = std::max(0.5, max_range * 0.08);
    const double dx =
        water_map->shore_distance(transform.position.x + sample_step,
                                  transform.position.z) -
        water_map->shore_distance(transform.position.x - sample_step,
                                  transform.position.z);
    const double dz =
        water_map->shore_distance(transform.position.x,
                                  transform.position.z + sample_step) -
        water_map->shore_distance(transform.position.x,
                                  transform.position.z - sample_step);
    Vec3 toward_water{-dx, 0.0, -dz};
    if (toward_water.x * toward_water.x + toward_water.z * toward_water.z <=
            1e-9 &&
        (zone == WaterZone::Aquatic || zone == WaterZone::Shoreline ||
         shore_distance <= 2.0)) {
      toward_water = heading.forward;
    }
    snap.water_gradient_bearing_rel =
        relative_bearing(toward_water, heading_angle);
    snap.water_gradient_magnitude =
        clamp01(std::sqrt(dx * dx + dz * dz) / (2.0 * sample_step));
    const bool locally_drinkable = zone == WaterZone::Aquatic ||
                                   zone == WaterZone::Shoreline ||
                                   shore_distance <= 2.0;
    snap.nearest_drinkable_water_dist_norm =
        locally_drinkable ? 0.0 : snap.shore_distance_norm;
    snap.nearest_drinkable_water_bearing_rel = snap.water_gradient_bearing_rel;
    snap.nearest_drinkable_water_confidence =
        locally_drinkable
            ? 1.0
            : clamp01(1.0 - snap.nearest_drinkable_water_dist_norm);
    snap.nearest_shoreline_dist_norm = snap.shore_distance_norm;
    snap.nearest_shoreline_bearing_rel = snap.water_gradient_bearing_rel;
  }
  if (terrain != nullptr) {
    const double sample_step = std::max(0.5, max_range * 0.08);
    const double hx = terrain->height(transform.position.x + sample_step,
                                      transform.position.z) -
                      terrain->height(transform.position.x - sample_step,
                                      transform.position.z);
    const double hz = terrain->height(transform.position.x,
                                      transform.position.z + sample_step) -
                      terrain->height(transform.position.x,
                                      transform.position.z - sample_step);
    const Vec3 uphill{hx, 0.0, hz};
    snap.terrain_slope_bearing_rel = relative_bearing(uphill, heading_angle);
    snap.terrain_slope_magnitude =
        clamp01(std::sqrt(hx * hx + hz * hz) / (2.0 * sample_step));
  }

  // Canopy cover of the patch holding a point; null patch_cover means the stealth switch is off.
  const auto cover_at = [&](const Vec3 &point) {
    const EcoPatchId id = patch_grid->patch_at(point);
    return id < patch_cover->size() ? (*patch_cover)[id] : 0.0;
  };
  std::array<Vec3, 64> ray_dirs{};
  if (terrain != nullptr || patch_cover != nullptr) {
    const double step_cos = std::cos(step_angle);
    const double step_sin = std::sin(step_angle);
    double rel_cos = std::cos(start_angle);
    double rel_sin = std::sin(start_angle);
    for (std::size_t i = 0; i < ray_count; ++i) {
      ray_dirs[i] = Vec3{
          heading.forward.x * rel_cos - heading.forward.z * rel_sin,
          0.0,
          heading.forward.x * rel_sin + heading.forward.z * rel_cos,
      };
      const double next_cos = rel_cos * step_cos - rel_sin * step_sin;
      rel_sin = rel_sin * step_cos + rel_cos * step_sin;
      rel_cos = next_cos;
    }
  }
  if (terrain != nullptr) {
    const Vec3 eye{
        transform.position.x,
        transform.position.y + vision.eye_height_offset,
        transform.position.z,
    };

    constexpr int kSteps = 4;
    for (std::size_t i = 0; i < ray_count; ++i) {
      for (int step = 1; step <= kSteps; ++step) {
        const double dist = (max_range * static_cast<double>(step)) /
                            static_cast<double>(kSteps);
        const Vec3 sample_pos = eye + ray_dirs[i] * dist;
        const double ground = terrain->height(sample_pos.x, sample_pos.z);
        if (sample_pos.y <= ground + 0.05) {
          try_set_hit(snap.vision_rays[i], VisionHitType::Terrain, dist,
                      max_range, 0.0);
          break;
        }
      }
    }
  }

  if (plant_index != nullptr || flora3 != nullptr) {
    const auto *ecology = item.ecology ? &*item.ecology : nullptr;
    // compute_access_score depends only on (observer, species): one evaluation per species.
    std::array<double, 256> access_by_species;
    std::array<bool, 256> access_known{};
    double toxicity_sum = 0.0;
    double hardness_sum = 0.0;
    double energy_sum = 0.0;
    double weight_sum = 0.0;
    double payoff_x = 0.0;
    double payoff_z = 0.0;
    double reachable_x = 0.0;
    double reachable_z = 0.0;
    double best_positive_payoff = 0.0;
    double best_reachable_payoff = 0.0;
    const double feeding_reach = item.feeding_reach;
    // Keep payoff contributions separately rounded before accumulation. The
    // volatile products below prevent contraction from changing with inlining.
    auto process_plant = [&](const PlantQueryState& plant_state,
                             const PlantSpeciesTraits* own_traits,
                             const Vec3& plant_position, double distance_sq) {
          const auto *plant = &plant_state;
          if (!plant->alive || plant->energy <= 1e-9) return;
          const Vec3 to_target = plant_position - transform.position;
          const double distance = std::sqrt(std::max(0.0, distance_sq));
          const double energy_fraction =
              plant->energy / std::max(1.0, plant->max_energy);
          double dir_x = heading.forward.x;
          double dir_z = heading.forward.z;
          double heading_dot = 1.0;
          if (distance > 1e-9) {
            const double inv_distance = 1.0 / distance;
            dir_x = to_target.x * inv_distance;
            dir_z = to_target.z * inv_distance;
            heading_dot = heading.forward.x * dir_x + heading.forward.z * dir_z;
          }
          double relative_angle = 0.0;
          bool relative_angle_ready = false;
          auto get_relative_angle = [&]() {
            if (!relative_angle_ready) {
              relative_angle = relative_angle_from_unit_direction(
                  heading.forward, dir_x, dir_z);
              relative_angle_ready = true;
            }
            return relative_angle;
          };
          // Ray food sense: a plant's traits are known only if it is in view or within reach (taste).
          const bool food_known = !ray_food_sense ||
              hit_coverage_angle >= kPi || heading_dot >= hit_coverage_cos ||
              distance <= feeding_reach + plant->radius;
          if (species_registry != nullptr && food_known) {
            const auto &species = species_registry->get(plant->species_id);
            // The plant's own tissue (or its form's template); ripe fruit is what an eater
            // sees and gets first. The access cache is keyed by species, so it only serves
            // plants still carrying their template's traits.
            const bool has_fruit = plant->fruit_energy > 1e-9;
            const PlantSpeciesTraits *traits_ptr = own_traits != nullptr ? own_traits : &species.traits;
            PlantSpeciesTraits fruit;
            if (has_fruit) {
              fruit = fruit_traits(*traits_ptr);
              traits_ptr = &fruit;
            }
            PlantSpeciesTraits undefended;
            if (!plant_defences) {  // Control: herbivores ignore defences everywhere.
              undefended = without_plant_defences(*traits_ptr);
              traits_ptr = &undefended;
            }
            const auto &traits = *traits_ptr;
            // own_traits is null for plants matching their form (frame table), so founders
            // share the per-species access cache.
            const bool template_traits = !has_fruit && own_traits == nullptr;
            const double distance_norm = clamp01(distance / max_range);
            const double spatial_weight = 1.0 / (1.0 + distance);
            toxicity_sum += traits.toxicity * spatial_weight;
            hardness_sum += traits.hardness * spatial_weight;
            energy_sum +=
                traits.energy_density * energy_fraction * spatial_weight;
            weight_sum += spatial_weight;
            double access = 0.5;
            if (ecology != nullptr) {
              if (!template_traits) {
                access = compute_access_score(*ecology, traits);
              } else {
                if (!access_known[plant->species_id]) {
                  access_by_species[plant->species_id] = compute_access_score(*ecology, traits);
                  access_known[plant->species_id] = true;
                }
                access = access_by_species[plant->species_id];
              }
            }
            const double easy_score = access * traits.digestibility;
            if (easy_score > 0.68 &&
                distance_norm < snap.nearest_easy_food_dist_norm) {
              snap.nearest_easy_food_dist_norm = distance_norm;
              snap.nearest_easy_food_bearing_rel =
                  std::clamp(get_relative_angle() / kPi, -1.0, 1.0);
            }
            const double high_energy_score = traits.energy_density * access;
            if (high_energy_score > 0.95 &&
                distance_norm < snap.nearest_high_energy_food_dist_norm) {
              snap.nearest_high_energy_food_dist_norm = distance_norm;
              snap.nearest_high_energy_food_bearing_rel =
                  std::clamp(get_relative_angle() / kPi, -1.0, 1.0);
            }
            if (traits.toxicity > 0.35 &&
                distance_norm < snap.nearest_toxic_food_dist_norm) {
              snap.nearest_toxic_food_dist_norm = distance_norm;
              snap.nearest_toxic_food_bearing_rel =
                  std::clamp(get_relative_angle() / kPi, -1.0, 1.0);
            }
            if (enable_food_payoff_sensors && plant->energy > 1e-6) {
              // Explicitly retain the established defense-cost contraction order.
              const double defense_penalty =
                  std::fma(0.20, traits.thorn_damage,
                           std::fma(0.45, traits.toxicity, 0.30 * traits.hardness));
              const double net_food_value =
                  std::fma(energy_fraction * traits.energy_density * access,
                           traits.digestibility, -defense_penalty);
              if (net_food_value > 0.0) {
                const double distance_weight = 1.0 / (1.0 + distance);
                const double payoff = net_food_value * distance_weight;
                const volatile double payoff_x_product = dir_x * payoff;
                payoff_x += payoff_x_product;
                const volatile double payoff_z_product = dir_z * payoff;
                payoff_z += payoff_z_product;
                if (payoff > best_positive_payoff) {
                  best_positive_payoff = payoff;
                }
                if (distance_norm < snap.nearest_positive_food_dist_norm) {
                  snap.nearest_positive_food_dist_norm = distance_norm;
                }
                if (distance <= feeding_reach + plant->radius) {
                  const volatile double reachable_x_product = dir_x * payoff;
                  reachable_x += reachable_x_product;
                  const volatile double reachable_z_product = dir_z * payoff;
                  reachable_z += reachable_z_product;
                  best_reachable_payoff = std::max(best_reachable_payoff, payoff);
                  if (distance_norm < snap.reachable_food_dist_norm) {
                    snap.reachable_food_dist_norm = distance_norm;
                  }
                }
              }
            }
          } else if (species_registry == nullptr && food_known &&
                     enable_food_payoff_sensors && plant->energy > 1e-6) {
            const double distance_norm = clamp01(distance / max_range);
            const double payoff =
                energy_fraction / (1.0 + std::max(0.0, distance - plant->radius));
            const volatile double payoff_x_product = dir_x * payoff;
            payoff_x += payoff_x_product;
            const volatile double payoff_z_product = dir_z * payoff;
            payoff_z += payoff_z_product;
            best_positive_payoff = std::max(best_positive_payoff, payoff);
            if (distance_norm < snap.nearest_positive_food_dist_norm) {
              snap.nearest_positive_food_dist_norm = distance_norm;
            }
            if (distance <= feeding_reach + plant->radius) {
              const volatile double reachable_x_product = dir_x * payoff;
              reachable_x += reachable_x_product;
              const volatile double reachable_z_product = dir_z * payoff;
              reachable_z += reachable_z_product;
              best_reachable_payoff = std::max(best_reachable_payoff, payoff);
              if (distance_norm < snap.reachable_food_dist_norm) {
                snap.reachable_food_dist_norm = distance_norm;
              }
            }
          }
          if (hit_coverage_angle >= kPi || heading_dot >= hit_coverage_cos) {
            apply_directional_hit_relative(
                get_relative_angle(), fov_radians, start_angle, step_angle,
                ray_half_width, ray_count, [&](std::size_t i) {
                  try_set_hit(snap.vision_rays[i], VisionHitType::Plant,
                              std::max(0.0, distance - plant->radius),
                              max_range, energy_fraction);
                });
          }
        };
    if (flora3 != nullptr && flora3->width > 0 && flora3->depth > 0) {
      const double cell_m = std::max(0.1, flora3->cell_m);
      const double query_limit = max_range + static_cast<double>(flora_v3::kMaxRadius);
      const double query_limit_sq = query_limit * query_limit;
      const int radius_cells = static_cast<int>(std::ceil(query_limit / cell_m));
      const int cx = static_cast<int>(std::floor(transform.position.x / cell_m));
      const int cz = static_cast<int>(std::floor(transform.position.z / cell_m));
      const int x0 = std::max(0, cx - radius_cells);
      const int x1 = std::min(flora3->width - 1, cx + radius_cells);
      const int z0 = std::max(0, cz - radius_cells);
      const int z1 = std::min(flora3->depth - 1, cz + radius_cells);
      const double v_reach = item.vertical_reach;
      for (int z = z0; z <= z1; ++z) {
        const double cell_dz = (static_cast<double>(z) + 0.5) * cell_m - transform.position.z;
        const double cell_dz_sq = cell_dz * cell_dz;
        if (cell_dz_sq > (query_limit + cell_m) * (query_limit + cell_m)) continue;
        for (int x = x0; x <= x1; ++x) {
          const double cell_dx = (static_cast<double>(x) + 0.5) * cell_m - transform.position.x;
          if (cell_dx * cell_dx + cell_dz_sq > (query_limit + cell_m) * (query_limit + cell_m)) continue;
          const int cell_idx = z * flora3->width + x;
          for (int slot = 0; slot < flora_v3::kSlots; ++slot) {
            const int seat = flora_v3::kSlots * cell_idx + slot;
            const auto &plant = flora3->plants[seat];
            if (plant.id != 0) {
              const double px = flora3->anchor_x(seat);
              const double pz = flora3->anchor_z(seat);
              const double dx = px - transform.position.x;
              const double dz = pz - transform.position.z;
              const double dist_sq = dx * dx + dz * dz;
              if (dist_sq <= query_limit_sq) {
                const auto &shape = flora3->morphology[seat];
                const bool leaves = shape.leaf_area > 0.0F && static_cast<double>(shape.browse_floor) <= v_reach;
                const bool fruit = shape.ripe_count > 0.0F && static_cast<double>(shape.fruit_height) <= v_reach;
                if (leaves || fruit) {
                  const double radius = std::max(0.15, static_cast<double>(shape.crown_radius));
                  const double reach_limit = max_range + radius;
                  if (dist_sq <= reach_limit * reach_limit) {
                    const int leaf_count = flora_v3::leaf_lots(plant);
                    const int edible = fruit ? std::max(1, plant.flesh) : std::max(1, leaf_count);
                    const double energy_frac = std::clamp(static_cast<double>(edible) / 32.0, 0.20, 1.0);
                    PlantSpeciesTraits v3_traits{};
                    if (fruit) {
                      v3_traits.energy_density = 1.40;
                      v3_traits.digestibility = 0.94;
                      v3_traits.hardness = 0.04;
                      v3_traits.thorn_damage = 0.0;
                      v3_traits.toxicity = 0.0;
                    } else {
                      const double x_lma = static_cast<double>(plant.g.lma) / 255.0;
                      const double d_thorn = std::clamp(
                          static_cast<double>(plant.thorn) / std::max(1.0, static_cast<double>(leaf_count)),
                          0.0, 1.0);
                      v3_traits.energy_density = 1.05 - 0.25 * x_lma;
                      v3_traits.digestibility = 0.88 - 0.35 * x_lma;
                      v3_traits.hardness = 0.08 + 0.72 * x_lma;
                      v3_traits.thorn_damage = 0.65 * d_thorn;
                      v3_traits.toxicity = 0.0;
                    }
                    process_plant(PlantQueryState{radius, energy_frac * 100.0, 100.0, 0, true,
                                                 fruit ? static_cast<double>(plant.flesh) : 0.0},
                                  &v3_traits, Vec3{px, transform.position.y, pz}, dist_sq);
                  }
                }
              }
            }
            const auto &pack = flora3->packets[seat];
            if (pack.pulp > 0 && pack.due != flora_v3::kInGut && v_reach >= flora_v3::kLevels[0]) {
              const int landing = pack.destination * flora_v3::kSlots;
              const double px = flora3->anchor_x(landing);
              const double pz = flora3->anchor_z(landing);
              const double dx = px - transform.position.x;
              const double dz = pz - transform.position.z;
              const double dist_sq = dx * dx + dz * dz;
              if (dist_sq <= (max_range + 0.5) * (max_range + 0.5)) {
                const double energy_frac = std::clamp(static_cast<double>(pack.pulp) / 16.0, 0.35, 1.0);
                PlantSpeciesTraits fallen_traits{};
                fallen_traits.energy_density = 1.40;
                fallen_traits.digestibility = 0.94;
                fallen_traits.hardness = 0.04;
                fallen_traits.thorn_damage = 0.0;
                fallen_traits.toxicity = 0.0;
                process_plant(PlantQueryState{0.35, energy_frac * 100.0, 100.0, 0, true,
                                             static_cast<double>(pack.pulp)},
                              &fallen_traits, Vec3{px, transform.position.y, pz}, dist_sq);
              }
            }
          }
        }
      }
    } else if (plant_table != nullptr && !plant_table->spatial_offsets.empty()) {
      for_each_frame_plant_in_radius(*plant_table, transform.position, max_range,
          [&](std::size_t row, double distance_sq) {
            process_plant(plant_table->query_state[row],
                          plant_table->has_traits[row] != 0U ? &plant_table->traits[row] : nullptr,
                          plant_table->query_position[row], distance_sq);
          });
    } else {
      plant_index->for_each_in_radius(registry, transform.position, max_range,
          [&](entt::entity plant_entity, double distance_sq) {
            const auto *plant = registry.try_get<PlantComponent>(plant_entity);
            const auto *position = registry.try_get<TransformComponent>(plant_entity);
            if (plant == nullptr || position == nullptr) return;
            const auto *own = registry.try_get<PlantTraitsComponent>(plant_entity);
            process_plant(PlantQueryState{plant->radius, plant->energy, plant->max_energy,
                                         plant->species_id, plant->alive,
                                         own != nullptr ? own->fruit_energy : 0.0},
                          own != nullptr && !own->matches_form ? &own->ecology : nullptr,
                          position->position, distance_sq);
          });
    }
    if (weight_sum > 1e-9) {
      snap.local_food_toxicity_mean =
          std::clamp(toxicity_sum / weight_sum / 1.5, 0.0, 1.0);
      snap.local_food_hardness_mean =
          std::clamp(hardness_sum / weight_sum / 1.5, 0.0, 1.0);
      snap.local_food_energy_mean =
          std::clamp(energy_sum / weight_sum / 1.6, 0.0, 1.0);
    }
    if (enable_food_payoff_sensors) {
      const double payoff_len_sq = payoff_x * payoff_x + payoff_z * payoff_z;
      if (payoff_len_sq > 1e-12) {
        snap.food_payoff_bearing_rel =
            relative_bearing(Vec3{payoff_x, 0.0, payoff_z}, heading_angle);
        snap.food_payoff_strength =
            clamp01(std::sqrt(payoff_len_sq) * std::max(1.0, max_range) * 0.35);
        snap.positive_food_confidence = clamp01(
            0.65 * snap.food_payoff_strength +
            0.35 * (1.0 - snap.nearest_positive_food_dist_norm));
      } else {
        snap.nearest_positive_food_dist_norm = 1.0;
      }
      const double reachable_len_sq =
          reachable_x * reachable_x + reachable_z * reachable_z;
      if (reachable_len_sq > 1e-12) {
        snap.reachable_food_bearing_rel =
            relative_bearing(Vec3{reachable_x, 0.0, reachable_z}, heading_angle);
        snap.reachable_food_strength = clamp01(
            std::sqrt(reachable_len_sq) * std::max(1.0, max_range) * 0.55);
        snap.reachable_food_confidence = clamp01(
            0.70 * snap.reachable_food_strength +
            0.30 * (1.0 - snap.reachable_food_dist_norm));
      } else {
        snap.reachable_food_dist_norm = 1.0;
      }
    }
  }

  const auto *observer_diet = item.diet ? &*item.diet : nullptr;
  if (observer_diet != nullptr && observer_diet->type == DietType::Herbivore) {
    if (snap.positive_food_confidence > 0.0) {
      snap.distant_food_bearing_rel = snap.food_payoff_bearing_rel;
      snap.distant_food_dist_norm = 1.0 - snap.positive_food_confidence;
    } else if (patch_grid != nullptr && patch_grid->enabled() && !ray_food_sense) {
      const PatchFoodGradientSignal field =
          patch_grid->food_field_gradient(transform.position);
      if (field.strength > 0.0) {
        snap.distant_food_bearing_rel =
            relative_bearing(field.direction, heading_angle);
        snap.distant_food_dist_norm = 1.0 - field.strength;
      }
    }
  }

  if (creature_index != nullptr) {
    const auto *ecology = item.ecology ? &*item.ecology : nullptr;
    constexpr double sigma_trait = 0.75;
    constexpr double sigma_space = 8.0;
    constexpr double inv_two_trait_sq = 1.0 / (2.0 * sigma_trait * sigma_trait);
    constexpr double inv_two_space_sq = 1.0 / (2.0 * sigma_space * sigma_space);
    constexpr double competition_radius = sigma_space * 2.5;
    constexpr double competition_radius_sq =
        competition_radius * competition_radius;
    const bool compute_competition = ecology != nullptr;
    const double max_range_sq = max_range * max_range;
    // Courtship signaling is independent of the coarse vegetation field. Keep
    // the established social range while food perception uses its own owner.
    constexpr double kMateSignalRange = 128.0;
    const double mate_signal_range =
        std::max(std::clamp(max_range * 4.0, 24.0, 64.0), kMateSignalRange);
    const double creature_query_radius =
        std::max(mate_signal_range,
                 compute_competition ? std::max(max_range, competition_radius)
                                     : max_range);
    double pressure = 0.0;
    entt::entity nearest_ready_mate = entt::null;
    // Ray sense: which creature each ray ends on. Terrain and plants are written into the rays
    // before creatures, so a creature is the ray's hit only if nothing nearer blocks it.
    struct RayCreature {
      entt::entity entity{entt::null}; double dir_x{0.0}; double dir_z{0.0}; bool mate_ready{false};
      double distance{0.0};
    };
    const bool observer_carnivore =
        observer_diet != nullptr && observer_diet->type == DietType::Carnivore;
    const bool track_ray_creatures = ray_prey_sense || ray_mate_cue;
    std::array<RayCreature, 64> ray_creature{};
    const auto process_candidate = [&](entt::entity other, double distance_sq,
                                       const Vec3& other_position,
                                       const CreatureQueryState& other_state,
                                       std::size_t other_row) {

          if (other == entity) {
            return;
          }
          if (compute_competition && distance_sq <= competition_radius_sq) {
            if (other_state.has_ecology) {
              pressure += std::exp(-ecological_trait_distance_sq(
                                       *ecology, other_state.ecology) *
                                   inv_two_trait_sq) *
                          std::exp(-distance_sq * inv_two_space_sq);
            }
          }
          if (other_state.energy <= 0.0) {
            return;
          }
          const bool signal_ready = other_state.mate_signal_ready &&
              other_state.readiness_tick < tick_count &&
              tick_count - other_state.readiness_tick == 1U;
          // Ray mate cue: a ready mate is known only when this animal's rays end on it.
          const bool can_signal_mate = signal_ready && !ray_mate_cue;
          // Competition above uses squared distance only. A distant creature
          // without a current mate signal contributes no bearing or ray hit.
          if (distance_sq > max_range_sq && !can_signal_mate) {
            return;
          }
          const VisionHitType hit_type = other_state.carnivore
              ? VisionHitType::Carnivore : VisionHitType::Herbivore;
          const double distance = std::sqrt(std::max(0.0, distance_sq));
          double mate_distance_norm = 1.0;
          bool improves_mate = false;
          if (can_signal_mate && distance <= mate_signal_range) {
            mate_distance_norm = clamp01(distance / mate_signal_range);
            improves_mate = nearest_ready_mate == entt::null ||
                mate_distance_norm < snap.nearest_ready_mate_dist_norm ||
                (mate_distance_norm == snap.nearest_ready_mate_dist_norm &&
                 entt::to_integral(other) < entt::to_integral(nearest_ready_mate));
          }
          if (distance_sq > max_range_sq && !improves_mate) return;
          const Vec3 to_target = other_position - transform.position;
          double dir_x = heading.forward.x;
          double dir_z = heading.forward.z;
          double heading_dot = 1.0;
          if (distance > 1e-9) {
            const double inv_distance = 1.0 / distance;
            dir_x = to_target.x * inv_distance;
            dir_z = to_target.z * inv_distance;
            heading_dot = heading.forward.x * dir_x + heading.forward.z * dir_z;
          }
          const bool visible_direction =
              !(hit_coverage_angle < kPi && heading_dot < hit_coverage_cos);
          if (!improves_mate && !visible_direction) return;
          const double relative_angle =
              relative_angle_from_unit_direction(heading.forward, dir_x, dir_z);
          if (improves_mate) {
            nearest_ready_mate = other;
            snap.nearest_ready_mate_dist_norm = mate_distance_norm;
            snap.nearest_ready_mate_bearing_rel =
                std::clamp(relative_angle / kPi, -1.0, 1.0);
          }
          if (distance_sq > max_range_sq) {
            return;
          }
          if (!visible_direction) {
            return;
          }
          // Canopy stealth: an animal of the other diet under cover c loses its contrast beyond
          // R(1 - c), so covered prey find refuge and covered predators ambush. Conspecifics and
          // mates stay on their own paths.
          if (patch_cover != nullptr && other_state.carnivore != observer_carnivore &&
              distance > max_range * (1.0 - (target_cover != nullptr && other_row < target_cover->size()
                                                 ? (*target_cover)[other_row]
                                                 : cover_at(other_position)))) {
            return;
          }
          const double energy_fraction =
              other_state.energy /
              std::max(1.0, other_state.max_energy);
          apply_directional_hit_relative(
              relative_angle, fov_radians, start_angle, step_angle,
              ray_half_width, ray_count, [&](std::size_t i) {
                if (try_set_hit(snap.vision_rays[i], hit_type, distance, max_range,
                                energy_fraction) && track_ray_creatures) {
                  ray_creature[i] = RayCreature{other, dir_x, dir_z, signal_ready, distance};
                }
              });
            };
    if (frame_table != nullptr && frame_row < frame_table->size()) {
      for_each_frame_creature_in_radius(*frame_table, frame_row, creature_query_radius,
          [&](const CreatureFrameCandidate& candidate, double distance_sq) {
            process_candidate(candidate.entity, distance_sq,
                              frame_table->query_position[candidate.row],
                              frame_table->query_state[candidate.row], candidate.row);
          });
    } else if (creature_index != nullptr) {
      creature_index->for_each_in_radius(registry, transform.position, creature_query_radius,
          [&](entt::entity other, double distance_sq) {
            const auto* position = registry.try_get<TransformComponent>(other);
            const auto* metabolism = registry.try_get<MetabolismComponent>(other);
            if (position == nullptr || metabolism == nullptr) return;
            const auto* traits = registry.try_get<EcologicalTraitComponent>(other);
            const auto* readiness = registry.try_get<ReproductionReadinessComponent>(other);
            const auto* diet = registry.try_get<DietComponent>(other);
            const CreatureQueryState state{
                .energy = metabolism->energy,
                .max_energy = metabolism->max_energy,
                .readiness_tick = readiness != nullptr ? readiness->evaluation_tick : 0,
                .carnivore = registry.all_of<CarnivoreTag>(other) ||
                    (diet != nullptr && diet->type == DietType::Carnivore),
                .mate_signal_ready = readiness != nullptr && readiness->mate_signal_ready,
                .has_ecology = traits != nullptr,
                .ecology = traits != nullptr ? *traits : EcologicalTraitComponent{},
            };
            process_candidate(other, distance_sq, position->position, state,
                              std::numeric_limits<std::size_t>::max());
          });
    }
    if (compute_competition) {
      snap.local_competition_pressure = std::clamp(pressure / 8.0, 0.0, 1.0);
    }
    if (ray_mate_cue) {
      double mate_d = 2.0;
      for (std::size_t i = 0; i < ray_count; ++i) {
        const RayCreature &hit = ray_creature[i];
        if (hit.entity == entt::null || !hit.mate_ready) continue;
        if (snap.vision_rays[i].distance_normalized < mate_d) {
          mate_d = snap.vision_rays[i].distance_normalized;
          snap.nearest_ready_mate_dist_norm = mate_d;
          snap.nearest_ready_mate_bearing_rel = std::clamp(
              relative_angle_from_unit_direction(heading.forward, hit.dir_x, hit.dir_z) / kPi, -1.0, 1.0);
        }
      }
    }
    if (ray_prey_sense) {
      double prey_d = 2.0;
      double predator_d = 2.0;
      std::size_t prey_ray = ray_count;
      for (std::size_t i = 0; i < ray_count; ++i) {
        const RayCreature &hit = ray_creature[i];
        if (hit.entity == entt::null) continue;
        const auto &ray = snap.vision_rays[i];
        if (ray.hit_type == VisionHitType::Herbivore && ray.distance_normalized < prey_d) {
          // The chase goes to the nearest herbivore that can be hunted: a protected juvenile
          // in front does not hide the adult behind it.
          const auto *lifecycle = registry.try_get<LifecycleComponent>(hit.entity);
          if (!juveniles_are_prey && lifecycle != nullptr && !lifecycle->reproduction_allowed) {
            continue;
          }
          prey_d = ray.distance_normalized;
          snap.sight.prey = hit.entity;
          prey_ray = i;
        } else if (ray.hit_type == VisionHitType::Carnivore && ray.distance_normalized < predator_d) {
          predator_d = ray.distance_normalized;
          snap.sight.predator = hit.entity;
          snap.sight.predator_direction = Vec3{hit.dir_x, 0.0, hit.dir_z};
        }
      }
      // The pursuit cue is the prey this refresh's rays end on, never the engine's 360-degree lock.
      if (prey_ray < ray_count && item.pursuit_engage_distance.has_value()) {
        const RayCreature &hit = ray_creature[prey_ray];
        snap.pursuit_target = hit.entity;
        snap.pursuit_proximity =
            1.0 - std::clamp(hit.distance / std::max(0.1, *item.pursuit_engage_distance), 0.0, 1.0);
        snap.pursuit_bearing = relative_bearing(Vec3{hit.dir_x, 0.0, hit.dir_z}, heading_angle);
      }
    }
  }

  if (patch_cover != nullptr) {
    snap.cover.under = static_cast<float>(cover_at(transform.position));
    // Each ray samples the patch one cell out, or nearer where the range or a hit ends it. The
    // centre ray of an odd count feeds both sides, so mirrored scenes give equal sides.
    const double cell = patch_grid->cell_size();
    const auto n = static_cast<std::int64_t>(ray_count);
    for (std::int64_t i = 0; i < n; ++i) {
      const auto &ray = snap.vision_rays[static_cast<std::size_t>(i)];
      const double first_hit = ray.hit_type == VisionHitType::Nothing
          ? max_range : ray.distance_normalized * max_range;
      const double reach = std::min({cell, max_range, first_hit});
      const Vec3 &dir = ray_dirs[static_cast<std::size_t>(i)];
      const auto c = static_cast<float>(cover_at(Vec3{transform.position.x + dir.x * reach, 0.0,
                                                      transform.position.z + dir.z * reach}));
      const std::int64_t u = 2 * i - (n - 1);  // > 0 left, < 0 right
      if (u >= 0) snap.cover.left = std::max(snap.cover.left, c);
      if (u <= 0) snap.cover.right = std::max(snap.cover.right, c);
    }
  }

  for (std::size_t i = 0; i < ray_count; ++i) {
    const std::size_t base = i * 3;
    snap.vision_buffer[base + 0] =
        clamp01(snap.vision_rays[i].distance_normalized);
    snap.vision_buffer[base + 1] = hit_type_norm(snap.vision_rays[i].hit_type);
    snap.vision_buffer[base + 2] =
        clamp01(snap.vision_rays[i].hit_energy_fraction);
  }

  {
    double nearest_plant_dist = 1.0;
    double nearest_prey_dist = 1.0;
    double plant_hits = 0.0;
    double prey_hits = 0.0;
    double plant_bearing = 0.0;
    double prey_bearing = 0.0;
    for (std::size_t i = 0; i < ray_count; ++i) {
      const auto &ray = snap.vision_rays[i];
      if (ray.hit_type == VisionHitType::Plant) {
        plant_hits += 1.0;
        if (ray.distance_normalized < nearest_plant_dist) {
          nearest_plant_dist = ray.distance_normalized;
          plant_bearing = start_angle + static_cast<double>(i) * step_angle;
        }
      } else if (ray.hit_type == VisionHitType::Herbivore) {
        prey_hits += 1.0;
        if (ray.distance_normalized < nearest_prey_dist) {
          nearest_prey_dist = ray.distance_normalized;
          prey_bearing = start_angle + static_cast<double>(i) * step_angle;
        }
      }
    }
    snap.nearest_plant_dist_norm = nearest_plant_dist;
    snap.plant_ray_fraction =
        static_cast<double>(plant_hits) / static_cast<double>(ray_count);
    snap.nearest_prey_dist_norm = nearest_prey_dist;
    snap.prey_ray_fraction =
        static_cast<double>(prey_hits) / static_cast<double>(ray_count);
    auto rel_bearing = [&](double world_angle) {
      double diff = world_angle - heading_angle;
      while (diff > kPi)
        diff -= 2.0 * kPi;
      while (diff < -kPi)
        diff += 2.0 * kPi;
      return std::clamp(diff / kPi, -1.0, 1.0);
    };
    snap.nearest_plant_bearing_rel = rel_bearing(plant_bearing + heading_angle);
    snap.nearest_prey_bearing_rel = rel_bearing(prey_bearing + heading_angle);
  }

  if (const auto &contact = item.contact) {
    snap.contact_count_norm =
        std::clamp(static_cast<double>(contact->contact_count) / 6.0, 0.0, 1.0);
    snap.contact_normal_sum = contact->contact_normal_sum;
    snap.contact_force_norm =
        std::clamp(contact->contact_force_magnitude / 200.0, 0.0, 1.0);
  } else {
    snap.contact_count_norm = 0.0;
    snap.contact_normal_sum = Vec3{0.0, 0.0, 0.0};
    snap.contact_force_norm = 0.0;
  }

  if (ecological_memory != nullptr && ecological_memory->enabled()) {
    const auto sample = ecological_memory->sample_all(
        transform.position, heading.forward, max_range);
    const double influence =
        std::clamp(ecological_memory->config().perception_influence, 0.0, 4.0);
    snap.memory_local_traffic = clamp01(sample.traffic * influence);
    snap.memory_local_grazing = clamp01(sample.grazing * influence);
    snap.memory_local_danger = clamp01(sample.danger * influence);
    snap.memory_local_corpse_nutrients =
        clamp01(sample.corpse_nutrients * influence);
    snap.memory_grazing_contrast =
        std::clamp(sample.grazing_contrast * influence, -1.0, 1.0);
    snap.memory_danger_contrast =
        std::clamp(sample.danger_contrast * influence, -1.0, 1.0);
    snap.memory_corpse_nutrients_contrast =
        std::clamp(sample.corpse_nutrients_contrast * influence, -1.0, 1.0);
    snap.memory_danger_gradient_magnitude =
        clamp01(sample.danger_gradient_magnitude * influence);
    snap.memory_corpse_nutrients_gradient_magnitude =
        clamp01(sample.corpse_nutrients_gradient_magnitude * influence);
    snap.memory_nearest_grazing_bearing_rel = sample.nearest_grazing_bearing;
    snap.memory_nearest_grazing_dist_norm =
        sample.nearest_grazing_distance_norm;
    snap.memory_nearest_danger_bearing_rel = sample.nearest_danger_bearing;
    snap.memory_nearest_danger_dist_norm = sample.nearest_danger_distance_norm;
    snap.memory_nearest_corpse_bearing_rel = sample.nearest_corpse_bearing;
    snap.memory_nearest_corpse_dist_norm = sample.nearest_corpse_distance_norm;
    result.record_memory_sample = true;
  }

  if (ray_prey_sense) {
    // The threat is the nearest carnivore this animal sees, not the engine's pursuit flag.
    snap.threat_present = snap.sight.predator != entt::null;
    snap.threat_direction = snap.sight.predator_direction;
  } else if (const auto &threat = item.threat) {
    snap.threat_present = true;
    snap.threat_direction = threat->threat_direction;
  } else {
    snap.threat_present = false;
    snap.threat_direction = Vec3{0.0, 0.0, 0.0};
  }

  if (const auto *pursuit = (item.pursuit ? &*item.pursuit : nullptr);
      !ray_prey_sense && pursuit != nullptr && pursuit->target_entity != entt::null &&
      item.pursuit_transform.has_value()) {
    if (const auto *target_transform =
            (item.pursuit_transform ? &*item.pursuit_transform : nullptr)) {
      const Vec3 delta = target_transform->position - transform.position;
      // Preserve the established pursuit rounding: round X squared first,
      // then fuse Z squared. Implicit contraction changes with kernel layout.
      const double planar_dist =
          std::sqrt(std::fma(delta.z, delta.z, delta.x * delta.x));
      const double max_dist = std::max(0.1, pursuit->engage_distance);
      snap.pursuit_target = pursuit->target_entity;
      // Proximity, not distance: 1 at contact, 0 at engage distance and when
      // there is no target, so "no target" and "touching" are distinguishable.
      snap.pursuit_proximity = 1.0 - std::clamp(planar_dist / max_dist, 0.0, 1.0);
      snap.pursuit_bearing = relative_bearing(delta, heading_angle);
    }
  }

  snap.meta.valid = true;
  snap.meta.fresh_this_tick = true;
  snap.meta.last_update_tick = tick_count;
  snap.meta.age_s = 0.0;

  return result;
}

void warm_vision_component_pools(entt::registry &registry) {
  (void)registry.storage<CarnivoreTag>();
  (void)registry.storage<ContactSenseComponent>();
  (void)registry.storage<DietComponent>();
  (void)registry.storage<EcologicalTraitComponent>();
  (void)registry.storage<GenomeHandleComponent>();
  (void)registry.storage<HeadingComponent>();
  (void)registry.storage<KinematicsComponent>();
  (void)registry.storage<MetabolismComponent>();
  (void)registry.storage<PlantComponent>();
  (void)registry.storage<PursuitComponent>();
  (void)registry.storage<ReproductionReadinessComponent>();
  (void)registry.storage<ThreatComponent>();
  (void)registry.storage<TransformComponent>();
  (void)registry.storage<VisionComponent>();
  (void)registry.storage<VisionResult>();
}

} // namespace

void VisionSystem::tick(SimulationContext &context) {
  auto &registry = context.registry();
  const auto &world = context.world();
  const auto *plant_index = world.plant_spatial_index();
  const auto *plant_table = world.plant_frame_table();
  const auto *flora3_view = registry.ctx().find<FloraV3View>();
  const flora_v3::World *flora3 = flora3_view != nullptr ? flora3_view->world : nullptr;
  const auto *creature_index = world.creature_spatial_index();
  const auto *creature_table = world.creature_frame_table();
  const auto *terrain = world.terrain();
  const auto *water_map = world.water_map();
  const auto *species_registry = world.plant_species_registry();
  auto *ecological_memory = context.world().ecological_memory();
  const auto *patch_grid = world.eco_patch_grid();
  const auto *tuning = world.evolution_tuning();
  if (tuning != nullptr && tuning->brain_contract == BrainContractVersion::RawOpticsV1) {
    sample_raw_optics(context, timing_.interval_ticks, timing_.bucket_salt,
                      2 * timing_.parallel_grain_size, timing_.parallel_grain_size);
    return;
  }
  const bool enable_food_payoff_sensors =
      tuning != nullptr && tuning->enable_food_payoff_sensors;
  auto &perception = context.perception();
  warm_vision_component_pools(registry);
  std::unordered_map<entt::entity, std::size_t> frame_rows;
  if (creature_table != nullptr) {
    frame_rows.reserve(creature_table->size());
    for (std::size_t row = 0; row < creature_table->size(); ++row) frame_rows.emplace(creature_table->entity[row], row);
  }

  auto view =
      registry.view<TransformComponent, VisionComponent, HeadingComponent>();

  std::vector<VisionWorkItem> items;
  items.reserve(view.size_hint());
  for (auto entity : view) {
    const auto *genome = registry.try_get<GenomeHandleComponent>(entity);
    if (!TemporalBucketer::entity_due(entity, genome, context.tick_count(),
                                      timing_.interval_ticks,
                                      timing_.bucket_salt)) {
      continue;
    }

    const auto *kinematics = registry.try_get<KinematicsComponent>(entity);
    items.push_back(VisionWorkItem{
        .entity = entity,
        .transform = view.get<TransformComponent>(entity),
        .vision = view.get<VisionComponent>(entity),
        .heading = view.get<HeadingComponent>(entity),
        .has_kinematics = kinematics != nullptr,
        .linear_velocity = kinematics != nullptr ? kinematics->linear_velocity
                                                 : Vec3{0.0, 0.0, 0.0},
        .has_debug_result = registry.all_of<VisionResult>(entity),
    });
    // Own all observer inputs before dispatch; workers only read this snapshot.
    auto &item = items.back();
    if (const auto *value = registry.try_get<EcologicalTraitComponent>(entity)) {
      item.ecology = *value;
    }
    if (const auto *value = registry.try_get<DietComponent>(entity)) {
      item.diet = *value;
    }
    if (const auto *value = registry.try_get<ContactSenseComponent>(entity)) {
      item.contact = *value;
    }
    if (const auto *value = registry.try_get<ThreatComponent>(entity)) {
      item.threat = *value;
    }
    if (const auto *value = registry.try_get<FeedingIntent>(entity)) {
      item.feeding_reach = std::max(0.0, value->reach);
    }
    if (const auto *body = registry.try_get<BiomechanicsV2>(entity)) {
      item.vertical_reach = 1.6 * biomechanics_v2::visual(body->budget, body->shape).length_m;
    } else if (const auto *morph = registry.try_get<MorphologyComponent>(entity)) {
      item.vertical_reach = std::max(0.1, morph->height);
    }
    if (const auto *pursuit = registry.try_get<PursuitComponent>(entity)) {
      item.pursuit_engage_distance = pursuit->engage_distance;
    }
    if (const auto *pursuit = registry.try_get<PursuitComponent>(entity);
        pursuit != nullptr && pursuit->target_entity != entt::null && registry.valid(pursuit->target_entity)) {
      if (const auto *target = registry.try_get<TransformComponent>(pursuit->target_entity)) {
        item.pursuit = *pursuit;
        item.pursuit_transform = *target;
      }
    }
  }

  if (items.empty()) {
    return;
  }

  const bool canopy_stealth = tuning != nullptr && tuning->canopy_stealth &&
                              patch_grid != nullptr && patch_grid->enabled();
  if (canopy_stealth) {
    patch_cover_.resize(patch_grid->patch_count());
    for (std::size_t id = 0; id < patch_cover_.size(); ++id) {
      patch_cover_[id] = patch_grid->canopy_cover(static_cast<EcoPatchId>(id));
    }
  }
  // Game trails: a target on a trail of exposure x has a fraction x of its patch's low band
  // flattened, judged at the target's own 1 m cell. One lookup and exponential per creature.
  const auto *trail_view = registry.ctx().find<CompactionGridView>();
  const CompactionGrid *trails = trail_view != nullptr ? trail_view->grid : nullptr;
  const bool trail_cover = canopy_stealth && trails != nullptr && creature_table != nullptr;
  if (trail_cover) {
    target_cover_.resize(creature_table->size());
    for (std::size_t row = 0; row < target_cover_.size(); ++row) {
      const Vec3 &position = creature_table->query_position[row];
      const EcoPatchId patch = patch_grid->patch_at(position);
      const double exposure = trails->exposure(position.x, position.z);
      target_cover_[row] = exposure > 0.0
          ? patch_grid->canopy_optical_depth(patch).cover(exposure)
          : (patch < patch_cover_.size() ? patch_cover_[patch] : 0.0);
    }
  }

  std::vector<VisionWorkResult> results(items.size());
  auto compute = [&](std::size_t i) {
    results[i] = compute_vision_item(
        registry, items[i], plant_index, plant_table, flora3, creature_index, terrain, water_map,
        species_registry, ecological_memory, patch_grid,
        creature_table,
        frame_rows.contains(items[i].entity) ? frame_rows.at(items[i].entity) : std::numeric_limits<std::size_t>::max(),
        enable_food_payoff_sensors,
        tuning == nullptr || tuning->enable_plant_defense_costs,
        context.tick_count(),
        tuning != nullptr && tuning->ray_prey_sense,
        tuning != nullptr && tuning->ray_mate_cue,
        tuning != nullptr && tuning->ray_food_sense,
        tuning != nullptr && tuning->juveniles_are_prey,
        canopy_stealth ? &patch_cover_ : nullptr,
        trail_cover ? &target_cover_ : nullptr);
  };

  JobSystem *jobs = context.jobs();
  const bool use_parallel =
      jobs != nullptr && jobs->worker_count() > 0 &&
      items.size() >= static_cast<std::size_t>(timing_.parallel_min_entities);
  if (use_parallel) {
    jobs->parallel_for(items.size(), timing_.parallel_grain_size, compute);
  } else {
    for (std::size_t i = 0; i < items.size(); ++i) {
      compute(i);
    }
  }

  for (const auto &result : results) {
    if (!registry.valid(result.entity)) {
      continue;
    }
    auto &snap = perception.get_or_create(result.entity);
    snap = result.snapshot;

    if (result.record_memory_sample && ecological_memory != nullptr) {
      ecological_memory->record_perception_sample();
    }

    if (result.has_debug_result) {
      if (auto *debug_result = registry.try_get<VisionResult>(result.entity)) {
        debug_result->rays = snap.vision_rays;
        debug_result->buffer = snap.vision_buffer;
        debug_result->active_rays = snap.active_ray_count;
      }
    }
  }
}

} // namespace evolution::sim
