#include "flora_v2.h"
#include <chrono>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <omp.h>
#include <string>
#include <vector>

using namespace flora;
using Clock = std::chrono::steady_clock;
constexpr std::array<int, 8> dx{1, 1, 0, -1, -1, -1, 0, 1}, dz{0, 1, 1, 1, 0, -1, -1, -1};

struct Route {
    std::array<int, 2> to{-1, -1};
    std::array<Q, 2> q{};
};
// Steepest constrained plane among the eight triangular facets (closed boundary).
Route drains(int i, int w, int h, const std::vector<Cell> &cells) {
    Route result;
    const auto &c = cells[i];
    if (!c.surface)
        return result;
    std::array<int, 8> nb{};
    std::array<double, 8> drop{};
    for (int j = 0; j < 8; ++j) {
        int x = i % w + dx[j], z = i / w + dz[j];
        nb[j] = (x >= 0 && x < w && z >= 0 && z < h) ? z * w + x : -1;
        if (nb[j] >= 0) {
            const auto &other = cells[nb[j]];
            drop[j] = c.z - other.z + (c.surface - other.surface) / 400.;
        }
    }
    double steep = 0, weight = 0;
    int first = -1, second = -1;
    for (int a = 0; a < 8; ++a) {
        int b = (a + 1) % 8;
        if (nb[a] < 0)
            continue;
        double edge = drop[a] / std::hypot(dx[a], dz[a]);
        if (edge > steep) {
            steep = edge;
            first = a;
            second = a;
            weight = 0;
        }
        if (nb[b] < 0)
            continue;
        double gx = drop[a] * dz[b] - drop[b] * dz[a], gz = dx[a] * drop[b] - dx[b] * drop[a];
        double cross1 = dx[a] * gz - dz[a] * gx, cross2 = gx * dz[b] - gz * dx[b];
        if (cross1 <= 0 || cross2 <= 0)
            continue;
        double slope = std::hypot(gx, gz);
        if (slope > steep) {
            steep = slope;
            first = a;
            second = b;
            weight = std::atan2(cross1, dx[a] * gx + dz[a] * gz) / (pi / 4.);
        }
    }
    if (first < 0)
        return result;
    for (int j = 0; j < 2; ++j) {
        int a = j ? second : first;
        double k = 180 * (j ? weight : 1 - weight) / std::hypot(dx[a], dz[a]);
        result.to[j] = nb[a];
        result.q[j] = Q(std::max(0., head_flux(k, drop[a], 0)));
    }
    Q requested = result.q[0] + result.q[1];
    if (requested > c.surface) {
        result.q[0] = (c.surface * result.q[0] + requested / 2) / requested;
        result.q[1] = c.surface - result.q[0];
    }
    return result;
}

struct SkyStrip {
    std::array<std::array<Q, 3>, 8> down{}, out{};
    Q reflected{}, transmitted{}, soil_heat{};
    double zstar{}, cover{};
};
struct Segment {
    int slot{}, bud{};
    double height{}, width{};
    Material mat{};
};
struct Column {
    std::array<int, 2> slots{-1, -1};
    std::array<Q, 2> absorbed{};
    std::array<PlantMorphology, 2> shape{};
};
// PPA fills vacant sky strips first in descending bud-height order. Overtopped
// crowns see exactly the flux transmitted by the previously visited segments.
SkyStrip illuminate(Column &col, const std::vector<Plant> &plants, Q incident, Q humus) {
    SkyStrip sky;
    for (int j = 0; j < 24; ++j)
        sky.down[j / 3][j % 3] = incident / 24 + (j < incident % 24);
    std::array<Segment, 6> layers{};
    int count = 0;
    col.absorbed = {};
    for (int s = 0; s < 2; ++s)
        if (col.slots[s] >= 0) {
            const Plant &plant = plants[col.slots[s]];
            auto &m = col.shape[s];
            m = express(plant);
            for (int bud = 0; bud < 3; ++bud) {
                double area = bud == 0 ? m.leaf_low_m2
                                       : (bud == 1 ? m.leaf_high_m2 : plant.live[fruit] * pi * .025 * .025);
                if (area <= 0)
                    continue;
                double h = bud == 0 ? .22 * m.height : (bud == 1 ? m.height : m.fruit_height);
                layers[count++] = {s, bud, h, 8 * (-std::expm1(-area)), bud == 2 ? berry : foliage(m)};
            }
        }
    auto above = [](const Segment &a, const Segment &b) {
        if (a.height != b.height)
            return a.height > b.height;
        if (a.slot != b.slot)
            return a.slot < b.slot;
        return a.bud < b.bud;
    };
    for (int j = 1; j < count; ++j)
        for (int k = j; k > 0 && above(layers[k], layers[k - 1]); --k)
            std::swap(layers[k], layers[k - 1]);
    std::array<RGB, 8> escape;
    escape.fill({1, 1, 1});
    double cursor = 0;
    for (int j = 0; j < count; ++j) {
        auto layer = layers[j];
        double end = cursor + layer.width;
        if (cursor < 8 && end >= 8)
            sky.zstar = layer.height;
        for (int x = int(cursor); x < std::ceil(end); ++x) {
            double width = std::min(end, x + 1.) - std::max(cursor, double(x));
            for (int b = 0; b < 3; ++b) {
                Q &down = sky.down[x % 8][b];
                Q hit = std::llround(width * down), r = std::llround(hit * layer.mat.r[b]);
                Q t = std::min(hit - r, Q(std::llround(hit * layer.mat.t[b])));
                Q a = hit - r - t;
                Q escaped = std::llround(r * escape[x % 8][b]);
                sky.out[x % 8][b] += escaped;
                sky.reflected += escaped;
                sky.soil_heat += r - escaped;
                escape[x % 8][b] *= 1. - width * (1. - layer.mat.t[b]);
                down -= r + a;
                if (layer.bud == 2)
                    sky.soil_heat += a;
                else
                    col.absorbed[layer.slot] += a;
            }
        }
        cursor = end;
    }
    sky.cover = std::min(1., cursor / 8.);
    const auto albedo = soil_color(humus);
    for (int x = 0; x < 8; ++x)
        for (int b = 0; b < 3; ++b) {
            Q ground = sky.down[x][b], r = std::llround(ground * albedo[b]);
            // Porous ground transmits a small booked flux beyond the modelled soil.
            Q t = (ground - r) / 20;
            Q escaped = std::llround(r * escape[x][b]);
            sky.out[x][b] += escaped;
            sky.reflected += escaped;
            sky.transmitted += t;
            sky.soil_heat += ground - escaped - t;
        }
    return sky;
}

