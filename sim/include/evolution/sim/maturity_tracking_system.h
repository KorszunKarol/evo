#pragma once

#include <string_view>

#include "evolution/sim/components.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

/// Observational reproductive-success bookkeeping; it never feeds back into
/// survival, mating or inheritance (selection acts only through who survives
/// and breeds). When a born creature reaches maturity it records its life
/// history, emits OFFSPRING_MATURED, and credits both parents' matured-offspring
/// counts and the lineage registry. Also gives lineage to any creature lacking it.
class MaturityTrackingSystem final : public ISystem {
public:
    /// Age (s) at which offspring count as having survived to maturity.
    static constexpr double kMaturityAgeSeconds = 20.0;

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder&) const override {
        return StateDigestCoverage::Covered;
    }
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "maturity_tracking";
};

}  // namespace evolution::sim
