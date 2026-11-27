#include "evolution/sim/disease_system.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/creature_death_settlement.h"
#include "evolution/sim/hot/creature_frame_query.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {
namespace {

[[nodiscard]] constexpr std::uint64_t mix_seed(std::uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}

[[nodiscard]] constexpr double unit_from_seed(std::uint64_t x) noexcept {
    return static_cast<double>(mix_seed(x) >> 11U) * 0x1.0p-53;
}

class EventRandom {
public:
    explicit EventRandom(std::uint64_t seed) : state_(seed) {}
    double unit() noexcept { state_ = mix_seed(state_); return static_cast<double>(state_ >> 11U) * 0x1.0p-53; }
    double gaussian() noexcept {
        const double u = std::max(unit(), std::numeric_limits<double>::min());
        return std::sqrt(-2.0 * std::log(u)) * std::cos(2.0 * std::numbers::pi * unit());
    }
private:
    std::uint64_t state_;
};

std::uint64_t stable_id(const entt::registry& registry, entt::entity entity) noexcept {
    const auto* id = registry.try_get<EntityStableIdComponent>(entity);
    return id != nullptr ? id->id : static_cast<std::uint64_t>(entt::to_integral(entity));
}

struct LogisticStep { double load, integral; };

LogisticStep logistic_step(double load, double growth, double clearance, double dt) noexcept {
    const double a = growth - clearance;
    if (std::abs(a) < 1e-10) {
        const double delta = growth * load * dt;
        return {load / (1.0 + delta), growth > 0.0 ? std::log1p(delta) / growth : load * dt};
    }
    // Normal cadence uses the expm1 form for precision. The equivalent scaled
    // expression prevents overflow for a large integration step in model probes.
    if (a * dt > 50.0) {
        const double k = growth * load / a;
        const double denominator = k + (1.0 - k) * std::exp(-a * dt);
        return {load / denominator, (a * dt + std::log(denominator)) / growth};
    }
    const double e = std::expm1(a * dt);
    const double delta = growth * load * e / a;
    const double integral = growth > 0.0 ? std::log1p(delta) / growth : load * e / a;
    return {load * (1.0 + e) / (1.0 + delta), integral};
}

double time_to_clear(double load, double growth, double clearance, double threshold) noexcept {
    const double a = growth - clearance;
    if (load <= threshold) return 0.0;
    if (a >= growth * threshold) return std::numeric_limits<double>::infinity();
    if (std::abs(a) < 1e-10) return (load / threshold - 1.0) / (growth * load);
    const double ratio = threshold * (a - growth * load) / (load * (a - growth * threshold));
    return ratio > 0.0 ? std::max(0.0, std::log(ratio) / a)
                       : std::numeric_limits<double>::infinity();
}

void remember(ImmuneMemoryComponent& memory, std::uint32_t antigen) noexcept {
    for (std::uint8_t n = 0; n < memory.count; ++n) if (memory.antigens[n] == antigen) return;
    memory.antigens[memory.next] = antigen;
    memory.next = static_cast<std::uint8_t>((memory.next + 1U) % memory.antigens.size());
    memory.count = static_cast<std::uint8_t>(std::min<std::size_t>(memory.antigens.size(), memory.count + 1U));
}

PathogenStrain novel_strain(const DiseaseConfig& config, std::uint64_t seed) noexcept {
    return {static_cast<std::uint32_t>(mix_seed(seed)), config.introduction_virulence,
            config.introduction_transmissibility, mix_seed(seed ^ 0x5350494c4cULL), 0};
}

} // namespace

unsigned antigen_match(std::uint32_t antigen, std::uint32_t receptor) noexcept {
    return 32U - static_cast<unsigned>(std::popcount(antigen ^ receptor));
}

double disease_recognition(std::uint32_t antigen, const ImmunityComponent& immunity,
                           const ImmuneMemoryComponent* memory, const DiseaseConfig& config) noexcept {
    unsigned match = std::max(antigen_match(antigen, immunity.receptors[0]),
                              antigen_match(antigen, immunity.receptors[1]));
    if (memory != nullptr) {
        for (std::size_t n = 0; n < std::min<std::size_t>(memory->count, memory->antigens.size()); ++n)
            match = std::max(match, antigen_match(antigen, memory->antigens[n]));
    }
    return 1.0 / (1.0 + std::exp((config.recognition_midpoint - static_cast<double>(match)) /
                                std::max(1e-6, config.recognition_width)));
}

