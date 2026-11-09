#include "evolution/sim/physics/simple_backend.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/physics.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "evolution/sim/job_system.h"
#include "evolution/sim/simulation_world.h"

namespace evolution::sim {

namespace {

[[nodiscard]] Vec3 make_gravity_vector(double gravity_y) noexcept {
  return Vec3{0.0, gravity_y, 0.0};
}

[[nodiscard]] double mix_friction(double a, double b) noexcept {
  return std::sqrt(std::max(0.0, a) * std::max(0.0, b));
}

[[nodiscard]] double mix_restitution(double a, double b) noexcept {
  return std::max(a, b);
}

[[nodiscard]] std::uint64_t make_contact_key(entt::entity a,
                                             entt::entity b) noexcept {
  const auto id_a = static_cast<std::uint64_t>(entt::to_integral(a));
  const auto id_b = static_cast<std::uint64_t>(entt::to_integral(b));
  const std::uint64_t min_id = std::min(id_a, id_b);
  const std::uint64_t max_id = std::max(id_a, id_b);
  return (min_id << 32ULL) | max_id;
}

[[nodiscard]] std::uint32_t pair_key_first(std::uint64_t key) noexcept {
  return static_cast<std::uint32_t>(key >> 32ULL);
}

[[nodiscard]] std::uint32_t pair_key_second(std::uint64_t key) noexcept {
  return static_cast<std::uint32_t>(key & 0xffffffffULL);
}

[[nodiscard]] double dot(const Vec3 &a, const Vec3 &b) noexcept {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] Vec3 cross(const Vec3 &a, const Vec3 &b) noexcept {
  return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
              a.x * b.y - a.y * b.x};
}

[[nodiscard]] Vec3 normalize_safe(const Vec3 &v, const Vec3 &fallback = Vec3{
                                                     1.0, 0.0, 0.0}) noexcept {
  constexpr double kEpsilon = 1.0e-6;
  const double len_sq = dot(v, v);
  if (len_sq <= kEpsilon) {
    return fallback;
  }
  const double inv_len = 1.0 / std::sqrt(len_sq);
  return Vec3{v.x * inv_len, v.y * inv_len, v.z * inv_len};
}

[[nodiscard]] Vec3 make_tangent(const Vec3 &normal) noexcept {
  const Vec3 axis =
      (std::abs(normal.y) < 0.999) ? Vec3{0.0, 1.0, 0.0} : Vec3{1.0, 0.0, 0.0};
  return normalize_safe(cross(axis, normal));
}

[[nodiscard]] PhysicsMaterial
resolve_material(const ColliderComponent &collider,
                 const KinematicsComponent *kinematics) noexcept {
  PhysicsMaterial material = collider.material;
  if (kinematics) {
    material.friction = collider.material.friction;
    material.restitution = collider.material.restitution;
  }
  return material;
}

constexpr std::size_t kParallelBodyThreshold = 4096;
constexpr std::size_t kParallelPairThreshold = 4096;
constexpr std::size_t kParallelBodyGrain = 64;
constexpr std::size_t kParallelPairGrain = 64;

} // namespace

SimplePhysicsBackend::SimplePhysicsBackend(const SimplePhysicsConfig &config)
    : config_(config), gravity_(make_gravity_vector(config.gravity)),
      spatial_hash_() {
  configure(config.core);
}

void SimplePhysicsBackend::configure(const Config &config) {
  config_.core = config;
  spatial_hash_ = SpatialHash(config_.core.cell_size);
}

void SimplePhysicsBackend::set_job_system(JobSystem *jobs) noexcept {
  job_system_ = jobs;
}

void SimplePhysicsBackend::sync_from_registry(entt::registry &registry,
                                              const SimulationWorld &world) {
  terrain_ = nullptr;
  if (config_.enable_heightfield) {
    terrain_ = world.terrain();
  }
  rebuild_body_records(registry);
  generate_broad_phase_pairs();
  stats_.bodies = bodies_.size();
  stats_.pairs = candidate_pairs_.size();
}

