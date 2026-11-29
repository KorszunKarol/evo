#include "raw_optics_geometry.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/flora_v3_system.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/optics.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/environment_colors.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/temporal_bucketer.h"

namespace evolution::sim {
namespace {

// Linear albedos of the simulation's ground and leaf surfaces.
constexpr std::array<OpticalRgb, 4> kGround{{
    {0.12, 0.36, 0.12}, {0.12, 0.18, 0.12}, {0.12, 0.70, 0.12}, {0.31, 0.36, 0.35},
}};

constexpr double kPi = std::numbers::pi_v<double>;
constexpr double kTwoPi = 2.0 * kPi;
constexpr double kCreatureGridCell = 4.0;
constexpr double kInvCreatureGridCell = 1.0 / kCreatureGridCell;
constexpr std::size_t kMaxFlatCreatureCells = 262144;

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

struct OpticalCreature {
    double x{0.0}, y{0.0}, z{0.0};
    double radius{0.25};
    OpticalRgb coat_low{};
    OpticalRgb coat_high{};
    entt::entity entity{entt::null};
    std::uint8_t has_coat{0};
};

struct OpticalFallen {
    double x{0.0}, z{0.0}, radius{0.0};
    int landing_cell{0};
};

struct RawOpticsScratch {
    // Cached static FloraV3 cell terrain elevations and anchor coordinates.
    const flora_v3::World* cached_flora{nullptr};
    const Terrain* cached_terrain{nullptr};
    int flora_w{0};
    int flora_d{0};
    double flora_cell_m{0.0};
    std::vector<double> cell_anchor_x;
    std::vector<double> cell_anchor_z;
    std::vector<double> cell_ground_y;

    // Round-cached per-cell occupancy mask (bit 0/1: plant slots, bit 2: fallen fruit),
    // per-cell max plant height upper bound, and sparse active fallen-fruit seat list
    // (rebuilt once per FloraV3 round = every 30 ticks).
    int cached_flora_round{-1};
    std::vector<std::uint8_t> cell_occ_mask;
    std::vector<float> cell_max_height;
    std::vector<int> active_packet_seats;
    std::vector<int> active_packet_pulp;
    std::vector<OpticalFallen> fallen_tmp;
    std::vector<OpticalFallen> fallen_sorted;
    std::vector<std::uint32_t> fallen_offsets;
    std::vector<std::uint32_t> fallen_cursor;
    bool has_fallen{false};

    // Per-tick flat counting-sort creature optical grid.
    std::vector<OpticalCreature> creatures_tmp;
    std::vector<int> creature_cell_ix;
    std::vector<int> creature_cell_iz;
    std::vector<OpticalCreature> creatures_sorted;
    std::vector<std::uint32_t> creature_offsets;
    std::vector<std::uint32_t> creature_cursor;
    int grid_min_ix{0}, grid_max_ix{-1}, grid_w{0};
    int grid_min_iz{0}, grid_max_iz{-1}, grid_d{0};
    double max_creature_radius{0.25};
    bool use_flat_creature_grid{false};

    void ensure_flora_terrain_cache(const flora_v3::World* flora3, const Terrain* terrain) {
        if (flora3 == nullptr) return;
        if (cached_flora == flora3 && cached_terrain == terrain &&
            flora_w == flora3->width && flora_d == flora3->depth &&
            flora_cell_m == flora3->cell_m) {
            return;
        }
        cached_flora = flora3;
        cached_terrain = terrain;
        cached_flora_round = -1;
        flora_w = flora3->width;
        flora_d = flora3->depth;
        flora_cell_m = flora3->cell_m;
        cell_anchor_x.resize(static_cast<std::size_t>(std::max(0, flora_w)));
        cell_anchor_z.resize(static_cast<std::size_t>(std::max(0, flora_d)));
        for (int x = 0; x < flora_w; ++x) cell_anchor_x[static_cast<std::size_t>(x)] = (x + 0.5) * flora_cell_m;
        for (int z = 0; z < flora_d; ++z) cell_anchor_z[static_cast<std::size_t>(z)] = (z + 0.5) * flora_cell_m;
        const std::size_t n_cells = static_cast<std::size_t>(std::max(0, flora_w)) *
                                    static_cast<std::size_t>(std::max(0, flora_d));
        cell_ground_y.resize(n_cells);
        if (terrain == nullptr) {
            std::fill(cell_ground_y.begin(), cell_ground_y.end(), 0.0);
        } else {
            for (int z = 0; z < flora_d; ++z) {
                const double az = cell_anchor_z[static_cast<std::size_t>(z)];
                const std::size_t row = static_cast<std::size_t>(z) * static_cast<std::size_t>(flora_w);
                for (int x = 0; x < flora_w; ++x) {
                    cell_ground_y[row + static_cast<std::size_t>(x)] =
                        terrain->height(cell_anchor_x[static_cast<std::size_t>(x)], az);
                }
            }
        }
    }

