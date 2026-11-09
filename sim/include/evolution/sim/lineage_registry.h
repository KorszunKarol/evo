#pragma once

#include <cstdint>
#include <unordered_map>

#include "evolution/genetics/genome_types.h"
#include "evolution/sim/components/core.h"

namespace evolution::sim {

class StateDigestBuilder;
struct EcologicalFitnessLedgerComponent;

struct LineageSummary {
    LineageId lineage_id{0};
    LineageId founder_lineage{0};
    LineageId parent_a{0};
    LineageId parent_b{0};
    genetics::GenomeId genome_id{0};
    std::uint32_t generation{0};
    std::uint64_t births{0};
    std::uint64_t deaths{0};
    std::uint64_t maturities{0};
    std::uint64_t offspring_survival_events{0};
};

class LineageRegistry {
public:
    void append_state_digest(StateDigestBuilder& digest) const;

    [[nodiscard]] LineageId create_founder(genetics::GenomeId genome_id);
    [[nodiscard]] LineageId create_child(LineageId parent_lineage_a,
                                         LineageId parent_lineage_b,
                                         genetics::GenomeId genome_id);

    void record_birth(LineageId lineage_id);
    void record_death(LineageId lineage_id, const EcologicalFitnessLedgerComponent& ledger);
    void record_maturity(LineageId lineage_id);
    void record_offspring_survival(LineageId parent_lineage_id);

    [[nodiscard]] LineageSummary summary(LineageId lineage_id) const;
    [[nodiscard]] std::size_t size() const noexcept { return summaries_.size(); }

private:
    LineageId next_id_{1};
    std::unordered_map<genetics::GenomeId, LineageId> founders_by_genome_{};
    std::unordered_map<LineageId, LineageSummary> summaries_{};
};

}  // namespace evolution::sim
