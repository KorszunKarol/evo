#include "evolution/sim/components/biomechanics_v2.h"
#include "evolution/sim_api/evolution_sim.h"
#include "evolution/sim/environment/plant_genetics.h"
#include "evolution/sim/components/optics.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"

#include "evolution/genetics/body_plan.h"
#include "evolution/genetics/brain_affinity.h"
#include "evolution/sim/brain_contract.h"
#include "evolution/sim/components/brain.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

#include <entt/entt.hpp>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/environment_colors.h"
#include "evolution/sim/environment/plant_structure.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/hot/plant_frame_table.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/flora_v2_system.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scent_sensing.h"
#include "evolution/sim/scent_system.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/species_index_system.h"

namespace evolution::sim_api {

namespace {

/// A legacy plant's archetype dimensions in the V2 render row: half of the foliage area in each
/// bud stratum, one central stem, no lean or sockets, default leaf optics.
[[nodiscard]] PlantMorphology legacy_morphology(const PlantRenderInstance& plant,
                                                const sim::PlantTraitsComponent* own) noexcept {
    constexpr float kPi = 3.14159265358979F;
    const float area = std::max(0.0F, plant.foliage_fraction) * kPi * plant.crown_radius * plant.crown_radius;
    PlantMorphology m{};
    m.height = plant.height;
    m.crown_radius = plant.crown_radius;
    m.browse_floor = area > 0.0F ? 0.22F * plant.height : 0.0F;
    m.leaf_low_m2 = 0.5F * area;
    m.leaf_high_m2 = 0.5F * area;
    m.stem_radius = 0.05F * plant.crown_radius;
    m.fruit_radius = own != nullptr && own->fruit_energy > 0.0 ? 0.025F : 0.0F;
    m.fruit_height = 0.83F * plant.height;
    m.thorn_density = own != nullptr ? static_cast<float>(own->ecology.thorn_damage) : 0.0F;
    m.toxin_n = own != nullptr ? static_cast<float>(own->ecology.toxicity) : 0.0F;
    m.leaf_r = 0.08F;
    m.leaf_g = 0.18F;
    m.leaf_b = 0.06F;
    m.leaf_trans_r = 0.12F;
    m.leaf_trans_g = 0.22F;
    m.leaf_trans_b = 0.09F;
    m.root_depth = 0.5F * plant.height;
    m.fruit_count = m.fruit_radius > 0.0F ? 1.0F : 0.0F;
    return m;
}

void fill_flora_v2(const sim::flora_v2::World& flora, const sim::Terrain* terrain, bool include_landscape,
                   std::uint32_t max_plants, WorldSnapshot& snapshot) {
    const std::size_t cells = flora.cells.size();
    snapshot.flora_v2_plants.reserve(std::min<std::size_t>(flora.live_plants(), max_plants));
    for (std::size_t seat = 0; seat < flora.seats.size() && snapshot.flora_v2_plants.size() < max_plants; ++seat) {
        const auto& plant = flora.seats[seat];
        if (plant.id == 0) continue;
        const std::size_t cell = seat / 2;
        const double x = (static_cast<double>(cell % flora.width) + 0.3 + 0.4 * static_cast<double>(seat % 2)) * flora.cell_m;
        const double z = (static_cast<double>(cell / flora.width) + 0.5) * flora.cell_m;
        PlantRenderInstance instance{};
        instance.id = kFloraV2IdBit | plant.id;
        instance.position = sim::Vec3{x, terrain != nullptr ? terrain->height(x, z) : 0.0, z};
        instance.morphology = flora.morphology[seat];
        instance.height = instance.morphology.height;
        instance.crown_radius = instance.morphology.crown_radius;
        instance.radius = instance.morphology.crown_radius;
        const double leaves = static_cast<double>(plant.live[sim::flora_v2::low] + plant.live[sim::flora_v2::high]);
        const double body = static_cast<double>(std::max<sim::flora_v2::Q>(1, sim::flora_v2::total(plant.live)));
        instance.foliage_fraction = static_cast<float>(leaves / body);
        instance.energy_fraction = instance.foliage_fraction;
        snapshot.flora_v2_plants.push_back(instance);
    }
    if (!include_landscape) return;
    auto& field = snapshot.landscape;
    field.width = flora.width;
    field.depth = flora.depth;
    field.cell_size = flora.cell_m;
    field.humus.resize(cells);
    field.soil_moisture.resize(cells);
    field.compaction_trail.resize(cells);
    field.canopy_shade.resize(cells);
    field.soil_linear_rgb.resize(3 * cells);
    for (std::size_t i = 0; i < cells; ++i) {
        const auto& c = flora.cells[i];
        field.humus[i] = static_cast<float>(c.humus);
        field.soil_moisture[i] = static_cast<float>(std::clamp(static_cast<double>(c.top) / static_cast<double>(c.cap()), 0.0, 1.0));
        field.compaction_trail[i] = static_cast<float>(c.compaction);
        field.canopy_shade[i] = static_cast<float>(1.0 - flora.irradiance[i]);
        const auto rgb = sim::soil_color(static_cast<double>(c.humus));
        for (int b = 0; b < 3; ++b) field.soil_linear_rgb[3 * i + b] = static_cast<float>(rgb[b]);
    }
}

/// V3 rows use the one anchor shared by the ledger, optics and mouths. Landscape `humus` carries
/// the V3 litter stock, which also darkens the soil reflectance.
void fill_flora_v3(const sim::flora_v3::World& flora, const sim::Terrain* terrain, bool include_landscape,
                   std::uint32_t max_plants, WorldSnapshot& snapshot) {
    const std::size_t cells = flora.cells.size();
    snapshot.flora_v3_plants.reserve(std::min<std::size_t>(flora.live_plants(), max_plants));
    for (std::size_t seat = 0; seat < flora.plants.size() && snapshot.flora_v3_plants.size() < max_plants; ++seat) {
        const auto& plant = flora.plants[seat];
        if (plant.id == 0) continue;
        const double x = flora.anchor_x(static_cast<int>(seat));
        const double z = flora.anchor_z(static_cast<int>(seat));
        snapshot.flora_v3_plants.push_back(FloraV3PlantRow{
            .id = kFloraV3IdBit | plant.id,
            .position = sim::Vec3{x, terrain != nullptr ? terrain->height(x, z) : 0.0, z},
            .morphology = flora.morphology[seat],
        });
    }
    if (!include_landscape) return;
    snapshot.canopy_optics = flora.canopy_optics();
    auto& field = snapshot.landscape;
    field.width = flora.width;
    field.depth = flora.depth;
    field.cell_size = flora.cell_m;
    field.humus.resize(cells);
    field.soil_moisture.resize(cells);
    field.compaction_trail.resize(cells);
    field.canopy_shade.resize(cells);
    field.soil_linear_rgb.resize(3 * cells);
    for (std::size_t i = 0; i < cells; ++i) {
        const auto& c = flora.cells[i];
        field.humus[i] = static_cast<float>(c.litter);
        field.soil_moisture[i] = static_cast<float>(sim::flora_v3::moisture(c));
        field.compaction_trail[i] = static_cast<float>(c.compaction);
        field.canopy_shade[i] = 1.0F - flora.irradiance[i];
        const auto rgb = sim::soil_color(static_cast<double>(c.litter));
        for (int b = 0; b < 3; ++b) field.soil_linear_rgb[3 * i + b] = static_cast<float>(rgb[b]);
    }
}

[[nodiscard]] sim::ResolvedScenario resolve_api_scenario(const SimConfig& config) {
    sim::ScenarioRequest request{};
    request.scenario_name = config.scenario_name.empty() ? std::string("default") : config.scenario_name;
    request.overrides = config.overrides;
    request.raw_overrides = config.raw_overrides;
    sim::ResolvedScenario resolved = sim::resolve_scenario(request);
    if (config.telemetry_profile.has_value()) {
        resolved.scenario.telemetry.profile = *config.telemetry_profile;
        resolved.scenario.telemetry.enabled = *config.telemetry_profile != sim::TelemetryProfile::Off;
    }
    if (config.telemetry_enabled.has_value()) {
        resolved.scenario.telemetry.enabled = *config.telemetry_enabled;
    }
    resolved.scenario.telemetry.resolved_runtime_fixed_dt = config.fixed_dt;
    resolved.scenario.telemetry.resolved_runtime_worker_count = config.worker_count;
    resolved.scenario.telemetry.resolved_runtime_serial_jobs = config.serial_jobs;
    resolved.provenance.json = sim::scenario_provenance_json(resolved.scenario, resolved.provenance);
    resolved.scenario.telemetry.resolved_scenario_json = resolved.provenance.json;
    return resolved;
}

[[nodiscard]] sim::SimulationConfig make_runtime_config(const SimConfig& config) {
    sim::SimulationConfig runtime{};
    runtime.fixed_dt = config.fixed_dt;
    runtime.jobs.worker_count = config.worker_count;
    runtime.jobs.serial_mode = config.serial_jobs;
    return runtime;
}

[[nodiscard]] double fraction(double value, double max_value, double fallback = 0.0) noexcept {
    if (!std::isfinite(value) || !std::isfinite(max_value) || max_value <= 0.0) {
        return fallback;
    }
    return std::clamp(value / max_value, 0.0, 1.0);
}

[[nodiscard]] float fraction_f(double value, double max_value, double fallback = 0.0) noexcept {
    return static_cast<float>(fraction(value, max_value, fallback));
}

[[nodiscard]] double distance_sq_xz(const sim::Vec3& a, const sim::Vec3& b) noexcept {
    const double dx = a.x - b.x;
    const double dz = a.z - b.z;
    return dx * dx + dz * dz;
}

[[nodiscard]] sim::Vec3 normalized_or(const sim::Vec3& v, const sim::Vec3& fallback) noexcept {
    const double len = v.length();
    if (!std::isfinite(len) || len <= 0.0) {
        return fallback;
    }
    return sim::Vec3{v.x / len, v.y / len, v.z / len};
}

}  // namespace

struct EvolutionSim::Impl {
    explicit Impl(SimConfig initial_config) { reset(initial_config); }

