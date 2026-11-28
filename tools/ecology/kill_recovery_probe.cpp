// Read-only production diagnostic: measures how much of each predation kill its killer
// actually eats in the real C++ product_viewer ecosystem (AffinityBrain + RawOpticsV1 +
// BiomechanicsV2 + FloraV3), and classifies every post-kill tick into mutually exclusive
// bottlenecks (eating, out_of_reach, plant_lock, strike_lock, other_carcass, no_eat_intent,
// already_full, zero_rate_or_charge). Zero changes to simulation behaviour.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <spdlog/spdlog.h>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/action_observation.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/components/biomechanics_v2.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/simulation_app.h"

namespace {

using namespace evolution::sim;
namespace bio = biomechanics_v2;

struct PrevCarcass {
    int grams{0};
    bio::Count energy_uJ{0};
    Vec3 position{};
    double surface_N_m{0.0};
};

struct PrevCreature {
    EntityStableId id{0};
    Vec3 position{};
    double fibre{0.5};
    DietType diet{DietType::Herbivore};
    std::uint64_t last_attack_tick{kNoObservedTick};
    EntityStableId last_attack_target{0};
};

struct KillRecord {
    std::uint64_t carcass_id{0};
    EntityStableId killer_id{0};
    EntityStableId victim_id{0};
    std::uint64_t born_tick{0};
    Vec3 position{};
    double surface_N_m{0.0};
    double killer_fibre{0.0};
    DietType killer_diet{DietType::Herbivore};
    int deposited_g{0};
    bio::Count deposited_uJ{0};
    int killer_eaten_g{0};
    bio::Count killer_eaten_uJ{0};
    int other_eaten_g{0};
    bio::Count other_eaten_uJ{0};
    int decay_g{0};
    bio::Count decay_uJ{0};
    // First-30s post-kill killer tick breakdown while carcass is alive
    std::uint64_t t_eating_own{0};
    std::uint64_t t_out_of_reach{0};
    std::uint64_t t_plant_lock{0};
    std::uint64_t t_strike_lock{0};
    std::uint64_t t_other_carcass{0};
    std::uint64_t t_no_eat_intent{0};
    std::uint64_t t_already_full{0};
    std::uint64_t t_zero_rate_or_charge{0};
    std::uint64_t t_killer_dead{0};
    double dist_1s{-1.0};
    double dist_5s{-1.0};
    double dist_15s{-1.0};
    double dist_at_birth{-1.0};
};

struct SeedSummary {
    int seed{0};
    int total_carcasses{0};
    int predation_kills{0};
    int natural_deaths{0};
    int kills_with_any_killer_bite{0};
    int kills_with_killer_ge_10pct{0};
    double pred_deposited_kJ{0.0};
    double pred_killer_kJ{0.0};
    double pred_other_kJ{0.0};
    double pred_decay_kJ{0.0};
    double pred_remaining_kJ{0.0};
    double nat_deposited_kJ{0.0};
    double nat_eaten_kJ{0.0};
    std::uint64_t t_eating_own{0};
    std::uint64_t t_out_of_reach{0};
    std::uint64_t t_plant_lock{0};
    std::uint64_t t_strike_lock{0};
    std::uint64_t t_other_carcass{0};
    std::uint64_t t_no_eat_intent{0};
    std::uint64_t t_already_full{0};
    std::uint64_t t_zero_rate_or_charge{0};
    std::uint64_t t_killer_dead{0};
    double sum_dist_birth{0.0};
    int n_dist_birth{0};
    double sum_dist_1s{0.0};
    int n_dist_1s{0};
    double sum_dist_5s{0.0};
    int n_dist_5s{0};
    double sum_dist_15s{0.0};
    int n_dist_15s{0};
    double sum_killer_fibre{0.0};
    int killer_carn_diet{0};
    int final_creatures{0};
};

SeedSummary run_seed(int seed, int minutes) {
    ScenarioRequest req{};
    req.scenario_name = "product_viewer";
    req.raw_overrides = {
        {"EVOL_GENOME_SEED", std::to_string(seed), "probe"},
        {"EVOL_REPRODUCTION_SEED", std::to_string(seed), "probe"},
    };
    auto scenario = resolve_scenario(req).scenario;
    scenario.telemetry.enabled = false;

    SimulationConfig cfg{};
    cfg.jobs.worker_count = 4;
    SimulationApp app(cfg);
    evolution::genetics::GenomeStorage genomes;
    setup_scenario(app, genomes, scenario);

    const std::uint64_t total_ticks = static_cast<std::uint64_t>(minutes) * 60ULL * 60ULL;
    const auto& registry = app.registry();
    const auto* carcasses = registry.ctx().get<CarcassField*>();

    std::unordered_map<std::uint64_t, PrevCarcass> prev_carcasses;
    std::unordered_map<EntityStableId, PrevCreature> prev_creatures;
    std::unordered_map<std::uint64_t, KillRecord> kills_by_carcass;
    std::unordered_map<std::uint64_t, PrevCarcass> natural_by_carcass;
    double nat_deposited_kJ = 0.0;
    double nat_eaten_kJ = 0.0;
    int natural_deaths = 0;
    int total_carcasses = 0;

    // Last attacker seen per victim id (persists across ticks because strike can kill across 1-2 ticks)
    std::unordered_map<EntityStableId, std::pair<EntityStableId, std::uint64_t>> last_attacker_of;

    for (std::uint64_t step = 0; step < total_ticks; ++step) {
        const std::uint64_t tick = static_cast<std::uint64_t>(app.tick_count());

        prev_carcasses.clear();
        for (const auto& c : carcasses->carcasses) {
            prev_carcasses[c.id] = PrevCarcass{c.pool.grams, c.pool.energy_uJ, c.position, c.pool.surface_N_m};
        }

        prev_creatures.clear();
        auto pre_view = registry.view<const EntityStableIdComponent, const TransformComponent,
                                      const BiomechanicsV2, const DietComponent>();
        for (const auto entity : pre_view) {
            const auto id = pre_view.get<const EntityStableIdComponent>(entity).id;
            const auto& pos = pre_view.get<const TransformComponent>(entity).position;
            const auto& body = pre_view.get<const BiomechanicsV2>(entity);
            const auto diet = pre_view.get<const DietComponent>(entity).type;
            std::uint64_t atk_tick = kNoObservedTick;
            EntityStableId atk_target = 0;
            if (const auto* obs = registry.try_get<const ActionObservationComponent>(entity)) {
                atk_tick = obs->last_attack_tick;
                atk_target = obs->last_attack_target;
                if (atk_target != 0 && atk_tick != kNoObservedTick && tick >= atk_tick && tick - atk_tick <= 60) {
                    auto& rec = last_attacker_of[atk_target];
                    if (atk_tick >= rec.second) {
                        rec = {id, atk_tick};
                    }
                }
            }
            prev_creatures[id] = PrevCreature{id, pos, body.budget.allocation.fibre, diet, atk_tick, atk_target};
        }

        app.tick();

        // Index living creatures post-tick
        std::unordered_map<EntityStableId, entt::entity> alive_map;
        auto post_view = registry.view<const EntityStableIdComponent, const TransformComponent,
                                       const BiomechanicsV2>();
        for (const auto entity : post_view) {
            const auto id = post_view.get<const EntityStableIdComponent>(entity).id;
            alive_map[id] = entity;
            if (const auto* obs = registry.try_get<const ActionObservationComponent>(entity)) {
                if (obs->last_attack_target != 0 && obs->last_attack_tick == tick) {
                    last_attacker_of[obs->last_attack_target] = {id, tick};
                }
            }
        }

        // Index current carcasses
        std::unordered_map<std::uint64_t, const Carcass*> curr_carcasses;
        for (const auto& c : carcasses->carcasses) {
            curr_carcasses[c.id] = &c;
        }

        // 1. Detect newly born carcasses
        for (const auto& c : carcasses->carcasses) {
            if (prev_carcasses.contains(c.id)) continue;
            ++total_carcasses;
            // Match a creature that vanished on this tick at c.position
            EntityStableId victim_id = 0;
            double best_d2 = 1e-4;
            for (const auto& [pid, pc] : prev_creatures) {
                if (alive_map.contains(pid)) continue;
                const double dx = pc.position.x - c.position.x;
                const double dz = pc.position.z - c.position.z;
                const double d2 = dx * dx + dz * dz;
                if (d2 < best_d2) {
                    best_d2 = d2;
                    victim_id = pid;
                }
            }
            EntityStableId killer_id = 0;
            if (victim_id != 0) {
                auto it = last_attacker_of.find(victim_id);
                if (it != last_attacker_of.end() && tick >= it->second.second && tick - it->second.second <= 5) {
                    killer_id = it->second.first;
                }
            }
            if (killer_id != 0) {
                KillRecord kr{};
                kr.carcass_id = c.id;
                kr.killer_id = killer_id;
                kr.victim_id = victim_id;
                kr.born_tick = tick;
                kr.position = c.position;
                kr.surface_N_m = c.pool.surface_N_m;
                kr.deposited_g = c.pool.grams;
                kr.deposited_uJ = c.pool.energy_uJ;
                if (auto pit = prev_creatures.find(killer_id); pit != prev_creatures.end()) {
                    kr.killer_fibre = pit->second.fibre;
                    kr.killer_diet = pit->second.diet;
                }
                if (auto ait = alive_map.find(killer_id); ait != alive_map.end()) {
                    const auto& kpos = registry.get<const TransformComponent>(ait->second).position;
                    kr.dist_at_birth = std::hypot(kpos.x - c.position.x, kpos.z - c.position.z);
                }
                kills_by_carcass[c.id] = kr;
            } else {
                ++natural_deaths;
                nat_deposited_kJ += static_cast<double>(c.pool.energy_uJ) * 1e-9;
                natural_by_carcass[c.id] = PrevCarcass{c.pool.grams, c.pool.energy_uJ, c.position, c.pool.surface_N_m};
            }
        }

        // 2. Attribute mass/energy drops on all previously existing carcasses
        for (const auto& [cid, prev] : prev_carcasses) {
            int curr_g = 0;
            bio::Count curr_uJ = 0;
            if (auto cit = curr_carcasses.find(cid); cit != curr_carcasses.end()) {
                curr_g = cit->second->pool.grams;
                curr_uJ = cit->second->pool.energy_uJ;
            }
            if (curr_g >= prev.grams) continue;

            int decay_g = 0;
            bio::Count decay_uJ = 0;
            if (tick > 0 && tick % 1800 == 0 && prev.grams > 0) {
                decay_g = (prev.grams + 12) / 13;
                decay_uJ = bio::portion(prev.energy_uJ, prev.grams, decay_g);
            }
            const int eaten_g = std::max(0, (prev.grams - decay_g) - curr_g);
            const bio::Count eaten_uJ = std::max<bio::Count>(0, (prev.energy_uJ - decay_uJ) - curr_uJ);

            if (auto kit = kills_by_carcass.find(cid); kit != kills_by_carcass.end()) {
                auto& kr = kit->second;
                kr.decay_g += decay_g;
                kr.decay_uJ += decay_uJ;
                if (eaten_g > 0) {
                    bool killer_fed = false;
                    int other_feeders = 0;
                    for (const auto& [aid, ent] : alive_map) {
                        const auto* obs = registry.try_get<const ActionObservationComponent>(ent);
                        if (obs != nullptr && obs->last_feed_tick == tick && obs->last_feed_target == cid) {
                            if (aid == kr.killer_id) killer_fed = true;
                            else ++other_feeders;
                        }
                    }
                    if (killer_fed && other_feeders == 0) {
                        kr.killer_eaten_g += eaten_g;
                        kr.killer_eaten_uJ += eaten_uJ;
                    } else if (!killer_fed) {
                        kr.other_eaten_g += eaten_g;
                        kr.other_eaten_uJ += eaten_uJ;
                    } else {
                        const int share_g = eaten_g / (1 + other_feeders);
                        const bio::Count share_uJ = eaten_uJ / (1 + other_feeders);
                        kr.killer_eaten_g += share_g;
                        kr.killer_eaten_uJ += share_uJ;
                        kr.other_eaten_g += (eaten_g - share_g);
                        kr.other_eaten_uJ += (eaten_uJ - share_uJ);
                    }
                }
            } else if (natural_by_carcass.contains(cid)) {
                nat_eaten_kJ += static_cast<double>(eaten_uJ) * 1e-9;
            }
        }

        // 3. Classify first-30s post-kill killer ticks for every active predation carcass
        for (auto& [cid, kr] : kills_by_carcass) {
            if (tick <= kr.born_tick) continue;
            const std::uint64_t age_ticks = tick - kr.born_tick;
            if (age_ticks > 1800) continue;
            auto cit = curr_carcasses.find(cid);
            if (cit == curr_carcasses.end() || cit->second->pool.grams <= 0) continue;

            auto ait = alive_map.find(kr.killer_id);
            if (ait == alive_map.end()) {
                ++kr.t_killer_dead;
                continue;
            }
            const auto ent = ait->second;
            const auto& kpos = registry.get<const TransformComponent>(ent).position;
            const auto& body = registry.get<const BiomechanicsV2>(ent);
            const auto& intent = registry.get<const FeedingIntent>(ent);
            const auto& met = registry.get<const MetabolismComponent>(ent);
            const auto* obs = registry.try_get<const ActionObservationComponent>(ent);

            const double dist = std::hypot(kpos.x - kr.position.x, kpos.z - kr.position.z);
            const double reach = intent.reach + 0.06 * std::cbrt(cit->second->pool.grams * 0.001);
            if (age_ticks == 60) kr.dist_1s = dist;
            if (age_ticks == 300) kr.dist_5s = dist;
            if (age_ticks == 900) kr.dist_15s = dist;

            const bool eating = (obs != nullptr && obs->last_feed_tick == tick && obs->last_feed_target == cid) ||
                                body.mouth_lock == cid;
            if (eating) {
                ++kr.t_eating_own;
            } else if (dist > reach) {
                ++kr.t_out_of_reach;
            } else if (body.plant_lock != 0) {
                ++kr.t_plant_lock;
            } else if (body.strike_lock != 0) {
                ++kr.t_strike_lock;
            } else if (body.mouth_lock != 0 && body.mouth_lock != cid) {
                ++kr.t_other_carcass;
            } else if (!intent.request_eat) {
                ++kr.t_no_eat_intent;
            } else if (met.energy >= met.max_energy && !needs_material(body)) {
                ++kr.t_already_full;
            } else {
                ++kr.t_zero_rate_or_charge;
            }
        }
    }

    SeedSummary out{};
    out.seed = seed;
    out.total_carcasses = total_carcasses;
    out.predation_kills = static_cast<int>(kills_by_carcass.size());
    out.natural_deaths = natural_deaths;
    out.nat_deposited_kJ = nat_deposited_kJ;
    out.nat_eaten_kJ = nat_eaten_kJ;
    out.final_creatures = static_cast<int>(registry.view<const BiomechanicsV2>().size());

    std::unordered_map<std::uint64_t, bio::Count> end_carcass_uJ;
    for (const auto& c : carcasses->carcasses) {
        end_carcass_uJ[c.id] = c.pool.energy_uJ;
    }

    for (const auto& [cid, kr] : kills_by_carcass) {
        out.pred_deposited_kJ += static_cast<double>(kr.deposited_uJ) * 1e-9;
        out.pred_killer_kJ += static_cast<double>(kr.killer_eaten_uJ) * 1e-9;
        out.pred_other_kJ += static_cast<double>(kr.other_eaten_uJ) * 1e-9;
        out.pred_decay_kJ += static_cast<double>(kr.decay_uJ) * 1e-9;
        if (auto it = end_carcass_uJ.find(cid); it != end_carcass_uJ.end()) {
            out.pred_remaining_kJ += static_cast<double>(it->second) * 1e-9;
        }
        if (kr.killer_eaten_g > 0) ++out.kills_with_any_killer_bite;
        if (kr.deposited_uJ > 0 && static_cast<double>(kr.killer_eaten_uJ) >= 0.10 * static_cast<double>(kr.deposited_uJ)) {
            ++out.kills_with_killer_ge_10pct;
        }
        out.t_eating_own += kr.t_eating_own;
        out.t_out_of_reach += kr.t_out_of_reach;
        out.t_plant_lock += kr.t_plant_lock;
        out.t_strike_lock += kr.t_strike_lock;
        out.t_other_carcass += kr.t_other_carcass;
        out.t_no_eat_intent += kr.t_no_eat_intent;
        out.t_already_full += kr.t_already_full;
        out.t_zero_rate_or_charge += kr.t_zero_rate_or_charge;
        out.t_killer_dead += kr.t_killer_dead;
        out.sum_killer_fibre += kr.killer_fibre;
        if (kr.killer_diet == DietType::Carnivore) ++out.killer_carn_diet;
        if (kr.dist_at_birth >= 0.0) { out.sum_dist_birth += kr.dist_at_birth; ++out.n_dist_birth; }
        if (kr.dist_1s >= 0.0) { out.sum_dist_1s += kr.dist_1s; ++out.n_dist_1s; }
        if (kr.dist_5s >= 0.0) { out.sum_dist_5s += kr.dist_5s; ++out.n_dist_5s; }
        if (kr.dist_15s >= 0.0) { out.sum_dist_15s += kr.dist_15s; ++out.n_dist_15s; }
    }
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    spdlog::set_level(spdlog::level::err);
    std::vector<int> seeds = {1, 2, 3};
    int minutes = 10;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string arg = argv[i];
        if (arg == "--minutes") {
            minutes = std::stoi(argv[i + 1]);
        } else if (arg == "--seeds") {
            seeds.clear();
            std::stringstream ss(argv[i + 1]);
            std::string item;
            while (std::getline(ss, item, ',')) {
                if (!item.empty()) seeds.push_back(std::stoi(item));
            }
        }
    }

