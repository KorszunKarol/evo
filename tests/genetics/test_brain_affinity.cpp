#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cmath>
#include <iostream>

#include "evolution/genetics/brain_affinity.h"
#include "evolution/genetics/genome_ops.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/brain_contract.h"
#include "evolution/sim/hemifield_vision.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/state_digest.h"

namespace evolution::genetics {
namespace {

std::array<float, sim::kBilateralInputCount> ReflectInputs(
    const std::array<float, sim::kBilateralInputCount>& in) {
    std::array<float, sim::kBilateralInputCount> out{};
    for (std::size_t i = 0; i < sim::kBilateralInputCount; ++i) {
        const auto m = sim::kInputMirror[i];
        out[i] = in[m.mate] * m.sign;
    }
    return out;
}

TEST(BrainAffinity, ExactBilateralSymmetryPostMutationAndCrossover) {
    std::array<float, sim::kBilateralInputCount> x{};
    x[static_cast<std::size_t>(sim::InputPort::Energy)] = 0.45f;
    x[static_cast<std::size_t>(sim::InputPort::Hydration)] = 0.70f;
    x[static_cast<std::size_t>(sim::InputPort::Damage)] = 0.15f;
    x[static_cast<std::size_t>(sim::InputPort::PainTrace)] = 0.25f;
    x[static_cast<std::size_t>(sim::InputPort::IntakeTrace)] = 0.60f;
    x[static_cast<std::size_t>(sim::InputPort::ReproReady)] = 0.80f;
    x[static_cast<std::size_t>(sim::InputPort::Speed)] = 0.55f;
    x[static_cast<std::size_t>(sim::InputPort::YawRate)] = 0.35f;  // antisymmetric!
    x[static_cast<std::size_t>(sim::InputPort::ContactL)] = 0.40f;
    x[static_cast<std::size_t>(sim::InputPort::ContactR)] = 0.10f;
    x[static_cast<std::size_t>(sim::InputPort::FoodInReach)] = 0.0f;
    x[static_cast<std::size_t>(sim::InputPort::VisPlantL)] = 0.80f;
    x[static_cast<std::size_t>(sim::InputPort::VisPlantR)] = 0.20f;
    x[static_cast<std::size_t>(sim::InputPort::VisLargeAnimalL)] = 0.10f;
    x[static_cast<std::size_t>(sim::InputPort::VisLargeAnimalR)] = 0.75f;
    x[static_cast<std::size_t>(sim::InputPort::ScentAirSignal1L)] = 0.85f;
    x[static_cast<std::size_t>(sim::InputPort::ScentAirSignal1R)] = 0.30f;
    x[static_cast<std::size_t>(sim::InputPort::WindForward)] = 0.25f;
    x[static_cast<std::size_t>(sim::InputPort::WindLateral)] = -0.45f;  // antisymmetric!
    const auto xm = ReflectInputs(x);

    for (std::uint64_t seed = 1; seed <= 16; ++seed) {
        Pcg32 rng(seed * 1337ULL + 17ULL);
        auto g1 = CreateFounderAffinityBrain(rng, false);
        auto g2 = CreateFounderAffinityBrain(rng, false);
        for (int m = 0; m < 40; ++m) {
            MutateAffinityBrain(g1, 1.0, 1.0, rng);
            MutateAffinityBrain(g2, 1.0, 1.0, rng);
        }
        auto gc = CrossoverAffinityBrain(g1, g2, rng);

        for (const auto* g : {&g1, &gc}) {
            const auto compiled = CompileAffinityBrain(*g);
            AffinityBrainState s1{}, s2{};
            std::array<float, sim::kBilateralOutputCount> o1{}, o2{};
            for (int step = 0; step < 25; ++step) {
                StepAffinityBrain(compiled, s1, x, 0.1f, o1);
                StepAffinityBrain(compiled, s2, xm, 0.1f, o2);
            }
            for (std::size_t o = 0; o < sim::kBilateralOutputCount; ++o) {
                const float expected = o1[o] * sim::kOutputMirror[o].sign;
                EXPECT_NEAR(o2[o], expected, 1e-5f) << "seed=" << seed << " out=" << o;
            }
        }
    }
}

// The founder may wire only its diet's reach and visual target; every other external cue
// (water, conspecific, cover, scent, wind) starts with zero edges.
bool FounderMayWire(std::uint16_t src, bool carnivore) {
    using sim::InputPort;
    const auto port = static_cast<InputPort>(src);
    if (src < static_cast<std::uint16_t>(InputPort::VisPlantL)) return true;  // interoception, contact, reach
    if (carnivore) {
        return port == InputPort::VisSmallAnimalL || port == InputPort::VisSmallAnimalR || port == InputPort::PreyInReach;
    }
    return port == InputPort::VisPlantL || port == InputPort::VisPlantR;
}

TEST(BrainAffinity, ZeroFounderPriorOnAllUnwiredExternalCues) {
    Pcg32 rng(42ULL);
    for (int f = 0; f < 32; ++f) {
        const bool carnivore = (f % 2) == 1;
        const auto founder = CreateFounderAffinityBrain(rng, false, carnivore);
        const auto compiled = CompileAffinityBrain(founder);
        for (const auto& edge : compiled.edges) {
            if (edge.src >= sim::kBilateralInputCount) continue;
            EXPECT_TRUE(FounderMayWire(edge.src, carnivore))
                << "Founder (carnivore=" << carnivore << ") had an edge from unwired port " << edge.src;
        }
        // Reflected Signal1 stimulus must produce identical bitwise turn (0.0) in founders.
        std::array<float, sim::kBilateralInputCount> xl{}, xr{};
        xl[static_cast<std::size_t>(sim::InputPort::Energy)] = 0.5f;
        xr[static_cast<std::size_t>(sim::InputPort::Energy)] = 0.5f;
        xl[static_cast<std::size_t>(sim::InputPort::ScentAirSignal1L)] = 0.9f;
        xl[static_cast<std::size_t>(sim::InputPort::ScentAirSignal1R)] = 0.2f;
        xr[static_cast<std::size_t>(sim::InputPort::ScentAirSignal1L)] = 0.2f;
        xr[static_cast<std::size_t>(sim::InputPort::ScentAirSignal1R)] = 0.9f;

        AffinityBrainState sl{}, sr{};
        std::array<float, sim::kBilateralOutputCount> ol{}, or_{};
        StepAffinityBrain(compiled, sl, xl, 0.1f, ol);
        StepAffinityBrain(compiled, sr, xr, 0.1f, or_);
        EXPECT_EQ(ol[1], or_[1]);
        EXPECT_FLOAT_EQ(ol[1], 0.0f);
    }
}

// Settled founder outputs for one constant stimulus.
std::array<float, sim::kBilateralOutputCount> SettledOutputs(const CompiledAffinityBrain& c,
                                                             const std::array<float, sim::kBilateralInputCount>& x) {
    AffinityBrainState st{};
    std::array<float, sim::kBilateralOutputCount> out{};
    for (int i = 0; i < 30; ++i) StepAffinityBrain(c, st, x, 0.1f, out);
    return out;
}

TEST(BrainAffinity, FounderReflexesFollowDiet) {
    constexpr auto kAttack = static_cast<std::size_t>(sim::OutputPort::Attack);
    constexpr auto kTurn = static_cast<std::size_t>(sim::OutputPort::Turn);
    Pcg32 rng(7ULL);
    for (int f = 0; f < 16; ++f) {
        const auto carnivore = CompileAffinityBrain(CreateFounderAffinityBrain(rng, false, true));
        const auto herbivore = CompileAffinityBrain(CreateFounderAffinityBrain(rng, false, false));

        std::array<float, sim::kBilateralInputCount> idle{};
        idle[static_cast<std::size_t>(sim::InputPort::Energy)] = 0.4f;
        auto prey_close = idle;
        prey_close[static_cast<std::size_t>(sim::InputPort::PreyInReach)] = 1.0f;
        EXPECT_LE(SettledOutputs(carnivore, idle)[kAttack], 0.0f) << "founder " << f;
        EXPECT_GT(SettledOutputs(carnivore, prey_close)[kAttack], 0.0f) << "founder " << f;
        EXPECT_LE(SettledOutputs(herbivore, prey_close)[kAttack], 0.0f) << "founder " << f;

        // A target in the left hemifield turns the animal left (+); its own diet's target only.
        auto prey_left = idle;
        prey_left[static_cast<std::size_t>(sim::InputPort::VisSmallAnimalL)] = 0.6f;
        auto plant_left = idle;
        plant_left[static_cast<std::size_t>(sim::InputPort::VisPlantL)] = 0.6f;
        EXPECT_GT(SettledOutputs(carnivore, prey_left)[kTurn], 0.3f) << "founder " << f;
        EXPECT_GT(SettledOutputs(herbivore, plant_left)[kTurn], 0.3f) << "founder " << f;
        EXPECT_FLOAT_EQ(SettledOutputs(herbivore, prey_left)[kTurn], 0.0f) << "founder " << f;
    }
}

TEST(BrainAffinity, HemifieldVisionIsMaxSalienceAndMirrorsBitwise) {
    using sim::VisionHitType;
    using sim::PoolHemifieldVision;
    // One plant on a left ray among 16 registers at its own salience, not diluted by empty rays.
    std::array<sim::VisionRaySample, 16> rays{};
    rays[10] = {.distance_normalized = 0.4, .hit_type = VisionHitType::Plant};
    const float u10 = static_cast<float>(2 * 10 - 15) / 15.0f;
    const auto one = PoolHemifieldVision(rays);
    EXPECT_FLOAT_EQ(one.plant_l, 0.6f * (1.0f - 0.5f * u10));
    EXPECT_EQ(one.plant_r, 0.0f);

    Pcg32 rng(5ULL);
    for (int trial = 0; trial < 200; ++trial) {
        const std::size_t n = 2 + rng.next_u32() % 31;
        std::array<sim::VisionRaySample, 32> a{}, m{};
        for (std::size_t i = 0; i < n; ++i) {
            a[i].hit_type = static_cast<VisionHitType>(rng.next_u32() % 5);
            a[i].distance_normalized = rng.next_unit();
        }
        for (std::size_t i = 0; i < n; ++i) m[i] = a[n - 1 - i];
        const auto va = PoolHemifieldVision(std::span(a.data(), n));
        const auto vm = PoolHemifieldVision(std::span(m.data(), n));
        EXPECT_EQ(va.plant_l, vm.plant_r);
        EXPECT_EQ(va.plant_r, vm.plant_l);
        EXPECT_EQ(va.herbivore_l, vm.herbivore_r);
        EXPECT_EQ(va.herbivore_r, vm.herbivore_l);
        EXPECT_EQ(va.carnivore_l, vm.carnivore_r);
        EXPECT_EQ(va.terrain_l, vm.terrain_r);
    }
}

TEST(BrainAffinity, SmallerContractGenomeGrowsZeroGenesForNewPorts) {
    Pcg32 rng(3ULL);
    auto g = CreateFounderAffinityBrain(rng, false, false);
    g.input_count = sim::kBilateralInputCount - 1;
    g.in_tx.resize(static_cast<std::size_t>(g.input_count) * g.affinity_dim);
    MutateAffinityBrain(g, 1.0, 1.0, rng);
    EXPECT_EQ(g.input_count, sim::kBilateralInputCount);
    EXPECT_EQ(g.in_tx.size(), static_cast<std::size_t>(sim::kBilateralInputCount) * g.affinity_dim);
}

TEST(BrainAffinity, FirstOrderDtConvergence) {
    Pcg32 rng(99ULL);
    auto g = CreateFounderAffinityBrain(rng, false);
    for (int m = 0; m < 35; ++m) {
        MutateAffinityBrain(g, 1.0, 1.0, rng);
    }
    const auto compiled = CompileAffinityBrain(g);
    std::array<float, sim::kBilateralInputCount> x{};
    x[static_cast<std::size_t>(sim::InputPort::Energy)] = 0.4f;
    x[static_cast<std::size_t>(sim::InputPort::IntakeTrace)] = 0.7f;
    x[static_cast<std::size_t>(sim::InputPort::ScentAirSignal1L)] = 0.8f;
    x[static_cast<std::size_t>(sim::InputPort::ScentAirSignal1R)] = 0.25f;

    auto run_sub = [&](int sub) {
        AffinityBrainState st{};
        std::array<float, sim::kBilateralOutputCount> out{};
        for (int i = 0; i < 20 * sub; ++i) {
            StepAffinityBrain(compiled, st, x, 0.1f / static_cast<float>(sub), out);
        }
        return out;
    };
    const auto o1 = run_sub(1);
    const auto o2 = run_sub(2);
    const auto o4 = run_sub(4);
    float d12 = 0.0f, d24 = 0.0f;
    for (std::size_t i = 0; i < sim::kBilateralOutputCount; ++i) {
        d12 = std::max(d12, std::abs(o1[i] - o2[i]));
        d24 = std::max(d24, std::abs(o2[i] - o4[i]));
    }
    EXPECT_LE(d24, d12 * 0.75f + 1e-4f) << "d12=" << d12 << " d24=" << d24;
}

TEST(BrainAffinity, CompactGenomeSerializationAndFastCsrStep) {
    GenomeStorage storage;
    const auto id = storage.create_random(12345ULL, FounderPriorOptions{.affinity_brain = true});
    const auto bytes = storage.serialized(id);
    EXPECT_GT(bytes.size(), 500U);
    EXPECT_LT(bytes.size(), 4000U) << "Serialized Affinity genome too large: " << bytes.size();

    const auto* g = storage.get(id);
    ASSERT_NE(g, nullptr);
    ASSERT_EQ(g->brain_kind(), evolution::genome::BrainKind::Affinity);
    ASSERT_NE(g->affinity(), nullptr);

    // Mutate and crossover through GenomeOps end-to-end
    evolution::genome::GenomeT gt1, gt2;
    g->UnPackTo(&gt1);
    g->UnPackTo(&gt2);
    ReproConfig cfg{};
    for (int i = 0; i < 15; ++i) {
        gt1 = mutate(std::move(gt1), cfg, 100ULL + i);
        gt2 = mutate(std::move(gt2), cfg, 200ULL + i);
    }
    auto child = crossover(gt1, gt2, cfg, 999ULL);
    const auto child_id = storage.insert(std::move(child));
    EXPECT_LT(storage.serialized(child_id).size(), 4000U);

    // Microbenchmark pure CSR step latency
    const auto compiled = CompileAffinityBrain(*storage.get(child_id)->affinity());
    AffinityBrainState st{};
    std::array<float, sim::kBilateralInputCount> x{};
    x[0] = 0.5f;
    x[35] = 0.8f;
    x[36] = 0.3f;
    std::array<float, sim::kBilateralOutputCount> out{};
    constexpr int kIters = 10000;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kIters; ++i) {
        StepAffinityBrain(compiled, st, x, 0.1f, out);
    }
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / kIters;
    std::cout << "[BrainAffinity] bytes=" << storage.serialized(child_id).size()
              << " edges=" << compiled.edges.size()
              << " step_us=" << us << "\n";
    EXPECT_LT(us, 5.0);
}

// Counts the parallel_for jobs the brain system itself issued, from the scheduler's per-system
// job deltas (vision and plant systems also use the job pool).
class BrainJobProbe final : public sim::ISystem {
public:
    explicit BrainJobProbe(std::uint64_t& jobs) : jobs_(jobs) {}
    std::string_view name() const override { return "brain_job_probe"; }
    void tick(sim::SimulationContext& ctx) override {
        for (const auto& t : ctx.telemetry().system_timings) {
            if (t.system_name == "brain_inference" && t.has_job_delta) jobs_ += t.job_delta.parallel_for_jobs;
        }
    }

private:
    std::uint64_t& jobs_;
};

struct AffinityRun {
    std::string digest;
    std::uint64_t brain_parallel_jobs{0};
    std::size_t affinity_brains{0};
};

AffinityRun RunAffinityWorld(sim::JobSystemConfig jobs) {
    sim::SimulationScenario s{};
    auto& env = s.environment;
    env.terrain.width_cells = env.terrain.height_cells = 49;
    env.terrain.elevation_scale = 0.0;
    env.soil.width_cells = env.soil.height_cells = 24;
    env.biome.width_cells = env.biome.height_cells = 49;
    env.water.width_cells = env.water.height_cells = 49;
    env.plants.initial_count = 60;
    s.genome_seed = 7;
    s.reproduction_seed = 11;
    s.initial_population = 64;
    s.initial_brain_kind = sim::InitialBrainKind::Affinity;
    s.founder_carnivores = 8;
    s.telemetry.enabled = false;
    s.telemetry.profile = sim::TelemetryProfile::Off;
    // Every brain is due every tick, so the 64-brain cohort spans two parallel chunks.
    s.brain_interval_ticks = 1;

    sim::SimulationConfig config;
    config.jobs = jobs;
    config.performance.capture_runtime_metrics = false;
    GenomeStorage genomes;
    sim::SimulationApp app(config);
    sim::setup_scenario(app, genomes, s);
    AffinityRun run;
    app.scheduler().add_system(sim::FramePhase::Decide, std::make_unique<BrainJobProbe>(run.brain_parallel_jobs));
    app.run_for_steps(600);

    for (auto [e, brain] : app.registry().view<sim::BrainComponent>().each()) {
        run.affinity_brains += brain.kind == sim::BrainComponent::Kind::Affinity ? 1U : 0U;
    }
    sim::StateDigestBuilder digest;
    for (const auto& sections : {sim::digest_registry_state(app.registry()),
                                 sim::digest_live_ai_state(app.registry(), app.ai_state()),
                                 sim::digest_environment_state(app.world()),
                                 sim::digest_world_control_state(app.world()),
                                 app.scheduler().state_digests()}) {
        for (const auto& section : sections) {
            digest.fields(section.name, section.digest.first, section.digest.second);
        }
    }
    run.digest = digest.finish().hex();
    return run;
}

TEST(BrainAffinity, ParallelCohortMatchesSerialDigest) {
    const auto serial = RunAffinityWorld({.serial_mode = true});
    const auto parallel = RunAffinityWorld({.worker_count = 4});
    EXPECT_GE(serial.affinity_brains, 64U);
    EXPECT_EQ(serial.brain_parallel_jobs, 0U);
    // The whole cohort comes due together on every third tick (200 of 600).
    EXPECT_GE(parallel.brain_parallel_jobs, 150U) << "the 4-worker run rarely took the parallel brain path";
    EXPECT_EQ(serial.digest, parallel.digest);
}

}  // namespace
}  // namespace evolution::genetics
