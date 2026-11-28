#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <utility>
#include <vector>

#include "evolution/genetics/brain_affinity.h"
#include "evolution/genetics/genome_ops.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/brain_contract.h"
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

void SetCurl(evolution::genome::AffinityBrainT& g, Pcg32& rng) {
    g.curl_sym.resize(kAffinityCurlCount);
    g.curl_anti.resize(kAffinityCurlCount);
    for (auto* block : {&g.curl_sym, &g.curl_anti}) {
        for (float& w : *block) w = static_cast<float>(rng.normal(0.0, 1.0));
    }
}

// Mirror of non-input row j (hidden 2k <-> 2k+1, an output onto itself) and its reflection sign.
std::pair<std::size_t, float> MirrorRow(const CompiledAffinityBrain& c, std::size_t j) {
    if (j < c.hidden_count) return {j ^ 1U, 1.0f};
    return {j, sim::kOutputMirror[j - c.hidden_count].sign};
}

std::pair<std::size_t, float> MirrorSource(const CompiledAffinityBrain& c, std::size_t src) {
    if (src < c.input_count) return {sim::kInputMirror[src].mate, sim::kInputMirror[src].sign};
    return {c.input_count + ((src - c.input_count) ^ 1U), 1.0f};
}

// Largest |output or hidden-mate difference| between a stimulus and its reflection over 50 steps.
float ReflectionDeviation(const CompiledAffinityBrain& c,
                          const std::array<float, sim::kBilateralInputCount>& x) {
    const auto xm = ReflectInputs(x);
    AffinityBrainState s1{}, s2{};
    std::array<float, sim::kBilateralOutputCount> o1{}, o2{};
    float worst = 0.0f;
    for (int step = 0; step < 50; ++step) {
        StepAffinityBrain(c, s1, x, 0.1f, o1);
        StepAffinityBrain(c, s2, xm, 0.1f, o2);
        for (std::size_t o = 0; o < sim::kBilateralOutputCount; ++o) {
            worst = std::max(worst, std::abs(o2[o] - o1[o] * sim::kOutputMirror[o].sign));
        }
        for (std::size_t k = 0; k + 1 < c.hidden_count; k += 2) {
            worst = std::max(worst, std::abs(s1.x[k] - s2.x[k + 1]));
        }
    }
    return worst;
}

