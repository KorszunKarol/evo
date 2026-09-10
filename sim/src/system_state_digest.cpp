#include "evolution/sim/motor_system.h"

namespace evolution::sim {

// Keep diagnostic template instantiation out of the motor kernel translation
// unit: it can change GCC's contraction choices in otherwise unchanged math.
StateDigestCoverage MotorSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [impulse, jump, blend, model, pursuit] = *this;
    digest.fields(impulse, jump, blend, model, pursuit);
    return StateDigestCoverage::Covered;
}

}  // namespace evolution::sim
