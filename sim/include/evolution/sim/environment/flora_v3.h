#pragma once

#include <memory>

// FloraV3 (EVOL_FLORA_V3=1): seven conserved inheritable loci, one foliage economy placed in seven
// physical height bands, LMA leaf economics, funded hydraulic/structural wood, cross-cell shadow
// CSR, earned maturity-gated embryo/pulp reproduction and an integer C/N/W/E ledger.
// Port of the reference contract analysis/flora_v3_architecture/{flora_v3.hpp, morphology.hpp,
// bench.cpp}; the derivations and attack bounds are in findings.md and handoff.md there.
// Coefficients are per ecological round; one round runs per coarse commit (30 ticks).

#include <array>
#include <cstdint>
#include <limits>
#include <vector>

#include "evolution/sim/environment/plant_morphology.h"

namespace evolution::sim {
struct CanopyOptics;
class JobSystem;
class StateDigestBuilder;
}  // namespace evolution::sim

namespace evolution::sim::flora_v3 {

using Q = std::int64_t;
using Id = std::uint64_t;
inline constexpr int kBands = 7, kMaxRadius = 4, kSlots = 2;
inline constexpr std::array<float, kBands> kLevels{0.05F, 0.20F, 0.55F, 1.2F, 2.7F, 5.0F, 8.0F};
inline constexpr int kEmbryoLots = 32, kRipeRounds = 5, kMaturityRounds = 14;
/// Maximum standing water depth (metres) where emergent/aquatic flora can root.
inline constexpr double kMaxAquaticRootDepth = 0.90;
/// Deepest sheltered cove water (metres) that holds rootless floating mats; deeper water is open_water.
inline constexpr double kMaxFloatingMatDepth = 2.20;
/// A cove lies within this distance (metres) of the nearest dry cell; farther deep water is exposed open_water.
inline constexpr double kCoveShoreReach = 8.0;
/// Rounds an uneaten fleshy fruit lies intact on the ground (at kLevels[0]) before its pulp rots.
inline constexpr int kFallenRounds = 4;
/// Animal-ledger nitrogen in one lot: the mouth books grams / 32, so one N quantum is 1/32.
inline constexpr double kLotNitrogen = 1.0 / 32.0;
/// Gut handles carry this tag so a V2 or legacy id can never address a V3 packet.
inline constexpr Id kHandleTag = Id{1} << 63U;
using Layers = std::array<int, kBands>;
/// C, N, water, energy quanta. One tissue lot is (4, 1, 1, 4).
using Inventory = std::array<Q, 4>;
enum Element : int { kC, kN, kWater, kEnergy };
[[nodiscard]] constexpr Inventory lot_atoms(Q lots) noexcept { return {4 * lots, lots, lots, 4 * lots}; }

/// All loci in [0, 255]. Zero expressed wood and pulp are reachable from either side of their
/// developmental thresholds by additive mutation.
struct Genome {
    std::uint8_t lma{0}, cambium{0}, branching{0}, basal{0}, dissection{0}, pulp{0}, prickle{0};
};
/// A founder samples each locus uniformly; a child adds a keyed displacement in [-16, 16].
[[nodiscard]] Genome genome(Id key, const Genome* parent = nullptr) noexcept;
[[nodiscard]] constexpr int effective_lma(const Genome& g) noexcept { return 40 + 200 * g.lma / 255; }
[[nodiscard]] constexpr int pulp_cost(const Genome& g) noexcept { return (g.pulp > 175 ? g.pulp - 175 : 0) / 5; }

struct Plant {
    Id id{0};  ///< 0: empty seat.
    Id lineage{0};
    Genome g{};
    Layers leaf{}, turnover_carry{};
    int wood{0}, roots{0}, thorn{0}, reserve{0}, embryo{0}, flesh{0}, ripe_age{0}, age{0}, generation{0};
    int root_carry{0}, wood_carry{0}, thorn_carry{0}, damage{0};
    /// Prickle apportionment epoch, reset at every growth commit: split bites telescope exactly.
    int attach_leaves{0}, attach_thorns{0}, eaten_leaves{0};
};
[[nodiscard]] int leaf_lots(const Plant& p) noexcept;
[[nodiscard]] int living(const Plant& p) noexcept;

struct Cell {
    Q air_c{4000000}, mineral{1500000}, water{2000}, vapour{5000000};
    Q litter{0}, heat{0};
    int rain{0};             ///< Wet-season recharge demand per round.
    double compaction{0.0};  ///< Trail seal s in [0, 1] at the last commit.
    double wetness{0.0};     ///< Moisture index v in [0, 1] (valley rank and biome) that sets `rain`.
    double water_depth{0.0}; ///< Standing water depth in metres (0 on dry land; <= kMaxAquaticRootDepth is rootable littoral).
    bool open_water{false};  ///< Uncolonizable deep or exposed water; crowns may still shade it.
};
/// A sheltered cove deeper than reeds can root: only floating mats hold its seats.
[[nodiscard]] constexpr bool floating_mat(const Cell& c) noexcept {
    return !c.open_water && c.water_depth > kMaxAquaticRootDepth;
}
/// Only unlignified (no cambium share), soft-leafed (effective LMA < 120) genomes float as mats.
[[nodiscard]] constexpr bool floats(const Genome& g) noexcept { return g.cambium <= 80 && effective_lma(g) < 120; }
/// Normalized soil moisture for presentation (moss finish, splat): water / (water + opening).
[[nodiscard]] double moisture(const Cell& c) noexcept;

/// Expressed shape of one seat. `area` is optical area in 1/1024 m^2 per band.
struct Footprint {
    int count{0}, disk{0}, stems{0}, top_band{0}, lma{0};
    double height{0.0}, radius{0.0};
    Layers area{};
};
[[nodiscard]] Footprint shape(const Plant& p, double cell_m, double water_depth = 0.0) noexcept;
/// Pure snapshot projection of a committed plant, its footprint and the anchor's moisture.
[[nodiscard]] PlantMorphologyV3 express(const Plant& p, const Footprint& f, double wetness) noexcept;
/// Oral line resistance in N/m of the plant's leaf material: 38 + 72x + 192d.
[[nodiscard]] double leaf_resistance(const Plant& p) noexcept;
inline constexpr double kPulpResistance = 38.0;

struct Edge {
    int seat{0}, ordinal{0};
    Layers credit{};
};

/// One funded embryo, held in its source seat's slot from release to settlement. `carried`: an
/// animal swallowed it; while it is in a gut, `due` is kInGut. `pulp`: the flesh of a fallen fruit
/// lying intact at `destination` until it is eaten or settles (then it goes to that cell's litter).
inline constexpr int kInGut = std::numeric_limits<int>::max();
struct Packet {
    Id id{0}, lineage{0};
    Genome genome{};
    int destination{0}, lots{0}, generation{0}, due{0};
    bool carried{false}, fleshed{false};
    int pulp{0};
};

struct Config {
    std::uint32_t cadence_ticks{30};  ///< One ecological round per coarse commit.
    double founder_fraction{0.31};    ///< Share of land seats holding a 32-lot founder.
    Q photons_per_m2{2200};           ///< Incident quanta per m^2 and round at full daylight.
};

struct Metrics {
    Q births{0}, carried_births{0}, fruit_births{0}, dry_births{0}, deaths{0}, fruits{0};
    Q bites{0}, browse_raises{0}, swallowed{0}, drowned{0}, failed{0};
    Q fallen{0}, fallen_swallowed{0};
};

/// One mouth contact. Vertical reach is metres above the anchor's ground.
struct BiteRequest {
    int seat{-1};
    Id plant_id{0};  ///< A request whose seat no longer holds this plant is void.
    double reach{0.0};
    int service{0};  ///< Whole grams of oral service available for this contact.
    bool gut_slot_free{false};
    /// Addresses the fallen fruit in `seat`'s packet slot; `plant_id` is then the packet id.
    bool fallen{false};
};
/// Exact tissue moved by one contact. Leaves, prickles and pulp go to the mouth; the embryo stays
/// in the packet bank under `handle` while the carrier holds it. Pulp is eaten bite by bite and
/// the embryo is swallowed whole with the last pulp, at no oral service.
struct BiteQuote {
    int leaf{0}, thorn{0}, pulp{0}, embryo{0};
    [[nodiscard]] int grams() const noexcept { return leaf + thorn + pulp; }
    [[nodiscard]] int service() const noexcept { return grams(); }
};

/// The flora grid. Two seats per cell (seat = 2 cell + slot), one packet slot per seat, and a
/// receiver-major CSR of crown shadows. An update never allocates after the CSR reaches its peak.
struct World {
    int width{0}, depth{0};
    double cell_m{1.0};
    int round{0};
    Id key{0};
    Config config{};
    std::vector<Cell> cells;
    std::vector<Plant> plants;
    std::vector<Footprint> shapes;  ///< Published epoch: the CSR below was built from these.
    std::vector<Packet> packets;
    std::vector<int> offsets, cursor, ground_light;
    std::vector<Edge> edges;
    std::vector<Layers> photons;
    std::vector<float> irradiance;                 ///< Normalized ground light of the published epoch.
    std::vector<PlantMorphologyV3> morphology;     ///< Per seat; refreshed on every bite.
    std::vector<Metrics> counts;                   ///< Per cell: written only by its owner.
    Metrics settled{};                             ///< Serial packet settlement.
    Inventory opening{}, exported{}, imported{};
    Q solar_input{0};
    /// Animal nitrogen returned below one whole quantum, in quanta; it joins the next deposit.
    double import_carry{0.0};