    void reset(SimConfig new_config) {
        config = new_config;
        app = std::make_unique<sim::SimulationApp>(make_runtime_config(config));
        genome_storage = std::make_unique<genetics::GenomeStorage>();
        const auto resolved = resolve_api_scenario(config);
        plant_development_enabled = resolved.scenario.primary_production.plant_development_enabled;
        primary_production = resolved.scenario.primary_production;
        soil_water_max = resolved.scenario.water_ecology.plant_water.soil_water_max;
        affinity_curl = resolved.scenario.reproduction.affinity_curl;
        sim::setup_scenario(*app, *genome_storage, resolved.scenario);
        pending_commands.clear();
        selected_entity = 0;
    }

    [[nodiscard]] entt::entity find_entity(sim::EntityStableId id) const {
        if (id == 0) {
            return entt::null;
        }
        const auto& registry = app->registry();
        auto view = registry.view<sim::EntityStableIdComponent>();
        for (const entt::entity entity : view) {
            if (view.get<sim::EntityStableIdComponent>(entity).id == id) {
                return entity;
            }
        }
        return entt::null;
    }

    [[nodiscard]] std::optional<EntityInspection> inspect(entt::entity entity) const {
        const auto& registry = app->registry();
        if (entity == entt::null || !registry.valid(entity)) {
            return std::nullopt;
        }
        const auto* stable = registry.try_get<sim::EntityStableIdComponent>(entity);
        if (stable == nullptr) {
            return std::nullopt;
        }

        EntityInspection out{};
        out.id = stable->id;
        if (const auto* transform = registry.try_get<sim::TransformComponent>(entity)) {
            out.position = transform->position;
        }
        if (const auto* kinematics = registry.try_get<sim::KinematicsComponent>(entity)) {
            out.velocity = kinematics->linear_velocity;
        }
        if (const auto* plant = registry.try_get<sim::PlantComponent>(entity)) {
            out.kind = EntityKind::Plant;
            out.energy = plant->energy;
            out.max_energy = plant->max_energy;
            out.species_id = plant->species_id;
        }
        if (const auto* metabolism = registry.try_get<sim::MetabolismComponent>(entity)) {
            out.kind = EntityKind::Creature;
            out.energy = metabolism->energy;
            out.max_energy = metabolism->max_energy;
            out.age = metabolism->age;
        }
        if (const auto* health = registry.try_get<sim::HealthComponent>(entity)) {
            out.health = health->health;
            out.max_health = health->max_health;
        }
        if (const auto* genome = registry.try_get<sim::GenomeHandleComponent>(entity)) {
            out.genome_id = genome->id;
            if (const auto* species = app->world().species_index_system()) {
                out.species_id = species->get_species(genome->id);
            }
        }
        if (const auto* lineage = registry.try_get<sim::LineageComponent>(entity)) {
            out.lineage_id = lineage->lineage_id;
        }
        if (const auto* diet = registry.try_get<sim::DietComponent>(entity)) {
            out.diet = diet->type;
        }
        if (const auto* name = registry.try_get<sim::NameComponent>(entity)) {
            out.name = name->value;
        }
        return out;
    }

