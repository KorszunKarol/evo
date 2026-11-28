#include "evolution/sim/environment/flora_v3.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <utility>

#include "evolution/sim/environment/canopy_optics.h"
#include "evolution/sim/environment/environment_colors.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim/state_digest.h"

namespace evolution::sim::flora_v3 {

namespace {

constexpr std::size_t kGrain = 256;
/// Reference sky of the published diagnostic pass. It never credits energy.
constexpr Q kDiagnosticSky = 2200;

Id mix(Id x) noexcept {
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
Id draw(Id seed, int round, Id id, int stream) noexcept {
    return mix(seed ^ mix((Id(static_cast<unsigned>(round)) << 32) + unsigned(stream) + 0x9e3779b97f4a7c15ULL) ^
               mix(id + 1));
}
int sum(const Layers& a) noexcept { return std::accumulate(a.begin(), a.end(), 0); }
int water_cost(int lma) noexcept { return 7 - (lma - 40) / 40; }  // includes the bound quantum
double wood_share(const Genome& g) noexcept { return std::max(0, int(g.cambium) - 80) * 0.68 / 175; }

int band_at(double height) noexcept {
    int b = 0;
    while (b + 1 < kBands && kLevels[b + 1] <= height) ++b;
    return b;
}

template <typename Fn>
void for_each(JobSystem* jobs, std::size_t count, Fn&& fn) {
    if (jobs != nullptr) {
        jobs->parallel_for(count, kGrain, fn);
        return;
    }
    for (std::size_t i = 0; i < count; ++i) fn(i);
}

/// The closed in-bounds integer disk of `radius` cells around `home`, in stable row order.
template <typename Fn>
void for_disk(int width, int depth, int home, int radius, Fn&& fn) {
    const int x = home % width, z = home / width;
    for (int dz = -radius; dz <= radius; ++dz) {
        if (z + dz < 0 || z + dz >= depth) continue;
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx * dx + dz * dz <= radius * radius && x + dx >= 0 && x + dx < width) fn((z + dz) * width + x + dx);
        }
    }
}

int landing(int width, int depth, int home, int dx, int dz) noexcept {
    return std::clamp(home / width + dz, 0, depth - 1) * width + std::clamp(home % width + dx, 0, width - 1);
}

void open_epoch(Plant& p) noexcept {
    p.attach_leaves = leaf_lots(p);
    p.attach_thorns = p.thorn;
    p.eaten_leaves = 0;
}

Plant seedling(Id id, Id lineage, const Genome& g, int generation) noexcept {
    Plant p{};
    p.id = id;
    p.lineage = lineage;
    p.g = g;
    p.generation = generation;
    p.leaf[0] = 12;
    p.roots = 8;
    p.reserve = kEmbryoLots - 20;
    open_epoch(p);
    return p;
}

/// Lowest band a plant rooted in `c` holds leaves in: a floating mat unfurls at the water surface.
int sprout_band(const Cell& c) noexcept { return floating_mat(c) ? band_at(c.water_depth) : 0; }

Plant seedling_in(const Cell& c, Id id, Id lineage, const Genome& g, int generation) noexcept {
    Plant p = seedling(id, lineage, g, generation);
    std::swap(p.leaf[0], p.leaf[sprout_band(c)]);
    return p;
}

void retire(int& store, int amount, Cell& c) noexcept {
    store -= amount;
    c.litter += amount;
}

void pay_turnover(int& store, int& carry, int rate, Cell& c) noexcept {
    const Q demand = carry + Q(store) * rate;
    carry = static_cast<int>(demand % 1024);
    retire(store, static_cast<int>(demand / 1024), c);
}

/// Prickles attached to the next `n` eaten leaves of the current epoch, by prefix difference.
int attached_thorns(const Plant& p, int n) noexcept {
    if (p.attach_leaves <= 0) return 0;
    const Q t = p.attach_thorns;
    const Q owed = t * (p.eaten_leaves + n) / p.attach_leaves - t * p.eaten_leaves / p.attach_leaves;
    return static_cast<int>(std::min<Q>(owed, p.thorn));
}

int reachable_leaves(const Plant& p, const Footprint& f, double reach) noexcept {
    int n = 0;
    for (int b = 0; b < kBands && kLevels[std::min(b, f.top_band)] <= reach; ++b) n += p.leaf[b];
    return n;
}

}  // namespace

int leaf_lots(const Plant& p) noexcept { return sum(p.leaf); }
int living(const Plant& p) noexcept {
    return sum(p.leaf) + p.roots + p.wood + p.thorn + p.reserve + p.embryo + p.flesh;
}
double moisture(const Cell& c) noexcept {
    return static_cast<double>(c.water) / (static_cast<double>(c.water) + 2000.0);
}

