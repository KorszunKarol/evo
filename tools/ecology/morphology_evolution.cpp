// One run of the body-plan evolution experiment (documentation/simulation/
// morphology_evolution_results.md). Runs the default product_viewer world with
// a given seed offset under SELECTION (body plans act physically) or NEUTRAL
// (every plan has the reference body's physics) and records, per creature,
// its developed body, parents, habitat use and lifetime, plus the alive set
// every 60 s. tools/ecology/analyze_morphology_evolution.py does the statistics.
#include <algorithm>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/reproduction.h"
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "evolution/genetics/body_plan.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/state_digest.h"

using namespace evolution::sim;
using Json = nlohmann::json;

namespace {

struct CreatureRecord {
    Json body;
    double first_seen{0.0};
    double last_seen{0.0};
    double observed_s{0.0};
    double water_s{0.0};
    double slope_deg_sum{0.0};
    std::uint32_t generation{0};
    std::vector<std::uint64_t> parents;
};

Json BodyJson(const evolution::genetics::BodyPlanGenes& plan, double density) {
    const auto m = evolution::genetics::DevelopBody(plan, density);
    return {{"mass", m.mass},
            {"length", m.length},
            {"height", m.height},
            {"width", m.width},
            {"trunk_length", m.trunk_length},
            {"max_girth", m.max_girth},
            {"segments", m.segment_count},
            {"leg_pairs", m.leg_pairs},
            {"hip_height", m.hip_height},
            {"leg_thickness", m.mean_leg_thickness},
            {"tipping_ratio", m.com_height / std::max(0.02, m.support_half_width)},
            {"swim_form", m.swim_form},
            {"neck", m.neck_length},
            {"tail", m.tail_length},
            {"armour", m.armour},
            {"mouth", m.mouth},
            {"density", density}};
}

std::uint64_t Arg(int argc, char** argv, const std::string& name, std::uint64_t fallback) {
    for (int i = 1; i + 1 < argc; ++i) {
        if (argv[i] == name) return std::stoull(argv[i + 1]);
    }
    return fallback;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        std::string output;
        for (int i = 1; i + 1 < argc; ++i) {
            if (std::string(argv[i]) == "--output") output = argv[i + 1];
        }
        if (output.empty()) {
            throw std::runtime_error("Usage: morphology_evolution --seed K --neutral 0|1 --minutes M --output FILE");
        }
        const auto seed = Arg(argc, argv, "--seed", 1);
        const bool neutral = Arg(argc, argv, "--neutral", 0) != 0;
        const auto minutes = Arg(argc, argv, "--minutes", 30);
        spdlog::set_level(spdlog::level::err);

        auto resolved = resolve_scenario(ScenarioRequest{.scenario_name = "product_viewer"});
        SimulationScenario scenario = resolved.scenario;
        // Same world and plants; founders, mutation and reproduction draws vary by seed.
        scenario.genome_seed += seed * 0x9E3779B97F4A7C15ULL;
        scenario.reproduction_seed += seed * 0xBF58476D1CE4E5B9ULL;
        scenario.morphology_neutral = neutral;

        SimulationConfig runtime{};
        runtime.jobs.serial_mode = true;
        SimulationApp app(runtime);
        evolution::genetics::GenomeStorage genomes;
        setup_scenario(app, genomes, scenario);
        const Terrain* terrain = app.world().terrain();
        const WaterMap* water = app.world().water_map();

        std::map<std::uint64_t, CreatureRecord> creatures;
        Json alive_at = Json::object();
        Json population = Json::array();
        const double dt = app.fixed_dt();
        const auto per_second = static_cast<std::uint64_t>(std::llround(1.0 / dt));
        const auto end_tick = static_cast<std::uint64_t>(std::llround(static_cast<double>(minutes) * 60.0 / dt));
        std::vector<double> tick_ms;
        tick_ms.reserve(end_tick);
        double creature_seconds = 0.0;
        const auto wall_start = std::chrono::steady_clock::now();

        while (app.tick_count() < end_tick) {
            const auto t0 = std::chrono::steady_clock::now();
            app.tick();
            tick_ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            if (app.tick_count() % per_second != 0) continue;
            const double now = static_cast<double>(app.tick_count()) * dt;
            auto& registry = app.registry();
            Json alive = Json::array();
            for (auto entity : registry.view<EntityStableIdComponent, TransformComponent, GenomeHandleComponent>()) {
                const auto id = registry.get<EntityStableIdComponent>(entity).id;
                const Vec3 p = registry.get<TransformComponent>(entity).position;
                auto [it, inserted] = creatures.try_emplace(id);
                auto& record = it->second;
                if (inserted) {
                    const auto* genome = genomes.get(registry.get<GenomeHandleComponent>(entity).id);
                    const auto* body = genome != nullptr ? genome->body() : nullptr;
                    if (body == nullptr) throw std::runtime_error("creature without genome body");
                    record.body = BodyJson(evolution::genetics::PlanGenes(*body), body->mass_density());
                    record.first_seen = now;
                    if (const auto* lineage = registry.try_get<LineageComponent>(entity)) {
                        record.generation = lineage->generation;
                    }
                    if (const auto* parentage = registry.try_get<ParentageComponent>(entity)) {
                        for (auto parent : {parentage->parent_a, parentage->parent_b}) {
                            if (!registry.valid(parent)) continue;
                            if (const auto* stable = registry.try_get<EntityStableIdComponent>(parent)) {
                                if (std::find(record.parents.begin(), record.parents.end(), stable->id) ==
                                    record.parents.end()) {
                                    record.parents.push_back(stable->id);
                                }
                            }
                        }
                    }
                }
                record.last_seen = now;
                record.observed_s += 1.0;
                creature_seconds += 1.0;
                if (water != nullptr && water->depth(p.x, p.z) > 0.05) record.water_s += 1.0;
                if (terrain != nullptr) {
                    const Vec3 n = terrain->normal(p.x, p.z);
                    record.slope_deg_sum += std::acos(std::clamp(n.y, -1.0, 1.0)) * 57.29577951308232;
                }
                alive.push_back(id);
            }
            if (app.tick_count() % (per_second * 60) == 0) {
                alive_at[std::to_string(static_cast<int>(std::lround(now)))] = alive;
                population.push_back({{"t", now}, {"creatures", alive.size()}});
            }
        }
        const double wall_s =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - wall_start).count();

