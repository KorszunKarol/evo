// Foraging competence benchmark: the same herbivore founders, either under their evolved brains or
// under a simple reference forager, in the same plant world. Reports assimilated energy per minute.
//
//   forage_arena OUTPUT_DIR [CONDITION:1 natural|2 reference] [HERBIVORES:10] [MINUTES:5]
//
// The world comes from SIM_PRESET and EVOL_*/SIM_* overrides (ScenarioRequest::from_environment),
// with no initial population, no reproduction and no predators. Run EVOL_SCRIPTED_DRIVES=0 with
// condition 1 to see the brain alone.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/environment/ecology.h"
#include "evolution/sim/environment/plant_spatial_query.h"
#include "evolution/sim/environment/environment.h"

using namespace evolution::sim;
using Json = nlohmann::json;
namespace genetics = evolution::genetics;

namespace {

constexpr double kSenseRadius = 15.0;    // middle of the 8-20 m ray vision range
constexpr double kCruise = 0.45;         // fraction of top speed: the cheap trot pace
constexpr double kWorthEating = 0.5;     // EU left in reach before moving on
constexpr double kWorthWalkingTo = 2.0;  // EU a plant must hold to be a target
// HP lost per EU bitten that the forager accepts (FORAGE_SAFE_DAMAGE overrides).
const double kSafeDamagePerEu = std::getenv("FORAGE_SAFE_DAMAGE") ? std::atof(std::getenv("FORAGE_SAFE_DAMAGE")) : 0.02;

/// Health lost per EU bitten, as feeding computes it (ecology.h: toxin and thorn damage).
double DamagePerEu(const PlantSpeciesTraits& plant, const EcologicalTraitComponent& eater) {
    return std::max(0.0, plant.toxicity) * std::max(0.0, plant.toxicity - eater.detox_capacity) +
           std::max(0.0, plant.thorn_damage) * std::max(0.0, 1.0 - eater.armor);
}

const PlantSpeciesTraits& TraitsOf(const entt::registry& r, const SimulationWorld& world, entt::entity plant_entity,
                                   const PlantComponent& plant) {
    if (const auto* own = r.try_get<PlantTraitsComponent>(plant_entity)) return own->ecology;
    static const PlantSpeciesTraits fallback{};
    const auto* registry = world.plant_species_registry();
    return registry != nullptr ? registry->get(plant.species_id).traits : fallback;
}

struct Bounds {
    double min_x, max_x, min_z, max_z;
};

/// Reference forager: eat while food is in reach; otherwise walk at cruise pace to the plant with
/// the most energy per metre within sense range; otherwise keep walking, turning back at the edge.
struct ReferenceForager final : ISystem {
    std::vector<entt::entity> herbivores;
    Bounds bounds;
    ReferenceForager(std::vector<entt::entity> h, Bounds b) : herbivores(std::move(h)), bounds(b) {}
    std::string_view name() const override { return "ReferenceForager"; }
    void tick(SimulationContext& ctx) override {
        auto& r = ctx.registry();
        const auto* plants = ctx.world().plant_spatial_index();
        for (const entt::entity e : herbivores) {
            if (!r.valid(e) || plants == nullptr) continue;
            const Vec3 pos = r.get<TransformComponent>(e).position;
            const Vec3 forward = r.get<HeadingComponent>(e).forward;
            const double reach = r.get<FeedingIntent>(e).reach;
            const auto& eater = r.get<EcologicalTraitComponent>(e);
            double reach_energy = 0.0, reach_damage = 0.0;
            bool food_in_reach = false;
            double best_score = 0.0;
            Vec3 best_dir{};
            plants->for_each_entity_in_radius(r, pos, kSenseRadius, [&](entt::entity plant_entity, double dist_sq) {
                const auto* plant = r.try_get<PlantComponent>(plant_entity);
                if (plant == nullptr || !plant->alive) return;
                const double dist = std::sqrt(dist_sq);
                const PlantSpeciesTraits& traits = TraitsOf(r, ctx.world(), plant_entity, *plant);
                const double harm = DamagePerEu(traits, eater);
                if (dist <= reach + plant->radius) {
                    reach_energy += plant->energy;
                    reach_damage += plant->energy * harm;
                }
                if (plant->energy < kWorthWalkingTo || harm > kSafeDamagePerEu) return;
                const double score = plant->energy * compute_v2_assimilation_efficiency(eater, traits) / (dist + 2.0);
                if (score > best_score) {
                    best_score = score;
                    const Vec3 to = r.get<TransformComponent>(plant_entity).position - pos;
                    best_dir = {to.x / std::max(dist, 1e-6), 0.0, to.z / std::max(dist, 1e-6)};
                }
            });
            // Feeding bites every plant in reach, so only stop where the food in reach is safe overall.
            food_in_reach = reach_energy > kWorthEating && reach_damage <= kSafeDamagePerEu * reach_energy;
            Vec3 direction = forward;
            if (best_score <= 0.0) {
                const double margin = 8.0;
                if (pos.x < bounds.min_x + margin || pos.x > bounds.max_x - margin ||
                    pos.z < bounds.min_z + margin || pos.z > bounds.max_z - margin) {
                    const double cx = 0.5 * (bounds.min_x + bounds.max_x) - pos.x;
                    const double cz = 0.5 * (bounds.min_z + bounds.max_z) - pos.z;
                    const double n = std::max(1e-6, std::hypot(cx, cz));
                    direction = {cx / n, 0.0, cz / n};
                }
            } else {
                direction = best_dir;
            }
            auto& d = ctx.decisions().get_or_create(e);
            d = {};
            d.valid = d.fresh_this_tick = d.meta.valid = d.meta.fresh_this_tick = true;
            d.last_update_tick = d.meta.last_update_tick = ctx.tick_count();
            d.eat = food_in_reach;  // passing bites would include defended plants
            if (food_in_reach) continue;  // stand and eat
            d.turn = std::clamp(std::atan2(forward.x * direction.z - forward.z * direction.x,
                                           forward.x * direction.x + forward.z * direction.z) /
                                    std::numbers::pi * 4.0,
                                -1.0, 1.0);
            d.throttle = d.desired_speed = kCruise;
        }
    }
};

entt::entity SpawnAdult(SimulationApp& app, genetics::GenomeStorage& genomes, genetics::GenomeId id, Vec3 at) {
    auto& r = app.registry();
    const auto e = app.world().create_entity();
    const auto built = genetics::PhenotypeBuilder::build(id, r, e, genomes, &app.world());
    if (!built.ok) throw std::runtime_error(built.msg);
    auto& life = r.get<LifecycleComponent>(e);
    auto& m = r.get<MetabolismComponent>(e);
    const auto* g = genomes.get(id);
    const auto* stages = g->life_stages();
    for (unsigned i = 0; i < stages->size(); ++i) {
        const auto* stage = stages->Get(i);
        if (!stage->reproduction_allowed() && i + 1 != stages->size()) continue;
        life.stage_index = i;
        life.age = stage->age();
        life.energy_scale = stage->energy_scale();
        life.size_scale = stage->size_scale();
        life.reproduction_allowed = false;
        life.gate_multipliers.assign(g->modules()->size(), 1.0);
        if (stage->gate_multipliers()) {
            for (unsigned j = 0; j < std::min(stage->gate_multipliers()->size(), g->modules()->size()); ++j)
                life.gate_multipliers[j] = std::clamp(double(stage->gate_multipliers()->Get(j)), 0.0, 2.0);
        }
        m.max_energy = std::max(1.0, life.base_max_energy * life.energy_scale);
        m.basal_rate = std::max(.01, life.base_basal_rate * std::clamp(life.energy_scale * life.size_scale, .35, 1.25));
        m.energy = 0.5 * m.max_energy;
        m.age = life.age;
        break;
    }
    r.remove<ReproductionComponent>(e);
    const auto& c = r.get<ColliderComponent>(e);
    double support = c.sphere.radius;
    if (c.type == ShapeType::Aabb) support = c.aabb.half_extents.y;
    if (c.type == ShapeType::CapsuleY) support = c.capsule.half_height + c.capsule.radius;
    r.get<TransformComponent>(e).position = {at.x, support - c.offset.y, at.z};
    r.get<HeadingComponent>(e).forward = {1, 0, 0};
    return e;
}

double Sum(const std::array<double, kMaxEcologyResourceBuckets>& v) {
    double s = 0.0;
    for (double x : v) s += x;
    return s;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2 || argc > 5)
            throw std::runtime_error("Usage: forage_arena OUTPUT_DIR [CONDITION:1|2] [HERBIVORES] [MINUTES]");
        const std::filesystem::path output = argv[1];
        std::filesystem::create_directories(output);
        const int condition = argc >= 3 ? std::stoi(argv[2]) : 1;
        const int count = argc >= 4 ? std::stoi(argv[3]) : 10;
        const double minutes = argc >= 5 ? std::stod(argv[4]) : 5.0;
        if (condition != 1 && condition != 2) throw std::runtime_error("CONDITION must be 1 or 2");
        spdlog::set_level(spdlog::level::err);

