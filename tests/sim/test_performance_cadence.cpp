#include "test_fixtures.h"

#include <algorithm>
#include <chrono>
#include <numeric>
#include <vector>

#include "evolution/sim/species_index_system.h"

using namespace evolution::sim::test;
using namespace evolution::sim;
using namespace evolution::genetics;

TEST(PerformanceCadence, SpeciesIndexScales) {
    GenomeStorage storage;
    ReproConfig config{};

    // Create many genomes
    constexpr int genome_count = 500;
    std::vector<GenomeId> genome_ids;
    genome_ids.reserve(genome_count);
    for (int i = 0; i < genome_count; ++i) {
        genome_ids.push_back(storage.create_random(static_cast<std::uint64_t>(i)));
    }

    SpeciesIndexSystem system(storage, config, 10, 3.0);

    SimulationFixture fixture;
    const auto start = std::chrono::high_resolution_clock::now();
    SimulationContext context(fixture.app().registry(), 0.016, 0.0);
    system.tick(context);
    const auto end = std::chrono::high_resolution_clock::now();

    const auto duration = std::chrono::duration_cast<std::chrono::microseconds>(end - start);
    const double time_ms = static_cast<double>(duration.count()) / 1000.0;

    // Species indexing is O(N²) but should still be reasonable
    EXPECT_LT(time_ms, 1000.0) << "Species indexing should complete";
}
