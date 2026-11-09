#include "evolution/sim/components/core.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/disease_system.h"
#include "evolution/sim/hot/creature_frame_query.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim/simulation_context.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#ifdef _MSC_VER
#include <malloc.h>
#endif
#include <stdexcept>
#include <string_view>
#include <vector>

// This executable interposes C++ allocations in the linked simulation core.
// Counting is enabled only around a warmed production DiseaseSystem::tick, and
// is atomic so allocations made by the job workers are included. Setup, frame
// table construction, context construction, timing storage and printing are out
// of scope. Direct malloc/realloc calls are not counted.
namespace {
std::atomic<bool> count_allocations{false};
std::atomic<std::uint64_t> allocation_count{0}, allocated_bytes{0};

void record_allocation(std::size_t bytes) noexcept {
    if (count_allocations.load(std::memory_order_relaxed)) {
        allocation_count.fetch_add(1, std::memory_order_relaxed);
        allocated_bytes.fetch_add(bytes, std::memory_order_relaxed);
    }
}

void* allocate(std::size_t bytes) {
    void* result = std::malloc(std::max<std::size_t>(bytes, 1));
    if (result == nullptr) throw std::bad_alloc();
    record_allocation(bytes);
    return result;
}

void* allocate_aligned(std::size_t bytes, std::size_t alignment) {
    void* result = nullptr;
#ifdef _MSC_VER
    result = _aligned_malloc(std::max<std::size_t>(bytes, 1), alignment);
    if (result == nullptr) throw std::bad_alloc();
#else
    if (posix_memalign(&result, alignment, std::max<std::size_t>(bytes, 1)) != 0)
        throw std::bad_alloc();
#endif
    record_allocation(bytes);
    return result;
}

void free_aligned(void* memory) noexcept {
#ifdef _MSC_VER
    _aligned_free(memory);
#else
    std::free(memory);
#endif
}
} // namespace