// Block-diagonal curl commutes with the reflection, so development stays exactly mirrored: every
// edge has a mirror edge with the bitwise-equal signed weight on the same channel. The step sums a
// mirrored row in a different source order, so its float rounding (not the wiring) may differ by
// an ulp, exactly as without curl.
TEST(BrainAffinity, CurlPreservesExactBilateralSymmetry) {
    std::array<float, sim::kBilateralInputCount> x{};
    x[static_cast<std::size_t>(sim::InputPort::Energy)] = 0.45f;
    x[static_cast<std::size_t>(sim::InputPort::YawRate)] = 0.35f;
    x[static_cast<std::size_t>(sim::InputPort::ContactL)] = 0.40f;
    x[static_cast<std::size_t>(sim::InputPort::VisPlantL)] = 0.80f;
    x[static_cast<std::size_t>(sim::InputPort::VisPlantR)] = 0.20f;
    x[static_cast<std::size_t>(sim::InputPort::ScentAirSignal1L)] = 0.85f;
    x[static_cast<std::size_t>(sim::InputPort::ScentAirSignal1R)] = 0.30f;
    x[static_cast<std::size_t>(sim::InputPort::WindLateral)] = -0.45f;

    float worst_curl = 0.0f, worst_flat = 0.0f;
    std::size_t curled_edges = 0;
    for (std::uint64_t seed = 1; seed <= 16; ++seed) {
        Pcg32 rng(seed * 7919ULL + 3ULL);
        auto g1 = CreateFounderAffinityBrain(rng, false);
        auto g2 = CreateFounderAffinityBrain(rng, false);
        SetCurl(g1, rng);
        SetCurl(g2, rng);
        for (int m = 0; m < 20; ++m) {
            MutateAffinityBrain(g1, 1.0, 1.0, rng);
            MutateAffinityBrain(g2, 1.0, 1.0, rng);
        }
        const auto gc = CrossoverAffinityBrain(g1, g2, rng);
        for (const auto* g : std::array<const evolution::genome::AffinityBrainT*, 2>{&g1, &gc}) {
            const auto c = CompileAffinityBrain(*g);
            for (std::size_t j = 0; j < c.non_input_count(); ++j) {
                const auto [mj, row_sign] = MirrorRow(c, j);
                for (std::uint32_t e = c.row_ptr[j]; e < c.row_ptr[j + 1]; ++e) {
                    const auto [ms, src_sign] = MirrorSource(c, c.edges[e].src);
                    const CompiledAffinityEdge* mate = nullptr;
                    for (std::uint32_t f = c.row_ptr[mj]; f < c.row_ptr[mj + 1]; ++f) {
                        if (c.edges[f].src == ms) mate = &c.edges[f];
                    }
                    ASSERT_NE(mate, nullptr) << "seed " << seed << " row " << j << " src " << c.edges[e].src;
                    EXPECT_EQ(mate->w0, c.edges[e].w0 * row_sign * src_sign);
                    EXPECT_EQ(mate->channel, c.edges[e].channel);
                }
            }
            auto flat = *g;
            std::fill(flat.curl_sym.begin(), flat.curl_sym.end(), 0.0f);
            std::fill(flat.curl_anti.begin(), flat.curl_anti.end(), 0.0f);
            const auto cf = CompileAffinityBrain(flat);
            curled_edges += c.edges.size() != cf.edges.size() ? 1U : 0U;
            worst_curl = std::max(worst_curl, ReflectionDeviation(c, x));
            worst_flat = std::max(worst_flat, ReflectionDeviation(cf, x));
        }
    }
    std::cout << "[BrainAffinity] reflection deviation curl=" << worst_curl << " no_curl=" << worst_flat
              << " genomes_rewired_by_curl=" << curled_edges << "/32\n";
    EXPECT_GT(curled_edges, 8U) << "curl should change the developed wiring";
    EXPECT_LE(worst_curl, 1e-6f);
}

// Interneuron pairs k = 0, 1 are self-dual on symmetric channels 0 and 1 (tx = rx = e_k), and
// nothing else is wired.
evolution::genome::AffinityBrainT SelfDualPairs(float curl01) {
    Pcg32 rng(1ULL);
    auto g = CreateFounderAffinityBrain(rng, false);
    for (auto* genes : {&g.in_tx, &g.hid_tx, &g.hid_rx, &g.out_rx}) std::fill(genes->begin(), genes->end(), 0.0f);
    const std::size_t dim = g.affinity_dim;
    g.hid_tx[0 * dim + 0] = g.hid_rx[0 * dim + 0] = 1.0f;
    g.hid_tx[1 * dim + 1] = g.hid_rx[1 * dim + 1] = 1.0f;
    g.theta = 0.52f;
    g.curl_sym.assign(kAffinityCurlCount, 0.0f);
    g.curl_anti.assign(kAffinityCurlCount, 0.0f);
    g.curl_sym[0] = curl01;
    return g;
}

float EdgeWeight(const CompiledAffinityBrain& c, std::size_t row, std::size_t src) {
    for (std::uint32_t e = c.row_ptr[row]; e < c.row_ptr[row + 1]; ++e) {
        if (c.edges[e].src == src) return c.edges[e].w0;
    }
    return 0.0f;
}