void SimplePhysicsBackend::step(entt::registry &registry,
                                const SimulationWorld &world, double dt) {
  (void)registry;
  (void)world;
  run_narrow_phase();
  stats_.contacts = 0;
  for (const auto &manifold : manifolds_) {
    stats_.contacts += manifold.count;
  }
  stats_.solver_iterations = config_.core.solver_iterations;

  integrate_forces(dt);
  solve_velocity_constraints_compact(config_.core.solver_iterations, dt);
  integrate_velocities(dt);
  solve_position_constraints_compact(config_.core.baumgarte,
                                     config_.core.penetration_slop);
  dispatch_contact_events();

  // Refresh lookup positions after integration for next tick.
  for (auto &body : bodies_) {
    if (body.transform) {
      body.position = body.transform->position;
    }
  }
}

std::optional<IPhysicsBackend::ContactEvent>
SimplePhysicsBackend::raycast(const Vec3 &origin, const Vec3 &direction,
                              double max_distance) const {
  (void)origin;
  (void)direction;
  (void)max_distance;
  return std::nullopt;
}

std::span<const IPhysicsBackend::ContactEvent>
SimplePhysicsBackend::contact_events() const {
  return contact_events_;
}

IPhysicsBackend::Stats SimplePhysicsBackend::stats() const { return stats_; }

void SimplePhysicsBackend::set_gravity(const Vec3 &gravity) noexcept {
  gravity_ = gravity;
}

void SimplePhysicsBackend::set_ground_height(double ground_y) noexcept {
  config_.ground_height = ground_y;
}

void SimplePhysicsBackend::rebuild_body_records(entt::registry &registry) {
  bodies_.clear();
  manifolds_.clear();
  candidate_pairs_.clear();
  spatial_hash_.clear();

  auto view = registry.view<TransformComponent, ColliderComponent>();
  bodies_.reserve(static_cast<std::size_t>(view.size_hint()));

  for (auto entity : view) {
    auto &transform = view.get<TransformComponent>(entity);
    auto &collider = view.get<ColliderComponent>(entity);
    auto *kinematics = registry.try_get<KinematicsComponent>(entity);
    auto *body_flags = registry.try_get<RigidbodyComponent>(entity);

    BodyRecord record{};
    record.entity = entity;
    record.position = transform.position;
    record.inverse_mass = (kinematics) ? kinematics->inverse_mass : 0.0;
    record.collider = &collider;
    record.kinematics = kinematics;
    record.body_flags = body_flags;
    record.manifold = ContactManifold{};
    record.transform = &transform;

    if (record.body_flags) {
      if (record.body_flags->is_static) {
        record.inverse_mass = 0.0;
      }
    }

    const auto body_index = static_cast<std::uint32_t>(bodies_.size());
    bodies_.push_back(record);
    const WorldAabb bounds = compute_world_aabb(collider, transform.position);
    spatial_hash_.insert(body_index, bounds);
  }

  spatial_hash_.finalize();
}

void SimplePhysicsBackend::generate_broad_phase_pairs() {
  candidate_pairs_.clear();
  spatial_hash_.build_candidate_pair_keys(candidate_pairs_);
}

