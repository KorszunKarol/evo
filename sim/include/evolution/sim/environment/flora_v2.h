#pragma once

// FloraBiomesV2 (EVOL_FLORA_V2=1): living tissue as whole recipe lots on one integer ledger, a
// single hydraulic-head law for runoff, infiltration, trail sealing and nocturnal root lift, a
// height-ordered PPA canopy with three-band photon conservation, and the two-tip stem grammar.
// Port of the reference contract analysis/flora_biomes_v2/flora_v2.h and flora_arena.cpp; the
// equations and constants are derived and checked in analysis/flora_biomes_v2/findings.md.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <span>
#include <vector>

#include "evolution/sim/environment/plant_morphology.h"

namespace evolution::sim {
class JobSystem;
class StateDigestBuilder;
}  // namespace evolution::sim

namespace evolution::sim::flora_v2 {

using Q = std::int64_t;
using Id = std::uint64_t;

[[nodiscard]] constexpr Id mix(Id x) noexcept {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
[[nodiscard]] constexpr double unit(Id key) noexcept { return static_cast<double>(mix(key) >> 11) * 0x1p-53; }

enum Organ : int { low, high, root, wood, spine, toxin, fruit, seed, kOrgans };
enum Element : int { kC, kN, kWater, kEnergy, kSi, kElements };
using Lots = std::array<Q, kOrgans>;
using Elements = std::array<Q, kElements>;

/// Composition of one lot of organ k: C, N, bound water, chemical energy, Si.
[[nodiscard]] constexpr Elements recipe(int k) noexcept {
    return {4, k == toxin ? 3 : 1, 1, 4, k == spine ? 1 : 0};
}
[[nodiscard]] inline Q total(const Lots& a) noexcept { return std::accumulate(a.begin(), a.end(), Q{}); }
[[nodiscard]] inline Elements atoms(const Lots& a) noexcept {
    Elements r{};
    for (int k = 0; k < kOrgans; ++k) {
        for (int j = 0; j < kElements; ++j) r[j] += a[k] * recipe(k)[j];
    }
    return r;
}
/// Debits the donor immediately. Callers cap n by the donor; the ledger audit reports any
/// negative store, so an overdraw can never pass silently.
inline void move(Q& from, Q& to, Q n) noexcept {
    from -= n;
    to += n;
}

struct Genome {
    std::array<double, kOrgans> target{};  ///< Funded tissue allocation, sums to 1.
    double spread{0.0};                    ///< Lateral tip displacement / design path length.
};
/// A founder draws positive targets; a child multiplies each parental share by exp[.38(2u-1)].
[[nodiscard]] Genome genome(Id key, const Genome* parent = nullptr) noexcept;

struct Plant {
    Id id{0};  ///< 0: empty seat.
    Id lineage{0};
    int generation{0};
    Genome g{};
    Lots live{};
    // Prefix apportionment: a series of tiny bites cannot round away the attached defence.
    Q attachment_leaves{0}, attachment_spines{0}, attachment_toxins{0}, consumed_leaves{0};
    std::array<double, 3> tangent{0.0, 1.0, 0.0};  ///< Unit tangent of the funded shoot; y up.
};

constexpr double kLotVolume = 0.00015;  ///< m^3 of wood per lot
constexpr double kAreaUnit = 0.003;     ///< m^2 of conducting area per unit design flow^(2/3)
constexpr double kLeafArea = 0.035;     ///< m^2 of leaf per lot

/// Poiseuille sharing: a common segment carrying two equal flows costs 2^(-1/3) of two.
[[nodiscard]] inline double shared_saving() noexcept { return 1.0 - std::cbrt(0.5); }
[[nodiscard]] inline double tip_flux(const Genome& g) noexcept { return 0.25 + 3.0 * (g.target[low] + g.target[high]); }
[[nodiscard]] PlantMorphology express(const Plant& p) noexcept;
/// Equivariant phototropic update: t + dl (I - t t^T) grad I, renormalised.
[[nodiscard]] std::array<double, 3> steer(const std::array<double, 3>& t, const std::array<double, 3>& gradient,
                                          double dl) noexcept;
/// One mouth contact: buds below `reach` are skipped, thorns attenuate the request, toxin caps it
/// by the detox-N budget, and attached defence follows the eaten leaves by prefix apportionment.
Q bite(Plant& p, Lots& mouth, double reach, Q demand, Q detox_n = 9) noexcept;

struct Cell {
    Q air_c{200000}, mineral{1600}, silica{500}, sky_water{200000};
    Q surface{0}, top{80}, deep{120}, heat{0}, reflected{0}, transmitted{0}, humus{0};
    Q snag{0}, log{0}, mineral_tag{0}, released{0}, acquired{0};
    Lots litter{}, animal{}, carcass{};
    double z{0.0};           ///< Elevation on the relative head scale.
    double compaction{0.0};  ///< Trail compaction s in [0, 1] at the completed tick.
    double wetness{0.0};     ///< Rain boundary forcing in [0, 1].
    bool open_water{false};
    /// Topsoil capacity: mineral-associated humus raises it.
    [[nodiscard]] Q cap() const noexcept { return 400 + std::min<Q>(400, humus * 2); }
};

/// Fixes up to `want` lots of organ k from absorbed `light`, air C, mineral N/Si and topsoil water.
Q fix(Cell& c, Q& light, Plant& p, int k, Q want) noexcept;
/// Keyed integer rounding of n(1 - e^-kdt): exact in expectation, deterministic per key.
[[nodiscard]] Q decay_extent(Q n, double kdt, Id key) noexcept;
void decompose(Cell& c, Q& from, int k, Q n, bool wood_tag = false) noexcept;
/// Dead wood stands as a snag; every other organ falls to litter.
void mortality(Plant& p, Cell& c) noexcept;
[[nodiscard]] constexpr double head_flux(double conductance, double a, double b) noexcept { return conductance * (a - b); }
/// Rietkerk infiltration through the trail seal: 145 (1-s)^2 [1 + R/(20+R)] times the head drop.
Q infiltration(Cell& c, Q roots) noexcept;
/// Massless xylem junction between topsoil and deep water at atmospheric draw `demand`. Returns
/// the signed release at the topsoil port (positive: nocturnal hydraulic lift).
Q root_exchange(Cell& c, Q roots, Q demand) noexcept;

using RGB = std::array<double, 3>;
struct Material {
    RGB r, t;
};
[[nodiscard]] inline Material foliage(const PlantMorphology& m) noexcept {
    return {{m.leaf_r, m.leaf_g, m.leaf_b}, {m.leaf_trans_r, m.leaf_trans_g, m.leaf_trans_b}};
}
inline constexpr Material kBerry{{0.73, 0.12, 0.035}, {0.012, 0.012, 0.012}};
inline constexpr Material kBark{{0.12, 0.085, 0.045}, {0.0, 0.0, 0.0}};
/// Linear soil reflectance darkened by humus.
[[nodiscard]] inline RGB soil_color(Q humus) noexcept {
    const double w = static_cast<double>(humus) / (20.0 + static_cast<double>(humus));
    return {0.34 - 0.27 * w, 0.23 - 0.18 * w, 0.13 - 0.095 * w};
}

/// One cell's sky: eight strips of three bands, the published closure height and cover.
struct SkyStrip {
    std::array<std::array<Q, 3>, 8> down{}, out{};
    Q reflected{0}, transmitted{0}, soil_heat{0};
    double zstar{0.0}, cover{0.0};
};
/// Per-cell scratch of the two establishment seats: absorbed flux and expressed shape.
struct Column {
    std::array<Q, 2> absorbed{};
    std::array<PlantMorphology, 2> shape{};
};
/// PPA closure: layers fill the eight strips from the highest bud down; overtopped layers see
/// the transmitted flux. Every covered quantum is reflected, transmitted or absorbed exactly once.
SkyStrip illuminate(Column& col, std::array<const Plant*, 2> seats, Q incident, Q humus) noexcept;

struct Route {
    std::array<int, 2> to{-1, -1};
    std::array<Q, 2> q{};
};

struct Config {
    std::uint32_t cadence_ticks{30};   ///< One coarse update per 30 simulation ticks.
    double founder_fraction{0.10};     ///< Share of land seats holding a founder.
    Q photons_per_update{720};         ///< Incident quanta per cell at full daylight.
    Q wet_rain{40}, wet_jitter{20};    ///< Wet-boundary rain per update.
    Q dry_rain{2}, dry_jitter{3};      ///< Dry-boundary rain per update.
    double head_per_metre{1.0};        ///< Elevation on the water-head scale (400 quanta = 1).
};

struct Metrics {
    Q bites{0}, fallen{0}, runoff{0}, decay{0}, births{0}, deaths{0}, wood_growth{0}, packets{0}, browse_raises{0};
};

struct Packet {
    Id id{0}, lineage{0};
    Genome g{};
    int generation{0}, cell{0}, due{0};
    Q lots{0};
    bool carried{false};
};

/// One contact of a mouth with a plant at the same tick. Claims commit in (plant id, claimant id,
/// ordinal) order, so concurrent claimants see a deterministic, donor-limited sequence.
struct BiteClaim {
    int seat{-1};
    Id plant_id{0};  ///< A claim whose seat no longer holds this plant is void.
    Id claimant{0};
    std::uint32_t ordinal{0};
    double reach{0.0};
    Q demand{0};
    Q detox_n{9};
    Lots* harvest{nullptr};  ///< External consumer receives and accounts for these lots.
    Id* gut_packet{nullptr}; ///< Receives a funded seed packet when ripe fruit is reached.
    double fruit_reach{0.0};
};

/// The flora grid, its plants and the closed integer ledger. Live plants sit in two seats per
/// cell (seat = 2 * cell + slot), packets in a fixed-capacity bank: an update never allocates.
struct World {
    int width{0}, depth{0};
    double cell_m{1.0};
    int round{0};
    Id key{0};
    Id next_id{1};
    Config config{};
    std::vector<Cell> cells;
    std::vector<Plant> seats;
    std::vector<Column> columns;
    std::vector<Route> routes;
    std::vector<double> cover, irradiance, zstar;
    std::vector<PlantMorphology> morphology;  ///< Expressed shape per seat at the last publish.
    std::vector<Packet> packets;              ///< Capacity fixed at reset().
    std::vector<Metrics> counts;
    Elements opening{}, exported{};
    Q solar_input{0};  ///< Radiant energy admitted from outside since the opening balance.

    void reset(int width_cells, int depth_cells, double cell_size_m, Id seed_key, const Config& cfg);
    /// Places founders on land seats and books the opening balance.
    void seed_founders();
    /// Books the opening balance of the current state (fixtures).
    void open_ledger() { opening = inventory(); solar_input = 0; exported = {}; }
    /// One coarse update. `daylight` in [0, 1] sets incident light and transpiration draw.
    void update(double daylight, JobSystem* jobs);

    // Phases, in update order; public for fixtures.
    void water(Q draw_numerator, Q draw_denominator, JobSystem* jobs);
    void local(int i, Q photons);
    void organic(int i);
    void disperse();
    void publish(JobSystem* jobs);
    void mix_atmosphere();

    /// Commits a batch of same-tick claims; mouths' contents go to the cells' animal pools.
    Q commit_bites(std::span<BiteClaim> claims);
    void drop_packet(Id id, int cell) noexcept;
    [[nodiscard]] int cell_at(double x, double z) const noexcept;
    [[nodiscard]] int find_seat(Id plant_id) const noexcept;
    [[nodiscard]] Q roots_in(int cell) const noexcept;
    [[nodiscard]] int neighbor(int i, int dx, int dz) const noexcept;
    [[nodiscard]] Route drains(int i) const noexcept;

    /// Element totals over every store; `ok` is cleared on any negative store or tracer break.
    /// Fixed chunks of cells and their seats; integer partial sums make the result exact.
    [[nodiscard]] Elements inventory(bool* ok = nullptr, JobSystem* jobs = nullptr) const;
    /// Inventory equals the opening plus admitted light, with no negative store.
    [[nodiscard]] bool balanced(JobSystem* jobs = nullptr) const;
    [[nodiscard]] std::size_t live_plants() const noexcept;
    [[nodiscard]] Metrics totals() const noexcept;
    void append_state_digest(StateDigestBuilder& digest) const;
};

}  // namespace evolution::sim::flora_v2
