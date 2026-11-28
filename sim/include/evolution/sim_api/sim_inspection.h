#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "evolution/sim/components/core.h"
#include "evolution/sim/math_types.h"

namespace evolution::sim_api {

enum class EntityKind {
    Unknown,
    Plant,
    Creature,
};

struct EntityInspection {
    sim::EntityStableId id{0};
    EntityKind kind{EntityKind::Unknown};
    sim::Vec3 position{};
    sim::Vec3 velocity{};
    double energy{0.0};
    double max_energy{0.0};
    double health{0.0};
    double max_health{0.0};
    double age{0.0};
    double max_age{0.0};
    std::uint64_t genome_id{0};
    std::uint32_t species_id{0};
    std::uint64_t lineage_id{0};
    std::uint32_t generation{0};
    std::uint32_t offspring_count{0};
    sim::DietType diet{sim::DietType::Herbivore};
    std::string name{};
};

/// One of the 42 contract input ports. Node id = index.
struct BrainPortInspection {
    std::uint16_t index{0};
    std::string name{};
    std::int8_t side{0};        ///< -1 left, 0 midline, +1 right
    bool antisymmetric{false};  ///< flips sign under left/right reflection
};

enum class BrainNodeRole {
    Hidden,
    Output,
};

/// A hidden or output neuron. Node ids: [0, ports) inputs, then hidden, then outputs.
struct BrainNodeInspection {
    std::uint16_t id{0};
    BrainNodeRole role{BrainNodeRole::Hidden};
    std::string name{};
    std::int8_t side{0};
    float activation{0.0f};
    float bias{0.0f};
    float tau_s{0.0f};
};

struct BrainEdgeInspection {
    std::uint16_t source{0};
    std::uint16_t target{0};
    std::uint8_t channel{0};
    float base_weight{0.0f};       ///< developed w0 = soft_thresh(rx . tx, theta)
    float effective_weight{0.0f};  ///< w0 * g_channel at the current state
};

/// A receptor-ligand affinity channel and its live neuromodulated gain.
struct BrainChannelInspection {
    std::uint8_t index{0};
    bool antisymmetric{false};
    float gain{0.0f};          ///< g_c = clip(base + U @ modulators + plastic_offset, -2, 2)
    float base{0.0f};
    float plastic_offset{0.0f};
    float eligibility{0.0f};
    bool plastic{false};
    std::uint32_t edge_count{0};
};

/// Live view of an AffinityBrain: its developed graph plus the current neural state.
struct BrainInspection {
    sim::EntityStableId id{0};
    std::vector<BrainPortInspection> ports{};
    std::vector<BrainNodeInspection> nodes{};
    std::vector<BrainEdgeInspection> edges{};
    std::vector<BrainChannelInspection> channels{};
    std::array<float, 4> modulators{};  ///< hunger, thirst, valence, pain
    std::uint32_t physical_synapses{0};
    double metabolic_cost{0.0};
};

struct PickRay {
    sim::Vec3 origin{};
    sim::Vec3 direction{0.0, -1.0, 0.0};
    double max_distance{1'000.0};
};

struct QueryShape {
    sim::Vec3 center{};
    double radius{10.0};
};

struct QueryFilter {
    bool include_plants{true};
    bool include_creatures{true};
};

}  // namespace evolution::sim_api
