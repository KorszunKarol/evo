#pragma once

#include <string_view>
#include <memory>

#include "evolution/sim/environment/environment.h"
#include "evolution/sim/scheduler.h"
#include "evolution/sim/hot/creature_phase_queries.h"

namespace evolution::sim {

/**
 * @brief Transfers energy from nearby plants to herbivores requesting feeding.
 */
class FeedingSystem final : public ISystem {
public:
    struct Tuning {
        bool enable_debug{true};
        double debug_interval_s{1.0};
        double predation_damage_scale{1.0};
        double predation_conversion_efficiency_scale{1.0};
        double pursuit_timeout_scale{1.0};
        double engage_distance_scale{1.0};
        double attack_cooldown_scale{1.0};
        bool carnivores_are_prey{false};
        /// Predators chase only the herbivore their own rays see; prey get no engine threat flag.
        bool ray_prey_sense{false};
        /// Juveniles (non-reproductive stage) can be hunted.
        bool juveniles_are_prey{false};
    };

    FeedingSystem() noexcept;
    explicit FeedingSystem(const Tuning& tuning) noexcept;
    ~FeedingSystem() override;

    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;

    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    static constexpr std::string_view name_ = "feeding";
    // Rebuilt before each actor scan; no authoritative state persists here.
    CreaturePhaseQueries creature_queries_;
    struct Scratch;
    std::unique_ptr<Scratch> scratch_;
    Tuning tuning_{};
    bool debug_enabled_{true};
    double debug_interval_s_{1.0};
    double debug_accumulator_{0.0};
};

}  // namespace evolution::sim
