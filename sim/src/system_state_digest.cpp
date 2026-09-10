#include "evolution/sim/motor_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/environment/feeding_system.h"

namespace evolution::sim {

StateDigestCoverage VisionSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [timing] = *this;
    const auto& [interval, salt, age, parallel_min, grain] = timing;
    // Dispatch thresholds affect work placement only, not scientific state.
    (void)parallel_min;
    (void)grain;
    digest.fields(interval, salt, age);
    return StateDigestCoverage::Covered;
}

StateDigestCoverage FeedingSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [tuning, debug, debug_interval, debug_elapsed] = *this;
    const auto& [tuning_debug, tuning_interval, damage, conversion, pursuit, cooldown, mode] = tuning;
    // Debug output and its reporting clock never drive feeding decisions.
    (void)debug;
    (void)debug_interval;
    (void)debug_elapsed;
    (void)tuning_debug;
    (void)tuning_interval;
    digest.fields(damage, conversion, pursuit, cooldown, mode);
    return StateDigestCoverage::Covered;
}

// Keep diagnostic template instantiation out of the motor kernel translation
// unit: it can change GCC's contraction choices in otherwise unchanged math.
StateDigestCoverage MotorSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [impulse, jump, blend, model, pursuit] = *this;
    digest.fields(impulse, jump, blend, model, pursuit);
    return StateDigestCoverage::Covered;
}

}  // namespace evolution::sim