    [[nodiscard]] CommandResult apply_command(const SimCommand& command) {
        if (!config.enable_product_commands) {
            return {ResultCode::Rejected, "product commands are disabled"};
        }

        auto& registry = app->registry();
        const auto require_target = [&]() -> entt::entity {
            const entt::entity entity = find_entity(command.target);
            return registry.valid(entity) ? entity : entt::null;
        };

        switch (command.type) {
            case SimCommandType::SpawnPlant: {
                const entt::entity entity = app->world().create_entity();
                sim::Vec3 position = command.world_position;
                if (const auto* terrain = app->world().terrain()) {
                    position.y = terrain->height(position.x, position.z);
                }
                registry.emplace<sim::TransformComponent>(entity,
                                                          sim::TransformComponent{.position = position});

                sim::PlantComponent plant{};
                plant.species_id = static_cast<std::uint8_t>(command.species_id);
                if (const auto* species_registry = app->world().plant_species_registry()) {
                    const auto& species = species_registry->get(plant.species_id);
                    plant.energy = command.amount > 0.0 ? command.amount : species.max_energy * 0.5;
                    plant.max_energy = species.max_energy;
                    plant.growth_rate = species.growth_rate;
                    plant.radius = species.radius;
                    plant.seed_interval = species.seed_interval;
                    plant.energy = std::clamp(plant.energy, 0.0, plant.max_energy);
                    plant.nitrogen = plant.energy * sim::kDefaultPlantNitrogenPerEnergy;
                    auto seeds = sim::plant_seed_params(species);
                    seeds.minimum_development = plant_development_enabled ? 0.65 : 0.0;
                    registry.emplace<sim::PlantSeedParams>(entity, seeds);
                    sim::emplace_plant_genetics(registry, entity, species,
                                                sim::founder_plant_genome(species, 0U),
                                                sim::PlantEvolutionConfig{});
                    plant.development = plant_development_enabled
                        ? std::clamp(plant.energy / plant.max_energy, 0.05, 1.0) : 1.0;
                } else {
                    plant.energy = command.amount > 0.0 ? command.amount : plant.energy;
                }
                if (const auto* grid = app->world().eco_patch_grid()) {
                    plant.patch_id = grid->patch_at(position);
                }
                registry.emplace<sim::PlantComponent>(entity, plant);
                return {ResultCode::Ok, "plant spawned"};
            }
            case SimCommandType::KillEntity: {
                const entt::entity entity = require_target();
                if (entity == entt::null) {
                    return {ResultCode::NotFound, "target entity not found"};
                }
                registry.destroy(entity);
                return {ResultCode::Ok, "entity killed"};
            }
            case SimCommandType::AddEnergy:
            case SimCommandType::RemoveEnergy: {
                const entt::entity entity = require_target();
                if (entity == entt::null) {
                    return {ResultCode::NotFound, "target entity not found"};
                }
                const double signed_amount =
                    command.type == SimCommandType::AddEnergy ? command.amount : -command.amount;
                if (auto* metabolism = registry.try_get<sim::MetabolismComponent>(entity)) {
                    metabolism->energy =
                        std::clamp(metabolism->energy + signed_amount, 0.0, metabolism->max_energy);
                    return {ResultCode::Ok, "creature energy changed"};
                }
                if (auto* plant = registry.try_get<sim::PlantComponent>(entity)) {
                    plant->energy = std::clamp(plant->energy + signed_amount, 0.0, plant->max_energy);
                    plant->alive = plant->energy > 0.0;
                    return {ResultCode::Ok, "plant energy changed"};
                }
                return {ResultCode::Rejected, "target has no energy component"};
            }
            case SimCommandType::SelectEntity: {
                const entt::entity entity = require_target();
                if (entity == entt::null) {
                    return {ResultCode::NotFound, "target entity not found"};
                }
                selected_entity = command.target;
                return {ResultCode::Ok, "entity selected"};
            }
            case SimCommandType::TagEntity: {
                const entt::entity entity = require_target();
                if (entity == entt::null) {
                    return {ResultCode::NotFound, "target entity not found"};
                }
                registry.emplace_or_replace<sim::NameComponent>(entity, sim::NameComponent{command.tag});
                return {ResultCode::Ok, "entity tagged"};
            }
        }
        return {ResultCode::Unsupported, "unknown command type"};
    }

    void apply_pending_commands() {
        for (const auto& command : pending_commands) {
            (void)apply_command(command);
        }
        pending_commands.clear();
    }

