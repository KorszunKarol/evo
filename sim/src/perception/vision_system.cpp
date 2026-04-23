#include "evolution/sim/perception/vision_system.h"

#include <algorithm>
#include <cmath>

#include "evolution/sim/components.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/environment.h"

namespace evolution::sim {

namespace {

constexpr double kPi = 3.14159265358979323846;

[[nodiscard]] Vec3 normalize_xz(const Vec3& v, const Vec3& fallback = Vec3{1.0, 0.0, 0.0}) noexcept {
    const double len_sq = v.x * v.x + v.z * v.z;
    if (len_sq <= 1e-9) {
        return fallback;
    }
    const double inv_len = 1.0 / std::sqrt(len_sq);
    return Vec3{v.x * inv_len, 0.0, v.z * inv_len};
}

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

void try_set_hit(VisionRaySample& sample,
                 VisionHitType hit_type,
                 double distance,
                 double max_range,
                 double energy_fraction) {
    if (distance < 0.0 || distance > max_range) {
        return;
    }
    const double normalized_distance = distance / std::max(1e-6, max_range);
    if (normalized_distance >= sample.distance_normalized) {
        return;
    }
    sample.distance_normalized = clamp01(normalized_distance);
    sample.hit_type = hit_type;
    sample.hit_energy_fraction = clamp01(energy_fraction);
}

template <typename ApplyHit>
void apply_directional_hit(double target_angle,
                           double heading_angle,
                           double fov_radians,
                           double start_angle,
                           double step_angle,
                           double ray_half_width,
                           std::size_t ray_count,
                           ApplyHit&& apply_hit) {
    const double relative_angle = wrap_angle(target_angle - heading_angle);
    const double half_fov = 0.5 * fov_radians;
    if (relative_angle < start_angle - ray_half_width ||
        relative_angle > start_angle + step_angle * static_cast<double>(std::max<std::size_t>(ray_count, 1) - 1) +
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
    const int min_index = std::max(0, static_cast<int>(std::floor(real_index - 0.6)));
    const int max_index = std::min(static_cast<int>(ray_count) - 1,
                                   static_cast<int>(std::ceil(real_index + 0.6)));
    for (int idx = min_index; idx <= max_index; ++idx) {
        const double ray_angle = start_angle + static_cast<double>(idx) * step_angle;
        if (std::abs(relative_angle - ray_angle) <= ray_half_width + 1e-9) {
            apply_hit(static_cast<std::size_t>(idx));
        }
    }
}

}  // namespace

void VisionSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    const auto& world = context.world();
    const auto* plant_index = world.plant_spatial_index();
    const auto* creature_index = world.creature_spatial_index();
    const auto* terrain = world.terrain();
    auto& perception = context.perception();

    auto view = registry.view<TransformComponent,
                               VisionComponent,
                               HeadingComponent>();

