#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "evolution/sim/math_types.h"

// Forward declaration
namespace evolution::sim {

class StateDigestBuilder;
class BiomeMap;
class JobSystem;
}

namespace evolution::sim {

/**
 * @brief Represents the chemical state of a single soil voxel.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Units are simulation-defined; nutrient magnitudes are not normalized.
 * @warning Values are mutable and not range-clamped by this struct.
 * @threadsafe @notthreadsafe Access requires external synchronization.
 */
struct SoilVoxel {
    float nitrogen{0.0F};
    float phosphorus{0.0F};
    float potassium{0.0F};
    float ph{7.0F};
    float water{0.0F};
};

/**
 * @brief Mutable reference to a single soil voxel in SoA storage.
 *
 * Allows field-wise access (e.g. ref.nitrogen = 4.0f) and implicit conversion
 * to SoilVoxel value type.
 */
struct SoilVoxelRef {
    float& nitrogen;
    float& phosphorus;
    float& potassium;
    float& ph;
    float& water;

    operator SoilVoxel() const {
        return SoilVoxel{nitrogen, phosphorus, potassium, ph, water};
    }
};

/**
 * @brief Configuration for the 3D soil volume.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Dimensions are expressed in voxel counts; voxel_size is in world meters.
 * @warning Width/height/depth must be positive to avoid invalid indexing.
 * @threadsafe @notthreadsafe Treat as immutable after construction.
 */
struct SoilVolumeConfig {
    int width{64};   ///< X axis
    int height{16};  ///< Y axis (vertical depth)
    int depth{64};   ///< Z axis
    double voxel_size{1.0};
    float diffusion_rate{0.1F};
    float max_nutrient{10.0F};
    float regeneration_rate{0.05F}; ///< Fractional relaxation toward biome baseline (1/s).
    float baseline_nutrient{4.0F};
};

/**
 * @brief 3D grid managing soil nutrients and chemistry.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(W*H*D) storage.
 * @note Uses SoA storage internally for SIMD-friendly diffusion. Only nitrogen
 *       is actively diffused/regenerated; other fields exist for API compatibility.
 * @warning Callers must ensure indices and world positions are within configured bounds.
 * @threadsafe @notthreadsafe Mutations must be single-threaded.
 */
class SoilVolume {
public:
    // Read-only completed-tick verification; excludes observation counters and scratch.
    void append_state_digest(StateDigestBuilder& digest) const;

    /**
     * @brief Construct a soil volume with configured dimensions.
     * @param config Volume dimensions and diffusion parameters.
     * @return None.
     * @throws None.
     * @complexity O(W*H*D) to allocate voxel buffers.
     * @note Initializes all voxel values to defaults.
     * @warning Large dimensions can allocate significant memory.
     * @threadsafe @notthreadsafe Construction is not thread-safe.
     */
    explicit SoilVolume(const SoilVolumeConfig& config);

    /**
     * @brief Access voxel by grid coordinates.
     * @param x X index in [0, width).
     * @param y Y index in [0, height).
     * @param z Z index in [0, depth).
     * @return Mutable reference proxy to the voxel.
     * @throws None.
     * @complexity O(1).
     * @note No bounds checks are performed.
     * @warning Passing out-of-range indices is undefined behavior.
     * @threadsafe @notthreadsafe.
     */
    [[nodiscard]] SoilVoxelRef at(int x, int y, int z);
    /**
     * @brief Access voxel by grid coordinates (const).
     * @param x X index in [0, width).
     * @param y Y index in [0, height).
     * @param z Z index in [0, depth).
     * @return SoilVoxel value copy.
     * @throws None.
     * @complexity O(1).
     * @note No bounds checks are performed.
     * @warning Passing out-of-range indices is undefined behavior.
     * @threadsafe @notthreadsafe Safe only with no concurrent writes.
     */
    [[nodiscard]] SoilVoxel at(int x, int y, int z) const;

    /**
     * @brief Sample soil properties at a world position using trilinear interpolation.
     * @param pos World position in meters.
     * @return Interpolated SoilVoxel values at the sampled location.
     * @throws None.
     * @complexity O(1).
     * @note Positions are clamped to the volume bounds.
     * @warning Sampling results are undefined if voxel_size <= 0.
     * @threadsafe @notthreadsafe Safe only with no concurrent writes.
     */
    [[nodiscard]] SoilVoxel sample(const Vec3& pos) const;

    /**
     * @brief Perform one step of diffusion on all nutrients.
     * @param dt Time step in seconds.
     * @return None.
     * @throws None.
     * @complexity O(W*H*D).
     * @note Uses a scratch buffer to avoid read/write conflicts.
     * @warning Boundary voxels are not updated; dt <= 0 is a no-op.
     * @threadsafe @notthreadsafe Mutates internal voxel buffers.
     */
    void diffuse(double dt);
    void diffuse(double dt, JobSystem& jobs);