    std::cout << std::fixed << std::setprecision(2);
    SeedSummary tot{};
    for (const int seed : seeds) {
        const SeedSummary s = run_seed(seed, minutes);
        const double kpct = s.pred_deposited_kJ > 0 ? 100.0 * s.pred_killer_kJ / s.pred_deposited_kJ : 0.0;
        const double opct = s.pred_deposited_kJ > 0 ? 100.0 * s.pred_other_kJ / s.pred_deposited_kJ : 0.0;
        const double dpct = s.pred_deposited_kJ > 0 ? 100.0 * s.pred_decay_kJ / s.pred_deposited_kJ : 0.0;
        const double rpct = s.pred_deposited_kJ > 0 ? 100.0 * s.pred_remaining_kJ / s.pred_deposited_kJ : 0.0;
        std::cout << "seed=" << seed
                  << " final_pop=" << s.final_creatures
                  << " kills=" << s.predation_kills
                  << " nat_deaths=" << s.natural_deaths
                  << " killer_any_bite=" << s.kills_with_any_killer_bite << "/" << s.predation_kills
                  << " killer>=10%=" << s.kills_with_killer_ge_10pct << "/" << s.predation_kills
                  << " | pred_kJ=" << s.pred_deposited_kJ
                  << " killer=" << kpct << "% other=" << opct << "% decay=" << dpct << "% rem=" << rpct << "%\n";

        tot.total_carcasses += s.total_carcasses;
        tot.predation_kills += s.predation_kills;
        tot.natural_deaths += s.natural_deaths;
        tot.kills_with_any_killer_bite += s.kills_with_any_killer_bite;
        tot.kills_with_killer_ge_10pct += s.kills_with_killer_ge_10pct;
        tot.pred_deposited_kJ += s.pred_deposited_kJ;
        tot.pred_killer_kJ += s.pred_killer_kJ;
        tot.pred_other_kJ += s.pred_other_kJ;
        tot.pred_decay_kJ += s.pred_decay_kJ;
        tot.pred_remaining_kJ += s.pred_remaining_kJ;
        tot.nat_deposited_kJ += s.nat_deposited_kJ;
        tot.nat_eaten_kJ += s.nat_eaten_kJ;
        tot.t_eating_own += s.t_eating_own;
        tot.t_out_of_reach += s.t_out_of_reach;
        tot.t_plant_lock += s.t_plant_lock;
        tot.t_strike_lock += s.t_strike_lock;
        tot.t_other_carcass += s.t_other_carcass;
        tot.t_no_eat_intent += s.t_no_eat_intent;
        tot.t_already_full += s.t_already_full;
        tot.t_zero_rate_or_charge += s.t_zero_rate_or_charge;
        tot.t_killer_dead += s.t_killer_dead;
        tot.sum_dist_birth += s.sum_dist_birth; tot.n_dist_birth += s.n_dist_birth;
        tot.sum_dist_1s += s.sum_dist_1s; tot.n_dist_1s += s.n_dist_1s;
        tot.sum_dist_5s += s.sum_dist_5s; tot.n_dist_5s += s.n_dist_5s;
        tot.sum_dist_15s += s.sum_dist_15s; tot.n_dist_15s += s.n_dist_15s;
        tot.sum_killer_fibre += s.sum_killer_fibre;
        tot.killer_carn_diet += s.killer_carn_diet;
    }

