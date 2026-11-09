#include "evolution/sim/species_index_system.h"
#include "evolution/sim/components/core.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include <spdlog/spdlog.h>

#include "evolution/sim/telemetry_system.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

SpeciesIndexSystem::SpeciesIndexSystem(genetics::GenomeStorage& storage,
                                       const genetics::ReproConfig& config,
                                       std::size_t target_species_count,
                                       double initial_threshold,
                                       double update_interval_s,
                                       bool verbose_logs,
                                       std::size_t max_genomes_per_tick) noexcept
    : storage_(storage)
    , config_(config)
    , target_species_count_(target_species_count)
    , threshold_(initial_threshold)
    , update_interval_s_(std::max(0.0, update_interval_s))
    , verbose_logs_(verbose_logs)
    , max_genomes_per_tick_(max_genomes_per_tick) {}

void SpeciesIndexSystem::tick(SimulationContext& context) {
    if (rebuild_in_progress_) {
        ContinueIncrementalPass(context);
        return;
    }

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
    // Storage fallback only for worlds that never had creatures (isolated unit tests).
    // After an extinction it re-clustered the whole genome archive on every pass (38.9% of
    // tick time in Codex C's post-extinction profile).
    if (!genome_list_.empty()) {
        seen_live_creatures_ = true;
    } else if (!seen_live_creatures_) {
        genome_list_ = storage_.ids();
    }
    std::sort(genome_list_.begin(), genome_list_.end());

    if (max_genomes_per_tick_ > 0 && genome_list_.size() > max_genomes_per_tick_) {
        StartIncrementalPass();
        ContinueIncrementalPass(context);
        return;
    }

    UpdateClustering();
    PublishPendingMap(context);
}

void SpeciesIndexSystem::StartIncrementalPass() {
    pending_species_map_.clear();
    pending_representatives_.clear();
    pending_representatives_.reserve(std::min<std::size_t>(genome_list_.size(), target_species_count_ * 2 + 8));
    pending_next_species_id_ = 1;
    pending_cursor_ = 0;
    rebuild_in_progress_ = true;
}

void SpeciesIndexSystem::ContinueIncrementalPass(SimulationContext& context) {
    const std::size_t budget = std::max<std::size_t>(1, max_genomes_per_tick_);
    const std::size_t end = std::min(genome_list_.size(), pending_cursor_ + budget);

    for (; pending_cursor_ < end; ++pending_cursor_) {
        const genetics::GenomeId genome_id = genome_list_[pending_cursor_];
        const auto* genome = storage_.get(genome_id);
        if (genome == nullptr) {
            continue;
        }
        pending_species_map_[genome_id] =
            AssignGenome(genome_id, pending_representatives_, pending_next_species_id_);
    }

    if (pending_cursor_ >= genome_list_.size()) {
        rebuild_in_progress_ = false;
        species_count_ = pending_next_species_id_ - 1;
        AdjustThreshold(species_count_);

        if (species_count_ > 0 && verbose_logs_) {
            std::unordered_map<SpeciesId, std::size_t> species_sizes;
            for (const auto& [_, species_id] : pending_species_map_) {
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

        PublishPendingMap(context);
    }
}

void SpeciesIndexSystem::PublishPendingMap(SimulationContext& context) {
    auto old_species_map = species_map_;
    species_map_ = std::move(pending_species_map_);
    pending_representatives_.clear();
    pending_next_species_id_ = 1;
    pending_cursor_ = 0;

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
        pending_species_map_.clear();
        species_count_ = 0;
        return;
    }

    pending_species_map_.clear();
    std::vector<std::pair<genetics::GenomeId, SpeciesId>> representatives;
    representatives.reserve(std::min<std::size_t>(genome_list_.size(), target_species_count_ * 2 + 8));
    SpeciesId next_species_id = 1;

    for (genetics::GenomeId genome_id : genome_list_) {
        const auto* genome = storage_.get(genome_id);
        if (genome == nullptr) continue;

        pending_species_map_[genome_id] =
            AssignGenome(genome_id, representatives, next_species_id);
    }

    species_count_ = next_species_id - 1;
    AdjustThreshold(species_count_);

    if (species_count_ > 0 && verbose_logs_) {
        std::unordered_map<SpeciesId, std::size_t> species_sizes;
        for (const auto& [_, species_id] : pending_species_map_) {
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

SpeciesId SpeciesIndexSystem::AssignGenome(
    genetics::GenomeId genome_id,
    std::vector<std::pair<genetics::GenomeId, SpeciesId>>& representatives,
    SpeciesId& next_species_id) const {
    const auto* genome = storage_.get(genome_id);
    if (genome == nullptr) {
        return 0;
    }

    SpeciesId assigned_species = 0;
    double min_distance = threshold_;

    for (const auto& [existing_id, existing_species] : representatives) {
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
        representatives.emplace_back(genome_id, assigned_species);
    }
    return assigned_species;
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