TEST(BrainAffinity, CurlUnlocksSkewOscillator) {
    const std::size_t a_src = sim::kBilateralInputCount + 0;  // pair 0, left node (row 0)
    const std::size_t b_src = sim::kBilateralInputCount + 2;  // pair 1, left node (row 2)
    const auto flat = CompileAffinityBrain(SelfDualPairs(0.0f));
    EXPECT_EQ(EdgeWeight(flat, 2, a_src), 0.0f);
    EXPECT_EQ(EdgeWeight(flat, 0, b_src), 0.0f);

    // rx_eff(b) = e1 + J e1 = (w, 1, 0, ...), so W(b <- a) = w - theta and W(a <- b) = -(w - theta).
    const auto curled = CompileAffinityBrain(SelfDualPairs(1.5f));
    const float w_ba = EdgeWeight(curled, 2, a_src);
    const float w_ab = EdgeWeight(curled, 0, b_src);
    EXPECT_FLOAT_EQ(w_ba, 1.5f - 0.52f);
    EXPECT_EQ(w_ab, -w_ba);
    // Self loops keep the identity part: W(a <- a) = 1 - theta in both.
    EXPECT_EQ(EdgeWeight(curled, 0, a_src), EdgeWeight(flat, 0, a_src));
}

TEST(BrainAffinity, CurlBoundedDynamics) {
    for (const float extreme : {2.0f, -2.0f}) {
        Pcg32 rng(77ULL);
        auto g = CreateFounderAffinityBrain(rng, false, true);
        for (int m = 0; m < 15; ++m) MutateAffinityBrain(g, 1.0, 1.0, rng);
        g.curl_sym.assign(kAffinityCurlCount, extreme);
        g.curl_anti.assign(kAffinityCurlCount, -extreme);
        const auto compiled = CompileAffinityBrain(g);
        AffinityBrainState st{};
        std::array<float, sim::kBilateralInputCount> x{};
        std::array<float, sim::kBilateralOutputCount> out{};
        for (int step = 0; step < 500; ++step) {
            for (float& v : x) v = static_cast<float>(2.0 * rng.next_unit() - 1.0);
            StepAffinityBrain(compiled, st, x, 1.0f / 60.0f, out);
            for (std::size_t j = 0; j < compiled.non_input_count(); ++j) {
                ASSERT_TRUE(std::isfinite(st.x[j]));
                ASSERT_LE(std::abs(st.x[j]), 1.0f) << "node " << j << " step " << step;
            }
        }
    }
}

double Distance(const evolution::genome::AffinityBrainT& a, const evolution::genome::AffinityBrainT& b) {
    flatbuffers::FlatBufferBuilder fa, fb;
    fa.Finish(evolution::genome::AffinityBrain::Pack(fa, &a));
    fb.Finish(evolution::genome::AffinityBrain::Pack(fb, &b));
    return AffinityBrainDistance(*flatbuffers::GetRoot<evolution::genome::AffinityBrain>(fa.GetBufferPointer()),
                                 *flatbuffers::GetRoot<evolution::genome::AffinityBrain>(fb.GetBufferPointer()));
}

// Expressed-gene distance: founders sit well under the 0.5 species-threshold floor, independent
// lineages reach the NEAT/MLP scale, and the curl genes count.
TEST(BrainAffinity, DistanceSeparatesFoundersFromDivergedLineages) {
    double founders = 0.0, diets = 0.0, diverged = 0.0;
    constexpr int kTrials = 12;
    for (int t = 0; t < kTrials; ++t) {
        Pcg32 rng(500ULL + static_cast<std::uint64_t>(t));
        auto a = CreateFounderAffinityBrain(rng, false, false);
        auto b = CreateFounderAffinityBrain(rng, false, false);
        const auto c = CreateFounderAffinityBrain(rng, false, true);
        EXPECT_EQ(Distance(a, a), 0.0);
        founders += Distance(a, b);
        diets += Distance(a, c);
        for (int m = 0; m < 20; ++m) {
            MutateAffinityBrain(a, 1.0, 1.0, rng);
            MutateAffinityBrain(b, 1.0, 1.0, rng);
        }
        diverged += Distance(a, b);
    }
    founders /= kTrials;
    diets /= kTrials;
    diverged /= kTrials;
    std::cout << "[BrainAffinity] distance founders=" << founders << " herbivore_vs_carnivore=" << diets
              << " diverged_20_generations=" << diverged << "\n";
    EXPECT_GT(founders, 0.05);
    EXPECT_LT(founders, 0.25);
    EXPECT_GT(diets, 2.0 * founders);
    EXPECT_GT(diverged, 0.75);
    EXPECT_LT(diverged, 1.5);

    Pcg32 rng(9ULL);
    const auto f = CreateFounderAffinityBrain(rng, false);
    auto curled = f;
    curled.curl_sym[0] = 1.2f;
    EXPECT_GT(Distance(f, curled), 0.0);
}