void SimplePhysicsBackend::run_narrow_phase() {
  manifolds_.clear();
  manifolds_.reserve(candidate_pairs_.size());

  std::vector<std::optional<ContactManifold>> *pair_results = nullptr;
  auto compute_pair = [&](std::size_t pair_index) {
    const std::uint64_t pair_key = candidate_pairs_[pair_index];
    const std::uint32_t index_a = pair_key_first(pair_key);
    const std::uint32_t index_b = pair_key_second(pair_key);
    if (index_a >= bodies_.size() || index_b >= bodies_.size()) {
      return;
    }
    BodyRecord *body_a = &bodies_[index_a];
    BodyRecord *body_b = &bodies_[index_b];
    if (!body_a->collider || !body_b->collider) {
      return;
    }
    const entt::entity entity_a = body_a->entity;
    const entt::entity entity_b = body_b->entity;

    const CollisionFilter &filter_a = body_a->collider->filter;
    const CollisionFilter &filter_b = body_b->collider->filter;
    const bool should_collide = (filter_a.category & filter_b.mask) != 0u &&
                                (filter_b.category & filter_a.mask) != 0u;
    if (!should_collide) {
      return;
    }

    ContactManifold manifold{};
    const Vec3 pos_a =
        body_a->transform ? body_a->transform->position : Vec3{0.0, 0.0, 0.0};
    const Vec3 pos_b =
        body_b->transform ? body_b->transform->position : Vec3{0.0, 0.0, 0.0};
    const ShapeType type_a = body_a->collider->type;
    const ShapeType type_b = body_b->collider->type;

    bool collided = false;
    if (type_a == ShapeType::Sphere && type_b == ShapeType::Sphere) {
      collided = collide_sphere_sphere(
          entity_a, entity_b, pos_a + body_a->collider->offset,
          body_a->collider->sphere.radius, pos_b + body_b->collider->offset,
          body_b->collider->sphere.radius, manifold);
    } else if (type_a == ShapeType::Sphere && type_b == ShapeType::Aabb) {
      const Vec3 min_b = pos_b + body_b->collider->offset -
                         body_b->collider->aabb.half_extents;
      const Vec3 max_b = pos_b + body_b->collider->offset +
                         body_b->collider->aabb.half_extents;
      collided = collide_sphere_aabb(
          entity_a, entity_b, pos_a + body_a->collider->offset,
          body_a->collider->sphere.radius, min_b, max_b, manifold);
    } else if (type_a == ShapeType::Aabb && type_b == ShapeType::Sphere) {
      const Vec3 min_a = pos_a + body_a->collider->offset -
                         body_a->collider->aabb.half_extents;
      const Vec3 max_a = pos_a + body_a->collider->offset +
                         body_a->collider->aabb.half_extents;
      collided = collide_sphere_aabb(
          entity_b, entity_a, pos_b + body_b->collider->offset,
          body_b->collider->sphere.radius, min_a, max_a, manifold);
      if (collided) {
        std::swap(manifold.entity_a, manifold.entity_b);
        manifold.points[0].normal = manifold.points[0].normal * -1.0;
      }
    } else if (type_a == ShapeType::Aabb && type_b == ShapeType::Aabb) {
      const Vec3 min_a = pos_a + body_a->collider->offset -
                         body_a->collider->aabb.half_extents;
      const Vec3 max_a = pos_a + body_a->collider->offset +
                         body_a->collider->aabb.half_extents;
      const Vec3 min_b = pos_b + body_b->collider->offset -
                         body_b->collider->aabb.half_extents;
      const Vec3 max_b = pos_b + body_b->collider->offset +
                         body_b->collider->aabb.half_extents;
      collided = collide_aabb_aabb(entity_a, entity_b, min_a, max_a, min_b,
                                   max_b, manifold);
    } else if (type_a == ShapeType::Sphere && type_b == ShapeType::CapsuleY) {
      collided = collide_sphere_capsule_y(
          entity_a, entity_b, pos_a + body_a->collider->offset,
          body_a->collider->sphere.radius, pos_b + body_b->collider->offset,
          body_b->collider->capsule.radius,
          body_b->collider->capsule.half_height, manifold);
    } else if (type_a == ShapeType::CapsuleY && type_b == ShapeType::Sphere) {
      collided = collide_sphere_capsule_y(
          entity_b, entity_a, pos_b + body_b->collider->offset,
          body_b->collider->sphere.radius, pos_a + body_a->collider->offset,
          body_a->collider->capsule.radius,
          body_a->collider->capsule.half_height, manifold);
      if (collided) {
        std::swap(manifold.entity_a, manifold.entity_b);
        manifold.points[0].normal = manifold.points[0].normal * -1.0;
      }
    } else if (type_a == ShapeType::CapsuleY && type_b == ShapeType::CapsuleY) {
      collided = collide_capsule_y_capsule_y(
          entity_a, entity_b, pos_a + body_a->collider->offset,
          body_a->collider->capsule.radius,
          body_a->collider->capsule.half_height,
          pos_b + body_b->collider->offset, body_b->collider->capsule.radius,
          body_b->collider->capsule.half_height, manifold);
    }

    if (!collided) {
      return;
    }

    const PhysicsMaterial material_a =
        resolve_material(*body_a->collider, body_a->kinematics);
    const PhysicsMaterial material_b =
        resolve_material(*body_b->collider, body_b->kinematics);
    manifold.mixed_friction =
        mix_friction(material_a.friction, material_b.friction);
    manifold.mixed_restitution =
        mix_restitution(material_a.restitution, material_b.restitution);
    manifold.is_trigger = filter_a.is_trigger || filter_b.is_trigger;
    manifold.body_index_a = index_a;
    manifold.body_index_b = index_b;
    if (pair_results != nullptr) {
      (*pair_results)[pair_index] = manifold;
    } else {
      manifolds_.push_back(manifold);
    }
  };

  if (job_system_ != nullptr &&
      candidate_pairs_.size() >= kParallelPairThreshold) {
    std::vector<std::optional<ContactManifold>> pair_manifolds(
        candidate_pairs_.size());
    pair_results = &pair_manifolds;
    job_system_->parallel_for(candidate_pairs_.size(), kParallelPairGrain,
                              compute_pair);
    pair_results = nullptr;
    for (auto &manifold : pair_manifolds) {
      if (manifold.has_value()) {
        manifolds_.push_back(*manifold);
      }
    }
  } else {
    for (std::size_t i = 0; i < candidate_pairs_.size(); ++i) {
      compute_pair(i);
    }
  }

  // Ground plane contacts
  std::vector<std::optional<ContactManifold>> *ground_results = nullptr;
  auto compute_ground = [&](std::size_t body_index) {
    auto &body = bodies_[body_index];
    if (!body.collider || !body.transform) {
      return;
    }
    ContactManifold ground_manifold{};
    if (collide_with_ground(body.entity, *body.collider,
                            body.transform->position, config_.ground_height,
                            terrain_, ground_manifold)) {
      const PhysicsMaterial surface =
          resolve_material(*body.collider, body.kinematics);
      ground_manifold.mixed_friction = surface.friction;
      ground_manifold.mixed_restitution = surface.restitution;
      ground_manifold.is_trigger = body.collider->filter.is_trigger;
      ground_manifold.body_index_a = static_cast<std::uint32_t>(body_index);
      ground_manifold.body_index_b = ContactManifold::invalid_body_index;
      if (ground_results != nullptr) {
        (*ground_results)[body_index] = ground_manifold;
      } else {
        manifolds_.push_back(ground_manifold);
      }
    }
  };

  if (job_system_ != nullptr && bodies_.size() >= kParallelBodyThreshold) {
    std::vector<std::optional<ContactManifold>> ground_manifolds(
        bodies_.size());
    ground_results = &ground_manifolds;
    job_system_->parallel_for(bodies_.size(), kParallelBodyGrain,
                              compute_ground);
    ground_results = nullptr;
    for (auto &manifold : ground_manifolds) {
      if (manifold.has_value()) {
        manifolds_.push_back(*manifold);
      }
    }
  } else {
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
      compute_ground(i);
    }
  }
}

