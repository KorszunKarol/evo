#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/math_types.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

class StateDigestBuilder;
class PlantSpeciesRegistry;

using EcoPatchId = std::uint32_t;

constexpr EcoPatchId kInvalidEcoPatchId = UINT32_MAX;
constexpr std::size_t kEcoPatchGuildCount = 8;

enum class EcoPatchStage : std::uint8_t {
    Bare = 0,
    Pioneer = 1,
    GrassForb = 2,
    ShrubDefended = 3,
    MatureMixed = 4,
    DegradedOvergrazed = 5,
    CorpseBloom = 6,
};

enum class PatchImpactKind : std::uint8_t {
    Visit = 0,
    Graze = 1,
    PlantDepleted = 2,
    Death = 3,
    CorpseNutrientPulse = 4,
    Birth = 5,
    ReproductionAttempt = 6,
    PredationDanger = 7,
    Traffic = 8,
    SeedDispersal = 9,
};

struct PatchEcologyConfig {
    bool enabled{false};
    bool affect_plant_growth{true};
    bool affect_plant_seeding{true};
    bool enable_depletion{true};
    bool enable_recovery_lag{true};
    bool enable_succession_stage{true};
    bool enable_corpse_nutrients{true};
    double cell_size{8.0};
    std::uint32_t width_cells{0};
    std::uint32_t height_cells{0};
    double carrying_capacity_per_patch{80.0};
    double grazing_short_half_life_s{35.0};
    double grazing_long_half_life_s{240.0};
    double corpse_half_life_s{180.0};
    double danger_half_life_s{90.0};
    double traffic_half_life_s{120.0};
    double disturbance_half_life_s{220.0};
    std::uint32_t update_interval_ticks{1};
    std::uint32_t succession_interval_ticks{32};
    std::uint32_t telemetry_interval_ticks{300};
    std::uint32_t telemetry_top_patch_count{24};
    bool enable_canopy_competition{false};
};

struct PatchImpact {
    std::uint64_t tick{0};
    EcoPatchId patch_id{kInvalidEcoPatchId};
    PatchImpactKind kind{PatchImpactKind::Visit};
    std::uint64_t source_entity_id{0};
    std::uint64_t source_stable_id{0};
    std::uint64_t target_entity_id{0};
    std::uint64_t target_stable_id{0};
    std::uint64_t lineage_id{0};
    std::uint64_t founder_lineage{0};
    std::uint32_t generation{0};
    std::uint8_t plant_species_id{0};
    std::uint8_t resource_guild{0};
    std::int32_t amount_milli{0};
    std::int32_t energy_milli{0};
    std::int32_t damage_milli{0};
    EcoPatchStage pre_stage{EcoPatchStage::Bare};
    EcoPatchStage post_stage{EcoPatchStage::Bare};
    double pre_total_biomass{0.0};
    double post_total_biomass{0.0};
    double pre_grazing{0.0};
    double post_grazing{0.0};
    double pre_corpse{0.0};
    double post_corpse{0.0};
    std::uint32_t sequence{0};
};

struct PatchGrowthFactors {
    double growth_multiplier{1.0};
    double seeding_multiplier{1.0};
    EcoPatchStage stage{EcoPatchStage::Bare};
    double total_biomass{0.0};
    double guild_biomass{0.0};
    double nutrient_fast{0.0};
    double nutrient_slow{0.0};
    double grazing_short{0.0};
    double grazing_long{0.0};
    double corpse_nutrients{0.0};
    double danger{0.0};
    double moisture{0.0};
};

struct PatchFoodGradientSignal {
    EcoPatchId target_patch_id{kInvalidEcoPatchId};
    Vec3 direction{0.0, 0.0, 0.0};
    double distance_norm{1.0};
    double local_opportunity{0.0};
    double target_opportunity{0.0};
    double improvement{0.0};
    double strength{0.0};
};

struct PatchTelemetrySnapshot {
    std::uint64_t tick{0};
    std::uint64_t window_id{0};
    double sim_time{0.0};
    EcoPatchId patch_id{kInvalidEcoPatchId};
    std::uint32_t ix{0};
    std::uint32_t iz{0};
    std::uint8_t biome_id{0};
    std::uint8_t water_zone{0};
    EcoPatchStage stage{EcoPatchStage::Bare};
    double nutrient_fast{0.0};
    double nutrient_slow{0.0};
    double moisture{0.0};
    double grazing_short{0.0};
    double grazing_long{0.0};
    double traffic{0.0};
    double danger{0.0};
    double corpse_nutrients{0.0};
    double disturbance{0.0};
    double total_biomass{0.0};
    std::array<double, kEcoPatchGuildCount> biomass{};
    std::array<double, kEcoPatchGuildCount> seed_bank{};
    std::uint32_t plant_count{0};
    double creature_density{0.0};
    double recent_visits{0.0};
    double recent_food_gain{0.0};
    double recent_births{0.0};
    double recent_deaths{0.0};
    double carrying_capacity{0.0};
    std::uint32_t version{0};
};

[[nodiscard]] std::string_view to_string(EcoPatchStage stage) noexcept;
[[nodiscard]] std::string_view to_string(PatchImpactKind kind) noexcept;

/// Leaf area index of one patch by height band: below 0.5 m, below 1.2 m, above.
struct CanopyOpticalDepth {
    double low{0.0};
    double mid{0.0};
    double upper{0.0};
    /// Cover 1 - exp(-[(1 - x) low + mid + upper]) with a fraction x of the low band flattened
    /// (a game trail); x = 0 is the patch's canopy cover.
    [[nodiscard]] double cover(double flattened_low_fraction = 0.0) const noexcept;
};