bool SameEdges(const CompiledAffinityBrain& a, const CompiledAffinityBrain& b) {
    if (a.row_ptr != b.row_ptr || a.edges.size() != b.edges.size()) return false;
    for (std::size_t e = 0; e < a.edges.size(); ++e) {
        if (a.edges[e].src != b.edges[e].src || a.edges[e].channel != b.edges[e].channel ||
            a.edges[e].w0 != b.edges[e].w0) {
            return false;
        }
    }
    return true;
}

TEST(BrainAffinity, BehavioralSignatureClonesAndDormantZero) {
    Pcg32 rng(77ULL);
    auto founder = CreateFounderAffinityBrain(rng, false, false);
    for (int m = 0; m < 5; ++m) MutateAffinityBrain(founder, 1.0, 1.0, rng);
    const auto compiled = CompileAffinityBrain(founder);
    const auto clone = CompileAffinityBrain(founder);
    EXPECT_EQ(compiled.behavioral_signature, clone.behavioral_signature);
    EXPECT_EQ(AffinityBehavioralDistance(compiled, clone), 0.0);

    // Dormant genes: plasticity parameters of channels with eta = 0, and a sub-threshold ligand on
    // a port no probe stimulates (0.05 x at most 5.3 summed receptor < theta). Neither changes a
    // compiled edge. On an unmutated founder, so the port carries no ligand yet.
    Pcg32 founder_rng(78ULL);
    const auto pristine = CreateFounderAffinityBrain(founder_rng, false, false);
    const auto pristine_compiled = CompileAffinityBrain(pristine);
    auto dormant = pristine;
    for (std::size_t c = 0; c < dormant.affinity_dim; ++c) {
        if (std::abs(dormant.ch_eta[c]) > 1e-5f) continue;
        dormant.ch_lam[c] = 0.5f;
        dormant.ch_tau_e[c] = 7.0f;
        dormant.ch_lmod[c] = 1U;
    }
    const std::size_t signal2 = static_cast<std::size_t>(sim::InputPort::ScentAirSignal2L);
    for (std::size_t c = 0; c < dormant.affinity_dim; ++c) dormant.in_tx[signal2 * dormant.affinity_dim + c] = 0.05f;
    EnforceAffinitySymmetry(dormant);
    const auto dormant_compiled = CompileAffinityBrain(dormant);
    ASSERT_TRUE(SameEdges(pristine_compiled, dormant_compiled));
    EXPECT_EQ(AffinityBehavioralDistance(pristine_compiled, dormant_compiled), 0.0);

    // An expressed change does show: silence the eat reflex.
    auto mute = founder;
    mute.out_rx[static_cast<std::size_t>(sim::OutputPort::Eat) * mute.affinity_dim + 0] = 0.0f;
    EXPECT_GT(AffinityBehavioralDistance(compiled, CompileAffinityBrain(mute)), 0.0);
}

// Swap two antisymmetric channels in every channel-indexed gene. The brain is the same network
// with relabelled channels, so it must act identically although its genes differ.
void SwapChannels(evolution::genome::AffinityBrainT& b, std::size_t x, std::size_t y) {
    const std::size_t dim = b.affinity_dim;
    for (auto* genes : {&b.in_tx, &b.hid_tx, &b.hid_rx, &b.out_rx}) {
        for (std::size_t row = 0; row * dim < genes->size(); ++row) {
            std::swap((*genes)[row * dim + x], (*genes)[row * dim + y]);
        }
    }
    std::swap(b.ch_base[x], b.ch_base[y]);
    for (std::size_t m = 0; m < kAffinityModCount; ++m) {
        std::swap(b.ch_u[x * kAffinityModCount + m], b.ch_u[y * kAffinityModCount + m]);
    }
    std::swap(b.ch_eta[x], b.ch_eta[y]);
    std::swap(b.ch_lmod[x], b.ch_lmod[y]);
    std::swap(b.ch_lam[x], b.ch_lam[y]);
    std::swap(b.ch_tau_e[x], b.ch_tau_e[y]);
}

