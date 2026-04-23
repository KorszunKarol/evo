#include <spdlog/spdlog.h>
#include <iostream>
#include <iomanip>
#include <map>
#include <string>
#include <vector>
#include <chrono>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/components.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::sim;

int main() {
    spdlog::set_level(spdlog::level::debug);
    spdlog::set_pattern("[%H:%M:%S.%e] %v");

    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_profile_scenario();

    setup_scenario(app, storage, scenario);

    std::cerr << "Profiling 200 ticks...\n";
    for (int i = 0; i < 200; ++i) {
        app.tick();
    }

    return 0;
}