PathogenStrain mutate_pathogen(PathogenStrain strain, const DiseaseConfig& config,
                               std::uint64_t seed) noexcept {
    EventRandom random(seed);
    for (unsigned bit = 0; bit < 32; ++bit)
        if (random.unit() < config.antigen_bit_mutation) strain.antigen ^= std::uint32_t{1} << bit;
    strain.virulence = static_cast<float>(std::clamp(static_cast<double>(strain.virulence) +
        config.virulence_mutation_sd * random.gaussian(), 0.0, 1.0));
    strain.transmissibility = static_cast<float>(std::clamp(static_cast<double>(strain.transmissibility) +
        config.transmissibility_mutation_sd * random.gaussian(), 0.0, 1.0));
    ++strain.generation;
    return strain;
}

double disease_transmission_rate(const PathogenStrain& strain, const DiseaseConfig& config) noexcept {
    const double v = std::clamp(static_cast<double>(strain.virulence), 0.0, 1.0);
    return config.transmission_max * std::clamp(static_cast<double>(strain.transmissibility), 0.0, 1.0) *
        (v > 0.0 ? v / (v + std::max(1e-9, config.virulence_half)) : 0.0);
}

WithinHostStep advance_infection(double load, double time_infected, double recognition,
                                 double investment, double dt, const DiseaseConfig& config) noexcept {
    WithinHostStep result{std::clamp(load, 0.0, 1.0), 0.0, 0.0, false};
    const double threshold = std::max(1e-12, config.clear_load);
    if (result.load <= threshold) { result.recovered = true; return result; }
    double remaining = std::max(0.0, dt);
    const double growth = std::max(0.0, config.growth_rate);
    const double baseline = std::max(0.0, config.clearance_base +
        config.clearance_investment * std::clamp(investment, 0.0, 1.0) +
        config.clearance_recognition * std::clamp(recognition, 0.0, 1.0));
    while (remaining > 0.0) {
        const double age = time_infected + result.elapsed;
        const bool induced = age >= config.adaptive_delay - 1e-12;
        const double clearance = baseline + (induced ? std::max(0.0, config.adaptive_clearance) : 0.0);
        const double segment = induced ? remaining : std::min(remaining, config.adaptive_delay - age);
        const double recovery_time = time_to_clear(result.load, growth, clearance, threshold);
        const double elapsed = std::min(segment, recovery_time);
        const auto step = logistic_step(result.load, growth, clearance, elapsed);
        result.load = std::clamp(step.load, 0.0, 1.0);
        result.integrated_load += std::max(0.0, step.integral);
        result.elapsed += elapsed;
        remaining -= elapsed;
        if (recovery_time <= segment) {
            result.load = threshold;
            result.recovered = true;
            break;
        }
    }
    return result;
}

bool expose_to_pathogen(entt::registry& registry, entt::entity target,
                        const PathogenStrain& parent, double exposure, std::uint64_t event_seed) {
    const auto* config = registry.ctx().find<DiseaseConfig>();
    if (config == nullptr || !config->enabled || !registry.valid(target) ||
        registry.all_of<InfectionComponent>(target) || exposure <= 0.0) return false;
    const auto* metabolism = registry.try_get<MetabolismComponent>(target);
    const auto* immunity = registry.try_get<ImmunityComponent>(target);
    const auto* health = registry.try_get<HealthComponent>(target);
    if (metabolism == nullptr || metabolism->energy <= 0.0 || immunity == nullptr ||
        (health != nullptr && health->health <= 0.0)) return false;
    const auto strain = mutate_pathogen(parent, *config, mix_seed(event_seed ^ 0x4d5554415445ULL));
    const double recognition = disease_recognition(strain.antigen, *immunity,
        registry.try_get<ImmuneMemoryComponent>(target), *config);
    const double resistance = 1.0 - std::clamp(config->investment_resistance * immunity->investment, 0.0, 1.0);
    const double probability = std::clamp(exposure, 0.0, 1.0) * (1.0 - recognition) * resistance;
    if (unit_from_seed(event_seed) >= probability) return false;
    registry.emplace<InfectionComponent>(target, strain,
        std::clamp(config->initial_load, std::min(1.0, std::max(1e-12, config->clear_load) * 1.01), 1.0), 0.0);
    auto* state = registry.ctx().find<DiseaseState>();
    if (state == nullptr) state = &registry.ctx().emplace<DiseaseState>();
    ++state->total_infections;
    return true;
}