Genome genome(Id key, const Genome* parent) noexcept {
    const auto mutate = [&](int lane, int old) {
        const Id bits = draw(key, 0, 0, lane);
        return static_cast<std::uint8_t>(parent != nullptr ? std::clamp(old + int(bits % 33) - 16, 0, 255)
                                                           : int(bits % 256));
    };
    const Genome zero{};
    const Genome& p = parent != nullptr ? *parent : zero;
    return {mutate(1, p.lma),   mutate(2, p.cambium),    mutate(3, p.branching), mutate(4, p.basal),
            mutate(5, p.dissection), mutate(6, p.pulp), mutate(7, p.prickle)};
}

Footprint shape(const Plant& p, double cell_m, double water_depth) noexcept {
    Footprint f{};
    if (p.id == 0) return f;
    f.lma = effective_lma(p.g);
    const double area = static_cast<double>(sum(p.leaf)) / f.lma;
    for (int b = 0; b < kBands; ++b) f.area[b] = 1024 * p.leaf[b] / f.lma;
    f.stems = p.wood != 0 ? 1 + p.g.branching / 64 : 0;
    // On dry land herbaceous stems buckle under gravity; in shallow water, buoyant support lets
    // emergent reeds and macrophytes grow up through the water column to reach full sunlight.
    // Beyond rooting depth a rootless mat rides the surface, its rosette standing a little above it.
    const double buoyant_lift =
        water_depth > 0.0 ? std::min(water_depth, kMaxAquaticRootDepth) * area / (0.15 + area) : 0.0;
    const double herb = water_depth > kMaxAquaticRootDepth ? water_depth + 0.05 + 0.15 * area / (0.5 + area)
                                                           : 0.05 + 0.43 * area / (0.7 + area) + buoyant_lift;
    f.height = herb;
    if (p.wood != 0) {
        const double structural = std::cbrt(0.7 * p.wood / (22.0 * f.stems));
        const double hydraulic = std::sqrt(0.3 * p.wood / (0.18 * std::max(area, 0.02)));
        f.height += std::min(structural, hydraulic);
    }
    f.top_band = band_at(f.height);
    f.radius = std::min({4.0, std::sqrt(area / std::numbers::pi), 0.45 + 0.73 * (f.height - herb)});
    f.disk = std::clamp(static_cast<int>(std::floor(f.radius / cell_m + 0.5)), 0, kMaxRadius);
    return f;
}

PlantMorphologyV3 express(const Plant& p, const Footprint& f, double wetness) noexcept {
    PlantMorphologyV3 m{};
    if (p.id == 0) return m;
    const double l = (f.lma - 40) / 200.0, basal = p.g.basal / 255.0;
    const double wet = std::clamp(wetness, 0.0, 1.0);
    std::array<float, kBands> area{};
    for (int b = 0; b < kBands; ++b) area[std::min(b, f.top_band)] += float(p.leaf[b]) / f.lma;
    int bottom = 0;
    while (bottom < kBands && area[bottom] == 0.0F) ++bottom;
    m.height = static_cast<float>(f.height);
    m.crown_radius = static_cast<float>(f.radius);
    m.browse_floor = bottom == kBands ? 0.0F : kLevels[bottom];
    for (const float a : area) m.leaf_area += a;
    m.stem_count = static_cast<float>(f.stems);
    if (f.stems != 0) {
        constexpr double kTaper = 0.3;
        // Frustum volume with a dry structural density of 500 kg/m^3.
        m.base_radius = static_cast<float>(std::sqrt(3 * 0.7 * p.wood / (500000 * std::numbers::pi * f.height * f.stems *
                                                                          (1 + kTaper + kTaper * kTaper))));
        m.tip_radius = static_cast<float>(kTaper * m.base_radius);
        m.stem_spread = f.stems == 1 ? 0.0F : static_cast<float>(std::min(f.radius, 0.20 * f.height));
    }
    m.lma = static_cast<float>(f.lma);
    m.basal_fraction = static_cast<float>(basal);
    m.dissection = static_cast<float>((p.g.dissection / 255.0) * (1.0 - l));
    m.blade_aspect = static_cast<float>(2 + 24 * l * l + (p.wood == 0 ? 18 * basal * (1 - l) : 0));
    m.shade_disk_cells = static_cast<float>(f.disk);
    m.meristem_height = static_cast<float>(0.025 + (1 - basal) * f.height);
    m.thorn_density = m.leaf_area > 0 ? static_cast<float>(p.thorn / m.leaf_area) : 0.0F;  // lots/m^2 of foliage
    if (p.flesh != 0 && p.embryo != 0) {
        m.ripe_count = 1;
        m.fruit_radius = static_cast<float>(std::cbrt(3.0 * p.flesh / (4 * std::numbers::pi * 1000000)));
        m.fruit_height = kLevels[f.top_band];
    }
    m.fruit_r = static_cast<float>(kFruitReflectance[0]);
    m.fruit_g = static_cast<float>(kFruitReflectance[1]);
    m.fruit_b = static_cast<float>(kFruitReflectance[2]);
    m.leaf_r = static_cast<float>(0.095 - 0.035 * l);
    m.leaf_g = static_cast<float>(0.23 - 0.10 * l);
    m.leaf_b = static_cast<float>(0.065 - 0.020 * l);
    m.trans_r = static_cast<float>(0.15 - 0.085 * l);
    m.trans_g = static_cast<float>(0.24 - 0.135 * l);
    m.trans_b = static_cast<float>(0.10 - 0.065 * l);
    m.bark_r = static_cast<float>(0.16 - 0.05 * wet);
    m.bark_g = static_cast<float>(0.105 - 0.03 * wet);
    m.bark_b = static_cast<float>(0.065 - 0.018 * wet);
    // Ambient surface finish: no photosynthetic stock or energy credit.
    m.moss_fraction = p.wood != 0 ? static_cast<float>(0.30 * wet * std::min(1.0, p.age / 100.0)) : 0.0F;
    m.moss_r = 0.066F;
    m.moss_g = 0.12F;
    m.moss_b = 0.045F;
    m.root_depth = static_cast<float>(0.06 * std::sqrt(static_cast<double>(p.roots)));
    m.leaf_0 = area[0];
    m.leaf_1 = area[1];
    m.leaf_2 = area[2];
    m.leaf_3 = area[3];
    m.leaf_4 = area[4];
    m.leaf_5 = area[5];
    m.leaf_6 = area[6];
    // The anchor is the centre of the home cell, also when both seats are occupied.
    m.anchor_dx = 0.0F;
    m.anchor_dz = 0.0F;
    return m;
}

