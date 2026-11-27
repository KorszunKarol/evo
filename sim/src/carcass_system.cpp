#include "evolution/sim/carcass_system.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <entt/entt.hpp>
#include <spdlog/spdlog.h>

#include "evolution/sim/action_observation.h"
#include "evolution/sim/biomechanics_runtime.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/energy_economy.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/frame_ai_state.h"
#include "evolution/sim/scent_system.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/state_digest.h"

namespace evolution::sim {

namespace {
constexpr double kSuccessfulFeedEnergyQuantum = 0.05;  // as FeedingSystem
constexpr double kBucketSize = 4.0;

[[nodiscard]] std::int64_t bucket_key(double x, double z) noexcept {
    const auto bx = static_cast<std::int64_t>(std::floor(x / kBucketSize));
    const auto bz = static_cast<std::int64_t>(std::floor(z / kBucketSize));
    return (bz << 24) ^ (bx & 0xFFFFFF);
}
}  // namespace

void CarcassField::add(const Vec3& position, double energy, std::uint64_t tick) {
    if (!(energy > 0.0)) return;
    carcasses.push_back(Carcass{next_id++, position, energy, tick});
    deposited += energy;
}

namespace bio = biomechanics_v2;

void CarcassField::add_v2(const Vec3& position, const BiomechanicsV2& body, std::uint64_t tick,
                          double nitrogen, bool export_body) {
    const auto& budget = body.budget;
    const int grams = budget.grams + budget.brood_g + body.food_g;
    const auto energy = budget.charge_uJ + (budget.grams + budget.brood_g) * bio::tissue_energy;
    settled_heat_uJ += body.heat_uJ + body.kinetic_uJ;
    if (export_body) {
        settled_heat_uJ += energy;
        mineralized_g += grams;
        return;
    }
    const auto id = next_id++;
    carcasses.push_back({id, position, bio::energy_units(energy), tick,
                        {id, grams, energy, bio::surface_resistance(body.shape)}, nitrogen});
    deposited += bio::energy_units(energy);
}

void CarcassField::initialize_v2(const entt::registry& registry) {
    biomechanics_v2 = true;
    for (const auto [entity, body] : registry.view<const BiomechanicsV2>().each()) {
        opening_g += body.budget.grams + body.budget.brood_g + body.food_g;
        opening_uJ += (body.budget.grams + body.budget.brood_g) * bio::tissue_energy +
                      body.budget.charge_uJ + body.kinetic_uJ;
    }
}

bio::TissuePortion CarcassField::balance(const entt::registry& registry) const {
    auto grams = opening_g + forage_g - mineralized_g;
    auto energy = opening_uJ + forage_uJ - settled_heat_uJ;
    for (const auto [entity, body] : registry.view<const BiomechanicsV2>().each()) {
        grams -= body.budget.grams + body.budget.brood_g + body.food_g;
        energy -= (body.budget.grams + body.budget.brood_g) * bio::tissue_energy +
                  body.budget.charge_uJ + body.kinetic_uJ + body.heat_uJ;
    }
    for (const auto& corpse : carcasses) {
        grams -= corpse.pool.grams;
        energy -= corpse.pool.energy_uJ;
    }
    return {static_cast<int>(grams), energy};
}

double CarcassField::stock() const noexcept {
    double total = 0.0;
    for (const Carcass& c : carcasses) total += c.energy;
    return total;
}

const Carcass* CarcassField::nearest_within(const Vec3& position, double reach) const noexcept {
    const Carcass* target = nullptr;
    double best = reach * reach;
    const auto bx = static_cast<std::int64_t>(std::floor(position.x / kBucketSize));
    const auto bz = static_cast<std::int64_t>(std::floor(position.z / kBucketSize));
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dx = -1; dx <= 1; ++dx) {
            const std::int64_t key = ((bz + dz) << 24) ^ ((bx + dx) & 0xFFFFFF);
            auto it = std::lower_bound(buckets.begin(), buckets.end(), std::make_pair(key, std::size_t{0}));
            for (; it != buckets.end() && it->first == key; ++it) {
                const Carcass& c = carcasses[it->second];
                if (c.energy <= 0.0) continue;
                const double d2 = (c.position.x - position.x) * (c.position.x - position.x) +
                                  (c.position.z - position.z) * (c.position.z - position.z);
                if (d2 < best || (d2 == best && target != nullptr && c.id < target->id)) {
                    best = d2;
                    target = &c;
                }
            }
        }
    }
    return target;
}

