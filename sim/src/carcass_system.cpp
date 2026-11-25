#include "evolution/sim/carcass_system.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <entt/entt.hpp>
#include <spdlog/spdlog.h>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/energy_economy.h"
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

void CarcassSystem::tick(SimulationContext& context) {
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
    field_.buckets.clear();
    for (std::size_t i = 0; i < field_.carcasses.size(); ++i) {
        field_.buckets.emplace_back(bucket_key(field_.carcasses[i].position.x, field_.carcasses[i].position.z), i);
    }
    std::sort(field_.buckets.begin(), field_.buckets.end());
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
    for (const Carcass& c : field_.carcasses) {
        digest.fields(c.id, c.position.x, c.position.y, c.position.z, c.energy, c.born_tick);
    }
    return StateDigestCoverage::Covered;
}

}  // namespace evolution::sim