    bool plant_development_enabled{false};
    sim::PrimaryProductionConfig primary_production{};
    double soil_water_max{0.0};
    bool affinity_curl{true};
    SimConfig config{};
    std::unique_ptr<sim::SimulationApp> app{};
    std::unique_ptr<genetics::GenomeStorage> genome_storage{};
    std::vector<SimCommand> pending_commands{};
    sim::EntityStableId selected_entity{0};
};

EvolutionSim::EvolutionSim(SimConfig config) : impl_(std::make_unique<Impl>(config)) {}
EvolutionSim::~EvolutionSim() = default;
EvolutionSim::EvolutionSim(EvolutionSim&&) noexcept = default;
EvolutionSim& EvolutionSim::operator=(EvolutionSim&&) noexcept = default;

void EvolutionSim::reset(const SimConfig& config) {
    impl_->reset(config);
}

void EvolutionSim::tick() {
    impl_->apply_pending_commands();
    impl_->app->tick();
}

void EvolutionSim::tick_n(std::uint32_t count) {
    for (std::uint32_t i = 0; i < count; ++i) {
        tick();
    }
}

double EvolutionSim::time() const noexcept {
    return impl_->app->simulation_time();
}

std::uint64_t EvolutionSim::tick_count() const noexcept {
    return static_cast<std::uint64_t>(impl_->app->tick_count());
}


namespace {

/// Pure reads of the scent fields and carcass list; the overlay never changes simulation state.
void fill_scent_overlay(const entt::registry& registry, WorldSnapshot& snapshot) {
    if (const auto* fields = registry.ctx().find<sim::ScentFieldsView>()) {
        auto& out = snapshot.scent;
        if (fields->trail != nullptr && !fields->trail->empty()) {
            const auto& trail = *fields->trail;
            // At most ~256 overlay cells per side; each is the mean of stride x stride trail cells.
            const int stride = std::max(1, (std::max(trail.width(), trail.depth()) + 255) / 256);
            out.width = (trail.width() + stride - 1) / stride;
            out.depth = (trail.depth() + stride - 1) / stride;
            out.cell_size = trail.cell_size() * stride;
            const auto cells = static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.depth);
            out.plant_trail.assign(cells, 0.0F);
            out.meat_trail.assign(cells, 0.0F);
            const std::uint64_t tick = snapshot.tick_count;
            for (int iz = 0; iz < trail.depth(); ++iz) {
                for (int ix = 0; ix < trail.width(); ++ix) {
                    const auto i = static_cast<std::size_t>(iz / stride) * static_cast<std::size_t>(out.width) +
                                   static_cast<std::size_t>(ix / stride);
                    out.plant_trail[i] += static_cast<float>(trail.cell_value(sim::TrailChannel::Plant, ix, iz, tick));
                    out.meat_trail[i] += static_cast<float>(trail.cell_value(sim::TrailChannel::Meat, ix, iz, tick));
                }
            }
            const double inv = 1.0 / static_cast<double>(stride * stride);
            const auto smell = [&](float sum) {
                return static_cast<float>(sim::scent_receptor_response(sum * inv, sim::kGroundReceptor,
                                                                       sim::kFixedOlfactoryAcuity));
            };
            for (std::size_t i = 0; i < cells; ++i) {
                out.plant_trail[i] = smell(out.plant_trail[i]);
                out.meat_trail[i] = smell(out.meat_trail[i]);
            }
        }
        if (fields->air != nullptr && !fields->air->empty()) {
            const auto& air = *fields->air;
            out.air_width = air.width();
            out.air_depth = air.depth();
            out.air_cell_size = air.cell_size();
            const auto cells = static_cast<std::size_t>(air.width()) * static_cast<std::size_t>(air.depth());
            out.air_plant.resize(cells);
            out.air_meat.resize(cells);
            const double per_amount = 1.0 / (air.cell_size() * air.cell_size() *
                                             (fields->config != nullptr ? fields->config->air_mixing_depth_m : 1.0));
            for (int iz = 0; iz < air.depth(); ++iz) {
                for (int ix = 0; ix < air.width(); ++ix) {
                    const auto i = static_cast<std::size_t>(iz) * static_cast<std::size_t>(air.width()) +
                                   static_cast<std::size_t>(ix);
                    const auto smell = [&](sim::AirChannel channel) {
                        return static_cast<float>(sim::scent_receptor_response(
                            air.cell_amount(channel, ix, iz) * per_amount, sim::kAirReceptor,
                            sim::kFixedOlfactoryAcuity));
                    };
                    out.air_plant[i] = smell(sim::AirChannel::Plant);
                    out.air_meat[i] = smell(sim::AirChannel::Meat);
                }
            }
        }
        if (fields->wind != nullptr) {
            out.wind_x = static_cast<float>(fields->wind->ux());
            out.wind_z = static_cast<float>(fields->wind->uz());
        }
    }
    if (const auto* const* carcasses = registry.ctx().find<sim::CarcassField*>(); carcasses != nullptr && *carcasses != nullptr) {
        snapshot.carcasses.reserve((*carcasses)->carcasses.size());
        for (const auto& carcass : (*carcasses)->carcasses) {
            snapshot.carcasses.push_back({carcass.position, static_cast<float>(carcass.energy)});
        }
    }
}

}  // namespace

