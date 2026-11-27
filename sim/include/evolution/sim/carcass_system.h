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

/// Carcasses: a BiomechanicsV2 body that dies on land leaves its tissue, brood, gut food and
/// charge where it fell. Carcasses smell of meat, are bitten by any mouth that can cut them,
/// and mineralise; their nitrogen returns to FloraV3. A kill pays only through eating the
/// carcass, so handling time and scavenging come from the mechanism.
struct CarcassConfig {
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

    biomechanics_v2::Count opening_uJ{0}, opening_g{0};
    biomechanics_v2::Count forage_uJ{0}, forage_g{0};
    biomechanics_v2::Count settled_heat_uJ{0}, mineralized_g{0};
    void initialize_v2(const entt::registry& registry);
    [[nodiscard]] biomechanics_v2::TissuePortion balance(const entt::registry& registry) const;

    /// Carcass indices by 4 m bucket, sorted; rebuilt each CarcassSystem tick after spent
    /// carcasses are dropped. One added later in the tick is found from the next.
    std::vector<std::pair<std::int64_t, std::size_t>> buckets{};

    void add_v2(const Vec3& position, const BiomechanicsV2& body, std::uint64_t tick,
                double nitrogen, bool export_body);
    [[nodiscard]] double stock() const noexcept;
    /// The nearest carcass with meat left within `reach` (at most 4 m) of `position`, lowest id
    /// on ties; null if none. This is the carcass a carnivore there would bite.
    [[nodiscard]] const Carcass* nearest_within(const Vec3& position, double reach) const noexcept;
};

class CarcassSystem final : public ISystem {
public:
    explicit CarcassSystem(const CarcassConfig& config = {}) : field_{.config = config} {}

    /// Publishes the field in registry.ctx(); call at setup.
    void publish(entt::registry& registry);
    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;
    [[nodiscard]] std::string_view name() const noexcept override { return "carcass"; }

private:
    CarcassField field_;
    void rebuild_buckets();
};

}  // namespace evolution::sim
