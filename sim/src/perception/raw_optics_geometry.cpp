#include "raw_optics_geometry.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/flora_v2_system.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/components/energy.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/optics.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/environment_colors.h"
#include "evolution/sim/environment/plant_spatial_query.h"
#include "evolution/sim/hot/plant_frame_query.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/temporal_bucketer.h"

namespace evolution::sim {
namespace {

// Linear albedos of the simulation's ground and leaf surfaces.
constexpr std::array<OpticalRgb, 4> kGround{{
    {0.12, 0.36, 0.12}, {0.12, 0.18, 0.12}, {0.12, 0.70, 0.12}, {0.31, 0.36, 0.35},
}};
constexpr OpticalRgb kLeaf{0.12, 0.70, 0.12};

OpticalRgb ground_albedo(const BiomeMap* biomes, const Vec3& point) {
    return biomes == nullptr ? kGround[0] : kGround[static_cast<std::size_t>(biomes->sample(point.x, point.z))];
}

struct OpticalSurface {
    double depth{std::numeric_limits<double>::infinity()};
    double coverage{1.0};
    OpticalRgb first{}, second{};
};

struct OpticalBin {
    OpticalSurface center, flank_low, flank_high;
};

}  // namespace

double optical_body_radius(const entt::registry& registry, entt::entity entity) {
    const auto* collider = registry.try_get<ColliderComponent>(entity);
    if (collider == nullptr) return 0.25;
    switch (collider->type) {
        case ShapeType::Sphere: return collider->sphere.radius;
        case ShapeType::CapsuleY: return collider->capsule.radius;
        case ShapeType::Aabb: return std::max(collider->aabb.half_extents.x, collider->aabb.half_extents.z);
    }
    return 0.25;
}

bool optical_contact_visible(const Terrain* terrain, const Vec3& from, const Vec3& to) {
    if (terrain == nullptr) return true;
    // Sample the segment between raised contact points. A terrain cell cannot be stepped over.
    const auto steps = static_cast<int>(std::ceil(2.0 * std::hypot(to.x - from.x, to.z - from.z) /
                                                  terrain->cell_size()));
    for (int i = 1; i < steps; ++i) {
        const double t = static_cast<double>(i) / steps;
        const Vec3 point = from + (to - from) * t;
        if (terrain->height(point.x, point.z) >= point.y + 0.10) return false;
    }
    return true;
}

OpticalPorts expose_contact(const OpticalGenomeV1& observer, const OpticalGenomeV1& target,
                            OpticalTickets tickets) {
    const auto rim = observer.coat();
    return expose({target.coat(-1.0), target.coat(1.0), rim, rim}, observer.red_receptor, tickets);
}

OpticalPorts expose_oral_contact(const OpticalGenomeV1& observer, const OpticalGenomeV1& target,
                                 OpticalTickets tickets, const BiomeMap* biomes,
                                 const Vec3& position, const Vec3& contact, double target_radius) {
    const Vec3 delta = contact - position;
    const double distance = std::hypot(delta.x, delta.z);
    const Vec3 lateral = distance > 1e-9 ? Vec3{-delta.z, 0.0, delta.x} * (target_radius / distance)
                                         : Vec3{0.0, 0.0, target_radius};
    const auto left = ground_albedo(biomes, contact + lateral);
    const auto right = ground_albedo(biomes, contact - lateral);
    OpticalRgb rim{};
    for (std::size_t i = 0; i < rim.size(); ++i) rim[i] = 0.5 * (left[i] + right[i]);
    return expose({target.coat(-1.0), target.coat(1.0), rim, rim}, observer.red_receptor, tickets);
}

void sample_raw_optics(SimulationContext& context, std::uint32_t interval_ticks,
                       std::uint32_t bucket_salt, std::size_t parallel_min_entities,
                       std::size_t parallel_grain_size) {
    auto& registry = context.registry();
    auto& pool = registry.storage<RawOpticsComponent>();
    const auto& scene = std::as_const(registry);
    const auto* terrain = context.world().terrain();
    const auto* biomes = context.world().biome_map();
    const auto* plants = context.world().plant_frame_table();
    const auto* plant_index = context.world().plant_spatial_index();
    const auto* creatures = context.world().creature_spatial_index();
    const auto tick = context.tick_count();
    const auto* flora_view = scene.ctx().find<FloraV2View>();
    const auto* flora = flora_view != nullptr ? flora_view->world : nullptr;
    const auto* flora_v3_view = scene.ctx().find<FloraV3View>();
    const auto* flora3 = flora_v3_view != nullptr ? flora_v3_view->world : nullptr;
    const auto* carcasses = scene.ctx().find<CarcassField*>();

    namespace bio = biomechanics_v2;
    const auto* v2 = std::as_const(registry).storage<BiomechanicsV2>();
    if (v2 != nullptr) {
        bio::Count total = 0;
        for (auto [entity, body, metabolism] : registry.view<BiomechanicsV2, MetabolismComponent>().each()) {
            body.optical_ops = 0;
            if (!pool.contains(entity)) continue;
            auto& retina = pool.get(entity);
            const auto* genome = scene.try_get<GenomeHandleComponent>(entity);
            const auto* vision = scene.try_get<VisionComponent>(entity);
            if (vision == nullptr || (retina.previous_ray_count > 0 &&
                !TemporalBucketer::entity_due(entity, genome, tick, interval_ticks, bucket_salt))) continue;
            const int want = static_cast<int>(std::min<std::size_t>(vision->num_rays, kMaxOpticalRays));
            const double elapsed = context.fixed_dt() * (retina.previous_ray_count == 0 ? 1 : interval_ticks);
            const auto grant = bio::sensory_grant(body.budget, body.shape, want, 0, elapsed);
            body.optical_ops = static_cast<std::uint32_t>(grant.debit_uJ);
            body.budget.charge_uJ -= grant.debit_uJ;
            body.heat_uJ += grant.debit_uJ;
            total += grant.debit_uJ;
            project_charge(body, metabolism);
        }
        context.world().energy_economy().record_storage_effect(EnergyFlowKind::MetabolicDissipation,
                                                               -bio::energy_units(total));
    }

    const auto sample = [&](std::size_t row) {
        const auto entity = pool.data()[row];
        const auto* vision = scene.try_get<VisionComponent>(entity);
        const auto* transform = scene.try_get<TransformComponent>(entity);
        const auto* heading = scene.try_get<HeadingComponent>(entity);
        if (vision == nullptr || transform == nullptr || heading == nullptr) return;
        auto& retina = pool.get(entity);
        const Vec3 position = transform->position;
        const double body_radius = optical_body_radius(scene, entity);
        const auto* genome = scene.try_get<GenomeHandleComponent>(entity);
        const bool refresh = retina.previous_ray_count == 0 ||
            TemporalBucketer::entity_due(entity, genome, tick, interval_ticks, bucket_salt);
        const double range = std::max(0.1, vision->max_range);
        constexpr double kPi = std::numbers::pi_v<double>;
        const auto* body = v2 != nullptr && v2->contains(entity) ? &v2->get(entity) : nullptr;
        const auto* mouth = body != nullptr ? scene.try_get<FeedingIntent>(entity) : nullptr;
        const double contact_reach = mouth != nullptr ? mouth->reach : body_radius;
        const std::size_t rays = body != nullptr ? body->optical_ops / 32 :
            std::clamp<std::size_t>(vision->num_rays, 1, kMaxOpticalRays);
        if (refresh && rays == 0) {
            retina.pools = {};
            retina.previous_ray_count = 0;
        }
        const double fov = std::clamp(vision->fov_degrees, 1.0, 360.0) * (kPi / 180.0);
        const double bin_width = fov / static_cast<double>(std::max<std::size_t>(1, rays));
        const auto angle_at = [&](std::size_t ray) {
            const int u = 2 * static_cast<int>(ray) - (static_cast<int>(rays) - 1);
            return static_cast<double>(u) * (0.5 * bin_width);
        };
        std::array<OpticalBin, kMaxOpticalRays> bins;
        if (refresh) {
            const auto cast_ground = [&](double angle) {
                const double sine = std::sin(angle);
                const double cosine = std::cos(angle);
                const Vec3 direction{heading->forward.x * cosine - heading->forward.z * sine, 0.0,
                                     heading->forward.x * sine + heading->forward.z * cosine};
                constexpr int kTerrainSteps = 8;
                for (int i = 1; i <= kTerrainSteps; ++i) {
                    const double depth = range * i / kTerrainSteps;
                    const Vec3 point = position + direction * depth;
                    if (i == kTerrainSteps || (terrain != nullptr &&
                        terrain->height(point.x, point.z) >= position.y + vision->eye_height_offset)) {
                        auto rgb = ground_albedo(biomes, point);
                        if (flora3 != nullptr) {
                            const auto cell = flora3->cell_at(point.x, point.z);
                            rgb = soil_color(static_cast<double>(flora3->cells[cell].litter));
                            for (double& band : rgb) band *= flora3->irradiance[cell];
                        } else if (flora != nullptr) {
                            const auto cell = flora->cell_at(point.x, point.z);
                            rgb = soil_color(static_cast<double>(flora->cells[cell].humus));
                            for (double& band : rgb) band *= flora->irradiance[cell];
                        }
                        return OpticalSurface{i == kTerrainSteps ? std::numeric_limits<double>::infinity() : depth,
                                              1.0, rgb, rgb};
                    }
                }
                return OpticalSurface{};
            };
            for (std::size_t ray = 0; ray < rays; ++ray) {
                const double angle = angle_at(ray);
                bins[ray] = {cast_ground(angle), cast_ground(angle - 0.5 * bin_width),
                             cast_ground(angle + 0.5 * bin_width)};
            }
        }

        const auto project = [&](const Vec3& target, double radius, const OpticalRgb& first,
                                 const OpticalRgb& second) {
            if (radius <= 0.0) return;
            const Vec3 delta = target - position;
            const double distance = std::hypot(delta.x, delta.z);
            const double depth = std::max(0.0, distance - radius);
            if (depth >= range) return;
            const double half_width = distance <= radius ? kPi : std::asin(radius / distance);
            const double bearing = std::atan2(heading->forward.x * delta.z - heading->forward.z * delta.x,
                                              heading->forward.x * delta.x + heading->forward.z * delta.z);
            if (std::abs(bearing) > 0.5 * fov + half_width) return;
            for (std::size_t ray = 0; ray < rays; ++ray) {
                const double offset = std::abs(std::remainder(bearing - angle_at(ray), 2.0 * kPi));
                if (offset > half_width + 0.5 * bin_width) continue;
                auto& bin = bins[ray];
                const double covered = std::max(0.0,
                    std::min(half_width - offset, 0.5 * bin_width) +
                    std::min(half_width + offset, 0.5 * bin_width));
                if (covered > 0.0 && depth < bin.center.depth) {
                    bin.center = {depth, covered / bin_width, first, second};
                }
                const double ray_angle = angle_at(ray);
                const auto cover_flank = [&](OpticalSurface& flank, double angle) {
                    if (depth < flank.depth && std::abs(std::remainder(bearing - angle, 2.0 * kPi)) <= half_width) {
                        flank = {depth, 1.0, first, second};
                    }
                };
                cover_flank(bin.flank_low, ray_angle - 0.5 * bin_width);
                cover_flank(bin.flank_high, ray_angle + 0.5 * bin_width);
            }
        };

        retina.plant_touch = false;
        retina.animal_touch = false;
        const auto visit_plant = [&](const Vec3& target, double radius,
                                     const OpticalRgb& rgb = kLeaf,
                                     const OpticalRgb& other_rgb = kLeaf) {
            const double dx = target.x - position.x;
            const double dz = target.z - position.z;
            const double touch = contact_reach + radius;
            if (!retina.plant_touch && dx * dx + dz * dz <= touch * touch &&
                optical_contact_visible(terrain, position, target)) {
                retina.plant_touch = true;
            }
            if (refresh) project(target, radius, rgb, other_rgb);
        };
        // A fallen fruit lies on the ground of its landing cell, held in its source seat's packet
        // slot (at most one cell away, inside the scan window below). Like a carcass it is a
        // ground object seen at any eye height. The grid does not resolve where in the cell it
        // lies, so touch uses the cell square exactly as the mouth does (browse_flora_v3).
        const auto visit_fallen = [&](const flora_v3::Packet& pack) {
            if (pack.pulp <= 0 || pack.due == flora_v3::kInGut) return;
            const int landing = flora_v3::kSlots * pack.destination;
            const Vec3 target{flora3->anchor_x(landing), position.y, flora3->anchor_z(landing)};
            const double half = 0.5 * flora3->cell_m;
            const double gap = std::hypot(std::max(0.0, std::abs(position.x - target.x) - half),
                                          std::max(0.0, std::abs(position.z - target.z) - half));
            if (!retina.plant_touch && gap <= contact_reach && optical_contact_visible(terrain, position, target)) {
                retina.plant_touch = true;
            }
            if (!refresh) return;
            // Pulp lots are grams at 1000 kg/m^3, as World::express sizes fruit on the branch.
            const double radius = std::cbrt(3.0 * pack.pulp / (4.0 * kPi * 1.0e6));
            project(target, radius, kFruitReflectance, kFruitReflectance);
        };
        if (flora3 != nullptr) {
            // A horizontal ray at eye height meets a plant only where a funded stem or a nonempty
            // band (shared +-0.08 m thickness, clipped to shoot height) crosses it, so a low eye
            // sees through a clear understorey beneath a tall crown.
            constexpr double kBandHalf = 0.08;
            const double eye = position.y + vision->eye_height_offset;
            const double extent = (refresh ? range : body_radius) + flora_v3::kMaxRadius + flora3->cell_m;
            const auto lo = flora3->cell_at(position.x - extent, position.z - extent);
            const auto hi = flora3->cell_at(position.x + extent, position.z + extent);
            for (int z = lo / flora3->width; z <= hi / flora3->width; ++z) {
                for (int x = lo % flora3->width; x <= hi % flora3->width; ++x) {
                    for (int slot = 0; slot < flora_v3::kSlots; ++slot) {
                        const int seat = flora_v3::kSlots * (z * flora3->width + x) + slot;
                        visit_fallen(flora3->packets[seat]);
                        if (flora3->plants[seat].id == 0) continue;
                        const auto& m = flora3->morphology[seat];
                        const Vec3 target{flora3->anchor_x(seat), position.y, flora3->anchor_z(seat)};
                        const double dx = target.x - position.x;
                        const double dz = target.z - position.z;
                        const double touch = contact_reach + m.crown_radius;
                        if (!retina.plant_touch && (m.leaf_area > 0.0F || m.ripe_count > 0.0F) &&
                            dx * dx + dz * dz <= touch * touch && optical_contact_visible(terrain, position, target)) {
                            retina.plant_touch = true;
                        }
                        if (!refresh) continue;
                        const double h = eye - (terrain != nullptr ? terrain->height(target.x, target.z) : 0.0);
                        if (h < 0.0 || h > m.height + kBandHalf) continue;
                        const std::array<float, flora_v3::kBands> bands{m.leaf_0, m.leaf_1, m.leaf_2, m.leaf_3,
                                                                        m.leaf_4, m.leaf_5, m.leaf_6};
                        const OpticalRgb leaf{m.leaf_r, m.leaf_g, m.leaf_b};
                        const OpticalRgb berry{m.fruit_r, m.fruit_g, m.fruit_b};
                        bool foliage = false;
                        for (int b = 0; b < flora_v3::kBands && !foliage; ++b) {
                            const double level = flora_v3::kLevels[b];
                            if (bands[b] <= 0.0F || h < level - kBandHalf ||
                                h > std::max(level, std::min(level + kBandHalf, static_cast<double>(m.height)))) continue;
                            // Area-weighted leaf and pulp at the actual fruit height.
                            const double fruit_area = m.ripe_count > 0.0F && m.fruit_height == flora_v3::kLevels[b]
                                ? kPi * m.fruit_radius * m.fruit_radius : 0.0;
                            const double fraction = fruit_area / (bands[b] + fruit_area);
                            OpticalRgb mixed{};
                            for (std::size_t band = 0; band < mixed.size(); ++band)
                                mixed[band] = leaf[band] * (1 - fraction) + berry[band] * fraction;
                            project(target, m.crown_radius, mixed, leaf);
                            foliage = true;
                        }
                        if (!foliage && m.ripe_count > 0.0F && std::abs(h - m.fruit_height) <= kBandHalf) {
                            project(target, m.fruit_radius, berry, berry);
                        }
                        if (m.stem_count > 0.0F && h <= m.height) {
                            const double radius = m.base_radius + (m.tip_radius - m.base_radius) * h / m.height;
                            OpticalRgb bark{};
                            const OpticalRgb wood{m.bark_r, m.bark_g, m.bark_b};
                            const OpticalRgb moss{m.moss_r, m.moss_g, m.moss_b};
                            for (std::size_t band = 0; band < bark.size(); ++band)
                                bark[band] = wood[band] * (1 - m.moss_fraction) + moss[band] * m.moss_fraction;
                            project(target, m.stem_count * radius, bark, bark);
                        }
                    }
                }
            }
        } else if (flora != nullptr) {
            const double extent = refresh ? range + 2.0 : body_radius + 2.0;
            const auto lo = flora->cell_at(position.x - extent, position.z - extent);
            const auto hi = flora->cell_at(position.x + extent, position.z + extent);
            for (int z = lo / flora->width; z <= hi / flora->width; ++z) {
                for (int x = lo % flora->width; x <= hi % flora->width; ++x) {
                    const auto cell = z * flora->width + x;
                    for (int slot = 0; slot < 2; ++slot) {
                        const auto seat = 2 * cell + slot;
                        const auto& shape = flora->morphology[seat];
                        if (flora->seats[seat].id == 0) continue;
                        const Vec3 target{(x + 0.5) * flora->cell_m, position.y, (z + 0.5) * flora->cell_m};
                        const double leaf_area = shape.leaf_low_m2 + shape.leaf_high_m2;
                        if (leaf_area <= 0.0 && shape.fruit_count <= 0.0) continue;
                        const OpticalRgb leaf{shape.leaf_r, shape.leaf_g, shape.leaf_b};
                        // Area-weighted fruit reflectance in the crown footprint. The
                        // two half-footprints see leaf and fruit/leaf radiance.
                        const double fruit_area = shape.fruit_count * kPi * shape.fruit_radius * shape.fruit_radius;
                        const double fraction = fruit_area / (leaf_area + fruit_area);
                        OpticalRgb mixed{};
                        for (std::size_t band = 0; band < mixed.size(); ++band)
                            mixed[band] = leaf[band] * (1 - fraction) + kFruitReflectance[band] * fraction;
                        visit_plant(target, shape.crown_radius, mixed, leaf);
                    }
                }
            }
        } else if (plants != nullptr && !plants->spatial_offsets.empty()) {
            for_each_frame_plant_in_radius(*plants, position, refresh ? range + 2.0 : body_radius + 2.0,
                [&](std::size_t other, double) {
                    const auto& plant = plants->query_state[other];
                    visit_plant(plants->query_position[other], plant.radius);
                });
        } else if (plant_index != nullptr) {
            plant_index->for_each_in_radius(registry, position, refresh ? range + 2.0 : body_radius + 2.0,
                [&](entt::entity other, double) {
                    const auto* plant = scene.try_get<PlantComponent>(other);
                    const auto* plant_transform = scene.try_get<TransformComponent>(other);
                    if (plant != nullptr && plant_transform != nullptr) visit_plant(plant_transform->position, plant->radius);
                });
        }

        if (creatures != nullptr) {
            creatures->for_each_in_radius(registry, position, refresh ? range + 2.0 : body_radius + 2.0,
                [&](entt::entity other, double distance_sq) {
                    if (other == entity) return;
                    const auto* target = scene.try_get<TransformComponent>(other);
                    if (target == nullptr) return;
                    const double radius = optical_body_radius(scene, other);
                    const double touch = contact_reach + radius;
                    if (!retina.animal_touch && distance_sq <= touch * touch &&
                        optical_contact_visible(terrain, position, target->position)) {
                        retina.animal_touch = true;
                    }
                    if (refresh) {
                        const auto* coat = scene.try_get<RawOpticsComponent>(other);
                        if (coat == nullptr) return;
                        project(target->position, radius, coat->genome.coat(-1.0), coat->genome.coat(1.0));
                    }
                }, true);
        }
        if (body != nullptr && carcasses != nullptr && *carcasses != nullptr) {
            if (const auto* corpse = (*carcasses)->nearest_within(position, refresh ? std::min(range, 4.0) : contact_reach + 0.5)) {
                const double radius = 0.06 * std::cbrt(corpse->pool.grams * .001);
                const double distance = std::hypot(position.x - corpse->position.x, position.z - corpse->position.z);
                if (distance <= contact_reach + radius) retina.animal_touch = true;
                if (refresh) project(corpse->position, radius, {0.35, 0.09, 0.06}, {0.35, 0.09, 0.06});
            }
        }
        if (!refresh) return;

        retina.pools = {};
        for (std::size_t ray = 0; ray < rays; ++ray) {
            const auto& bin = bins[ray];
            OpticalRgb surround{};
            for (std::size_t i = 0; i < surround.size(); ++i) {
                const double low = 0.5 * (bin.flank_low.first[i] + bin.flank_low.second[i]);
                const double high = 0.5 * (bin.flank_high.first[i] + bin.flank_high.second[i]);
                surround[i] = 0.5 * (low + high);
            }
            const OpticalFootprintV1 footprint{
                bin.center.first, bin.center.second, surround,
                retina.previous_ray_count == rays ? retina.retina[ray] : surround,
                bin.center.coverage, 1.0 / static_cast<double>(rays),
            };
            const auto tickets = optical_tickets(retina.ticket_seed, tick, std::min(ray, rays - 1 - ray));
            pool_optical_ray(retina.pools, expose(footprint, retina.genome.red_receptor, tickets), ray, rays);
            retina.retina[ray] = footprint.first_radiance();
        }
        retina.previous_ray_count = static_cast<std::uint32_t>(rays);
    };

    auto* jobs = context.jobs();
    if (jobs != nullptr && jobs->worker_count() > 0 && pool.size() >= parallel_min_entities) {
        jobs->parallel_for(pool.size(), parallel_grain_size, sample);
    } else {
        for (std::size_t row = 0; row < pool.size(); ++row) sample(row);
    }
}

}  // namespace evolution::sim