        Json rows = Json::object();
        for (const auto& [id, r] : creatures) {
            rows[std::to_string(id)] = {{"body", r.body},
                                        {"first_seen", r.first_seen},
                                        {"last_seen", r.last_seen},
                                        {"observed_s", r.observed_s},
                                        {"water_fraction", r.observed_s > 0 ? r.water_s / r.observed_s : 0.0},
                                        {"mean_slope_deg", r.observed_s > 0 ? r.slope_deg_sum / r.observed_s : 0.0},
                                        {"generation", r.generation},
                                        {"parents", r.parents}};
        }
        std::vector<double> sorted = tick_ms;
        std::sort(sorted.begin(), sorted.end());
        const auto q = [&](double p) { return sorted[static_cast<std::size_t>(p * (sorted.size() - 1))]; };
        Json digest = Json::object();
        for (const auto& section : digest_registry_state(app.registry())) digest[section.name] = section.digest.hex();
        Json report{{"schema", "morphology-evolution-v1"},
                    {"seed", seed},
                    {"condition", neutral ? "NEUTRAL" : "SELECTION"},
                    {"minutes", minutes},
                    {"genome_seed", scenario.genome_seed},
                    {"reproduction_seed", scenario.reproduction_seed},
                    {"population", population},
                    {"alive_at", alive_at},
                    {"creatures", rows},
                    {"timing", {{"wall_s", wall_s},
                                {"creature_seconds", creature_seconds},
                                {"tick_ms_p50", q(0.5)},
                                {"tick_ms_p95", q(0.95)},
                                {"tick_ms_p99", q(0.99)}}},
                    {"final_ecs_digest", digest}};
        std::ofstream(output) << report.dump() << '\n';
        std::cout << "seed=" << seed << " condition=" << report["condition"].get<std::string>()
                  << " creatures_seen=" << creatures.size() << " final="
                  << (population.empty() ? 0 : population.back()["creatures"].get<int>()) << " wall_s=" << wall_s
                  << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
