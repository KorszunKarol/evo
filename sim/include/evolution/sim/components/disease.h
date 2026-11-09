#pragma once

#include <array>
#include <cstdint>

namespace evolution::sim {

struct ImmunityComponent {
    std::array<std::uint32_t, 2> receptors{};
    float investment{0.2F};
};

struct PathogenStrain {
    std::uint32_t antigen{0};
    float virulence{0.35F};
    float transmissibility{1.0F};
    std::uint64_t lineage{0};
    std::uint64_t generation{0};
};

struct InfectionComponent {
    PathogenStrain strain{};
    double load{0.05};
    double time_infected{0.0};
};

struct ImmuneMemoryComponent {
    std::array<std::uint32_t, 4> antigens{};
    std::uint8_t count{0};
    std::uint8_t next{0};
};

// Installed before phenotype creation. Missing/disabled config preserves legacy behavior.
struct DiseaseConfig {
    bool enabled{false};
    std::uint64_t seed{1};
    std::uint32_t cadence_ticks{6};
    std::uint64_t introduction_tick{600};
    std::uint32_t initial_infections{8};
    double spillover_rate{0.0}; // novel exposures / host / second
    double recognition_midpoint{24.0};
    double recognition_width{2.0};
    double investment_resistance{0.35};
    double growth_rate{0.9};
    double clearance_base{0.12};
    double clearance_investment{0.15};
    double clearance_recognition{0.8};
    // An induced response is necessary: constant clearance otherwise permits an
    // indefinitely chronic positive-load equilibrium and cannot produce SIR recovery.
    double adaptive_delay{8.0};
    double adaptive_clearance{1.2};
    double initial_load{0.05};
    double clear_load{0.001};
    double lethal_load{0.65};
    double max_energy_drain{6.0};
    double contact_margin{0.15};
    double transmission_max{1.2};
    double virulence_half{0.2};
    double predation_exposure{1.0};
    double vertical_probability{0.03};
    double antigen_bit_mutation{0.3 / 32.0};
    double virulence_mutation_sd{0.025};
    double transmissibility_mutation_sd{0.025};
    float introduction_virulence{0.35F};
    float introduction_transmissibility{1.0F};
};

// Cumulative event counters; snapshot producers take their own interval deltas.
struct DiseaseState {
    bool introduction_done{false};
    std::uint64_t total_infections{0};
    std::uint64_t total_recoveries{0};
    std::uint64_t total_deaths{0};
    std::uint64_t last_update_tick{0};
};

} // namespace evolution::sim