WorldSnapshot EvolutionSim::build_world_snapshot(const SnapshotConfig& config) const {
    const auto& app = *impl_->app;
    const auto& registry = app.registry();
    const auto& world = app.world();
    WorldSnapshot snapshot{};
    snapshot.sim_time = app.simulation_time();
    snapshot.tick_count = static_cast<std::uint64_t>(app.tick_count());

    if (config.include_terrain) {
        if (const auto* terrain = world.terrain()) {
            snapshot.terrain.width = terrain->width();
            snapshot.terrain.height = terrain->height_cells();
            snapshot.terrain.cell_size = terrain->cell_size();
            snapshot.terrain.min_y = terrain->min_y();
            snapshot.terrain.max_y = terrain->max_y();
            snapshot.terrain.heights.reserve(terrain->samples().size());
            for (const double h : terrain->samples()) {
                snapshot.terrain.heights.push_back(static_cast<float>(h));
            }
        }
    }

    if (config.include_water) {
        if (const auto* water = world.water_map()) {
            snapshot.water.width = water->width();
            snapshot.water.height = water->height();
            snapshot.water.cell_size = water->cell_size();
            snapshot.water.water_level = water->water_level();
            snapshot.water.shore_band_max = water->shore_band_max();
            snapshot.water.depths.reserve(static_cast<std::size_t>(water->width()) *
                                          static_cast<std::size_t>(water->height()));
            for (int z = 0; z < water->height(); ++z) {
                for (int x = 0; x < water->width(); ++x) {
                    snapshot.water.depths.push_back(static_cast<float>(
                        water->depth(static_cast<double>(x) * water->cell_size(),
                                     static_cast<double>(z) * water->cell_size())));
                }
            }
        }
    }

    if (config.include_biomes) {
        if (const auto* biomes = world.biome_map()) {
            snapshot.biomes.width = biomes->width();
            snapshot.biomes.height = biomes->height();
            snapshot.biomes.cell_size = biomes->cell_size();
            snapshot.biomes.biome_ids.reserve(static_cast<std::size_t>(biomes->width()) *
                                              static_cast<std::size_t>(biomes->height()));
            for (int z = 0; z < biomes->height(); ++z) {
                for (int x = 0; x < biomes->width(); ++x) {
                    snapshot.biomes.biome_ids.push_back(static_cast<std::uint8_t>(
                        biomes->sample(static_cast<double>(x) * biomes->cell_size(),
                                       static_cast<double>(z) * biomes->cell_size())));
                }
            }
        }
    }

    if (config.include_soil) {
        if (const auto* soil = world.soil_volume()) {
            // Const voxel reads only: the mutable overload marks caches dirty.
            const int width = soil->width();
            const int depth = soil->depth();
            snapshot.soil.width = width;
            snapshot.soil.depth = depth;
            snapshot.soil.voxel_size = soil->voxel_size();
            snapshot.soil.max_nitrogen = soil->max_nutrient();
            snapshot.soil.max_water = static_cast<float>(impl_->soil_water_max);
            const auto cells = static_cast<std::size_t>(width) * static_cast<std::size_t>(depth);
            snapshot.soil.nitrogen.resize(cells);
            snapshot.soil.water.resize(cells);
            for (int z = 0; z < depth; ++z) {
                for (int x = 0; x < width; ++x) {
                    const sim::SoilVoxel voxel = soil->at(x, 0, z);
                    const auto i = static_cast<std::size_t>(z) * static_cast<std::size_t>(width) +
                                   static_cast<std::size_t>(x);
                    snapshot.soil.nitrogen[i] = voxel.nitrogen;
                    snapshot.soil.water[i] = voxel.water;
                }
            }
        }
    }

    if (config.include_scent) {
        fill_scent_overlay(registry, snapshot);
    }

    const auto* species_index = world.species_index_system();
    const auto* water = world.water_map();
    const auto* biome_map = world.biome_map();

    const auto append_plant = [&](entt::entity entity,
                                  const sim::Vec3& position,
                                  const sim::PlantComponent& plant) {
        if (snapshot.plants.size() >= config.max_plants) {
            return;
        }
        if (!plant.alive) {
            return;
        }
        const auto* stable = registry.try_get<sim::EntityStableIdComponent>(entity);
        if (stable == nullptr || stable->id == 0) {
            return;
        }
        PlantRenderInstance instance{};
        instance.id = stable->id;
        instance.position = position;
        instance.radius = static_cast<float>(plant.radius);
        instance.energy_fraction = fraction_f(plant.energy, plant.max_energy);
        instance.species_id = plant.species_id;
        if (water != nullptr) {
            instance.zone = sim::classify_water_zone(*water, position.x, position.z);
        }
        instance.visual_traits.archetype = static_cast<std::uint8_t>(plant.species_id % 8);
        instance.visual_traits.scale = std::max(0.15F, instance.radius);
        instance.visual_traits.water_zone = static_cast<std::uint8_t>(instance.zone);
        if (plant.species_id == 2 && water != nullptr) {
            instance.position.y = std::max(instance.position.y, water->water_level());
        }
        if (const auto* species = world.plant_species_registry()) {
            const auto& definition = species->get(plant.species_id);
            const auto* own = registry.try_get<sim::PlantTraitsComponent>(entity);
            const auto dimensions =
                sim::plant_dimensions(plant, definition, own != nullptr ? own->ecology.height : definition.traits.height);
            instance.height = static_cast<float>(dimensions.height);
            instance.crown_radius = static_cast<float>(dimensions.crown_radius);
            instance.foliage_fraction = static_cast<float>(dimensions.foliage);
            instance.development = static_cast<float>(plant.development);
            instance.visual_traits.archetype = static_cast<std::uint8_t>(definition.growth_form);
        }
        if (const auto* water_state = registry.try_get<sim::PlantWaterComponent>(entity)) {
            instance.stress = static_cast<float>(water_state->stress);
        }
        if (biome_map != nullptr) {
            instance.visual_traits.biome = static_cast<std::uint8_t>(
                biome_map->sample(position.x, position.z));
        }
        instance.morphology = legacy_morphology(instance, registry.try_get<sim::PlantTraitsComponent>(entity));
        snapshot.hud.total_plant_energy += plant.energy;
        snapshot.plants.push_back(instance);
    };

    if (const auto* plant_table = world.plant_frame_table(); plant_table != nullptr && plant_table->size() > 0) {
        snapshot.plants.reserve(std::min<std::size_t>(plant_table->size(), config.max_plants));
        for (std::size_t i = 0; i < plant_table->size() && snapshot.plants.size() < config.max_plants; ++i) {
            const entt::entity entity = plant_table->entity[i];
            if (!registry.valid(entity)) {
                continue;
            }
            const auto* plant = registry.try_get<sim::PlantComponent>(entity);
            if (plant == nullptr) {
                continue;
            }
            append_plant(entity,
                         sim::Vec3{plant_table->pos_x[i], plant_table->pos_y[i], plant_table->pos_z[i]},
                         *plant);
        }
    } else {
        auto plant_view =
            registry.view<sim::EntityStableIdComponent, sim::TransformComponent, sim::PlantComponent>();
        snapshot.plants.reserve(std::min<std::size_t>(plant_view.size_hint(), config.max_plants));
        for (const entt::entity entity : plant_view) {
            if (snapshot.plants.size() >= config.max_plants) {
                break;
            }
            append_plant(entity,
                         plant_view.get<sim::TransformComponent>(entity).position,
                         plant_view.get<sim::PlantComponent>(entity));
        }
    }

    std::size_t flora_live_plants = 0;
    if (const auto* flora = registry.ctx().find<sim::FloraV2View>(); flora != nullptr && flora->world != nullptr) {
        fill_flora_v2(*flora->world, world.terrain(), config.include_landscape, config.max_plants, snapshot);
        flora_live_plants = flora->world->live_plants();
    }
    if (const auto* flora = registry.ctx().find<sim::FloraV3View>(); flora != nullptr && flora->world != nullptr) {
        fill_flora_v3(*flora->world, world.terrain(), config.include_landscape, config.max_plants, snapshot);
        flora_live_plants = flora->world->live_plants();
        std::int64_t total_lots = 0;
        for (const auto& plant : flora->world->plants) {
            if (plant.id != 0) {
                total_lots += sim::flora_v3::living(plant);
            }
        }
        snapshot.hud.total_plant_energy +=
            sim::biomechanics_v2::energy_units(total_lots * sim::biomechanics_v2::plant_energy);
    }

    const auto append_creature = [&](entt::entity entity,
                                     const sim::Vec3& position,
                                     const sim::Vec3& velocity,
                                     const sim::Vec3& heading,
                                     double energy,
                                     double max_energy) {
        if (snapshot.creatures.size() >= config.max_creatures) {
            return;
        }
        const auto* stable = registry.try_get<sim::EntityStableIdComponent>(entity);
        if (stable == nullptr || stable->id == 0) {
            return;
        }
        CreatureRenderInstance instance{};
        instance.id = stable->id;
        instance.position = position;
        instance.velocity = velocity;
        instance.heading = heading;
        if (instance.heading.length_squared() <= 1e-9) {
            instance.heading = normalized_or(instance.velocity, sim::Vec3{1.0, 0.0, 0.0});
        }
        instance.energy_fraction = fraction(energy, max_energy);
        if (const auto* infection = registry.try_get<sim::InfectionComponent>(entity)) {
            instance.infection_load = static_cast<float>(infection->load);
        }
        if (const auto* immunity = registry.try_get<sim::ImmunityComponent>(entity)) {
            instance.immune_investment = immunity->investment;
        }
        if (const auto* health = registry.try_get<sim::HealthComponent>(entity)) {
            instance.health_fraction = fraction(health->health, health->max_health, 1.0);
        }
        if (const auto* genome = registry.try_get<sim::GenomeHandleComponent>(entity)) {
            instance.genome_id = genome->id;
            if (species_index != nullptr) {
                instance.species_id = species_index->get_species(genome->id);
            }
        }
        if (const auto* diet = registry.try_get<sim::DietComponent>(entity)) {
            instance.diet = diet->type;
        }
        if (const auto* lifecycle = registry.try_get<sim::LifecycleComponent>(entity)) {
            instance.visual_traits.size = static_cast<float>(std::max(0.15, lifecycle->size_scale));
        }
        if (const auto* collider = registry.try_get<sim::ColliderComponent>(entity)) {
            double half_height = collider->sphere.radius;
            if (collider->type == sim::ShapeType::Aabb) half_height = collider->aabb.half_extents.y;
            if (collider->type == sim::ShapeType::CapsuleY) half_height = collider->capsule.half_height + collider->capsule.radius;
            instance.ground_clearance = static_cast<float>(half_height - collider->offset.y);
        }
        if (const auto* morphology = registry.try_get<sim::MorphologyComponent>(entity)) {
            instance.visual_traits.body_length = static_cast<float>(morphology->length);
            instance.visual_traits.body_height = static_cast<float>(morphology->height);
            instance.visual_traits.body_width = static_cast<float>(morphology->width);
            instance.visual_traits.leg_pairs = morphology->leg_pairs;
            instance.visual_traits.limb_count_hint = static_cast<std::uint8_t>(2 * morphology->leg_pairs);
            instance.visual_traits.hip_height = static_cast<float>(morphology->hip_height);
        }
        if (const auto* genome = impl_->genome_storage != nullptr
                                     ? impl_->genome_storage->get(instance.genome_id)
                                     : nullptr) {
            auto& traits = instance.visual_traits;
            traits.generation = genome->generation();
            if (const auto* body = genome->body()) {
                traits.body_family = static_cast<std::uint8_t>(body->shape());
                // Fixed-size copy of the immutable plan; summary values come from MorphologyComponent.
                const auto plan = genetics::PlanGenes(*body);
                traits.segment_count = plan.segment_count;
                traits.neck_length = plan.neck_length;
                traits.tail_length = plan.tail_length;
                traits.armour = plan.armour;
                traits.mouth = plan.mouth;
                for (std::size_t i = 0; i < plan.segment_count; ++i) {
                    const auto& segment = plan.segments[i];
                    traits.segments[i] = BodySegmentVisual{segment.length, segment.girth, segment.leg_length,
                                                           segment.leg_thickness,
                                                           static_cast<std::uint8_t>(segment.legs ? 1 : 0)};
                }
                if (const auto* color = body->color()) {
                    traits.genome_color_r = std::clamp(color->x(), 0.0F, 1.0F);
                    traits.genome_color_g = std::clamp(color->y(), 0.0F, 1.0F);
                    traits.genome_color_b = std::clamp(color->z(), 0.0F, 1.0F);
                }
            }
            if (const auto* cached = genome->cached();
                cached != nullptr && cached->trait_latent() != nullptr &&
                cached->trait_latent()->size() >= 7) {
                // Density latent is signed; brain complexity is already in [0, 1].
                traits.density = std::clamp(0.5F * (cached->trait_latent()->Get(2) + 1.0F), 0.0F, 1.0F);
                traits.brain_complexity = std::clamp(cached->trait_latent()->Get(6), 0.0F, 1.0F);
            }
            // Pattern follows the heritable tint, so lineages keep their markings.
            traits.pattern_seed = static_cast<std::uint32_t>(traits.genome_color_r * 31.0F) * 1024U +
                                  static_cast<std::uint32_t>(traits.genome_color_g * 31.0F) * 32U +
                                  static_cast<std::uint32_t>(traits.genome_color_b * 31.0F);
        }
        if (const auto* optics = registry.try_get<sim::RawOpticsComponent>(entity)) {
            const auto coat = optics->genome.coat();
            for (std::size_t channel = 0; channel < coat.size(); ++channel) {
                instance.visual_traits.linear_coat_rgb[channel] = static_cast<float>(coat[channel]);
            }
            instance.visual_traits.stripe_contrast = static_cast<float>(optics->genome.stripe_contrast);
        }
        if (const auto* body = registry.try_get<sim::BiomechanicsV2>(entity)) {
            const auto geometry = sim::biomechanics_v2::visual(body->budget, body->shape);
            auto& traits = instance.visual_traits;
            traits.shell_thickness_m = static_cast<float>(geometry.shell_m);
            traits.limb_radius_m = static_cast<float>(geometry.limb_radius_m);
            traits.mouth_diameter_m = static_cast<float>(geometry.mouth_diameter_m);
            traits.eye_diameter_m = static_cast<float>(geometry.eye_diameter_m);
            traits.reserve_volume_m3 = static_cast<float>(geometry.reserve_volume_m3);
            traits.brood_volume_m3 = static_cast<float>(geometry.brood_volume_m3);
        }
        instance.visual_traits.diet_visual_class = static_cast<std::uint8_t>(instance.diet);
        instance.visual_traits.species_visual_class = static_cast<std::uint8_t>(instance.species_id % 16);
        snapshot.hud.total_creature_energy += energy;
        snapshot.creatures.push_back(instance);
    };

    if (const auto* creature_table = world.creature_frame_table();
        creature_table != nullptr && creature_table->size() > 0) {
        snapshot.creatures.reserve(std::min<std::size_t>(creature_table->size(), config.max_creatures));
        for (std::size_t i = 0; i < creature_table->size() && snapshot.creatures.size() < config.max_creatures; ++i) {
            append_creature(creature_table->entity[i],
                            sim::Vec3{creature_table->pos_x[i], creature_table->pos_y[i], creature_table->pos_z[i]},
                            sim::Vec3{creature_table->vel_x[i], creature_table->vel_y[i], creature_table->vel_z[i]},
                            sim::Vec3{creature_table->heading_x[i], 0.0, creature_table->heading_z[i]},
                            creature_table->energy[i],
                            creature_table->max_energy[i]);
        }
    } else {
        auto creature_view =
            registry.view<sim::EntityStableIdComponent, sim::TransformComponent, sim::MetabolismComponent>();
        snapshot.creatures.reserve(std::min<std::size_t>(creature_view.size_hint(), config.max_creatures));
        for (const entt::entity entity : creature_view) {
            if (snapshot.creatures.size() >= config.max_creatures) {
                break;
            }
            const auto* kinematics = registry.try_get<sim::KinematicsComponent>(entity);
            const auto* heading = registry.try_get<sim::HeadingComponent>(entity);
            const auto& metabolism = creature_view.get<sim::MetabolismComponent>(entity);
            append_creature(entity,
                            creature_view.get<sim::TransformComponent>(entity).position,
                            kinematics != nullptr ? kinematics->linear_velocity : sim::Vec3{},
                            heading != nullptr ? heading->forward : sim::Vec3{1.0, 0.0, 0.0},
                            metabolism.energy,
                            metabolism.max_energy);
        }
    }

    snapshot.hud.plant_count = static_cast<std::uint32_t>(
        snapshot.plants.empty() ? flora_live_plants : snapshot.plants.size());
    snapshot.hud.creature_count = static_cast<std::uint32_t>(snapshot.creatures.size());
    snapshot.hud.latest_frame_ms = app.latest_performance().frame_ms;
    snapshot.hud.p50_frame_ms = app.latest_performance().frame_ms;
    snapshot.hud.solar_phase = sim::solar_day_fraction(impl_->primary_production, snapshot.sim_time);
    snapshot.hud.daylight = sim::solar_daylight(impl_->primary_production, snapshot.sim_time);
    return snapshot;
}