        genetics::GenomeStorage genomes;
        std::vector<std::pair<std::uint64_t, genetics::GenomeId>> founders;
        for (std::uint64_t seed = 1000; static_cast<int>(founders.size()) < count; ++seed) {
            const auto id = genomes.create_random(seed);
            if (genomes.get(id)->body()->mass_density() <= 780) founders.emplace_back(seed, id);
        }

        const auto resolved = resolve_scenario(ScenarioRequest::from_environment());
        auto scenario = resolved.scenario;
        scenario.initial_population = 0;
        scenario.enable_population_system = false;
        scenario.telemetry.enabled = false;
        scenario.telemetry.profile = TelemetryProfile::Off;
        SimulationConfig config;
        const char* workers = std::getenv("EVOL_WORKER_COUNT");
        config.jobs.worker_count = workers ? std::stoul(workers) : 1;
        SimulationApp app(config);
        setup_scenario(app, genomes, scenario);
        {
            std::ofstream manifest(output / "scenario.json");
            manifest << scenario_provenance_json(scenario, resolved.provenance) << '\n';
        }
        auto& r = app.registry();

        Bounds b{1e30, -1e30, 1e30, -1e30};
        std::vector<Vec3> plant_positions;
        for (auto [e, plant, t] : r.view<PlantComponent, TransformComponent>().each()) {
            b = {std::min(b.min_x, t.position.x), std::max(b.max_x, t.position.x),
                 std::min(b.min_z, t.position.z), std::max(b.max_z, t.position.z)};
            plant_positions.push_back(t.position);
        }
        if (plant_positions.empty()) throw std::runtime_error("World has no plants");