void* operator new(std::size_t bytes) { return allocate(bytes); }
void* operator new[](std::size_t bytes) { return allocate(bytes); }
void* operator new(std::size_t bytes, const std::nothrow_t&) noexcept {
    try { return allocate(bytes); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t bytes, const std::nothrow_t&) noexcept {
    try { return allocate(bytes); } catch (...) { return nullptr; }
}
void* operator new(std::size_t bytes, std::align_val_t alignment) {
    return allocate_aligned(bytes, static_cast<std::size_t>(alignment));
}
void* operator new[](std::size_t bytes, std::align_val_t alignment) {
    return allocate_aligned(bytes, static_cast<std::size_t>(alignment));
}
void* operator new(std::size_t bytes, std::align_val_t alignment, const std::nothrow_t&) noexcept {
    try { return allocate_aligned(bytes, static_cast<std::size_t>(alignment)); }
    catch (...) { return nullptr; }
}
void* operator new[](std::size_t bytes, std::align_val_t alignment, const std::nothrow_t&) noexcept {
    try { return allocate_aligned(bytes, static_cast<std::size_t>(alignment)); }
    catch (...) { return nullptr; }
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete(void* memory, const std::nothrow_t&) noexcept { std::free(memory); }
void operator delete[](void* memory, const std::nothrow_t&) noexcept { std::free(memory); }
void operator delete(void* memory, std::align_val_t) noexcept { free_aligned(memory); }
void operator delete[](void* memory, std::align_val_t) noexcept { free_aligned(memory); }
void operator delete(void* memory, std::size_t, std::align_val_t) noexcept { free_aligned(memory); }
void operator delete[](void* memory, std::size_t, std::align_val_t) noexcept { free_aligned(memory); }
void operator delete(void* memory, std::align_val_t, const std::nothrow_t&) noexcept { free_aligned(memory); }
void operator delete[](void* memory, std::align_val_t, const std::nothrow_t&) noexcept { free_aligned(memory); }

namespace {
using namespace evolution::sim;
using Clock = std::chrono::steady_clock;
constexpr std::size_t population = 800;
constexpr std::size_t warmup_updates = 256;
constexpr double fixed_dt = 1.0 / 60.0;
constexpr std::size_t cadence = 6;

struct Options {
    std::size_t iterations{2000};
    int workers{-1}; // -1 runs serial, one worker and four workers.
    int infected{-1}; // -1 runs zero and 160 infections.
    double spacing{0.6};
};

Options parse_options(int argc, char** argv) {
    Options options;
    for (int arg = 1; arg < argc; ++arg) {
        const std::string_view flag(argv[arg]);
        if (flag == "--help") {
            std::puts("parasite_benchmark [--iterations N] [--workers 0|1|4] [--infected 0..800] [--spacing METRES]");
            std::exit(0);
        }
        if (arg + 1 >= argc) throw std::invalid_argument("option requires a value");
        const char* value = argv[++arg];
        char* end = nullptr;
        if (flag == "--spacing") {
            options.spacing = std::strtod(value, &end);
        } else {
            const auto number = std::strtoull(value, &end, 10);
            if (flag == "--iterations") options.iterations = static_cast<std::size_t>(number);
            else if (flag == "--workers" && (number == 0 || number == 1 || number == 4)) options.workers = static_cast<int>(number);
            else if (flag == "--infected" && number <= population) options.infected = static_cast<int>(number);
            else throw std::invalid_argument("unknown option or value out of range");
        }
        if (end == value || *end != '\0') throw std::invalid_argument("invalid numeric option");
    }
    if (options.iterations == 0 || options.iterations > 1'000'000 ||
        !std::isfinite(options.spacing) || options.spacing <= 0.0)
        throw std::invalid_argument("iterations must be 1..1000000 and spacing positive");
    return options;
}

void run_case(const Options& options, unsigned workers, std::size_t infected_count) {
    entt::registry registry;
    SimulationWorld world(registry);
    auto& config = registry.ctx().emplace<DiseaseConfig>();
    config.enabled = true;
    config.initial_infections = 0;
    config.spillover_rate = 0.0;
    // Hold prevalence and load fixed, retaining the real contact candidate,
    // mutation and resistance paths. Saturated recognition prevents incidence;
    // growth/clearance/drain are disabled solely to prevent fixture turnover.
    config.recognition_midpoint = -1000.0;
    config.growth_rate = 0.0;
    config.clearance_base = 0.0;
    config.clearance_investment = 0.0;
    config.clearance_recognition = 0.0;
    config.adaptive_clearance = 0.0;
    config.max_energy_drain = 0.0;
    registry.ctx().emplace<DiseaseState>(DiseaseState{.introduction_done = true});
    std::vector<entt::entity> hosts;
    hosts.reserve(population);
    for (std::size_t i = 0; i < population; ++i) {
        const auto host = world.create_entity();
        registry.emplace<TransformComponent>(host, TransformComponent{
            .position = {static_cast<double>(i % 40) * options.spacing, 0.0,
                         static_cast<double>(i / 40) * options.spacing}});
        registry.emplace<MetabolismComponent>(host);
        registry.emplace<ImmunityComponent>(host);
        registry.emplace<ImmuneMemoryComponent>(host);
        hosts.push_back(host);
    }
    // Spread sources throughout the grid, rather than measuring one infected clump.
    for (std::size_t i = 0; i < infected_count; ++i) {
        const auto index = i * population / infected_count;
        registry.emplace<InfectionComponent>(hosts[index], InfectionComponent{
            .strain = PathogenStrain{.antigen = 0x12345678U}, .load = 0.5});
    }
    world.ensure_hot_frame_tables();
    auto& frame = *world.creature_frame_table();
    rebuild_creature_frame_table(registry, frame, 1, 1);
    std::uint64_t susceptible_contacts = 0;
    for (std::size_t row = 0; row < frame.size(); ++row) {
        if (!registry.all_of<InfectionComponent>(frame.entity[row])) continue;
        const double radius = frame.radius[row] * 2.0 + config.contact_margin;
        for_each_frame_creature_in_radius(frame, row, radius,
            [&](const CreatureFrameCandidate& candidate, double) {
                if (!registry.all_of<InfectionComponent>(candidate.entity)) ++susceptible_contacts;
            });
    }
    JobSystem jobs(JobSystemConfig{.worker_count = workers, .serial_mode = workers == 0});
    DiseaseSystem system;
    std::vector<double> samples(options.iterations);
    for (std::size_t update = 0; update < warmup_updates + options.iterations; ++update) {
        const auto tick = update * cadence;
        SimulationContext context(registry, fixed_dt, tick * fixed_dt, tick,
            FramePhase::ResolveEcology, nullptr, &world, nullptr, &jobs);
        context.set_effective_dt(cadence * fixed_dt);
        const bool measure = update >= warmup_updates;
        const auto start = Clock::now();
        count_allocations.store(measure, std::memory_order_relaxed);
        system.tick(context);
        count_allocations.store(false, std::memory_order_relaxed);
        const auto finish = Clock::now();
        if (measure) samples[update - warmup_updates] =
            std::chrono::duration<double, std::micro>(finish - start).count();
    }
    const auto allocations = allocation_count.exchange(0, std::memory_order_relaxed);
    const auto bytes = allocated_bytes.exchange(0, std::memory_order_relaxed);
    const auto remaining = registry.view<InfectionComponent>().size();
    const auto& state = registry.ctx().get<DiseaseState>();
    if (remaining != infected_count || state.total_infections != 0 || state.total_recoveries != 0 || state.total_deaths != 0)
        throw std::runtime_error("benchmark fixture did not hold prevalence constant");
    double sum = 0.0;
    for (const auto value : samples) sum += value;
    const double mean_us = sum / samples.size();
    std::sort(samples.begin(), samples.end());
    const auto p95_index = std::min(samples.size() - 1, samples.size() * 95 / 100);
    std::printf("{\"workers\":%u,\"population\":%zu,\"infected\":%zu,\"spacing_m\":%.6f,"
        "\"susceptible_contacts_per_update\":%llu,\"measured_updates\":%zu,\"cadence_ticks\":%zu,"
        "\"mean_update_us\":%.6f,\"median_update_us\":%.6f,\"p95_update_us\":%.6f,"
        "\"amortized_tick_us\":%.6f,\"cpp_allocations\":%llu,\"allocated_bytes\":%llu,"
        "\"allocations_per_update\":%.6f,\"zero_steady_allocations\":%s}\n",
        workers, population, infected_count, options.spacing,
        static_cast<unsigned long long>(susceptible_contacts), options.iterations, cadence,
        mean_us, samples[samples.size() / 2], samples[p95_index], mean_us / cadence,
        static_cast<unsigned long long>(allocations), static_cast<unsigned long long>(bytes),
        static_cast<double>(allocations) / options.iterations, allocations == 0 ? "true" : "false");
}
} // namespace

int main(int argc, char** argv) {
    try {
        const auto options = parse_options(argc, argv);
        for (const auto workers : {0U, 1U, 4U}) {
            if (options.workers >= 0 && workers != static_cast<unsigned>(options.workers)) continue;
            if (options.infected >= 0) run_case(options, workers, static_cast<std::size_t>(options.infected));
            else for (const auto infected : {0U, 160U}) run_case(options, workers, infected);
        }
        return 0;
    } catch (const std::exception& error) {
        count_allocations.store(false, std::memory_order_relaxed);
        std::fprintf(stderr, "parasite_benchmark: %s\n", error.what());
        return 1;
    }
}
