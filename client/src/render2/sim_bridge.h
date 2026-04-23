#pragma once

#include "render_contract.h"

namespace evolution::sim {
    class SimulationApp;
}

namespace evo::render {

RenderSnapshot extractScene(evolution::sim::SimulationApp& app);

} // namespace evo::render
