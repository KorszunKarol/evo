#include "evolution/sim/environment/flora_v2.h"

#include <algorithm>
#include <numbers>

#include "evolution/sim/job_system.h"
#include "evolution/sim/state_digest.h"

namespace evolution::sim::flora_v2 {

namespace {

constexpr double kPi = std::numbers::pi;
constexpr std::array<int, 8> kDx{1, 1, 0, -1, -1, -1, 0, 1};
constexpr std::array<int, 8> kDz{0, 1, 1, 1, 0, -1, -1, -1};
/// hypot(dx, dz) of the eight neighbours: 1 on the axes, sqrt 2 on the diagonals.
constexpr std::array<double, 8> kEdge{1.0, std::numbers::sqrt2, 1.0, std::numbers::sqrt2,
                                      1.0, std::numbers::sqrt2, 1.0, std::numbers::sqrt2};
constexpr std::size_t kGrain = 256;
/// Unit-illumination pass for the published growth-direction field. It never credits energy.
constexpr Q kDiagnosticIncident = 2400;

template <typename Fn>
void for_each_cell(JobSystem* jobs, std::size_t count, Fn&& fn) {
    if (jobs != nullptr) {
        jobs->parallel_for(count, kGrain, fn);
        return;
    }
    for (std::size_t i = 0; i < count; ++i) fn(i);
}

}  // namespace

Genome genome(Id key, const Genome* parent) noexcept {
    Genome g;
    double sum = 0.0;
    for (int k = 0; k < kOrgans; ++k) {
        const double u = unit(key + static_cast<Id>(k));
        g.target[k] = parent != nullptr ? parent->target[k] * std::exp(0.38 * (2.0 * u - 1.0)) : 0.12 + u;
        sum += g.target[k];
    }
    for (double& x : g.target) x /= sum;
    g.spread = parent != nullptr ? std::clamp(parent->spread + 0.08 * (unit(key + 9) - 0.5), 0.0, 1.0) : unit(key + 9);
    return g;
}

PlantMorphology express(const Plant& p) noexcept {
    const Lots& b = p.live;
    // Two candidate embedded networks with the same tip flux and targets: a common unit vertical
    // segment plus oblique twigs, or two vertical stems rooted beneath the tips.
    const double s = p.g.spread;
    const double twig = std::hypot(0.5, s);
    const double qtip = tip_flux(p.g);
    const double a = kAreaUnit * std::pow(qtip, 2.0 / 3.0);
    const double trunk = a * std::cbrt(4.0);
    const bool shared = trunk + 2.0 * a * twig < 3.0 * a;
    const double scale = static_cast<double>(b[wood]) * kLotVolume / (shared ? trunk + 2.0 * a * twig : 3.0 * a);
    const double h = 1.5 * scale * p.tangent[1];
    const double spacing = shared ? 0.0 : 2.0 * s * scale;
    const double radius = std::sqrt((shared ? trunk : a) / kPi);
    const double low_h = 0.22 * h;
    const double leaves = static_cast<double>(b[low] + b[high]);
    // One trunk has no inner passage: its clearance is the zero sentinel.
    return {static_cast<float>(h),
            static_cast<float>(s * scale + std::sqrt(leaves * kLeafArea / (2.0 * kPi))),
            static_cast<float>(b[low] != 0 ? low_h : (b[high] != 0 ? h : 0.0)),
            static_cast<float>(static_cast<double>(b[low]) * kLeafArea),
            static_cast<float>(static_cast<double>(b[high]) * kLeafArea),
            static_cast<float>(1.5 * scale * p.tangent[0]),
            static_cast<float>(1.5 * scale * p.tangent[2]),
            static_cast<float>(shared ? scale * p.tangent[1] : 0.0),
            static_cast<float>(b[wood] != 0 ? radius : 0.0),
            static_cast<float>(spacing),
            static_cast<float>(std::max(0.0, spacing - 2.0 * radius)),
            static_cast<float>(2.0 * s * scale),
            static_cast<float>(b[fruit] != 0 ? 0.025 : 0.0),
            static_cast<float>(0.83 * h),
            static_cast<float>(static_cast<double>(b[spine]) / static_cast<double>(std::max<Q>(1, b[low] + b[high]))),
            static_cast<float>(3 * b[toxin]),
            0.08F,
            0.18F,
            0.06F,
            0.12F,
            0.22F,
            0.09F,
            static_cast<float>(0.035 * std::sqrt(static_cast<double>(b[root]))),
            static_cast<float>(b[fruit])};
}

std::array<double, 3> steer(const std::array<double, 3>& t, const std::array<double, 3>& gradient,
                            double dl) noexcept {
    const double along = t[0] * gradient[0] + t[1] * gradient[1] + t[2] * gradient[2];
    std::array<double, 3> u = t;
    for (int j = 0; j < 3; ++j) u[j] += dl * (gradient[j] - along * t[j]);
    const double norm = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (double& x : u) x /= norm;
    return u;
}

Q bite(Plant& p, Lots& mouth, double reach, Q demand, Q detox_n) noexcept {
    const PlantMorphology m = express(p);
    // Resistance attenuates the request. Both bud heights are taken once per contact.
    demand = static_cast<Q>(static_cast<double>(demand) / (1.0 + m.thorn_density));
    const Q leaves = p.live[low] + p.live[high];
    Q eaten = 0;
    const auto remaining = [&](Q attached) {
        return attached - (p.attachment_leaves != 0 ? p.consumed_leaves * attached / p.attachment_leaves : 0);
    };
    if (leaves != p.attachment_leaves - p.consumed_leaves || remaining(p.attachment_spines) != p.live[spine] ||
        remaining(p.attachment_toxins) != p.live[toxin]) {
        p.attachment_leaves = leaves;
        p.attachment_spines = p.live[spine];
        p.attachment_toxins = p.live[toxin];
        p.consumed_leaves = 0;
    }
    if (p.live[toxin] != 0) demand = std::min(demand, detox_n * leaves / (3 * p.live[toxin]));
    for (const int k : {static_cast<int>(low), static_cast<int>(high)}) {
        if (reach < (k == low ? 0.22 * m.height : m.height)) continue;
        const Q q = std::min(demand - eaten, p.live[k]);
        move(p.live[k], mouth[k], q);
        eaten += q;
    }
    p.consumed_leaves += eaten;
    if (leaves != 0) {
        move(p.live[spine], mouth[spine], p.live[spine] - remaining(p.attachment_spines));
        move(p.live[toxin], mouth[toxin], p.live[toxin] - remaining(p.attachment_toxins));
    }
    return eaten;
}

Q fix(Cell& c, Q& light, Plant& p, int k, Q want) noexcept {
    const Elements r = recipe(k);
    Q n = std::min({want, light / 5, c.air_c / 4, c.mineral / r[kN], c.top / 3});
    if (r[kSi] != 0) n = std::min(n, c.silica);
    n = std::max<Q>(0, n);
    // First-passage tracer in the mineral pool, retired on uptake; rounds toward unlabelled.
    const Q tag = c.mineral != 0 ? n * r[kN] * c.mineral_tag / c.mineral : 0;
    c.mineral_tag -= tag;
    c.acquired += tag;
    c.air_c -= 4 * n;
    c.mineral -= r[kN] * n;
    c.top -= 3 * n;
    c.sky_water += 2 * n;
    c.silica -= r[kSi] * n;
    light -= 5 * n;
    c.heat += n;
    p.live[k] += n;
    return n;
}

Q decay_extent(Q n, double kdt, Id key) noexcept {
    if (n == 0) return 0;
    const double x = static_cast<double>(n) * -std::expm1(-kdt);
    return static_cast<Q>(x) + (unit(key) < x - std::floor(x) ? 1 : 0);
}

void decompose(Cell& c, Q& from, int k, Q n, bool wood_tag) noexcept {
    from -= n;
    c.humus += n;
    c.air_c += 3 * n;
    c.mineral += recipe(k)[kN] * n;
    c.top += n;
    c.heat += 3 * n;
    c.silica += recipe(k)[kSi] * n;
    if (wood_tag) {
        c.mineral_tag += n;
        c.released += n;
    }
}

void mortality(Plant& p, Cell& c) noexcept {
    for (int k = 0; k < kOrgans; ++k) move(p.live[k], k == wood ? c.snag : c.litter[k], p.live[k]);
}

Q infiltration(Cell& c, Q roots) noexcept {
    const double seal = 1.0 - c.compaction;
    const double r = static_cast<double>(roots);
    const double k = 145.0 * seal * seal * (1.0 + r / (20.0 + r));
    const double hs = static_cast<double>(c.surface) / 400.0;
    const double ht = static_cast<double>(c.top) / static_cast<double>(c.cap()) - 1.0;
    const Q q = std::min({c.surface, std::max<Q>(0, c.cap() - c.top),
                          static_cast<Q>(std::max(0.0, head_flux(k, hs, ht)))});
    move(c.surface, c.top, q);
    return q;
}

Q root_exchange(Cell& c, Q roots, Q demand) noexcept {
    if (roots == 0) return 0;
    demand = std::clamp<Q>(demand, 0, c.top + c.deep);
    const double kt = 2.0 * static_cast<double>(roots);
    const double kd = static_cast<double>(roots);
    const double ht = static_cast<double>(c.top) / static_cast<double>(c.cap()) - 1.0;
    const double hd = static_cast<double>(c.deep) / 400.0 - 1.15;
    const double hx = (kt * ht + kd * hd - static_cast<double>(demand)) / (kt + kd);
    // Joint clipping keeps both donors solvent; top and deep withdrawals sum exactly to demand.
    const Q from_deep = std::clamp<Q>(std::llround(head_flux(kd, hd, hx)), demand - c.top, c.deep);
    const Q from_top = demand - from_deep;
    c.deep -= from_deep;
    c.top -= from_top;
    c.sky_water += demand;
    return -from_top;
}

SkyStrip illuminate(Column& col, std::array<const Plant*, 2> seats, Q incident, Q humus) noexcept {
    struct Segment {
        int slot{0}, bud{0};
        double height{0.0}, width{0.0};
        Material mat{};
    };
    SkyStrip sky;
    for (int j = 0; j < 24; ++j) sky.down[j / 3][j % 3] = incident / 24 + (j < incident % 24 ? 1 : 0);
    std::array<Segment, 6> layers{};
    int count = 0;
    col.absorbed = {};
    for (int s = 0; s < 2; ++s) {
        if (seats[s] == nullptr) {
            col.shape[s] = PlantMorphology{};
            continue;
        }
        const Plant& plant = *seats[s];
        PlantMorphology& m = col.shape[s];
        m = express(plant);
        for (int bud = 0; bud < 3; ++bud) {
            const double area = bud == 0   ? m.leaf_low_m2
                                : bud == 1 ? m.leaf_high_m2
                                           : static_cast<double>(plant.live[fruit]) * kPi * 0.025 * 0.025;
            if (area <= 0.0) continue;
            const double h = bud == 0 ? 0.22 * m.height : (bud == 1 ? m.height : m.fruit_height);
            layers[count++] = {s, bud, h, 8.0 * -std::expm1(-area), bud == 2 ? kBerry : foliage(m)};
        }
    }
    const auto above = [](const Segment& a, const Segment& b) {
        if (a.height != b.height) return a.height > b.height;
        if (a.slot != b.slot) return a.slot < b.slot;
        return a.bud < b.bud;
    };
    for (int j = 1; j < count; ++j) {
        for (int k = j; k > 0 && above(layers[k], layers[k - 1]); --k) std::swap(layers[k], layers[k - 1]);
    }
    std::array<RGB, 8> escape;
    escape.fill({1.0, 1.0, 1.0});
    double cursor = 0.0;
    for (int j = 0; j < count; ++j) {
        const Segment& layer = layers[j];
        const double end = cursor + layer.width;
        if (cursor < 8.0 && end >= 8.0) sky.zstar = layer.height;
        for (int x = static_cast<int>(cursor); x < std::ceil(end); ++x) {
            const double width = std::min(end, x + 1.0) - std::max(cursor, static_cast<double>(x));
            for (int b = 0; b < 3; ++b) {
                Q& down = sky.down[x % 8][b];
                const Q hit = std::llround(width * static_cast<double>(down));
                const Q r = std::llround(static_cast<double>(hit) * layer.mat.r[b]);
                const Q t = std::min(hit - r, static_cast<Q>(std::llround(static_cast<double>(hit) * layer.mat.t[b])));
                const Q a = hit - r - t;
                const Q escaped = std::llround(static_cast<double>(r) * escape[x % 8][b]);
                sky.out[x % 8][b] += escaped;
                sky.reflected += escaped;
                sky.soil_heat += r - escaped;
                escape[x % 8][b] *= 1.0 - width * (1.0 - layer.mat.t[b]);
                down -= r + a;
                if (layer.bud == 2) {
                    sky.soil_heat += a;
                } else {
                    col.absorbed[layer.slot] += a;
                }
            }
        }
        cursor = end;
    }
    sky.cover = std::min(1.0, cursor / 8.0);
    const RGB albedo = soil_color(humus);
    for (int x = 0; x < 8; ++x) {
        for (int b = 0; b < 3; ++b) {
            const Q ground = sky.down[x][b];
            const Q r = std::llround(static_cast<double>(ground) * albedo[b]);
            // Porous ground transmits a small booked flux beyond the modelled soil.
            const Q t = (ground - r) / 20;
            const Q escaped = std::llround(static_cast<double>(r) * escape[x][b]);
            sky.out[x][b] += escaped;
            sky.reflected += escaped;
            sky.transmitted += t;
            sky.soil_heat += ground - escaped - t;
        }
    }
    return sky;
}

void World::reset(int width_cells, int depth_cells, double cell_size_m, Id seed_key, const Config& cfg) {
    width = std::max(1, width_cells);
    depth = std::max(1, depth_cells);
    cell_m = cell_size_m > 0.0 ? cell_size_m : 1.0;
    round = 0;
    key = seed_key;
    next_id = 1;
    config = cfg;
    const std::size_t n = static_cast<std::size_t>(width) * static_cast<std::size_t>(depth);
    cells.assign(n, Cell{});
    seats.assign(2 * n, Plant{});
    columns.assign(n, Column{});
    routes.assign(n, Route{});
    cover.assign(n, 0.0);
    irradiance.assign(n, 1.0);
    zstar.assign(n, 0.0);
    morphology.assign(2 * n, PlantMorphology{});
    packets.clear();
    packets.shrink_to_fit();
    packets.reserve(2 * n);
    counts.assign(n, Metrics{});
    opening = {};
    exported = {};
    solar_input = 0;
}

void World::seed_founders() {
    const std::size_t n = cells.size();
    for (std::size_t seat = 0; seat < 2 * n; ++seat) {
        const Cell& c = cells[seat / 2];
        if (c.open_water || unit(key ^ (0xF0F0'0000'0000ULL + seat)) >= config.founder_fraction) continue;
        Plant& p = seats[seat];
        p = Plant{};
        p.id = next_id++;
        p.lineage = p.id;
        p.g = genome(mix(p.id + key));
        for (int a = 0; a < kOrgans; ++a) p.live[a] = 1 + static_cast<Q>(60.0 * p.g.target[a]);
    }
    publish(nullptr);
    open_ledger();
}

int World::neighbor(int i, int dx, int dz) const noexcept {
    return std::clamp(i % width + dx, 0, width - 1) + width * std::clamp(i / width + dz, 0, depth - 1);
}

Q World::roots_in(int cell) const noexcept {
    Q roots = 0;
    for (int s = 0; s < 2; ++s) {
        const Plant& p = seats[2 * static_cast<std::size_t>(cell) + s];
        if (p.id != 0) roots += p.live[root];
    }
    return roots;
}

int World::find_seat(Id plant_id) const noexcept {
    for (std::size_t s = 0; s < seats.size(); ++s) {
        if (seats[s].id == plant_id) return static_cast<int>(s);
    }
    return -1;
}

// Steepest constrained water-surface plane among the eight triangular facets (D-infinity);
// edges beyond the grid are closed. Donor-limited shares are rounded jointly.
Route World::drains(int i) const noexcept {
    Route result;
    const Cell& c = cells[i];
    if (c.surface == 0) return result;
    std::array<int, 8> nb{};
    std::array<double, 8> drop{};
    for (int j = 0; j < 8; ++j) {
        const int x = i % width + kDx[j];
        const int z = i / width + kDz[j];
        nb[j] = (x >= 0 && x < width && z >= 0 && z < depth) ? z * width + x : -1;
        if (nb[j] >= 0) {
            const Cell& other = cells[nb[j]];
            drop[j] = c.z - other.z + static_cast<double>(c.surface - other.surface) / 400.0;
        }
    }
    double steep = 0.0;
    double weight = 0.0;
    int first = -1;
    int second = -1;
    for (int a = 0; a < 8; ++a) {
        const int b = (a + 1) % 8;
        if (nb[a] < 0) continue;
        const double edge = drop[a] / kEdge[a];
        if (edge > steep) {
            steep = edge;
            first = a;
            second = a;
            weight = 0.0;
        }
        if (nb[b] < 0) continue;
        const double gx = drop[a] * kDz[b] - drop[b] * kDz[a];
        const double gz = kDx[a] * drop[b] - kDx[b] * drop[a];
        const double cross1 = kDx[a] * gz - kDz[a] * gx;
        const double cross2 = gx * kDz[b] - gz * kDx[b];
        if (cross1 <= 0.0 || cross2 <= 0.0) continue;
        const double slope = std::hypot(gx, gz);
        if (slope > steep) {
            steep = slope;
            first = a;
            second = b;
            weight = std::atan2(cross1, kDx[a] * gx + kDz[a] * gz) / (kPi / 4.0);
        }
    }
    if (first < 0) return result;
    for (int j = 0; j < 2; ++j) {
        const int a = j != 0 ? second : first;
        const double k = 180.0 * (j != 0 ? weight : 1.0 - weight) / kEdge[a];
        result.to[j] = nb[a];
        result.q[j] = static_cast<Q>(std::max(0.0, head_flux(k, drop[a], 0.0)));
    }
    const Q requested = result.q[0] + result.q[1];
    if (requested > c.surface) {
        result.q[0] = (c.surface * result.q[0] + requested / 2) / requested;
        result.q[1] = c.surface - result.q[0];
    }
    return result;
}

void World::water(Q draw_numerator, Q draw_denominator, JobSystem* jobs) {
    for_each_cell(jobs, cells.size(), [&](std::size_t idx) {
        const int i = static_cast<int>(idx);
        Cell& c = cells[idx];
        // Only the rain boundary condition reads the forcing field.
        const Id roll = mix(key + idx + static_cast<Id>(round) * 0x10001ULL);
        const Q wet = config.wet_rain + static_cast<Q>(roll % static_cast<Id>(std::max<Q>(1, config.wet_jitter)));
        const Q dry = config.dry_rain + static_cast<Q>(roll % static_cast<Id>(std::max<Q>(1, config.dry_jitter)));
        const Q rain = dry + std::llround(static_cast<double>(wet - dry) * std::clamp(c.wetness, 0.0, 1.0));
        move(c.sky_water, c.surface, std::min(rain, c.sky_water));
        const Q roots = roots_in(i);
        infiltration(c, roots);
        // Passive matrix flow, then the funded root junction at this update's transpiration draw.
        const double diff = static_cast<double>(c.top) / static_cast<double>(c.cap()) -
                            static_cast<double>(c.deep) / 400.0 + 0.15;
        const Q down = std::clamp<Q>(std::llround(head_flux(3.0, diff, 0.0)), -c.deep, c.top);
        c.top -= down;
        c.deep += down;
        const Q draw = std::min<Q>(roots, c.top + c.deep) * draw_numerator / (2 * std::max<Q>(1, draw_denominator));
        root_exchange(c, roots, draw);
        move(c.top, c.sky_water, std::min<Q>(c.top, 3));
        if (c.open_water) move(c.surface, c.sky_water, c.surface / 32);
    });
    for_each_cell(jobs, cells.size(), [&](std::size_t idx) { routes[idx] = drains(static_cast<int>(idx)); });
    // Unique source reservation and stable scatter: received water waits for the next phase.
    for (std::size_t i = 0; i < cells.size(); ++i) {
        for (int e = 0; e < 2; ++e) {
            if (const Q q = routes[i].q[e]; q != 0) {
                move(cells[i].surface, cells[routes[i].to[e]].surface, q);
                counts[i].runoff += q;
            }
        }
    }
}

void World::organic(int i) {
    Cell& c = cells[i];
    const Id key0 = mix(key + static_cast<Id>(round) * static_cast<Id>(cells.size()) + static_cast<Id>(i));
    Q n = decay_extent(c.log, 0.075, key0);
    decompose(c, c.log, wood, n, true);
    counts[i].decay += n;
    n = decay_extent(c.snag, 0.15, key0 + 1);
    move(c.snag, c.log, n);
    counts[i].fallen += n;
    for (int k = 0; k < kOrgans; ++k) {
        decompose(c, c.litter[k], k, decay_extent(c.litter[k], 0.10, key0 + 2 + k));
        decompose(c, c.carcass[k], k, decay_extent(c.carcass[k], 0.15, key0 + 10 + k));
        if (round % 7 == 2) move(c.animal[k], c.carcass[k], c.animal[k]);
    }
    n = decay_extent(c.humus, 0.025, key0 + 20);
    c.humus -= n;
    c.air_c += n;
    c.heat += n;
}

void World::local(int i, Q photons) {
    Cell& c = cells[i];
    Column& col = columns[i];
    organic(i);
    Plant* const pair[2] = {&seats[2 * static_cast<std::size_t>(i)], &seats[2 * static_cast<std::size_t>(i) + 1]};
    const SkyStrip sky = illuminate(col, {pair[0]->id != 0 ? pair[0] : nullptr, pair[1]->id != 0 ? pair[1] : nullptr},
                                    photons, c.humus);
    c.heat += sky.soil_heat;
    c.reflected += sky.reflected;
    c.transmitted += sky.transmitted;
    for (int s = 0; s < 2; ++s) {
        Plant& p = *pair[s];
        Q& light = col.absorbed[s];
        if (p.id == 0) {
            c.heat += light;
            light = 0;
            continue;
        }
        const Id roll = mix(key + p.id * 4711 + static_cast<Id>(round) * 13007);
        const Q size = total(p.live);
        // Maintenance respiration, including the optimised stem's proportional cost.
        const int organ = static_cast<int>(mix(roll) % kOrgans);
        Q bill = decay_extent(size, 0.008 + 0.006 * static_cast<double>(p.live[wood]) /
                                                static_cast<double>(std::max<Q>(1, size)),
                              roll + 1);
        for (int j = 0; j < kOrgans && bill != 0; ++j) {
            const int donor = (organ + j) % kOrgans;
            const Q resp = std::min(bill, p.live[donor]);
            c.air_c += 4 * resp;
            c.mineral += recipe(donor)[kN] * resp;
            c.top += resp;
            c.heat += 4 * resp;
            c.silica += recipe(donor)[kSi] * resp;
            p.live[donor] -= resp;
            bill -= resp;
        }
        // Stored root tissue rebuilds basal buds in light after defoliation.
        if (photons != 0 && p.live[low] + p.live[high] < 3 && c.top >= 3) {
            move(p.live[root], p.live[low], std::min<Q>(2, p.live[root]));
        }
        // Two tips; one unit of design flow carries 18 water quanta per update.
        const Q delivery = static_cast<Q>(2.0 * 18.0 * tip_flux(p.g)) / 3;
        Q potential = std::min({light / 5, c.top / 3, 2 + p.live[root] * 2, delivery});
        const Q before = total(p.live);
        Q wood_added = 0;
        for (int step = 0; step < kOrgans; ++step) {
            const int k = (step + static_cast<int>(roll % kOrgans)) % kOrgans;
            const Q desired = static_cast<Q>(std::floor(static_cast<double>(before + potential) * p.g.target[k] + 0.5));
            const Q grew = fix(c, light, p, k, std::min(potential, std::max<Q>(0, desired - p.live[k])));
            potential -= grew;
            if (k == wood) wood_added = grew;
        }
        if (wood_added != 0) {
            // Lateral derivatives of the last published transmission field; vertical: open sky
            // minus local irradiance.
            const std::array<double, 3> grad{
                0.5 * (irradiance[neighbor(i, 1, 0)] - irradiance[neighbor(i, -1, 0)]),
                1.0 - irradiance[i],
                0.5 * (irradiance[neighbor(i, 0, 1)] - irradiance[neighbor(i, 0, -1)])};
            p.tangent = steer(p.tangent, grad, 0.03 * static_cast<double>(wood_added));
            counts[i].wood_growth += wood_added;
        }
        if (roll % 101 == 0 || total(p.live) == 0) {
            mortality(p, c);
            p = Plant{};
            ++counts[i].deaths;
        }
        c.heat += light;
        light = 0;
    }
}

void World::disperse() {
    const int n = static_cast<int>(cells.size());
    for (int i = 0; i < n; ++i) {
        for (int s = 0; s < 2; ++s) {
            Plant& p = seats[2 * static_cast<std::size_t>(i) + s];
            if (p.id == 0 || p.live[seed] < 8 || packets.size() == packets.capacity()) continue;
            const Id ticket = mix(key + p.id * 2081 + static_cast<Id>(round) * 79);
            if (ticket % 4 != 0) continue;
            const int dir = static_cast<int>((ticket >> 8) % 8);
            Packet a{next_id++, p.lineage, p.g, p.generation + 1, neighbor(i, kDx[dir], kDz[dir]), round + 1, 0};
            move(p.live[seed], a.lots, 8);
            packets.push_back(a);
            ++counts[i].packets;
        }
    }
    std::size_t keep = 0;
    for (std::size_t j = 0; j < packets.size(); ++j) {
        Packet a = packets[j];
        if (a.carried || round < a.due) {
            packets[keep++] = a;
            continue;
        }
        Cell& c = cells[a.cell];
        Plant* place = nullptr;
        for (int s = 0; s < 2 && place == nullptr; ++s) {
            Plant& candidate = seats[2 * static_cast<std::size_t>(a.cell) + s];
            if (candidate.id == 0) place = &candidate;
        }
        if (!c.open_water && c.top >= 12 && place != nullptr) {
            Plant child;
            child.id = a.id;
            child.lineage = a.lineage;
            child.generation = a.generation;
            child.g = genome(mix(key + a.id), &a.g);
            move(a.lots, child.live[low], 4);
            move(a.lots, child.live[root], 4);
            *place = child;
            ++counts[a.cell].births;
        } else if (round - a.due >= 8) {
            move(a.lots, c.litter[seed], a.lots);
        } else {
            packets[keep++] = a;
        }
    }
    packets.resize(keep);
}

void World::publish(JobSystem* jobs) {
    for_each_cell(jobs, cells.size(), [&](std::size_t i) {
        const Plant* a = seats[2 * i].id != 0 ? &seats[2 * i] : nullptr;
        const Plant* b = seats[2 * i + 1].id != 0 ? &seats[2 * i + 1] : nullptr;
        if (a == nullptr && b == nullptr) {
            // An empty cell transmits the whole diagonal pass: what illuminate() returns for it.
            cover[i] = 0.0;
            zstar[i] = 0.0;
            irradiance[i] = 1.0;
            morphology[2 * i] = PlantMorphology{};
            morphology[2 * i + 1] = PlantMorphology{};
            return;
        }
        Column scratch;
        const SkyStrip optical = illuminate(scratch, {a, b}, kDiagnosticIncident, cells[i].humus);
        Q below = 0;
        for (const auto& bands : optical.down) {
            for (const Q band : bands) below += band;
        }
        cover[i] = optical.cover;
        zstar[i] = optical.zstar;
        irradiance[i] = static_cast<double>(below) / static_cast<double>(kDiagnosticIncident);
        morphology[2 * i] = scratch.shape[0];
        morphology[2 * i + 1] = scratch.shape[1];
    });
}

void World::mix_atmosphere() {
    // A well-mixed atmosphere: pooled and shared out evenly in cell order, exactly.
    Q air = 0;
    Q vapour = 0;
    for (const Cell& c : cells) {
        air += c.air_c;
        vapour += c.sky_water;
    }
    const Q n = static_cast<Q>(cells.size());
    for (Q i = 0; i < n; ++i) {
        cells[i].air_c = air / n + (i < air % n ? 1 : 0);
        cells[i].sky_water = vapour / n + (i < vapour % n ? 1 : 0);
    }
}

void World::update(double daylight, JobSystem* jobs) {
    const double d = std::clamp(daylight, 0.0, 1.0);
    const Q photons = std::llround(static_cast<double>(config.photons_per_update) * d);
    water(std::llround(64.0 * d), 64, jobs);
    solar_input += photons * static_cast<Q>(cells.size());
    for_each_cell(jobs, cells.size(), [&](std::size_t i) { local(static_cast<int>(i), photons); });
    disperse();
    // The next optical epoch is published after every old gradient has been read.
    publish(jobs);
    mix_atmosphere();
    ++round;
}

Q World::commit_bites(std::span<BiteClaim> claims) {
    std::sort(claims.begin(), claims.end(), [](const BiteClaim& a, const BiteClaim& b) {
        if (a.plant_id != b.plant_id) return a.plant_id < b.plant_id;
        if (a.claimant != b.claimant) return a.claimant < b.claimant;
        return a.ordinal < b.ordinal;
    });
    Q eaten = 0;
    for (const BiteClaim& claim : claims) {
        if (claim.seat < 0 || static_cast<std::size_t>(claim.seat) >= seats.size()) continue;
        Plant& p = seats[claim.seat];
        if (p.id == 0 || p.id != claim.plant_id) continue;
        const int cell = claim.seat / 2;
        const float old_floor = express(p).browse_floor;
        Lots mouth{};
        const Q q = bite(p, mouth, claim.reach, claim.demand, claim.detox_n);
        if (claim.harvest != nullptr) {
            if (q > 0 && p.live[fruit] > 0 && claim.fruit_reach >= express(p).fruit_height) {
                move(p.live[fruit], mouth[fruit], 1);
                if (claim.gut_packet != nullptr && p.live[seed] >= 8 && packets.size() < packets.capacity()) {
                    Packet packet{next_id++, p.lineage, p.g, p.generation + 1, cell, round + 1, 0, true};
                    move(p.live[seed], packet.lots, 8);
                    packets.push_back(packet);
                    *claim.gut_packet = packet.id;
                    ++counts[cell].packets;
                }
            }
            *claim.harvest = mouth;
            const auto elements = atoms(mouth);
            for (int j = 0; j < kElements; ++j) exported[j] += elements[j];
        } else {
            for (int k = 0; k < kOrgans; ++k) cells[cell].animal[k] += mouth[k];
        }
        eaten += q;
        counts[cell].bites += q;
        morphology[claim.seat] = express(p);
        if (morphology[claim.seat].browse_floor > old_floor) ++counts[cell].browse_raises;
    }
    return eaten;
}

int World::cell_at(double x, double z) const noexcept {
    const int ix = std::clamp(static_cast<int>(x / cell_m), 0, width - 1);
    const int iz = std::clamp(static_cast<int>(z / cell_m), 0, depth - 1);
    return iz * width + ix;
}

void World::drop_packet(Id id, int cell) noexcept {
    for (auto& packet : packets) {
        if (packet.id != id || !packet.carried) continue;
        packet.cell = cell;
        packet.due = round + 1;
        packet.carried = false;
        return;
    }
}

Elements World::inventory(bool* ok, JobSystem* jobs) const {
    struct Partial {
        Elements v{};
        bool good{true};
    };
    constexpr std::size_t kChunks = 64;
    std::array<Partial, kChunks> partial{};
    const auto lots = [](Partial& out, const Lots& a) {
        for (const Q n : a) out.good = out.good && n >= 0;
        const Elements e = atoms(a);
        for (int j = 0; j < kElements; ++j) out.v[j] += e[j];
    };
    const std::size_t n = cells.size();
    const auto audit_chunk = [&](std::size_t chunk) {
        Partial& out = partial[chunk];
        const std::size_t begin = n * chunk / kChunks;
        const std::size_t end = n * (chunk + 1) / kChunks;
        for (std::size_t i = begin; i < end; ++i) {
            const Cell& c = cells[i];
            for (const Q q : {c.air_c, c.mineral, c.silica, c.sky_water, c.surface, c.top, c.deep, c.heat,
                              c.reflected, c.transmitted, c.humus, c.snag, c.log, c.mineral_tag}) {
                out.good = out.good && q >= 0;
            }
            out.good = out.good && c.mineral_tag <= c.mineral && c.acquired + c.mineral_tag == c.released;
            out.v[kC] += c.air_c + c.humus;
            out.v[kN] += c.mineral;
            out.v[kWater] += c.sky_water + c.surface + c.top + c.deep;
            out.v[kEnergy] += c.reflected + c.transmitted + c.heat + c.humus;
            out.v[kSi] += c.silica;
            Lots woodlots{};
            woodlots[wood] = c.snag + c.log;
            lots(out, woodlots);
            lots(out, c.litter);
            lots(out, c.animal);
            lots(out, c.carcass);
            lots(out, seats[2 * i].live);
            lots(out, seats[2 * i + 1].live);
        }
    };
    if (jobs != nullptr) {
        jobs->parallel_for_chunks(kChunks, audit_chunk);
    } else {
        for (std::size_t chunk = 0; chunk < kChunks; ++chunk) audit_chunk(chunk);
    }
    Partial all;
    for (const Partial& p : partial) {
        all.good = all.good && p.good;
        for (int j = 0; j < kElements; ++j) all.v[j] += p.v[j];
    }
    for (const Packet& a : packets) {
        Lots l{};
        l[seed] = a.lots;
        lots(all, l);
    }
    if (ok != nullptr) *ok = all.good;
    return all.v;
}

bool World::balanced(JobSystem* jobs) const {
    bool ok = true;
    const Elements now = inventory(&ok, jobs);
    Elements expected = opening;
    expected[kEnergy] += solar_input;
    for (int j = 0; j < kElements; ++j) expected[j] -= exported[j];
    return ok && now == expected;
}

std::size_t World::live_plants() const noexcept {
    return static_cast<std::size_t>(std::count_if(seats.begin(), seats.end(), [](const Plant& p) { return p.id != 0; }));
}

Metrics World::totals() const noexcept {
    Metrics all{};
    for (const Metrics& m : counts) {
        all.bites += m.bites;
        all.fallen += m.fallen;
        all.runoff += m.runoff;
        all.decay += m.decay;
        all.births += m.births;
        all.deaths += m.deaths;
        all.wood_growth += m.wood_growth;
        all.packets += m.packets;
        all.browse_raises += m.browse_raises;
    }
    return all;
}

void World::append_state_digest(StateDigestBuilder& digest) const {
    digest.fields(width, depth, cell_m, round, key, next_id, opening, solar_input, exported);
    const auto& c0 = config;
    digest.fields(c0.cadence_ticks, c0.founder_fraction, c0.photons_per_update, c0.wet_rain, c0.wet_jitter,
                  c0.dry_rain, c0.dry_jitter, c0.head_per_metre);
    digest.add(static_cast<std::uint64_t>(cells.size()));
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const Cell& c = cells[i];
        digest.fields(c.air_c, c.mineral, c.silica, c.sky_water, c.surface, c.top, c.deep, c.heat, c.reflected,
                      c.transmitted, c.humus, c.snag, c.log, c.mineral_tag, c.released, c.acquired);
        digest.fields(c.litter, c.animal, c.carcass, c.z, c.compaction, c.wetness, c.open_water);
        digest.fields(cover[i], irradiance[i], zstar[i]);
        const Metrics& m = counts[i];
        digest.fields(m.bites, m.fallen, m.runoff, m.decay, m.births, m.deaths, m.wood_growth, m.packets, m.browse_raises);
    }
    for (const Plant& p : seats) {
        digest.add(p.id);
        if (p.id == 0) continue;
        digest.fields(p.lineage, p.generation, p.g.target, p.g.spread, p.live, p.attachment_leaves,
                      p.attachment_spines, p.attachment_toxins, p.consumed_leaves, p.tangent);
    }
    digest.add(static_cast<std::uint64_t>(packets.size()));
    for (const Packet& a : packets) {
        digest.fields(a.id, a.lineage, a.g.target, a.g.spread, a.generation, a.cell, a.due, a.lots, a.carried);
    }
}

}  // namespace evolution::sim::flora_v2