TEST(BrainAffinity, BehavioralSignatureParityPermutationInvariant) {
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        Pcg32 rng(seed * 31ULL);
        auto a = CreateFounderAffinityBrain(rng, false, seed % 2 == 0);
        for (int m = 0; m < 10; ++m) MutateAffinityBrain(a, 1.0, 1.0, rng);
        // Distinct gains and a live curl on V-, so the relabelling has something to break.
        a.ch_base[5] = 0.7f;
        a.ch_base[6] = 1.3f;
        a.ch_u[5 * kAffinityModCount + 0] = 0.8f;
        a.curl_anti = {0.3f, -0.4f, 0.5f, 0.6f, -0.2f, 0.25f};
        auto b = a;
        SwapChannels(b, 5, 6);
        // curl_anti pairs over local channels {0, 1, 2, 3} = global {4, 5, 6, 7}: swapping local
        // 1 <-> 2 maps (0,1)<->(0,2), (1,3)<->(2,3), keeps (0,3), and flips the sign of (1,2).
        b.curl_anti = {a.curl_anti[1], a.curl_anti[0], a.curl_anti[2], -a.curl_anti[3], a.curl_anti[5], a.curl_anti[4]};
        EXPECT_NE(a.in_tx, b.in_tx);
        const auto ca = CompileAffinityBrain(a);
        const auto cb = CompileAffinityBrain(b);
        EXPECT_EQ(ca.edges.size(), cb.edges.size());
        EXPECT_EQ(AffinityBehavioralDistance(ca, cb), 0.0) << "seed " << seed;
    }
}

TEST(BrainAffinity, BehavioralSignatureTriangleInequalityAndDietSeparation) {
    Pcg32 rng(2026ULL);
    std::vector<CompiledAffinityBrain> pool;
    for (int i = 0; i < 24; ++i) {
        auto b = CreateFounderAffinityBrain(rng, false, i % 2 == 1);
        const int generations = static_cast<int>(rng.next_u32() % 30U);
        for (int m = 0; m < generations; ++m) MutateAffinityBrain(b, 1.0, 1.0, rng);
        pool.push_back(CompileAffinityBrain(b));
    }
    for (int t = 0; t < 50; ++t) {
        const auto& x = pool[rng.next_u32() % pool.size()];
        const auto& y = pool[rng.next_u32() % pool.size()];
        const auto& z = pool[rng.next_u32() % pool.size()];
        const double xy = AffinityBehavioralDistance(x, y);
        EXPECT_EQ(xy, AffinityBehavioralDistance(y, x));
        EXPECT_LE(AffinityBehavioralDistance(x, z), xy + AffinityBehavioralDistance(y, z) + 1e-12);
    }

    double founders = 0.0, diets = 0.0, diverged = 0.0;
    double diet_min = 1.0;
    constexpr int kTrials = 12;
    for (int t = 0; t < kTrials; ++t) {
        Pcg32 trial_rng(500ULL + static_cast<std::uint64_t>(t));
        auto a = CreateFounderAffinityBrain(trial_rng, false, false);
        auto b = CreateFounderAffinityBrain(trial_rng, false, false);
        const auto c = CreateFounderAffinityBrain(trial_rng, false, true);
        founders += AffinityBehavioralDistance(CompileAffinityBrain(a), CompileAffinityBrain(b));
        const double diet = AffinityBehavioralDistance(CompileAffinityBrain(a), CompileAffinityBrain(c));
        diets += diet;
        diet_min = std::min(diet_min, diet);
        for (int m = 0; m < 20; ++m) {
            MutateAffinityBrain(a, 1.0, 1.0, trial_rng);
            MutateAffinityBrain(b, 1.0, 1.0, trial_rng);
        }
        diverged += AffinityBehavioralDistance(CompileAffinityBrain(a), CompileAffinityBrain(b));
    }
    founders /= kTrials;
    diets /= kTrials;
    diverged /= kTrials;

    constexpr int kCompares = 1 << 20;
    double sink = 0.0;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kCompares; ++i) {
        sink += AffinityBehavioralDistance(pool[static_cast<std::size_t>(i) % pool.size()],
                                           pool[static_cast<std::size_t>(i * 7 + 3) % pool.size()]);
    }
    const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() /
                      static_cast<double>(kCompares);
    std::cout << "[BrainAffinity] behavioral distance founders=" << founders << " herbivore_vs_carnivore=" << diets
              << " (min " << diet_min << ") diverged_20_generations=" << diverged << " ns_per_compare=" << ns
              << " (sink " << sink << ")\n";
    EXPECT_GT(diet_min, 0.0);
    EXPECT_GT(diets, founders);
    EXPECT_LT(ns, 500.0);  // ~10 ns expected; loose so a loaded machine does not flake
}

