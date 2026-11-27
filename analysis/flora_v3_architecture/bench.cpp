#include "flora_v3.hpp"
#include "morphology.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numeric>
#include <omp.h>
#include <stdexcept>
#include <string_view>

using namespace flora3;
namespace {
enum Mode { full, flat_lma, local, ungrazed, no_transport };
constexpr const char *labels[]{"full", "flat_lma", "local", "ungrazed",
                               "no_transport"};
constexpr int embryo_size = 32, ripe_time = 5, maturity = 14;
using Inventory = std::array<Q, 4>; // C,N,W,energy
struct Counters {
  int births{}, animal_births{}, fruit_births{}, dry_births{}, fruits{},
      grazed{}, deaths{};
};
void require(bool ok, const char *why) {
  if (!ok)
    throw std::logic_error(why);
}
Key mix(Key x) {
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}
Key draw(Key seed, int round, Key id, int stream) {
  return mix(
      seed ^
      mix((Key(round) << 32) + unsigned(stream) + 0x9e3779b97f4a7c15ULL) ^
      mix(id + 1));
}
double unit(Key x) { return double(x >> 11) * 0x1p-53; }
int sum(const Layers &a) { return std::accumulate(a.begin(), a.end(), 0); }
int living(const Plant &p) {
  return sum(p.leaf) + p.roots + p.wood + p.thorn + p.reserve + p.embryo +
         p.flesh;
}
int effective_lma(const Genome &g, Mode mode) {
  return mode == flat_lma ? 110 : 40 + 200 * g.lma / 255;
}
int water_cost(int lma) { return 7 - (lma - 40) / 40; } // includes bound water
double wood_share(const Genome &g) {
  return std::max(0, int(g.cambium) - 80) * 0.68 / 175;
}
int flesh_cost(const Genome &g) { return std::max(0, int(g.pulp) - 175) / 5; }
Genome genome(Key key, const Genome *parent = nullptr) {
  auto mutate = [&](int lane, int old) {
    const auto bits = draw(key, 0, 0, lane);
    return static_cast<std::uint8_t>(
        parent ? std::clamp(old + int(bits % 33) - 16, 0, 255)
               : int(bits % 256));
  };
  const Genome zero{};
  const auto &p = parent ? *parent : zero;
  return {mutate(1, p.lma),    mutate(2, p.cambium),    mutate(3, p.branching),
          mutate(4, p.basal),  mutate(5, p.dissection), mutate(6, p.pulp),
          mutate(7, p.prickle)};
}
int band_at(double height) {
  int b = 0;
  while (b + 1 < bands && levels[b + 1] <= height)
    ++b;
  return b;
}
Footprint shape(const Plant &p, Mode mode) {
  Footprint f{};
  if (!p.id)
    return f;
  f.lma = effective_lma(p.g, mode);
  const double area = double(sum(p.leaf)) / f.lma;
  for (int b = 0; b < bands; ++b)
    f.area[b] = 1024LL * p.leaf[b] / f.lma;
  f.stems = p.wood ? 1 + p.g.branching / 64 : 0;
  const double herb = 0.05 + 0.43 * area / (0.7 + area);
  if (p.wood) {
    const double structural = std::cbrt(0.7 * p.wood / (22.0 * f.stems));
    const double hydraulic =
        std::sqrt(0.3 * p.wood / (0.18 * std::max(area, 0.02)));
    f.height = herb + std::min(structural, hydraulic);
  } else
    f.height = herb;
  f.top_band = band_at(f.height);
  f.radius = std::min({4.0, std::sqrt(area / 3.141592653589793),
                       0.45 + 0.73 * (f.height - herb)});
  f.disk = mode == local
               ? 0
               : std::clamp(int(std::floor(f.radius + 0.5)), 0, max_radius);
  return f;
}
template <class Fn> void disk(int width, int home, int radius, Fn fn) {
  const int x = home % width, z = home / width;
  for (int dz = -radius; dz <= radius; ++dz) {
    if (z + dz < 0 || z + dz >= width)
      continue;
    for (int dx = -radius; dx <= radius; ++dx)
      if (dx * dx + dz * dz <= radius * radius && x + dx >= 0 && x + dx < width)
        fn((z + dz) * width + x + dx);
  }
}
int landing(int width, int home, int dx, int dz) {
  return std::clamp(home / width + dz, 0, width - 1) * width +
         std::clamp(home % width + dx, 0, width - 1);
}
Plant seedling(Key id, Key lineage, Genome g, int generation) {
  Plant p{};
  p.id = id;
  p.lineage = lineage;
  p.g = g;
  p.generation = generation;
  p.leaf[0] = 12;
  p.roots = 8;
  p.reserve = embryo_size - 20;
  return p;
}
Grid initialize(int width, Key seed) {
  Grid w{};
  w.width = width;
  w.seed = seed;
  const int n = width * width;
  w.cells.resize(n);
  w.plants.resize(slots * n);
  w.packets.resize(slots * n);
  w.shapes.resize(slots * n);
  w.photons.resize(slots * n);
  w.offsets.resize(n + 1);
  w.cursor.resize(n);
  w.ground_light.resize(n);
  w.edges.reserve(slots * n * 49);
  const double phase = unit(mix(seed)) * 6.28;
  for (int i = 0; i < n; ++i) {
    const double x = double(i % width) / width, z = double(i / width) / width;
    auto &c = w.cells[i];
    const double ridge = (std::sin(9 * x + 3 * z + phase) +
                          std::cos(7 * z - 2 * x - phase) + 2) *
                         0.25;
    const double valley = 1 - ridge;
    c.elevation_mm = int(12000 * ridge);
    c.rain = int(18 + 2450 * valley * valley + 15 * unit(draw(seed, 0, i, 40)));
    c.visits = int(12 + 190 * (0.5 + 0.5 * std::sin(8 * z + phase)) * valley);
    for (int k = 0; k < slots; ++k) {
      const int seat = i * slots + k;
      const Key id = seat + 1;
      if (draw(seed, 0, seat, 31) % 100 < 31)
        w.plants[seat] = seedling(id, id, genome(draw(seed, 0, id, 32)), 0);
    }
  }
  return w;
}
int claim_area(const Grid &w, const Edge &e, int b) {
  const auto &f = w.shapes[e.seat];
  return f.area[b] / f.count + (e.ordinal < f.area[b] % f.count);
}
void illuminate(Grid &w, Mode mode, int sky, int workers) {
  const int n = int(w.cells.size());
  std::fill(w.offsets.begin(), w.offsets.end(), 0);
  for (int s = 0; s < slots * n; ++s) {
    auto &f = w.shapes[s];
    f = shape(w.plants[s], mode);
    if (!sum(f.area))
      continue;
    disk(w.width, s / slots, f.disk, [&](int i) {
      ++w.offsets[i + 1];
      ++f.count;
    });
  }
  std::partial_sum(w.offsets.begin(), w.offsets.end(), w.offsets.begin());
  std::copy_n(w.offsets.begin(), n, w.cursor.begin());
  w.edges.resize(w.offsets.back());
  for (int s = 0; s < slots * n; ++s) {
    const auto &f = w.shapes[s];
    if (!f.count)
      continue;
    int j = 0;
    disk(w.width, s / slots, f.disk, [&](int i) {
      auto &e = w.edges[w.cursor[i]++];
      e.seat = s;
      e.ordinal = j++;
    });
  }
#pragma omp parallel for schedule(static) num_threads(workers) if (workers > 1)
  for (int i = 0; i < n; ++i) {
    Layers totals{};
    const int lo = w.offsets[i], hi = w.offsets[i + 1];
    for (int j = lo; j < hi; ++j) {
      auto &e = w.edges[j];
      const auto &f = w.shapes[e.seat];
      for (int b = 0; b < bands; ++b) {
        // Loss of supporting wood collapses any higher occupied band.
        const int k = std::min(b, f.top_band);
        e.credit[b] = claim_area(w, e, b);
        totals[k] += e.credit[b];
      }
    }
    Layers hits{}, prefix{};
    int down = sky;
    for (int b = bands - 1; b >= 0; --b) {
      hits[b] = int(Q(down) * totals[b] / (1024 + totals[b]));
      down -= hits[b];
    }
    w.ground_light[i] = down;
    for (int j = lo; j < hi; ++j) {
      auto &e = w.edges[j];
      const auto &f = w.shapes[e.seat];
      for (int b = 0; b < bands; ++b) {
        const int k = std::min(b, f.top_band), area = e.credit[b];
        if (area) {
          const int end = prefix[k] + area;
          e.credit[b] = int((Q(hits[k]) * end) / totals[k] -
                            (Q(hits[k]) * prefix[k]) / totals[k]);
          prefix[k] = end;
        }
      }
    }
  }
  std::fill(w.photons.begin(), w.photons.end(), Layers{});
  for (const auto &e : w.edges)
    for (int b = 0; b < bands; ++b)
      w.photons[e.seat][b] += e.credit[b];
}
void retire(int &store, int amount, Cell &c) {
  require(amount >= 0 && amount <= store, "overdraw");
  store -= amount;
  c.litter += amount;
}
void pay_turnover(int &store, int &carry, int rate, Cell &c) {
  const Q demand = carry + Q(store) * rate;
  const int paid = int(demand / 1024);
  carry = int(demand % 1024);
  retire(store, paid, c);
}
void local_step(Grid &w, int i, Mode mode, Counters &stats) {
  auto &c = w.cells[i];
  const int t = w.round;
  const int rain = (t % 24 < 16 ? c.rain : c.rain / 8);
  const Q recharge = std::min(c.vapour, Q(rain));
  c.vapour -= recharge;
  c.water += recharge;
  const Q evaporation = std::min(c.water, 12 + c.water / 16);
  c.water -= evaporation;
  c.vapour += evaporation;
  const Q dung = c.animal / 4;
  c.animal -= dung;
  c.litter += dung;
  const Q decay = c.litter / 5;
  c.litter -= decay;
  c.air_c += 4 * decay;
  c.mineral += decay;
  c.water += decay;
  c.heat += 4 * decay;
  c.heat += w.ground_light[i];
  for (int k = 0; k < slots; ++k) {
    const int s = i * slots + ((k + t) % slots);
    auto &p = w.plants[s];
    if (!p.id)
      continue;
    const auto &f = w.shapes[s];
    const auto &light = w.photons[s];
    const int captured = sum(light), lma = f.lma;
    const int water = water_cost(lma);
    const int fixed =
        int(std::min<Q>({captured / 5, 2 * sum(p.leaf), 5 * p.roots,
                         c.air_c / 4, c.mineral, c.water / water}));
    c.air_c -= 4 * fixed;
    c.mineral -= fixed;
    c.water -= water * fixed;
    c.vapour += (water - 1) * fixed;
    c.heat += captured - 4 * fixed;
    p.reserve += fixed;
    for (int b = 0; b < bands; ++b) {
      const int base = 10 + 55 * (240 - lma) / 200;
      const int shade_cost = light[b] < p.leaf[b] / 3 ? 130 : 0;
      pay_turnover(p.leaf[b], p.turnover_carry[b], base + shade_cost, c);
    }
    pay_turnover(p.roots, p.root_carry, 16, c);
    pay_turnover(p.wood, p.wood_carry, 5, c);
    pay_turnover(p.thorn, p.thorn_carry, 10, c);
    const double basal = p.g.basal / 255.0;
    if (mode != ungrazed && draw(w.seed, t, s, 18) % 256 < unsigned(c.visits)) {
      const int before = sum(p.leaf);
      const double reach = 0.22 + 1.1 * unit(draw(w.seed, t, s, 19));
      int service =
          std::max(1, int(100 / (1 + (lma - 40) / 90.0 +
                                 4.0 * p.thorn / std::max(1, sum(p.leaf)))));
      int cut = 0;
      for (int b = 0; b < bands && levels[std::min(b, f.top_band)] <= reach;
           ++b) {
        const int q = std::min(service, p.leaf[b]);
        p.leaf[b] -= q;
        c.animal += q;
        service -= q;
        cut += q;
      }
      const int prickles = before ? int(Q(cut) * p.thorn / before) : 0;
      p.thorn -= prickles;
      c.animal += prickles;
      const double bud = 0.025 + (1 - basal) * f.height;
      if (cut && reach >= bud && bud > 0.08)
        p.damage = 2;
      stats.grazed += cut;
    }
    if (p.damage) {
      retire(p.reserve, std::min(p.reserve, 4), c);
      --p.damage;
    }
    // Construction uses material already in reserve. Protected basal tissue
    // trades an increased root allocation for a lower exposed growing point.
    const int reserve_floor = 4 + sum(p.leaf) / 20;
    const int budget = std::max(0, p.reserve - reserve_floor);
    const bool mature =
        p.age >= maturity && sum(p.leaf) + p.roots + p.wood >= 180;
    const int pulp = flesh_cost(p.g);
    if (mature && !p.embryo && budget >= 2 * (embryo_size + pulp)) {
      p.reserve -= embryo_size + pulp;
      p.embryo = embryo_size;
      p.flesh = pulp;
      p.ripe_age = 0;
      stats.fruits += (pulp > 0);
    }
    if (p.embryo) {
      ++p.ripe_age;
      const bool visit =
          p.flesh && draw(w.seed, t, s, 22) % 256 <
                         unsigned(c.visits) * p.flesh / (p.flesh + 8);
      auto &packet = w.packets[s];
      if (!packet.lots && (visit || !p.flesh || p.ripe_age >= ripe_time)) {
        const bool carried = visit;
        const int reach = carried && mode != no_transport ? 8 : 1;
        const int dx =
            int(draw(w.seed, t, s, 23) % unsigned(2 * reach + 1)) - reach;
        const int dz =
            int(draw(w.seed, t, s, 24) % unsigned(2 * reach + 1)) - reach;
        const Key id = Key(t + 1) * w.plants.size() + s + 1;
        packet = {id,
                  p.lineage,
                  genome(draw(w.seed, t, p.id, 25), &p.g),
                  landing(w.width, i, dx, dz),
                  p.embryo,
                  p.generation + 1,
                  t + (carried ? 2 : 1),
                  carried,
                  p.flesh > 0};
        if (visit)
          c.animal += p.flesh;
        else
          c.litter += p.flesh;
        p.embryo = p.flesh = p.ripe_age = 0;
      }
    }
    const int spend = std::max(0, p.reserve - reserve_floor);
    const int wood = int(spend * wood_share(p.g));
    const int roots = int(spend * (0.12 + 0.18 * basal));
    const int thorn = int(spend * std::max(0, int(p.g.prickle) - 160) / 2800);
    const int leaves = p.damage ? 0 : spend - wood - roots - thorn;
    p.reserve -= wood + roots + thorn + leaves;
    p.wood += wood;
    p.roots += roots;
    p.thorn += thorn;
    p.leaf[f.top_band] += leaves;
    // A stripped seedling can resprout from a funded root, at most once per
    // lot.
    if (!sum(p.leaf) && p.roots >= 3 && !p.damage) {
      p.roots -= 3;
      p.leaf[0] += 2;
      c.litter += 1;
    }
    // Consume reserves even at zero growth. Persistent thorns and an embryo
    // cannot keep an otherwise leafless, rootless plant alive.
    const int upkeep = 1 + (p.wood + p.roots) / 160;
    const int available = std::min(upkeep, p.reserve);
    retire(p.reserve, available, c);
    if (available < upkeep)
      retire(p.roots, std::min(p.roots, upkeep - available), c);
    ++p.age;
    if ((!sum(p.leaf) && !p.roots && !p.reserve) ||
        draw(w.seed, t, s, 27) % 190 == 0) {
      c.litter += living(p);
      p = Plant{};
      ++stats.deaths;
    }
  }
}
Inventory inventory(const Grid &w) {
  Inventory inv{};
  for (std::size_t i = 0; i < w.cells.size(); ++i) {
    const auto &c = w.cells[i];
    require(std::min({c.air_c, c.mineral, c.water, c.vapour, c.litter, c.animal,
                      c.heat}) >= 0,
            "negative pool");
    Q tissue = c.litter + c.animal;
    for (int k = 0; k < slots; ++k) {
      const auto &p = w.plants[slots * i + k];
      const auto &pack = w.packets[slots * i + k];
      require(std::min({p.wood, p.roots, p.thorn, p.reserve, p.embryo, p.flesh,
                        pack.lots}) >= 0 &&
                  *std::min_element(p.leaf.begin(), p.leaf.end()) >= 0,
              "negative tissue");
      require((p.embryo == 0 || p.embryo == embryo_size) &&
                  (!p.flesh || p.embryo) &&
                  (!pack.lots || pack.lots == embryo_size),
              "unfunded packet");
      tissue += living(p) + pack.lots;
    }
    inv[0] += c.air_c + 4 * tissue;
    inv[1] += c.mineral + tissue;
    inv[2] += c.water + c.vapour + tissue;
    inv[3] += c.heat + 4 * tissue;
  }
  return inv;
}
void settle(Grid &w, Counters &counts) {
  for (auto &pack : w.packets) {
    if (!pack.lots || pack.due > w.round)
      continue;
    const int dest = pack.destination;
    bool born = false;
    for (int k = 0; k < slots; ++k) {
      auto &place = w.plants[slots * dest + k];
      if (place.id || w.cells[dest].water < 8)
        continue;
      place = seedling(pack.id, pack.lineage, pack.genome, pack.generation);
      ++counts.births;
      counts.animal_births += pack.carried;
      counts.fruit_births += pack.fleshed;
      counts.dry_births += !pack.fleshed;
      born = true;
      break;
    }
    if (!born)
      w.cells[dest].litter += pack.lots;
    pack = {};
  }
}
void add(Counters &a, const Counters &b) {
  a.births += b.births;
  a.animal_births += b.animal_births;
  a.fruit_births += b.fruit_births;
  a.dry_births += b.dry_births;
  a.fruits += b.fruits;
  a.grazed += b.grazed;
  a.deaths += b.deaths;
}
Key digest(const Grid &w) {
  Key h = 1469598103934665603ULL;
  const auto field = [&](auto... xs) {
    ((h = (h ^ Key(xs)) * 1099511628211ULL), ...);
  };
  const auto genes = [&](Genome g) {
    field(g.lma, g.cambium, g.branching, g.basal, g.dissection, g.pulp,
          g.prickle);
  };
  field(w.width, w.round, w.seed);
  for (const auto &c : w.cells)
    field(c.air_c, c.mineral, c.water, c.vapour, c.litter, c.animal, c.heat,
          c.rain, c.visits, c.elevation_mm);
  for (const auto &p : w.plants) {
    field(p.id, p.lineage);
    genes(p.g);
    for (int a : p.leaf)
      field(a);
    for (int a : p.turnover_carry)
      field(a);
    field(p.wood, p.roots, p.thorn, p.reserve, p.embryo, p.flesh, p.ripe_age,
          p.age, p.generation, p.root_carry, p.wood_carry, p.thorn_carry,
          p.damage);
  }
  for (const auto &p : w.packets) {
    field(p.id, p.lineage);
    genes(p.genome);
    field(p.destination, p.lots, p.generation, p.due, p.carried, p.fleshed);
  }
  for (int a : w.ground_light)
    field(a);
  return h;
}
struct Result {
  Grid w;
  Counters counts;
  std::vector<Key> trace;
  double ms{}, max_ms{};
};
Result run(int width, Key seed, Mode mode, int rounds, int workers,
           bool benchmark = false, bool record = false) {
  auto w = initialize(width, seed);
  if (benchmark) {
    // Measured load fixture. Force occupied neighbours and overlapping paid
    // disks. Ecological trials below always start with identical 32-lot
    // seedlings.
    for (int s = 0; s < int(w.plants.size()); ++s) {
      auto &p = w.plants[s];
      if (!p.id)
        p = seedling(s + 1, s + 1, genome(draw(seed, 0, s, 32)), 0);
      if (s % 12 == 0) {
        p.wood = 32000;
        p.roots = 1200;
        p.leaf[4] = 1000;
        p.leaf[5] = 6600;
      }
    }
  }
  auto expected = inventory(w);
  Counters total{};
  std::vector<Counters> per_cell(w.cells.size());
  std::vector<Key> trace;
  double elapsed = 0, peak = 0;
  for (int t = 0; t < rounds; ++t) {
    w.round = t;
    const auto start = std::chrono::steady_clock::now();
    const int sky = 2200 - int(350 * std::cos(t * 0.26));
    illuminate(w, mode, sky, workers);
#pragma omp parallel for schedule(static) num_threads(workers) if (workers > 1)
    for (int i = 0; i < int(w.cells.size()); ++i) {
      per_cell[i] = {};
      local_step(w, i, mode, per_cell[i]);
    }
    for (const auto &item : per_cell)
      add(total, item);
    settle(w, total);
    expected[3] += Q(sky) * w.cells.size();
    require(inventory(w) == expected, "C/N/W/energy residual");
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - start)
                          .count();
    elapsed += ms;
    peak = std::max(peak, ms);
    if (benchmark || record)
      trace.push_back(digest(w));
  }
  return {std::move(w), total, std::move(trace), elapsed / rounds, peak};
}
double median(std::vector<double> v) {
  if (v.empty())
    return -1;
  std::sort(v.begin(), v.end());
  return 0.5 * (v[v.size() / 2] + v[(v.size() - 1) / 2]);
}
void metrics(Result &r, Mode mode) {
  auto &w = r.w;
  // Publish once on the terminal state. No ecological energy credit in this
  // diagnostic pass.
  illuminate(w, mode, 2200, 1);
  std::vector<int> tall_positions;
  std::vector<double> heights, clearance, nn;
  int expressed_ferns = 0;
  int open = 0, fern = 0, shrub = 0, broad = 0, needle = 0, ripe = 0, live = 0,
      desc = 0, covered = 0, clear = 0, clear_projected = 0;
  Q basal_mass = 0, basal_weight = 0, dry_trait = 0, shade_trait = 0,
    dry_leaves = 0, shade_leaves = 0;
  for (int s = 0; s < int(w.plants.size()); ++s) {
    const auto &p = w.plants[s];
    if (!p.id)
      continue;
    ++live;
    desc += p.generation > 0;
    ripe += p.flesh > 0;
    const int i = s / slots, leaves = sum(p.leaf);
    const auto &f = w.shapes[s];
    const double ground = w.ground_light[i] / 2200.0;
    bool overhead = false;
    for (int j = w.offsets[i]; j < w.offsets[i + 1]; ++j) {
      const auto &other = w.shapes[w.edges[j].seat];
      if (other.height >= 5 && other.area[5] + other.area[6] > 0)
        overhead = true;
    }
    if (!p.wood && leaves && ground >= 0.35 && !overhead)
      ++open;
    if (!p.wood && leaves && overhead && p.g.dissection >= 128) {
      ++fern;
      const auto m = express(p, f, 0);
      expressed_ferns += m.dissection >= 0.5f;
    }
    if (p.wood && f.height >= 0.65 && f.height < 5 && f.stems >= 2 && leaves)
      ++shrub;
    if (f.height >= 5 && f.stems == 1 && leaves) {
      tall_positions.push_back(i);
      heights.push_back(f.height);
      broad += f.lma >= 65 && f.lma < 160;
      needle += f.lma >= 160;
      int b = 0;
      while (b + 1 < bands && !p.leaf[b])
        ++b;
      clearance.push_back(levels[std::min(b, f.top_band)]);
    }
    if (f.height < 1.2 && w.cells[i].visits >= 85) {
      basal_mass += Q(leaves) * p.g.basal;
      basal_weight += leaves;
    }
    if (w.cells[i].rain < 150 && !overhead) {
      dry_trait += Q(leaves) * p.g.lma;
      dry_leaves += leaves;
    }
    if (ground < 0.18 && overhead && f.height < 2) {
      shade_trait += Q(leaves) * p.g.lma;
      shade_leaves += leaves;
    }
  }
  for (int i = 0; i < int(w.cells.size()); ++i) {
    bool overhead = false;
    for (int j = w.offsets[i]; j < w.offsets[i + 1]; ++j) {
      const auto &f = w.shapes[w.edges[j].seat];
      overhead |= f.height >= 5 && f.area[5] + f.area[6] > 0;
    }
    if (overhead) {
      int low_area = 0;
      for (int j = w.offsets[i]; j < w.offsets[i + 1]; ++j) {
        const auto &edge = w.edges[j];
        for (int b = 0; b < bands; ++b)
          if (std::min(b, w.shapes[edge.seat].top_band) <= 2)
            low_area += claim_area(w, edge, b);
      }
      clear_projected += low_area < 512;
      ++covered;
      int low = 0;
      for (int k = 0; k < slots; ++k) {
        const auto &p = w.plants[i * slots + k];
        low += p.leaf[0] + p.leaf[1] + p.leaf[2];
      }
      clear += low < 60;
    }
  }
  for (std::size_t a = 0; a < tall_positions.size(); ++a) {
    double near = 1e10;
    for (std::size_t b = 0; b < tall_positions.size(); ++b)
      if (a != b) {
        const int i = tall_positions[a], j = tall_positions[b];
        near = std::min(near, std::hypot(i % w.width - j % w.width,
                                         i / w.width - j / w.width));
      }
    if (near < 1e10)
      nn.push_back(near);
  }
  auto ratio = [](Q a, Q b) { return b ? double(a) / b : -1.; };
  std::cout << w.seed << ',' << labels[mode] << ',' << live << ',' << desc
            << ',' << open << ',' << fern << ',' << shrub << ','
            << tall_positions.size() << ',' << broad << ',' << needle << ','
            << median(heights) << ',' << median(nn) << ',' << median(clearance)
            << ',' << covered << ',' << clear << ',' << ripe << ','
            << r.counts.fruits << ',' << r.counts.births << ','
            << r.counts.animal_births << ',' << r.counts.fruit_births << ','
            << r.counts.dry_births << ','
            << ratio(basal_mass, 255 * basal_weight) << ','
            << ratio(dry_trait, 255 * dry_leaves) << ','
            << ratio(shade_trait, 255 * shade_leaves) << ',' << r.counts.grazed
            << ',' << clear_projected << ',' << expressed_ferns << ','
            << digest(w) << '\n';
}
void bench(int width) {
  auto one = run(width, 1729, full, 8, 1, true);
  auto four = run(width, 1729, full, 8, 4, true);
  require(one.trace == four.trace, "worker divergence");
  std::cout << "bench " << width << "x" << width
            << " workers=1/4 ms_per_round=" << one.ms << '/' << four.ms
            << " peak_round_ms=" << one.max_ms << '/' << four.max_ms
            << " ms_per_tick_at_cadence30=" << one.ms / 30 << '/'
            << four.ms / 30 << " parity_epochs=" << one.trace.size()
            << " digest=" << one.trace.back() << " C,N,W,E_residual=0,0,0,0\n";
}
// Relax every trait, cohort placement and crown footprint at a fixed 120-lot
// opening capital. H <= incident * leaf area gives an upper bound even if an
// adversary could intercept every quantum along every path at full irradiance.
void allocation_attack() {
  auto paid = [](int leaf, int roots, int wood, int lma, int sky, int supply) {
    Plant p{};
    p.id = 1;
    p.leaf[0] = leaf;
    p.roots = roots;
    p.wood = wood;
    p.g.lma = std::uint8_t(((lma - 40) * 255 + 199) / 200);
    const auto f = shape(p, full);
    const int destinations = f.disk ? 5 : 1; // A <= 120/40 m² bounds radius <1m
    int hits = 0;
    for (int i = 0; i < destinations; ++i) {
      const int a = f.area[0] / destinations + (i < f.area[0] % destinations);
      hits += sky * a / (1024 + a);
    }
    return std::min({hits / 5, 2 * leaf, 5 * roots, supply / water_cost(lma)});
  };
  const int dry = paid(106, 14, 0, 240, 2200, 140);
  const int shade = paid(103, 16, 1, 40, 250, 5000);
  require(dry == 70 && shade == 80, "capital witnesses");
  int lower = 0, upper = 0, best_lma = 0, best_leaf = 0, best_root = 0;
  // Normalize both yields to a common denominator of 560.
  for (int lma = 40; lma <= 240; ++lma) {
    for (int roots = 0; roots <= 120; ++roots) {
      const int available = 120 - roots;
      const int shade_upper = std::min(5 * roots, 50 * available / lma);
      upper = std::max(upper,
                       std::min(8 * (140 / water_cost(lma)), 7 * shade_upper));
      for (int leaf = 0; leaf <= available; ++leaf) {
        const int wood = available - leaf;
        const int a = paid(leaf, roots, wood, lma, 2200, 140);
        const int b = paid(leaf, roots, wood, lma, 250, 5000);
        const int witness = std::min(8 * a, 7 * b);
        if (witness > lower) {
          lower = witness;
          best_lma = lma;
          best_leaf = leaf;
          best_root = roots;
        }
      }
    }
  }
  require(lower <= upper && upper < 560, "capital generalist bound");
  std::cout << "allocation_attack capital=120 witness_reference=70,80 "
               "maximin_interval="
            << lower << "/560.." << upper
            << "/560 witness_LMA_leaf_root_wood=" << best_lma << ','
            << best_leaf << ',' << best_root << ','
            << 120 - best_leaf - best_root << '\n';
}
void reproductive_attack() {
  // Equal paid openings with independent age, reward and seed-bank controls.
  for (int age : {0, 20})
    for (int pulp : {0, 215}) {
      auto w = initialize(4, 43);
      std::fill(w.plants.begin(), w.plants.end(), Plant{});
      auto &p = w.plants[0];
      p = seedling(1, 1, Genome{}, 0);
      p.age = age;
      p.g.pulp = pulp;
      p.roots = 100;
      p.leaf[0] = 150;
      p.reserve = 180;
      w.cells[0].visits = 0;
      Counters counts{};
      auto opening = inventory(w);
      illuminate(w, full, 0, 1);
      local_step(w, 0, full, counts);
      require(inventory(w) == opening, "package inventory");
      require(p.flesh == (age && pulp ? 8 : 0), "premature or unfunded flesh");
      require((p.embryo + w.packets[0].lots) == (age ? 32 : 0),
              "embryo ownership");
    }
  auto w = initialize(4, 71);
  std::fill(w.plants.begin(), w.plants.end(), Plant{});
  for (int s = 0; s < 3; ++s)
    w.packets[s] = {Key(51 + s), Key(s + 1), Genome{}, 0, 32, 1, 0, true, true};
  Counters counts{};
  auto opening = inventory(w);
  settle(w, counts);
  settle(w, counts);
  require(counts.births == 2 && w.cells[0].litter == 32 &&
              inventory(w) == opening,
          "replayed or colliding packet");
}
// Exact enumeration in the frozen one-step assay. All 256 LMA alleles are
// available to the adversary. Endpoints are feasible single-plant witnesses.
void attack() {
  auto yield = [](int lma, int sky, int root_water) {
    const int optical_area = 1024 * 100 / lma;
    const int photons = sky * optical_area / (1024 + optical_area);
    return std::min({photons / 5, 200, root_water / water_cost(lma)});
  };
  const int dry_best = yield(240, 2200, 140), shade_best = yield(40, 250, 5000);
  int best = -1, num = 0, den = 1;
  for (int allele = 0; allele < 256; ++allele) {
    Genome g{};
    g.lma = allele;
    const int lma = effective_lma(g, full);
    const int dry = yield(lma, 2200, 140), shade = yield(lma, 250, 5000);
    require(dry <= dry_best && shade <= shade_best, "specialist bound");
    const bool dry_limits = dry * shade_best < shade * dry_best;
    const int a = dry_limits ? dry : shade,
              b = dry_limits ? dry_best : shade_best;
    if (a * den > num * b) {
      num = a;
      den = b;
      best = lma;
    }
  }
  require(num < den, "generalist matches both endpoints");
  Plant p = seedling(1, 1, Genome{}, 0);
  p.g.lma = 255;
  for (int leaf : {1, 100, 100000}) {
    p.leaf[0] = leaf;
    auto f = shape(p, full);
    require(f.height < 0.481 && !f.stems && f.disk == 0, "unsupported tree");
    auto m = express(p, f, 1);
    require(!m.ripe_count && !m.base_radius, "free fruit/wood");
  }
  Cell c{};
  int n = 1, carry = 0, steps = 0;
  while (n && steps < 103) {
    pay_turnover(n, carry, 10, c);
    ++steps;
  }
  require(!n && c.litter == 1, "last leaf froze");
  p.wood = 20000;
  p.leaf[0] = 0;
  p.leaf[5] = 1300;
  p.flesh = 8;
  p.embryo = 32;
  auto f = shape(p, full);
  auto m = express(p, f, 0.4);
  require(m.ripe_count == 1 && m.fruit_radius > 0 &&
              m.base_radius > m.tip_radius &&
              m.browse_floor == levels[std::min(5, f.top_band)] &&
              std::abs(m.leaf_area - 1300.0 / f.lma) < 1e-5,
          "morphology projection");
  // Same biomass and no neighbours. Moving an occupied crown across a closed
  // boundary must redistribute exactly its paid area and the receiver sky.
  auto w = initialize(12, 17);
  std::fill(w.plants.begin(), w.plants.end(), Plant{});
  for (int s : {0, 1, 26}) {
    w.plants[s] = p;
    w.plants[s].id = s + 1;
  }
  illuminate(w, full, 2200, 4);
  Q all = std::accumulate(w.ground_light.begin(), w.ground_light.end(), Q{});
  for (const auto &credits : w.photons)
    all += sum(credits);
  require(all == 2200 * 144, "corner photon leak");
  for (int s : {0, 1, 26}) {
    Layers spatial{};
    for (const auto &e : w.edges)
      if (e.seat == s)
        for (int b = 0; b < bands; ++b)
          spatial[b] += claim_area(w, e, b);
    require(spatial == w.shapes[s].area, "corner area leak");
  }
  std::cout << "attack maximin=" << num << '/' << den << " witness_LMA=" << best
            << " dry_best=" << dry_best << " shade_best=" << shade_best
            << " zero_wood_h_lt=0.481 last_leaf_rounds=" << steps
            << " corner_conservation=pass POD_bytes="
            << sizeof(PlantMorphologyV3) << '\n';
}
int main_impl(int argc, char **argv) {
  const std::string_view arg = argc > 1 ? argv[1] : "all";
  require(argc <= 2 &&
              (arg == "all" || arg == "--calibrate" || arg == "--bench"),
          "unexpected argument");
  attack();
  allocation_attack();
  reproductive_attack();
  if (arg == "--bench") {
    bench(160);
    bench(256);
    return 0;
  }
  std::cout << "seed,mode,live,descendants,meadow,fern,shrub,tall,broad,needle,"
               "height_m,nn_m,floor_m,overhead,clear_floor,ripe,fruit_built,"
               "births,carried_births,fruit_births,dry_births,basal_grazed,dry_"
               "locus,shade_locus,grazed_lots,clear_projected,expressed_ferns,"
               "digest\n";
  for (Key seed : {31001, 74021, 74027, 74039, 74047, 74059, 74071}) {
    if (arg == "--calibrate" && seed != 31001)
      break;
    for (Mode mode : {full, flat_lma, local, ungrazed, no_transport}) {
      auto r = run(28, seed, mode, 168, 1);
      metrics(r, mode);
    }
  }
  if (arg == "all") {
    auto single = run(28, 31001, full, 168, 1, false, true);
    auto parallel = run(28, 31001, full, 168, 4, false, true);
    require(single.trace == parallel.trace, "succession parity");
    std::cout << "succession_trace_epochs=168 digest=" << single.trace.back()
              << " C,N,W,E_residual=0,0,0,0\n";
    bench(160);
    bench(256);
  }
  return 0;
}
} // namespace
int main(int argc, char **argv) {
  try {
    return main_impl(argc, argv);
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