void SimplePhysicsBackend::integrate_forces(double dt) {
  auto integrate_body = [&](std::size_t body_index) {
    auto &body = bodies_[body_index];
    if (!body.kinematics || body.inverse_mass <= 0.0) {
      return;
    }
    if (body.body_flags &&
        (body.body_flags->is_static || body.body_flags->is_kinematic)) {
      body.kinematics->accumulated_force = {0.0, 0.0, 0.0};
      return;
    }
    const Vec3 acceleration =
        gravity_ + body.kinematics->accumulated_force * body.inverse_mass;
    body.kinematics->linear_velocity += acceleration * dt;
    const double damping =
        std::clamp(body.kinematics->linear_damping, 0.0, 1.0);
    const double damping_multiplier = std::clamp(1.0 - damping * dt, 0.0, 1.0);
    body.kinematics->linear_velocity *= damping_multiplier;
    body.kinematics->accumulated_force = {0.0, 0.0, 0.0};
  };

  if (job_system_ != nullptr && bodies_.size() >= kParallelBodyThreshold) {
    job_system_->parallel_for(bodies_.size(), kParallelBodyGrain,
                              integrate_body);
  } else {
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
      integrate_body(i);
    }
  }
}

void SimplePhysicsBackend::solve_velocity_constraints_compact(int iterations,
                                                              double dt) {
  (void)dt;
  constexpr double kEpsilon = 1.0e-6;

  auto body_for = [&](std::uint32_t index) -> BodyRecord * {
    if (index == ContactManifold::invalid_body_index ||
        index >= bodies_.size()) {
      return nullptr;
    }
    return &bodies_[index];
  };
  auto is_dynamic = [](const BodyRecord *body) noexcept {
    if (!body || !body->kinematics || body->inverse_mass <= 0.0) {
      return false;
    }
    return !body->body_flags ||
           (!body->body_flags->is_static && !body->body_flags->is_kinematic);
  };
  auto inverse_mass = [&](const BodyRecord *body) noexcept {
    return is_dynamic(body) ? body->inverse_mass : 0.0;
  };

  for (int iteration = 0; iteration < std::max(iterations, 0); ++iteration) {
    for (auto &manifold : manifolds_) {
      if (manifold.is_trigger || manifold.count == 0) {
        continue;
      }

      BodyRecord *body_a = body_for(manifold.body_index_a);
      BodyRecord *body_b = body_for(manifold.body_index_b);
      if ((!body_a || !body_a->kinematics) &&
          (!body_b || !body_b->kinematics)) {
        continue;
      }

      const double inv_mass_a = inverse_mass(body_a);
      const double inv_mass_b = inverse_mass(body_b);
      const double inv_mass_sum = inv_mass_a + inv_mass_b;
      if (inv_mass_sum <= kEpsilon) {
        continue;
      }

      Vec3 *vel_a_ptr = (body_a && body_a->kinematics)
                            ? &body_a->kinematics->linear_velocity
                            : nullptr;
      Vec3 *vel_b_ptr = (body_b && body_b->kinematics)
                            ? &body_b->kinematics->linear_velocity
                            : nullptr;

      for (std::size_t i = 0; i < manifold.count; ++i) {
        auto &cp = manifold.points[i];
        const Vec3 normal = cp.normal;
        Vec3 tangent1 = make_tangent(normal);
        Vec3 tangent2 = cross(normal, tangent1);

        const Vec3 vel_a = vel_a_ptr ? *vel_a_ptr : Vec3{0.0, 0.0, 0.0};
        const Vec3 vel_b = vel_b_ptr ? *vel_b_ptr : Vec3{0.0, 0.0, 0.0};
        Vec3 relative = vel_b - vel_a;

        const double vel_along_normal = dot(relative, normal);
        const double bias_velocity =
            manifold.mixed_restitution * std::min(vel_along_normal, 0.0);
        double impulse = -(vel_along_normal - bias_velocity) / inv_mass_sum;
        const double old_impulse = cp.normal_impulse;
        cp.normal_impulse = std::max(old_impulse + impulse, 0.0);
        impulse = cp.normal_impulse - old_impulse;

        const Vec3 impulse_vector = normal * impulse;
        if (is_dynamic(body_a) && vel_a_ptr) {
          *vel_a_ptr -= impulse_vector * inv_mass_a;
        }
        if (is_dynamic(body_b) && vel_b_ptr) {
          *vel_b_ptr += impulse_vector * inv_mass_b;
        }

        const Vec3 updated_vel_a = vel_a_ptr ? *vel_a_ptr : Vec3{0.0, 0.0, 0.0};
        const Vec3 updated_vel_b = vel_b_ptr ? *vel_b_ptr : Vec3{0.0, 0.0, 0.0};
        relative = updated_vel_b - updated_vel_a;
        const double max_friction = manifold.mixed_friction * cp.normal_impulse;

        // Isotropic Coulomb friction: both tangent directions are solved together
        // and the accumulated impulse is clamped to a circle (the friction cone).
        // Clamping each axis separately (box friction) cancelled the smaller
        // velocity component first and snapped sliding bodies onto the tangent
        // axes: 75 % of fast creature motion ran exactly N-S / E-W.
        const double vt1 = dot(relative, tangent1);
        const double vt2 = dot(relative, tangent2);
        const double old_tangent1 = cp.tangent_impulse[0];
        const double old_tangent2 = cp.tangent_impulse[1];
        double new_tangent1 = old_tangent1 - vt1 / inv_mass_sum;
        double new_tangent2 = old_tangent2 - vt2 / inv_mass_sum;
        const double tangent_len = std::sqrt(new_tangent1 * new_tangent1 +
                                             new_tangent2 * new_tangent2);
        if (tangent_len > max_friction) {
          const double scale = max_friction / std::max(tangent_len, kEpsilon);
          new_tangent1 *= scale;
          new_tangent2 *= scale;
        }
        cp.tangent_impulse[0] = new_tangent1;
        cp.tangent_impulse[1] = new_tangent2;
        const Vec3 friction_impulse = tangent1 * (new_tangent1 - old_tangent1) +
                                      tangent2 * (new_tangent2 - old_tangent2);
        if (is_dynamic(body_a) && vel_a_ptr) {
          *vel_a_ptr -= friction_impulse * inv_mass_a;
        }
        if (is_dynamic(body_b) && vel_b_ptr) {
          *vel_b_ptr += friction_impulse * inv_mass_b;
        }
      }
    }
  }
}

