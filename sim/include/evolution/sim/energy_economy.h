#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include <entt/entt.hpp>

namespace evolution::sim {

class SoilVolume;
class StateDigestBuilder;

enum class EnergyEconomyMode : std::uint8_t {
    Legacy,
    V2Shadow,
    V2Active,
};

[[nodiscard]] std::string_view to_string(EnergyEconomyMode mode) noexcept;
[[nodiscard]] std::optional<EnergyEconomyMode>
parse_energy_economy_mode(std::string_view value) noexcept;

// Signed effects on the legacy stored-energy total. Positive values add stored
// energy; negative values remove it. Internal transfers should net to zero.
enum class EnergyFlowKind : std::uint8_t {
    ExternalInput,
    MetabolicDissipation,
    LocomotionDissipation,
    HydrationDissipation,
    HerbivoryConversion,
    DigestionDissipation,
    PredationConversion,
    ReproductionConversion,
    LifecycleAdjustment,
    PlantSeedingAdjustment,
    DeathExport,
    PlantCleanupExport,
    PopulationControlAdjustment,
    GodToolAdjustment,
    Count,
};

constexpr std::size_t kEnergyFlowKindCount =
    static_cast<std::size_t>(EnergyFlowKind::Count);

struct EnergyStockSnapshot {
    double creature_metabolic{0.0};
    double creature_gut_substrate{0.0};
    double plant_stored{0.0};
    std::uint64_t creature_count{0};
    std::uint64_t plant_count{0};

    [[nodiscard]] double total_stored() const noexcept {
        return creature_metabolic + creature_gut_substrate + plant_stored;
    }
};

struct NitrogenStockSnapshot {
    double soil_mineral{0.0};
    double plant_stored{0.0};
    double creature_gut{0.0};

    [[nodiscard]] double total_stored() const noexcept {
        return soil_mineral + plant_stored + creature_gut;
    }
};

struct EnergyAccountingFrame {
    std::uint64_t tick{0};
    EnergyEconomyMode mode{EnergyEconomyMode::Legacy};
    EnergyStockSnapshot opening{};
    EnergyStockSnapshot closing{};
    std::array<double, kEnergyFlowKindCount> tracked_storage_effects{};
    double opening_discontinuity{0.0};
    double observed_storage_delta{0.0};
    double tracked_storage_delta{0.0};
    double closure_error{0.0};
    double primary_production{0.0};
    double consumer_demand{0.0};
    double edible_biomass_local_demand_ratio{0.0};
    double assimilated_energy{0.0};
    double metabolic_movement_expenditure{0.0};
    double reproductive_investment{0.0};
    double nutrient_uptake{0.0};
    double nutrient_return{0.0};
    NitrogenStockSnapshot opening_nitrogen{};
    NitrogenStockSnapshot closing_nitrogen{};
    double nitrogen_opening_discontinuity{0.0};
    double external_nitrogen_input{0.0};
    double nitrogen_export{0.0};
    double observed_nitrogen_delta{0.0};
    double nitrogen_closure_error{0.0};
    double cumulative_assimilated_energy{0.0};
    double cumulative_reproductive_investment{0.0};
    double resource_recovery_ticks{-1.0};
    bool resource_recovery_active{false};
    bool started{false};
    bool finalized{false};
};

[[nodiscard]] EnergyStockSnapshot
capture_legacy_energy_stocks(const entt::registry& registry) noexcept;
[[nodiscard]] NitrogenStockSnapshot
capture_nitrogen_stocks(const entt::registry& registry,
                        const SoilVolume* soil) noexcept;

class EnergyEconomyState {
public:
    void append_state_digest(StateDigestBuilder& digest) const;
    void set_mode(EnergyEconomyMode mode) noexcept { mode_ = mode; }
    [[nodiscard]] EnergyEconomyMode mode() const noexcept { return mode_; }
    [[nodiscard]] bool auditing_enabled() const noexcept {
        return mode_ != EnergyEconomyMode::Legacy;
    }

    void begin_tick(std::uint64_t tick,
                    const EnergyStockSnapshot& opening,
                    NitrogenStockSnapshot opening_nitrogen = {}) noexcept;
    void record_storage_effect(EnergyFlowKind kind, double signed_amount) noexcept;
    void record_primary_production(double energy, double nitrogen_uptake) noexcept;
    void record_consumer_demand(double energy) noexcept;
    void set_edible_biomass_local_demand_ratio(double ratio) noexcept;
    void record_assimilation(double energy, double nitrogen_return) noexcept;
    void record_nutrient_return(double nitrogen) noexcept;
    void record_external_nitrogen_input(double nitrogen) noexcept;
    void record_nitrogen_export(double nitrogen) noexcept;
    void record_reproductive_investment(double energy) noexcept;
    void finalize_tick(const EnergyStockSnapshot& closing,
                       NitrogenStockSnapshot closing_nitrogen = {}) noexcept;

    [[nodiscard]] const EnergyAccountingFrame* frame() const noexcept {
        return frame_.started ? &frame_ : nullptr;
    }

private:
    EnergyEconomyMode mode_{EnergyEconomyMode::Legacy};
    EnergyAccountingFrame frame_{};
    double previous_closing_total_{0.0};
    bool has_previous_closing_{false};
    double previous_closing_nitrogen_total_{0.0};
    bool has_previous_closing_nitrogen_{false};
    double cumulative_assimilated_energy_{0.0};
    double cumulative_reproductive_investment_{0.0};
    bool recovery_active_{false};
    double recovery_reference_biomass_{0.0};
    std::uint64_t recovery_start_tick_{0};
    std::uint32_t recovery_sustained_ticks_{0};
    double last_recovery_ticks_{-1.0};
};

}  // namespace evolution::sim
