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
    DiseaseDissipation,
    Count,
};

constexpr std::size_t kEnergyFlowKindCount =
    static_cast<std::size_t>(EnergyFlowKind::Count);

struct EnergyStockSnapshot {
    double creature_metabolic{0.0};
    double creature_gut_substrate{0.0};
    double plant_stored{0.0};
    double carcass_stored{0.0};
    double tissue_stored{0.0};  ///< paid bodies' structural tissue
    double gut_seed_stored{0.0};  ///< seeds in transit in guts (EVOL_FLORA_V2 only)
    std::uint64_t creature_count{0};
    std::uint64_t plant_count{0};

    [[nodiscard]] double total_stored() const noexcept {
        return creature_metabolic + creature_gut_substrate + plant_stored + carcass_stored + tissue_stored +
               gut_seed_stored;
    }
};

struct NitrogenStockSnapshot {
    double soil_mineral{0.0};
    double plant_stored{0.0};
    double creature_gut{0.0};
    double gut_seed{0.0};  ///< seed N in transit in guts (EVOL_FLORA_V2 only)

    [[nodiscard]] double total_stored() const noexcept {
        return soil_mineral + plant_stored + creature_gut + gut_seed;
    }
};

struct EnergyAccountingFrame {
    std::uint64_t tick{0};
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

/// include_gut_seeds (EVOL_FLORA_V2): seed packets in guts are a stock, not an export.
[[nodiscard]] EnergyStockSnapshot
capture_legacy_energy_stocks(const entt::registry& registry, bool include_gut_seeds = false) noexcept;
[[nodiscard]] NitrogenStockSnapshot
capture_nitrogen_stocks(const entt::registry& registry,
                        const SoilVolume* soil,
                        bool include_gut_seeds = false) noexcept;

class EnergyEconomyState {
public:
    void append_state_digest(StateDigestBuilder& digest) const;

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
