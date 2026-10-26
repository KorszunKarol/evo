#include "evolution/sim/environment/ecological_memory.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

#include <spdlog/spdlog.h>

#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

[[nodiscard]] std::size_t trace_index(EcologicalMemoryTrace trace) noexcept {
    return static_cast<std::size_t>(trace);
}

[[nodiscard]] bool finite_xz(const Vec3& position) noexcept {
    return std::isfinite(position.x) && std::isfinite(position.z);
}

[[nodiscard]] double clamp01(double value) noexcept {
    return std::clamp(value, 0.0, 1.0);
}

[[nodiscard]] std::uint64_t mix64(std::uint64_t value) noexcept {
    value += 0x9E3779B97F4A7C15ull;
    value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ull;
    value = (value ^ (value >> 27U)) * 0x94D049BB133111EBull;
    return value ^ (value >> 31U);
}

[[nodiscard]] double random01(std::uint64_t seed,
                              std::uint32_t x,
                              std::uint32_t z,
                              std::uint64_t channel) noexcept {
    const std::uint64_t value =
        mix64(seed ^ (static_cast<std::uint64_t>(x) << 32U) ^
              static_cast<std::uint64_t>(z) ^ (channel * 0xD1B54A32D192ED03ull));
    return static_cast<double>(value >> 11U) * (1.0 / 9007199254740992.0);
}

}  // namespace

std::string_view to_string(EcologicalMemoryTrace trace) noexcept {
    switch (trace) {
    case EcologicalMemoryTrace::Traffic: return "traffic";
    case EcologicalMemoryTrace::Grazing: return "grazing";
    case EcologicalMemoryTrace::Danger: return "danger";
    case EcologicalMemoryTrace::CorpseNutrients: return "corpse_nutrients";
    case EcologicalMemoryTrace::Count: return "count";
    }
    return "unknown";
}

EcologicalMemoryField::EcologicalMemoryField(EcologicalMemoryConfig config)
    : config_(config) {
    config_.width_cells = std::max<std::uint32_t>(1, config_.width_cells);
    config_.height_cells = std::max<std::uint32_t>(1, config_.height_cells);
    config_.cell_size = std::max(0.1, config_.cell_size);
    const std::size_t cell_count =
        static_cast<std::size_t>(config_.width_cells) * static_cast<std::size_t>(config_.height_cells);
    for (std::size_t i = 0; i < kEcologicalMemoryTraceCount; ++i) {
        fields_[i].assign(cell_count, 0.0F);
        scratch_[i].assign(cell_count, 0.0F);
        config_.half_life_s[i] = std::max(0.001, config_.half_life_s[i]);
        config_.diffusion[i] = std::clamp(config_.diffusion[i], 0.0, 0.25);
        config_.max_value[i] = std::max(0.001, config_.max_value[i]);
    }
}

bool EcologicalMemoryField::world_to_cell(const Vec3& position, std::uint32_t& x, std::uint32_t& z) const noexcept {
    if (!config_.enabled || !finite_xz(position)) {
        return false;
    }
    const int ix = static_cast<int>(std::floor(position.x / config_.cell_size));
    const int iz = static_cast<int>(std::floor(position.z / config_.cell_size));
    if (ix < 0 || iz < 0 || ix >= static_cast<int>(config_.width_cells) || iz >= static_cast<int>(config_.height_cells)) {
        return false;
    }
    x = static_cast<std::uint32_t>(ix);
    z = static_cast<std::uint32_t>(iz);
    return true;
}

void EcologicalMemoryField::deposit(EcologicalMemoryTrace trace, const Vec3& position, double amount) noexcept {
    const std::size_t t = trace_index(trace);
    if (!config_.enabled || t >= kEcologicalMemoryTraceCount || !std::isfinite(amount) || amount <= 0.0) {
        return;
    }
    std::uint32_t x = 0;
    std::uint32_t z = 0;
    if (!world_to_cell(position, x, z)) {
        return;
    }
    float& cell = fields_[t][index(x, z)];
    const double next = std::min(config_.max_value[t], static_cast<double>(cell) + amount);
    deposited_interval_[t] += next - static_cast<double>(cell);
    cell = static_cast<float>(next);
}

double EcologicalMemoryField::sample(EcologicalMemoryTrace trace, const Vec3& position) const noexcept {
    const std::size_t t = trace_index(trace);
    std::uint32_t x = 0;
    std::uint32_t z = 0;
    if (t >= kEcologicalMemoryTraceCount || !world_to_cell(position, x, z)) {
        return 0.0;
    }
    return static_cast<double>(fields_[t][index(x, z)]);
}

