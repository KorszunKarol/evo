#pragma once

#include <string_view>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class LifecycleUpdateSystem final : public ISystem {
public:
    explicit LifecycleUpdateSystem(genetics::GenomeStorage& storage) noexcept;

    void tick(SimulationContext& context) override;

    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "lifecycle_update";
    genetics::GenomeStorage& storage_;
};

}  // namespace evolution::sim
