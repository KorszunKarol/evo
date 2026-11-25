#include "reproduction_diagnostics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <vector>

#include <entt/entt.hpp>
#include <spdlog/spdlog.h>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"

namespace evolution::sim::diagnostics {

void LogReproTimingIfDue(const SimulationContext& context, ReproSectionTimes& times, std::size_t ready_parents) {
    if (context.tick_count() < times.start + 1800) return;
    spdlog::info("[repro-timing t={:.0f}s] refresh={:.0f} readiness={:.0f} parents={:.0f} (find={:.0f}) rest={:.0f} ready_parents={} attempts={} child_builds={}",
                 context.simulation_time(), times.refresh, times.readiness,
                 times.parents, times.find, times.rest, ready_parents,
                 times.attempts, times.builds);
    times = {.start = context.tick_count()};
}

void LogBreedStates(entt::registry& registry, SimulationContext& context, BreedStateLog& log) {
    const double sim_time = context.simulation_time();
    // The ring keeps the last kCapacity deaths; only the ones since the previous log are new.
    const auto& ring = context.world().death_observations();
    log.death_buffer.clear();
    ring.copy_after(0, log.death_buffer);
    const auto fresh = std::min<std::uint64_t>(ring.total_recorded() - log.deaths_counted, log.death_buffer.size());
    for (auto it = log.death_buffer.end() - static_cast<std::ptrdiff_t>(fresh); it != log.death_buffer.end(); ++it) {
        const auto cause = std::min<std::size_t>(static_cast<std::size_t>(it->cause), 7U);
        ++log.deaths_by_cause[it->diet == DietType::Carnivore ? 1U : 0U][cause];
    }
    log.deaths_counted = ring.total_recorded();

    // Current adults: mean body mass and energy capacity per diet (child cost scales with both).
    std::array<double, 2> adults{}, mass{}, capacity{};
    auto view = registry.view<ReproductionComponent, MetabolismComponent, KinematicsComponent>();
    for (auto entity : view) {
        const auto* lifecycle = registry.try_get<LifecycleComponent>(entity);
        if (lifecycle != nullptr && !lifecycle->reproduction_allowed) continue;
        const std::size_t d = registry.all_of<CarnivoreTag>(entity) ? 1U : 0U;
        adults[d] += 1.0;
        mass[d] += 1.0 / std::max(1e-9, view.get<KinematicsComponent>(entity).inverse_mass);
        capacity[d] += view.get<MetabolismComponent>(entity).max_energy;
    }
    // Predation funnel summed over living carnivores (lifetime ledgers), and the energy a kill
    // can pay: herbivores' current stored energy.
    double hunt_age = 0.0, hunt_target = 0.0, hunt_reach = 0.0, hunt_intent = 0.0;
    double kill_offered = 0.0, kill_retained = 0.0, carn_energy = 0.0, herb_energy = 0.0;
    std::uint64_t hunt_hits = 0, hunt_kills = 0;
    std::size_t carn_count = 0, herb_count = 0;
    for (auto [entity, metabolism] : registry.view<MetabolismComponent>().each()) {
        if (!registry.all_of<CarnivoreTag>(entity)) {
            herb_energy += metabolism.energy;
            ++herb_count;
            continue;
        }
        ++carn_count;
        carn_energy += metabolism.energy;
        hunt_age += metabolism.age;
        if (const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
            hunt_target += ledger->hunt_target_time;
            hunt_reach += ledger->hunt_reach_time;
            hunt_intent += ledger->hunt_intent_in_reach_time;
            hunt_hits += ledger->hunt_hits;
            hunt_kills += ledger->hunt_kills;
            kill_offered += ledger->kill_energy_offered;
            kill_retained += ledger->kill_energy_retained;
        }
    }
    // True distance from each carnivore to its nearest herbivore, ignoring senses: tells prey
    // that are near but unseen (cover, field of view) from prey that are far (separation).
    std::vector<Vec3> herb_positions;
    for (auto [entity, transform, metabolism] : registry.view<TransformComponent, MetabolismComponent>().each()) {
        (void)metabolism;
        if (!registry.all_of<CarnivoreTag>(entity)) herb_positions.push_back(transform.position);
    }
    double nearest_sum = 0.0;
    std::size_t prey_in_vision = 0;
    for (auto [entity, transform, metabolism] : registry.view<TransformComponent, MetabolismComponent>().each()) {
        (void)metabolism;
        if (!registry.all_of<CarnivoreTag>(entity)) continue;
        double best = std::numeric_limits<double>::infinity();
        for (const auto& p : herb_positions) {
            const double dx = p.x - transform.position.x;
            const double dz = p.z - transform.position.z;
            best = std::min(best, dx * dx + dz * dz);
        }
        best = std::sqrt(best);
        if (std::isfinite(best)) nearest_sum += best;
        const auto* vision = registry.try_get<VisionComponent>(entity);
        if (vision != nullptr && best <= vision->max_range) ++prey_in_vision;
    }
    // Net displacement over the log window of carnivores that had no prey in sight all window.
    std::unordered_map<std::uint64_t, BreedStateLog::SearchSample> next_samples;
    std::vector<double> idle_displacement;
    double idle_throttle = 0.0, idle_brake = 0.0, idle_energy_frac = 0.0;
    for (auto [entity, transform, metabolism] : registry.view<TransformComponent, MetabolismComponent>().each()) {
        const auto* stable = registry.try_get<EntityStableIdComponent>(entity);
        const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity);
        if (!registry.all_of<CarnivoreTag>(entity) || stable == nullptr || ledger == nullptr) continue;
        if (const auto prev = log.search_samples.find(stable->id);
            prev != log.search_samples.end() && ledger->hunt_target_time == prev->second.target_time) {
            const double dx = transform.position.x - prev->second.position.x;
            const double dz = transform.position.z - prev->second.position.z;
            idle_displacement.push_back(std::sqrt(dx * dx + dz * dz));
            if (const auto* intent = registry.try_get<LocomotionIntentComponent>(entity)) {
                idle_throttle += intent->throttle;
                idle_brake += intent->brake;
            }
            idle_energy_frac += metabolism.energy / std::max(1e-9, metabolism.max_energy);
        }
        next_samples.emplace(stable->id, BreedStateLog::SearchSample{transform.position, ledger->hunt_target_time});
    }
    log.search_samples = std::move(next_samples);
    std::sort(idle_displacement.begin(), idle_displacement.end());
    const auto idle_n = idle_displacement.size();
    const auto idle_share = [&](double lo, double hi) {
        return idle_n == 0 ? 0.0
                           : static_cast<double>(std::count_if(idle_displacement.begin(), idle_displacement.end(),
                                                               [&](double d) { return d >= lo && d < hi; })) /
                                 static_cast<double>(idle_n);
    };
    const double idle_div = std::max<double>(1.0, static_cast<double>(idle_n));
    spdlog::info("[search t={:.1f}s] idle_carn={} median_disp_m={:.1f} under10={:.2f} over60={:.2f} "
                 "throttle={:.3f} brake={:.3f} energy_frac={:.3f}", sim_time,
                 idle_n, idle_n > 0 ? idle_displacement[idle_n / 2] : 0.0, idle_share(0.0, 10.0),
                 idle_share(60.0, 1e18), idle_throttle / idle_div, idle_brake / idle_div, idle_energy_frac / idle_div);
    spdlog::info("[prey-near t={:.1f}s] carn={} mean_nearest_m={:.1f} prey_in_vision_range={}", sim_time,
                 carn_count, carn_count > 0 ? nearest_sum / static_cast<double>(carn_count) : 0.0,
                 prey_in_vision);
    spdlog::info("[hunt t={:.1f}s] carn={} age_s={:.0f} target_s={:.0f} reach_s={:.0f} intent_s={:.0f} "
                 "hits={} kills={} offered={:.1f} retained={:.1f} carn_energy={:.1f} herb={} herb_energy={:.1f}",
                 sim_time, carn_count, hunt_age, hunt_target, hunt_reach, hunt_intent, hunt_hits,
                 hunt_kills, kill_offered, kill_retained, carn_energy, herb_count, herb_energy);
    const auto row = [&](std::size_t d) {
        const auto& s = log.seconds[d];
        const double n = std::max(1.0, adults[d]);
        return fmt::format("juvenile={:.0f} cooldown={:.0f} feed_gate={:.0f} unfunded={:.0f} "
                           "funded_no_mate={:.0f} funded_mate_near={:.0f} funded_bred={:.0f} "
                           "adult_mass={:.3f} adult_cmax={:.1f} "
                           "died_starve={} died_age={} died_prey={} died_other={} died_dehydration={} "
                           "died_toxin={} died_thorns={} died_unknown={} died_disease={} unreachable={:.0f}",
                           log.juvenile_s[d], s[BreedStateLog::kCooldown], s[BreedStateLog::kFeedGate], s[BreedStateLog::kUnfunded],
                           s[BreedStateLog::kFundedNoMateInReach], s[BreedStateLog::kFundedMateInReach], s[BreedStateLog::kFundedBred],
                           mass[d] / n, capacity[d] / n, log.deaths_by_cause[d][0], log.deaths_by_cause[d][1],
                           log.deaths_by_cause[d][2],
                           log.deaths_by_cause[d][3] + log.deaths_by_cause[d][4] + log.deaths_by_cause[d][5] +
                               log.deaths_by_cause[d][6] + log.deaths_by_cause[d][7],
                           log.deaths_by_cause[d][3], log.deaths_by_cause[d][4], log.deaths_by_cause[d][5],
                           log.deaths_by_cause[d][6], log.deaths_by_cause[d][7], log.unreachable_s[d]);
    };
    spdlog::info("[repro-state t={:.1f}s] carn {} | herb {}", sim_time, row(1), row(0));
}

}  // namespace evolution::sim::diagnostics
