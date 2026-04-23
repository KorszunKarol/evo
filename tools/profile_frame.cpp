#include <spdlog/spdlog.h>
#include <iostream>
#include <iomanip>
#include <map>
#include <string>
#include <vector>
#include <chrono>
#include <numeric>
#include <algorithm>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/components.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::sim;

int main() {
    spdlog::set_level(spdlog::level::warn);

    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_profile_scenario();

    setup_scenario(app, storage, scenario);

    // Warmup
    for (int i = 0; i < 100; ++i) app.tick();

    const int profile_ticks = 500;
    std::cerr << "Profiling " << profile_ticks << " ticks...\n";

    std::vector<double> frame_times;
    frame_times.reserve(profile_ticks);
    using Clock = std::chrono::high_resolution_clock;
    using Ms = std::chrono::duration<double, std::milli>;

    for (int i = 0; i < profile_ticks; ++i) {
        auto t0 = Clock::now();
        app.tick();
        auto t1 = Clock::now();
        frame_times.push_back(Ms(t1 - t0).count());
    }

    double sum = std::accumulate(frame_times.begin(), frame_times.end(), 0.0);
    double mean = sum / frame_times.size();
    double max_v = *std::max_element(frame_times.begin(), frame_times.end());
    double min_v = *std::min_element(frame_times.begin(), frame_times.end());
    double sq_sum = 0.0;
    for (double x : frame_times) sq_sum += (x - mean) * (x - mean);
    double stddev = std::sqrt(sq_sum / frame_times.size());
    std::sort(frame_times.begin(), frame_times.end());
    double p99 = frame_times[static_cast<std::size_t>(frame_times.size() * 0.99)];

    std::cerr << "\n=== FRAME TIMING (" << profile_ticks << " ticks) ===\n";
    std::cerr << std::fixed << std::setprecision(3);
    std::cerr << "  mean:  " << mean << " ms\n";
    std::cerr << "  std:   " << stddev << " ms\n";
    std::cerr << "  min:   " << min_v << " ms\n";
    std::cerr << "  max:   " << max_v << " ms\n";
    std::cerr << "  p99:   " << p99 << " ms\n";
    std::cerr << "  total: " << sum << " ms\n";
    std::cerr << "  FPS:   " << std::setprecision(1) << (1000.0 / mean) << "\n";

    return 0;
}