TEST(BrainAffinity, CurlSwitchOffCompilesZeroCurlAndKeepsRngStream) {
    Pcg32 rng(4242ULL);
    auto curled = CreateFounderAffinityBrain(rng, false, false);
    curled.curl_sym = {0.9f, -0.6f, 0.4f, 0.7f, -0.3f, 0.5f};
    curled.curl_anti = {0.6f, 0.2f, -0.8f, 0.4f, 0.5f, -0.6f};
    auto flat = curled;
    std::fill(flat.curl_sym.begin(), flat.curl_sym.end(), 0.0f);
    std::fill(flat.curl_anti.begin(), flat.curl_anti.end(), 0.0f);
    const auto off = CompileAffinityBrain(curled, false);
    EXPECT_TRUE(SameEdges(off, CompileAffinityBrain(flat)));
    EXPECT_FALSE(SameEdges(off, CompileAffinityBrain(curled)));

    // Mutation under curl-off holds the curl genes at 0 and draws the same numbers as curl-on.
    auto on_genes = flat;
    auto off_genes = flat;
    Pcg32 on_rng(99ULL);
    Pcg32 off_rng(99ULL);
    for (int m = 0; m < 30; ++m) {
        MutateAffinityBrain(on_genes, 1.0, 1.0, on_rng, true);
        MutateAffinityBrain(off_genes, 1.0, 1.0, off_rng, false);
    }
    EXPECT_EQ(on_rng.next_u32(), off_rng.next_u32());
    EXPECT_TRUE(std::all_of(off_genes.curl_sym.begin(), off_genes.curl_sym.end(), [](float w) { return w == 0.0f; }));
    EXPECT_TRUE(std::all_of(off_genes.curl_anti.begin(), off_genes.curl_anti.end(), [](float w) { return w == 0.0f; }));
    EXPECT_TRUE(on_genes.curl_sym != off_genes.curl_sym || on_genes.curl_anti != off_genes.curl_anti);
    EXPECT_EQ(on_genes.in_tx, off_genes.in_tx);
    EXPECT_EQ(on_genes.out_rx, off_genes.out_rx);
}

