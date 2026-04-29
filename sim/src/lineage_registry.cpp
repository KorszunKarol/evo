#include "evolution/sim/lineage_registry.h"

namespace evolution::sim {

LineageId LineageRegistry::create_founder(genetics::GenomeId genome_id) {
    if (const auto it = founders_by_genome_.find(genome_id); it != founders_by_genome_.end()) {
        return it->second;
    }
    const LineageId id = next_id_++;
    founders_by_genome_[genome_id] = id;
    summaries_[id] = LineageSummary{
        .lineage_id = id,
        .founder_lineage = id,
        .genome_id = genome_id,
        .generation = 0,
    };
    return id;
}

LineageId LineageRegistry::create_child(LineageId parent_lineage_a,
                                        LineageId parent_lineage_b,
                                        genetics::GenomeId genome_id) {
    const LineageId id = next_id_++;
    LineageId founder = id;
    std::uint32_t generation = 0;
    if (const auto it = summaries_.find(parent_lineage_a); it != summaries_.end()) {
        founder = it->second.founder_lineage != 0 ? it->second.founder_lineage : parent_lineage_a;
        generation = std::max(generation, it->second.generation + 1);
    }
    if (const auto it = summaries_.find(parent_lineage_b); it != summaries_.end()) {
        if (founder == id) {
            founder = it->second.founder_lineage != 0 ? it->second.founder_lineage : parent_lineage_b;
        }
        generation = std::max(generation, it->second.generation + 1);
    }
    summaries_[id] = LineageSummary{
        .lineage_id = id,
        .founder_lineage = founder,
        .parent_a = parent_lineage_a,
        .parent_b = parent_lineage_b,
        .genome_id = genome_id,
        .generation = generation,
    };
    return id;
}

void LineageRegistry::record_birth(LineageId lineage_id) {
    if (lineage_id != 0) {
        ++summaries_[lineage_id].births;
        summaries_[lineage_id].lineage_id = lineage_id;
    }
}

void LineageRegistry::record_death(LineageId lineage_id, const EcologicalFitnessLedgerComponent& ledger) {
    if (lineage_id == 0) {
        return;
    }
    auto& summary = summaries_[lineage_id];
    summary.lineage_id = lineage_id;
    ++summary.deaths;
    summary.last_ecological_score = ledger.ecological_score;
    summary.last_selection_multiplier = ledger.selection_multiplier;
}

void LineageRegistry::record_maturity(LineageId lineage_id) {
    if (lineage_id != 0) {
        ++summaries_[lineage_id].maturities;
        summaries_[lineage_id].lineage_id = lineage_id;
    }
}

void LineageRegistry::record_offspring_survival(LineageId parent_lineage_id) {
    if (parent_lineage_id != 0) {
        ++summaries_[parent_lineage_id].offspring_survival_events;
        summaries_[parent_lineage_id].lineage_id = parent_lineage_id;
    }
}

LineageSummary LineageRegistry::summary(LineageId lineage_id) const {
    if (const auto it = summaries_.find(lineage_id); it != summaries_.end()) {
        return it->second;
    }
    return LineageSummary{.lineage_id = lineage_id};
}

}  // namespace evolution::sim