double leaf_resistance(const Plant& p) noexcept {
    const double x = (effective_lma(p.g) - 40) / 200.0;
    const double thorns = p.thorn;
    const double d = thorns / (thorns + std::max(1, leaf_lots(p)));
    return 38.0 + 72.0 * x + 192.0 * d;
}

void World::reset(int width_cells, int depth_cells, double cell_size_m, Id seed_key, const Config& cfg) {
    width = std::max(1, width_cells);
    depth = std::max(1, depth_cells);
    cell_m = cell_size_m > 0.0 ? cell_size_m : 1.0;
    round = 0;
    canopy_optics_.reset();
    key = seed_key;
    config = cfg;
    const std::size_t n = static_cast<std::size_t>(width) * static_cast<std::size_t>(depth);
    cells.assign(n, Cell{});
    plants.assign(kSlots * n, Plant{});
    shapes.assign(kSlots * n, Footprint{});
    packets.assign(kSlots * n, Packet{});
    photons.assign(kSlots * n, Layers{});
    morphology.assign(kSlots * n, PlantMorphologyV3{});
    offsets.assign(n + 1, 0);
    cursor.assign(n, 0);
    ground_light.assign(n, 0);
    irradiance.assign(n, 1.0F);
    edges.clear();
    counts.assign(n, Metrics{});
    settled = {};
    opening = {};
    exported = {};
    imported = {};
    solar_input = 0;
    import_carry = 0.0;
}

void World::seed_founders() {
    for (std::size_t seat = 0; seat < plants.size(); ++seat) {
        const Cell& c = cells[seat / kSlots];
        if (c.open_water || static_cast<double>(draw(key, 0, seat, 31) % 100) >= 100.0 * config.founder_fraction) continue;
        const Id id = seat + 1;
        const Genome g = genome(draw(key, 0, id, 32));
        if (floating_mat(c) && !floats(g)) continue;
        plants[seat] = seedling_in(c, id, id, g, 0);
    }
    publish(nullptr);
    open_ledger();
}

void World::open_ledger() {
    opening = inventory();
    exported = {};
    imported = {};
    solar_input = 0;
}

Q World::cell_unit() const noexcept { return std::llround(1024.0 * cell_m * cell_m); }

int World::cell_at(double x, double z) const noexcept {
    const int ix = std::clamp(static_cast<int>(std::floor(x / cell_m)), 0, width - 1);
    const int iz = std::clamp(static_cast<int>(std::floor(z / cell_m)), 0, depth - 1);
    return iz * width + ix;
}