struct Metrics {
    Q bites{}, fallen{}, runoff{}, decay{}, births{}, gut{}, mutants{}, wood_growth{};
    int generations{};
};
struct World {
    int w, h, round{}, forcing{};
    Id key{};
    std::vector<Cell> cells;
    std::vector<Plant> plants;
    std::vector<Column> columns;
    std::vector<Route> routes;
    std::vector<double> cover, irradiance;
    std::vector<Packet> packets;
    std::vector<Metrics> counts;
    Id next_id{1};
    Elements opening{};
    World(int width, int height, int n, Id k, int rain_mode)
        : w(width), h(height), forcing(rain_mode), key(k), cells(w * h), columns(w * h), routes(w * h),
          cover(w * h), irradiance(w * h, 1.), counts(w * h) {
        std::vector<int> seats(2 * w * h);
        std::iota(seats.begin(), seats.end(), 0);
        for (size_t j = 0; j < seats.size(); ++j)
            std::swap(seats[j], seats[j + mix(k + j) % (seats.size() - j)]);
        for (int i = 0; i < w * h; ++i) {
            auto &c = cells[i];
            c.z = .012 * (i / w) + .003 * std::cos(i % w);
            c.compaction = .12 + .75 * std::pow(std::cos(.21 * (i % w) + .4 * std::sin(i / w)), 12);
            c.log = 3 + mix(k + i) % 5;
            c.surface = mix(k + 3 * i) % 12;
        }
        for (int j = 0; j < n; ++j) {
            int cell = seats[j] / 2;
            Plant p;
            p.id = next_id++;
            p.lineage = p.id;
            p.cell = cell;
            p.g = genome(mix(p.id + k));
            for (int a = 0; a < organs; ++a)
                p.live[a] = 1 + Q(60 * p.g.target[a]);
            columns[cell].slots[seats[j] % 2] = int(plants.size());
            plants.push_back(p);
        }
        opening = inventory();
    }
    Elements inventory() const {
        Elements v{};
        auto add = [&](Elements e) {
            for (int j = 0; j < 5; ++j) {
                check(e[j] >= 0, "negative ledger");
                v[j] += e[j];
            }
        };
        auto lots = [&](const Lots &a) {
            for (Q n : a)
                check(n >= 0, "negative lot");
            add(atoms(a));
        };
        for (const auto &c : cells) {
            for (Q n : {c.air_c, c.mineral, c.silica, c.sky_water, c.sun, c.surface, c.top, c.deep, c.heat,
                        c.reflected, c.transmitted, c.humus, c.snag, c.log, c.mineral_tag})
                check(n >= 0, "negative store");
            check(c.mineral_tag <= c.mineral && c.acquired + c.mineral_tag == c.released, "wood N tracer");
            add({c.air_c + c.humus, c.mineral, c.sky_water + c.surface + c.top + c.deep,
                 c.sun + c.reflected + c.transmitted + c.heat + c.humus, c.silica});
            Lots woodlots{};
            woodlots[wood] = c.snag + c.log;
            lots(woodlots);
            lots(c.litter);
            lots(c.animal);
            lots(c.carcass);
        }
        for (const auto &p : plants)
            lots(p.live);
        for (const auto &p : packets) {
            Lots a{};
            a[seed] = p.lots;
            lots(a);
        }
        return v;
    }
    int neighbor(int i, int x, int z) const {
        return std::clamp(i % w + x, 0, w - 1) + w * std::clamp(i / w + z, 0, h - 1);
    }
    void water() {
#pragma omp parallel for schedule(static)
        for (int i = 0; i < w * h; ++i) {
            auto &c = cells[i];
            int x = i % w;
            // Only the rain boundary condition sees a map coordinate.
            Q wet = 40 + mix(key + i + round) % 20, dry = 2 + mix(key + i + round) % 3;
            Q rain = forcing == 2 ? (wet + dry) / 2 : (((x < w / 2) != bool(forcing)) ? wet : dry);
            move(c.sky_water, c.surface, std::min(rain, c.sky_water));
            Q roots = 0;
            for (int s : columns[i].slots)
                if (s >= 0)
                    roots += plants[s].live[root];
            infiltration(c, roots);
            // Passive matrix flow plus the funded root junction.
            double diff = double(c.top) / c.cap() - c.deep / 400. + .15;
            Q down = std::clamp<Q>(std::llround(head_flux(3., diff, 0)), -c.deep, c.top);
            c.top -= down;
            c.deep += down;
            Q demand = (round % 6 < 4) ? std::min<Q>(roots, c.top + c.deep) / 2 : 0;
            root_exchange(c, roots, demand);
            move(c.top, c.sky_water, std::min<Q>(c.top, 3));
        }
#pragma omp parallel for schedule(static)
        for (int i = 0; i < w * h; ++i)
            routes[i] = drains(i, w, h, cells);
        // Unique source reservation and stable scatter. Received water waits one phase.
        for (int i = 0; i < w * h; ++i)
            for (int e = 0; e < 2; ++e)
                if (Q q = routes[i].q[e]) {
                    move(cells[i].surface, cells[routes[i].to[e]].surface, q);
                    counts[i].runoff += q;
                }
    }
    void organic(int i) {
        auto &c = cells[i];
        Id key0 = mix(key + Id(round) * w * h + i);
        Q n = decay_extent(c.log, .075, key0);
        decompose(c, c.log, wood, n, true);
        counts[i].decay += n;
        n = decay_extent(c.snag, .15, key0 + 1);
        move(c.snag, c.log, n);
        counts[i].fallen += n;
        for (int k = 0; k < organs; ++k) {
            decompose(c, c.litter[k], k, decay_extent(c.litter[k], .10, key0 + 2 + k));
            decompose(c, c.carcass[k], k, decay_extent(c.carcass[k], .15, key0 + 10 + k));
            if (round % 7 == 2)
                move(c.animal[k], c.carcass[k], c.animal[k]);
        }
        n = decay_extent(c.humus, .025, key0 + 20);
        c.humus -= n;
        c.air_c += n;
        c.heat += n;
    }
    void local(int i) {
        auto &c = cells[i];
        auto &col = columns[i];
        organic(i);
        Q photons = std::min<Q>(c.sun, (round % 6 < 4) ? 720 : 0);
        auto sky = illuminate(col, plants, photons, c.humus);
        c.sun -= photons;
        c.heat += sky.soil_heat;
        c.reflected += sky.reflected;
        c.transmitted += sky.transmitted;
        for (int s = 0; s < 2; ++s)
            if (col.slots[s] >= 0) {
                Plant &p = plants[col.slots[s]];
                Q &light = col.absorbed[s];
                Id roll = mix(key + p.id * 4711 + Id(round) * 13007);
                Q size = total(p.live);
                // Respire organic maintenance lots, including the optimized stem's proportional cost.
                int organ = mix(roll) % organs;
                Q bill = decay_extent(size, .008 + .006 * p.live[wood] / std::max<Q>(1, size), roll + 1);
                for (int j = 0; j < organs && bill; ++j) {
                    int donor = (organ + j) % organs;
                    Q resp = std::min(bill, p.live[donor]);
                    c.air_c += 4 * resp;
                    c.mineral += recipe(donor)[1] * resp;
                    c.top += resp;
                    c.heat += 4 * resp;
                    c.silica += recipe(donor)[4] * resp;
                    p.live[donor] -= resp;
                    bill -= resp;
                }
                // Stored root carbon rebuilds basal buds in light after defoliation.
                if (photons && p.live[low] + p.live[high] < 3 && c.top >= 3)
                    move(p.live[root], p.live[low], std::min<Q>(2, p.live[root]));
                // Two tips. One unit of design flow carries 18 water quanta per update.
                Q delivery = Q(2 * 18 * tip_flux(p.g)) / 3;
                Q potential = std::min({light / 5, c.top / 3, 2 + p.live[root] * 2, delivery});
                auto before = total(p.live);
                Q wood_added = 0;
                for (int step = 0; step < organs; ++step) {
                    int k = (step + int(roll % organs)) % organs;
                    Q desired = Q(std::floor((before + potential) * p.g.target[k] + .5));
                    Q grew = fix(c, light, p, k, std::min(potential, std::max<Q>(0, desired - p.live[k])));
                    potential -= grew;
                    if (k == wood)
                        wood_added = grew;
                }
                if (wood_added) {
                    std::array<double, 3> grad{
                        .5 * (irradiance[neighbor(i, 1, 0)] - irradiance[neighbor(i, -1, 0)]),
                        1. - irradiance[i],
                        .5 * (irradiance[neighbor(i, 0, 1)] - irradiance[neighbor(i, 0, -1)])};
                    p.tangent = steer(p.tangent, grad, .03 * wood_added);
                    counts[i].wood_growth += wood_added;
                }
                if (roll % 9 == 0) {
                    for (int claimant = 0; claimant < 2; ++claimant)
                        counts[i].bites += bite(p, c.animal, .45, 3);
                }
                if (roll % 101 == 0 || !total(p.live)) {
                    mortality(p, c);
                    col.slots[s] = -1;
                }
                c.heat += light;
                light = 0;
            }
        // The next optical epoch is published after all old gradients have been read.
    }
    void disperse() {
        for (int i = 0; i < w * h; ++i)
            for (int s : columns[i].slots)
                if (s >= 0) {
                    auto &p = plants[s];
                    if (p.live[seed] < 8)
                        continue;
                    Id ticket = mix(key + p.id * 2081 + Id(round) * 79);
                    if (ticket % 4)
                        continue;
                    bool gut = p.live[fruit] > 0 && ticket % 3 == 0;
                    if (gut) {
                        move(p.live[fruit], cells[i].animal[fruit], 1);
                        ++counts[i].gut;
                    }
                    int dir = (ticket >> 8) % 8;
                    Packet a{next_id++,
                             p.lineage,
                             p.g,
                             p.generation + 1,
                             neighbor(i, dx[dir], dz[dir]),
                             round + (gut ? 3 : 1),
                             0,
                             gut};
                    move(p.live[seed], a.lots, 8);
                    packets.push_back(a);
                }
        size_t keep = 0;
        for (auto a : packets) {
            if (a.gut && round < a.due) {
                // Carrier follows the more compact of two actually adjacent candidate tracks.
                int d = mix(a.id + round) % 8, e = (d + 2) % 8;
                int x = neighbor(a.cell, dx[d], dz[d]), y = neighbor(a.cell, dx[e], dz[e]);
                a.cell = cells[x].compaction >= cells[y].compaction ? x : y;
            }
            if (round < a.due) {
                packets[keep++] = a;
                continue;
            }
            a.gut = false;
            auto &slots = columns[a.cell].slots;
            auto place = std::find(slots.begin(), slots.end(), -1);
            if (cells[a.cell].top >= 12 && place != slots.end()) {
                Plant child;
                child.id = a.id;
                child.lineage = a.lineage;
                child.generation = a.generation;
                child.cell = a.cell;
                child.g = genome(mix(key + a.id), &a.g);
                move(a.lots, child.live[low], 4);
                move(a.lots, child.live[root], 4);
                *place = int(plants.size());
                plants.push_back(child);
                auto &m = counts[a.cell];
                ++m.births;
                m.mutants += (child.g.target != a.g.target);
                m.generations = std::max(m.generations, a.generation);
            } else if (round - a.due >= 8)
                move(a.lots, cells[a.cell].litter[seed], a.lots);
            else
                packets[keep++] = a;
        }
        packets.resize(keep);
    }
    void update() {
        water();
#pragma omp parallel for schedule(static)
        for (int i = 0; i < w * h; ++i)
            local(i);
        disperse();
#pragma omp parallel for schedule(static)
        for (int i = 0; i < w * h; ++i) {
            auto optical = illuminate(columns[i], plants, 2400, cells[i].humus);
            Q below = 0;
            for (auto bands : optical.down)
                for (Q band : bands)
                    below += band;
            cover[i] = optical.cover;
            irradiance[i] = below / 2400.;
        }
        ++round;
    }
};