    const double kpct = tot.pred_deposited_kJ > 0 ? 100.0 * tot.pred_killer_kJ / tot.pred_deposited_kJ : 0.0;
    const double opct = tot.pred_deposited_kJ > 0 ? 100.0 * tot.pred_other_kJ / tot.pred_deposited_kJ : 0.0;
    const double dpct = tot.pred_deposited_kJ > 0 ? 100.0 * tot.pred_decay_kJ / tot.pred_deposited_kJ : 0.0;
    const double rpct = tot.pred_deposited_kJ > 0 ? 100.0 * tot.pred_remaining_kJ / tot.pred_deposited_kJ : 0.0;
    const double npct = tot.nat_deposited_kJ > 0 ? 100.0 * tot.nat_eaten_kJ / tot.nat_deposited_kJ : 0.0;
    const std::uint64_t t_tot = tot.t_eating_own + tot.t_out_of_reach + tot.t_plant_lock + tot.t_strike_lock +
                                tot.t_other_carcass + tot.t_no_eat_intent + tot.t_already_full +
                                tot.t_zero_rate_or_charge + tot.t_killer_dead;
    const auto pct = [&](std::uint64_t v) { return t_tot > 0 ? 100.0 * static_cast<double>(v) / static_cast<double>(t_tot) : 0.0; };