void CarcassSystem::publish(entt::registry& registry) { registry.ctx().insert_or_assign(&field_); }

void CarcassSystem::rebuild_buckets() {
    field_.buckets.clear();
    for (std::size_t i = 0; i < field_.carcasses.size(); ++i) {
        field_.buckets.emplace_back(bucket_key(field_.carcasses[i].position.x, field_.carcasses[i].position.z), i);
    }
    std::sort(field_.buckets.begin(), field_.buckets.end());
}

void CarcassSystem::tick_v2(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    auto& economy = world.energy_economy();
    auto* soil = world.soil_volume();
    const auto tick = context.tick_count();
    if (tick > 0 && tick % 1800 == 0) {
        for (auto& corpse : field_.carcasses) {
            if (corpse.pool.grams <= 0) continue;
            const int grams = (corpse.pool.grams + 12) / 13;
            const double nitrogen = corpse.nitrogen * grams / corpse.pool.grams;
            corpse.nitrogen -= nitrogen;
            const auto mineralized = bio::take(corpse.pool, grams);
            field_.settled_heat_uJ += mineralized.energy_uJ;
            field_.mineralized_g += mineralized.grams;
            corpse.energy = bio::energy_units(corpse.pool.energy_uJ);
            const double heat = bio::energy_units(mineralized.energy_uJ);
            field_.decayed += heat;
            economy.record_storage_effect(EnergyFlowKind::DeathExport, -heat);
            // FloraV3 takes the mineralised nitrogen as an import; the animal ledger books an export.
            const bool flora = return_nitrogen_to_flora_v3(registry, corpse.position.x, corpse.position.z, nitrogen);
            const double returned = !flora && soil != nullptr ? soil->add_nitrogen_at(corpse.position, nitrogen) : 0.0;
            economy.record_nutrient_return(returned);
            economy.record_nitrogen_export(std::max(0.0, nitrogen - returned));
        }
    }
    std::erase_if(field_.carcasses, [](const Carcass& corpse) { return corpse.pool.grams == 0; });
    rebuild_buckets();
    const auto* table = world.creature_frame_table();
    if (table == nullptr) return;
    for (const auto entity : table->entity) {
        auto* body = registry.try_get<BiomechanicsV2>(entity);
        if (body == nullptr) continue;
        const auto& intent = registry.get<FeedingIntent>(entity);
        const auto& position = registry.get<TransformComponent>(entity).position;
        auto& metabolism = registry.get<MetabolismComponent>(entity);
        if (!intent.request_eat || body->plant_lock != 0 || body->strike_lock != 0 ||
            (metabolism.energy >= metabolism.max_energy && !needs_material(*body)) ||
            registry.get<HealthComponent>(entity).health <= 0.0) {
            body->mouth_lock = 0;
            body->mouth_carry_g = 0.0;
            continue;
        }
        const auto corpse_reach = [&](const Carcass& corpse) noexcept {
            return intent.reach + 0.06 * std::cbrt(corpse.pool.grams * 0.001);
        };
        Carcass* target = nullptr;
        if (body->mouth_lock != 0) {
            auto it = std::lower_bound(field_.carcasses.begin(), field_.carcasses.end(), body->mouth_lock,
                [](const Carcass& corpse, std::uint64_t id) { return corpse.id < id; });
            if (it != field_.carcasses.end() && it->id == body->mouth_lock && it->pool.grams > 0 &&
                std::hypot(position.x - it->position.x, position.z - it->position.z) <= corpse_reach(*it)) {
                target = &*it;
            }
        }
        if (target == nullptr) {
            if (const Carcass* near = field_.nearest_within(position, intent.reach + 0.5);
                near != nullptr &&
                std::hypot(position.x - near->position.x, position.z - near->position.z) <= corpse_reach(*near)) {
                target = const_cast<Carcass*>(near);
            }
        }
        if (target == nullptr) {
            body->mouth_lock = 0;
            body->mouth_carry_g = 0.0;
            continue;
        }
        const auto rate = bio::oral_rate(body->shape, body->budget.allocation, target->pool.surface_N_m, false);
        const int grams = std::min(target->pool.grams,
            mouth_service(target->id, body->mouth_lock, body->mouth_carry_g, rate * context.fixed_dt()));
        const auto debit = 4 * bio::cutting_work(grams, target->pool.surface_N_m);
        if (grams <= 0 || debit > body->budget.charge_uJ) continue;
        body->budget.charge_uJ -= debit;
        body->heat_uJ += debit;
        const double nitrogen = target->nitrogen * grams / target->pool.grams;
        target->nitrogen -= nitrogen;
        registry.get<DigestionComponent>(entity).nitrogen_by_plant_species[0] += nitrogen;
        if (auto* observation = registry.try_get<ActionObservationComponent>(entity)) {
            observation->last_feed_tick = tick;
            observation->last_feed_target = target->id;
        }
        const auto transfer = bio::take(target->pool, grams);
        const auto absorbed = accept_food(*body, transfer);
        target->energy = bio::energy_units(target->pool.energy_uJ);
        project_charge(*body, metabolism);
        const double eaten_eu = bio::energy_units(transfer.energy_uJ);
        field_.eaten += eaten_eu;
        if (auto* meat = registry.try_get<MeatIntakeComponent>(entity)) {
            const double decay = meat->tick_written < tick
                ? std::exp(-static_cast<double>(tick - meat->tick_written) * context.fixed_dt() / 120.0)
                : 1.0;
            meat->recent_eu = meat->recent_eu * decay + eaten_eu;
            meat->tick_written = tick;
        }
        if (auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
            ledger->prey_energy_gained += eaten_eu;
            ++ledger->feeding_events;
        }
        economy.record_storage_effect(EnergyFlowKind::DigestionDissipation,
                                      bio::energy_units(absorbed - debit - transfer.energy_uJ));
        (void)registry.get<FeedingExperienceComponent>(entity).record_ingested_energy(
            eaten_eu, bio::energy_units(bio::plant_energy), tick, ActionSource::Brain);
    }
}

