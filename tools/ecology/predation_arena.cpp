#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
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
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/components/plant.h"

using namespace evolution::sim;
using Json = nlohmann::json;
namespace genetics = evolution::genetics;

double speed(const Vec3& v) { return std::hypot(v.x, v.z); }

// Registered after scenario inference in Decide; no production system is replaced.
struct ArenaControl final : ISystem {
    entt::entity predator, prey;
    int condition;
    double distance_before{}, prey_energy_before{}, health_before{}, pred_energy_before{};
    double basal_before{}, prey_basal_before{}, pursuit_before{};
    bool target_before{}, attack_before{};
    ArenaControl(entt::entity p, entt::entity q, int c) : predator(p), prey(q), condition(c) {}
    std::string_view name() const override { return "ArenaControl"; }
    void tick(SimulationContext& ctx) override {
        auto& r = ctx.registry();
        if (!r.valid(predator) || !r.valid(prey)) return;
        auto force = [&](entt::entity e, Vec3 direction, bool move, bool attack) {
            auto& d = ctx.decisions().get_or_create(e);
            d = {};
            d.valid = d.fresh_this_tick = d.meta.valid = d.meta.fresh_this_tick = true;
            d.last_update_tick = d.meta.last_update_tick = ctx.tick_count();
            const auto f = r.get<HeadingComponent>(e).forward;
            d.turn = std::clamp(std::atan2(f.x*direction.z-f.z*direction.x,
                                         f.x*direction.x+f.z*direction.z) / std::numbers::pi, -1.0, 1.0);
            if (!move) d.turn = 0;
            d.throttle = d.desired_speed = move ? 1.0 : 0.0;
            d.attack = attack;
        };
        const auto p = r.get<TransformComponent>(predator).position;
        const auto q = r.get<TransformComponent>(prey).position;
        if (condition >= 2 && condition <= 4) force(predator, q-p, true, true);
        if (condition == 1 || condition == 2) force(prey, {1,0,0}, false, false);
        if (condition == 3) force(prey, {1,0,0}, true, false);
        if (condition == 4) {
            const double angle = (ctx.tick_count()%60 < 30 ? 1.0 : -1.0)*std::numbers::pi/4;
            force(prey, {std::cos(angle),0,std::sin(angle)}, true, false);
        }
        if (condition == 6) {
            force(predator, {1,0,0}, true, false);
            force(prey, {1,0,0}, true, false);
        }
        distance_before = speed(q-p);
        prey_energy_before = r.get<MetabolismComponent>(prey).energy;
        pred_energy_before = r.get<MetabolismComponent>(predator).energy;
        health_before = r.get<HealthComponent>(prey).health;
        basal_before = r.get<MetabolismComponent>(predator).basal_rate;
        prey_basal_before = r.get<MetabolismComponent>(prey).basal_rate;
        const auto& pursuit = r.get<PursuitComponent>(predator);
        pursuit_before = pursuit.pursuit_time;
        target_before = pursuit.target_entity == prey;
        const auto* d = ctx.decisions().try_get(predator);
        attack_before = d && d->attack;
    }
};

struct ArenaObservation final : ISystem {
    std::function<void(SimulationContext&)> observe;
    explicit ArenaObservation(std::function<void(SimulationContext&)> f) : observe(std::move(f)) {}
    std::string_view name() const override { return "ArenaObservation"; }
    void tick(SimulationContext& ctx) override { observe(ctx); }
};

