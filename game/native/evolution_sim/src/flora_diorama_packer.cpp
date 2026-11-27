#include "evolution/godot_extension/flora_diorama_packer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <tuple>

namespace evolution::godot_extension {

namespace {

enum Form : int { kFern, kGrass, kReed, kBramble, kBroadleaf, kConifer, kForms };

// FloraDioramaRenderer.gd constants. Vector2 constants are float32 in Godot.
constexpr double kHerbHeight = 0.25;
constexpr float kReedHeight[2] = {0.55F, 0.85F};
constexpr float kFernSpread[2] = {0.3F, 0.6F};
constexpr float kTreeHeight[2] = {1.6F, 2.6F};
constexpr float kConiferSpread[2] = {0.2F, 0.45F};
constexpr float kFernDissection[2] = {0.3F, 0.55F};
constexpr float kBladeAspect[2] = {4.0F, 8.0F};
constexpr float kReedAspect[2] = {18.0F, 24.0F};
constexpr float kCoppiceHeight[2] = {5.0F, 7.0F};
constexpr float kConiferLma[2] = {0.4F, 0.65F};
constexpr double kBlendMin = 0.12;
constexpr float kJitter[2] = {0.14F, 0.3F};
constexpr double kTau = 6.283185307179586;

// Godot's MAX/MIN/CLAMP, smoothstep and fposmod, operand order included.
double maxf(double a, double b) noexcept { return a > b ? a : b; }
float min32(float a, float b) noexcept { return a < b ? a : b; }
float max32(float a, float b) noexcept { return a > b ? a : b; }
double smoothstep(const float (&edge)[2], double x) noexcept {
    const double from = edge[0], to = edge[1];
    double s = (x - from) / (to - from);
    s = s < 0.0 ? 0.0 : (s > 1.0 ? 1.0 : s);
    return s * s * (3.0 - 2.0 * s);
}
double fposmod(double x, double y) noexcept {
    double value = std::fmod(x, y);
    if ((value < 0 && y > 0) || (value > 0 && y < 0)) value += y;
    return value + 0.0;
}

using Weights = std::array<float, kForms>;

void groundcover(Weights& w, double fern, double reed) noexcept {
    w[kFern] = static_cast<float>(fern);
    w[kReed] = static_cast<float>(reed);
    w[kGrass] = static_cast<float>(1.0 - fern - reed);
}

void woody(Weights& w, double tree, double conifer) noexcept {
    w[kConifer] = static_cast<float>(conifer);
    w[kBroadleaf] = static_cast<float>(tree - conifer);
    w[kBramble] = static_cast<float>(1.0 - tree);
}

/// form_weights(): six-texel PlantMorphology rows.
Weights weights_v2(const float* r) noexcept {
    Weights w{};
    const double height = r[0];
    const double spread = r[11] / maxf(height, 0.05);
    if (r[8] <= 0.0 || height < kHerbHeight) {
        const double fern = smoothstep(kFernSpread, spread);
        groundcover(w, fern, (1.0 - fern) * smoothstep(kReedHeight, height));
        return w;
    }
    const double tree = smoothstep(kTreeHeight, height);
    woody(w, tree, tree * (1.0 - smoothstep(kConiferSpread, spread)));
    return w;
}

/// _form_weights_v3(): eleven-texel PlantMorphologyV3 rows.
Weights weights_v3(const float* r) noexcept {
    Weights w{};
    const double height = r[0];
    const double stems = r[4];
    if (stems < 0.5) {
        const double fern = maxf(smoothstep(kFernDissection, r[9]), 1.0 - smoothstep(kBladeAspect, r[10]));
        groundcover(w, fern, (1.0 - fern) * smoothstep(kReedAspect, r[10]));
        return w;
    }
    const double tree = smoothstep(stems < 1.5 ? kTreeHeight : kCoppiceHeight, height);
    woody(w, tree, tree * smoothstep(kConiferLma, (r[8] - 40.0) / 200.0));
    return w;
}

std::int32_t classify(const Weights& w) noexcept {
    int first = 0;
    for (int form = 1; form < kForms; ++form) {
        if (w[form] > w[first]) first = form;
    }
    int second = first != 0 ? 0 : 1;
    for (int form = 0; form < kForms; ++form) {
        if (form != first && w[form] > w[second]) second = form;
    }
    int share = 16;
    if (w[second] >= kBlendMin) {
        const double a = w[first], b = w[second];
        share = std::clamp(static_cast<int>(std::round(16.0 * a / (a + b))), 8, 16);
    }
    return first | (second << 4) | (share << 8);
}

}  // namespace

FloraTraitChange flora_trait_change(const FloraTraitRows& previous, const FloraTraitRows& next) {
    if (next.ids.size() != previous.ids.size() ||
        (!next.ids.empty() && std::memcmp(next.ids.data(), previous.ids.data(), next.ids.size_bytes()) != 0)) {
        return FloraTraitChange::membership;
    }
    if (next.texels.size() != previous.texels.size() ||
        (!next.texels.empty() && std::memcmp(next.texels.data(), previous.texels.data(), next.texels.size_bytes()) != 0)) {
        return FloraTraitChange::traits;
    }
    return FloraTraitChange::none;
}

void write_flora_trait_pages(const FloraTraitRows& previous, const FloraTraitRows& next,
                             std::size_t row_bytes, std::size_t capacity, FloraTraitChange change,
                             std::uint8_t* prev_bytes, std::uint8_t* curr_bytes) {
    const std::size_t data_bytes = next.texels.size_bytes();
    const std::size_t padding = capacity * row_bytes - data_bytes;
    std::memcpy(curr_bytes, next.texels.data(), data_bytes);
    std::memset(curr_bytes + data_bytes, 0, padding);
    std::memset(prev_bytes + data_bytes, 0, padding);
    if (previous.ids.empty() || change == FloraTraitChange::traits) {
        const auto& source = previous.ids.empty() ? next.texels : previous.texels;
        std::memcpy(prev_bytes, source.data(), data_bytes);
        return;
    }

    // Seats are ordered by (z, x). Survivors carry their last row. A newborn, including a
    // replacement at the same seat, starts from its own current row.
    const auto* old_data = reinterpret_cast<const std::uint8_t*>(previous.texels.data());
    std::size_t row = 0;
    std::size_t old = 0;
    while (row < next.ids.size() && old < previous.ids.size()) {
        if (next.ids[row] == previous.ids[old]) {
            const std::size_t start_row = row;
            const std::size_t start_old = old;
            do {
                ++row;
                ++old;
            } while (row < next.ids.size() && old < previous.ids.size() && next.ids[row] == previous.ids[old]);
            std::memcpy(prev_bytes + start_row * row_bytes, old_data + start_old * row_bytes,
                        (row - start_row) * row_bytes);
            continue;
        }
        const float old_z = previous.positions[3 * old + 2];
        const float old_x = previous.positions[3 * old];
        const float z = next.positions[3 * row + 2];
        const float x = next.positions[3 * row];
        if (old_z < z || (old_z == z && old_x < x)) {
            ++old;
            continue;
        }
        if (old_z == z && old_x == x) ++old;
        std::memcpy(prev_bytes + row * row_bytes, curr_bytes + row * row_bytes, row_bytes);
        ++row;
    }
    const std::size_t offset = row * row_bytes;
    std::memcpy(prev_bytes + offset, curr_bytes + offset, data_bytes - offset);
}

bool pack_flora_diorama(const float* positions, std::size_t row_count, const float* rows, std::size_t row_floats_total,
                        int texel_width, double cell_metres, double tile_metres, int row_slots,
                        FloraDioramaPack& out, std::span<const std::int32_t> previous_choices) {
    out.choices.clear();
    out.keys.clear();
    out.offsets.assign(1, 0);
    out.buffer.clear();
    out.aabbs.clear();
    out.emissions.clear();
    out.seats.clear();
    const bool v3 = texel_width == 11;
    const std::size_t row_floats = 4 * static_cast<std::size_t>(texel_width);
    if ((texel_width != 6 && !v3) || row_slots <= 0 || !(tile_metres > 0.0) || row_floats_total < row_count * row_floats) {
        return false;
    }
    if (row_count == 0) return true;

    out.choices.resize(row_count);
    for (std::size_t row = 0; row < row_count; ++row) {
        const float* r = rows + row * row_floats;
        out.choices[row] = classify(v3 ? weights_v3(r) : weights_v2(r));
    }
    if (previous_choices.size() == row_count &&
        std::memcmp(previous_choices.data(), out.choices.data(), previous_choices.size_bytes()) == 0) {
        return true;
    }

    out.seats.resize(row_count);
    out.emissions.reserve(2 * row_count);
    std::int32_t min_x = std::numeric_limits<std::int32_t>::max(), min_z = min_x;
    std::int32_t max_x = std::numeric_limits<std::int32_t>::min(), max_z = max_x;
    for (std::size_t row = 0; row < row_count; ++row) {
        const float* r = rows + row * row_floats;
        const std::int32_t choice = out.choices[row];
        // seat_hash() and seat_of(): an R2 sequence of the seat position, stored as float32.
        const double x = positions[3 * row], z = positions[3 * row + 2];
        const float turn = static_cast<float>(fposmod(x * 0.7548777 + z * 0.5698403, 1.0));
        const float hy = static_cast<float>(fposmod(x * 0.5698403 + z * 0.4301597 + 0.31, 1.0));
        const float hz = static_cast<float>(fposmod(x * 0.3247179 + z * 0.8191725 + 0.67, 1.0));
        float sx = static_cast<float>(x + (hy - 0.5) * 2.0 * kJitter[0] * cell_metres);
        float sy = positions[3 * row + 1];
        float sz = static_cast<float>(z + (hz - 0.5) * 2.0 * kJitter[1] * cell_metres);
        if (v3) {
            sx = sx + r[42];
            sy = sy + 0.0F;
            sz = sz + r[43];
        }
        out.seats[row] = {sx, sy, sz, turn, static_cast<float>(std::cos(turn * kTau)),
                          static_cast<float>(std::sin(turn * kTau))};
        const auto tx = static_cast<std::int32_t>(std::floor(sx / tile_metres));
        const auto tz = static_cast<std::int32_t>(std::floor(sz / tile_metres));
        min_x = std::min(min_x, tx);
        max_x = std::max(max_x, tx);
        min_z = std::min(min_z, tz);
        max_z = std::max(max_z, tz);
        const float share = static_cast<float>(static_cast<double>(choice >> 8) / 16.0);
        const auto index = static_cast<std::int32_t>(row);
        out.emissions.push_back({index, choice & 15, tx, tz, 0.0F, share});
        if (choice >> 8 < 16) out.emissions.push_back({index, (choice >> 4) & 15, tx, tz, share, 1.0F});
    }

    // Stable bucket order by (form, tile x, tile z): instances keep row order within a tile.
    const std::size_t count = out.emissions.size();
    const auto nx = static_cast<std::int64_t>(max_x) - min_x + 1, nz = static_cast<std::int64_t>(max_z) - min_z + 1;
    const std::int64_t bins = kForms * nx * nz;
    out.order.resize(count);
    const auto bin_of = [&](const FloraDioramaPack::Emission& e) {
        return static_cast<std::size_t>((e.form * nx + (e.tx - min_x)) * nz + (e.tz - min_z));
    };
    if (bins <= static_cast<std::int64_t>(std::max<std::size_t>(4096, 4 * count))) {
        out.bins.assign(static_cast<std::size_t>(bins) + 1, 0);
        for (const auto& e : out.emissions) ++out.bins[bin_of(e) + 1];
        for (std::size_t b = 1; b < out.bins.size(); ++b) out.bins[b] += out.bins[b - 1];
        for (std::size_t i = 0; i < count; ++i) out.order[out.bins[bin_of(out.emissions[i])]++] = static_cast<std::uint32_t>(i);
    } else {
        for (std::size_t i = 0; i < count; ++i) out.order[i] = static_cast<std::uint32_t>(i);
        std::stable_sort(out.order.begin(), out.order.end(), [&](std::uint32_t a, std::uint32_t b) {
            const auto& p = out.emissions[a];
            const auto& q = out.emissions[b];
            return std::tie(p.form, p.tx, p.tz) < std::tie(q.form, q.tx, q.tz);
        });
    }

    out.buffer.resize(16 * count);
    const float inf = std::numeric_limits<float>::infinity();
    float low[3] = {inf, inf, inf}, high[3] = {-inf, -inf, -inf};
    double reach = 0.0;
    const auto close_tile = [&](std::size_t end) {
        const float mx = static_cast<float>(reach) + 1.0F, my = 0.0F + 1.0F, mz = mx;
        out.aabbs.push_back({low[0] - mx - 0.0F, low[1] - my - 1.0F, low[2] - mz - 0.0F, high[0] - low[0] + mx * 2.0F,
                             high[1] - low[1] + my * 2.0F, high[2] - low[2] + mz * 2.0F});
        out.offsets.push_back(static_cast<std::uint32_t>(end));
        low[0] = low[1] = low[2] = inf;
        high[0] = high[1] = high[2] = -inf;
        reach = 0.0;
    };
    for (std::size_t k = 0; k < count; ++k) {
        const auto& e = out.emissions[out.order[k]];
        if (k == 0 || e.form != out.keys.back()[0] || e.tx != out.keys.back()[1] || e.tz != out.keys.back()[2]) {
            if (k != 0) close_tile(k);
            out.keys.push_back({e.form, e.tx, e.tz});
        }
        const auto row = static_cast<std::size_t>(e.row);
        const float* r = rows + row * row_floats;
        const auto& seat = out.seats[row];
        double inst_reach = maxf(r[1], 0.3 * r[0]);
        if (!v3) inst_reach += std::fabs(static_cast<double>(r[5])) + std::fabs(static_cast<double>(r[6]));
        float* b = out.buffer.data() + 16 * k;
        b[0] = seat[4];
        b[1] = 0.0F;
        b[2] = seat[5];
        b[3] = seat[0];
        b[4] = 0.0F;
        b[5] = 1.0F;
        b[6] = 0.0F;
        b[7] = seat[1];
        b[8] = -seat[5];
        b[9] = 0.0F;
        b[10] = seat[4];
        b[11] = seat[2];
        b[12] = static_cast<float>(e.row % row_slots);
        b[13] = static_cast<float>(e.row / row_slots);
        b[14] = e.lo;
        b[15] = e.hi;
        for (int j = 0; j < 3; ++j) low[j] = min32(low[j], seat[j]);
        high[0] = max32(high[0], seat[0] + 0.0F);
        high[1] = max32(high[1], seat[1] + static_cast<float>(r[0] * 1.3));
        high[2] = max32(high[2], seat[2] + 0.0F);
        reach = maxf(reach, inst_reach * 1.8);
    }
    close_tile(count);
    return true;
}

}  // namespace evolution::godot_extension