class EcoPatchGrid {
public:
    // Read-only completed-tick verification; excludes observation counters and scratch.
    void append_state_digest(StateDigestBuilder& digest) const;

    explicit EcoPatchGrid(PatchEcologyConfig config);

    [[nodiscard]] const PatchEcologyConfig& config() const noexcept { return config_; }
    [[nodiscard]] bool enabled() const noexcept { return config_.enabled; }
    [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t height() const noexcept { return height_; }
    [[nodiscard]] double cell_size() const noexcept { return config_.cell_size; }
    [[nodiscard]] std::size_t patch_count() const noexcept { return nutrient_fast_.size(); }

    void resize_for_world(double world_width, double world_height);
    [[nodiscard]] EcoPatchId patch_at(const Vec3& position) const noexcept;
    [[nodiscard]] PatchGrowthFactors sample(EcoPatchId patch_id, std::uint8_t plant_species_id = 0) const noexcept;
    [[nodiscard]] PatchGrowthFactors sample(const Vec3& position, std::uint8_t plant_species_id = 0) const noexcept;
    // Optical cover by height band; own leaf area is excluded from shading.
    [[nodiscard]] double light_availability(const Vec3& position, double height,
                                            double own_leaf_area = 0.0) const noexcept;
    [[nodiscard]] double canopy_cover(EcoPatchId patch_id) const noexcept;
    /// The three band depths behind canopy_cover(); zero for an invalid patch.
    [[nodiscard]] CanopyOpticalDepth canopy_optical_depth(EcoPatchId patch_id) const noexcept;
    [[nodiscard]] PatchFoodGradientSignal food_field_gradient(
        const Vec3& position) const noexcept;
    [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> coords(EcoPatchId patch_id) const noexcept;
    [[nodiscard]] Vec3 patch_center(EcoPatchId patch_id) const noexcept;
    void refresh_plant_aggregates(const entt::registry& registry,
                                  double sensory_support_radius = 128.0,
                                  const PlantSpeciesRegistry* species_registry = nullptr);
    void begin_consumer_demand_window() noexcept;
    void record_consumer_demand(const Vec3& position, double energy) noexcept;
    [[nodiscard]] double edible_biomass_local_demand_ratio(
        const entt::registry& registry) const noexcept;

    void queue_impact(PatchImpact impact);
    void apply_queued_impacts();
    void update_resources(double dt, std::uint64_t tick);
    [[nodiscard]] std::vector<PatchTelemetrySnapshot> collect_telemetry(std::uint64_t tick,
                                                                        double sim_time,
                                                                        std::uint32_t max_rows) const;
    [[nodiscard]] std::span<const PatchImpact> last_resolved_impacts() const noexcept {
        return last_resolved_impacts_;
    }
    void clear_interval_counters() noexcept;

private:
    [[nodiscard]] std::size_t index(std::uint32_t ix, std::uint32_t iz) const noexcept {
        return static_cast<std::size_t>(iz) * width_ + ix;
    }
    [[nodiscard]] double total_biomass(std::size_t i) const noexcept;
    void mark_dirty(EcoPatchId patch_id) noexcept;
    void classify_stage(std::size_t i) noexcept;

    PatchEcologyConfig config_{};
    std::uint32_t width_{0};
    std::uint32_t height_{0};
    std::vector<float> nutrient_fast_{};
    std::vector<float> nutrient_slow_{};
    std::vector<float> moisture_{};
    std::vector<float> grazing_short_{};
    std::vector<float> grazing_long_{};
    std::vector<float> traffic_{};
    std::vector<float> danger_{};
    std::vector<float> corpse_nutrients_{};
    std::vector<float> disturbance_{};
    std::array<std::vector<double>, kEcoPatchGuildCount> biomass_{};
    std::array<std::vector<double>, 3> canopy_{};
    std::vector<double> food_field_{};
    std::vector<double> food_field_scratch_{};
    std::vector<double> food_field_prefix_{};
    std::uint32_t food_field_support_cells_{1};
    std::vector<std::uint32_t> plant_count_{};
    std::vector<double> consumer_demand_by_patch_{};
    std::vector<float> recent_food_gain_{};
    std::vector<float> recent_births_{};
    std::vector<float> recent_deaths_{};
    std::vector<EcoPatchStage> stage_{};
    std::vector<std::uint8_t> dirty_{};
    std::vector<std::uint16_t> version_{};
    std::vector<EcoPatchId> dirty_indices_{};
    std::vector<PatchImpact> queued_impacts_{};
    std::vector<PatchImpact> last_resolved_impacts_{};
    std::uint32_t sequence_counter_{0};
};

class PatchResourceSystem final : public ISystem {
public:
    explicit PatchResourceSystem(PatchEcologyConfig config) noexcept : config_(config) {}
    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        const auto& [config] = *this;
        digest.add(config);
        return StateDigestCoverage::Covered;
    }
    [[nodiscard]] std::string_view name() const noexcept override { return "patch_resources"; }

private:
    PatchEcologyConfig config_{};
};

class PatchImpactResolveSystem final : public ISystem {
public:
    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        // Queued impacts and fields are owned by the checkpointed EcoPatchGrid.
        (void)digest;
        return StateDigestCoverage::Covered;
    }
    [[nodiscard]] std::string_view name() const noexcept override { return "patch_impact_resolve"; }
};

}  // namespace evolution::sim
