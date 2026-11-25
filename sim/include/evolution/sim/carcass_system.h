#pragma once

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/biomechanics_v2.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class SimulationContext;
class StateDigestBuilder;

/// Carcasses (phase D, EVOL_CARCASSES): a creature that dies on land leaves its stored energy
/// (reserve plus gut) where it fell. Carcasses decay, smell of meat, and are eaten by
/// carnivores at their feeding rate. A kill no longer pays at once: the predator eats from
/// the carcass, so handling time and scavenging come from the mechanism.
struct CarcassConfig {
    bool enabled{false};
    double decay_half_life_s{120.0};
    /// A carcass below this much energy is gone; the rest is booked as decay.
    double min_energy{0.5};
    /// Carcass energy per kg-equivalent of meat, for odour emission (founder capacity: 140 EU/kg).
    double energy_per_kg{140.0};
};

struct Carcass {
    std::uint64_t id{0};
    Vec3 position{};
    double energy{0.0};
    std::uint64_t born_tick{0};
    biomechanics_v2::CarcassPoolV2 pool{};
    double nitrogen{0.0};
};

/// Owned by CarcassSystem, published read-mostly in registry.ctx(). Death settlement adds to
/// it; only CarcassSystem removes energy from it.
struct CarcassField {
    CarcassConfig config{};
    std::vector<Carcass> carcasses{};
    std::uint64_t next_id{1};
    // Ledger: deposited = stock + decayed + eaten.
    double deposited{0.0};
    double decayed{0.0};
    double eaten{0.0};

    bool biomechanics_v2{false};
    biomechanics_v2::Count opening_uJ{0}, opening_g{0};
    biomechanics_v2::Count forage_uJ{0}, forage_g{0};
    biomechanics_v2::Count settled_heat_uJ{0}, mineralized_g{0};
    void initialize_v2(const entt::registry& registry);
    [[nodiscard]] biomechanics_v2::TissuePortion balance(const entt::registry& registry) const;

    /// Carcass indices by 4 m bucket, sorted; rebuilt each CarcassSystem tick after spent
    /// carcasses are dropped. One added later in the tick is found from the next.
    std::vector<std::pair<std::int64_t, std::size_t>> buckets{};

    void add(const Vec3& position, double energy, std::uint64_t tick);
    void add_v2(const Vec3& position, const BiomechanicsV2& body, std::uint64_t tick,
                double nitrogen, bool export_body);
    [[nodiscard]] double stock() const noexcept;
    /// The nearest carcass with meat left within `reach` (at most 4 m) of `position`, lowest id
    /// on ties; null if none. This is the carcass a carnivore there would bite.
    [[nodiscard]] const Carcass* nearest_within(const Vec3& position, double reach) const noexcept;
};

class CarcassSystem final : public ISystem {
public:
    explicit CarcassSystem(const CarcassConfig& config) : field_{.config = config} {}

    /// Publishes the field in registry.ctx(); call at setup.
    void publish(entt::registry& registry);
    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;
    [[nodiscard]] std::string_view name() const noexcept override { return "carcass"; }

private:
    CarcassField field_;
    struct Eater {
        std::uint64_t id;
        entt::entity entity;
    };
    std::vector<Eater> eaters_{};
    void tick_v2(SimulationContext& context);
    void rebuild_buckets();
};

}  // namespace evolution::sim