    for (auto entity : view) {
        const auto& transform = view.get<TransformComponent>(entity);
        const auto& vision = view.get<VisionComponent>(entity);
        auto& heading = view.get<HeadingComponent>(entity);

        if (const auto* kinematics = registry.try_get<KinematicsComponent>(entity)) {
            heading.forward = normalize_xz(kinematics->linear_velocity, heading.forward);
        }

        const std::uint32_t ray_count_u32 = std::clamp<std::uint32_t>(vision.num_rays, 1, 64);
        const std::size_t ray_count = static_cast<std::size_t>(ray_count_u32);
        const double max_range = std::max(0.1, vision.max_range);
        const double fov_radians = std::clamp(vision.fov_degrees, 5.0, 360.0) * (kPi / 180.0);
        const double step_angle = (ray_count > 1) ? (fov_radians / static_cast<double>(ray_count - 1)) : 0.0;
        const double start_angle = -0.5 * fov_radians;
        const double ray_half_width = (ray_count > 1) ? (step_angle * 0.6) : (fov_radians * 0.5);
        const double heading_angle = std::atan2(heading.forward.z, heading.forward.x);

        auto& snap = perception.get_or_create(entity);
        snap.heading_forward = heading.forward;
        snap.active_ray_count = static_cast<std::uint32_t>(ray_count);
        snap.vision_rays.fill(VisionRaySample{});
        std::fill(snap.vision_buffer.begin(), snap.vision_buffer.begin() + ray_count * 3, 0.0);

        ray_dirs_scratch_.resize(ray_count);
        auto& ray_dirs = ray_dirs_scratch_;
        for (std::size_t i = 0; i < ray_count; ++i) {
            const double angle = start_angle + static_cast<double>(i) * step_angle;
            const double c = std::cos(angle);
            const double s = std::sin(angle);
            const Vec3 dir{
                heading.forward.x * c - heading.forward.z * s,
                0.0,
                heading.forward.x * s + heading.forward.z * c,
            };
            ray_dirs[i] = normalize_xz(dir);
        }

        const Vec3 eye{
            transform.position.x,
            transform.position.y + vision.eye_height_offset,
            transform.position.z,
        };

        if (terrain != nullptr) {
            // Reduced from 16 to 8 steps — sufficient for coarse terrain collision
            constexpr int kSteps = 8;
            for (std::size_t i = 0; i < ray_count; ++i) {
                for (int step = 1; step <= kSteps; ++step) {
                    const double dist = (max_range * static_cast<double>(step)) / static_cast<double>(kSteps);
                    const Vec3 sample_pos = eye + ray_dirs[i] * dist;
                    const double ground = terrain->height(sample_pos.x, sample_pos.z);
                    if (sample_pos.y <= ground + 0.05) {
                        try_set_hit(snap.vision_rays[i], VisionHitType::Terrain, dist, max_range, 0.0);
                        break;
                    }
                }
            }
        }

        if (plant_index != nullptr) {
            plant_index->for_each_in_radius(
                registry,
                transform.position,
                max_range,
                [&](entt::entity plant_entity, double distance_sq) {
                    const auto* plant = registry.try_get<PlantComponent>(plant_entity);
                    const auto* plant_transform = registry.try_get<TransformComponent>(plant_entity);
                    if (plant == nullptr || plant_transform == nullptr || !plant->alive) {
                        return;
                    }
                    const Vec3 to_target = plant_transform->position - transform.position;
                    const double target_angle = std::atan2(to_target.z, to_target.x);
                    const double distance = std::sqrt(std::max(0.0, distance_sq));
                    const double energy_fraction = plant->energy / std::max(1.0, plant->max_energy);
                    apply_directional_hit(target_angle,
                                          heading_angle,
                                          fov_radians,
                                          start_angle,
                                          step_angle,
                                          ray_half_width,
                                          ray_count,
                                          [&](std::size_t i) {
                                              try_set_hit(snap.vision_rays[i],
                                                          VisionHitType::Plant,
                                                          std::max(0.0, distance - plant->radius),
                                                          max_range,
                                                          energy_fraction);
                                          });
                });
        }

        if (creature_index != nullptr) {
            creature_index->for_each_in_radius(
                registry,
                transform.position,
                max_range,
                [&](entt::entity other, double distance_sq) {
                    if (other == entity) {
                        return;
                    }
                    const auto* other_transform = registry.try_get<TransformComponent>(other);
                    const auto* other_metabolism = registry.try_get<MetabolismComponent>(other);
                    if (other_transform == nullptr || other_metabolism == nullptr ||
                        other_metabolism->energy <= 0.0) {
                        return;
                    }

                    VisionHitType hit_type = VisionHitType::Herbivore;
                    if (registry.all_of<CarnivoreTag>(other)) {
                        hit_type = VisionHitType::Carnivore;
                    } else if (const auto* diet = registry.try_get<DietComponent>(other);
                               diet != nullptr && diet->type == DietType::Carnivore) {
                        hit_type = VisionHitType::Carnivore;
                    }

                    const Vec3 to_target = other_transform->position - transform.position;
                    const double target_angle = std::atan2(to_target.z, to_target.x);
                    const double distance = std::sqrt(std::max(0.0, distance_sq));
                    const double energy_fraction =
                        other_metabolism->energy / std::max(1.0, other_metabolism->max_energy);
                    apply_directional_hit(target_angle,
                                          heading_angle,
                                          fov_radians,
                                          start_angle,
                                          step_angle,
                                          ray_half_width,
                                          ray_count,
                                          [&](std::size_t i) {
                                              try_set_hit(snap.vision_rays[i],
                                                          hit_type,
                                                          distance,
                                                          max_range,
                                                          energy_fraction);
                                          });
                });
        }

        for (std::size_t i = 0; i < ray_count; ++i) {
            const std::size_t base = i * 3;
            snap.vision_buffer[base + 0] = clamp01(snap.vision_rays[i].distance_normalized);
            snap.vision_buffer[base + 1] = hit_type_norm(snap.vision_rays[i].hit_type);
            snap.vision_buffer[base + 2] = clamp01(snap.vision_rays[i].hit_energy_fraction);
        }

        // Compute aggregate perceptual features
        {
            double nearest_plant_dist = 1.0;
            double nearest_prey_dist = 1.0;
            double plant_hits = 0.0;
            double prey_hits = 0.0;
            double plant_bearing = 0.0;
            double prey_bearing = 0.0;
            for (std::size_t i = 0; i < ray_count; ++i) {
                const auto& ray = snap.vision_rays[i];
                if (ray.hit_type == VisionHitType::Plant) {
                    plant_hits += 1.0;
                    if (ray.distance_normalized < nearest_plant_dist) {
                        nearest_plant_dist = ray.distance_normalized;
                        // Ray angle: start_angle + i * step_angle
                        const double angle = start_angle + static_cast<double>(i) * step_angle;
                        plant_bearing = angle;
                    }
                } else if (ray.hit_type == VisionHitType::Herbivore) {
                    prey_hits += 1.0;
                    if (ray.distance_normalized < nearest_prey_dist) {
                        nearest_prey_dist = ray.distance_normalized;
                        const double angle = start_angle + static_cast<double>(i) * step_angle;
                        prey_bearing = angle;
                    }
                }
            }
            snap.nearest_plant_dist_norm = nearest_plant_dist;
            snap.plant_ray_fraction = static_cast<double>(plant_hits) / static_cast<double>(ray_count);
            snap.nearest_prey_dist_norm = nearest_prey_dist;
            snap.prey_ray_fraction = static_cast<double>(prey_hits) / static_cast<double>(ray_count);

            // Convert to heading-relative bearings (-1..1)
            // heading_forward is already normalized in snap
            auto rel_bearing = [&](double world_angle) {
                double diff = world_angle - heading_angle;
                // Wrap to [-pi, pi]
                while (diff > kPi) diff -= 2.0 * kPi;
                while (diff < -kPi) diff += 2.0 * kPi;
                return std::clamp(diff / kPi, -1.0, 1.0);
            };
            // plant_bearing / prey_bearing are heading-relative angles;
            // rel_bearing expects a world angle, so add heading_angle back.
            snap.nearest_plant_bearing_rel = rel_bearing(plant_bearing + heading_angle);
            snap.nearest_prey_bearing_rel = rel_bearing(prey_bearing + heading_angle);
        }

        if (const auto* contact = registry.try_get<ContactSenseComponent>(entity)) {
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

        if (const auto* threat = registry.try_get<ThreatComponent>(entity)) {
            snap.threat_present = true;
            snap.threat_direction = threat->threat_direction;
        } else {
            snap.threat_present = false;
            snap.threat_direction = Vec3{0.0, 0.0, 0.0};
        }

        snap.pursuit_target = entt::null;
        snap.pursuit_distance_norm = 0.0;
        snap.pursuit_bearing = 0.0;
        if (const auto* pursuit = registry.try_get<PursuitComponent>(entity);
            pursuit != nullptr && pursuit->target_entity != entt::null &&
            registry.valid(pursuit->target_entity)) {
            if (const auto* target_transform = registry.try_get<TransformComponent>(pursuit->target_entity)) {
                const Vec3 delta = target_transform->position - transform.position;
                const double planar_dist = std::sqrt(delta.x * delta.x + delta.z * delta.z);
                const double max_dist = std::max(0.1, pursuit->engage_distance);
                snap.pursuit_target = pursuit->target_entity;
                snap.pursuit_distance_norm = std::clamp(planar_dist / max_dist, 0.0, 1.0);
                snap.pursuit_bearing = std::clamp(std::atan2(delta.z, delta.x) / kPi, -1.0, 1.0);
            }
        }

        if (auto* debug_result = registry.try_get<VisionResult>(entity)) {
            debug_result->rays = snap.vision_rays;
            debug_result->buffer = snap.vision_buffer;
            debug_result->active_rays = snap.active_ray_count;
        }
    }
}

}  // namespace evolution::sim
