#include "evolution/genetics/brain_affinity.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <utility>

namespace evolution::genetics {

namespace {

constexpr float kVMax = 2.5f;
constexpr float kGainMin = -2.0f;
constexpr float kGainMax = 2.0f;

[[nodiscard]] constexpr float ReflectionSign(std::size_t c, std::size_t dim) noexcept {
    return (c < dim / 2) ? 1.0f : -1.0f;
}

[[nodiscard]] inline float SafeFloat(float v, float fallback = 0.0f) noexcept {
    return std::isfinite(v) ? v : fallback;
}

[[nodiscard]] inline float ClampAffinity(float v) noexcept {
    return std::clamp(SafeFloat(v), -2.5f, 2.5f);
}

// Upper-triangle index pairs of one 4x4 skew block of the curl J; the antisymmetric block uses the
// same pairs offset by dim / 2. Pairs that fall outside a smaller block (dim < 8) are ignored.
constexpr std::array<std::array<std::uint8_t, 2>, kAffinityCurlCount> kCurlPairs{
    {{0, 1}, {0, 2}, {0, 3}, {1, 2}, {1, 3}, {2, 3}}};
constexpr float kCurlMax = 2.0f;

void EnsureSizes(evolution::genome::AffinityBrainT& b) {
    // Ports are append-only, so a genome from a smaller contract grows zero genes for the new ones.
    if (b.input_count < sim::kBilateralInputCount) b.input_count = sim::kBilateralInputCount;
    if (b.output_count == 0) b.output_count = sim::kBilateralOutputCount;
    if (b.hidden_pairs == 0) b.hidden_pairs = kDefaultAffinityHiddenPairs;
    if (b.affinity_dim == 0 || b.affinity_dim > 8 || (b.affinity_dim % 2) != 0) {
        b.affinity_dim = kDefaultAffinityDim;
    }
    const std::size_t n_in = b.input_count;
    const std::size_t n_hp = b.hidden_pairs;
    const std::size_t n_out = b.output_count;
    const std::size_t dim = b.affinity_dim;

    b.in_tx.resize(n_in * dim, 0.0f);
    b.hid_tx.resize(n_hp * dim, 0.0f);
    b.hid_rx.resize(n_hp * dim, 0.0f);
    b.hid_bias.resize(n_hp, 0.0f);
    b.hid_tau.resize(n_hp, 0.30f);
    b.out_rx.resize(n_out * dim, 0.0f);
    b.out_bias.resize(n_out, 0.0f);
    b.out_tau.resize(n_out, 0.10f);
    b.mod_bias.resize(kAffinityModCount, 0.0f);
    b.mod_tau.resize(kAffinityModCount, 1.2f);
    b.ch_base.resize(dim, 1.0f);
    b.ch_u.resize(dim * kAffinityModCount, 0.0f);
    b.ch_eta.resize(dim, 0.0f);
    b.ch_lmod.resize(dim, 2U);
    b.ch_lam.resize(dim, 0.18f);
    b.ch_tau_e.resize(dim, 2.0f);
    b.curl_sym.resize(kAffinityCurlCount, 0.0f);
    b.curl_anti.resize(kAffinityCurlCount, 0.0f);
}

struct AffinityView {
    std::uint16_t input_count{sim::kBilateralInputCount};
    std::uint16_t output_count{sim::kBilateralOutputCount};
    std::uint8_t hidden_pairs{kDefaultAffinityHiddenPairs};
    std::uint8_t affinity_dim{kDefaultAffinityDim};
    float theta{0.65f};
    std::span<const float> in_tx{};
    std::span<const float> hid_tx{};
    std::span<const float> hid_rx{};
    std::span<const float> hid_bias{};
    std::span<const float> hid_tau{};
    std::span<const float> out_rx{};
    std::span<const float> out_bias{};
    std::span<const float> out_tau{};
    std::span<const float> mod_bias{};
    std::span<const float> mod_tau{};
    std::span<const float> ch_base{};
    std::span<const float> ch_u{};
    std::span<const float> ch_eta{};
    std::span<const std::uint8_t> ch_lmod{};
    std::span<const float> ch_lam{};
    std::span<const float> ch_tau_e{};
    std::span<const float> curl_sym{};
    std::span<const float> curl_anti{};
};

[[nodiscard]] std::span<const float> SpanOf(const flatbuffers::Vector<float>* vec) noexcept {
    return vec != nullptr ? std::span<const float>(vec->data(), vec->size()) : std::span<const float>{};
}

[[nodiscard]] std::span<const std::uint8_t> SpanOf(const flatbuffers::Vector<std::uint8_t>* vec) noexcept {
    return vec != nullptr ? std::span<const std::uint8_t>(vec->data(), vec->size())
                          : std::span<const std::uint8_t>{};
}

[[nodiscard]] AffinityView ViewFrom(const evolution::genome::AffinityBrain& b) noexcept {
    AffinityView v{};
    v.input_count = b.input_count();
    v.output_count = b.output_count();
    v.hidden_pairs = b.hidden_pairs();
    v.affinity_dim = b.affinity_dim();
    v.theta = SafeFloat(b.theta(), 0.65f);
    v.in_tx = SpanOf(b.in_tx());
    v.hid_tx = SpanOf(b.hid_tx());
    v.hid_rx = SpanOf(b.hid_rx());
    v.hid_bias = SpanOf(b.hid_bias());
    v.hid_tau = SpanOf(b.hid_tau());
    v.out_rx = SpanOf(b.out_rx());
    v.out_bias = SpanOf(b.out_bias());
    v.out_tau = SpanOf(b.out_tau());
    v.mod_bias = SpanOf(b.mod_bias());
    v.mod_tau = SpanOf(b.mod_tau());
    v.ch_base = SpanOf(b.ch_base());
    v.ch_u = SpanOf(b.ch_u());
    v.ch_eta = SpanOf(b.ch_eta());
    v.ch_lmod = SpanOf(b.ch_lmod());
    v.ch_lam = SpanOf(b.ch_lam());
    v.ch_tau_e = SpanOf(b.ch_tau_e());
    v.curl_sym = SpanOf(b.curl_sym());
    v.curl_anti = SpanOf(b.curl_anti());
    return v;
}

[[nodiscard]] AffinityView ViewFrom(const evolution::genome::AffinityBrainT& b) noexcept {
    AffinityView v{};
    v.input_count = b.input_count;
    v.output_count = b.output_count;
    v.hidden_pairs = b.hidden_pairs;
    v.affinity_dim = b.affinity_dim;
    v.theta = SafeFloat(b.theta, 0.65f);
    v.in_tx = b.in_tx;
    v.hid_tx = b.hid_tx;
    v.hid_rx = b.hid_rx;
    v.hid_bias = b.hid_bias;
    v.hid_tau = b.hid_tau;
    v.out_rx = b.out_rx;
    v.out_bias = b.out_bias;
    v.out_tau = b.out_tau;
    v.mod_bias = b.mod_bias;
    v.mod_tau = b.mod_tau;
    v.ch_base = b.ch_base;
    v.ch_u = b.ch_u;
    v.ch_eta = b.ch_eta;
    v.ch_lmod = b.ch_lmod;
    v.ch_lam = b.ch_lam;
    v.ch_tau_e = b.ch_tau_e;
    v.curl_sym = b.curl_sym;
    v.curl_anti = b.curl_anti;
    return v;
}

[[nodiscard]] CompiledAffinityBrain CompileFromView(const AffinityView& v, bool curl_enabled) {
    CompiledAffinityBrain out{};
    const std::size_t n_in = std::min<std::size_t>(v.input_count, sim::kBilateralInputCount);
    const std::size_t n_hp = std::min<std::size_t>(v.hidden_pairs, 12);
    const std::size_t n_hid = n_hp * 2;
    const std::size_t n_out = std::min<std::size_t>(v.output_count, sim::kBilateralOutputCount);
    const std::size_t dim = std::clamp<std::size_t>(v.affinity_dim, 2, 8);
    const std::size_t n_non_in = n_hid + n_out;
    const std::size_t n_total = n_in + n_non_in;

    out.input_count = static_cast<std::uint16_t>(n_in);
    out.hidden_count = static_cast<std::uint16_t>(n_hid);
    out.output_count = static_cast<std::uint16_t>(n_out);
    out.affinity_dim = static_cast<std::uint8_t>(dim);

    // Materialize full tx [n_total * dim] and rx [n_non_in * dim] with exact R-symmetry.
    std::vector<float> tx(n_total * dim, 0.0f);
    std::vector<float> rx(n_non_in * dim, 0.0f);
    out.biases.assign(n_non_in, 0.0f);
    out.taus.assign(n_non_in, 0.15f);
    out.node_side.assign(n_non_in, 0);

    for (std::size_t i = 0; i < n_in; ++i) {
        if ((i + 1) * dim <= v.in_tx.size()) {
            for (std::size_t c = 0; c < dim; ++c) {
                tx[i * dim + c] = SafeFloat(v.in_tx[i * dim + c]);
            }
        }
    }
    for (std::size_t k = 0; k < n_hp; ++k) {
        const std::size_t li_tot = n_in + 2 * k;
        const std::size_t ri_tot = li_tot + 1;
        const std::size_t li_ni = 2 * k;
        const std::size_t ri_ni = li_ni + 1;
        if ((k + 1) * dim <= v.hid_tx.size()) {
            for (std::size_t c = 0; c < dim; ++c) {
                const float t = SafeFloat(v.hid_tx[k * dim + c]);
                tx[li_tot * dim + c] = t;
                tx[ri_tot * dim + c] = t * ReflectionSign(c, dim);
            }
        }
        if ((k + 1) * dim <= v.hid_rx.size()) {
            for (std::size_t c = 0; c < dim; ++c) {
                const float r = SafeFloat(v.hid_rx[k * dim + c]);
                rx[li_ni * dim + c] = r;
                rx[ri_ni * dim + c] = r * ReflectionSign(c, dim);
            }
        }
        const float b = k < v.hid_bias.size() ? SafeFloat(v.hid_bias[k]) : 0.0f;
        const float tau = k < v.hid_tau.size() ? std::max(0.03f, SafeFloat(v.hid_tau[k], 0.25f)) : 0.25f;
        out.biases[li_ni] = out.biases[ri_ni] = b;
        out.taus[li_ni] = out.taus[ri_ni] = tau;
        out.node_side[li_ni] = -1;
        out.node_side[ri_ni] = +1;
    }
    for (std::size_t o = 0; o < n_out; ++o) {
        const std::size_t ni = n_hid + o;
        if ((o + 1) * dim <= v.out_rx.size()) {
            for (std::size_t c = 0; c < dim; ++c) {
                rx[ni * dim + c] = SafeFloat(v.out_rx[o * dim + c]);
            }
        }
        out.biases[ni] = (o < v.out_bias.size()) ? SafeFloat(v.out_bias[o]) : 0.0f;
        if (o < sim::kOutputMirror.size() && sim::kOutputMirror[o].sign < 0.0f) {
            out.biases[ni] = 0.0f;
        }
        out.taus[ni] = (o < v.out_tau.size()) ? std::max(0.03f, SafeFloat(v.out_tau[o], 0.10f)) : 0.10f;
        out.node_side[ni] = 0;
    }

    // Curl: every receptor field develops as rx_eff = (I + J) rx, with J skew and block diagonal on
    // the symmetric and antisymmetric channels. J commutes with the reflection, so a right node's
    // field stays the mirror of its left mate's, and a skew pair of self-dual nodes develops
    // w_ab = -w_ba (an oscillator) that the symmetric dot product alone cannot. Development only:
    // the compiled edges and the step are unchanged.
    std::array<float, 64> curl{};
    bool has_curl = false;
    const std::size_t half = dim / 2;
    for (std::size_t n = 0; curl_enabled && n < kAffinityCurlCount; ++n) {
        const std::size_t a = kCurlPairs[n][0];
        const std::size_t b = kCurlPairs[n][1];
        if (b >= half) continue;
        const float s = n < v.curl_sym.size() ? std::clamp(SafeFloat(v.curl_sym[n]), -kCurlMax, kCurlMax) : 0.0f;
        const float t = n < v.curl_anti.size() ? std::clamp(SafeFloat(v.curl_anti[n]), -kCurlMax, kCurlMax) : 0.0f;
        curl[a * dim + b] = s;
        curl[b * dim + a] = -s;
        curl[(a + half) * dim + (b + half)] = t;
        curl[(b + half) * dim + (a + half)] = -t;
        has_curl = has_curl || s != 0.0f || t != 0.0f;
    }
    if (has_curl) {
        for (std::size_t j = 0; j < n_non_in; ++j) {
            std::array<float, 8> r{};
            std::copy_n(rx.begin() + static_cast<std::ptrdiff_t>(j * dim), dim, r.begin());
            for (std::size_t c = 0; c < dim; ++c) {
                const std::size_t lo = c < half ? 0 : half;
                float acc = r[c];
                for (std::size_t b = lo; b < lo + half; ++b) {
                    if (b != c) acc += curl[c * dim + b] * r[b];
                }
                rx[j * dim + c] = acc;
            }
        }
    }

    // Copy modulator and channel parameters
    for (std::size_t m = 0; m < kAffinityModCount; ++m) {
        out.mod_bias[m] = m < v.mod_bias.size() ? SafeFloat(v.mod_bias[m]) : 0.0f;
        out.mod_tau[m] = m < v.mod_tau.size() ? std::max(0.15f, SafeFloat(v.mod_tau[m], 1.2f)) : 1.2f;
    }
    out.ch_base.fill(1.0f);
    out.ch_u.fill(0.0f);
    out.ch_eta.fill(0.0f);
    out.ch_lmod.fill(2U);
    out.ch_lam.fill(0.18f);
    out.ch_tau_e.fill(2.0f);
    out.has_mod_u = false;
    out.plastic_channel_mask = 0;

    std::uint32_t u_nonzero = 0;
    for (std::size_t c = 0; c < dim; ++c) {
        if (c < v.ch_base.size()) out.ch_base[c] = std::clamp(SafeFloat(v.ch_base[c], 1.0f), -1.0f, 1.5f);
        if (c < v.ch_eta.size()) out.ch_eta[c] = std::clamp(SafeFloat(v.ch_eta[c], 0.0f), -3.0f, 3.0f);
        if (c < v.ch_lmod.size()) out.ch_lmod[c] = static_cast<std::uint8_t>(v.ch_lmod[c] % kAffinityModCount);
        if (c < v.ch_lam.size()) out.ch_lam[c] = std::clamp(SafeFloat(v.ch_lam[c], 0.18f), 0.02f, 1.0f);
        if (c < v.ch_tau_e.size()) out.ch_tau_e[c] = std::clamp(SafeFloat(v.ch_tau_e[c], 2.0f), 0.2f, 10.0f);
        if (std::abs(out.ch_eta[c]) > 1e-5f) {
            out.plastic_channel_mask |= static_cast<std::uint8_t>(1U << c);
        }
        for (std::size_t m = 0; m < kAffinityModCount; ++m) {
            const std::size_t idx = c * kAffinityModCount + m;
            if (idx < v.ch_u.size()) {
                const float u = std::clamp(SafeFloat(v.ch_u[idx], 0.0f), -2.5f, 2.5f);
                out.ch_u[idx] = u;
                if (std::abs(u) > 1e-6f) out.has_mod_u = true;
                if (std::abs(u) > 0.05f) ++u_nonzero;
            }
        }
    }

    // Unsigned input affinity table for midline-symmetric channel presence p_c
    out.in_abs_tx.assign(n_in * dim, 0.0f);
    for (std::size_t i = 0; i < n_in; ++i) {
        for (std::size_t c = 0; c < dim; ++c) {
            out.in_abs_tx[i * dim + c] = std::abs(tx[i * dim + c]);
        }
    }

    // Dominant-channel CSR development: W_{j,i} = soft_thresh(dot(rx_j, tx_i), theta),
    // tagged with dominant channel c* = argmax_c |rx_{j,c} * tx_{i,c}|.
    const float theta = std::clamp(v.theta, 0.25f, 2.0f);
    out.row_ptr.assign(n_non_in + 1, 0U);
    out.edges.clear();
    out.edges.reserve(192);

    std::array<std::uint32_t, 8> ch_edge_counts{};
    for (std::size_t j = 0; j < n_non_in; ++j) {
        out.row_ptr[j] = static_cast<std::uint32_t>(out.edges.size());
        const bool dst_is_output = (j >= n_hid);
        for (std::size_t i = 0; i < n_total; ++i) {
            if (dst_is_output && i >= n_in + n_hid) continue;  // no direct output->output self-loops
            float raw = 0.0f;
            float best_abs = -1.0f;
            std::uint8_t best_c = 0;
            for (std::size_t c = 0; c < dim; ++c) {
                const float term = rx[j * dim + c] * tx[i * dim + c];
                raw += term;
                const float at = std::abs(term);
                if (at > best_abs) {
                    best_abs = at;
                    best_c = static_cast<std::uint8_t>(c);
                }
            }
            const float mag = std::abs(raw) - theta;
            if (mag > 1e-6f) {
                const float w0 = (raw >= 0.0f) ? mag : -mag;
                out.edges.push_back(CompiledAffinityEdge{
                    .src = static_cast<std::uint16_t>(i),
                    .channel = best_c,
                    .flags = 0,
                    .w0 = w0,
                });
                ++ch_edge_counts[best_c];
            }
        }
    }
    out.row_ptr[n_non_in] = static_cast<std::uint32_t>(out.edges.size());

    // Stats & metabolic cost (comparable to NeatCost scale in derived_traits.cpp)
    std::uint32_t plastic_syn = 0;
    std::uint32_t active_ch = 0;
    for (std::size_t c = 0; c < dim; ++c) {
        if (ch_edge_counts[c] > 0) ++active_ch;
        if ((out.plastic_channel_mask & (1U << c)) != 0) {
            plastic_syn += ch_edge_counts[c];
        }
    }
    out.stats.physical_synapses = static_cast<std::uint32_t>(out.edges.size()) + u_nonzero;
    out.stats.plastic_synapses = plastic_syn;
    out.stats.hidden_units = static_cast<std::uint32_t>(n_hid);
    out.stats.active_channels = active_ch;
    // Matches derived_traits.cpp scale (NEAT: 0.0008/edge + 0.0006/hidden; multiplied by 0.0075/s).
    out.stats.metabolic_cost =
        static_cast<double>(out.stats.physical_synapses) * 0.0008 +
        static_cast<double>(out.stats.plastic_synapses) * 0.0008 +
        static_cast<double>(n_hid) * 0.0006;
    return out;
}

// Canonical probes: 4 ticks of dt = 0.05 s from the zero state under a fixed input vector. Each is
// one situation a brain must answer (seek food, flee, avoid a wall, eat, court, follow a scent);
// probe 1 mirrors probe 0. Unlisted inputs stay 0, so the signature is blind to cues none of the
// probes present (wind, cover, water, ground scents).
constexpr int kProbeTicks = 4;
constexpr float kProbeDt = 0.05f;

using ProbeInputs = std::array<float, sim::kBilateralInputCount>;

[[nodiscard]] ProbeInputs Probe(float energy, std::initializer_list<std::pair<sim::InputPort, float>> cues) noexcept {
    ProbeInputs in{};
    in[static_cast<std::size_t>(sim::InputPort::Energy)] = energy;
    in[static_cast<std::size_t>(sim::InputPort::Hydration)] = 0.8f;
    for (const auto& [port, value] : cues) in[static_cast<std::size_t>(port)] = value;
    return in;
}

[[nodiscard]] std::array<ProbeInputs, kAffinityProbeCount> CanonicalProbes() noexcept {
    using P = sim::InputPort;
    constexpr float kHungry = 0.2f;
    constexpr float kSated = 0.8f;
    return {{
        Probe(kHungry, {{P::VisPlantL, 0.8f}}),
        Probe(kHungry, {{P::VisPlantR, 0.8f}}),
        Probe(kHungry, {{P::VisSmallAnimalL, 0.8f}, {P::PreyInReach, 1.0f}}),
        Probe(kSated, {{P::VisLargeAnimalL, 0.8f}}),
        Probe(kSated, {{P::ContactL, 1.0f}}),
        Probe(kHungry, {{P::FoodInReach, 1.0f}}),
        Probe(kSated, {{P::ReproReady, 1.0f}, {P::VisConspecificColorL, 0.8f}}),
        Probe(kHungry, {{P::ScentAirSignal1L, 0.8f}}),
    }};
}

[[nodiscard]] AffinityBehavioralSignature ComputeBehavioralSignature(const CompiledAffinityBrain& c) noexcept {
    static const std::array<ProbeInputs, kAffinityProbeCount> probes = CanonicalProbes();
    AffinityBehavioralSignature sig{};
    std::array<float, sim::kBilateralOutputCount> y{};
    for (std::size_t p = 0; p < kAffinityProbeCount; ++p) {
        AffinityBrainState state{};
        for (int t = 0; t < kProbeTicks; ++t) StepAffinityBrain(c, state, probes[p], kProbeDt, y);
        for (std::size_t o = 0; o < y.size(); ++o) {
            const long q = std::lround((SafeFloat(y[o]) + 1.0f) * 127.5f);
            sig[p * y.size() + o] = static_cast<std::uint8_t>(std::clamp(q, 0L, 255L));
        }
    }
    return sig;
}

[[nodiscard]] CompiledAffinityBrain CompileWithSignature(const AffinityView& v, bool curl_enabled) {
    CompiledAffinityBrain out = CompileFromView(v, curl_enabled);
    out.behavioral_signature = ComputeBehavioralSignature(out);
    return out;
}

}  // namespace

void EnforceAffinitySymmetry(evolution::genome::AffinityBrainT& brain) noexcept {
    EnsureSizes(brain);
    const std::size_t n_in = brain.input_count;
    const std::size_t n_out = brain.output_count;
    const std::size_t dim = brain.affinity_dim;
    const std::size_t half = dim / 2;

    for (std::size_t i = 0; i < n_in && i < sim::kInputMirror.size(); ++i) {
        const auto m = sim::kInputMirror[i];
        if (m.mate == i) {
            if (m.sign > 0.0f) {
                // Midline symmetric: zero antisymmetric dims [half..dim)
                for (std::size_t c = half; c < dim; ++c) brain.in_tx[i * dim + c] = 0.0f;
            } else {
                // Midline antisymmetric: zero symmetric dims [0..half)
                for (std::size_t c = 0; c < half; ++c) brain.in_tx[i * dim + c] = 0.0f;
            }
        } else if (m.mate > i && m.mate < n_in) {
            for (std::size_t c = 0; c < dim; ++c) {
                brain.in_tx[m.mate * dim + c] = brain.in_tx[i * dim + c] * ReflectionSign(c, dim);
            }
        }
    }
    for (std::size_t o = 0; o < n_out && o < sim::kOutputMirror.size(); ++o) {
        const auto m = sim::kOutputMirror[o];
        if (m.sign > 0.0f) {
            for (std::size_t c = half; c < dim; ++c) brain.out_rx[o * dim + c] = 0.0f;
        } else {
            for (std::size_t c = 0; c < half; ++c) brain.out_rx[o * dim + c] = 0.0f;
            brain.out_bias[o] = 0.0f;
        }
    }
}

evolution::genome::AffinityBrainT CreateFounderAffinityBrain(Pcg32& rng, bool seed_scent_signal1, bool is_carnivore) {
    evolution::genome::AffinityBrainT b{};
    b.input_count = sim::kBilateralInputCount;
    b.output_count = sim::kBilateralOutputCount;
    b.hidden_pairs = kDefaultAffinityHiddenPairs;
    b.affinity_dim = kDefaultAffinityDim;
    b.theta = 0.52f;
    EnsureSizes(b);

    const std::size_t dim = b.affinity_dim;
    auto set_in = [&](sim::InputPort p, std::size_t ch, float val) {
        b.in_tx[static_cast<std::size_t>(p) * dim + ch] = val;
    };
    auto set_out = [&](sim::OutputPort p, std::size_t ch, float val) {
        b.out_rx[static_cast<std::size_t>(p) * dim + ch] = val;
    };

    // Developed weight w = sign(t.r) * (|t.r| - theta), theta = 0.52, on the channels below.
    // Channels 0..3 are symmetric, 4..7 antisymmetric. Water, cover, wind and unseeded scent stay at 0.
    // Ch 0: FoodInReach or PreyInReach -> Eat (w = 1.22; Eat bias -0.25 -> on at reach).
    set_in(is_carnivore ? sim::InputPort::PreyInReach : sim::InputPort::FoodInReach, 0, 1.32f);
    set_out(sim::OutputPort::Eat, 0, 1.32f);
    // Ch 1: intake slows cruise and engages Brake. The nominal Energy -> Brake edge (w = 0.04)
    // is sub-bias, so satiety alone does not hold a founder at a depleted food source.
    set_in(sim::InputPort::Energy, 1, -0.45f);
    set_out(sim::OutputPort::Thrust, 1, 1.15f);
    set_out(sim::OutputPort::Brake, 1, -1.25f);
    // IntakeTrace (rises while energy comes in, decays over ~2 s) holds the feeding posture:
    // Eat w = 1.00 on ch 0, Brake w = 0.92 and Thrust w = -0.80 on ch 1. Searching (trace 0) keeps
    // full cruise.
    set_in(sim::InputPort::IntakeTrace, 0, 1.15f);
    set_in(sim::InputPort::IntakeTrace, 1, -1.15f);
    // Ch 2: ReproReady -> Courtship (w = 0.92, bias -0.35: courts once readiness exceeds 0.38).
    set_in(sim::InputPort::ReproReady, 2, 1.20f);
    set_out(sim::OutputPort::Courtship, 2, 1.20f);
    // Ch 3: Attack is always receptive. Carnivores wire PreyInReach (w = 1.65) and Energy (w = -0.25):
    // drive = -0.55 + 1.65 P - 0.25 E, off with no prey, on above P = 0.33..0.48 (hungry..sated).
    set_out(sim::OutputPort::Attack, 3, 1.40f);
    if (is_carnivore) {
        set_in(sim::InputPort::PreyInReach, 3, 1.55f);
        // Sated carnivores (high Energy) pause hunting instead of surplus-killing;
        // below ~72% charge hunger restores PreyInReach -> Attack (evolvable via mutation).
        set_in(sim::InputPort::Energy, 3, -1.45f);
    }
    // Ch 4 (anti): ContactL/R -> turn away from the bump (w = -1.30).
    set_in(sim::InputPort::ContactL, 4, -1.35f);
    set_out(sim::OutputPort::Turn, 4, 1.35f);
    // Ch 5 (anti): optical salience steers the animal. Leave herbivore motion unseeded so it can
    // evolve either sign of response without first reversing an approach edge. Carnivores also wire
    // touch/salience to Attack; herbivores keep Attack receptive on ch 3 (so predation can evolve)
    // without biting mates/offspring.
    set_out(sim::OutputPort::Turn, 5, 1.35f);
    constexpr std::size_t kChangeLeft = sim::kRawOpticalInputStart + 8;
    for (std::size_t port = sim::kRawOpticalInputStart;
         port < sim::kRawOpticalInputStart + sim::kRawOpticalInputNames.size(); port += 2) {
        if (is_carnivore || port != kChangeLeft) set_in(static_cast<sim::InputPort>(port), 5, 0.62f);
        if (is_carnivore) set_in(static_cast<sim::InputPort>(port), 3, 0.65f);
    }
    if (is_carnivore) set_in(sim::InputPort::PreyInReach, 3, 1.55f);
    // Ch 6, 7 (anti): free receptive Turn channels with no input, so a new cue (a scent) wires onto
    // steering with one mutation without colliding with vision.
    set_out(sim::OutputPort::Turn, 6, 1.30f);
    set_out(sim::OutputPort::Turn, 7, 1.25f);
    // Seeded-scent control only (false in Tier 2).
    if (seed_scent_signal1) {
        set_in(sim::InputPort::ScentAirSignal1L, 6, 1.20f);
    }

    // Small sub-threshold neutral noise on interoceptive channels only (never external cues!)
    for (std::size_t p = 0; p <= 5; ++p) {
        for (std::size_t c = 0; c < dim / 2; ++c) {
            b.in_tx[p * dim + c] += static_cast<float>(rng.normal(0.0, 0.14));
        }
    }

    // Bilateral hidden pairs with multi-timescale tau spectrum [0.12s .. 6.0s]
    constexpr std::array<float, 6> kInitTaus{0.12f, 0.25f, 0.60f, 1.50f, 3.20f, 6.00f};
    for (std::size_t k = 0; k < b.hidden_pairs; ++k) {
        for (std::size_t c = 0; c < dim; ++c) {
            b.hid_tx[k * dim + c] = static_cast<float>(rng.normal(0.0, 0.20));
            b.hid_rx[k * dim + c] = static_cast<float>(rng.normal(0.0, 0.20));
        }
        b.hid_bias[k] = static_cast<float>(rng.normal(0.0, 0.05));
        b.hid_tau[k] = kInitTaus[k % kInitTaus.size()];
    }

    // Output biases: gentle forward cruise (~0.42 throttle), strictly 0.0 on Turn, slight negative on actions
    b.out_bias[static_cast<std::size_t>(sim::OutputPort::Thrust)] = -0.15f + static_cast<float>(rng.normal(0.0, 0.04));
    b.out_bias[static_cast<std::size_t>(sim::OutputPort::Turn)] = 0.0f;
    b.out_bias[static_cast<std::size_t>(sim::OutputPort::Brake)] = -0.60f + static_cast<float>(rng.normal(0.0, 0.04));
    b.out_bias[static_cast<std::size_t>(sim::OutputPort::Eat)] = -0.25f + static_cast<float>(rng.normal(0.0, 0.04));
    b.out_bias[static_cast<std::size_t>(sim::OutputPort::Attack)] =
        (is_carnivore ? -0.55f : -0.75f) + static_cast<float>(rng.normal(0.0, 0.04));
    b.out_bias[static_cast<std::size_t>(sim::OutputPort::Courtship)] = -0.35f + static_cast<float>(rng.normal(0.0, 0.04));
    b.out_bias[static_cast<std::size_t>(sim::OutputPort::Signal1)] = -0.50f + static_cast<float>(rng.normal(0.0, 0.04));
    b.out_bias[static_cast<std::size_t>(sim::OutputPort::Signal2)] = -0.50f + static_cast<float>(rng.normal(0.0, 0.04));
    std::fill(b.out_tau.begin(), b.out_tau.end(), 0.10f);

    // Slow internal drives: hunger, thirst, valence (intake - pain), pain
    b.mod_bias = {-0.60f, -0.60f, 0.0f, -0.10f};
    b.mod_tau = {1.2f, 1.2f, 0.8f, 2.5f};

    std::fill(b.ch_base.begin(), b.ch_base.end(), 1.0f);
    std::fill(b.ch_u.begin(), b.ch_u.end(), 0.0f);
    std::fill(b.ch_eta.begin(), b.ch_eta.end(), 0.0f);
    std::fill(b.ch_lmod.begin(), b.ch_lmod.end(), 2U);
    std::fill(b.ch_lam.begin(), b.ch_lam.end(), 0.18f);
    std::fill(b.ch_tau_e.begin(), b.ch_tau_e.end(), 2.0f);

    EnforceAffinitySymmetry(b);
    return b;
}

evolution::genome::AffinityBrainT CrossoverAffinityBrain(
    const evolution::genome::AffinityBrainT& a,
    const evolution::genome::AffinityBrainT& b,
    Pcg32& rng) {
    evolution::genome::AffinityBrainT c = a;
    EnsureSizes(c);
    evolution::genome::AffinityBrainT b_norm = b;
    EnsureSizes(b_norm);

    const std::size_t dim = c.affinity_dim;
    // Per-canonical-input-port recombination (left port determines both L and R via symmetry!)
    for (std::size_t i = 0; i < c.input_count && i < sim::kInputMirror.size(); ++i) {
        if (sim::kInputMirror[i].mate < i) continue;  // skip right mate; synced below
        if (rng.next_unit() < 0.5 && (i + 1) * dim <= b_norm.in_tx.size()) {
            for (std::size_t d = 0; d < dim; ++d) c.in_tx[i * dim + d] = b_norm.in_tx[i * dim + d];
        }
    }
    // Pair-aligned hidden neuron recombination
    for (std::size_t k = 0; k < c.hidden_pairs && k < b_norm.hidden_pairs; ++k) {
        if (rng.next_unit() < 0.5) {
            for (std::size_t d = 0; d < dim; ++d) {
                c.hid_tx[k * dim + d] = b_norm.hid_tx[k * dim + d];
                c.hid_rx[k * dim + d] = b_norm.hid_rx[k * dim + d];
            }
            c.hid_bias[k] = b_norm.hid_bias[k];
            c.hid_tau[k] = b_norm.hid_tau[k];
        }
    }
    // Output neuron recombination
    for (std::size_t o = 0; o < c.output_count && o < b_norm.output_count; ++o) {
        if (rng.next_unit() < 0.5) {
            for (std::size_t d = 0; d < dim; ++d) c.out_rx[o * dim + d] = b_norm.out_rx[o * dim + d];
            c.out_bias[o] = b_norm.out_bias[o];
            c.out_tau[o] = b_norm.out_tau[o];
        }
    }
    for (std::size_t m = 0; m < kAffinityModCount; ++m) {
        if (rng.next_unit() < 0.5) {
            c.mod_bias[m] = b_norm.mod_bias[m];
            c.mod_tau[m] = b_norm.mod_tau[m];
        }
    }
    // Channel-coherent recombination
    for (std::size_t ch = 0; ch < dim && ch < b_norm.affinity_dim; ++ch) {
        if (rng.next_unit() < 0.5) {
            c.ch_base[ch] = b_norm.ch_base[ch];
            for (std::size_t m = 0; m < kAffinityModCount; ++m) {
                c.ch_u[ch * kAffinityModCount + m] = b_norm.ch_u[ch * kAffinityModCount + m];
            }
            c.ch_eta[ch] = b_norm.ch_eta[ch];
            c.ch_lmod[ch] = b_norm.ch_lmod[ch];
            c.ch_lam[ch] = b_norm.ch_lam[ch];
            c.ch_tau_e[ch] = b_norm.ch_tau_e[ch];
        }
    }
    // Each curl block is one gene: swapping it whole keeps J skew.
    if (rng.next_unit() < 0.5) c.curl_sym = b_norm.curl_sym;
    if (rng.next_unit() < 0.5) c.curl_anti = b_norm.curl_anti;
    c.theta = rng.next_unit() < 0.5 ? a.theta : b.theta;
    EnforceAffinitySymmetry(c);
    return c;
}

void MutateAffinityBrain(evolution::genome::AffinityBrainT& b,
                         double rate_scale,
                         double sigma_scale,
                         Pcg32& rng,
                         bool curl_enabled) noexcept {
    EnsureSizes(b);
    const std::size_t dim = b.affinity_dim;
    const double rs = std::clamp(rate_scale, 0.1, 4.0);
    const double ss = std::clamp(sigma_scale, 0.1, 4.0);
    // Controlled sparse-equivalent perturbation rate across the contract inputs (fast unwired discovery, high SNR)
    const double p_in = std::clamp(0.14 * rs, 0.005, 0.5);
    const double p_hid = std::clamp(0.14 * rs, 0.01, 0.6);
    const double p_out = std::clamp(0.14 * rs, 0.01, 0.6);
    const double sig = 0.35 * ss;

    for (std::size_t i = 0; i < b.input_count && i < sim::kInputMirror.size(); ++i) {
        const auto m = sim::kInputMirror[i];
        if (m.mate < i) continue;  // right mate mirrored below
        const std::size_t c_lo = (m.mate == i && m.sign < 0.0f) ? dim / 2 : 0;
        const std::size_t c_hi = (m.mate == i && m.sign > 0.0f) ? dim / 2 : dim;
        for (std::size_t c = c_lo; c < c_hi; ++c) {
            if (rng.next_unit() < p_in) {
                b.in_tx[i * dim + c] = ClampAffinity(b.in_tx[i * dim + c] + static_cast<float>(rng.normal(0.0, sig)));
            }
        }
    }
    for (std::size_t k = 0; k < b.hidden_pairs; ++k) {
        for (std::size_t c = 0; c < dim; ++c) {
            if (rng.next_unit() < p_hid) {
                b.hid_tx[k * dim + c] = ClampAffinity(b.hid_tx[k * dim + c] + static_cast<float>(rng.normal(0.0, sig)));
            }
            if (rng.next_unit() < p_hid) {
                b.hid_rx[k * dim + c] = ClampAffinity(b.hid_rx[k * dim + c] + static_cast<float>(rng.normal(0.0, sig)));
            }
        }
        if (rng.next_unit() < 0.15 * rs) {
            b.hid_bias[k] = std::clamp(b.hid_bias[k] + static_cast<float>(rng.normal(0.0, 0.15 * ss)), -3.0f, 3.0f);
        }
        if (rng.next_unit() < 0.10 * rs) {
            b.hid_tau[k] = std::clamp(b.hid_tau[k] * static_cast<float>(std::exp(rng.normal(0.0, 0.22 * ss))), 0.04f, 10.0f);
        }
    }
    for (std::size_t o = 0; o < b.output_count && o < sim::kOutputMirror.size(); ++o) {
        const auto m = sim::kOutputMirror[o];
        const std::size_t c_lo = (m.sign < 0.0f) ? dim / 2 : 0;
        const std::size_t c_hi = (m.sign > 0.0f) ? dim / 2 : dim;
        for (std::size_t c = c_lo; c < c_hi; ++c) {
            if (rng.next_unit() < p_out) {
                b.out_rx[o * dim + c] = ClampAffinity(b.out_rx[o * dim + c] + static_cast<float>(rng.normal(0.0, sig)));
            }
        }
        if (m.sign > 0.0f && rng.next_unit() < 0.15 * rs) {
            b.out_bias[o] = std::clamp(b.out_bias[o] + static_cast<float>(rng.normal(0.0, 0.15 * ss)), -3.0f, 3.0f);
        }
        if (rng.next_unit() < 0.10 * rs) {
            b.out_tau[o] = std::clamp(b.out_tau[o] * static_cast<float>(std::exp(rng.normal(0.0, 0.20 * ss))), 0.04f, 1.5f);
        }
    }
    for (std::size_t m = 0; m < kAffinityModCount; ++m) {
        if (rng.next_unit() < 0.12 * rs) {
            b.mod_bias[m] = std::clamp(b.mod_bias[m] + static_cast<float>(rng.normal(0.0, 0.12 * ss)), -3.0f, 3.0f);
        }
        if (rng.next_unit() < 0.08 * rs) {
            b.mod_tau[m] = std::clamp(b.mod_tau[m] * static_cast<float>(std::exp(rng.normal(0.0, 0.20 * ss))), 0.3f, 15.0f);
        }
    }
    for (std::size_t ch = 0; ch < dim; ++ch) {
        if (rng.next_unit() < 0.08 * rs) {
            b.ch_base[ch] = std::clamp(b.ch_base[ch] + static_cast<float>(rng.normal(0.0, 0.18 * ss)), -1.0f, 1.5f);
        }
        for (std::size_t m = 0; m < kAffinityModCount; ++m) {
            float& u = b.ch_u[ch * kAffinityModCount + m];
            if (std::abs(u) < 1e-6f) {
                if (rng.next_unit() < 0.04 * rs) {
                    u = std::clamp(static_cast<float>(rng.normal(0.0, 0.70 * ss)), -2.5f, 2.5f);
                }
            } else {
                const double r = rng.next_unit();
                if (r < 0.05 * rs) {
                    u = 0.0f;
                } else if (r < 0.25 * rs) {
                    u = std::clamp(u + static_cast<float>(rng.normal(0.0, 0.30 * ss)), -2.5f, 2.5f);
                }
            }
        }
        // Opt-in per-channel 3-factor plasticity
        float& eta = b.ch_eta[ch];
        if (std::abs(eta) < 1e-6f) {
            if (rng.next_unit() < 0.04 * rs) {
                eta = std::clamp(static_cast<float>(rng.normal(0.0, 0.90 * ss)), -3.0f, 3.0f);
                b.ch_lmod[ch] = (rng.next_unit() < 0.70) ? 2U : static_cast<std::uint8_t>(rng.next_u32() % kAffinityModCount);
                b.ch_lam[ch] = std::clamp(0.18f * static_cast<float>(std::exp(rng.normal(0.0, 0.30))), 0.03f, 0.8f);
            }
        } else {
            const double r = rng.next_unit();
            if (r < 0.06 * rs) {
                eta = 0.0f;
            } else if (r < 0.28 * rs) {
                eta = std::clamp(eta + static_cast<float>(rng.normal(0.0, 0.30 * ss)), -3.0f, 3.0f);
            }
            if (rng.next_unit() < 0.06 * rs) {
                b.ch_lmod[ch] = static_cast<std::uint8_t>(rng.next_u32() % kAffinityModCount);
            }
            if (rng.next_unit() < 0.10 * rs) {
                b.ch_lam[ch] = std::clamp(b.ch_lam[ch] * static_cast<float>(std::exp(rng.normal(0.0, 0.22 * ss))), 0.03f, 0.8f);
            }
            if (rng.next_unit() < 0.08 * rs) {
                b.ch_tau_e[ch] = std::clamp(b.ch_tau_e[ch] * static_cast<float>(std::exp(rng.normal(0.0, 0.22 * ss))), 0.3f, 8.0f);
            }
        }
    }
    if (rng.next_unit() < 0.06 * rs) {
        b.theta = std::clamp(b.theta + static_cast<float>(rng.normal(0.0, 0.025 * ss)), 0.35f, 1.40f);
    }
    // Curl genes start at 0 (A = I) and move only by mutation; they decay like the ligand genes
    // below, so an unselected curl stays near 0 instead of random-walking.
    const double p_curl = std::clamp(0.14 * rs, 0.01, 0.6);
    for (auto* block : {&b.curl_sym, &b.curl_anti}) {
        for (float& w : *block) {
            if (rng.next_unit() < p_curl) {
                w = std::clamp(SafeFloat(w) + static_cast<float>(rng.normal(0.0, 0.25 * ss)), -kCurlMax, kCurlMax);
            }
            if (!curl_enabled) w = 0.0f;
        }
    }

    // Loss of function: each generation every ligand gene (in_tx, hid_tx) and interneuron receptor
    // gene (hid_rx) decays by lambda toward 0 (L1 soft threshold). Without it an unselected gene
    // random-walks (variance +p*sig^2 = 0.017 per generation) and unused ports wire up by drift: a
    // selection-free model reproduces the measured 9 -> 606 edges in ~26 generations. At lambda = 0.04
    // an unselected gene settles to a Laplace of scale p*sig^2 / (2*lambda) = 0.21 with a mass at
    // exactly 0, and the model holds ~140 edges at 26 generations. The motor receptor fields (out_rx)
    // are exempt: decaying them erodes the founder's free Turn channels (1.30 -> 0.59 by generation
    // 26), the substrate a new cue wires onto; with out_rx decayed too, Tier 2 min_side fell to 0.73.
    const float lambda = static_cast<float>(0.04 * rs * ss);
    auto decay = [lambda](std::vector<float>& genes) {
        for (float& g : genes) {
            g = std::copysign(std::max(0.0f, std::abs(g) - lambda), g);
        }
    };
    decay(b.in_tx);
    decay(b.hid_tx);
    decay(b.hid_rx);
    decay(b.curl_sym);
    decay(b.curl_anti);
    EnforceAffinitySymmetry(b);
}

double AffinityBrainDistance(const evolution::genome::AffinityBrain& a,
                             const evolution::genome::AffinityBrain& b) noexcept {
    // L1 over the expressed genes only, pooled across the wiring, modulation and curl genes: a gene
    // is expressed where either genome carries it above kExpressed, the scale of the developmental
    // threshold theta (0.52). Founder interneuron genes are N(0, 0.2) noise that develops no edges,
    // so a lower cut counts that noise as expressed. Plus a support-mismatch fraction (a gene
    // carried by one genome only). A neutral drift model of the founder prior and this mutation
    // operator gives: two founders 0.14, herbivore vs carnivore founder 0.53, lineages split 10
    // generations 0.84, independent lineages after 20 generations 0.97. The previous mean over all
    // 336+ genes was diluted by the unexpressed zeros.
    constexpr double kExpressed = 0.5;
    constexpr double kMismatchWeight = 0.2;
    double l1 = 0.0;
    std::size_t expressed = 0;
    std::size_t mismatched = 0;
    const auto accumulate = [&](const flatbuffers::Vector<float>* va, const flatbuffers::Vector<float>* vb) {
        const std::size_t na = va != nullptr ? va->size() : 0;
        const std::size_t nb = vb != nullptr ? vb->size() : 0;
        for (std::size_t i = 0; i < std::max(na, nb); ++i) {
            const double x = i < na ? static_cast<double>(SafeFloat((*va)[i])) : 0.0;
            const double y = i < nb ? static_cast<double>(SafeFloat((*vb)[i])) : 0.0;
            const bool ex = std::abs(x) > kExpressed;
            const bool ey = std::abs(y) > kExpressed;
            if (!ex && !ey) continue;
            ++expressed;
            mismatched += ex != ey ? 1U : 0U;
            l1 += std::abs(x - y);
        }
    };
    accumulate(a.in_tx(), b.in_tx());
    accumulate(a.hid_tx(), b.hid_tx());
    accumulate(a.hid_rx(), b.hid_rx());
    accumulate(a.out_rx(), b.out_rx());
    accumulate(a.ch_u(), b.ch_u());
    accumulate(a.ch_eta(), b.ch_eta());
    accumulate(a.curl_sym(), b.curl_sym());
    accumulate(a.curl_anti(), b.curl_anti());
    if (expressed == 0) return 0.0;
    const double n = static_cast<double>(expressed);
    return l1 / n + kMismatchWeight * static_cast<double>(mismatched) / n;
}

double AffinityBehavioralDistance(const AffinityBehavioralSignature& a,
                                  const AffinityBehavioralSignature& b) noexcept {
    std::uint32_t l1 = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        l1 += static_cast<std::uint32_t>(std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
    }
    return static_cast<double>(l1) / (static_cast<double>(a.size()) * 255.0);
}

double AffinityBehavioralDistance(const CompiledAffinityBrain& a, const CompiledAffinityBrain& b) noexcept {
    return AffinityBehavioralDistance(a.behavioral_signature, b.behavioral_signature);
}

// Stats come from the stored genes: under EVOL_BRAIN_CURL=0 mutation holds curl at 0, so they
// match the compiled brain for every genome bred in the run.
AffinityBrainStats ComputeAffinityBrainStats(const evolution::genome::AffinityBrain* brain) noexcept {
    if (brain == nullptr) return {};
    return CompileFromView(ViewFrom(*brain), true).stats;
}

AffinityBrainStats ComputeAffinityBrainStats(const evolution::genome::AffinityBrainT* brain) noexcept {
    if (brain == nullptr) return {};
    return CompileFromView(ViewFrom(*brain), true).stats;
}

CompiledAffinityBrain CompileAffinityBrain(const evolution::genome::AffinityBrain& brain, bool curl_enabled) {
    return CompileWithSignature(ViewFrom(brain), curl_enabled);
}

CompiledAffinityBrain CompileAffinityBrain(const evolution::genome::AffinityBrainT& brain, bool curl_enabled) {
    return CompileWithSignature(ViewFrom(brain), curl_enabled);
}

std::array<float, 8> AffinityChannelGains(const CompiledAffinityBrain& c, const AffinityBrainState& s) noexcept {
    std::array<float, 8> g{};
    for (std::size_t ch = 0; ch < c.affinity_dim; ++ch) {
        float val = c.ch_base[ch];
        if (c.has_mod_u) {
            const std::size_t base_u = ch * kAffinityModCount;
            val += c.ch_u[base_u + 0] * s.mod[0] +
                   c.ch_u[base_u + 1] * s.mod[1] +
                   c.ch_u[base_u + 2] * s.mod[2] +
                   c.ch_u[base_u + 3] * s.mod[3];
        }
        if ((c.plastic_channel_mask & (1U << ch)) != 0) {
            val += s.v[ch];
        }
        g[ch] = std::clamp(val, kGainMin, kGainMax);
    }
    return g;
}

void StepAffinityBrain(const CompiledAffinityBrain& c,
                       AffinityBrainState& s,
                       std::span<const float, sim::kBilateralInputCount> inputs,
                       float dt,
                       std::span<float, sim::kBilateralOutputCount> outputs_out,
                       bool mirror_paired_sums) noexcept {
    const std::size_t n_in = c.input_count;
    const std::size_t n_hid = c.hidden_count;
    const std::size_t n_out = c.output_count;
    const std::size_t n_non_in = std::min<std::size_t>(c.non_input_count(), AffinityBrainState::kMaxNonInput);
    const std::size_t dim = c.affinity_dim;

    // 1. Per-channel multiplicative gain g_c(t) = clip(base + U @ mod + v, -2, 2)
    const std::array<float, 8> g = AffinityChannelGains(c, s);

    const bool paired_sums = mirror_paired_sums;
    const auto mirror_source = [&](std::size_t source) -> std::size_t {
        if (source < n_in) return sim::kInputMirror[source].mate;
        if (source < n_in + n_hid) return n_in + ((source - n_in) ^ 1U);
        return source;
    };

    // 2. Synchronous CSR pass (read old state, write new state -> zero order bias, exact symmetry)
    std::array<float, AffinityBrainState::kMaxNonInput> next_x{};
    for (std::size_t j = 0; j < n_non_in; ++j) {
        float drive = c.biases[j];
        const std::uint32_t begin = c.row_ptr[j];
        const std::uint32_t end = c.row_ptr[j + 1];
        const auto product = [&](const CompiledAffinityEdge& edge) {
            const float pre = (edge.src < n_in) ? inputs[edge.src] : s.x[edge.src - n_in];
            return pre * (edge.w0 * g[edge.channel]);
        };
        if (paired_sums) {
            // Adjacent mirrored sources are one summand. Reflection may permute the
            // two products, but never changes the order of the source pairs.
            for (std::uint32_t i = begin; i < end;) {
                const auto& edge = c.edges[i++];
                const float first = product(edge);
                if (i < end && c.edges[i].src == mirror_source(edge.src)) {
                    const volatile float second = product(c.edges[i++]);
                    const volatile float pair = first + second;
                    drive += pair;
                } else {
                    drive += first;
                }
            }
        } else {
            for (std::uint32_t i = begin; i < end; ++i) drive += product(c.edges[i]);
        }
        const float target = sim::DeterministicTanh(drive);
        const float alpha = sim::DeterministicOneMinusExpNeg(dt / c.taus[j]);
        next_x[j] = s.x[j] + alpha * (target - s.x[j]);
    }
    for (std::size_t j = 0; j < n_non_in; ++j) {
        s.x[j] = next_x[j];
    }

    // 3. Slow midline internal drives (hunger, thirst, bipolar valence = intake - pain, pain)
    const float hunger = 1.0f - std::clamp(inputs[static_cast<std::size_t>(sim::InputPort::Energy)], 0.0f, 1.0f);
    const float thirst = 1.0f - std::clamp(inputs[static_cast<std::size_t>(sim::InputPort::Hydration)], 0.0f, 1.0f);
    const float pain = std::clamp(inputs[static_cast<std::size_t>(sim::InputPort::PainTrace)], 0.0f, 1.0f);
    const float intake = std::clamp(inputs[static_cast<std::size_t>(sim::InputPort::IntakeTrace)], 0.0f, 1.0f);
    const std::array<float, kAffinityModCount> m_raw{
        c.mod_bias[0] + 1.8f * hunger,
        c.mod_bias[1] + 1.8f * thirst,
        c.mod_bias[2] + 2.2f * (intake - pain),
        c.mod_bias[3] + 1.8f * pain,
    };
    for (std::size_t m = 0; m < kAffinityModCount; ++m) {
        const float m_tgt = sim::DeterministicTanh(m_raw[m]);
        const float m_alpha = sim::DeterministicOneMinusExpNeg(dt / c.mod_tau[m]);
        s.mod[m] = s.mod[m] + m_alpha * (m_tgt - s.mod[m]);
    }

    // 4. Opt-in per-channel 3-factor associative plasticity (exact exp-Euler, O(dt))
    if (c.plastic_channel_mask != 0) {
        for (std::size_t ch = 0; ch < dim; ++ch) {
            if ((c.plastic_channel_mask & (1U << ch)) == 0) continue;
            float p_raw = 0.0f;
            for (std::size_t i = 0; i < n_in; ++i) {
                const float axi = std::abs(inputs[i]);
                const auto mirror = paired_sums ? mirror_source(i) : i;
                if (mirror > i) {
                    const volatile float first = axi * c.in_abs_tx[i * dim + ch];
                    const volatile float second = std::abs(inputs[mirror]) * c.in_abs_tx[mirror * dim + ch];
                    p_raw += first + second;
                    i = mirror;
                } else if (axi > 0.0f) {
                    p_raw += axi * c.in_abs_tx[i * dim + ch];
                }
            }
            const float p_c = sim::DeterministicTanh(p_raw);
            const float ae = sim::DeterministicOneMinusExpNeg(dt / c.ch_tau_e[ch]);
            s.elig[ch] = s.elig[ch] + ae * (p_c - s.elig[ch]);
            const float m_val = s.mod[c.ch_lmod[ch]];
            const float h = m_val * s.elig[ch];
            const float lam = c.ch_lam[ch];
            const float dec = sim::DeterministicExpNeg(lam * dt);
            const float v_new = dec * s.v[ch] + (c.ch_eta[ch] * h / lam) * (1.0f - dec);
            s.v[ch] = std::clamp(v_new, -kVMax, kVMax);
        }
    }

    // 5. Write 8 outputs
    std::fill(outputs_out.begin(), outputs_out.end(), 0.0f);
    for (std::size_t o = 0; o < n_out && (n_hid + o) < n_non_in; ++o) {
        outputs_out[o] = s.x[n_hid + o];
    }
}

}  // namespace evolution::genetics