EcologicalMemorySample EcologicalMemoryField::sample_all(const Vec3& position,
                                                         const Vec3& heading,
                                                         double radius) const noexcept {
    EcologicalMemorySample out{};
    if (config_.randomize_perception_samples) {
        std::uint32_t cx = 0;
        std::uint32_t cz = 0;
        if (!world_to_cell(position, cx, cz)) {
            return out;
        }
        out.traffic = random01(config_.random_field_seed, cx, cz, 0);
        out.grazing = random01(config_.random_field_seed, cx, cz, 1);
        out.danger = random01(config_.random_field_seed, cx, cz, 2);
        out.corpse_nutrients = random01(config_.random_field_seed, cx, cz, 3);
        out.grazing_contrast = 2.0 * random01(config_.random_field_seed, cx, cz, 4) - 1.0;
        out.danger_contrast = 2.0 * random01(config_.random_field_seed, cx, cz, 5) - 1.0;
        out.corpse_nutrients_contrast = 2.0 * random01(config_.random_field_seed, cx, cz, 6) - 1.0;
        out.danger_gradient_magnitude = random01(config_.random_field_seed, cx, cz, 7);
        out.corpse_nutrients_gradient_magnitude = random01(config_.random_field_seed, cx, cz, 8);
        out.nearest_grazing_bearing = 2.0 * random01(config_.random_field_seed, cx, cz, 9) - 1.0;
        out.nearest_grazing_distance_norm = random01(config_.random_field_seed, cx, cz, 10);
        out.nearest_danger_bearing = 2.0 * random01(config_.random_field_seed, cx, cz, 11) - 1.0;
        out.nearest_danger_distance_norm = random01(config_.random_field_seed, cx, cz, 12);
        out.nearest_corpse_bearing = 2.0 * random01(config_.random_field_seed, cx, cz, 13) - 1.0;
        out.nearest_corpse_distance_norm = random01(config_.random_field_seed, cx, cz, 14);
        return out;
    }
    out.traffic = clamp01(sample(EcologicalMemoryTrace::Traffic, position) /
                          config_.max_value[trace_index(EcologicalMemoryTrace::Traffic)]);
    out.grazing = clamp01(sample(EcologicalMemoryTrace::Grazing, position) /
                          config_.max_value[trace_index(EcologicalMemoryTrace::Grazing)]);
    out.danger = clamp01(sample(EcologicalMemoryTrace::Danger, position) /
                         config_.max_value[trace_index(EcologicalMemoryTrace::Danger)]);
    out.corpse_nutrients = clamp01(sample(EcologicalMemoryTrace::CorpseNutrients, position) /
                                   config_.max_value[trace_index(EcologicalMemoryTrace::CorpseNutrients)]);

    std::uint32_t cx = 0;
    std::uint32_t cz = 0;
    if (!world_to_cell(position, cx, cz)) {
        return out;
    }
    auto local_shape = [&](EcologicalMemoryTrace trace, double& contrast, double& gradient_magnitude) {
        const std::size_t t = trace_index(trace);
        const double max_value = config_.max_value[t];
        const double center = fields_[t][index(cx, cz)];
        double neighbor_sum = 0.0;
        int neighbor_count = 0;
        for (int dz = -1; dz <= 1; ++dz) {
            const int z = static_cast<int>(cz) + dz;
            if (z < 0 || z >= static_cast<int>(config_.height_cells)) {
                continue;
            }
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dz == 0) {
                    continue;
                }
                const int x = static_cast<int>(cx) + dx;
                if (x < 0 || x >= static_cast<int>(config_.width_cells)) {
                    continue;
                }
                neighbor_sum += fields_[t][index(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(z))];
                ++neighbor_count;
            }
        }
        const double neighbor_mean =
            neighbor_count > 0 ? neighbor_sum / static_cast<double>(neighbor_count) : center;
        contrast = std::clamp((center - neighbor_mean) / max_value, -1.0, 1.0);

        const auto cell = [&](int x, int z) {
            x = std::clamp(x, 0, static_cast<int>(config_.width_cells) - 1);
            z = std::clamp(z, 0, static_cast<int>(config_.height_cells) - 1);
            return static_cast<double>(fields_[t][index(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(z))]);
        };
        const double gx =
            (cell(static_cast<int>(cx) + 1, static_cast<int>(cz)) -
             cell(static_cast<int>(cx) - 1, static_cast<int>(cz))) /
            (2.0 * max_value);
        const double gz =
            (cell(static_cast<int>(cx), static_cast<int>(cz) + 1) -
             cell(static_cast<int>(cx), static_cast<int>(cz) - 1)) /
            (2.0 * max_value);
        gradient_magnitude = clamp01(std::sqrt(gx * gx + gz * gz));
    };
    double unused_gradient = 0.0;
    local_shape(EcologicalMemoryTrace::Grazing, out.grazing_contrast, unused_gradient);
    local_shape(EcologicalMemoryTrace::Danger, out.danger_contrast, out.danger_gradient_magnitude);
    local_shape(EcologicalMemoryTrace::CorpseNutrients,
                out.corpse_nutrients_contrast,
                out.corpse_nutrients_gradient_magnitude);

    const int radius_cells = std::clamp(
        static_cast<int>(std::ceil(std::max(radius, config_.cell_size) / config_.cell_size)),
        1,
        8);
    const double heading_angle = std::atan2(heading.z, heading.x);
    auto nearest = [&](EcologicalMemoryTrace trace, double& bearing, double& distance_norm) {
        const std::size_t t = trace_index(trace);
        double best_value = 0.0;
        double best_dist_sq = std::numeric_limits<double>::infinity();
        int best_x = static_cast<int>(cx);
        int best_z = static_cast<int>(cz);
        for (int dz = -radius_cells; dz <= radius_cells; ++dz) {
            const int z = static_cast<int>(cz) + dz;
            if (z < 0 || z >= static_cast<int>(config_.height_cells)) {
                continue;
            }
            for (int dx = -radius_cells; dx <= radius_cells; ++dx) {
                const int x = static_cast<int>(cx) + dx;
                if (x < 0 || x >= static_cast<int>(config_.width_cells)) {
                    continue;
                }
                const double value = fields_[t][index(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(z))];
                if (value <= 1e-6) {
                    continue;
                }
                const double dist_sq = static_cast<double>(dx * dx + dz * dz);
                if (value > best_value || (value == best_value && dist_sq < best_dist_sq)) {
                    best_value = value;
                    best_dist_sq = dist_sq;
                    best_x = x;
                    best_z = z;
                }
            }
        }
        if (best_value <= 1e-6) {
            bearing = 0.0;
            distance_norm = 1.0;
            return;
        }
        const double wx = (static_cast<double>(best_x) + 0.5) * config_.cell_size;
        const double wz = (static_cast<double>(best_z) + 0.5) * config_.cell_size;
        const double angle = std::atan2(wz - position.z, wx - position.x);
        double rel = angle - heading_angle;
        while (rel > std::numbers::pi_v<double>) rel -= 2.0 * std::numbers::pi_v<double>;
        while (rel < -std::numbers::pi_v<double>) rel += 2.0 * std::numbers::pi_v<double>;
        bearing = std::clamp(rel / std::numbers::pi_v<double>, -1.0, 1.0);
        distance_norm = clamp01(std::sqrt(std::max(0.0, best_dist_sq)) /
                                static_cast<double>(std::max(1, radius_cells)));
    };
    nearest(EcologicalMemoryTrace::Grazing, out.nearest_grazing_bearing, out.nearest_grazing_distance_norm);
    nearest(EcologicalMemoryTrace::Danger, out.nearest_danger_bearing, out.nearest_danger_distance_norm);
    nearest(EcologicalMemoryTrace::CorpseNutrients, out.nearest_corpse_bearing, out.nearest_corpse_distance_norm);
    return out;
}