void SimplePhysicsBackend::integrate_velocities(double dt) {
  auto integrate_body = [&](std::size_t body_index) {
    auto &body = bodies_[body_index];
    if (!body.transform || !body.kinematics) {
      return;
    }
    if (body.body_flags &&
        (body.body_flags->is_static || body.body_flags->is_kinematic)) {
      return;
    }
    body.transform->position += body.kinematics->linear_velocity * dt;
  };

  if (job_system_ != nullptr && bodies_.size() >= kParallelBodyThreshold) {
    job_system_->parallel_for(bodies_.size(), kParallelBodyGrain,
                              integrate_body);
  } else {
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
      integrate_body(i);
    }
  }
}

void SimplePhysicsBackend::solve_position_constraints_compact(double baumgarte,
                                                              double slop) {
  constexpr double kEpsilon = 1.0e-6;

  auto body_for = [&](std::uint32_t index) -> BodyRecord * {
    if (index == ContactManifold::invalid_body_index ||
        index >= bodies_.size()) {
      return nullptr;
    }
    return &bodies_[index];
  };
  auto is_dynamic = [](const BodyRecord *body) noexcept {
    if (!body || !body->transform || !body->kinematics ||
        body->inverse_mass <= 0.0) {
      return false;
    }
    return !body->body_flags ||
           (!body->body_flags->is_static && !body->body_flags->is_kinematic);
  };
  auto inverse_mass = [&](const BodyRecord *body) noexcept {
    return is_dynamic(body) ? body->inverse_mass : 0.0;
  };

  for (auto &manifold : manifolds_) {
    if (manifold.is_trigger || manifold.count == 0) {
      continue;
    }

    BodyRecord *body_a = body_for(manifold.body_index_a);
    BodyRecord *body_b = body_for(manifold.body_index_b);
    if ((!body_a || !body_a->transform) && (!body_b || !body_b->transform)) {
      continue;
    }

    const double inv_mass_a = inverse_mass(body_a);
    const double inv_mass_b = inverse_mass(body_b);
    const double inv_mass_sum = inv_mass_a + inv_mass_b;
    if (inv_mass_sum <= kEpsilon) {
      continue;
    }

    for (std::size_t i = 0; i < manifold.count; ++i) {
      const auto &cp = manifold.points[i];
      const double penetration = cp.penetration;
      if (penetration <= slop) {
        continue;
      }
      const double correction_mag =
          baumgarte * (penetration - slop) / inv_mass_sum;
      const Vec3 correction = cp.normal * correction_mag;

      if (is_dynamic(body_a)) {
        body_a->transform->position -= correction * inv_mass_a;
      }
      if (is_dynamic(body_b)) {
        body_b->transform->position += correction * inv_mass_b;
      }
    }
  }
}