void World::illuminate(Q sky, bool credit, JobSystem* jobs) {
    const int n = static_cast<int>(cells.size());
    const int seats = static_cast<int>(plants.size());
    for_each(jobs, plants.size(), [&](std::size_t s) {
        shapes[s] = shape(plants[s], cell_m, cells[s / kSlots].water_depth);
    });
    // Frozen shape/count, then a stable CSR prefix and fill in seat and offset order.
    std::fill(offsets.begin(), offsets.end(), 0);
    for (int s = 0; s < seats; ++s) {
        Footprint& f = shapes[s];
        if (sum(f.area) == 0) continue;
        for_disk(width, depth, s / kSlots, f.disk, [&](int i) {
            ++offsets[i + 1];
            ++f.count;
        });
    }
    std::partial_sum(offsets.begin(), offsets.end(), offsets.begin());
    std::copy_n(offsets.begin(), n, cursor.begin());
    edges.resize(static_cast<std::size_t>(offsets.back()));
    for (int s = 0; s < seats; ++s) {
        if (shapes[s].count == 0) continue;
        int j = 0;
        for_disk(width, depth, s / kSlots, shapes[s].disk, [&](int i) {
            Edge& e = edges[cursor[i]++];
            e.seat = s;
            e.ordinal = j++;
        });
    }
    const Q unit_area = cell_unit();
    // Receiver-owned illumination: each cell writes only its own edge range.
    for_each(jobs, cells.size(), [&](std::size_t i) {
        Layers totals{};
        const int lo = offsets[i], hi = offsets[i + 1];
        for (int j = lo; j < hi; ++j) {
            Edge& e = edges[j];
            const Footprint& f = shapes[e.seat];
            for (int b = 0; b < kBands; ++b) {
                // Loss of supporting wood collapses any higher occupied band.
                e.credit[b] = f.area[b] / f.count + (e.ordinal < f.area[b] % f.count ? 1 : 0);
                totals[std::min(b, f.top_band)] += e.credit[b];
            }
        }
        Layers hits{};
        Q down = sky;
        const double water_depth = cells[i].water_depth;
        // A floating mat's surface band lies at the waterline, so only the bands below it are submerged.
        const int surface = floating_mat(cells[i]) ? band_at(water_depth) : kBands;
        for (int b = kBands - 1; b >= 0; --b) {
            // Beer-Lambert underwater attenuation: submerged bands receive attenuated photons while
            // water-absorbed photons stay in `down` -> ground_light -> cell heat (exact conservation).
            Q avail = down;
            if (b < surface && water_depth > 0.0 && static_cast<double>(kLevels[b]) < water_depth) {
                const double sub = water_depth - static_cast<double>(kLevels[b]);
                avail = static_cast<Q>(std::floor(static_cast<double>(down) * std::exp(-0.90 * sub)));
            }
            hits[b] = static_cast<int>(avail * totals[b] / (unit_area + totals[b]));
            down -= hits[b];
        }
        if (!credit) {
            irradiance[i] = sky > 0 ? static_cast<float>(static_cast<double>(down) / static_cast<double>(sky)) : 1.0F;
            return;
        }
        ground_light[i] = static_cast<int>(down);
        Layers prefix{};
        for (int j = lo; j < hi; ++j) {
            Edge& e = edges[j];
            const Footprint& f = shapes[e.seat];
            for (int b = 0; b < kBands; ++b) {
                const int k = std::min(b, f.top_band), area = e.credit[b];
                if (area == 0) continue;
                const int end = prefix[k] + area;
                e.credit[b] = static_cast<int>(Q(hits[k]) * end / totals[k] - Q(hits[k]) * prefix[k] / totals[k]);
                prefix[k] = end;
            }
        }
    });
    if (!credit) return;
    std::fill(photons.begin(), photons.end(), Layers{});
    for (const Edge& e : edges) {
        for (int b = 0; b < kBands; ++b) photons[e.seat][b] += e.credit[b];
    }
}