    /**
     * @brief Restore mineral nitrogen toward the configured biome baseline.
     * @param dt Time step in seconds.
     * @param biome_map Optional biome map for per-biome rates (nullable).
     * @param climate_mult Climate multiplier applied to regeneration rates.
     * @return None.
     * @throws None.
     * @complexity O(W*D*H).
     * @note Regeneration is applied to the nitrogen channel only.
     * @warning biome_map may be null; callers must pass a valid pointer or nullptr.
     * @threadsafe @notthreadsafe Mutates internal voxel buffers.
     */
    void regenerate(double dt, const BiomeMap* biome_map, double climate_mult);
    void regenerate(double dt, const BiomeMap* biome_map, double climate_mult, JobSystem& jobs);

    /**
     * @brief Computes mean nitrogen value across the volume.
     * @return Mean nitrogen concentration.
     * @complexity O(W*H*D).
     */
    [[nodiscard]] double mean_nitrogen() const noexcept;
    [[nodiscard]] double total_nitrogen() const noexcept;

    // Returns mineral nitrogen to the surface cell at a world position. The
    // return is locally capped; the accepted amount is reported to callers.
    double add_nitrogen_at(const Vec3& position, double amount) noexcept;

    /**
     * @brief Precompute per-column biome indices for hot regeneration loops.
     * @param biome_map Biome map used to classify each (x,z) column.
     * @return None.
     * @throws None.
     * @complexity O(W*D).
     * @note Intended to run once during environment initialization.
     * @warning Callers should treat the cache as invalid if the biome map changes.
     * @threadsafe @notthreadsafe.
     */
    void precompute_biome_indices(const BiomeMap& biome_map);

    /**
     * @brief Retrieve the voxel grid width.
     * @param None.
     * @return Width in voxel cells.
     * @throws None.
     * @complexity O(1).
     * @note Excludes any padding.
     * @warning None.
     * @threadsafe @threadsafe Read-only accessor.
     */
    [[nodiscard]] int width() const { return config_.width; }
    /**
     * @brief Retrieve the voxel grid height.
     * @param None.
     * @return Height in voxel cells.
     * @throws None.
     * @complexity O(1).
     * @note Represents vertical depth.
     * @warning None.
     * @threadsafe @threadsafe Read-only accessor.
     */
    [[nodiscard]] int height() const { return config_.height; }
    /**
     * @brief Retrieve the voxel grid depth.
     * @param None.
     * @return Depth in voxel cells.
     * @throws None.
     * @complexity O(1).
     * @note Depth corresponds to world-space Z.
     * @warning None.
     * @threadsafe @threadsafe Read-only accessor.
     */
    [[nodiscard]] int depth() const { return config_.depth; }
    /**
     * @brief Retrieve the voxel edge length in meters.
     * @param None.
     * @return Voxel size in world meters.
     * @throws None.
     * @complexity O(1).
     * @note Used to convert world positions to grid indices.
     * @warning None.
     * @threadsafe @threadsafe Read-only accessor.
     */
    [[nodiscard]] double voxel_size() const { return config_.voxel_size; }
    [[nodiscard]] float max_nutrient() const { return config_.max_nutrient; }

    void mark_soil_water_active_region(const Vec3& position, int radius_cells = 1);
    [[nodiscard]] std::vector<std::uint32_t> drain_soil_water_active_columns();

private:
    /**
     * @brief Compute flat buffer index for a voxel coordinate.
     * @param x X index in [0, width).
     * @param y Y index in [0, height).
     * @param z Z index in [0, depth).
     * @return Flat array index into voxel buffers.
     * @throws None.
     * @complexity O(1).
     * @note Does not validate bounds.
     * @warning Passing out-of-range indices is undefined behavior.
     * @threadsafe @notthreadsafe.
     */
    [[nodiscard]] std::size_t index(int x, int y, int z) const;
    void restore_surface_nitrogen_total(double target_total) noexcept;

    SoilVolumeConfig config_;

    // SoA storage: only nitrogen is in the hot diffusion path.
    std::vector<float> nitrogen_;
    std::vector<float> phosphorus_;
    std::vector<float> potassium_;
    std::vector<float> ph_;
    std::vector<float> water_;
    std::vector<float> nitrogen_scratch_;
    std::vector<std::uint32_t> soil_water_active_columns_{};

    std::vector<std::uint8_t> biome_idx_cache_{};
    bool biome_idx_cache_valid_{false};
    mutable double cached_mean_nitrogen_{0.0};
    mutable bool mean_nitrogen_dirty_{true};
};

}  // namespace evolution::sim