    void build_flora_caches(const flora_v3::World* flora3) {
        if (flora3 == nullptr || flora_w <= 0 || flora_d <= 0) {
            has_fallen = false;
            return;
        }
        const int n_cells = flora_w * flora_d;
        const std::size_t nc = static_cast<std::size_t>(n_cells);
        const bool full_rescan = (flora3->round == 0 || cached_flora_round != flora3->round ||
                                  cell_occ_mask.size() != nc);
        bool fallen_dirty = full_rescan;
        if (full_rescan) {
            cached_flora_round = flora3->round;
            cell_occ_mask.assign(nc, 0U);
            cell_max_height.assign(nc, 0.0F);
            active_packet_seats.clear();
            active_packet_pulp.clear();
            const std::size_t n_seats = flora3->plants.size();
            for (int cell = 0; cell < n_cells; ++cell) {
                std::uint8_t mask = 0U;
                float max_h = 0.0F;
                const int base = flora_v3::kSlots * cell;
                for (int slot = 0; slot < flora_v3::kSlots; ++slot) {
                    const int seat = base + slot;
                    if (static_cast<std::size_t>(seat) < n_seats && flora3->plants[seat].id != 0) {
                        mask |= static_cast<std::uint8_t>(1U << slot);
                        const auto& m = flora3->morphology[seat];
                        max_h = std::max(max_h, std::max(m.height, m.fruit_height));
                    }
                }
                cell_occ_mask[static_cast<std::size_t>(cell)] = mask;
                cell_max_height[static_cast<std::size_t>(cell)] = max_h;
            }
            const std::size_t n_packs = flora3->packets.size();
            for (std::size_t seat = 0; seat < n_packs; ++seat) {
                const auto& pack = flora3->packets[seat];
                if (pack.pulp > 0 && pack.due != flora_v3::kInGut &&
                    pack.destination >= 0 && pack.destination < n_cells) {
                    active_packet_seats.push_back(static_cast<int>(seat));
                    active_packet_pulp.push_back(pack.pulp);
                    cell_occ_mask[static_cast<std::size_t>(pack.destination)] |= 4U;
                }
            }
        } else if (!active_packet_seats.empty()) {
            for (std::size_t i = 0; i < active_packet_seats.size(); ++i) {
                const auto& pack = flora3->packets[static_cast<std::size_t>(active_packet_seats[i])];
                if (pack.pulp != active_packet_pulp[i] || pack.due == flora_v3::kInGut) {
                    fallen_dirty = true;
                    break;
                }
            }
        }

        if (!fallen_dirty) return;
        fallen_tmp.clear();
        has_fallen = false;
        if (active_packet_seats.empty()) return;
        std::size_t kept = 0;
        for (std::size_t i = 0; i < active_packet_seats.size(); ++i) {
            const int seat = active_packet_seats[i];
            const auto& pack = flora3->packets[static_cast<std::size_t>(seat)];
            if (pack.pulp <= 0 || pack.due == flora_v3::kInGut ||
                pack.destination < 0 || pack.destination >= n_cells) {
                continue;
            }
            active_packet_seats[kept] = seat;
            active_packet_pulp[kept] = pack.pulp;
            ++kept;
            const int dx = pack.destination % flora_w;
            const int dz = pack.destination / flora_w;
            fallen_tmp.push_back(OpticalFallen{
                cell_anchor_x[static_cast<std::size_t>(dx)],
                cell_anchor_z[static_cast<std::size_t>(dz)],
                std::cbrt(3.0 * pack.pulp / (4.0 * kPi * 1.0e6)),
                pack.destination,
            });
        }
        active_packet_seats.resize(kept);
        active_packet_pulp.resize(kept);
        if (fallen_tmp.empty()) return;
        has_fallen = true;
        if (fallen_offsets.size() != nc + 1) {
            fallen_offsets.assign(nc + 1, 0U);
        } else {
            std::fill(fallen_offsets.begin(), fallen_offsets.end(), 0U);
        }
        for (const auto& f : fallen_tmp) {
            ++fallen_offsets[static_cast<std::size_t>(f.landing_cell) + 1];
        }
        for (std::size_t i = 0; i < nc; ++i) {
            fallen_offsets[i + 1] += fallen_offsets[i];
        }
        fallen_cursor.assign(fallen_offsets.begin(), fallen_offsets.begin() + static_cast<std::ptrdiff_t>(nc));
        fallen_sorted.resize(fallen_tmp.size());
        for (const auto& f : fallen_tmp) {
            const auto pos = fallen_cursor[static_cast<std::size_t>(f.landing_cell)]++;
            fallen_sorted[pos] = f;
        }
    }

