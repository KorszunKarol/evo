#pragma once

#include <string_view>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class LifecycleUpdateSystem final : public ISystem {
public:
    explicit LifecycleUpdateSystem(genetics::GenomeStorage& storage) noexcept;

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        const auto& [storage] = *this;
        // Referenced genome storage is checkpointed by its owner.
        (void)storage;
        (void)digest;
        return StateDigestCoverage::Covered;
    }

    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "lifecycle_update";
    genetics::GenomeStorage& storage_;
};

}  // namespace evolution::sim