std::optional<EntityInspection> EvolutionSim::inspect_entity(sim::EntityStableId id) const {
    return impl_->inspect(impl_->find_entity(id));
}

std::optional<BrainInspection> EvolutionSim::inspect_brain(sim::EntityStableId id) const {
    const entt::entity entity = impl_->find_entity(id);
    if (entity == entt::null) {
        return std::nullopt;
    }
    const auto& registry = impl_->app->registry();
    const auto* handle = registry.try_get<sim::GenomeHandleComponent>(entity);
    const auto* live = registry.try_get<sim::AffinityBrainStateComponent>(entity);
    const auto* genome = handle != nullptr ? impl_->genome_storage->get(handle->id) : nullptr;
    if (live == nullptr || genome == nullptr || genome->affinity() == nullptr) {
        return std::nullopt;
    }
    const auto compiled = genetics::CompileAffinityBrain(*genome->affinity(), impl_->affinity_curl);
    genetics::AffinityBrainState state{};
    state.x = live->x;
    state.mod = live->mod;
    state.elig = live->elig;
    state.v = live->v;
    const auto gains = genetics::AffinityChannelGains(compiled, state);

    BrainInspection out{};
    out.id = id;
    out.modulators = state.mod;
    out.physical_synapses = compiled.stats.physical_synapses;
    out.metabolic_cost = compiled.stats.metabolic_cost;
    const std::uint16_t n_in = compiled.input_count;
    const std::uint16_t n_hid = compiled.hidden_count;
    const bool raw_optics = registry.all_of<sim::RawOpticsComponent>(entity);
    for (std::uint16_t i = 0; i < n_in; ++i) {
        const auto mirror = sim::kInputMirror[i];
        const auto name = raw_optics && i >= sim::kRawOpticalInputStart &&
                                  i < sim::kRawOpticalInputStart + sim::kRawOpticalInputNames.size()
                              ? sim::kRawOpticalInputNames[i - sim::kRawOpticalInputStart]
                              : sim::kInputPortNames[i];
        out.ports.push_back(BrainPortInspection{
            .index = i,
            .name = std::string(name),
            .side = mirror.side,
            .antisymmetric = mirror.sign < 0.0f,
        });
    }
    for (std::uint16_t j = 0; j < compiled.non_input_count(); ++j) {
        const bool hidden = j < n_hid;
        out.nodes.push_back(BrainNodeInspection{
            .id = static_cast<std::uint16_t>(n_in + j),
            .role = hidden ? BrainNodeRole::Hidden : BrainNodeRole::Output,
            .name = hidden ? "hidden" + std::to_string(j / 2) + (j % 2 == 0 ? "_l" : "_r")
                           : std::string(sim::kOutputPortNames[j - n_hid]),
            .side = compiled.node_side[j],
            .activation = state.x[j],
            .bias = compiled.biases[j],
            .tau_s = compiled.taus[j],
        });
    }
    std::array<std::uint32_t, 8> channel_edges{};
    for (std::uint16_t j = 0; j < compiled.non_input_count(); ++j) {
        for (std::uint32_t e = compiled.row_ptr[j]; e < compiled.row_ptr[j + 1]; ++e) {
            const auto& edge = compiled.edges[e];
            ++channel_edges[edge.channel];
            out.edges.push_back(BrainEdgeInspection{
                .source = edge.src,
                .target = static_cast<std::uint16_t>(n_in + j),
                .channel = edge.channel,
                .base_weight = edge.w0,
                .effective_weight = edge.w0 * gains[edge.channel],
            });
        }
    }
    for (std::uint8_t c = 0; c < compiled.affinity_dim; ++c) {
        const bool plastic = (compiled.plastic_channel_mask & (1U << c)) != 0;
        out.channels.push_back(BrainChannelInspection{
            .index = c,
            .antisymmetric = c >= compiled.affinity_dim / 2,
            .gain = gains[c],
            .base = compiled.ch_base[c],
            .plastic_offset = plastic ? state.v[c] : 0.0f,
            .eligibility = state.elig[c],
            .plastic = plastic,
            .edge_count = channel_edges[c],
        });
    }
    return out;
}