bool FounderMayWire(std::uint16_t src, bool carnivore) {
    using sim::InputPort;
    const auto port = static_cast<InputPort>(src);
    if (src < static_cast<std::uint16_t>(InputPort::FoodInReach)) return true;  // interoception and contact
    if (port == InputPort::FoodInReach) return !carnivore;
    if (src >= sim::kRawOpticalInputStart && src < sim::kRawOpticalInputStart + sim::kRawOpticalInputNames.size()) {
        constexpr std::size_t kChangeLeft = sim::kRawOpticalInputStart + 8;
        return carnivore || (src != kChangeLeft && src != kChangeLeft + 1);
    }
    return carnivore && port == InputPort::PreyInReach;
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
    constexpr std::size_t kChangeLeft = sim::kRawOpticalInputStart + 8;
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

        auto motion_left = idle;
        motion_left[kChangeLeft] = 1.0f;
        EXPECT_EQ(SettledOutputs(herbivore, motion_left)[kTurn], 0.0f);
        EXPECT_GT(SettledOutputs(carnivore, motion_left)[kTurn], 0.0f);

        // Optical salience in the left hemifield turns either diet left (+), the right one right.
        auto light_left = idle;
        auto light_right = idle;
        for (std::size_t band = 0; band < sim::kRawOpticalInputNames.size() / 2; ++band) {
            light_left[sim::kRawOpticalInputStart + 2 * band] = 1.0f;
            light_right[sim::kRawOpticalInputStart + 2 * band + 1] = 1.0f;
        }
        for (const auto* brain : {&carnivore, &herbivore}) {
            EXPECT_GT(SettledOutputs(*brain, light_left)[kTurn], 0.0f) << "founder " << f;
            EXPECT_LT(SettledOutputs(*brain, light_right)[kTurn], 0.0f) << "founder " << f;
        }
    }
}