entt::entity founder(SimulationApp& app, genetics::GenomeStorage& genomes,
                     genetics::GenomeId id, double x) {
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
        if (!stage->reproduction_allowed() && i+1 != stages->size()) continue;
        life.stage_index = i;
        life.age = stage->age();
        life.energy_scale = stage->energy_scale();
        life.size_scale = stage->size_scale();
        life.reproduction_allowed = stage->reproduction_allowed();
        life.gate_multipliers.assign(g->modules()->size(), 1.0);
        if (stage->gate_multipliers()) {
            for (unsigned j=0; j<std::min(stage->gate_multipliers()->size(), g->modules()->size()); ++j)
                life.gate_multipliers[j] = std::clamp(double(stage->gate_multipliers()->Get(j)),0.0,2.0);
        }
        m.max_energy = std::max(1.0, life.base_max_energy*life.energy_scale);
        m.basal_rate = std::max(.01,life.base_basal_rate*std::clamp(life.energy_scale*life.size_scale,.35,1.25));
        m.energy = m.max_energy*app.world().evolution_tuning()->starting_energy_fraction;
        m.age = life.age;
        break;
    }
    r.remove<ReproductionComponent>(e);
    const auto& c = r.get<ColliderComponent>(e);
    double support = c.sphere.radius;
    if (c.type == ShapeType::Aabb) support = c.aabb.half_extents.y;
    if (c.type == ShapeType::CapsuleY) support = c.capsule.half_height+c.capsule.radius;
    r.get<TransformComponent>(e).position = {x,support-c.offset.y,800};
    r.get<HeadingComponent>(e).forward = {1,0,0};
    return e;
}

Json body(SimulationApp& app, genetics::GenomeStorage& g, entt::entity e, std::uint64_t seed) {
    const auto& r = app.registry();
    const auto& l = r.get<LocomotionTraitsComponent>(e);
    const auto& m = r.get<MetabolismComponent>(e);
    const auto* combat = r.try_get<CombatComponent>(e);
    const auto c = combat ? *combat : CombatComponent{};
    const auto id = r.get<GenomeHandleComponent>(e).id;
    return {{"seed",seed},{"genome_id",id},{"density",g.get(id)->body()->mass_density()},
        {"max_speed",l.max_speed},{"acceleration",l.acceleration},{"turn_rate",l.turn_rate},
        {"initial_energy",m.energy},{"max_energy",m.max_energy},{"basal_rate",m.basal_rate},
        {"health",r.get<HealthComponent>(e).health},{"attack_power",c.attack_power},
        {"cooldown",c.attack_cooldown},{"reach",c.attack_reach},{"conversion",c.conversion_efficiency},
        {"damage_taken_scale",r.get<MorphologyComponent>(e).damage_taken_scale}};
}

