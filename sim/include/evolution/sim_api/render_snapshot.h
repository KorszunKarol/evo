#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "evolution/sim_api/sim_snapshot.h"

namespace evolution::sim_api {

using StableId = std::uint64_t;

struct DirtyRange {
    std::uint32_t begin{0};
    std::uint32_t end{0};
};

struct RenderSnapshotHeader {
    std::uint64_t snapshot_seq{0};
    std::uint64_t tick{0};
    double sim_time_s{0.0};
    double fixed_dt_s{1.0 / 60.0};
};

struct RenderSnapshotDiff {
    bool full_refresh{true};
    std::vector<DirtyRange> dirty_creature_ranges{};
    std::vector<DirtyRange> dirty_plant_ranges{};
    std::vector<StableId> spawned_creatures{};
    std::vector<StableId> removed_creatures{};
    std::vector<StableId> spawned_plants{};
    std::vector<StableId> removed_plants{};

    void clear_keep_capacity() {
        full_refresh = true;
        dirty_creature_ranges.clear();
        dirty_plant_ranges.clear();
        spawned_creatures.clear();
        removed_creatures.clear();
        spawned_plants.clear();
        removed_plants.clear();
    }
};

struct RenderSnapshot {
    RenderSnapshotHeader header{};
    WorldSnapshot world{};
    RenderSnapshotDiff diff{};

    void clear_keep_capacity() {
        header = {};
        world = {};
        diff.clear_keep_capacity();
    }
};

struct RenderFrameView {
    std::shared_ptr<const RenderSnapshot> previous{};
    std::shared_ptr<const RenderSnapshot> current{};
    float alpha{1.0F};
    bool has_pair{false};

    [[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(current); }
};

}  // namespace evolution::sim_api