StateDigestCoverage DiseaseSystem::append_state_digest(StateDigestBuilder&) const {
    // Buffers are derived scratch only. Config, counters and components are ECS-owned.
    return StateDigestCoverage::Covered;
}

void DiseaseSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    const auto* config_ptr = registry.ctx().find<DiseaseConfig>();
    if (config_ptr == nullptr || !config_ptr->enabled) return;
    const auto& config = *config_ptr;
    auto* state_ptr = registry.ctx().find<DiseaseState>();
    if (state_ptr == nullptr) state_ptr = &registry.ctx().emplace<DiseaseState>();
    auto& state = *state_ptr;
    state.last_update_tick = context.tick_count();
    const double dt = context.effective_dt();
    if (dt <= 0.0) return;

    if ((!state.introduction_done && context.tick_count() >= config.introduction_tick) ||
        config.spillover_rate > 0.0) {
        hosts_.clear();
        for (auto entity : registry.view<ImmunityComponent, MetabolismComponent>()) {
            const auto* health = registry.try_get<HealthComponent>(entity);
            if (registry.get<MetabolismComponent>(entity).energy > 0.0 &&
                (health == nullptr || health->health > 0.0)) hosts_.push_back(entity);
        }
        std::sort(hosts_.begin(), hosts_.end(), [&](auto a, auto b) {
            return stable_id(registry, a) < stable_id(registry, b);
        });
        if (!state.introduction_done && context.tick_count() >= config.introduction_tick) {
            // Stable hash sampling avoids depending on EnTT storage order or a shared RNG.
            std::sort(hosts_.begin(), hosts_.end(), [&](auto a, auto b) {
                const auto ah = mix_seed(config.seed ^ stable_id(registry, a));
                const auto bh = mix_seed(config.seed ^ stable_id(registry, b));
                return ah != bh ? ah < bh : stable_id(registry, a) < stable_id(registry, b);
            });
            std::uint32_t introduced = 0;
            for (auto entity : hosts_) {
                if (introduced >= config.initial_infections) break;
                if (registry.all_of<InfectionComponent>(entity)) continue;
                const auto seed = mix_seed(config.seed ^ stable_id(registry, entity) ^ 0x494e54524fULL);
                registry.emplace<InfectionComponent>(entity, novel_strain(config, seed),
                    std::clamp(config.initial_load, std::min(1.0, std::max(1e-12, config.clear_load) * 1.01), 1.0), 0.0);
                ++state.total_infections;
                ++introduced;
            }
            state.introduction_done = true;
        }
        if (config.spillover_rate > 0.0) {
            const double probability = -std::expm1(-config.spillover_rate * dt);
            for (auto entity : hosts_) {
                const auto seed = mix_seed(config.seed ^ mix_seed(context.tick_count()) ^
                    stable_id(registry, entity) ^ 0x5350494c4cULL);
                (void)expose_to_pathogen(registry, entity, novel_strain(config, seed), probability, seed);
            }
        }
    }

    infected_.clear();
    for (auto entity : registry.view<InfectionComponent, ImmunityComponent, MetabolismComponent>())
        infected_.push_back(entity);
    if (infected_.empty()) return;
    std::sort(infected_.begin(), infected_.end(), [&](auto a, auto b) {
        return stable_id(registry, a) < stable_id(registry, b);
    });
    const auto* frame = context.world().creature_frame_table();
    sources_.clear();
    double energy_delta = 0.0;
    for (auto entity : infected_) {
        auto& infection = registry.get<InfectionComponent>(entity);
        auto& metabolism = registry.get<MetabolismComponent>(entity);
        const auto* health = registry.try_get<HealthComponent>(entity);
        if (metabolism.energy <= 0.0 || (health != nullptr && health->health <= 0.0)) continue;
        const auto& immunity = registry.get<ImmunityComponent>(entity);
        const auto step = advance_infection(infection.load, infection.time_infected,
            disease_recognition(infection.strain.antigen, immunity,
                registry.try_get<ImmuneMemoryComponent>(entity), config), immunity.investment, dt, config);
        const double drain = std::min(metabolism.energy,
            std::max(0.0, config.max_energy_drain * infection.strain.virulence * step.integrated_load));
        metabolism.energy -= drain;
        energy_delta -= drain;
        infection.load = step.load;
        infection.time_infected += step.elapsed;
        if (metabolism.energy <= 0.0 && infection.load >= config.lethal_load) {
            ++state.total_deaths;
            defer_creature_death_settlement(context, entity, DeathCause::DISEASE);
            // Immediate fixture contexts can destroy every component here.
            continue;
        }
        if (frame != nullptr && metabolism.energy > 0.0 && step.integrated_load > 0.0) {
            const auto index = static_cast<std::size_t>(entt::to_entity(entity));
            std::size_t row = frame->size();
            if (index < frame->row_by_entity_index.size()) row = frame->row_by_entity_index[index];
            if (row < frame->size() && frame->entity[row] == entity)
                sources_.push_back({entity, stable_id(registry, entity), row, infection.strain, step.integrated_load});
        }
        if (step.recovered) {
            auto* memory = registry.try_get<ImmuneMemoryComponent>(entity);
            if (memory == nullptr) memory = &registry.emplace<ImmuneMemoryComponent>(entity);
            remember(*memory, infection.strain.antigen);
            registry.remove<InfectionComponent>(entity);
            ++state.total_recoveries;
        }
    }
    // The drain is respiratory heat, not biomass transfer: there is no nitrogen
    // movement. Eventual death settles body/gut nitrogen through the existing path.
    context.world().energy_economy().record_storage_effect(EnergyFlowKind::DiseaseDissipation, energy_delta);
    if (frame == nullptr || sources_.empty()) return;

    const double max_radius = frame->radius.empty() ? 0.0 :
        static_cast<double>(*std::max_element(frame->radius.begin(), frame->radius.end()));
    const auto& infection_storage = registry.storage<InfectionComponent>();
    const auto& immunity_storage = registry.storage<ImmunityComponent>();
    const auto& metabolism_storage = registry.storage<MetabolismComponent>();
    const auto& health_storage = registry.storage<HealthComponent>();
    // One serial pass is faster at the measured 800-host workload and avoids
    // JobSystem dispatch allocations. The retained buffer grows only at a new
    // contact high-watermark; sorting by stable IDs preserves deterministic apply.
    exposures_.clear();
    for (const auto& source : sources_) {
        const double radius = frame->radius[source.row];
        const double probability = -std::expm1(-disease_transmission_rate(source.strain, config) * source.integrated_load);
        for_each_frame_creature_in_radius(*frame, source.row,
            radius + max_radius + std::max(0.0, config.contact_margin),
            [&](const CreatureFrameCandidate& candidate, double distance_sq) {
                const double contact = radius + frame->radius[candidate.row] + std::max(0.0, config.contact_margin);
                if (distance_sq <= contact * contact && registry.valid(candidate.entity) &&
                    !infection_storage.contains(candidate.entity) &&
                    immunity_storage.contains(candidate.entity) && metabolism_storage.contains(candidate.entity) &&
                    metabolism_storage.get(candidate.entity).energy > 0.0 &&
                    (!health_storage.contains(candidate.entity) ||
                     health_storage.get(candidate.entity).health > 0.0)) {
                    exposures_.push_back({candidate.entity, candidate.stable_id, source.id, source.strain, probability});
                }
            });
    }
    std::sort(exposures_.begin(), exposures_.end(), [](const auto& a, const auto& b) {
        return a.target_id != b.target_id ? a.target_id < b.target_id : a.source_id < b.source_id;
    });
    for (const auto& exposure : exposures_) {
        const auto seed = mix_seed(config.seed ^ mix_seed(context.tick_count()) ^
            mix_seed(exposure.source_id) ^ exposure.target_id ^ 0x434f4e54414354ULL);
        (void)expose_to_pathogen(registry, exposure.target, exposure.strain, exposure.probability, seed);
    }
}

} // namespace evolution::sim
