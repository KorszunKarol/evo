#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "evolution/sim/components/core.h"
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

    void add(const Vec3& position, double energy, std::uint64_t tick);
    [[nodiscard]] double stock() const noexcept;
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
};

}  // namespace evolution::sim