int main(int argc, char** argv) {
    try {
        if (argc < 2 || argc > 5) throw std::runtime_error("Usage: predation_arena OUTPUT_DIRECTORY [CONDITION:1..6 [PAIR:0..4 [DISTANCE:1|4|10]]]");
        const std::filesystem::path output = argv[1];
        std::filesystem::create_directories(output);
        const int selected = argc >= 3 ? std::stoi(argv[2]) : 0;
        const int selected_pair = argc >= 4 ? std::stoi(argv[3]) : -1;
        const double selected_distance = argc >= 5 ? std::stod(argv[4]) : 0;
        spdlog::set_level(spdlog::level::err);
        genetics::GenomeStorage genomes;
        std::vector<std::pair<std::uint64_t,genetics::GenomeId>> predators, prey;
        for (std::uint64_t seed=1000; predators.size()<5 || prey.size()<5; ++seed) {
            const auto id = genomes.create_random(seed);
            auto& cohort = genomes.get(id)->body()->mass_density()>780 ? predators : prey;
            if (cohort.size()<5) cohort.emplace_back(seed,id);
        }
        std::ofstream summaries(output/"summary.jsonl");
        summaries.exceptions(std::ios::failbit|std::ios::badbit);
        for (int condition=1;condition<=6;++condition) {
            if (selected && condition!=selected) continue;
            for (int pair=0;pair<5;++pair) for (double distance : {1.,4.,10.}) {
                if (selected_pair >= 0 && pair != selected_pair) continue;
                if (selected_distance && distance != selected_distance) continue;
                if (condition==6 && distance!=1) continue;
                const auto resolved = resolve_scenario(ScenarioRequest{.scenario_name="product_viewer"});
                auto scenario = resolved.scenario;
                scenario.initial_population = 0;
                scenario.environment.plants.initial_count = 0;
                scenario.environment.terrain = {.width_cells=129,.height_cells=129,.cell_size=16.,.elevation_scale=0.,.seed=1337};
                scenario.environment.water.water_level_percentile = 0.;
                scenario.environment.water.river_depth_scale = 0.;
                scenario.environment.soil.width_cells = scenario.environment.soil.height_cells = 33;
                scenario.environment.soil.cell_size = 64.;
                scenario.enable_population_system = false;
                scenario.enable_species_index = false;
                scenario.telemetry.enabled = false;
                scenario.telemetry.profile = TelemetryProfile::Off;
                SimulationConfig config;
                const char* workers = std::getenv("EVOL_WORKER_COUNT");
                config.jobs.worker_count = workers ? std::stoul(workers) : 1;
                SimulationApp app(config);
                setup_scenario(app,genomes,scenario);
                if (!std::filesystem::exists(output/"scenario.json")) {
                    std::ofstream manifest(output/"scenario.json");
                    manifest.exceptions(std::ios::failbit|std::ios::badbit);
                    manifest << scenario_provenance_json(scenario,resolved.provenance) << '\n';
                }
                auto& r = app.registry();
                const auto p = founder(app,genomes,predators[pair].second,800);
                const auto q = founder(app,genomes,prey[pair].second,800+(condition==6?100:distance));
                if (r.get<DietComponent>(p).type!=DietType::Carnivore || r.get<DietComponent>(q).type!=DietType::Herbivore)
                    throw std::runtime_error("Founder diet mismatch");
                auto controller = std::make_unique<ArenaControl>(p,q,condition);
                auto* control = controller.get();
                app.scheduler().add_system(FramePhase::Decide,std::move(controller));
                Json summary{{"condition",condition},{"pair",pair},{"start_distance",distance},
                    {"predator",body(app,genomes,p,predators[pair].first)},
                    {"prey",body(app,genomes,q,prey[pair].first)},
                    {"damage_scale",scenario.predation_damage_scale},
                    {"cooldown_scale",scenario.attack_cooldown_scale},
                    {"timeout_scale",scenario.pursuit_timeout_scale},
                    {"pursuit_blend",scenario.predation_locomotion_pursuit_blend}};
                std::ofstream ticks(output/("C"+std::to_string(condition)+"_pair"+std::to_string(pair)+"_d"+std::to_string(int(distance))+".csv"));
                ticks.exceptions(std::ios::failbit|std::ios::badbit);
                ticks.precision(17);
                ticks << "tick,distance_before,distance_after,target_before,target_after,pursuit_before,pursuit_after,attack_before,attack_after,hit,damage,prey_health,predator_reserve,prey_reserve,predator_movement,prey_movement,predator_upkeep,prey_upkeep,predator_speed,prey_speed\n";
                double movement=0,upkeep=0,retained=0,total_damage=0;
                int hits=0,timeouts=0,acquisitions=0,in_reach=0,attack_ticks=0,target_ticks=0,contact_attack=0;
                double max_p_speed=0,max_q_speed=0,max_p_accel=0,max_q_accel=0;
                Vec3 previous_p{},previous_q{};
                bool killed=false;
                double death_reserve=0;
                const double initial = r.get<MetabolismComponent>(p).energy;
                int tick=0;
                MetabolismComponent pm_snapshot, qm_snapshot;
                PursuitComponent pursuit_snapshot;
                double health_snapshot{}, p_move_snapshot{}, q_move_snapshot{}, gain_snapshot{};
                bool attack_snapshot{};
                app.scheduler().add_system(FramePhase::ResolveEcology, std::make_unique<ArenaObservation>([&](SimulationContext& ctx) {
                    if (!r.view<PlantComponent>().empty() || r.view<MetabolismComponent>().size()!=2)
                        throw std::runtime_error("Arena acquired extra organisms");
                    pm_snapshot=r.get<MetabolismComponent>(p);
                    qm_snapshot=r.get<MetabolismComponent>(q);
                    pursuit_snapshot=r.get<PursuitComponent>(p);
                    health_snapshot=r.get<HealthComponent>(q).health;
                    p_move_snapshot=r.get<LocomotionStateComponent>(p).movement_cost_last;
                    q_move_snapshot=r.get<LocomotionStateComponent>(q).movement_cost_last;
                    gain_snapshot=r.get<EcologicalFitnessLedgerComponent>(p).prey_energy_gained;
                    const auto* d=ctx.decisions().try_get(p);
                    attack_snapshot=d && d->attack;
                }));
                for (;tick<(condition==6?600:3600);) {
                    app.tick(); ++tick;
                    const auto& pm=pm_snapshot;
                    const auto& qm=qm_snapshot;
                    const auto& pursuit=pursuit_snapshot;
                    const bool attack=attack_snapshot;
                    const double health=health_snapshot;
                    const double damage=std::max(0.,control->health_before-health);
                    const double p_move=p_move_snapshot;
                    const double q_move=q_move_snapshot;
                    const double p_up=std::min(std::max(0.,control->pred_energy_before-p_move),control->basal_before*app.fixed_dt());
                    const double gain=gain_snapshot;
                    movement+=p_move; upkeep+=p_up; retained=gain;
                    hits+=damage>0; total_damage+=damage;
                    const bool target=pursuit.target_entity==q;
                    acquisitions+=target && !control->target_before;
                    const bool timeout=control->target_before && !target &&
                        control->pursuit_before+app.fixed_dt()>pursuit.max_pursuit_time*scenario.pursuit_timeout_scale && health>0;
                    timeouts+=timeout;
                    const bool reach=control->distance_before<=summary["predator"]["reach"].get<double>();
                    in_reach+=reach; attack_ticks+=attack; target_ticks+=target; contact_attack+=reach&&attack;
                    const auto pv=r.valid(p)?r.get<KinematicsComponent>(p).linear_velocity:previous_p;
                    const auto qv=r.valid(q)?r.get<KinematicsComponent>(q).linear_velocity:previous_q;
                    max_p_speed=std::max(max_p_speed,speed(pv)); max_q_speed=std::max(max_q_speed,speed(qv));
                    max_p_accel=std::max(max_p_accel,speed(pv-previous_p)/app.fixed_dt());
                    max_q_accel=std::max(max_q_accel,speed(qv-previous_q)/app.fixed_dt());
                    previous_p=pv; previous_q=qv;
                    const double after=r.valid(p)&&r.valid(q)?speed(r.get<TransformComponent>(q).position-r.get<TransformComponent>(p).position):control->distance_before;
                    ticks << tick << ',' << control->distance_before << ',' << after << ',' << control->target_before << ',' << target << ','
                        << control->pursuit_before << ',' << pursuit.pursuit_time << ',' << control->attack_before << ',' << attack << ',' << (damage>0) << ','
                        << damage << ',' << health << ',' << pm.energy << ',' << qm.energy << ',' << p_move << ',' << q_move << ',' << p_up << ','
                        << std::min(std::max(0.,control->prey_energy_before-q_move-(health<=0?retained:0.)),control->prey_basal_before*app.fixed_dt()) << ',' << speed(pv) << ',' << speed(qv) << '\n';
                    if (health<=0) {
                        killed=true;
                        death_reserve=control->prey_energy_before-q_move;
                        break;
                    }
                    if (pm.energy<=0 || qm.energy<=0) break;
                }
                summary.update({{"ticks",tick},{"elapsed_s",tick*app.fixed_dt()},{"kill",killed},
                    {"time_to_kill_s",killed?Json(tick*app.fixed_dt()):Json(nullptr)},
                    {"hits",hits},{"damage",total_damage},{"timeouts",timeouts},{"acquisitions",acquisitions},
                    {"in_reach_ticks",in_reach},{"attack_ticks",attack_ticks},{"target_ticks",target_ticks},{"contact_attack_ticks",contact_attack},
                    {"movement_spent",movement},{"upkeep_spent",upkeep},{"energy_retained",retained},
                    {"prey_reserve_at_death",killed?Json(death_reserve):Json(nullptr)},
                    {"predator_net_energy",retained-movement-upkeep},{"predator_reserve_change",pm_snapshot.energy-initial},
                    {"predator_final_energy",pm_snapshot.energy},{"prey_final_energy",qm_snapshot.energy},
                    {"predator_measured_max_speed",max_p_speed},{"prey_measured_max_speed",max_q_speed},
                    {"predator_measured_max_acceleration",max_p_accel},{"prey_measured_max_acceleration",max_q_accel}});
                summaries << summary.dump() << '\n'; summaries.flush();
                std::cout << "C" << condition << " pair=" << pair << " distance=" << distance << " kill=" << killed << " hits=" << hits << "\n" << std::flush;
            }
        }
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