        // Same start for both conditions: each founder starts next to a plant chosen by index.
        std::vector<entt::entity> herbivores;
        for (int i = 0; i < count; ++i) {
            const Vec3 p = plant_positions[(static_cast<std::size_t>(i) * 7919U) % plant_positions.size()];
            herbivores.push_back(SpawnAdult(app, genomes, founders[i].second, {p.x + 1.5, 0.0, p.z}));
            if (r.get<DietComponent>(herbivores.back()).type != DietType::Herbivore)
                throw std::runtime_error("Founder is not a herbivore");
        }
        if (condition == 2) app.scheduler().add_system(FramePhase::Decide, std::make_unique<ReferenceForager>(herbivores, b));

        struct Start { double gross, net, move, energy; };
        std::vector<Start> start;
        for (const entt::entity e : herbivores) {
            const auto& led = r.get<EcologicalFitnessLedgerComponent>(e);
            start.push_back({Sum(led.gross_resource_energy), Sum(led.net_resource_energy), led.movement_cost,
                             r.get<MetabolismComponent>(e).energy});
        }
        double plant_energy_start = 0.0;
        for (auto [e, plant] : r.view<PlantComponent>().each()) plant_energy_start += plant.energy;

        const int ticks = static_cast<int>(minutes * 3600.0);
        std::vector<double> alive_minutes(herbivores.size(), 0.0);
        std::vector<Json> last_state(herbivores.size());
        for (int tick = 0; tick < ticks; ++tick) {
            app.tick();
            for (std::size_t i = 0; i < herbivores.size(); ++i) {
                const entt::entity e = herbivores[i];
                if (!r.valid(e)) continue;
                alive_minutes[i] += app.fixed_dt() / 60.0;
                const Vec3 pos = r.get<TransformComponent>(e).position;
                last_state[i] = {{"energy", r.get<MetabolismComponent>(e).energy},
                                 {"health", r.get<HealthComponent>(e).health},
                                 {"water", r.get<HydrationComponent>(e).water},
                                 {"x", pos.x}, {"y", pos.y}, {"z", pos.z}};
            }
        }

        std::ofstream rows(output / ("C" + std::to_string(condition) + ".jsonl"));
        double total_net = 0.0, total_gross = 0.0, total_move = 0.0, total_alive = 0.0;
        int survivors = 0;
        for (std::size_t i = 0; i < herbivores.size(); ++i) {
            const entt::entity e = herbivores[i];
            Json row{{"condition", condition}, {"founder_seed", founders[i].first}, {"alive", r.valid(e)},
                     {"alive_minutes", alive_minutes[i]}, {"last_state", last_state[i]}};
            if (r.valid(e)) {
                const auto& led = r.get<EcologicalFitnessLedgerComponent>(e);
                const double gross = Sum(led.gross_resource_energy) - start[i].gross;
                const double net = Sum(led.net_resource_energy) - start[i].net;
                const double move = led.movement_cost - start[i].move;
                row.update({{"gross_intake", gross}, {"assimilated", net}, {"movement_cost", move},
                            {"energy_change", r.get<MetabolismComponent>(e).energy - start[i].energy},
                            {"basal_rate", r.get<MetabolismComponent>(e).basal_rate},
                            {"feeding_rate", r.get<FeedingIntent>(e).rate}});
                total_net += net;
                total_gross += gross;
                total_move += move;
                total_alive += alive_minutes[i];
                ++survivors;
            }
            rows << row.dump() << '\n';
        }
        double plant_energy_end = 0.0;
        for (auto [e, plant] : r.view<PlantComponent>().each()) plant_energy_end += plant.energy;
        const double per_min = total_alive > 0 ? 1.0 / total_alive : 0.0;
        Json summary{{"condition", condition}, {"herbivores", count}, {"minutes", minutes}, {"survivors", survivors},
                     {"assimilated_per_herbivore_min", total_net * per_min},
                     {"gross_per_herbivore_min", total_gross * per_min},
                     {"movement_per_herbivore_min", total_move * per_min},
                     {"plant_energy_start", plant_energy_start}, {"plant_energy_end", plant_energy_end}};
        std::ofstream(output / ("C" + std::to_string(condition) + "_summary.json")) << summary.dump(1) << '\n';
        std::cout << summary.dump() << '\n';
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