TEST(BrainAffinity, FounderBrakesOnIntakeInsteadOfFoodContact) {
    constexpr auto kBrake = static_cast<std::size_t>(sim::OutputPort::Brake);
    constexpr auto kEat = static_cast<std::size_t>(sim::OutputPort::Eat);
    constexpr auto kThrust = static_cast<std::size_t>(sim::OutputPort::Thrust);
    for (const bool carnivore : {false, true}) {
        Pcg32 rng(42ULL);
        const auto brain = CompileAffinityBrain(CreateFounderAffinityBrain(rng, false, carnivore));
        const auto reach = carnivore ? sim::InputPort::PreyInReach : sim::InputPort::FoodInReach;
        std::array<float, sim::kBilateralInputCount> inputs{};
        inputs[static_cast<std::size_t>(sim::InputPort::Energy)] = 1.0f;
        inputs[static_cast<std::size_t>(reach)] = 1.0f;
        const auto touching = SettledOutputs(brain, inputs);
        EXPECT_EQ(std::max(0.0f, touching[kBrake]), 0.0f);
        EXPECT_GT(touching[kEat], 0.0f);

        inputs[static_cast<std::size_t>(sim::InputPort::IntakeTrace)] = 1.0f;
        const auto ingesting = SettledOutputs(brain, inputs);
        EXPECT_GT(ingesting[kBrake], 0.0f);
        EXPECT_GT(ingesting[kEat], 0.0f);
        EXPECT_LT(ingesting[kThrust], touching[kThrust]);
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

// The water senses append at 42..44: a mirrored L/R depth pair and a midline immersion port.
// Founders leave them unwired, evolved wiring keeps exact bilateral symmetry, and a 45-port genome
// round-trips through its FlatBuffer.
TEST(BrainAffinity, WaterDepthAndImmersionPortsAreMirroredAndFounderSilent) {
    using P = sim::InputPort;
    constexpr auto kL = static_cast<std::size_t>(P::WaterDepthL);
    constexpr auto kR = static_cast<std::size_t>(P::WaterDepthR);
    constexpr auto kI = static_cast<std::size_t>(P::Immersion);
    static_assert(sim::kBilateralInputCount == 45);
    static_assert(kL == 42 && kR == 43 && kI == 44);
    EXPECT_EQ(sim::kInputMirror[kL].mate, kR);
    EXPECT_EQ(sim::kInputMirror[kL].side, -1);
    EXPECT_EQ(sim::kInputMirror[kR].mate, kL);
    EXPECT_EQ(sim::kInputMirror[kR].side, +1);
    EXPECT_EQ(sim::kInputMirror[kI].mate, kI);
    EXPECT_EQ(sim::kInputMirror[kI].side, 0);
    for (const std::size_t port : {kL, kR, kI}) EXPECT_EQ(sim::kInputMirror[port].sign, +1.0f);
    EXPECT_EQ(sim::kInputPortNames[kL], "water_depth_l");
    EXPECT_EQ(sim::kInputPortNames[kR], "water_depth_r");
    EXPECT_EQ(sim::kInputPortNames[kI], "immersion");
    for (std::size_t i = 0; i < sim::kBilateralInputCount; ++i) {
        const auto m = sim::kInputMirror[i];
        EXPECT_EQ(sim::kInputMirror[m.mate].mate, i) << "port " << i;
        EXPECT_EQ(sim::kInputMirror[m.mate].sign, m.sign) << "port " << i;
        EXPECT_EQ(sim::kInputMirror[m.mate].side, -m.side) << "port " << i;
        EXPECT_FALSE(sim::kInputPortNames[i].empty()) << "port " << i;
    }

    Pcg32 rng(2026ULL);
    for (int f = 0; f < 16; ++f) {
        const auto founder = CreateFounderAffinityBrain(rng, f % 3 == 0, f % 2 == 1);
        ASSERT_EQ(founder.input_count, sim::kBilateralInputCount);
        const std::size_t dim = founder.affinity_dim;
        for (const std::size_t port : {kL, kR, kI}) {
            for (std::size_t c = 0; c < dim; ++c) EXPECT_EQ(founder.in_tx[port * dim + c], 0.0f);
        }
        for (const auto& edge : CompileAffinityBrain(founder).edges) {
            EXPECT_TRUE(edge.src < kL || edge.src > kI) << "founder wired water port " << edge.src;
        }
    }

    std::array<float, sim::kBilateralInputCount> x{};
    x[static_cast<std::size_t>(P::Energy)] = 0.5f;
    x[static_cast<std::size_t>(P::Hydration)] = 0.8f;
    x[kL] = 0.9f;
    x[kR] = 0.1f;
    x[kI] = 0.6f;
    const auto xm = ReflectInputs(x);
    ASSERT_EQ(xm[kL], 0.1f);
    ASSERT_EQ(xm[kR], 0.9f);
    ASSERT_EQ(xm[kI], 0.6f);
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        Pcg32 r(seed * 7919ULL);
        auto g = CreateFounderAffinityBrain(r, false);
        for (int m = 0; m < 40; ++m) MutateAffinityBrain(g, 2.0, 1.0, r);
        const std::size_t dim = g.affinity_dim;
        for (std::size_t c = 0; c < dim; ++c) {
            g.in_tx[kL * dim + c] = c % 2 == 0 ? 1.4f : -1.1f;
            g.in_tx[kI * dim + c] = 1.2f;
        }
        EnforceAffinitySymmetry(g);
        const auto compiled = CompileAffinityBrain(g);
        AffinityBrainState s1{}, s2{};
        std::array<float, sim::kBilateralOutputCount> o1{}, o2{};
        for (int step = 0; step < 25; ++step) {
            StepAffinityBrain(compiled, s1, x, 0.1f, o1);
            StepAffinityBrain(compiled, s2, xm, 0.1f, o2);
        }
        for (std::size_t o = 0; o < sim::kBilateralOutputCount; ++o) {
            EXPECT_NEAR(o2[o], o1[o] * sim::kOutputMirror[o].sign, 1e-5f) << "seed=" << seed << " out=" << o;
        }

        flatbuffers::FlatBufferBuilder fb;
        fb.Finish(evolution::genome::AffinityBrain::Pack(fb, &g));
        evolution::genome::AffinityBrainT back;
        flatbuffers::GetRoot<evolution::genome::AffinityBrain>(fb.GetBufferPointer())->UnPackTo(&back);
        EXPECT_EQ(back.input_count, sim::kBilateralInputCount);
        EXPECT_EQ(back.in_tx, g.in_tx);
    }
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
    const auto id = storage.create_random(12345ULL);
    const auto bytes = storage.serialized(id);
    EXPECT_GT(bytes.size(), 500U);
    EXPECT_LT(bytes.size(), 4000U) << "Serialized Affinity genome too large: " << bytes.size();

    const auto* g = storage.get(id);
    ASSERT_NE(g, nullptr);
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
        run.affinity_brains += app.registry().all_of<sim::AffinityBrainStateComponent>(e) ? 1U : 0U;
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
