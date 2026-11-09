#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/components/disease.h"
#include "evolution/sim/scheduler.h"


namespace evolution::sim {

[[nodiscard]] unsigned antigen_match(std::uint32_t antigen, std::uint32_t receptor) noexcept;
[[nodiscard]] double disease_recognition(std::uint32_t antigen,
    const ImmunityComponent& immunity, const ImmuneMemoryComponent* memory,
    const DiseaseConfig& config) noexcept;
[[nodiscard]] PathogenStrain mutate_pathogen(PathogenStrain strain,
    const DiseaseConfig& config, std::uint64_t seed) noexcept;
[[nodiscard]] double disease_transmission_rate(const PathogenStrain& strain,
    const DiseaseConfig& config) noexcept;

struct WithinHostStep {
    double load{0.0};
    double integrated_load{0.0};
    double elapsed{0.0};
    bool recovered{false};
};

// Exact piecewise logistic integration, including induced-clearance and recovery
// threshold crossings. Integrated load books exactly the same heat at any cadence.
[[nodiscard]] WithinHostStep advance_infection(double load, double time_infected,
    double recognition, double investment, double dt, const DiseaseConfig& config) noexcept;

// Serial application seam for contact, predation and birth. Exposure is a bounded
// event probability; callers convert continuous hazards with -expm1(-hazard).
[[nodiscard]] bool expose_to_pathogen(entt::registry& registry, entt::entity target,
    const PathogenStrain& strain, double exposure, std::uint64_t event_seed);

class DiseaseSystem final : public ISystem {
public:
    void tick(SimulationContext& context) override;
    [[nodiscard]] std::string_view name() const noexcept override { return "DiseaseSystem"; }
    StateDigestCoverage append_state_digest(StateDigestBuilder&) const override;

private:
    struct Source {
        entt::entity entity{entt::null};
        std::uint64_t id{0};
        std::size_t row{0};
        PathogenStrain strain{};
        double integrated_load{0.0};
    };
    struct Exposure {
        entt::entity target{entt::null};
        std::uint64_t target_id{0}, source_id{0};
        PathogenStrain strain{};
        double probability{0.0};
    };
    std::vector<entt::entity> hosts_{};
    std::vector<entt::entity> infected_{};
    std::vector<Source> sources_{};
    std::vector<Exposure> exposures_{};
};

} // namespace evolution::sim