void water_fixtures() {
    for (int turn = 0; turn < 3; ++turn) {
        std::array<Q, 2> entry{}, moist{}, growth{}, secondary{};
        int w = 7, center = 24, step = turn == 1 ? w : 1;
        for (int trail = 0; trail < 2; ++trail) {
            World a(w, w, 0, 11, 0);
            for (int i = 0; i < w * w; ++i) {
                auto &c = a.cells[i];
                c.top = 3;
                c.surface = 0;
                c.compaction = 0;
                c.z = -(turn == 1 ? i / w : i % w) - (turn == 2 ? .4 * (i / w) : 0.);
            }
            for (int i = 0; i < w * w; ++i) {
                Plant p;
                p.g = genome(27);
                p.id = 1;
                p.cell = i;
                p.live[low] = 16;
                p.live[root] = 12;
                p.live[wood] = 4;
                a.columns[i].slots[0] = int(a.plants.size());
                a.plants.push_back(p);
            }
            auto &source = a.cells[center];
            source.compaction = trail * .94;
            move(source.sky_water, source.surface, 120);
            a.opening = a.inventory();
            entry[trail] = infiltration(source, a.plants[center].live[root]);
            Route r = drains(center, w, w, a.cells);
            for (int e = 0; e < 2; ++e)
                if (r.q[e])
                    move(source.surface, a.cells[r.to[e]].surface, r.q[e]);
            auto &dest = a.cells[center + step];
            infiltration(dest, a.plants[center + step].live[root]);
            moist[trail] = dest.top;
            secondary[trail] = a.cells[center + 1 + w].surface;
            auto &receiver = a.plants[center + step];
            Q initial = total(receiver.live);
            a.local(center + step);
            growth[trail] = total(receiver.live) - initial;
            check(a.inventory() == a.opening, "slope ledger");
        }
        check(entry[1] < entry[0] && growth[1] > growth[0] && moist[1] > moist[0], "slope causal sign");
        if (turn == 2)
            check(secondary[1] > 0 && secondary[1] < 120, "D-infinity facet split");
        std::cout << "slope " << turn << " " << step << " " << entry[0] << " " << entry[1] << " " << moist[0]
                  << " " << moist[1] << " " << growth[0] << " " << growth[1] << " " << secondary[1] << "\n";
    }
    std::array<Q, 2> night{}, morning{}, growth{};
    Q day = 0;
    for (int attached = 0; attached < 2; ++attached) {
        World a(1, 1, 0, 1, 0);
        auto &c = a.cells[0];
        c.top = 24;
        c.deep = 260;
        Plant nurse;
        nurse.live[root] = 40;
        a.plants.push_back(nurse);
        a.opening = a.inventory();
        // Both arms retain their paid root mass and have identical histories up to dusk.
        day = root_exchange(c, 40, 24); // identical pre-night state in both arms
        night[attached] = root_exchange(c, attached ? 40 : 0, 0);
        morning[attached] = c.top;
        Plant seedling;
        Q light = 0;
        move(c.sun, light, 200);
        growth[attached] = fix(c, light, seedling, low, 40);
        move(light, c.heat, light);
        a.plants.push_back(seedling);
        check(a.inventory() == a.opening, "root ledger");
    }
    check(day < 0 && night[1] > 0 && growth[1] > growth[0], "night reversal");
    std::cout << "lift " << day << " " << night[1] << " " << morning[0] << " " << morning[1] << " " << growth[0]
              << " " << growth[1] << "\n";
}
void biology_fixtures() {
    World a(1, 1, 0, 17, 0);
    Plant p;
    p.g = genome(1);
    p.live[wood] = 80;
    p.live[low] = 10;
    p.live[high] = 30;
    p.live[toxin] = 8;
    p.live[spine] = 4;
    auto &c = a.cells[0];
    a.plants.push_back(p);
    a.opening = a.inventory();
    auto &tree = a.plants[0];
    double h = express(tree).height;
    Q b1 = bite(tree, c.animal, .3 * h, 8), b2 = bite(tree, c.animal, .3 * h, 20),
      b3 = bite(tree, c.animal, .3 * h, 99);
    check(tree.live[high] == 30 && tree.live[low] == 0 && b1 + b2 == 10 && !b3, "browse overdraw");
    check(express(tree).browse_floor == express(tree).height, "browse floor");
    check(a.inventory() == a.opening, "bite ledger");
    std::cout << "bite " << b1 << " " << b2 << " " << b3 << " " << tree.live[high] << " "
              << express(tree).browse_floor << "\n";
    Plant split = p, grouped = p;
    Lots many{}, one{};
    split.live[spine] = grouped.live[spine] = 0;
    for (int n = 0; n < 8; ++n)
        bite(split, many, h, 1, 1000);
    bite(grouped, one, h, 8, 1000);
    check(many == one && many[toxin] > 0, "bite-size composition exploit");
    auto mirror = p;
    std::array<double, 3> gradient{.7, .1, -.4};
    p.tangent = steer(p.tangent, gradient, .19);
    gradient[0] *= -1;
    mirror.tangent = steer(mirror.tangent, gradient, .19);
    auto m = express(p), r = express(mirror);
    check(m.lean_x == -r.lean_x && m.lean_z == r.lean_z && m.lean_x != 0, "reflection");
    double critical = std::sqrt(std::pow((3 - std::cbrt(4.)) / 2., 2) - .25);
    p.g.spread = critical - 1e-6;
    double shared = express(p).stem_spacing;
    p.g.spread = critical + 1e-6;
    double separate = express(p).stem_spacing;
    check(shared == 0 && separate > 0, "funded bifurcation");
    std::cout << "stem " << shared_saving() << " " << critical << " " << shared << " " << separate << " "
              << m.lean_x << " " << r.lean_x << "\n";
    std::array<Q, 2> acquired{}, tag{}, released{}, fibers{};
    for (int log = 0; log < 2; ++log) {
        World w(2, 1, 0, 3, 0);
        auto &cell = w.cells[0];
        cell.log = 0;
        cell.mineral = 1;
        cell.top = 200;
        Plant donor;
        donor.live[wood] = 48;
        w.plants.push_back(donor);
        w.plants.emplace_back();
        w.opening = w.inventory();
        mortality(w.plants[0], cell);
        move(cell.snag, cell.log, cell.snag);
        if (!log)
            move(cell.log, w.cells[1].log, cell.log);
        for (int t = 0; t < 20; ++t) {
            w.round = t;
            w.organic(0);
            Q light = 0;
            move(cell.sun, light, 20);
            auto n = fix(cell, light, w.plants[1], low, 2);
            acquired[log] += n;
            move(light, cell.heat, light);
            check(w.inventory() == w.opening, "nurse-log ledger");
        }
        tag[log] = cell.acquired;
        released[log] = cell.released;
        fibers[log] = cell.humus;
    }
    check(acquired[1] > acquired[0] && tag[1] > 0 && tag[1] <= released[1], "nurse-log tracer");
    std::cout << "log " << acquired[0] << " " << acquired[1] << " " << tag[1] << " " << released[1] << " "
              << fibers[1] << "\n";
    std::array<double, 2> start{}, end{};
    for (int reserves = 0; reserves < 2; ++reserves) {
        World w(1, 1, 0, 33, 0);
        auto &cell = w.cells[0];
        cell.top = 2;
        cell.log = 0;
        cell.surface = 0;
        Plant parent;
        parent.g = genome(71);
        parent.id = 1;
        parent.live[low] = 1;
        parent.live[root] = reserves ? 20 : 0;
        w.plants.push_back(parent);
        w.columns[0].slots[0] = 0;
        w.next_id = 3;
        if (reserves)
            w.packets.push_back({2, 1, parent.g, 1, 0, 0, 8, false});
        else {
            w.cells[0].litter[root] = 20;
            w.cells[0].litter[seed] = 8;
        } // same total atoms
        auto &col = w.columns[0];
        start[reserves] = illuminate(col, w.plants, 0, 0).cover;
        w.opening = w.inventory();
        move(cell.sky_water, cell.surface, 70);
        infiltration(cell, 0);
        w.local(0);
        w.disperse();
        end[reserves] = illuminate(col, w.plants, 0, 0).cover;
        check(w.inventory() == w.opening, "reserve ledger");
    }
    check(start[0] == start[1] && end[1] > end[0], "hidden reserve");
    std::cout << "bridge " << start[0] << " " << end[0] << " " << end[1] << "\n";
}