    void build_creature_grid(const entt::registry& scene,
                             const entt::storage_for_t<const TransformComponent>* transforms,
                             const entt::storage_for_t<const MetabolismComponent>* metabolisms,
                             const entt::storage_for_t<const ColliderComponent>* colliders,
                             const entt::storage_for_t<const RawOpticsComponent>* optics_pool) {
        creatures_tmp.clear();
        creature_cell_ix.clear();
        creature_cell_iz.clear();
        creatures_sorted.clear();
        use_flat_creature_grid = false;
        max_creature_radius = 0.25;
        grid_min_ix = 0;
        grid_max_ix = -1;
        grid_min_iz = 0;
        grid_max_iz = -1;
        grid_w = 0;
        grid_d = 0;
        if (transforms == nullptr || metabolisms == nullptr || transforms->empty() || metabolisms->empty()) {
            return;
        }

        const auto radius_of = [&](entt::entity e) noexcept -> double {
            if (colliders == nullptr || !colliders->contains(e)) return 0.25;
            const auto& collider = colliders->get(e);
            switch (collider.type) {
                case ShapeType::Sphere: return collider.sphere.radius;
                case ShapeType::CapsuleY: return collider.capsule.radius;
                case ShapeType::Aabb: return std::max(collider.aabb.half_extents.x, collider.aabb.half_extents.z);
            }
            return 0.25;
        };

        const std::size_t reserve_n = std::min(transforms->size(), metabolisms->size());
        creatures_tmp.reserve(reserve_n);
        creature_cell_ix.reserve(reserve_n);
        creature_cell_iz.reserve(reserve_n);

        int min_ix = std::numeric_limits<int>::max();
        int max_ix = std::numeric_limits<int>::min();
        int min_iz = std::numeric_limits<int>::max();
        int max_iz = std::numeric_limits<int>::min();

        const bool iterate_transforms = transforms->size() <= metabolisms->size();
        const auto visit_entity = [&](entt::entity e) {
            const auto& tr = transforms->get(e);
            const Vec3& p = tr.position;
            if (!std::isfinite(p.x) || !std::isfinite(p.z)) return;
            const double r = radius_of(e);
            max_creature_radius = std::max(max_creature_radius, r);
            OpticalCreature oc{};
            oc.x = p.x;
            oc.y = p.y;
            oc.z = p.z;
            oc.radius = r;
            oc.entity = e;
            if (optics_pool != nullptr && optics_pool->contains(e)) {
                const auto& g = optics_pool->get(e).genome;
                oc.coat_low = g.coat(-1.0);
                oc.coat_high = g.coat(1.0);
                oc.has_coat = 1;
            }
            const int ix = static_cast<int>(std::floor(p.x * kInvCreatureGridCell));
            const int iz = static_cast<int>(std::floor(p.z * kInvCreatureGridCell));
            min_ix = std::min(min_ix, ix);
            max_ix = std::max(max_ix, ix);
            min_iz = std::min(min_iz, iz);
            max_iz = std::max(max_iz, iz);
            creatures_tmp.push_back(oc);
            creature_cell_ix.push_back(ix);
            creature_cell_iz.push_back(iz);
        };

        if (iterate_transforms) {
            const auto* entities = transforms->data();
            const std::size_t n = transforms->size();
            for (std::size_t i = 0; i < n; ++i) {
                const entt::entity e = entities[i];
                if (scene.valid(e) && metabolisms->contains(e)) visit_entity(e);
            }
        } else {
            const auto* entities = metabolisms->data();
            const std::size_t n = metabolisms->size();
            for (std::size_t i = 0; i < n; ++i) {
                const entt::entity e = entities[i];
                if (scene.valid(e) && transforms->contains(e)) visit_entity(e);
            }
        }

        if (creatures_tmp.empty()) return;

        const std::int64_t span_x = static_cast<std::int64_t>(max_ix) - static_cast<std::int64_t>(min_ix) + 1;
        const std::int64_t span_z = static_cast<std::int64_t>(max_iz) - static_cast<std::int64_t>(min_iz) + 1;
        if (span_x <= 0 || span_z <= 0 ||
            static_cast<std::uint64_t>(span_x) * static_cast<std::uint64_t>(span_z) > kMaxFlatCreatureCells) {
            // Pathological extreme-coordinate test fallback: keep flat contiguous list sorted by entity id.
            creatures_sorted = creatures_tmp;
            std::sort(creatures_sorted.begin(), creatures_sorted.end(),
                      [](const OpticalCreature& a, const OpticalCreature& b) {
                          return entt::to_integral(a.entity) < entt::to_integral(b.entity);
                      });
            use_flat_creature_grid = false;
            return;
        }

        grid_min_ix = min_ix;
        grid_max_ix = max_ix;
        grid_min_iz = min_iz;
        grid_max_iz = max_iz;
        grid_w = static_cast<int>(span_x);
        grid_d = static_cast<int>(span_z);
        const std::size_t n_cells = static_cast<std::size_t>(grid_w) * static_cast<std::size_t>(grid_d);

        creature_offsets.assign(n_cells + 1, 0U);
        const std::size_t n = creatures_tmp.size();
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t c = static_cast<std::size_t>(creature_cell_iz[i] - grid_min_iz) *
                                      static_cast<std::size_t>(grid_w) +
                                  static_cast<std::size_t>(creature_cell_ix[i] - grid_min_ix);
            ++creature_offsets[c + 1];
        }
        for (std::size_t c = 0; c < n_cells; ++c) {
            creature_offsets[c + 1] += creature_offsets[c];
        }
        creature_cursor.assign(creature_offsets.begin(),
                               creature_offsets.begin() + static_cast<std::ptrdiff_t>(n_cells));
        creatures_sorted.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t c = static_cast<std::size_t>(creature_cell_iz[i] - grid_min_iz) *
                                      static_cast<std::size_t>(grid_w) +
                                  static_cast<std::size_t>(creature_cell_ix[i] - grid_min_ix);
            creatures_sorted[creature_cursor[c]++] = creatures_tmp[i];
        }
        // Deterministic entity-id order within each cell guarantees exact tie-breaking across worker counts.
        for (std::size_t c = 0; c < n_cells; ++c) {
            const auto begin = creature_offsets[c];
            const auto end = creature_offsets[c + 1];
            if (end - begin > 1) {
                std::sort(creatures_sorted.begin() + static_cast<std::ptrdiff_t>(begin),
                          creatures_sorted.begin() + static_cast<std::ptrdiff_t>(end),
                          [](const OpticalCreature& a, const OpticalCreature& b) {
                              return entt::to_integral(a.entity) < entt::to_integral(b.entity);
                          });
            }
        }
        use_flat_creature_grid = true;
    }
};

