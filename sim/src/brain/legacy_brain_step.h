#pragma once

#include <vector>

#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/brain_neural_kernel.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"

namespace evolution::sim {

class Terrain;
class SoilVolume;

// One due legacy-brain entity plus the tick-wide state its step shares with the others.
struct BrainInferenceSystem::LegacyBrainStep {
    entt::entity entity;
    BrainComponent& brain;
    const GenomeHandleComponent& handle;
    MetabolismComponent& metabolism;
    const KinematicsComponent& kinematics;
    const TransformComponent& transform;
    LifecycleComponent& lifecycle;
    MemoryComponent* memory;
    const evolution::genome::Genome* genome;
    bool bucket_cadence_enabled;
    const Terrain* terrain;
    const SoilVolume* soil;
    double global_density;
    std::vector<PreparedNeuralModule>& prepared_modules;
    double& neural_ms;
    double& output_ms;
    double& telemetry_ms;
};

}  // namespace evolution::sim
