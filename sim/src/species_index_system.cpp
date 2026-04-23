#include "evolution/sim/species_index_system.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include <spdlog/spdlog.h>

#include "evolution/sim/components.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

SpeciesIndexSystem::SpeciesIndexSystem(genetics::GenomeStorage& storage,
                                       const genetics::ReproConfig& config,
                                       std::size_t target_species_count,
                                       double initial_threshold,
                                       double update_interval_s,
                                       bool verbose_logs) noexcept
    : storage_(storage)
    , config_(config)
    , target_species_count_(target_species_count)
    , threshold_(initial_threshold)
    , update_interval_s_(std::max(0.0, update_interval_s))
    , verbose_logs_(verbose_logs) {}

void SpeciesIndexSystem::tick(SimulationContext& context) {
    if (update_interval_s_ > 0.0) {
        accumulator_ += context.fixed_dt();
        if (accumulator_ + 1e-9 < update_interval_s_) {
            return;
        }
        accumulator_ = std::fmod(accumulator_, update_interval_s_);
    }

    genome_list_.clear();
    auto creature_view = context.registry().view<GenomeHandleComponent>();
    for (auto entity : creature_view) {
        genome_list_.push_back(creature_view.get<GenomeHandleComponent>(entity).id);
    }
    // Fallback: if no living creatures with genomes, use all genomes in storage
    // (supports isolated unit tests that don't create ECS entities)
    if (genome_list_.empty()) {
        genome_list_ = storage_.ids();
    }

    auto old_species_map = species_map_;
    UpdateClustering();

    TelemetrySystem* telemetry = context.world().telemetry_system();

    if (telemetry != nullptr) {
        std::unordered_set<SpeciesId> old_species;
        for (const auto& [_, sid] : old_species_map) old_species.insert(sid);
        std::unordered_set<SpeciesId> new_species;
        for (const auto& [_, sid] : species_map_) new_species.insert(sid);

        for (SpeciesId sid : new_species) {
            if (!old_species.count(sid)) {
                genetics::GenomeId founding = 0;
                for (const auto& [gid, sp] : species_map_) {
                    if (sp == sid) { founding = gid; break; }
                }
                SpeciesCreatedData d;
                d.species_id = sid;
                d.founding_genome = founding;
                d.threshold = threshold_;
                telemetry->emit_species_created(context.simulation_time(), d);
            }
        }

        for (SpeciesId sid : old_species) {
            if (!new_species.count(sid)) {
                std::uint32_t last_pop = 0;
                for (const auto& [_, sp] : old_species_map) {
                    if (sp == sid) ++last_pop;
                }
                SpeciesExtinctData d;
                d.species_id = sid;
                d.last_population = last_pop;
                telemetry->emit_species_extinct(context.simulation_time(), d);
            }
        }
    }
}

void SpeciesIndexSystem::UpdateClustering() {
    if (genome_list_.empty()) {
        species_map_.clear();
        species_count_ = 0;
        return;
    }

    species_map_.clear();
    SpeciesId next_species_id = 1;

    for (genetics::GenomeId genome_id : genome_list_) {
        const auto* genome = storage_.get(genome_id);
        if (genome == nullptr) continue;

        SpeciesId assigned_species = 0;
        double min_distance = threshold_;

        for (const auto& [existing_id, existing_species] : species_map_) {
            const auto* existing_genome = storage_.get(existing_id);
            if (existing_genome == nullptr) continue;

            const double distance = genetics::compatibility_distance(*genome, *existing_genome, config_);
            if (distance < min_distance) {
                min_distance = distance;
                assigned_species = existing_species;
            }
        }

        if (assigned_species == 0) {
            assigned_species = next_species_id++;
        }
        species_map_[genome_id] = assigned_species;
    }

    species_count_ = next_species_id - 1;
    AdjustThreshold(species_count_);

    if (species_count_ > 0 && verbose_logs_) {
        std::unordered_map<SpeciesId, std::size_t> species_sizes;
        for (const auto& [_, species_id] : species_map_) {
            species_sizes[species_id]++;
        }

        std::size_t max_size = 0;
        std::size_t min_size = genome_list_.size();
        for (const auto& [_, size] : species_sizes) {
            max_size = std::max(max_size, size);
            min_size = std::min(min_size, size);
        }

        spdlog::info("SpeciesIndexSystem: {} species, threshold={:.3f}, sizes=[{}, {}]",
                     species_count_, threshold_, min_size, max_size);
    }
}

void SpeciesIndexSystem::AdjustThreshold(std::size_t current_species_count) {
    constexpr double kAdjustRate = 0.1;
    constexpr double kMinThreshold = 0.5;
    constexpr double kMaxThreshold = 10.0;

    if (current_species_count < target_species_count_) {
        threshold_ = std::max(kMinThreshold, threshold_ * (1.0 - kAdjustRate));
    } else if (current_species_count > target_species_count_ * 1.5) {
        threshold_ = std::min(kMaxThreshold, threshold_ * (1.0 + kAdjustRate));
    }
}

SpeciesId SpeciesIndexSystem::get_species(genetics::GenomeId genome_id) const noexcept {
    const auto it = species_map_.find(genome_id);
    return it != species_map_.end() ? it->second : 0;
}

}  // namespace evolution::sim