void SimplePhysicsBackend::dispatch_contact_events() {
  contact_events_.clear();
  contact_events_.reserve(manifolds_.size() + previous_contacts_.size());
  std::vector<std::uint64_t> processed_keys;
  processed_keys.reserve(manifolds_.size());
  std::vector<IPhysicsBackend::ContactEvent> next_previous_contacts;
  next_previous_contacts.reserve(manifolds_.size());

  for (const auto &manifold : manifolds_) {
    if (manifold.count == 0) {
      continue;
    }
    const auto key = make_contact_key(manifold.entity_a, manifold.entity_b);
    processed_keys.push_back(key);

    IPhysicsBackend::ContactEvent event{};
    event.entity_a = manifold.entity_a;
    event.entity_b = manifold.entity_b;
    event.normal = manifold.points[0].normal;
    event.point = manifold.points[0].position;
    event.penetration = manifold.points[0].penetration;
    double impulse_sum = 0.0;
    for (std::size_t i = 0; i < manifold.count; ++i) {
      const auto &cp = manifold.points[i];
      const double tangent_mag =
          std::sqrt(cp.tangent_impulse[0] * cp.tangent_impulse[0] +
                    cp.tangent_impulse[1] * cp.tangent_impulse[1]);
      impulse_sum += std::sqrt(cp.normal_impulse * cp.normal_impulse +
                               tangent_mag * tangent_mag);
    }
    event.impulse_magnitude = impulse_sum;

    const auto prev = std::lower_bound(previous_contact_keys_.begin(),
                                       previous_contact_keys_.end(), key);
    if (prev == previous_contact_keys_.end() || *prev != key) {
      event.begin = true;
    } else {
      event.stay = true;
    }
    contact_events_.push_back(event);
    next_previous_contacts.push_back(event);
  }

  std::sort(processed_keys.begin(), processed_keys.end());
  processed_keys.erase(
      std::unique(processed_keys.begin(), processed_keys.end()),
      processed_keys.end());

  for (std::size_t i = 0; i < previous_contact_keys_.size(); ++i) {
    const std::uint64_t key = previous_contact_keys_[i];
    if (std::binary_search(processed_keys.begin(), processed_keys.end(), key)) {
      continue;
    }
    IPhysicsBackend::ContactEvent end_event = previous_contacts_[i];
    end_event.begin = false;
    end_event.stay = false;
    end_event.end = true;
    contact_events_.push_back(end_event);
  }

  std::sort(next_previous_contacts.begin(), next_previous_contacts.end(),
            [](const auto &lhs, const auto &rhs) {
              return make_contact_key(lhs.entity_a, lhs.entity_b) <
                     make_contact_key(rhs.entity_a, rhs.entity_b);
            });
  next_previous_contacts.erase(
      std::unique(next_previous_contacts.begin(), next_previous_contacts.end(),
                  [](const auto &lhs, const auto &rhs) {
                    return make_contact_key(lhs.entity_a, lhs.entity_b) ==
                           make_contact_key(rhs.entity_a, rhs.entity_b);
                  }),
      next_previous_contacts.end());

  previous_contact_keys_.clear();
  previous_contact_keys_.reserve(next_previous_contacts.size());
  for (const auto &event : next_previous_contacts) {
    previous_contact_keys_.push_back(
        make_contact_key(event.entity_a, event.entity_b));
  }
  previous_contacts_ = std::move(next_previous_contacts);
}

} // namespace evolution::sim