void EcologicalMemoryField::update(double dt) {
    if (!config_.enabled || dt <= 0.0 || !std::isfinite(dt)) {
        return;
    }
    for (std::size_t t = 0; t < kEcologicalMemoryTraceCount; ++t) {
        const double decay = std::exp(-std::log(2.0) * dt / config_.half_life_s[t]);
        const double diffuse = config_.diffusion[t];
        const auto& src = fields_[t];
        auto& dst = scratch_[t];
        for (std::uint32_t z = 0; z < config_.height_cells; ++z) {
            for (std::uint32_t x = 0; x < config_.width_cells; ++x) {
                const double center = src[index(x, z)];
                double neighbor_sum = 0.0;
                int neighbor_count = 0;
                if (x > 0) { neighbor_sum += src[index(x - 1, z)]; ++neighbor_count; }
                if (x + 1 < config_.width_cells) { neighbor_sum += src[index(x + 1, z)]; ++neighbor_count; }
                if (z > 0) { neighbor_sum += src[index(x, z - 1)]; ++neighbor_count; }
                if (z + 1 < config_.height_cells) { neighbor_sum += src[index(x, z + 1)]; ++neighbor_count; }
                const double neighbor_mean = neighbor_count > 0 ? neighbor_sum / static_cast<double>(neighbor_count) : center;
                const double value = (center + diffuse * (neighbor_mean - center)) * decay;
                dst[index(x, z)] = static_cast<float>(std::clamp(value, 0.0, config_.max_value[t]));
            }
        }
        fields_[t].swap(scratch_[t]);
    }
}

