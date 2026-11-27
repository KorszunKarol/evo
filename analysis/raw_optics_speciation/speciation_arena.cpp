// Reuse the original six-port physics verbatim. The standalone foundation has
// no library header.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wreturn-type"
#define main raw_optics_reference_main
#include "../raw_optics/optics_arena.cpp"
#undef main
#pragma GCC diagnostic pop
#include <limits>
#include <numeric>
#include <string>
#include <vector>

namespace research {
using std::array;
using std::vector;
constexpr int patches = 8;
using Diploid = array<double, 2>;
double avg(const Diploid &x) { return (x[0] + x[1]) * .5; }

template <class T> void shuffle(vector<T> &v, Random &rng) {
  for (int i = int(v.size()) - 1; i > 0; --i)
    std::swap(v[i], v[rng.index(i + 1)]);
}
int move(int x, double chance, Random &rng) {
  if (rng.unit() >= chance)
    return x;
  return (x + (rng.index(2) ? 1 : patches - 1)) % patches;
}
double fraction(double a, double b) {
  return b ? a / b : std::numeric_limits<double>::quiet_NaN();
}
double allele(const Diploid &parent, Random &rng, double step) {
  double v = parent[rng.index(2)];
  if (rng.unit() < .10)
    v = clip(v + step * rng.triangular());
  return v;
}
Diploid inherit(const Diploid &a, const Diploid &b, Random &rng, double step) {
  return {allele(a, rng, step), allele(b, rng, step)};
}
struct MateChoiceOpticsV1 {
  int tolerance;
  bool accepts(double green_probability, Random &rng) const {
    int mismatches = 0;
    for (int i = 0; i < 4; ++i)
      mismatches += rng.unit() < green_probability;
    return mismatches <= tolerance;
  }
};
double green_rate(double target, double rim) {
  return green_packet * channel(target, target, rim, 1., green_scale);
}
struct Individual {
  array<Diploid, 2> pigment{};
  Diploid tolerance{};
  array<uint32_t, 2> known{};
  array<uint32_t, 2>
      marker{}; // neutral, 32 freely assorting loci in each gamete
  int patch = 0, energy = 20;
  int origin = 0; // telemetry only: pure low (1), pure high (2), F1 (3), BC
                  // (4), other (0)
  bool bred = false;
  double green() const {
    return .10 + .34 * (avg(pigment[0]) + avg(pigment[1]));
  }
  MateChoiceOpticsV1 choice() const {
    return {int(std::lround(4 * avg(tolerance)))};
  }
};
int morph(const Individual &a) {
  return a.green() < .34 ? 1 : (a.green() > .54 ? 2 : 0);
}
uint32_t transmit(const array<uint32_t, 2> &pair, uint32_t mask) {
  return (pair[0] & mask) | (pair[1] & ~mask);
}
int genealogy(int a, int b) {
  if (a > b)
    std::swap(a, b);
  if ((a == 1 || a == 2) && a == b)
    return a;
  if (a == 1 && b == 2)
    return 3;
  if ((a == 1 || a == 2) && b == 3)
    return 4;
  return 0;
}
enum class Mating { optical, equal, flat };
struct SpecStats {
  int births = 0, direct = 0, f1 = 0, bc = 0, breeders = 0, eligible = 0,
      mixed_opps = 0;
  int marker_breeders = 0, known_copies = 0;
  double foreign = 0;
};
struct SpecWorld {
  vector<Individual> pop;
  int soil = 1000000, total = soil;
  Mating mode;
  Random rng;
  SpecWorld(int seed, Mating m) : mode(m), rng{U64(seed)} {
    for (int i = 0; i < 400; ++i) {
      Individual p;
      for (auto &locus : p.pigment)
        for (double &g : locus)
          g = .5 + .38 * rng.triangular();
      for (double &t : p.tolerance)
        t = .24 + .06 * rng.triangular();
      p.patch = rng.index(patches);
      pop.push_back(p);
      soil -= p.energy;
    }
    audit();
  }
  void audit() const {
    int sum = soil;
    for (auto &p : pop) {
      require(p.energy >= 20, "body ledger");
      sum += p.energy;
    }
    require(sum == total && soil >= 0, "speciation energy");
  }
  void round(SpecStats &s, bool measure_marker) {
    shuffle(pop, rng);
    array<int, patches> food;
    food.fill(1290);
    array<vector<int>, patches> court, foragers;
    for (int i = 0; i < int(pop.size()); ++i) {
      auto &a = pop[i];
      const double bg = mode == Mating::flat ? .44 : (a.patch % 2 ? .70 : .18);
      // Green-channel strike from an optical hazard, followed by access to
      // local food.
      const double strike = .88 * green_packet *
                            channel(a.green(), a.green(), bg, .66, green_scale);
      if (rng.unit() < strike || rng.unit() < strike)
        continue;
      foragers[a.patch].push_back(i);
    }
    for (int patch = 0; patch < patches; ++patch) {
      auto &group = foragers[patch];
      for (int i : group) {
        const int intake = std::min(210, food[patch] / int(group.size()));
        soil -= intake;
        pop[i].energy += intake;
        court[move(patch, .22, rng)].push_back(i);
      }
    }
    vector<Individual> next;
    for (auto &group : court) {
      for (int bout = 0; bout < 16; ++bout) {
        array<int, 3> waiting;
        waiting.fill(-1);
        shuffle(group, rng);
        for (int i : group) {
          auto &a = pop[i];
          if (a.energy < 31)
            continue;
          --a.energy;
          ++soil;
          int &slot = waiting[rng.index(3)];
          if (slot < 0) {
            slot = i;
            continue;
          }
          auto &b = pop[slot];
          slot = -1;
          ++s.eligible;
          const bool crossed = morph(a) * morph(b) == 2;
          s.mixed_opps += crossed;
          const double mismatch =
              mode == Mating::equal ? 0. : green_rate(a.green(), b.green());
          const bool yes_a = a.choice().accepts(mismatch, rng);
          const bool yes_b = b.choice().accepts(mismatch, rng);
          if (!(yes_a && yes_b))
            continue;
          const int young =
              std::min({4, (a.energy - 20) / 10, (b.energy - 20) / 10});
          for (auto p : {&a, &b}) {
            if (!p->bred) {
              ++s.breeders;
              s.f1 += p->origin == 3;
              s.bc += p->origin == 4;
              if (measure_marker && morph(*p)) {
                int hi =
                    std::popcount(p->marker[0]) + std::popcount(p->marker[1]);
                int known =
                    std::popcount(p->known[0]) + std::popcount(p->known[1]);
                s.foreign += morph(*p) == 1 ? hi : known - hi;
                s.known_copies += known;
                ++s.marker_breeders;
              }
              p->bred = true;
            }
            p->energy -= 10 * young;
          }
          s.births += young;
          s.direct += young * crossed;
          for (int j = 0; j < young; ++j) {
            Individual c;
            for (int l = 0; l < 2; ++l)
              c.pigment[l] = inherit(a.pigment[l], b.pigment[l], rng, .32);
            c.tolerance = inherit(a.tolerance, b.tolerance, rng, .12);
            c.patch = move(rng.index(2) ? a.patch : b.patch, .10, rng);
            const uint32_t ma = uint32_t(rng.bits()), mb = uint32_t(rng.bits());
            c.marker = {transmit(a.marker, ma), transmit(b.marker, mb)};
            c.known = {transmit(a.known, ma), transmit(b.known, mb)};
            c.origin = genealogy(a.origin, b.origin);
            next.push_back(c);
          }
        }
      }
    }
    for (auto &a : pop)
      soil += a.energy;
    pop = std::move(next);
    audit();
  }
};
double cdf4(int k, double p) {
  constexpr int c[5] = {1, 4, 6, 4, 1};
  double total = 0;
  for (int i = 0; i <= k; ++i)
    total += c[i] * std::pow(p, i) * std::pow(1 - p, 4 - i);
  return total;
}
void speciation(int seed, Mating mode) {
  SpecWorld w(seed, mode);
  int founder_extremes = 0;
  for (auto &a : w.pop)
    founder_extremes += morph(a) != 0;
  SpecStats late, pulse;
  double census = 0, lo = 0, hi = 0, home = 0;
  int in_range = 0, min_n = 400, max_n = 400;
  for (int gen = 0; gen < 108; ++gen) {
    min_n = std::min(min_n, int(w.pop.size()));
    max_n = std::max(max_n, int(w.pop.size()));
    if (gen == 100)
      for (auto &a : w.pop) {
        a.origin = morph(a);
        a.known.fill(a.origin ? ~0u : 0u);
        a.marker.fill(a.origin == 2 ? ~0u : 0u);
      }
    if (gen >= 80) {
      census += w.pop.size();
      in_range += w.pop.size() >= 300 && w.pop.size() <= 500;
      for (auto &a : w.pop) {
        lo += morph(a) == 1;
        hi += morph(a) == 2;
        home +=
            (a.patch % 2 && morph(a) == 2) || (!(a.patch % 2) && morph(a) == 1);
      }
    }
    SpecStats scratch;
    auto &stat = gen >= 100 ? pulse : (gen >= 80 ? late : scratch);
    w.round(stat, gen == 107);
  }
  // All unordered same/cross pairs of extreme endpoint animals in a standard
  // physical garden.
  double accept[2]{}, pairs[2]{}, restored[2]{};
  for (size_t i = 0; i < w.pop.size(); ++i)
    for (size_t j = 0; j < i; ++j) {
      const auto &a = w.pop[i];
      const auto &b = w.pop[j];
      if (!morph(a) || !morph(b))
        continue;
      const double g =
          mode == Mating::equal ? 0 : green_rate(a.green(), b.green());
      int k = morph(a) != morph(b);
      accept[k] +=
          cdf4(a.choice().tolerance, g) * cdf4(b.choice().tolerance, g);
      const double raw = green_rate(a.green(), b.green());
      restored[k] +=
          cdf4(a.choice().tolerance, raw) * cdf4(b.choice().tolerance, raw);
      ++pairs[k];
    }
  // Remove all but 64 random residents of one extreme, no further
  // introductions.
  int recovery[2]{};
  if (mode == Mating::optical)
    for (int side = 1; side <= 2; ++side) {
      auto isolate = w;
      shuffle(isolate.pop, isolate.rng);
      vector<Individual> retained;
      for (auto &a : isolate.pop) {
        if (morph(a) == side && retained.size() < 64)
          retained.push_back(a);
        else
          isolate.soil += a.energy;
      }
      const bool enough = retained.size() == 64;
      isolate.pop = std::move(retained);
      isolate.audit();
      for (int g = 0; g < 12; ++g) {
        SpecStats ignored;
        isolate.round(ignored, false);
      }
      if (enough)
        for (auto &a : isolate.pop)
          recovery[side - 1] += morph(a) == side;
    }
  if (!w.pop.empty()) {
    auto lone = w;
    while (lone.pop.size() > 1) {
      lone.soil += lone.pop.back().energy;
      lone.pop.pop_back();
    }
    SpecStats ignored;
    lone.round(ignored, false);
    require(lone.pop.empty(), "single animal found mate");
  }
  std::cout << "S " << seed << ' ' << int(mode) << ' ' << founder_extremes
            << ' ' << census / 28 << ' ' << fraction(lo, census) << ' '
            << fraction(hi, census) << ' ' << fraction(home, census) << ' '
            << fraction(late.mixed_opps, late.eligible) << ' '
            << fraction(late.direct, late.births) << ' '
            << fraction(accept[0], pairs[0]) << ' '
            << fraction(accept[1], pairs[1]) << ' '
            << fraction(pulse.foreign, pulse.known_copies) << ' ' << pulse.f1
            << ' ' << pulse.bc << ' ' << pulse.breeders << ' ' << recovery[0]
            << ' ' << recovery[1] << ' ' << w.pop.size() << ' ' << in_range
            << ' ' << pulse.marker_breeders << ' '
            << fraction(pulse.known_copies, 64 * pulse.marker_breeders) << ' '
            << fraction(restored[0], pairs[0]) << ' '
            << fraction(restored[1], pairs[1]) << ' ' << int(pairs[0]) << ' '
            << int(pairs[1]) << ' ' << min_n << ' ' << max_n << '\n';
}
} // namespace research