void CarcassSystem::tick(SimulationContext& context) {
    if (field_.biomechanics_v2) {
        tick_v2(context);
        return;
    }
    auto& registry = context.registry();
    const double dt = context.fixed_dt();
    const std::uint64_t tick = context.tick_count();
    auto& economy = context.world().energy_economy();

    // Decay, then drop what is spent; decayed energy leaves as death export, as death did before.
    const double keep = field_.config.decay_half_life_s > 0.0
                            ? std::exp(-std::numbers::ln2 / field_.config.decay_half_life_s * dt)
                            : 1.0;
    double decayed = 0.0;
    for (Carcass& c : field_.carcasses) {
        const double kept = c.energy * keep;
        decayed += c.energy - kept;
        c.energy = kept;
    }
    std::erase_if(field_.carcasses, [&](const Carcass& c) {
        if (c.energy >= field_.config.min_energy) return false;
        decayed += c.energy;
        return true;
    });
    field_.decayed += decayed;
    economy.record_storage_effect(EnergyFlowKind::DeathExport, -decayed);

    // Carcasses by 4 m bucket, so each eater (and each carnivore's mouth sense) checks its 3 x 3
    // neighbourhood.
    rebuild_buckets();
    if (field_.carcasses.empty()) return;

    // Hungry carnivores that want to eat, in ascending stable id: competing eaters take bites in
    // one fixed order.
    eaters_.clear();
    for (auto [entity, stable, intent] : registry.view<EntityStableIdComponent, FeedingIntent, CarnivoreTag>().each()) {
        if (intent.request_eat) eaters_.push_back({stable.id, entity});
    }
    std::sort(eaters_.begin(), eaters_.end(), [](const Eater& a, const Eater& b) { return a.id < b.id; });
    const auto* scent = registry.ctx().find<ScentFieldsView>();
    double eaten = 0.0, dissipated = 0.0;
    for (const Eater& e : eaters_) {
        const auto& position = registry.get<TransformComponent>(e.entity).position;
        const auto& intent = registry.get<FeedingIntent>(e.entity);
        auto* metabolism = registry.try_get<MetabolismComponent>(e.entity);
        if (metabolism == nullptr) continue;
        const double room = metabolism->max_energy - metabolism->energy;
        if (room <= 0.0) continue;
        // Nearest carcass within reach (lowest id breaks ties).
        // field_ is ours and mutable; the query is const only so the brain and motor can share it.
        auto* target = const_cast<Carcass*>(field_.nearest_within(position, intent.reach));
        if (target == nullptr) continue;
        const auto* combat = registry.try_get<CombatComponent>(e.entity);
        const double conversion = std::clamp(combat != nullptr ? combat->conversion_efficiency : 0.6, 0.05, 1.0);
        const double bite = std::min({intent.rate * dt, target->energy, room / conversion});
        if (!(bite > 0.0)) continue;
        const double gained = bite * conversion;
        target->energy -= bite;
        metabolism->energy += gained;
        eaten += bite;
        dissipated += bite - gained;
        if (auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(e.entity)) {
            ledger->prey_energy_gained += gained;
            ledger->kill_energy_retained += gained;
            ++ledger->feeding_events;
        }
        (void)registry.get_or_emplace<FeedingExperienceComponent>(e.entity).record_ingested_energy(
            gained, kSuccessfulFeedEnergyQuantum, tick, ActionSource::Brain);
        if (scent != nullptr) {
            auto& intake = registry.get_or_emplace<MeatIntakeComponent>(e.entity);
            intake.recent_eu = recent_meat_eu(intake, tick, dt, scent->config->meat_memory_s) + gained;
            intake.tick_written = tick;
        }
    }
    field_.eaten += eaten;
    // Carcass to predator moves energy within the stock; only the conversion loss leaves it.
    economy.record_storage_effect(EnergyFlowKind::DigestionDissipation, -dissipated);

    if (tick > 0 && tick % 1800 == 0) {
        spdlog::info("[carcass t={:.1f}s] count={} stock={:.2f} deposited={:.2f} decayed={:.2f} eaten={:.2f}",
                     context.simulation_time(), field_.carcasses.size(), field_.stock(), field_.deposited,
                     field_.decayed, field_.eaten);
    }
}

StateDigestCoverage CarcassSystem::append_state_digest(StateDigestBuilder& digest) const {
    digest.fields(field_.config.enabled, field_.config.decay_half_life_s, field_.config.min_energy,
                  field_.config.energy_per_kg, field_.next_id, field_.deposited, field_.decayed, field_.eaten);
    if (field_.biomechanics_v2) {
        digest.fields(field_.opening_uJ, field_.opening_g, field_.forage_uJ, field_.forage_g,
                      field_.settled_heat_uJ, field_.mineralized_g);
    }
    for (const Carcass& c : field_.carcasses) {
        if (field_.biomechanics_v2) {
            digest.fields(c.pool.id, c.pool.grams, c.pool.energy_uJ, c.pool.surface_N_m, c.nitrogen);
        }
        digest.fields(c.id, c.position.x, c.position.y, c.position.z, c.energy, c.born_tick);
    }
    return StateDigestCoverage::Covered;
}

}  // namespace evolution::sim
