#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/job_system.h"

#include <algorithm>
#include <array>
#include <cmath>

#ifdef __AVX2__
#include <immintrin.h>
#endif

#ifdef TRACY_ENABLE
#include <tracy/Tracy.hpp>
#endif

namespace evolution::sim {

SoilVolume::SoilVolume(const SoilVolumeConfig& config)
    : config_(config) {
    const std::size_t n = static_cast<std::size_t>(config.width) *
                          static_cast<std::size_t>(config.height) *
                          static_cast<std::size_t>(config.depth);
    const float initial_nitrogen = std::clamp(
        config.baseline_nutrient, 0.0F, std::max(0.0F, config.max_nutrient));
    nitrogen_.resize(n, initial_nitrogen);
    phosphorus_.resize(n, 0.0F);
    potassium_.resize(n, 0.0F);
    ph_.resize(n, 7.0F);
    water_.resize(n, 0.0F);
    nitrogen_scratch_.resize(n, 0.0F);
    biome_idx_cache_.resize(static_cast<std::size_t>(config.width * config.depth), 0u);
}

void SoilVolume::precompute_biome_indices(const BiomeMap& biome_map) {
    const std::size_t expected = static_cast<std::size_t>(config_.width * config_.depth);
    if (biome_idx_cache_.size() != expected) {
        biome_idx_cache_.assign(expected, 0u);
    }

    for (int z = 0; z < config_.depth; ++z) {
        for (int x = 0; x < config_.width; ++x) {
            const double wx = static_cast<double>(x) * config_.voxel_size;
            const double wz = static_cast<double>(z) * config_.voxel_size;
            const BiomeId biome = biome_map.sample(wx, wz);
            biome_idx_cache_[static_cast<std::size_t>(z) * config_.width + static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>(biome);
        }
    }
    biome_idx_cache_valid_ = true;
}

std::size_t SoilVolume::index(int x, int y, int z) const {
    return static_cast<std::size_t>(
        (y * config_.depth + z) * config_.width + x);
}

SoilVoxelRef SoilVolume::at(int x, int y, int z) {
    mean_nitrogen_dirty_ = true;
    const std::size_t idx = index(x, y, z);
    return SoilVoxelRef{
        nitrogen_[idx],
        phosphorus_[idx],
        potassium_[idx],
        ph_[idx],
        water_[idx]};
}

SoilVoxel SoilVolume::at(int x, int y, int z) const {
    const std::size_t idx = index(x, y, z);
    return SoilVoxel{
        nitrogen_[idx],
        phosphorus_[idx],
        potassium_[idx],
        ph_[idx],
        water_[idx]};
}

void SoilVolume::mark_soil_water_active_region(const Vec3& position, int radius_cells) {
    if (config_.width <= 0 || config_.depth <= 0 || config_.voxel_size <= 0.0) {
        return;
    }
    const std::size_t max_columns =
        static_cast<std::size_t>(config_.width) * static_cast<std::size_t>(config_.depth);
    if (soil_water_active_columns_.size() >= max_columns) {
        return;
    }
    const int cx = std::clamp(static_cast<int>(position.x / config_.voxel_size), 0, config_.width - 1);
    const int cz = std::clamp(static_cast<int>(position.z / config_.voxel_size), 0, config_.depth - 1);
    const int radius = std::max(0, radius_cells);
    // Let push_back grow geometrically: reserving one region at a time
    // repeatedly copies the growing activity list before each tick drains it.
    for (int dz = -radius; dz <= radius; ++dz) {
        const int z = cz + dz;
        if (z < 0 || z >= config_.depth) {
            continue;
        }
        for (int dx = -radius; dx <= radius; ++dx) {
            const int x = cx + dx;
            if (x < 0 || x >= config_.width) {
                continue;
            }
            soil_water_active_columns_.push_back(static_cast<std::uint32_t>(z * config_.width + x));
            if (soil_water_active_columns_.size() >= max_columns) {
                return;
            }
        }
    }
}

std::vector<std::uint32_t> SoilVolume::drain_soil_water_active_columns() {
    if (soil_water_active_columns_.empty()) {
        return {};
    }
    std::sort(soil_water_active_columns_.begin(), soil_water_active_columns_.end());
    soil_water_active_columns_.erase(std::unique(soil_water_active_columns_.begin(),
                                                 soil_water_active_columns_.end()),
                                     soil_water_active_columns_.end());
    std::vector<std::uint32_t> drained;
    drained.swap(soil_water_active_columns_);
    return drained;
}

SoilVoxel SoilVolume::sample(const Vec3& pos) const {
    double gx = pos.x / config_.voxel_size;
    double gy = pos.y / config_.voxel_size;
    double gz = pos.z / config_.voxel_size;

    gx = std::clamp(gx, 0.0, std::max(0.0, static_cast<double>(config_.width) - 1.0001));
    gy = std::clamp(gy, 0.0, std::max(0.0, static_cast<double>(config_.height) - 1.0001));
    gz = std::clamp(gz, 0.0, std::max(0.0, static_cast<double>(config_.depth) - 1.0001));

    const int x0 = static_cast<int>(std::floor(gx));
    const int y0 = static_cast<int>(std::floor(gy));
    const int z0 = static_cast<int>(std::floor(gz));
    const int x1 = std::min(x0 + 1, config_.width - 1);
    const int y1 = std::min(y0 + 1, config_.height - 1);
    const int z1 = std::min(z0 + 1, config_.depth - 1);

    const double tx = gx - x0;
    const double ty = gy - y0;
    const double tz = gz - z0;

    auto lerp_float = [](float a, float b, double t) {
        return static_cast<float>(a + static_cast<float>((b - a) * t));
    };

    auto lerp_voxel = [&](const SoilVoxel& v0, const SoilVoxel& v1, double t) {
        SoilVoxel res;
        res.nitrogen = lerp_float(v0.nitrogen, v1.nitrogen, t);
        res.phosphorus = lerp_float(v0.phosphorus, v1.phosphorus, t);
        res.potassium = lerp_float(v0.potassium, v1.potassium, t);
        res.ph = lerp_float(v0.ph, v1.ph, t);
        res.water = lerp_float(v0.water, v1.water, t);
        return res;
    };

    // Runtime soil is one layer: ty == 0 and the upper corners repeat the lower ones, so the
    // bilinear result equals the trilinear one exactly at half the reads and lerps.
    if (config_.height == 1) {
        return lerp_voxel(lerp_voxel(at(x0, 0, z0), at(x1, 0, z0), tx),
                          lerp_voxel(at(x0, 0, z1), at(x1, 0, z1), tx), tz);
    }

    const SoilVoxel c000 = at(x0, y0, z0);
    const SoilVoxel c100 = at(x1, y0, z0);
    const SoilVoxel c010 = at(x0, y1, z0);
    const SoilVoxel c110 = at(x1, y1, z0);
    const SoilVoxel c001 = at(x0, y0, z1);
    const SoilVoxel c101 = at(x1, y0, z1);
    const SoilVoxel c011 = at(x0, y1, z1);
    const SoilVoxel c111 = at(x1, y1, z1);

    SoilVoxel c00 = lerp_voxel(c000, c100, tx);
    SoilVoxel c01 = lerp_voxel(c001, c101, tx);
    SoilVoxel c10 = lerp_voxel(c010, c110, tx);
    SoilVoxel c11 = lerp_voxel(c011, c111, tx);

    SoilVoxel c0 = lerp_voxel(c00, c10, ty);
    SoilVoxel c1 = lerp_voxel(c01, c11, ty);

    return lerp_voxel(c0, c1, tz);
}

void SoilVolume::diffuse(double dt) {
#ifdef TRACY_ENABLE
    ZoneScopedN("SoilVolume::diffuse");
#endif
    const float rate = static_cast<float>(config_.diffusion_rate * dt);
    if (rate <= 0.0f) {
        return;
    }

    const int width = config_.width;
    const int height = config_.height;
    const int depth = config_.depth;
    if (height == 1 && width >= 2 && depth >= 2) {
        const double nitrogen_before = total_nitrogen();
        for (int z = 0; z < depth; ++z) {
            const int zm = std::max(0, z - 1);
            const int zp = std::min(depth - 1, z + 1);
            for (int x = 0; x < width; ++x) {
                const int xm = std::max(0, x - 1);
                const int xp = std::min(width - 1, x + 1);
                const std::size_t idx = index(x, 0, z);
                const float center = nitrogen_[idx];
                const float neighbors = nitrogen_[index(xm, 0, z)] +
                                        nitrogen_[index(xp, 0, z)] +
                                        nitrogen_[index(x, 0, zm)] +
                                        nitrogen_[index(x, 0, zp)];
                nitrogen_scratch_[idx] = center + rate * (neighbors - center * 4.0F);
            }
        }
        nitrogen_.swap(nitrogen_scratch_);
        mean_nitrogen_dirty_ = true;
        restore_surface_nitrogen_total(nitrogen_before);
        return;
    }
    if (width < 3 || height < 3 || depth < 3) {
        return;
    }
    const std::size_t slice_stride = static_cast<std::size_t>(width) * static_cast<std::size_t>(depth);

    for (int y = 1; y < height - 1; ++y) {
        const std::size_t y_base = static_cast<std::size_t>(y) * slice_stride;
#ifdef __AVX2__
        const std::size_t y_prev = y_base - slice_stride;
        const std::size_t y_next = y_base + slice_stride;
#endif
        for (int z = 1; z < depth - 1; ++z) {
            const std::size_t z_offset = static_cast<std::size_t>(z) * static_cast<std::size_t>(width);
            const std::size_t base = y_base + z_offset;
#ifdef __AVX2__
            const std::size_t z_prev = z_offset - static_cast<std::size_t>(width);
            const std::size_t z_next = z_offset + static_cast<std::size_t>(width);
#endif

            std::size_t idx = base + 1;
            const std::size_t idx_end = base + static_cast<std::size_t>(width - 1);

#ifdef __AVX2__
            const std::size_t simd_end = idx + 8 <= idx_end ? idx_end - 7 : idx;
            const __m256 rate_vec = _mm256_set1_ps(rate);
            const __m256 six_vec = _mm256_set1_ps(6.0f);

            for (; idx < simd_end; idx += 8) {
                __m256 center = _mm256_loadu_ps(&nitrogen_[idx]);
                __m256 xm = _mm256_loadu_ps(&nitrogen_[idx - 1]);
                __m256 xp = _mm256_loadu_ps(&nitrogen_[idx + 1]);
                __m256 ym = _mm256_loadu_ps(&nitrogen_[y_prev + z_offset + (idx - base)]);
                __m256 yp = _mm256_loadu_ps(&nitrogen_[y_next + z_offset + (idx - base)]);
                __m256 zm = _mm256_loadu_ps(&nitrogen_[y_base + z_prev + (idx - base)]);
                __m256 zp = _mm256_loadu_ps(&nitrogen_[y_base + z_next + (idx - base)]);

                __m256 sum = _mm256_add_ps(xm, xp);
                sum = _mm256_add_ps(sum, ym);
                sum = _mm256_add_ps(sum, yp);
                sum = _mm256_add_ps(sum, zm);
                sum = _mm256_add_ps(sum, zp);

                __m256 laplacian = _mm256_fnmadd_ps(center, six_vec, sum);
                __m256 update = _mm256_fmadd_ps(rate_vec, laplacian, center);
                _mm256_storeu_ps(&nitrogen_scratch_[idx], update);
            }
#endif
            // Scalar tail (or full scalar path when AVX2 unavailable)
            for (; idx < idx_end; ++idx) {
                const float center = nitrogen_[idx];
                const float xm = nitrogen_[idx - 1];
                const float xp = nitrogen_[idx + 1];
                const float ym = nitrogen_[idx - slice_stride];
                const float yp = nitrogen_[idx + slice_stride];
                const float zm = nitrogen_[idx - width];
                const float zp = nitrogen_[idx + width];

                const float sum = xm + xp + ym + yp + zm + zp;
                const float laplacian = sum - center * 6.0f;
                nitrogen_scratch_[idx] = center + rate * laplacian;
            }
        }
    }
    nitrogen_.swap(nitrogen_scratch_);
    mean_nitrogen_dirty_ = true;
}

void SoilVolume::diffuse(double dt, JobSystem& jobs) {
#ifdef TRACY_ENABLE
    ZoneScopedN("SoilVolume::diffuse_parallel");
#endif
    const float rate = static_cast<float>(config_.diffusion_rate * dt);
    if (rate <= 0.0f) {
        return;
    }

    const int width = config_.width;
    const int height = config_.height;
    const int depth = config_.depth;
    if (height == 1 && width >= 2 && depth >= 2) {
        const std::size_t cell_count =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(depth);
        if (jobs.worker_count() < 2 || cell_count < 16'384ULL) {
            diffuse(dt);
            return;
        }
        const double nitrogen_before = total_nitrogen();
        jobs.parallel_for(cell_count, 1024, [&](std::size_t idx) {
            const int x = static_cast<int>(idx % static_cast<std::size_t>(width));
            const int z = static_cast<int>(idx / static_cast<std::size_t>(width));
            const int xm = std::max(0, x - 1);
            const int xp = std::min(width - 1, x + 1);
            const int zm = std::max(0, z - 1);
            const int zp = std::min(depth - 1, z + 1);
            const float center = nitrogen_[idx];
            const float neighbors = nitrogen_[index(xm, 0, z)] +
                                    nitrogen_[index(xp, 0, z)] +
                                    nitrogen_[index(x, 0, zm)] +
                                    nitrogen_[index(x, 0, zp)];
            nitrogen_scratch_[idx] = center + rate * (neighbors - center * 4.0F);
        });
        nitrogen_.swap(nitrogen_scratch_);
        mean_nitrogen_dirty_ = true;
        restore_surface_nitrogen_total(nitrogen_before);
        return;
    }
    if (width < 3 || height < 3 || depth < 3) {
        return;
    }
    const std::size_t slice_stride = static_cast<std::size_t>(width) * static_cast<std::size_t>(depth);
    const std::size_t interior_slices = height > 2 ? static_cast<std::size_t>(height - 2) : 0;
    const std::size_t voxel_count = static_cast<std::size_t>(width) *
                                    static_cast<std::size_t>(height) *
                                    static_cast<std::size_t>(depth);

    if (jobs.worker_count() < 2 || interior_slices < 4 || voxel_count < 1'000'000ULL) {
        diffuse(dt);
        return;
    }

    jobs.parallel_for(interior_slices, 1, [&](std::size_t slice) {
        const int y = static_cast<int>(slice) + 1;
        const std::size_t y_base = static_cast<std::size_t>(y) * slice_stride;
#ifdef __AVX2__
        const std::size_t y_prev = y_base - slice_stride;
        const std::size_t y_next = y_base + slice_stride;
#endif
        for (int z = 1; z < depth - 1; ++z) {
            const std::size_t z_offset = static_cast<std::size_t>(z) * static_cast<std::size_t>(width);
            const std::size_t base = y_base + z_offset;
#ifdef __AVX2__
            const std::size_t z_prev = z_offset - static_cast<std::size_t>(width);
            const std::size_t z_next = z_offset + static_cast<std::size_t>(width);
#endif
            std::size_t idx = base + 1;
            const std::size_t idx_end = base + static_cast<std::size_t>(width - 1);

#ifdef __AVX2__
            const std::size_t simd_end = idx + 8 <= idx_end ? idx_end - 7 : idx;
            const __m256 rate_vec = _mm256_set1_ps(rate);
            const __m256 six_vec = _mm256_set1_ps(6.0f);

            for (; idx < simd_end; idx += 8) {
                __m256 center = _mm256_loadu_ps(&nitrogen_[idx]);
                __m256 xm = _mm256_loadu_ps(&nitrogen_[idx - 1]);
                __m256 xp = _mm256_loadu_ps(&nitrogen_[idx + 1]);
                __m256 ym = _mm256_loadu_ps(&nitrogen_[y_prev + z_offset + (idx - base)]);
                __m256 yp = _mm256_loadu_ps(&nitrogen_[y_next + z_offset + (idx - base)]);
                __m256 zm = _mm256_loadu_ps(&nitrogen_[y_base + z_prev + (idx - base)]);
                __m256 zp = _mm256_loadu_ps(&nitrogen_[y_base + z_next + (idx - base)]);

                __m256 sum = _mm256_add_ps(xm, xp);
                sum = _mm256_add_ps(sum, ym);
                sum = _mm256_add_ps(sum, yp);
                sum = _mm256_add_ps(sum, zm);
                sum = _mm256_add_ps(sum, zp);

                __m256 laplacian = _mm256_fnmadd_ps(center, six_vec, sum);
                __m256 update = _mm256_fmadd_ps(rate_vec, laplacian, center);
                _mm256_storeu_ps(&nitrogen_scratch_[idx], update);
            }
#endif
            for (; idx < idx_end; ++idx) {
                const float center = nitrogen_[idx];
                const float xm = nitrogen_[idx - 1];
                const float xp = nitrogen_[idx + 1];
                const float ym = nitrogen_[idx - slice_stride];
                const float yp = nitrogen_[idx + slice_stride];
                const float zm = nitrogen_[idx - width];
                const float zp = nitrogen_[idx + width];

                const float sum = xm + xp + ym + yp + zm + zp;
                const float laplacian = sum - center * 6.0f;
                nitrogen_scratch_[idx] = center + rate * laplacian;
            }
        }
    });

    nitrogen_.swap(nitrogen_scratch_);
    mean_nitrogen_dirty_ = true;
}

void SoilVolume::regenerate(double dt, const BiomeMap* biome_map, double climate_mult) {
#ifdef TRACY_ENABLE
    ZoneScopedN("SoilVolume::regenerate");
#endif
    const double def_rate = static_cast<double>(config_.regeneration_rate) * climate_mult;
    const float max_nutrient = std::max(0.0F, config_.max_nutrient);
    const double default_target = std::clamp(
        static_cast<double>(config_.baseline_nutrient),
        0.0,
        static_cast<double>(max_nutrient));

    if (biome_map && !biome_idx_cache_valid_) {
        precompute_biome_indices(*biome_map);
    }

    const int width = config_.width;
    const int height = config_.height;

    for (int z = 0; z < config_.depth; ++z) {
        for (int x = 0; x < width; ++x) {
            double rate = def_rate;
            double target = default_target;

            if (biome_map && biome_idx_cache_valid_ && !biome_idx_cache_.empty()) {
                const std::size_t column_idx =
                    static_cast<std::size_t>(z) * width + static_cast<std::size_t>(x);
                const std::size_t idx = static_cast<std::size_t>(biome_idx_cache_[column_idx]);
                if (idx < kSoilBiomeRegenerationMultipliers.size()) {
                    rate = static_cast<double>(config_.regeneration_rate) *
                           static_cast<double>(kSoilBiomeRegenerationMultipliers[idx]) *
                           climate_mult;
                    target = std::clamp(
                        static_cast<double>(config_.baseline_nutrient) *
                            static_cast<double>(kSoilBiomeBaselineMultipliers[idx]),
                        0.0,
                        static_cast<double>(max_nutrient));
                }
            }

            const double restoration_fraction =
                std::clamp(rate * dt, 0.0, 1.0);
            const std::size_t col_base =
                static_cast<std::size_t>(x) +
                static_cast<std::size_t>(z) * static_cast<std::size_t>(width);

#pragma GCC ivdep
            for (int y = 0; y < height; ++y) {
                const std::size_t idx = col_base + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * static_cast<std::size_t>(config_.depth);
                float val = nitrogen_[idx];
                val = static_cast<float>(std::clamp(
                    static_cast<double>(val) +
                        std::max(0.0, target - static_cast<double>(val)) *
                            restoration_fraction,
                    0.0,
                    static_cast<double>(max_nutrient)));
                nitrogen_[idx] = val;
            }
        }
    }
    mean_nitrogen_dirty_ = true;
}

void SoilVolume::regenerate(double dt,
                            const BiomeMap* biome_map,
                            double climate_mult,
                            JobSystem& jobs) {
#ifdef TRACY_ENABLE
    ZoneScopedN("SoilVolume::regenerate_parallel");
#endif
    const double def_rate = static_cast<double>(config_.regeneration_rate) * climate_mult;
    const float max_nutrient = std::max(0.0F, config_.max_nutrient);
    const double default_target = std::clamp(
        static_cast<double>(config_.baseline_nutrient),
        0.0,
        static_cast<double>(max_nutrient));

    if (biome_map && !biome_idx_cache_valid_) {
        precompute_biome_indices(*biome_map);
    }

    const int width = config_.width;
    const int height = config_.height;
    const int depth = config_.depth;
    const std::size_t column_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(depth);
    const std::size_t y_stride = static_cast<std::size_t>(width) * static_cast<std::size_t>(depth);
    const std::size_t voxel_count = column_count * static_cast<std::size_t>(height);

    if (jobs.worker_count() < 2 || voxel_count < 1'000'000ULL) {
        regenerate(dt, biome_map, climate_mult);
        return;
    }

    jobs.parallel_for(column_count, 256, [&](std::size_t column_idx) {
        const int x = static_cast<int>(column_idx % static_cast<std::size_t>(width));
        const int z = static_cast<int>(column_idx / static_cast<std::size_t>(width));
        double rate = def_rate;
        double target = default_target;

        if (biome_map && biome_idx_cache_valid_ && !biome_idx_cache_.empty()) {
            const std::size_t idx = static_cast<std::size_t>(biome_idx_cache_[column_idx]);
            if (idx < kSoilBiomeRegenerationMultipliers.size()) {
                rate = static_cast<double>(config_.regeneration_rate) *
                       static_cast<double>(kSoilBiomeRegenerationMultipliers[idx]) *
                       climate_mult;
                target = std::clamp(
                    static_cast<double>(config_.baseline_nutrient) *
                        static_cast<double>(kSoilBiomeBaselineMultipliers[idx]),
                    0.0,
                    static_cast<double>(max_nutrient));
            }
        }

        const double restoration_fraction =
            std::clamp(rate * dt, 0.0, 1.0);
        const std::size_t col_base =
            static_cast<std::size_t>(x) + static_cast<std::size_t>(z) * static_cast<std::size_t>(width);

        for (int y = 0; y < height; ++y) {
            const std::size_t idx = col_base + static_cast<std::size_t>(y) * y_stride;
            float val = nitrogen_[idx];
            val = static_cast<float>(std::clamp(
                static_cast<double>(val) +
                    std::max(0.0, target - static_cast<double>(val)) *
                        restoration_fraction,
                0.0,
                static_cast<double>(max_nutrient)));
            nitrogen_[idx] = val;
        }
    });

    mean_nitrogen_dirty_ = true;
}

double SoilVolume::mean_nitrogen() const noexcept {
    const std::size_t n = nitrogen_.size();
    if (n == 0) {
        return 0.0;
    }
    if (!mean_nitrogen_dirty_) {
        return cached_mean_nitrogen_;
    }
    double sum = 0.0;
#pragma GCC ivdep
    for (std::size_t i = 0; i < n; ++i) {
        sum += nitrogen_[i];
    }
    cached_mean_nitrogen_ = sum / static_cast<double>(n);
    mean_nitrogen_dirty_ = false;
    return cached_mean_nitrogen_;
}

double SoilVolume::total_nitrogen() const noexcept {
    return mean_nitrogen() * static_cast<double>(nitrogen_.size());
}

void SoilVolume::restore_surface_nitrogen_total(double target_total) noexcept {
    const double current_total = total_nitrogen();
    double residual = target_total - current_total;
    if (!std::isfinite(residual) || residual == 0.0) {
        return;
    }

    const double maximum = std::max(0.0, static_cast<double>(config_.max_nutrient));
    for (float& stored : nitrogen_) {
        const double before = static_cast<double>(stored);
        const double capacity = residual > 0.0 ? maximum - before : before;
        if (!(capacity > 0.0)) {
            continue;
        }
        const double requested =
            std::copysign(std::min(std::abs(residual), capacity), residual);
        const float corrected = static_cast<float>(before + requested);
        const double applied = static_cast<double>(corrected) - before;
        if ((residual > 0.0 && applied <= 0.0) ||
            (residual < 0.0 && applied >= 0.0) ||
            std::abs(residual - applied) >= std::abs(residual)) {
            continue;
        }
        stored = corrected;
        residual -= applied;
        if (std::abs(residual) <= 1e-9) {
            break;
        }
    }
    mean_nitrogen_dirty_ = true;
}

double SoilVolume::add_nitrogen_at(const Vec3& position, double amount) noexcept {
    if (!(amount > 0.0) || !std::isfinite(amount)) {
        return 0.0;
    }
    const int x = std::clamp(static_cast<int>(position.x / config_.voxel_size),
                             0,
                             config_.width - 1);
    const int y = std::clamp(static_cast<int>(position.y / config_.voxel_size),
                             0,
                             config_.height - 1);
    const int z = std::clamp(static_cast<int>(position.z / config_.voxel_size),
                             0,
                             config_.depth - 1);
    const std::size_t i = index(x, y, z);
    const double before = static_cast<double>(nitrogen_[i]);
    const double after = std::min(
        static_cast<double>(config_.max_nutrient), before + amount);
    nitrogen_[i] = static_cast<float>(after);
    mean_nitrogen_dirty_ = true;
    return std::max(0.0, static_cast<double>(nitrogen_[i]) - before);
}

}  // namespace evolution::sim