struct Pixel {
    Layer front, back;
    bool gap{}, hidden{}, visible{};
};
// Orthographic side view of two crowns. World coordinates are normalized by the
// main crown radius and height. A paid socket lies behind the opaque main trunk.
Pixel pixel(const PlantMorphology &m, double x, double y, bool fruit_on) {
    Pixel a;
    const double radius = std::max(.001f, m.crown_radius), height = std::max(.001f, m.height);
    x *= radius * 1.2;
    y = (y * 1.35 - .12) * height;
    auto disk = [&](double cx, double cy, double r) { return std::hypot(x - cx, y - cy) <= r; };
    auto segment = [&](double ax, double ay, double bx, double by, double r) {
        double vx = bx - ax, vy = by - ay, den = vx * vx + vy * vy;
        double t = den ? std::clamp(((x - ax) * vx + (y - ay) * vy) / den, 0., 1.) : 0;
        return disk(ax + t * vx, ay + t * vy, r);
    };
    double mid = m.lean_x, half = .5 * m.tip_span;
    bool wood_hit = false;
    for (int sign : {-1, 1}) {
        double anchor = sign * .5 * m.stem_spacing, end = mid + sign * half;
        double jx = m.junction_height > 0 ? mid * m.junction_height / height : anchor;
        wood_hit |= m.stem_radius > 0 && (segment(anchor, 0, jx, m.junction_height, m.stem_radius) ||
                                          segment(jx, m.junction_height, end, height,
                                                  m.stem_radius * (m.junction_height > 0 ? std::cbrt(.5) : 1)));
    }
    auto leaves = [&](double cx, double cy, double area) {
        if (area <= 0)
            return false;
        double rx = std::sqrt(area / (2 * pi * .24)), ry = .24 * rx;
        return std::pow((x - cx) / rx, 2) + std::pow((y - cy) / ry, 2) <= 1;
    };
    bool low_hit = false, upper = false;
    for (int sign : {-1, 1}) {
        low_hit |= leaves(.22 * (mid + sign * half), .22 * height, m.leaf_low_m2);
        upper |= leaves(mid + sign * half, height, m.leaf_high_m2);
    }
    bool hidden = false, visible = false;
    for (int j = 0; fruit_on && j < int(m.fruit_count); ++j) {
        double sign = (j % 2 ? 1. : -1.);
        double t = std::clamp((m.fruit_height - m.junction_height) / std::max(.001, height - m.junction_height),
                              0., 1.);
        double socket = mid * m.fruit_height / height + sign * (m.stem_spacing * .5 * (1 - t) + half * t);
        if (j % 3)
            socket += sign * (m.stem_radius + 1.5 * m.fruit_radius);
        bool hit = disk(socket, m.fruit_height, m.fruit_radius);
        hidden |= hit && wood_hit;
        visible |= hit && !wood_hit;
    }
    if (wood_hit)
        behind(a.front, bark);
    if (low_hit || upper)
        behind(a.front, foliage(m));
    if (hidden || visible)
        behind(a.back, berry);
    if (leaves(-.23 * radius, .72 * height, m.leaf_high_m2 * .6))
        behind(a.back, foliage(m));
    a.gap =
        !wood_hit && !low_hit && !upper && y > .39 * height && y < .46 * height && std::abs(x) > .7 * radius;
    a.hidden = hidden;
    a.visible = visible;
    return a;
}
inline Layer joined(const Layer &a, const Layer &b) {
    Layer c = a;
    for (int j = 0; j < 3; ++j) {
        c.p[j] += a.t[j] * b.p[j];
        c.t[j] *= b.t[j];
    }
    return c;
}
struct Mean {
    Layer sum{{}, {}};
    int count{};
    void add(const Layer &x) {
        for (int j = 0; j < 3; ++j) {
            sum.p[j] += x.p[j];
            sum.t[j] += x.t[j];
        }
        ++count;
    }
    Layer value(bool pack = false) const {
        Layer r = sum;
        for (auto *b : {&r.p, &r.t})
            for (auto &x : *b) {
                x /= count;
                if (pack)
                    x = std::round(x * 65535.) / 65535.;
            }
        return r;
    }
};
double error(const Layer &a, const Layer &b, int background) {
    double e = 0;
    for (int k = 0; k < 3; ++k)
        e = std::max(e, std::abs(a.p[k] - b.p[k] + background * (a.t[k] - b.t[k])));
    return e;
}
void optics_fixture(bool after_browse) {
    Plant p;
    p.g = genome(12);
    p.live = {12, 30, 9, 60, 3, 1, 5, 2};
    if (after_browse) {
        Lots eaten{};
        bite(p, eaten, .3 * express(p).height, 1000);
    }
    auto m = express(p);
    constexpr int n = 128;
    std::array<Layer, n * n> near{};
    std::array<Mean, (n / 4) * (n / 4)> mid_tiles{};
    int hidden = 0, gaps = 0, visible = 0;
    double exposed = 0, wrong = 0;
    for (int z = 0; z < n; ++z)
        for (int x = 0; x < n; ++x) {
            double xx = 2. * (x + .5) / n - 1, yy = (z + .5) / n;
            auto a = pixel(m, xx, yy, true), b = pixel(m, xx, yy, false);
            Layer value = joined(a.front, a.back), no_berry = joined(b.front, b.back);
            near[z * n + x] = value;
            mid_tiles[(z / 4) * (n / 4) + x / 4].add(value);
            if (a.hidden) {
                ++hidden;
                check(error(value, no_berry, 0) == 0, "occluded fruit leak");
            }
            if (a.gap) {
                ++gaps;
                check(value.t[0] == 1, "filled browse gap");
            }
            if (a.visible) {
                ++visible;
                exposed = std::max(exposed, error(value, no_berry, 0));
            }
        }
    double e[2][2]{};
    for (int z0 = 0; z0 < n; z0 += 16)
        for (int x0 = 0; x0 < n; x0 += 16) {
            Mean reference, mid, far, front, back;
            for (int z = z0; z < z0 + 16; ++z)
                for (int x = x0; x < x0 + 16; ++x) {
                    auto a = pixel(m, 2. * (x + .5) / n - 1, (z + .5) / n, true);
                    reference.add(near[z * n + x]);
                    front.add(a.front);
                    back.add(a.back);
                    // Far card builder composites depth buckets before footprint filtering.
                    far.add(joined(a.front, a.back));
                }
            for (int z = z0 / 4; z < z0 / 4 + 4; ++z)
                for (int x = x0 / 4; x < x0 / 4 + 4; ++x)
                    mid.add(mid_tiles[z * (n / 4) + x].value(true));
            wrong = std::max(wrong, error(reference.value(), joined(front.value(), back.value()), 1));
            for (int b = 0; b < 2; ++b) {
                e[0][b] = std::max(e[0][b], error(reference.value(), mid.value(), b));
                e[1][b] = std::max(e[1][b], error(reference.value(), far.value(true), b));
                check(e[0][b] <= 1. / 255 && e[1][b] <= 1. / 255, "LOD mismatch");
            }
        }
    check(hidden && gaps && visible && exposed > .01 && wrong > 1. / 255, "optical negative controls");
    if (after_browse) {
        std::cout << "lod_after_browse " << e[0][0] << " " << e[0][1] << " " << e[1][0] << " " << e[1][1]
                  << "\n";
        return;
    }
    // Real rebuild path: hold a hypothetical eye fixed and compare all three
    // irradiance channels after refreshing authoritative tissue from the same state.
    std::vector<Plant> plants{p};
    Column col;
    col.slots[0] = 0;
    auto sample = [&] {
        auto sky = illuminate(col, plants, 1200, 20);
        std::array<double, 24> rays{};
        for (int x = 0; x < 8; ++x) {
            auto node = pixel(col.shape[0], (x - 3.5) / 4., .22, true);
            auto color = joined(node.front, node.back);
            for (int b = 0; b < 3; ++b)
                rays[3 * x + b] = color.p[b] + color.t[b] * sky.out[x][b] / 50.;
        }
        return rays;
    };
    auto last = sample(), active = last;
    double leak = 0;
    TraitTexels prev = trait_texels(col.shape[0]), curr = prev;
    for (int t = 1; t <= 90; ++t) {
        if (t % 30 == 0) {
            prev = curr;
            active = sample();
            curr = trait_texels(col.shape[0]);
        }
        check(prev == curr, "static double-snapshot trait texture");
        for (int j = 0; j < 24; ++j)
            leak = std::max(leak, std::abs(active[j] - last[j]));
        last = active;
    }
    Lots mouth{};
    bite(plants[0], mouth, .3 * m.height, 1000);
    auto changed = sample();
    double signal = 0;
    for (int j = 0; j < 24; ++j)
        signal = std::max(signal, std::abs(changed[j] - last[j]));
    check(leak == 0 && signal > .01 && soil_color(40)[0] < soil_color(0)[0], "motion leak");
    std::cout << "optics " << e[0][0] << " " << e[0][1] << " " << e[1][0] << " " << e[1][1] << " " << wrong
              << " " << leak << " " << signal << " " << hidden << " " << gaps << " " << visible << " "
              << exposed << "\n";
}