void World::local(int i) {
    Cell& c = cells[i];
    Metrics& stats = counts[i];
    const int t = round;
    const Q nseats = static_cast<Q>(plants.size());
    const Q rain = t % 24 < 16 ? c.rain : c.rain / 8;
    // A trail seal sheds recharge back to the vapour store: 1 - (1 - s)^2 of it never infiltrates.
    const double seal = (1.0 - c.compaction) * (1.0 - c.compaction);
    const Q recharge = static_cast<Q>(std::floor(static_cast<double>(std::min(c.vapour, rain)) * seal));
    c.vapour -= recharge;
    c.water += recharge;
    const Q evaporation = std::min(c.water, 12 + c.water / 16);
    c.water -= evaporation;
    c.vapour += evaporation;
    const Q decay = c.litter / 5;
    c.litter -= decay;
    c.air_c += 4 * decay;
    c.mineral += decay;
    c.water += decay;
    c.heat += 4 * decay + ground_light[i];
    for (int k = 0; k < kSlots; ++k) {
        // The two local seats alternate first water access by round.
        const int s = i * kSlots + ((k + t) % kSlots);
        Plant& p = plants[s];
        if (p.id == 0) continue;
        const Footprint& f = shapes[s];
        const Layers& light = photons[s];
        const int captured = sum(light), lma = f.lma;
        const int water = water_cost(lma);
        const int fixed = static_cast<int>(std::min<Q>({captured / 5, 2 * sum(p.leaf), 5 * p.roots, c.air_c / 4,
                                                        c.mineral, c.water / water}));
        c.air_c -= 4 * fixed;
        c.mineral -= fixed;
        c.water -= Q(water) * fixed;
        c.vapour += Q(water - 1) * fixed;
        c.heat += captured - 4 * fixed;
        p.reserve += fixed;
        for (int b = 0; b < kBands; ++b) {
            const int base = 10 + 55 * (240 - lma) / 200;
            const int shade = light[b] < p.leaf[b] / 3 ? 130 : 0;
            pay_turnover(p.leaf[b], p.turnover_carry[b], base + shade, c);
        }
        pay_turnover(p.roots, p.root_carry, 16, c);
        pay_turnover(p.wood, p.wood_carry, 5, c);
        pay_turnover(p.thorn, p.thorn_carry, 10, c);
        // Permanently submerged anoxic sediment, and the water column under a floating mat, turn over
        // woody stems/roots while herbaceous emergent reeds and macrophytes (wood == 0) tolerate them.
        if (c.water_depth > 0.15 && p.wood > 0) {
            pay_turnover(p.wood, p.wood_carry, 250, c);
            pay_turnover(p.roots, p.root_carry, 60, c);
        }
        if (p.damage != 0) {
            retire(p.reserve, std::min(p.reserve, 4), c);
            --p.damage;
        }
        // Construction draws on reserve already fixed; a mature, funded plant earns its embryo.
        const int reserve_floor = 4 + sum(p.leaf) / 20;
        const int budget = std::max(0, p.reserve - reserve_floor);
        const bool mature = p.age >= kMaturityRounds && sum(p.leaf) + p.roots + p.wood >= 180;
        const int pulp = pulp_cost(p.g);
        if (mature && p.embryo == 0 && budget >= 2 * (kEmbryoLots + pulp)) {
            p.reserve -= kEmbryoLots + pulp;
            p.embryo = kEmbryoLots;
            p.flesh = pulp;
            p.ripe_age = 0;
            stats.fruits += pulp > 0 ? 1 : 0;
        }
        if (p.embryo != 0) {
            ++p.ripe_age;
            Packet& packet = packets[s];
            // Dry packages drop at once; uneaten fruit falls after kRipeRounds and lies intact on
            // the ground for kFallenRounds before it settles.
            if (packet.lots == 0 && (p.flesh == 0 || p.ripe_age >= kRipeRounds)) {
                const int dx = static_cast<int>(draw(key, t, s, 23) % 3U) - 1;
                const int dz = static_cast<int>(draw(key, t, s, 24) % 3U) - 1;
                const bool fleshed = p.flesh > 0;
                packet = {Id(t + 1) * Id(nseats) + Id(s) + 1, p.lineage, genome(draw(key, t, p.id, 25), &p.g),
                          landing(width, depth, i, dx, dz), p.embryo, p.generation + 1,
                          t + 1 + (fleshed ? kFallenRounds : 0), false, fleshed, p.flesh};
                stats.fallen += fleshed ? 1 : 0;
                p.embryo = p.flesh = p.ripe_age = 0;
            }
        }
        const double basal = p.g.basal / 255.0;
        const int spend = std::max(0, p.reserve - reserve_floor);
        // Anoxic submerged beds (> 0.15 m) inhibit terrestrial secondary lignification, so
        // shallow lagoons favor emergent herbaceous reeds and macrophytes rather than lake trees.
        const int wood = c.water_depth > 0.15 ? 0 : static_cast<int>(spend * wood_share(p.g));
        const int roots = static_cast<int>(spend * (0.12 + 0.18 * basal));
        const int thorn = spend * std::max(0, int(p.g.prickle) - 160) / 2800;
        const int leaves = p.damage != 0 ? 0 : spend - wood - roots - thorn;
        p.reserve -= wood + roots + thorn + leaves;
        p.wood += wood;
        p.roots += roots;
        p.thorn += thorn;
        p.leaf[f.top_band] += leaves;
        // A stripped plant resprouts from funded roots: three root lots make two leaf lots.
        if (sum(p.leaf) == 0 && p.roots >= 3 && p.damage == 0) {
            p.roots -= 3;
            p.leaf[sprout_band(c)] += 2;
            c.litter += 1;
        }
        // Upkeep is paid even at zero growth; thorns and an embryo cannot keep a plant alive.
        const int upkeep = 1 + (p.wood + p.roots) / 160;
        const int available = std::min(upkeep, p.reserve);
        retire(p.reserve, available, c);
        if (available < upkeep) retire(p.roots, std::min(p.roots, upkeep - available), c);
        ++p.age;
        // Wave and current exposure tears floating mats apart more often than rooted plants.
        const Id hazard = floating_mat(c) ? 120 : 190;
        if ((sum(p.leaf) == 0 && p.roots == 0 && p.reserve == 0) || draw(key, t, s, 27) % hazard == 0) {
            c.litter += living(p);
            p = Plant{};
            ++stats.deaths;
            continue;
        }
        open_epoch(p);
    }
}