namespace research {
enum class Warning {
  learn,
  reset,
  lethal,
  glance,
  turnover,
  visit_reset,
  no_gland
};
constexpr int columns = 12, rows = 16, sheet = columns * rows, land = 2 * sheet;
bool has_substrate(int site) { return site < sheet; }
int near(int cell, int radius, Random &rng) {
  int x =
      (cell % columns + rng.index(2 * radius + 1) - radius + columns) % columns;
  int y = (cell % sheet / columns + rng.index(2 * radius + 1) - radius + rows) %
          rows;
  return cell / sheet * sheet + y * columns + x;
}
struct Prey {
  int energy = 0, gland = 0, age = 0;
  array<bool, 2> opaque_film{}; // dominant opaque film, unlinked quantitative
                                // deposition below
  Diploid deposit{};
  double coating() const {
    return (opaque_film[0] || opaque_film[1])
               ? 1.
               : std::max(deposit[0], deposit[1]);
  }
  bool sign() const { return coating() >= .75; }
};
struct ContactOutcomeMemoryV1 {
  // Two optical features (R/G). Last net oral outcome for each active feature.
  array<int, 2> value{}, expires{};
  int drive(int mask, int tick) const {
    int sum = 0;
    for (int i = 0; i < 2; ++i)
      if ((mask & (1 << i)) && tick < expires[i])
        sum += value[i];
    return sum;
  }
  void bite(int mask, int net, int tick) {
    for (int i = 0; i < 2; ++i)
      if (mask & (1 << i)) {
        value[i] = net;
        expires[i] = tick + 64;
      }
  }
};
struct Hunter {
  int site, energy, age;
  ContactOutcomeMemoryV1 mem{};
};
Footprint warning_image(double coating, bool upper) {
  const RGB bg{.44, .18, .12};
  const double r = upper ? .40 : .48;
  const RGB surface{r, .18 + .28 * coating, .88 - r};
  return {surface, surface, bg, bg, 1, 1};
}
struct WarningStats {
  int visited[2][2]{}, killed[2][2]{}, hunter_births = 0;
};
struct WarningWorld {
  array<Prey, land> prey{};
  vector<Hunter> hunters;
  int soil = 1000000, total = soil;
  Random rng;
  Warning mode;
  int upper_access =
      -1; // optional aperture treatment in the frequency challenges
  array<int, land> order{};
  WarningWorld(int seed, Warning m, int founders = 8)
      : rng{U64(seed)}, mode(m) {
    vector<int> sites(land);
    std::iota(sites.begin(), sites.end(), 0);
    shuffle(sites, rng);
    for (int i = 0; i < 350; ++i) {
      auto &a = prey[sites[i]];
      a.energy = 22;
      a.age = rng.index(16);
      a.gland = (mode != Warning::no_gland && has_substrate(sites[i])) ? 2 : 0;
      soil -= a.energy + a.gland;
    }
    int mutants = 0;
    for (int i : sites)
      if (prey[i].energy && has_substrate(i) && mutants < founders) {
        prey[i].opaque_film[0] = true;
        ++mutants;
      }
    for (int i = 0; i < 32; ++i) {
      hunters.push_back({rng.index(land), 42, rng.index(24)});
      soil -= 42;
    }
    std::iota(order.begin(), order.end(), 0);
    audit();
  }
  void audit() const {
    int sum = soil;
    for (auto &a : prey) {
      require(a.energy >= 0 && a.gland >= 0, "negative tissue");
      sum += a.energy + a.gland;
    }
    for (auto &p : hunters) {
      require(p.energy > 0, "dead hunter");
      sum += p.energy;
    }
    require(sum == total && soil >= 0, "warning energy");
  }
  void hunt(Hunter &h, int site, int round, WarningStats &s) {
    auto &a = prey[site];
    if (!a.energy)
      return;
    const bool sign = a.sign(), defended = a.gland > 0;
    if (mode == Warning::visit_reset)
      h.mem = {};
    ++s.visited[defended][sign];
    // Solid material, red contrast symmetric about the visible rim. Green
    // contrast comes from the dominant coating. Blue-only observers resolve the
    // two substrates.
    const auto optic =
        rates(warning_image(a.coating(), has_substrate(site)), {1});
    for (int frame = 0;
         frame < (mode == Warning::glance ? 1 : 7) && h.energy >= 9; ++frame) {
      const bool r = rng.unit() < optic.r, g = rng.unit() < optic.g;
      const int mask = int(r) + 2 * int(g);
      const int tick = round * 7 + frame;
      if (mode == Warning::reset)
        h.mem = {};
      if (h.mem.drive(mask, tick) < 0)
        continue;
      if (!mask && rng.unit() >= .26)
        continue; // unsighted physical touch
      const bool dose = a.gland > 0;
      int net;
      bool dead;
      if (dose) {
        --a.gland;
        ++soil;
        net = -8;
        h.energy += net;
        soil -= net;
        const double injury = rng.unit();
        dead = injury < .04 || mode == Warning::lethal;
      } else {
        net = std::min(6, a.energy);
        a.energy -= net;
        h.energy += net;
        dead = true;
      }
      h.mem.bite(mask, net, tick);
      if (dead) {
        soil += a.energy + a.gland;
        a = {};
        ++s.killed[defended][sign];
        break;
      }
    }
  }
  void round(int t, WarningStats &s) {
    for (int i : order) {
      auto &a = prey[i];
      if (!a.energy)
        continue;
      if (++a.age > 44) {
        soil += a.energy + a.gland;
        a = {};
        continue;
      }
      --a.energy;
      ++soil;
      const int food = std::min(8, 42 - a.energy);
      a.energy += food;
      soil -= food;
      if (mode != Warning::no_gland && has_substrate(i) && a.gland < 2) {
        ++a.gland;
        --a.energy;
      }
    }
    shuffle(hunters, rng);
    // Patch carrion replenishes from the mineral/energy pool. Early arrivals
    // take it.
    array<int, 16> carrion;
    carrion.fill(16);
    for (auto &h : hunters) {
      h.site = near(h.site, 2, rng);
      if (upper_access >= 0)
        h.site = h.site % sheet + (rng.index(100) < upper_access ? 0 : sheet);
      else if (rng.index(2))
        h.site = (h.site + sheet) % land;
      int &f =
          carrion[(h.site % sheet / columns / 4) * 4 + (h.site % columns / 3)];
      const int eaten = std::min(12, f);
      f -= eaten;
      soil -= eaten;
      h.energy += eaten;
      const int upkeep = std::min(4, h.energy);
      h.energy -= upkeep;
      soil += upkeep;
      hunt(h, near(h.site, 1, rng), t, s);
      ++h.age;
    }
    vector<Hunter> next;
    for (auto &h : hunters) {
      if (h.age >= (mode == Warning::turnover ? 9 : 32) || h.energy < 9) {
        soil += h.energy;
        continue;
      }
      if (h.energy >= 84) {
        h.energy -= 42;
        next.push_back({near(h.site, 1, rng), 42, 0});
        ++s.hunter_births;
      }
      next.push_back(h);
    }
    hunters = std::move(next);
    // Herbivores are sedentary broadcast hermaphrodites. Two local gametes
    // fund one nearby vacant feeding surface. No retries for an empty mate
    // site.
    for (int i = land - 1; i > 0; --i)
      std::swap(order[i], order[rng.index(i + 1)]);
    for (int i : order) {
      auto &a = prey[i];
      if (a.energy < 22 || a.age < 2)
        continue;
      --a.energy;
      ++soil;
      int j = near(i, 1, rng);
      if (i == j || prey[j].energy < 21 || prey[j].age < 2)
        continue;
      auto &b = prey[j];
      int k = near(i, 2, rng);
      if (prey[k].energy)
        continue;
      a.energy -= 10;
      b.energy -= 10;
      auto &c = prey[k];
      c.energy = 20;
      int l = 0;
      for (const auto *parent : {&a, &b}) {
        const int model_copy = rng.index(2), mimic_copy = rng.index(2);
        c.opaque_film[l] = parent->opaque_film[model_copy];
        c.deposit[l] = parent->deposit[mimic_copy];
        if (t >= 72 && rng.unit() < .20)
          c.deposit[l] = clip(c.deposit[l] + .40 * rng.triangular());
        ++l;
      }
    }
    audit();
  }
};
void warning(int seed, Warning mode) {
  WarningWorld w(seed, mode);
  double late_n = 0, late_h = 0, bright[2]{}, n[2]{}, coat_sum = 0, exact = 0,
         tv = 0, event_gap = 0;
  int first = 0, final_model = 0, final_edible = 0, final_mimics = 0,
      in_range = 0, min_n = land, max_n = 0;
  WarningStats all, late;
  for (int t = 0; t < 620; ++t) {
    if (t == 72) {
      for (int i : w.order)
        first += w.prey[i].energy && w.prey[i].sign() && has_substrate(i);
    }
    w.round(t, t >= 520 ? late : all);
    int animals = int(w.hunters.size());
    for (int i : w.order)
      if (w.prey[i].energy) {
        ++animals;
        if (t < 520)
          continue;
        const auto &a = w.prey[i];
        int d = has_substrate(i);
        ++n[d];
        bright[d] += a.sign();
        if (!d) {
          require(!(a.opaque_film[0] || a.opaque_film[1]),
                  "model allele crossed physical ledge");
          const double z = a.coating();
          coat_sum += z;
          exact += z == 1.;
          const double gap = .78 * sq(1 - z);
          event_gap += gap;
          tv += std::lround(255 * z) == 255 ? gap : .78;
        }
      }
    min_n = std::min(min_n, animals);
    max_n = std::max(max_n, animals);
    if (t >= 520) {
      late_n += animals;
      late_h += w.hunters.size();
      in_range += animals >= 300 && animals <= 500;
    }
  }
  for (int i : w.order)
    if (w.prey[i].energy) {
      const auto &a = w.prey[i];
      final_model += has_substrate(i) && (a.opaque_film[0] || a.opaque_film[1]);
      final_edible += !has_substrate(i);
      final_mimics += !has_substrate(i) && a.sign();
    }
  double response[2]{}, model_response[2]{};
  if (mode == Warning::learn)
    for (int high = 0; high < 2; ++high) {
      auto fork = w;
      for (int i = sheet; i < land; ++i)
        if (fork.prey[i].energy)
          fork.prey[i].deposit.fill(high ? 1. : 0.);
      int numer = 0, denom = 0, models = 0, upper = 0;
      for (int j = 620; j < 920; ++j) {
        WarningStats probe;
        fork.round(j, probe);
        if (j >= 870)
          for (int i : fork.order)
            if (fork.prey[i].energy) {
              if (has_substrate(i)) {
                models += fork.prey[i].sign();
                ++upper;
              } else {
                numer += fork.prey[i].sign();
                ++denom;
              }
            }
      }
      response[high] = fraction(numer, denom);
      model_response[high] = fraction(models, upper);
    }
  if (mode == Warning::learn)
    for (int access : {10, 20, 35, 50}) {
      std::cout << "P " << seed << ' ' << access;
      for (int initial : {10, 90}) {
        auto fork = w;
        fork.upper_access = access;
        for (int i = sheet; i < land; ++i)
          if (fork.prey[i].energy)
            fork.prey[i].deposit.fill(fork.rng.index(100) < initial ? 1. : 0.);
        int bright_end = 0, edible_end = 0, upper_end = 0, model_end = 0;
        for (int j = 620; j < 1420; ++j) {
          WarningStats probe;
          fork.round(j, probe);
          if (j >= 1320)
            for (int i : fork.order)
              if (fork.prey[i].energy) {
                if (has_substrate(i)) {
                  ++upper_end;
                  model_end += fork.prey[i].sign();
                } else {
                  ++edible_end;
                  bright_end += fork.prey[i].sign();
                }
              }
        }
        std::cout << ' ' << fraction(bright_end, edible_end) << ' '
                  << fraction(model_end, upper_end) << ' ' << edible_end / 100.;
      }
      std::cout << '\n';
    }
  std::cout << "W " << seed << ' ' << int(mode) << ' ' << first << ' '
            << late_n / 100 << ' ' << late_h / 100 << ' '
            << fraction(bright[1], n[1]) << ' ' << fraction(bright[0], n[0])
            << ' ' << final_model << ' ' << final_mimics << ' ' << final_edible
            << ' ' << late.visited[1][1] << ' ' << late.killed[1][1] << ' '
            << late.visited[1][0] << ' ' << late.killed[1][0] << ' '
            << late.visited[0][1] << ' ' << late.killed[0][1] << ' '
            << late.visited[0][0] << ' ' << late.killed[0][0] << ' '
            << all.hunter_births + late.hunter_births << ' ' << w.hunters.size()
            << ' ' << (n[0] + n[1]) / 100 << ' ' << in_range << ' '
            << fraction(coat_sum, n[0]) << ' ' << fraction(exact, n[0]) << ' '
            << fraction(tv, n[0]) << ' ' << fraction(event_gap, n[0]) << ' '
            << min_n << ' ' << max_n << ' ' << int(n[1]) << ' ' << int(n[0])
            << ' ' << response[0] << ' ' << response[1] << ' '
            << model_response[0] << ' ' << model_response[1] << '\n';
}
void frequency_garden() {
  // Actual bite kernel on a test bench. Replace tissue and top up the predator
  // from the same ledger after each probe, retaining only experience across
  // visits.
  for (int percent : {0, 25, 50, 75, 100}) {
    WarningWorld w(1801, Warning::learn);
    auto &h = w.hunters[0];
    WarningStats training, probe;
    auto present = [&](int doses, int visit, WarningStats &stats) {
      auto &a = w.prey[0];
      w.soil += a.energy + a.gland + h.energy;
      a = {};
      a.energy = 24;
      a.gland = doses;
      a.opaque_film[0] = true;
      h.energy = 42;
      w.soil -= a.energy + a.gland + h.energy;
      w.hunt(h, 0, visit, stats);
    };
    for (int visit = 0; visit < 12000; ++visit) {
      if (visit % 32 == 0)
        h.mem = {};
      const auto saved = h.mem;
      present(2, visit, probe);
      h.mem = saved;
      present(0, visit, probe);
      h.mem = saved;
      present(w.rng.index(100) < percent ? 2 : 0, visit, training);
      w.audit();
    }
    std::cout << "F " << percent << ' '
              << fraction(probe.killed[1][1], probe.visited[1][1]) << ' '
              << fraction(probe.killed[0][1], probe.visited[0][1]) << '\n';
  }
}
void naive_contacts() {
  for (auto mode : {Warning::learn, Warning::reset, Warning::lethal}) {
    WarningWorld w(2003, mode);
    auto &hunter = w.hunters.front();
    WarningStats sample;
    for (int i = 0; i < 40000; ++i) {
      auto &animal = w.prey[0];
      w.soil += animal.energy + animal.gland + hunter.energy;
      animal = {};
      animal.energy = 24;
      animal.gland = 2;
      animal.opaque_film[0] = i % 2;
      hunter.mem = {};
      hunter.energy = 42;
      w.soil -= animal.energy + animal.gland + hunter.energy;
      w.hunt(hunter, 0, i, sample);
      w.audit();
    }
    std::cout << "D " << int(mode);
    for (int signal = 0; signal < 2; ++signal)
      std::cout << ' '
                << 1 - fraction(sample.killed[1][signal],
                                sample.visited[1][signal]);
    std::cout << '\n';
  }
}
void bench() {
  Random rng{7919};
  const auto model = warning_image(1, true), mimic = warning_image(1, false);
  const auto m = rates(model, {1}), e = rates(mimic, {1});
  require(m.r == e.r && m.g == e.g && m.b == e.b, "six-port distribution");
  ContactOutcomeMemoryV1 memory;
  int accepted = 0;
  for (int tick = 0; tick < 3600; ++tick) {
    const double u = rng.unit(), g = rng.unit();
    require(expose(model, {1}, u, g, 0) == expose(mimic, {1}, u, g, 0),
            "metamer");
    const int offset = tick % 100;
    if (offset == 0)
      memory = {};
    if (offset == 1)
      memory.bite(2, -8, tick);
    require(memory.drive(2, tick) == ((offset >= 1 && offset < 65) ? -8 : 0),
            "expiry");
    require(memory.drive(1, tick) == 0, "untrained band");
    const auto before = rng;
    auto reference = before;
    const bool observed =
        MateChoiceOpticsV1{1}.accepts(green_rate(.18, .70), rng);
    int hits = 0;
    for (int j = 0; j < 4; ++j)
      hits += expose({paint(.5, .18), paint(.5, .18), paint(.5, .70),
                      paint(.5, .70), 1, 1},
                     {1}, .5, reference.unit(), 0)
                  .g == 1;
    require(observed == (hits <= 1), "reference courtship");
    accepted += observed;
  }
  std::cout << "B " << accepted << ' '
            << std::abs(rates(model, {0}).b - rates(mimic, {0}).b) << '\n';
  naive_contacts();
  frequency_garden();
  for (auto mode : {Warning::learn, Warning::reset, Warning::lethal}) {
    int survive = 0, doubled = 0, total = 0;
    for (int seed = 1201; seed <= 1248; ++seed) {
      WarningWorld w(seed, mode, 1);
      WarningStats s;
      for (int j = 0; j < 72; ++j)
        w.round(j, s);
      int carriers = 0;
      for (auto &a : w.prey)
        carriers += a.energy && a.sign();
      survive += carriers > 0;
      doubled += carriers >= 2;
      total += carriers;
    }
    std::cout << "R " << int(mode) << ' ' << survive << ' ' << doubled << ' '
              << total << '\n';
  }
}
} // namespace research
int main(int argc, char **argv) {
  using namespace research;
  std::cout << std::setprecision(9);
  if (argc == 2 && std::string_view(argv[1]) == "checks") {
    bench();
    return 0;
  }
  for (int i = 1; i < argc; ++i) {
    int seed = std::stoi(argv[i]);
    for (auto m : {Mating::optical, Mating::equal, Mating::flat})
      speciation(seed, m);
    for (auto m :
         {Warning::learn, Warning::reset, Warning::lethal, Warning::glance,
          Warning::turnover, Warning::visit_reset, Warning::no_gland})
      warning(seed, m);
  }
}
