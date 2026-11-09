#include <algorithm>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/reproduction.h"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/state_digest.h"

using namespace evolution::sim;
using Json = nlohmann::json;

int main(int argc, char** argv) {
    try {
        if (argc != 3 || std::string(argv[1]) != "--output") {
            throw std::runtime_error("Usage: genome_census --output FILE");
        }
        const std::filesystem::path output = argv[2];
        spdlog::set_level(spdlog::level::err);
        const auto resolved = resolve_scenario(ScenarioRequest{.scenario_name = "product_viewer"});
        SimulationConfig runtime{};
        runtime.jobs.serial_mode = true;
        SimulationApp app(runtime);
        evolution::genetics::GenomeStorage genomes;
        setup_scenario(app, genomes, resolved.scenario);
        Json report{{"schema", "genome-census-v1"}, {"scenario_name", "product_viewer"},
                    {"genome_seed", resolved.scenario.genome_seed},
                    {"plant_seed", resolved.scenario.environment.plants.seed},
                    {"reproduction_seed", resolved.scenario.reproduction_seed},
                    {"fixed_dt", app.fixed_dt()}, {"serial_jobs", true},
                    {"scenario", Json::parse(scenario_provenance_json(resolved.scenario, resolved.provenance))},
                    {"samples", Json::array()}};
        for (const int seconds : {60, 120, 300}) {
            const auto target_tick = static_cast<std::uint64_t>(std::llround(seconds / app.fixed_dt()));
            while (app.tick_count() < target_tick) app.tick();
            auto& registry = app.registry();
            std::vector<entt::entity> creatures;
            for (auto entity : registry.view<EntityStableIdComponent, MetabolismComponent, GenomeHandleComponent>()) {
                creatures.push_back(entity);
            }
            std::sort(creatures.begin(), creatures.end(), [&](auto a, auto b) {
                return registry.get<EntityStableIdComponent>(a).id < registry.get<EntityStableIdComponent>(b).id;
            });
            Json rows = Json::array();
            for (const auto entity : creatures) {
                const auto genome_id = registry.get<GenomeHandleComponent>(entity).id;
                const auto* genome = genomes.get(genome_id);
                if (genome == nullptr || genome->body() == nullptr || genome->cached() == nullptr ||
                    genome->cached()->trait_latent() == nullptr || genome->cached()->trait_latent()->size() != 8) {
                    throw std::runtime_error("Creature lacks canonical genome/body/trait cache");
                }
                const auto* body = genome->body();
                const auto& collider = registry.get<ColliderComponent>(entity);
                Vec3 half{collider.sphere.radius, collider.sphere.radius, collider.sphere.radius};
                if (collider.type == ShapeType::Aabb) half = collider.aabb.half_extents;
                if (collider.type == ShapeType::CapsuleY) {
                    half = {collider.capsule.radius, collider.capsule.half_height + collider.capsule.radius,
                            collider.capsule.radius};
                }
                Json parents = Json::array();
                if (genome->parents() != nullptr) for (auto id : *genome->parents()) parents.push_back(id);
                Json parent_entities = Json::array();
                if (const auto* parentage = registry.try_get<ParentageComponent>(entity)) {
                    for (auto parent : {parentage->parent_a, parentage->parent_b}) {
                        const auto* stable = registry.valid(parent) ? registry.try_get<EntityStableIdComponent>(parent) : nullptr;
                        parent_entities.push_back(stable != nullptr ? Json(stable->id) : Json(nullptr));
                    }
                }
                const auto& lineage = registry.get<LineageComponent>(entity);
                Json latent = Json::array();
                for (float value : *genome->cached()->trait_latent()) latent.push_back(value);
                const auto* species = app.world().species_index_system();
                rows.push_back({{"stable_id", registry.get<EntityStableIdComponent>(entity).id},
                    {"genome_id", genome_id}, {"parent_genome_ids", parents}, {"parent_stable_ids", parent_entities},
                    {"generation", genome->generation()}, {"lineage_generation", lineage.generation},
                    {"lineage_parent_genome_ids", {lineage.parent_genome_a, lineage.parent_genome_b}},
                    {"species_id", species != nullptr ? species->get_species(genome_id) : 0},
                    {"body_shape", static_cast<unsigned>(body->shape())},
                    {"size_xyz", {body->size()->x(), body->size()->y(), body->size()->z()}},
                    {"collider_shape", static_cast<unsigned>(collider.type)},
                    {"collider_half_extents_xyz", {half.x, half.y, half.z}},
                    {"collider_extents_xyz", {2.0 * half.x, 2.0 * half.y, 2.0 * half.z}},
                    {"collider_offset_xyz", {collider.offset.x, collider.offset.y, collider.offset.z}},
                    {"mass_density", body->mass_density()},
                    {"colour_rgb", {body->color()->x(), body->color()->y(), body->color()->z()}},
                    {"trait_latent", latent}, {"brain_params", genome->cached()->brain_params()},
                    {"diet", static_cast<unsigned>(registry.get<DietComponent>(entity).type)}});
            }
            report["samples"].push_back({{"requested_time_s", seconds}, {"tick", app.tick_count()},
                                         {"sim_time_s", app.simulation_time()}, {"creatures", rows}});
            std::cout << "t=" << seconds << " creatures=" << creatures.size() << std::endl;
        }
        report["final_ecs_digest"] = Json::object();
        for (const auto& section : digest_registry_state(app.registry())) report["final_ecs_digest"][section.name] = section.digest.hex();
        if (!output.parent_path().empty()) std::filesystem::create_directories(output.parent_path());
        std::ofstream file;
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(output);
        file << report.dump(2) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