void World::settle() {
    for (Packet& pack : packets) {
        if (pack.lots == 0 || pack.due > round) continue;
        const int dest = pack.destination;
        Cell& c = cells[dest];
        c.litter += pack.pulp;
        bool born = false;
        // A woody or leathery seedling sinks in a cove instead of floating.
        const bool drowns = c.open_water || (floating_mat(c) && !floats(pack.genome));
        for (int k = 0; k < kSlots && !drowns && c.water >= 8; ++k) {
            Plant& place = plants[kSlots * dest + k];
            if (place.id != 0) continue;
            place = seedling_in(c, pack.id, pack.lineage, pack.genome, pack.generation);
            ++settled.births;
            settled.carried_births += pack.carried ? 1 : 0;
            settled.fruit_births += pack.fleshed ? 1 : 0;
            settled.dry_births += pack.fleshed ? 0 : 1;
            born = true;
            break;
        }
        if (!born) {
            c.litter += pack.lots;
            ++(drowns ? settled.drowned : settled.failed);
        }
        pack = {};
    }
}

void World::publish(JobSystem* jobs) {
    illuminate(std::llround(static_cast<double>(kDiagnosticSky) * cell_m * cell_m), false, jobs);
    for_each(jobs, plants.size(), [&](std::size_t s) {
        morphology[s] = express(plants[s], shapes[s], moisture(cells[s / kSlots]));
    });
    // The scheduler runs FloraV3 at context ticks 0, cadence, 2 * cadence, ...
    // update() increments round after publishing. Seed founders publish before the first tick.
    if (canopy_optics_) {
        project_canopy_optics(1 + static_cast<std::uint64_t>(round) * std::max(1U, config.cadence_ticks), jobs);
    }
}

std::shared_ptr<const CanopyOptics> World::canopy_optics() const {
    if (!canopy_optics_) {
        const auto tick = round == 0 ? 0 : 1 + static_cast<std::uint64_t>(round - 1) *
                                                 std::max(1U, config.cadence_ticks);
        project_canopy_optics(tick, nullptr);
    }
    return canopy_optics_;
}

void World::project_canopy_optics(std::uint64_t commit_tick, JobSystem* jobs) const {
    auto packet = std::make_shared<CanopyOptics>();
    packet->width = width;
    packet->depth = depth;
    packet->cell_m = cell_m;
    packet->commit_tick = commit_tick;
    packet->band_lai.resize(cells.size() * kBands);
    packet->band_lma_moment.resize(cells.size() * kBands);
    packet->herb_area.resize(cells.size());
    const double area_scale = 1.0 / static_cast<double>(std::max<Q>(1, cell_unit()));
    for_each(jobs, cells.size(), [&](std::size_t i) {
        std::array<Q, kBands> area{}, moment{};
        Q herbs = 0;
        for (int j = offsets[i]; j < offsets[i + 1]; ++j) {
            const Edge& edge = edges[j];
            const Footprint& f = shapes[edge.seat];
            for (int b = 0; b < kBands; ++b) {
                const int band = std::min(b, f.top_band);
                const Q credit = edge.credit[b];
                area[band] += credit;
                moment[band] += credit * (f.lma - 40);
                if (f.stems == 0) herbs += credit;
            }
        }
        for (int b = 0; b < kBands; ++b) {
            packet->band_lai[i * kBands + b] = static_cast<float>(area[b] * area_scale);
            packet->band_lma_moment[i * kBands + b] = static_cast<float>(moment[b] * (area_scale / 200.0));
        }
        packet->herb_area[i] = static_cast<float>(herbs * area_scale);
    });
    canopy_optics_ = std::move(packet);
}

void World::update(double daylight, JobSystem* jobs) {
    const double d = std::clamp(daylight, 0.0, 1.0);
    const Q sky = std::llround(static_cast<double>(config.photons_per_m2) * d * cell_m * cell_m);
    illuminate(sky, true, jobs);
    solar_input += sky * static_cast<Q>(cells.size());
    for_each(jobs, cells.size(), [&](std::size_t i) { local(static_cast<int>(i)); });
    settle();
    publish(jobs);
    ++round;
}