    std::cout << "\n=== POOLED (" << seeds.size() << " seeds x " << minutes << " min) ===\n";
    std::cout << "predation_kills=" << tot.predation_kills
              << " (killer_carn_diet=" << tot.killer_carn_diet
              << ", mean_killer_fibre=" << (tot.predation_kills > 0 ? tot.sum_killer_fibre / tot.predation_kills : 0.0) << ")\n";
    std::cout << "kills_with_any_killer_bite=" << tot.kills_with_any_killer_bite << "/" << tot.predation_kills
              << " (" << (tot.predation_kills > 0 ? 100.0 * tot.kills_with_any_killer_bite / tot.predation_kills : 0.0) << "%)"
              << "  kills_with_killer>=10%=" << tot.kills_with_killer_ge_10pct << "/" << tot.predation_kills
              << " (" << (tot.predation_kills > 0 ? 100.0 * tot.kills_with_killer_ge_10pct / tot.predation_kills : 0.0) << "%)\n";
    std::cout << "predation_energy_kJ=" << tot.pred_deposited_kJ
              << "  killer=" << tot.pred_killer_kJ << " kJ (" << kpct << "%)"
              << "  other=" << tot.pred_other_kJ << " kJ (" << opct << "%)"
              << "  decay=" << tot.pred_decay_kJ << " kJ (" << dpct << "%)"
              << "  rem=" << tot.pred_remaining_kJ << " kJ (" << rpct << "%)\n";
    std::cout << "natural_deaths=" << tot.natural_deaths
              << "  deposited=" << tot.nat_deposited_kJ << " kJ  eaten=" << tot.nat_eaten_kJ << " kJ (" << npct << "%)\n";
    std::cout << "killer_distance_m: birth=" << (tot.n_dist_birth > 0 ? tot.sum_dist_birth / tot.n_dist_birth : 0.0)
              << "  1s=" << (tot.n_dist_1s > 0 ? tot.sum_dist_1s / tot.n_dist_1s : 0.0)
              << "  5s=" << (tot.n_dist_5s > 0 ? tot.sum_dist_5s / tot.n_dist_5s : 0.0)
              << "  15s=" << (tot.n_dist_15s > 0 ? tot.sum_dist_15s / tot.n_dist_15s : 0.0) << "\n";
    std::cout << "first_30s_killer_ticks (" << t_tot << " total):\n"
              << "  eating_own_kill       : " << pct(tot.t_eating_own) << "% (" << tot.t_eating_own << ")\n"
              << "  out_of_reach          : " << pct(tot.t_out_of_reach) << "% (" << tot.t_out_of_reach << ")\n"
              << "  blocked_by_plant_lock : " << pct(tot.t_plant_lock) << "% (" << tot.t_plant_lock << ")\n"
              << "  blocked_by_strike_lock: " << pct(tot.t_strike_lock) << "% (" << tot.t_strike_lock << ")\n"
              << "  blocked_by_other_corp : " << pct(tot.t_other_carcass) << "% (" << tot.t_other_carcass << ")\n"
              << "  no_eat_intent         : " << pct(tot.t_no_eat_intent) << "% (" << tot.t_no_eat_intent << ")\n"
              << "  already_full          : " << pct(tot.t_already_full) << "% (" << tot.t_already_full << ")\n"
              << "  zero_rate_or_charge   : " << pct(tot.t_zero_rate_or_charge) << "% (" << tot.t_zero_rate_or_charge << ")\n"
              << "  killer_dead           : " << pct(tot.t_killer_dead) << "% (" << tot.t_killer_dead << ")\n";
    return 0;
}