    void reset(int width_cells, int depth_cells, double cell_size_m, Id seed_key, const Config& cfg);
    /// Places identical 32-lot founders on land seats, publishes and books the opening balance.
    void seed_founders();
    /// Books the opening balance of the current state (fixtures).
    void open_ledger();
    /// One ecological round at `daylight` in [0, 1].
    void update(double daylight, JobSystem* jobs);

    // Phases, in update order; public for fixtures.
    /// Rebuilds shapes and the CSR from the current plants, then splits `sky` quanta per cell.
    void illuminate(Q sky, bool credit, JobSystem* jobs);
    void local(int cell);
    void settle();
    void publish(JobSystem* jobs);
    /// Opts into the presentation projection. Called on the snapshot publisher thread.
    [[nodiscard]] std::shared_ptr<const CanopyOptics> canopy_optics() const;

    [[nodiscard]] BiteQuote quote(const BiteRequest& request) const noexcept;
    /// Re-derives the quote from current state and applies it once. Returns what moved and, for a
    /// swallowed embryo, the handle (0 otherwise).
    BiteQuote commit(const BiteRequest& request, Id* handle) noexcept;
    /// Idempotent: a stale, duplicated or foreign handle changes nothing and returns false.
    bool drop_packet(Id handle, int cell) noexcept;
    /// Mineralised animal tissue (dung, carcass decay, a body that never became a carcass) keyed
    /// by animal-ledger nitrogen units, returning the full grazed lot stoichiometry (4 C -> air_c,
    /// 1 N -> mineral, 1 W -> vapour) into the cell under (x, z). Whole quanta are booked as
    /// `imported`; the remainder waits in `import_carry`, so nothing is refused or lost.
    void deposit_nitrogen(double x, double z, double nitrogen) noexcept;
    [[nodiscard]] int cell_at(double x, double z) const noexcept;
    [[nodiscard]] double anchor_x(int seat) const noexcept { return ((seat / kSlots) % width + 0.5) * cell_m; }
    [[nodiscard]] double anchor_z(int seat) const noexcept { return ((seat / kSlots) / width + 0.5) * cell_m; }
    [[nodiscard]] Q cell_unit() const noexcept;

    /// C/N/W/E over every store; `ok` is cleared on a negative or unfunded store.
    [[nodiscard]] Inventory inventory(bool* ok = nullptr) const;
    /// Inventory equals the opening plus admitted light and animal imports minus mouth exports.
    [[nodiscard]] bool balanced() const;
    [[nodiscard]] Inventory residual() const;
    [[nodiscard]] std::size_t live_plants() const noexcept;
    [[nodiscard]] Metrics totals() const noexcept;
    void append_state_digest(StateDigestBuilder& digest) const;

private:
    void project_canopy_optics(std::uint64_t commit_tick, JobSystem* jobs) const;
    mutable std::shared_ptr<const CanopyOptics> canopy_optics_;
};

}  // namespace evolution::sim::flora_v3