BiteQuote World::quote(const BiteRequest& request) const noexcept {
    BiteQuote q{};
    if (request.seat < 0 || static_cast<std::size_t>(request.seat) >= plants.size()) return q;
    const int service = request.service;
    if (request.fallen) {
        // A fallen fruit is eaten like one on the branch.
        const Packet& pack = packets[request.seat];
        if (pack.pulp > 0 && pack.due != kInGut && pack.id == request.plant_id && kLevels[0] <= request.reach &&
            request.gut_slot_free) {
            q.pulp = std::min(service, pack.pulp);
            q.embryo = q.pulp == pack.pulp ? pack.lots : 0;
        }
        return q;
    }
    const Plant& p = plants[request.seat];
    if (p.id == 0 || p.id != request.plant_id) return q;
    const Footprint f = shape(p, cell_m, cells[request.seat / kSlots].water_depth);
    // A reachable ripe fruit engages the mouth: its pulp is eaten bite by bite, the embryo is
    // swallowed with the last pulp, and no leaf is cut meanwhile. With a full gut or packet slot
    // the fruit stays on the plant and the leaves are served.
    if (p.flesh > 0 && p.embryo > 0 && kLevels[f.top_band] <= request.reach && request.gut_slot_free &&
        packets[request.seat].lots == 0) {
        q.pulp = std::min(service, p.flesh);
        q.embryo = q.pulp == p.flesh ? p.embryo : 0;
        return q;
    }
    for (int leaves = std::min(reachable_leaves(p, f, request.reach), service); leaves > 0; --leaves) {
        const int thorns = attached_thorns(p, leaves);
        if (leaves + thorns <= service) {
            q.leaf = leaves;
            q.thorn = thorns;
            break;
        }
    }
    return q;
}

BiteQuote World::commit(const BiteRequest& request, Id* handle) noexcept {
    if (handle != nullptr) *handle = 0;
    const BiteQuote q = quote(request);
    if (q.service() == 0) return q;
    const int seat = request.seat;
    const int cell = seat / kSlots;
    if (request.fallen) {
        Packet& pack = packets[seat];
        pack.pulp -= q.pulp;
        if (q.embryo != 0) {
            pack.due = kInGut;
            pack.carried = true;
            if (handle != nullptr) *handle = kHandleTag | pack.id;
            ++counts[cell].swallowed;
            ++counts[cell].fallen_swallowed;
        }
        const Inventory moved = lot_atoms(q.pulp);
        for (int j = 0; j < 4; ++j) exported[j] += moved[j];
        counts[cell].bites += q.pulp;
        return q;
    }
    Plant& p = plants[seat];
    const Footprint f = shape(p, cell_m, cells[cell].water_depth);
    const float old_floor = express(p, f, 0.0).browse_floor;
    int left = q.leaf;
    for (int b = 0; b < kBands && left > 0 && kLevels[std::min(b, f.top_band)] <= request.reach; ++b) {
        const int cut = std::min(left, p.leaf[b]);
        p.leaf[b] -= cut;
        left -= cut;
    }
    p.thorn -= q.thorn;
    p.eaten_leaves += q.leaf;
    p.flesh -= q.pulp;
    if (q.embryo != 0) {
        const Id id = Id(round + 1) * Id(plants.size()) + Id(seat) + 1;
        packets[seat] = {id, p.lineage, genome(draw(key, round, p.id, 25), &p.g), cell, p.embryo, p.generation + 1,
                         kInGut, true, true};
        p.embryo = p.flesh = p.ripe_age = 0;
        if (handle != nullptr) *handle = kHandleTag | id;
    }
    const Inventory moved = lot_atoms(q.grams());
    for (int j = 0; j < 4; ++j) exported[j] += moved[j];
    // Clipping an exposed, reachable growing point stalls leaf formation for two rounds.
    const double bud = 0.025 + (1.0 - p.g.basal / 255.0) * f.height;
    if (q.leaf > 0 && request.reach >= bud && bud > 0.08) p.damage = 2;
    Metrics& stats = counts[cell];
    stats.bites += q.grams();
    stats.swallowed += q.embryo != 0 ? 1 : 0;
    morphology[seat] = express(p, shape(p, cell_m, cells[cell].water_depth), moisture(cells[cell]));
    if (morphology[seat].browse_floor > old_floor) ++stats.browse_raises;
    return q;
}

bool World::drop_packet(Id handle, int cell) noexcept {
    if ((handle & kHandleTag) == 0 || cell < 0 || static_cast<std::size_t>(cell) >= cells.size()) return false;
    const Id id = handle & ~kHandleTag;
    if (id == 0) return false;
    Packet& packet = packets[(id - 1) % plants.size()];
    if (packet.id != id || packet.due != kInGut || packet.lots == 0) return false;
    packet.destination = cell;
    packet.due = round + 1;
    return true;
}