std::optional<sim::EntityStableId> EvolutionSim::pick_nearest(const PickRay& ray) const {
    const auto& registry = impl_->app->registry();
    const sim::Vec3 dir = normalized_or(ray.direction, sim::Vec3{0.0, -1.0, 0.0});
    const double max_distance = std::max(0.0, ray.max_distance);
    double best_distance_sq = std::numeric_limits<double>::max();
    sim::EntityStableId best_id = 0;

    auto view = registry.view<sim::EntityStableIdComponent, sim::TransformComponent>();
    for (const entt::entity entity : view) {
        const auto& stable = view.get<sim::EntityStableIdComponent>(entity);
        const auto& transform = view.get<sim::TransformComponent>(entity);
        const sim::Vec3 rel = transform.position - ray.origin;
        const double along = rel.x * dir.x + rel.y * dir.y + rel.z * dir.z;
        if (along < 0.0 || along > max_distance) {
            continue;
        }
        const sim::Vec3 closest = ray.origin + dir * along;
        const double d2 = (transform.position - closest).length_squared();
        if (d2 < best_distance_sq) {
            best_distance_sq = d2;
            best_id = stable.id;
        }
    }

    if (best_id == 0) {
        return std::nullopt;
    }
    return best_id;
}

std::vector<sim::EntityStableId> EvolutionSim::query_entities(const QueryShape& shape,
                                                              const QueryFilter& filter) const {
    const auto& registry = impl_->app->registry();
    const double radius_sq = shape.radius * shape.radius;
    std::vector<sim::EntityStableId> result;
    auto view = registry.view<sim::EntityStableIdComponent, sim::TransformComponent>();
    for (const entt::entity entity : view) {
        const bool is_plant = registry.all_of<sim::PlantComponent>(entity);
        const bool is_creature = registry.all_of<sim::MetabolismComponent>(entity);
        if ((is_plant && !filter.include_plants) || (is_creature && !filter.include_creatures) ||
            (!is_plant && !is_creature)) {
            continue;
        }
        const auto& transform = view.get<sim::TransformComponent>(entity);
        if (distance_sq_xz(transform.position, shape.center) <= radius_sq) {
            result.push_back(view.get<sim::EntityStableIdComponent>(entity).id);
        }
    }
    return result;
}

CommandResult EvolutionSim::submit_command(const SimCommand& command) {
    switch (command.type) {
        case SimCommandType::SpawnPlant:
            impl_->pending_commands.push_back(command);
            return {ResultCode::Ok, "command queued"};
        case SimCommandType::KillEntity:
        case SimCommandType::AddEnergy:
        case SimCommandType::RemoveEnergy:
        case SimCommandType::SelectEntity:
        case SimCommandType::TagEntity:
            if (impl_->find_entity(command.target) == entt::null) {
                return {ResultCode::NotFound, "target entity not found"};
            }
            impl_->pending_commands.push_back(command);
            return {ResultCode::Ok, "command queued"};
    }
    return {ResultCode::Unsupported, "unknown command type"};
}

TelemetryHudSnapshot EvolutionSim::latest_telemetry_summary() const {
    return build_world_snapshot(SnapshotConfig{
                                    .include_terrain = false,
                                    .include_water = false,
                                    .include_biomes = false,
                                    .include_landscape = false,
                                })
        .hud;
}

}  // namespace evolution::sim_api