EcologicalMemoryTelemetry EcologicalMemoryField::summarize_and_reset_interval(double update_ms) noexcept {
    EcologicalMemoryTelemetry telemetry{};
    telemetry.update_ms = update_ms;
    telemetry.perception_samples = perception_samples_interval_;
    telemetry.plant_samples = plant_samples_interval_;
    for (std::size_t t = 0; t < kEcologicalMemoryTraceCount; ++t) {
        auto& summary = telemetry.traces[t];
        summary.deposited = deposited_interval_[t];
        std::vector<float> values = fields_[t];
        double sum = 0.0;
        std::size_t max_index = 0;
        for (std::size_t i = 0; i < values.size(); ++i) {
            const double value = values[i];
            sum += value;
            if (value > summary.max) {
                summary.max = value;
                max_index = i;
            }
            if (value > 1e-4) {
                ++summary.active_cells;
            }
        }
        summary.mean = values.empty() ? 0.0 : sum / static_cast<double>(values.size());
        if (!values.empty()) {
            std::sort(values.begin(), values.end());
            const std::size_t idx = std::min(values.size() - 1, static_cast<std::size_t>(std::floor(0.95 * static_cast<double>(values.size() - 1))));
            summary.p95 = values[idx];
        }
        const std::uint32_t hx = static_cast<std::uint32_t>(max_index % config_.width_cells);
        const std::uint32_t hz = static_cast<std::uint32_t>(max_index / config_.width_cells);
        summary.hotspot = Vec3{(static_cast<double>(hx) + 0.5) * config_.cell_size,
                               0.0,
                               (static_cast<double>(hz) + 0.5) * config_.cell_size};
    }
    deposited_interval_.fill(0.0);
    perception_samples_interval_ = 0;
    plant_samples_interval_ = 0;
    return telemetry;
}

EcologicalMemorySystem::EcologicalMemorySystem(EcologicalMemoryConfig config) noexcept
    : config_(config) {}

void EcologicalMemorySystem::tick(SimulationContext& context) {
    auto* memory = context.world().ecological_memory();
    if (memory == nullptr || !memory->enabled()) {
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    memory->update(context.effective_dt());
    const auto end = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(end - start).count();
    const std::uint64_t interval = std::max<std::uint64_t>(1, config_.telemetry_interval_ticks);
    if ((context.tick_count() + 1) % interval != 0) {
        return;
    }
    const auto t = memory->summarize_and_reset_interval(ms);
    if (auto* telemetry = context.world().telemetry_system()) {
        telemetry->record_memory_grid(context.tick_count(), context.simulation_time(), t, memory->config());
    }
    const auto& traffic = t.traces[trace_index(EcologicalMemoryTrace::Traffic)];
    const auto& grazing = t.traces[trace_index(EcologicalMemoryTrace::Grazing)];
    const auto& danger = t.traces[trace_index(EcologicalMemoryTrace::Danger)];
    const auto& corpse = t.traces[trace_index(EcologicalMemoryTrace::CorpseNutrients)];
    spdlog::info("[MEMORY] traffic mean={:.4f} max={:.4f} p95={:.4f} active={} deposited={:.4f} danger_hotspot=({:.1f},{:.1f},{:.3f}) grazing_hotspot=({:.1f},{:.1f},{:.3f}) corpse_hotspot=({:.1f},{:.1f},{:.3f}) update_ms={:.3f} samples(perception={},plant={})",
                 traffic.mean,
                 traffic.max,
                 traffic.p95,
                 traffic.active_cells,
                 traffic.deposited,
                 danger.hotspot.x,
                 danger.hotspot.z,
                 danger.max,
                 grazing.hotspot.x,
                 grazing.hotspot.z,
                 grazing.max,
                 corpse.hotspot.x,
                 corpse.hotspot.z,
                 corpse.max,
                 t.update_ms,
                 t.perception_samples,
                 t.plant_samples);
    spdlog::info("[MEMORY_GRID] traffic_mean={:.4f} grazing_mean={:.4f} danger_mean={:.4f} corpse_mean={:.4f} traffic_active={} grazing_active={} danger_active={} corpse_active={}",
                 traffic.mean,
                 grazing.mean,
                 danger.mean,
                 corpse.mean,
                 traffic.active_cells,
                 grazing.active_cells,
                 danger.active_cells,
                 corpse.active_cells);
}

}  // namespace evolution::sim