void World::deposit_nitrogen(double x, double z, double nitrogen) noexcept {
    if (!(nitrogen > 0.0) || !std::isfinite(nitrogen)) return;
    import_carry += nitrogen / kLotNitrogen;
    // Grazed nitrogen is a whole number of 1/32 steps and scales exactly; proportional carcass
    // shares carry ~1e-12 quanta of rounding, which must not hold back a whole quantum.
    // Each remineralised plant lot returns its full material stoichiometry (4 C, 1 N, 1 W) to
    // the local cell's air_c, mineral and vapour stores while chemical energy remains open.
    const Q whole = static_cast<Q>(std::floor(import_carry + 1e-6));
    if (whole <= 0) return;
    import_carry -= static_cast<double>(whole);
    Cell& cell = cells[cell_at(x, z)];
    cell.air_c += 4 * whole;
    cell.mineral += whole;
    cell.vapour += whole;
    imported[kC] += 4 * whole;
    imported[kN] += whole;
    imported[kWater] += whole;
}

Inventory World::inventory(bool* ok) const {
    Inventory inv{};
    bool good = true;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const Cell& c = cells[i];
        good = good && std::min({c.air_c, c.mineral, c.water, c.vapour, c.litter, c.heat}) >= 0;
        Q tissue = c.litter;
        for (int k = 0; k < kSlots; ++k) {
            const Plant& p = plants[kSlots * i + k];
            const Packet& pack = packets[kSlots * i + k];
            good = good && std::min({p.wood, p.roots, p.thorn, p.reserve, p.embryo, p.flesh, pack.lots, pack.pulp}) >= 0 &&
                   *std::min_element(p.leaf.begin(), p.leaf.end()) >= 0;
            good = good && (p.embryo == 0 || p.embryo == kEmbryoLots) && (p.flesh == 0 || p.embryo != 0) &&
                   (pack.lots == 0 || pack.lots == kEmbryoLots) && (pack.pulp == 0 || pack.lots != 0);
            tissue += living(p) + pack.lots + pack.pulp;
        }
        const Inventory atoms = lot_atoms(tissue);
        inv[kC] += c.air_c + atoms[kC];
        inv[kN] += c.mineral + atoms[kN];
        inv[kWater] += c.water + c.vapour + atoms[kWater];
        inv[kEnergy] += c.heat + atoms[kEnergy];
    }
    if (ok != nullptr) *ok = good;
    return inv;
}

Inventory World::residual() const {
    const Inventory now = inventory();
    Inventory r{};
    for (int j = 0; j < 4; ++j) r[j] = now[j] - opening[j] + exported[j] - imported[j];
    r[kEnergy] -= solar_input;
    return r;
}

bool World::balanced() const {
    bool ok = true;
    (void)inventory(&ok);
    return ok && residual() == Inventory{};
}

std::size_t World::live_plants() const noexcept {
    return static_cast<std::size_t>(std::count_if(plants.begin(), plants.end(), [](const Plant& p) { return p.id != 0; }));
}

Metrics World::totals() const noexcept {
    Metrics all = settled;
    for (const Metrics& m : counts) {
        all.deaths += m.deaths;
        all.fruits += m.fruits;
        all.bites += m.bites;
        all.browse_raises += m.browse_raises;
        all.swallowed += m.swallowed;
        all.fallen += m.fallen;
        all.fallen_swallowed += m.fallen_swallowed;
    }
    return all;
}

void World::append_state_digest(StateDigestBuilder& digest) const {
    const auto genes = [&](const Genome& g) {
        digest.fields(g.lma, g.cambium, g.branching, g.basal, g.dissection, g.pulp, g.prickle);
    };
    digest.fields(width, depth, cell_m, round, key, config.cadence_ticks, config.founder_fraction,
                  config.photons_per_m2, opening, exported, imported, solar_input, import_carry);
    digest.add(static_cast<std::uint64_t>(cells.size()));
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const Cell& c = cells[i];
        digest.fields(c.air_c, c.mineral, c.water, c.vapour, c.litter, c.heat, c.rain, c.compaction, c.wetness,
                      c.water_depth, c.open_water, ground_light[i], irradiance[i]);
        const Metrics& m = counts[i];
        digest.fields(m.deaths, m.fruits, m.bites, m.browse_raises, m.swallowed, m.fallen, m.fallen_swallowed);
    }
    for (const Plant& p : plants) {
        digest.add(p.id);
        if (p.id == 0) continue;
        digest.add(p.lineage);
        genes(p.g);
        digest.fields(p.leaf, p.turnover_carry, p.wood, p.roots, p.thorn, p.reserve, p.embryo, p.flesh, p.ripe_age,
                      p.age, p.generation, p.root_carry, p.wood_carry, p.thorn_carry, p.damage, p.attach_leaves,
                      p.attach_thorns, p.eaten_leaves);
    }
    for (const Packet& a : packets) {
        digest.add(a.id);
        if (a.lots == 0) continue;
        digest.add(a.lineage);
        genes(a.genome);
        digest.fields(a.destination, a.lots, a.generation, a.due, a.carried, a.fleshed, a.pulp);
    }
    const Metrics& s = settled;
    digest.fields(s.births, s.carried_births, s.fruit_births, s.dry_births, s.drowned, s.failed);
}

}  // namespace evolution::sim::flora_v3