void canonical(const World &w) {
    // Fixed-width little-endian encoding. No padding, inactive pointers or clocks.
    std::vector<char> bytes;
    auto put = [&](Id n) {
        for (int j = 0; j < 8; ++j)
            bytes.push_back(char((n >> (8 * j)) & 255));
    };
    auto real = [&](double d) { put(std::bit_cast<Id>(d)); };
    auto genes = [&](const Genome &g) {
        for (auto a : g.target)
            real(a);
        real(g.spread);
    };
    for (Id n : {Id(w.w), Id(w.h), Id(w.round), Id(w.forcing), w.key, w.next_id})
        put(n);
    for (auto n : w.opening)
        put(n);
    put(w.cells.size());
    for (size_t i = 0; i < w.cells.size(); ++i) {
        auto &c = w.cells[i];
        for (auto n :
             {c.air_c, c.mineral, c.silica, c.sky_water, c.sun, c.surface, c.top, c.deep, c.heat, c.reflected,
              c.transmitted, c.humus, c.snag, c.log, c.mineral_tag, c.released, c.acquired})
            put(n);
        for (auto &lots : {c.litter, c.animal, c.carcass})
            for (auto n : lots)
                put(n);
        real(c.z);
        real(c.compaction);
        real(w.cover[i]);
        real(w.irradiance[i]);
        for (auto s : w.columns[i].slots)
            put(s);
    }
    put(w.plants.size());
    for (auto &p : w.plants) {
        put(p.id);
        put(p.lineage);
        put(p.cell);
        put(p.generation);
        genes(p.g);
        for (auto n : p.live)
            put(n);
        for (auto n : {p.attachment_leaves, p.attachment_spines, p.attachment_toxins, p.consumed_leaves})
            put(n);
        for (auto d : p.tangent)
            real(d);
    }
    put(w.packets.size());
    for (auto &a : w.packets) {
        put(a.id);
        put(a.lineage);
        genes(a.g);
        put(a.generation);
        put(a.cell);
        put(a.due);
        put(a.lots);
        put(a.gut);
    }
    std::cout.write(bytes.data(), bytes.size());
}
void bench(int workers) {
    omp_set_dynamic(0);
    omp_set_num_threads(workers);
    int actual = 0;
#pragma omp parallel
    {
#pragma omp single
        actual = omp_get_num_threads();
    }
    check(actual == workers, "worker team size");
    // Separate exact-start throughput from the heavier continuously evolving replay.
    double fixed_ms = 0;
    for (int t = 0; t < 4; ++t) {
        World fixed(160, 160, 5000, 70429 + t, 0);
        fixed.round = t;
        auto start = Clock::now();
        fixed.update();
        fixed_ms += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        check(fixed.inventory() == fixed.opening, "fixed-load residual");
    }
    World a(160, 160, 5000, 70429, 0);
    double ms = 0;
    constexpr int steps = 12;
    for (int t = 0; t < steps; ++t) {
        auto start = Clock::now();
        a.update();
        ms += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        check(a.inventory() == a.opening, "benchmark residual");
    }
    Metrics all{};
    for (auto &m : a.counts) {
        all.bites += m.bites;
        all.fallen += m.fallen;
        all.runoff += m.runoff;
        all.decay += m.decay;
        all.gut += m.gut;
        all.births += m.births;
    }
    check(all.bites && all.fallen && all.runoff && all.decay && all.gut && all.births,
          "inactive benchmark pathway");
    std::cerr << std::setprecision(9) << "bench " << workers << " " << ms / steps << " " << ms / (30 * steps)
              << " " << all.bites << " " << all.fallen << " " << all.runoff << " " << all.decay << " "
              << all.gut << " " << all.births << " fixed_ms=" << fixed_ms / 4
              << " fixed_tick_ms=" << fixed_ms / (4 * 30) << " final_live="
              << std::count_if(a.plants.begin(), a.plants.end(), [](auto &p) { return total(p.live) > 0; })
              << "\n";
    canonical(a);
}
void landscape(Id seed_key, int forcing) {
    World a(16, 10, 145, seed_key, forcing);
    double left = 0, right = 0;
    for (int t = 0; t < 72; ++t) {
        a.update();
        check(a.inventory() == a.opening, "eco residual");
        if (t >= 60)
            for (int i = 0; i < a.w * a.h; ++i)
                (i % a.w < a.w / 2 ? left : right) += a.cover[i] / (80. * 12);
    }
    Q births = 0, mutants = 0;
    int gen = 0;
    for (auto &m : a.counts) {
        births += m.births;
        mutants += m.mutants;
        gen = std::max(gen, m.generations);
    }
    check(births && mutants && gen >= 2, "evolution inactive");
    double wood_fraction[2]{}, seed_fraction[2]{};
    int living[2]{};
    for (const auto &col : a.columns)
        for (int slot : col.slots)
            if (slot >= 0) {
                const auto &p = a.plants[slot];
                int side = (p.cell % a.w) >= a.w / 2;
                wood_fraction[side] += p.g.target[wood];
                seed_fraction[side] += p.g.target[seed];
                ++living[side];
            }
    std::cout << "eco " << seed_key << " " << forcing << " " << left << " " << right << " " << births << " "
              << mutants << " " << gen << " " << wood_fraction[0] / living[0] << " "
              << wood_fraction[1] / living[1] << " " << seed_fraction[0] / living[0] << " "
              << seed_fraction[1] / living[1] << "\n";
}
// Measure seasonal adult output with equal founding C and newly produced seeds only.
// The Python two-stage projection uses these extensive counts at rarity.
void life_table() {
    constexpr int reps = 96;
    for (int lineage = 0; lineage < 2; ++lineage)
        for (int dry = 0; dry < 2; ++dry) {
            int survivors = 0, germinable = 0;
            Q seeds = 0;
            Genome g = genome(37 + lineage); // independently drawn continuous calibration genomes
            for (int r = 0; r < reps; ++r) {
                World w(1, 1, 0, 811 + r, 0);
                auto &c = w.cells[0];
                c.log = 0;
                c.surface = 0;
                c.top = (r * 7) % 16;
                c.deep = dry ? 26 : 200;
                Plant p;
                p.g = g;
                p.id = 1;
                double carrying = 1. - g.target[seed];
                Q left = 140;
                for (int k = 0; k < seed; ++k) {
                    p.live[k] = Q(140 * g.target[k] / carrying);
                    left -= p.live[k];
                }
                p.live[root] += left;
                w.plants.push_back(p);
                w.columns[0].slots[0] = 0;
                w.opening = w.inventory();
                for (int t = 0; t < 6; ++t) {
                    w.round = t;
                    move(c.sky_water, c.surface, dry ? 2 : 40);
                    infiltration(c, w.plants[0].live[root]);
                    if (t == 0)
                        germinable += c.top >= 12;
                    w.local(0);
                    check(w.inventory() == w.opening, "life table ledger");
                }
                if (w.columns[0].slots[0] >= 0)
                    ++survivors;
                seeds += w.plants[0].live[seed] / 8;
            }
            std::cout << "life " << lineage << " " << dry << " " << double(survivors) / reps << " "
                      << double(germinable) / reps << " " << double(seeds) / reps << "\n";
        }
}
int main(int argc, char **argv) {
    try {
        std::cout << std::setprecision(12);
        omp_set_num_threads(1);
        std::string mode = argc > 1 ? argv[1] : "fixtures";
        if (mode == "fixtures") {
            water_fixtures();
            biology_fixtures();
            optics_fixture(false);
            optics_fixture(true);
        } else if (mode == "life")
            life_table();
        else if (mode == "recipes") {
            for (int k = 0; k < organs; ++k) {
                std::cout << "recipe " << k;
                for (Q n : recipe(k))
                    std::cout << " " << n;
                std::cout << "\n";
            }
        } else if (mode == "bench" && argc == 3)
            bench(std::stoi(argv[2]));
        else if (mode == "eco" && argc == 3)
            for (int forcing = 0; forcing < 3; ++forcing)
                landscape(std::stoull(argv[2]), forcing);
        else
            return 2;
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