// Visit cells of concentric Chebyshev ring `ring` around (cx, cz) clipped to [min_x..max_x] x [min_z..max_z]
// in strict deterministic order.
template <typename CellFn>
void for_each_ring_cell(int cx, int cz, int ring, int min_x, int max_x, int min_z, int max_z, CellFn&& fn) {
    if (ring == 0) {
        if (cx >= min_x && cx <= max_x && cz >= min_z && cz <= max_z) {
            fn(cx, cz);
        }
        return;
    }
    const int x0 = std::max(min_x, cx - ring);
    const int x1 = std::min(max_x, cx + ring);
    const int z_top = cz - ring;
    if (z_top >= min_z && z_top <= max_z && x0 <= x1) {
        for (int x = x0; x <= x1; ++x) fn(x, z_top);
    }
    const int z_bot = cz + ring;
    if (z_bot >= min_z && z_bot <= max_z && x0 <= x1) {
        for (int x = x0; x <= x1; ++x) fn(x, z_bot);
    }
    const int z0 = std::max(min_z, cz - ring + 1);
    const int z1 = std::min(max_z, cz + ring - 1);
    if (z0 <= z1) {
        const int x_left = cx - ring;
        if (x_left >= min_x && x_left <= max_x) {
            for (int z = z0; z <= z1; ++z) fn(x_left, z);
        }
        const int x_right = cx + ring;
        if (x_right >= min_x && x_right <= max_x) {
            for (int z = z0; z <= z1; ++z) fn(x_right, z);
        }
    }
}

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
    if (pool.empty()) return;

    const auto& scene = std::as_const(registry);
    const auto* terrain = context.world().terrain();
    const auto* biomes = context.world().biome_map();
    const auto* creatures_index = context.world().creature_spatial_index();
    const auto tick = context.tick_count();
    const auto* flora_v3_view = scene.ctx().find<FloraV3View>();
    const auto* flora3 = flora_v3_view != nullptr ? flora_v3_view->world : nullptr;
    const auto* carcasses = scene.ctx().find<CarcassField*>();

    // Hoist all EnTT storage pointers once outside both serial and parallel loops.
    const auto* visions = scene.storage<VisionComponent>();
    const auto* transforms = scene.storage<TransformComponent>();
    const auto* headings = scene.storage<HeadingComponent>();
    const auto* colliders = scene.storage<ColliderComponent>();
    const auto* genomes = scene.storage<GenomeHandleComponent>();
    const auto* intents = scene.storage<FeedingIntent>();
    const auto* metabolisms = scene.storage<MetabolismComponent>();
    const auto* v2 = scene.storage<BiomechanicsV2>();

    namespace bio = biomechanics_v2;
    if (v2 != nullptr) {
        bio::Count total = 0;
        for (auto [entity, body, metabolism] : registry.view<BiomechanicsV2, MetabolismComponent>().each()) {
            body.optical_ops = 0;
            if (!pool.contains(entity)) continue;
            auto& retina = pool.get(entity);
            const auto* genome = genomes != nullptr && genomes->contains(entity) ? &genomes->get(entity) : nullptr;
            const auto* vision = visions != nullptr && visions->contains(entity) ? &visions->get(entity) : nullptr;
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

    auto& scratch = registry.ctx().contains<RawOpticsScratch>()
        ? registry.ctx().get<RawOpticsScratch>()
        : registry.ctx().emplace<RawOpticsScratch>();
    scratch.ensure_flora_terrain_cache(flora3, terrain);
    scratch.build_flora_caches(flora3);
    if (creatures_index != nullptr) {
        scratch.build_creature_grid(scene, transforms, metabolisms, colliders, &pool);
    }

    const auto radius_of = [&](entt::entity e) noexcept -> double {
        if (colliders == nullptr || !colliders->contains(e)) return 0.25;
        const auto& collider = colliders->get(e);
        switch (collider.type) {
            case ShapeType::Sphere: return collider.sphere.radius;
            case ShapeType::CapsuleY: return collider.capsule.radius;
            case ShapeType::Aabb: return std::max(collider.aabb.half_extents.x, collider.aabb.half_extents.z);
        }
        return 0.25;
    };

    const auto sample = [&](std::size_t row) {
        const auto entity = pool.data()[row];
        if (visions == nullptr || transforms == nullptr || headings == nullptr ||
            !visions->contains(entity) || !transforms->contains(entity) || !headings->contains(entity)) {
            return;
        }
        const auto& vision = visions->get(entity);
        const auto& transform = transforms->get(entity);
        const auto& heading = headings->get(entity);
        auto& retina = pool.get(entity);

        const Vec3 position = transform.position;
        const double body_radius = radius_of(entity);
        const auto* genome = genomes != nullptr && genomes->contains(entity) ? &genomes->get(entity) : nullptr;
        const bool refresh = retina.previous_ray_count == 0 ||
            TemporalBucketer::entity_due(entity, genome, tick, interval_ticks, bucket_salt);
        const double range = std::max(0.1, vision.max_range);
        const auto* body = v2 != nullptr && v2->contains(entity) ? &v2->get(entity) : nullptr;
        const auto* mouth = (body != nullptr && intents != nullptr && intents->contains(entity))
            ? &intents->get(entity) : nullptr;
        const double contact_reach = mouth != nullptr ? mouth->reach : body_radius;
        const std::size_t rays = body != nullptr ? body->optical_ops / 32 :
            std::clamp<std::size_t>(vision.num_rays, 1, kMaxOpticalRays);
        if (refresh && rays == 0) {
            retina.pools = {};
            retina.previous_ray_count = 0;
        }
        const bool do_project = refresh && rays > 0;
        const double fov = std::clamp(vision.fov_degrees, 1.0, 360.0) * (kPi / 180.0);
        const double half_fov = 0.5 * fov;
        const double bin_width = fov / static_cast<double>(std::max<std::size_t>(1, rays));
        const double inv_bin_width = 1.0 / bin_width;
        const double half_bin = 0.5 * bin_width;
        const double start_angle = -0.5 * static_cast<double>(std::max<std::size_t>(1, rays) - 1) * bin_width;
        const double cos_hf = std::cos(half_fov);
        const double sin_hf = std::sin(half_fov);
        const double cos_hf_sq = cos_hf * cos_hf;
        const double r_margin_scale = cos_hf + sin_hf;
        const double fx = heading.forward.x;
        const double fz = heading.forward.z;
        const bool forward_cone_cull = cos_hf >= 0.0;

        std::array<OpticalBin, kMaxOpticalRays> bins;
        double farthest_open_depth = range;
        double farthest_left_depth = range;
        double farthest_right_depth = range;
        const std::size_t mid_ray = rays / 2;
        auto recompute_farthest_open = [&]() noexcept {
            double ml = 0.0;
            double mr = 0.0;
            for (std::size_t r = 0; r < rays; ++r) {
                const auto& b = bins[r];
                const double bd = std::max({b.center.depth, b.flank_low.depth, b.flank_high.depth});
                if (r < mid_ray) {
                    ml = std::max(ml, bd);
                } else if (r > mid_ray || (rays & 1U) == 0U) {
                    mr = std::max(mr, bd);
                } else {
                    ml = std::max(ml, bd);
                    mr = std::max(mr, bd);
                }
            }
            farthest_left_depth = std::min(range, ml);
            farthest_right_depth = std::min(range, mr);
            farthest_open_depth = std::max(farthest_left_depth, farthest_right_depth);
        };

        if (do_project) {
            const double eye_y = position.y + vision.eye_height_offset;
            const auto cast_ground_dir = [&](double dx_dir, double dz_dir) {
                constexpr int kTerrainSteps = 8;
                constexpr double kInvSteps = 1.0 / kTerrainSteps;
                for (int i = 1; i <= kTerrainSteps; ++i) {
                    const double depth = range * (static_cast<double>(i) * kInvSteps);
                    const Vec3 point{position.x + dx_dir * depth, position.y, position.z + dz_dir * depth};
                    if (i == kTerrainSteps || (terrain != nullptr &&
                        terrain->height(point.x, point.z) >= eye_y)) {
                        auto rgb = ground_albedo(biomes, point);
                        if (flora3 != nullptr) {
                            const auto cell = flora3->cell_at(point.x, point.z);
                            rgb = soil_color(static_cast<double>(flora3->cells[cell].litter));
                            const double irr = flora3->irradiance[cell];
                            rgb[0] *= irr;
                            rgb[1] *= irr;
                            rgb[2] *= irr;
                        }
                        return OpticalSurface{i == kTerrainSteps ? std::numeric_limits<double>::infinity() : depth,
                                              1.0, rgb, rgb};
                    }
                }
                return OpticalSurface{};
            };

            // Cast 2*rays + 1 unique angles using rotation recurrence (sharing flanks between adjacent rays).
            const double first_edge_angle = start_angle - half_bin;
            double c = std::cos(first_edge_angle);
            double s = std::sin(first_edge_angle);
            const double dc = std::cos(half_bin);
            const double ds = std::sin(half_bin);

            auto dir_from = [&](double ca, double sa) noexcept {
                return std::pair<double, double>{fx * ca - fz * sa, fx * sa + fz * ca};
            };
            auto step_angle = [&]() noexcept {
                const double nc = c * dc - s * ds;
                const double ns = s * dc + c * ds;
                c = nc;
                s = ns;
            };

            auto [edx, edz] = dir_from(c, s);
            OpticalSurface prev_edge = cast_ground_dir(edx, edz);
            for (std::size_t ray = 0; ray < rays; ++ray) {
                step_angle();
                auto [cdx, cdz] = dir_from(c, s);
                OpticalSurface center = cast_ground_dir(cdx, cdz);
                step_angle();
                auto [ndx, ndz] = dir_from(c, s);
                OpticalSurface next_edge = cast_ground_dir(ndx, ndz);
                bins[ray] = {center, prev_edge, next_edge};
                prev_edge = next_edge;
            }
            recompute_farthest_open();
        }

        const auto project_xz = [&](double tx, double tz, double radius,
                                    const OpticalRgb& first, const OpticalRgb& second) {
            if (radius <= 0.0) return;
            const double dx = tx - position.x;
            const double dz = tz - position.z;
            const double dist_sq = dx * dx + dz * dz;
            const double lat_d = fx * dz - fz * dx;
            const double side_open = lat_d < -radius ? farthest_left_depth
                                   : (lat_d > radius ? farthest_right_depth : farthest_open_depth);
            const double max_d = side_open + radius;
            if (dist_sq >= max_d * max_d) return;

            const double fwd_d = fx * dx + fz * dz;
            if (forward_cone_cull && dist_sq > radius * radius) {
                const double shifted = fwd_d + r_margin_scale * radius;
                if (shifted < 0.0 || shifted * shifted < cos_hf_sq * dist_sq) return;
            }

            const double distance = std::sqrt(dist_sq);
            const double depth = std::max(0.0, distance - radius);
            if (depth >= side_open) return;

            const double half_width = distance <= radius ? kPi : std::asin(radius / distance);
            const double bearing = std::atan2(lat_d, fwd_d);
            if (std::abs(bearing) > half_fov + half_width) return;

            const double span = half_width + half_bin;
            const auto update_interval = [&](double b) {
                const int r_lo = std::max(0, static_cast<int>(std::ceil((b - span - start_angle) * inv_bin_width - 1e-12)));
                const int r_hi = std::min(static_cast<int>(rays) - 1,
                                          static_cast<int>(std::floor((b + span - start_angle) * inv_bin_width + 1e-12)));
                bool need_recompute = false;
                for (int r = r_lo; r <= r_hi; ++r) {
                    const double ray_angle = start_angle + static_cast<double>(r) * bin_width;
                    const double diff = b - ray_angle;
                    const double offset = std::abs(diff);
                    if (offset > span) continue;
                    auto& bin = bins[static_cast<std::size_t>(r)];
                    const double ref_open = (static_cast<std::size_t>(r) < mid_ray)
                        ? farthest_left_depth
                        : ((static_cast<std::size_t>(r) > mid_ray || (rays & 1U) == 0U)
                               ? farthest_right_depth : farthest_open_depth);
                    const double covered = std::max(0.0,
                        std::min(half_width - offset, half_bin) +
                        std::min(half_width + offset, half_bin));
                    if (covered > 0.0 && depth < bin.center.depth) {
                        if (bin.center.depth >= ref_open - 1e-12) need_recompute = true;
                        bin.center = {depth, covered * inv_bin_width, first, second};
                    }
                    if (depth < bin.flank_low.depth && std::abs(diff + half_bin) <= half_width) {
                        if (bin.flank_low.depth >= ref_open - 1e-12) need_recompute = true;
                        bin.flank_low = {depth, 1.0, first, second};
                    }
                    if (depth < bin.flank_high.depth && std::abs(diff - half_bin) <= half_width) {
                        if (bin.flank_high.depth >= ref_open - 1e-12) need_recompute = true;
                        bin.flank_high = {depth, 1.0, first, second};
                    }
                }
                if (need_recompute) {
                    recompute_farthest_open();
                }
            };
            update_interval(bearing);
            if (bearing + span > kPi) update_interval(bearing - kTwoPi);
            if (bearing - span < -kPi) update_interval(bearing + kTwoPi);
        };

        retina.plant_touch = false;
        retina.animal_touch = false;

        // 1. Creatures first: cache-hot 48B structs in concentric Chebyshev rings.
        //    In dense crowds this quickly tightens farthest_open_depth before the flora scan.
        if (creatures_index != nullptr && !scratch.creatures_sorted.empty()) {
            const double search_r = do_project ? (range + 2.0) : (body_radius + 2.0);
            const double search_r_sq = search_r * search_r;
            const double max_cr = scratch.max_creature_radius;

            const auto visit_creature = [&](const OpticalCreature& oc) {
                if (oc.entity == entity) return;
                const double dx = oc.x - position.x;
                const double dy = oc.y - position.y;
                const double dz = oc.z - position.z;
                const double dist3_sq = dx * dx + dy * dy + dz * dz;
                if (dist3_sq > search_r_sq) return;
                const double touch = contact_reach + oc.radius;
                if (!retina.animal_touch && dist3_sq <= touch * touch &&
                    optical_contact_visible(terrain, position, Vec3{oc.x, oc.y, oc.z})) {
                    retina.animal_touch = true;
                }
                if (do_project && oc.has_coat) {
                    project_xz(oc.x, oc.z, oc.radius, oc.coat_low, oc.coat_high);
                }
            };

            if (scratch.use_flat_creature_grid) {
                const int obs_ix = static_cast<int>(std::floor(position.x * kInvCreatureGridCell));
                const int obs_iz = static_cast<int>(std::floor(position.z * kInvCreatureGridCell));
                const int min_ix = std::max(scratch.grid_min_ix,
                    static_cast<int>(std::floor((position.x - search_r) * kInvCreatureGridCell)));
                const int max_ix = std::min(scratch.grid_max_ix,
                    static_cast<int>(std::floor((position.x + search_r) * kInvCreatureGridCell)));
                const int min_iz = std::max(scratch.grid_min_iz,
                    static_cast<int>(std::floor((position.z - search_r) * kInvCreatureGridCell)));
                const int max_iz = std::min(scratch.grid_max_iz,
                    static_cast<int>(std::floor((position.z + search_r) * kInvCreatureGridCell)));

                if (min_ix <= max_ix && min_iz <= max_iz) {
                    const int max_ring = std::max({std::abs(obs_ix - min_ix), std::abs(max_ix - obs_ix),
                                                   std::abs(obs_iz - min_iz), std::abs(max_iz - obs_iz)});
                    const double touch_limit = contact_reach + max_cr;
                    for (int ring = 0; ring <= max_ring; ++ring) {
                        const double ring_min_dist = ring <= 1 ? 0.0 : static_cast<double>(ring - 1) * kCreatureGridCell;
                        if (!do_project) {
                            if (retina.animal_touch || ring_min_dist > touch_limit) break;
                        } else if (ring_min_dist > touch_limit && ring_min_dist - max_cr >= farthest_open_depth) {
                            break;
                        }
                        for_each_ring_cell(obs_ix, obs_iz, ring, min_ix, max_ix, min_iz, max_iz,
                            [&](int ix, int iz) {
                                const std::size_t c = static_cast<std::size_t>(iz - scratch.grid_min_iz) *
                                                          static_cast<std::size_t>(scratch.grid_w) +
                                                      static_cast<std::size_t>(ix - scratch.grid_min_ix);
                                const auto begin = scratch.creature_offsets[c];
                                const auto end = scratch.creature_offsets[c + 1];
                                for (std::uint32_t k = begin; k < end; ++k) {
                                    visit_creature(scratch.creatures_sorted[k]);
                                    if (!do_project && retina.animal_touch) return;
                                }
                            });
                    }
                }
            } else {
                for (const auto& oc : scratch.creatures_sorted) {
                    visit_creature(oc);
                    if (!do_project && retina.animal_touch) break;
                }
            }
        }

        // 2. Carcasses (skip on !do_project when animal_touch is already true).
        if (body != nullptr && carcasses != nullptr && *carcasses != nullptr &&
            (do_project || !retina.animal_touch)) {
            if (const auto* corpse = (*carcasses)->nearest_within(
                    position, do_project ? std::min(range, 4.0) : contact_reach + 0.5)) {
                const double radius = 0.06 * std::cbrt(corpse->pool.grams * .001);
                const double dx = position.x - corpse->position.x;
                const double dz = position.z - corpse->position.z;
                const double touch = contact_reach + radius;
                if (dx * dx + dz * dz <= touch * touch) retina.animal_touch = true;
                if (do_project) project_xz(corpse->position.x, corpse->position.z, radius,
                                           {0.35, 0.09, 0.06}, {0.35, 0.09, 0.06});
            }
        }

        // 3. FloraV3 plants + active fallen fruit in concentric Chebyshev rings with cell-level
        //    precomputed ground_y, FOV cone culling, and z-buffer ring early-exit.
        if (flora3 != nullptr && scratch.flora_w > 0 && scratch.flora_d > 0) {
            constexpr double kBandHalf = 0.08;
            const double eye = position.y + vision.eye_height_offset;
            const double cell_m = flora3->cell_m;
            const double half_cell = 0.5 * cell_m;
            const double max_plant_r = static_cast<double>(flora_v3::kMaxRadius);
            const double pad = max_plant_r + cell_m;
            const double touch_limit = contact_reach + max_plant_r + half_cell;
            const int fw = scratch.flora_w;

            // Tight FOV-sector AABB unioned with contact-touch box (cuts scanned cells ~2x when FOV < 180 deg).
            double box_min_x = position.x - touch_limit;
            double box_max_x = position.x + touch_limit;
            double box_min_z = position.z - touch_limit;
            double box_max_z = position.z + touch_limit;
            if (do_project) {
                const double vis_r = farthest_open_depth;
                const double vis_pad = vis_r + pad;
                if (!forward_cone_cull) {
                    box_min_x = position.x - vis_pad;
                    box_max_x = position.x + vis_pad;
                    box_min_z = position.z - vis_pad;
                    box_max_z = position.z + vis_pad;
                } else {
                    const auto include_dir = [&](double dx_dir, double dz_dir) {
                        const double ex = position.x + dx_dir * vis_r;
                        const double ez = position.z + dz_dir * vis_r;
                        box_min_x = std::min(box_min_x, ex - pad);
                        box_max_x = std::max(box_max_x, ex + pad);
                        box_min_z = std::min(box_min_z, ez - pad);
                        box_max_z = std::max(box_max_z, ez + pad);
                    };
                    // Left/right sector edges + forward centerline.
                    include_dir(fx * cos_hf + fz * sin_hf, -fx * sin_hf + fz * cos_hf);
                    include_dir(fx * cos_hf - fz * sin_hf, fx * sin_hf + fz * cos_hf);
                    include_dir(fx, fz);
                    // Include any cardinal direction lying inside the FOV arc.
                    if (fx >= cos_hf) box_max_x = std::max(box_max_x, position.x + vis_pad);
                    if (-fx >= cos_hf) box_min_x = std::min(box_min_x, position.x - vis_pad);
                    if (fz >= cos_hf) box_max_z = std::max(box_max_z, position.z + vis_pad);
                    if (-fz >= cos_hf) box_min_z = std::min(box_min_z, position.z - vis_pad);
                }
            }
            const int lo = flora3->cell_at(box_min_x, box_min_z);
            const int hi = flora3->cell_at(box_max_x, box_max_z);
            const int min_x = lo % fw;
            const int max_x = hi % fw;
            const int min_z = lo / fw;
            const int max_z = hi / fw;
            const int obs_cell = flora3->cell_at(position.x, position.z);
            const int obs_x = obs_cell % fw;
            const int obs_z = obs_cell / fw;
            const int max_ring = std::max({std::abs(obs_x - min_x), std::abs(max_x - obs_x),
                                           std::abs(obs_z - min_z), std::abs(max_z - obs_z)});

            for (int ring = 0; ring <= max_ring; ++ring) {
                const double ring_min_anchor_dist = ring == 0 ? 0.0 : (static_cast<double>(ring) - 0.5) * cell_m;
                if (!do_project) {
                    if (retina.plant_touch || ring_min_anchor_dist > touch_limit) break;
                } else if (ring_min_anchor_dist > touch_limit &&
                           ring_min_anchor_dist - max_plant_r >= farthest_open_depth) {
                    break;
                }
                for_each_ring_cell(obs_x, obs_z, ring, min_x, max_x, min_z, max_z,
                    [&](int x, int z) {
                        if (!do_project && retina.plant_touch) return;
                        const int cell = z * fw + x;
                        const std::uint8_t occ = scratch.cell_occ_mask[static_cast<std::size_t>(cell)];
                        if (occ == 0U) return;
                        const double tx = scratch.cell_anchor_x[static_cast<std::size_t>(x)];
                        const double tz = scratch.cell_anchor_z[static_cast<std::size_t>(z)];
                        const double dx = tx - position.x;
                        const double dz = tz - position.z;
                        const double dist_sq = dx * dx + dz * dz;

                        // Active fallen fruit landed in this cell (already filtered to pulp > 0 & !kInGut).
                        if ((occ & 4U) != 0U && scratch.has_fallen) {
                            const auto f_begin = scratch.fallen_offsets[static_cast<std::size_t>(cell)];
                            const auto f_end = scratch.fallen_offsets[static_cast<std::size_t>(cell) + 1];
                            if (f_begin < f_end) {
                                if (!retina.plant_touch) {
                                    const double gx = std::max(0.0, std::abs(dx) - half_cell);
                                    const double gz = std::max(0.0, std::abs(dz) - half_cell);
                                    if (gx * gx + gz * gz <= contact_reach * contact_reach &&
                                        optical_contact_visible(terrain, position, Vec3{tx, position.y, tz})) {
                                        retina.plant_touch = true;
                                    }
                                }
                                if (do_project) {
                                    for (std::uint32_t fi = f_begin; fi < f_end; ++fi) {
                                        project_xz(tx, tz, scratch.fallen_sorted[fi].radius,
                                                   kFruitReflectance, kFruitReflectance);
                                    }
                                }
                            }
                        }

                        const std::uint8_t plant_bits = static_cast<std::uint8_t>(occ & 3U);
                        if (plant_bits == 0U) return;

                        // Cell-level range, half-FOV depth, height upper bound & FOV cone check before
                        // loading 176-byte FloraV3 morphology structs.
                        const bool need_touch = !retina.plant_touch && dist_sq <= touch_limit * touch_limit;
                        const double h = eye - scratch.cell_ground_y[static_cast<std::size_t>(cell)];
                        bool cell_in_fov = do_project && h >= 0.0 &&
                            h <= static_cast<double>(scratch.cell_max_height[static_cast<std::size_t>(cell)]) + kBandHalf;
                        if (cell_in_fov) {
                            const double lat_d = fx * dz - fz * dx;
                            const double side_open = lat_d < -max_plant_r ? farthest_left_depth
                                                   : (lat_d > max_plant_r ? farthest_right_depth : farthest_open_depth);
                            const double max_cell_d = side_open + max_plant_r;
                            if (dist_sq >= max_cell_d * max_cell_d) {
                                cell_in_fov = false;
                            } else if (forward_cone_cull && dist_sq > max_plant_r * max_plant_r) {
                                const double fwd_d = fx * dx + fz * dz;
                                const double shifted = fwd_d + r_margin_scale * max_plant_r;
                                if (shifted < 0.0 || shifted * shifted < cos_hf_sq * dist_sq) {
                                    cell_in_fov = false;
                                }
                            }
                        }
                        if (!need_touch && !cell_in_fov) return;

                        const int base_seat = flora_v3::kSlots * cell;
                        for (int slot = 0; slot < flora_v3::kSlots; ++slot) {
                            if ((plant_bits & static_cast<std::uint8_t>(1U << slot)) == 0U) continue;
                            const int seat = base_seat + slot;
                            if (flora3->plants[seat].id == 0) continue;
                            const auto& m = flora3->morphology[seat];
                            if (!retina.plant_touch && (m.leaf_area > 0.0F || m.ripe_count > 0.0F)) {
                                const double touch = contact_reach + m.crown_radius;
                                if (dist_sq <= touch * touch &&
                                    optical_contact_visible(terrain, position, Vec3{tx, position.y, tz})) {
                                    retina.plant_touch = true;
                                }
                            }
                            if (!cell_in_fov) continue;
                            if (h < 0.0 || h > m.height + kBandHalf) continue;

                            const float bands[flora_v3::kBands]{m.leaf_0, m.leaf_1, m.leaf_2, m.leaf_3,
                                                                m.leaf_4, m.leaf_5, m.leaf_6};
                            const OpticalRgb leaf{m.leaf_r, m.leaf_g, m.leaf_b};
                            const OpticalRgb berry{m.fruit_r, m.fruit_g, m.fruit_b};
                            bool foliage = false;
                            for (int b = 0; b < flora_v3::kBands; ++b) {
                                if (bands[b] <= 0.0F) continue;
                                const double level = flora_v3::kLevels[b];
                                if (h < level - kBandHalf ||
                                    h > std::max(level, std::min(level + kBandHalf, static_cast<double>(m.height)))) {
                                    continue;
                                }
                                const double fruit_area = (m.ripe_count > 0.0F && m.fruit_height == flora_v3::kLevels[b])
                                    ? kPi * m.fruit_radius * m.fruit_radius : 0.0;
                                const double fraction = fruit_area / (bands[b] + fruit_area);
                                const OpticalRgb mixed{
                                    leaf[0] * (1.0 - fraction) + berry[0] * fraction,
                                    leaf[1] * (1.0 - fraction) + berry[1] * fraction,
                                    leaf[2] * (1.0 - fraction) + berry[2] * fraction,
                                };
                                project_xz(tx, tz, m.crown_radius, mixed, leaf);
                                foliage = true;
                                break;
                            }
                            if (!foliage && m.ripe_count > 0.0F && std::abs(h - m.fruit_height) <= kBandHalf) {
                                project_xz(tx, tz, m.fruit_radius, berry, berry);
                            }
                            if (m.stem_count > 0.0F && h <= m.height) {
                                const double radius = m.base_radius + (m.tip_radius - m.base_radius) * h / m.height;
                                const double mf = m.moss_fraction;
                                const double inv_mf = 1.0 - mf;
                                const OpticalRgb bark{
                                    m.bark_r * inv_mf + m.moss_r * mf,
                                    m.bark_g * inv_mf + m.moss_g * mf,
                                    m.bark_b * inv_mf + m.moss_b * mf,
                                };
                                project_xz(tx, tz, m.stem_count * radius, bark, bark);
                            }
                        }
                    });
            }
        }

        if (!do_project) return;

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
