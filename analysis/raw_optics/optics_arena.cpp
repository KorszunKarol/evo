// Standalone C++20 experiment. All ray values come from visible linear RGB and coverage.
#include <algorithm>
#include <array>
#include <barrier>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>

using U64 = std::uint64_t;
constexpr double clip(double x) {
    return std::clamp(x, 0.0, 1.0);
}
constexpr double sq(double x) {
    return x * x;
}

U64 mix(U64 x) {
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
struct Random {
    U64 state;
    U64 bits() {
        state += 0x9e3779b97f4a7c15ULL;
        return mix(state);
    }
    double unit() { return static_cast<double>(bits() >> 11) * 0x1p-53; }
    double triangular() {
        const double a = unit();
        return a - unit();
    }
    int index(int n) { return static_cast<int>((bits() >> 32) * static_cast<U64>(n) >> 32); }
};

struct RGB {
    double r, g, b;
};
struct Surface {
    RGB a, b;
};
constexpr double dark = .12, span = .64, green_scale = .28, green_packet = .78;
RGB background(double g) {
    return {dark, g, dark};
}
RGB paint(double p, double g) {
    return {dark + span * p, g, dark + span * (1 - p)};
}

struct Footprint {
    RGB first, second, surround, previous;  // two subpixels, local surround, prior registered pixel
    double coverage, bin_width;             // fractional fill, sampled angle / field stop
};
struct Receptor {
    double q;
    bool free_bands = false;
};
struct Rates {
    double r, g, b;
};
double two_taps(double a, double b) {
    return a + (1 - a) * b;
}
double channel(double first, double second, double bg, double coverage, double scale) {
    return two_taps(clip(coverage * std::abs(first - bg) / scale),
                    clip(coverage * std::abs(second - bg) / scale));
}
Rates rates(const Footprint& f, Receptor eye) {
    const double r = channel(f.first.r, f.second.r, f.surround.r, f.coverage, span);
    const double g = channel(f.first.g, f.second.g, f.surround.g, f.coverage, green_scale);
    const double b = channel(f.first.b, f.second.b, f.surround.b, f.coverage, span);
    return {r * (eye.free_bands ? 1 : sq(eye.q)), green_packet * g,
            b * (eye.free_bands ? 1 : sq(1 - eye.q))};
}
struct Ports {
    double r, g, b, pattern, change, extent;
    bool operator==(const Ports&) const = default;
};
Ports expose(const Footprint& f, Receptor eye, double ticket, double green, double extra) {
    const Rates s = rates(f, eye);
    const bool r = ticket < s.r, g = green < s.g;
    const bool b = eye.free_bands ? extra < s.b : ticket >= 1 - s.b;
    const auto apparent = [&](RGB x) {
        const RGB y = f.surround;
        return RGB{y.r + f.coverage * (x.r - y.r), y.g + f.coverage * (x.g - y.g),
                   y.b + f.coverage * (x.b - y.b)};
    };
    const auto projected = [&](RGB x, RGB y) {
        return clip(std::max({r * std::abs(x.r - y.r) / span, g * std::abs(x.g - y.g) / green_scale,
                              b * std::abs(x.b - y.b) / span}));
    };
    const RGB a = apparent(f.first), b_pixel = apparent(f.second);
    const double support = .5 * (projected(a, f.surround) + projected(b_pixel, f.surround));
    const auto digitize = [](double v) {return static_cast<unsigned>(255*clip(v)+.5)/255.;};
    return {double(r), double(g), double(b), digitize(projected(a,b_pixel)),
            digitize(projected(a,f.previous)), digitize(f.bin_width*support)};
}

enum class Mode {
    coupled,
    drift,
    free_eye,
    blind,
    red_eye,
    blue_eye,
    red_back,
    blue_back,
    blind_open,
    random_affinity
};
constexpr std::array names{"coupled",  "drift",    "free_eye",  "blind",      "red_eye",
                           "blue_eye", "red_back", "blue_back", "blind_open", "random_affinity"};
constexpr int width = 48, height = 16, cells = width * height, leaf_cap = 260;
constexpr int initial_grazers = 320, initial_hunters = 64, log_every = 10;
struct Genes {
    double p, g, q;     // pigment allocation, middle-band albedo, retinal allocation
    double turn, bite;  // ligand affinities, tied between sides
    double elevation;   // geometric eye mount in the two-storey habitat
    double pattern;     // stripe contrast, with fixed mean pigment
};
struct Animal {
    int id = 0, reserve = 0, age = 0, lifespan = 0, generation = 0, acted = -1, handling = 0;
    bool hunter = false, armored = false;
    Genes genes{};
    Surface surface{};
};
constexpr int coating_build = 24, retina_build = 18, eye_maintenance = 7, locomotion = 8;
int structure(const Animal& a) {
    const int body = a.hunter ? 538 : (a.armored ? 363 : 318);
    return body + coating_build + retina_build;
}
double habitat(int cell) {
    return cell % width < width / 2 ? .18 : .70;
}
int neighbor(int c, int dir) {
    const int x = c % width, y = c / width;
    switch (dir & 3) {
        case 0:
            return y * width + (x + 1) % width;
        case 1:
            return ((y + 1) % height) * width + x;
        case 2:
            return y * width + (x + width - 1) % width;
        default:
            return ((y + height - 1) % height) * width + x;
    }
}
double mutate(double v, double step, Random& rng) {
    if (rng.unit() < .022) return 1 - v;  // major shift of absorption/filter peak
    const double first = rng.unit(), second = rng.unit(), third = rng.unit();
    return clip(v + step * (first + second + third - 1.5));
}
double green_albedo(double gene) {
    return .10 + .68 * gene;
}
double affinity(double ligand) {
    return std::copysign(std::max(0.0, std::abs(1.35 * ligand) - .52), ligand);
}
Ports pool(const Ports& a, const Ports& b) {
    return {std::max(a.r, b.r),           std::max(a.g, b.g),
            std::max(a.b, b.b),           std::max(a.pattern, b.pattern),
            std::max(a.change, b.change), std::max(a.extent, b.extent)};
}
struct Motor {
    double turn, strike;
};
Motor brain(const Genes& g, const Ports& left, const Ports& right) {
    const auto drive = [](const Ports& v) {
        return std::max({v.r, v.g, v.b}) + .04 * v.pattern + .04 * v.change;
    };
    const double l = drive(left), r = drive(right);
    return {std::clamp(affinity(g.turn) * (l - r), -1.0, 1.0), clip(affinity(g.bite) * (l + r))};
}

struct World {
    std::array<Animal, cells> animals{};
    std::array<int, cells> leaves{}, influx{};
    std::array<RGB, cells> last_high{}, last_low{}, current_low{};
    std::array<Surface, cells> current_high{};
    std::array<int, cells> order{};
    U64 seed;
    Mode mode;
    int tick = 0, next_id = 0, g_birth = 0, h_birth = 0, kills = 0, bites = 0;
    std::int64_t sun = 3000000000LL, heat = 0, initial_total = 0;

    World(U64 s, Mode m) : seed(s), mode(m) {
        Random rng{seed};
        for (int i = 0; i < cells; ++i) {
            order[i] = i;
            influx[i] = rng.unit() < .72 ? 90 : 0;  // productive or bare ground, independent of color
            leaves[i] = influx[i] ? leaf_cap : 0;
            last_low[i] = last_high[i] = background(habitat(i));
        }
        for (int i = cells - 1; i > 0; --i) std::swap(order[i], order[rng.index(i + 1)]);
        for (int k = 0; k < initial_grazers + initial_hunters; ++k) {
            Animal& a = animals[order[k]];
            a.id = ++next_id;
            a.hunter = k >= initial_grazers;
            a.armored = !a.hunter && rng.unit() < .14;
            a.reserve = 180 + rng.index(210);
            a.lifespan = 40 + rng.index(32);
            a.age = rng.index(17);
            a.genes = {rng.unit(),
                       rng.unit(),
                       rng.unit(),
                       1.19 + .16 * rng.unit(),
                       1.24 + .16 * rng.unit(),
                       a.hunter ? .78 : .22,
                       rng.unit()};
            if (mode == Mode::random_affinity) {
                a.genes.turn = 2.5 * ((a.genes.turn - 1.19) / .16) - 1.25;
                a.genes.bite = 2.5 * ((a.genes.bite - 1.24) / .16) - 1.25;
            }
            express(a, rng, true);
        }
        for (int i = 0; i < cells; ++i) {
            current_high[i] = upper_surface(i);
            last_high[i] = current_high[i].a;
            last_low[i] = current_low[i] = floor_color(i);
        }
        initial_total = total();
    }
    void express(Animal& a, Random& rng, bool founder) const {
        const double random_p = rng.unit(), random_g = rng.unit(),
                     random_pattern = rng.unit();  // same draw slots for every treatment
        double p = a.genes.p, g = a.genes.g, pattern = a.genes.pattern;
        if (!a.hunter) {
            if (mode == Mode::drift && !founder) {
                p = random_p;
                g = random_g;
                pattern = random_pattern;
            }
            if (mode == Mode::red_back) p = 1;
            if (mode == Mode::blue_back) p = 0;
        }
        const double delta = pattern * std::min(p, 1 - p);
        a.surface = {paint(p + delta, green_albedo(g)), paint(p - delta, green_albedo(g))};
    }
    Receptor eye(const Animal& a) const {
        double q = a.genes.q;
        if (a.hunter && mode == Mode::red_eye) q = 1;
        if (a.hunter && mode == Mode::blue_eye) q = 0;
        return {q, mode == Mode::free_eye};
    }
    std::int64_t total() const {
        auto sum = sun + heat;
        for (int i = 0; i < cells; ++i) {
            sum += leaves[i];
            if (animals[i].id) sum += animals[i].reserve + structure(animals[i]);
        }
        return sum;
    }
    RGB floor_color(int c) const {
        RGB v = background(habitat(c));
        v.g += green_scale * leaves[c] / leaf_cap;
        return v;
    }
    Surface upper_surface(int c) const {
        const auto bg = background(habitat(c));
        return animals[c].id ? animals[c].surface : Surface{bg, bg};
    }
    Footprint footprint(int c, bool upper) const {
        const auto s = upper ? current_high[c] : Surface{current_low[c], current_low[c]};
        return {s.a, s.b, background(habitat(c)), upper ? last_high[c] : last_low[c], 1, 1};
    }
    void die(Animal& a) {
        heat += a.reserve + structure(a);
        a.id = 0;
    }
    void give_birth(int cell, Random& rng) {
        Animal& a = animals[cell];
        const int space = neighbor(cell, rng.index(4));
        if (animals[space].id) return;  // one physical nest attempt; all bodies share the same space
        Animal child = a;
        child.armored = !child.hunter && (a.armored != (rng.unit() < .012));
        if (a.reserve < structure(child) + 340) return;
        child.reserve = (a.reserve - structure(child)) / 2;
        a.reserve -= structure(child) + child.reserve;
        child.id = ++next_id;
        child.age = 0;
        child.lifespan = 40 + rng.index(32);
        child.handling = 0;
        child.acted = tick;
        ++child.generation;
        auto& g = child.genes;
        g.p = mutate(g.p, .17, rng);
        g.q = mutate(g.q, .17, rng);
        g.g = mutate(g.g, .11, rng);
        g.turn = std::clamp(g.turn + .085 * rng.triangular(), -1.75, 1.75);
        g.bite = std::clamp(g.bite + .085 * rng.triangular(), -1.75, 1.75);
        g.pattern = mutate(g.pattern, .10, rng);
        g.elevation = clip(g.elevation + .055 * rng.triangular());
        express(child, rng, false);
        animals[space] = child;
        a.hunter ? ++h_birth : ++g_birth;
    }
    void act(int cell) {
        Animal& a = animals[cell];
        if (!a.id || a.acted == tick) return;
        a.acted = tick;
        Random rng{mix(seed ^ (U64(tick) << 32) ^ U64(a.id))};
        const int dir = rng.index(4);
        const int l = neighbor(cell, dir), r = neighbor(cell, dir + 2);
        const auto rx = eye(a);
        const double spectral = rng.unit(), green = rng.unit(), extra = rng.unit();
        const bool blind = mode == Mode::blind || mode == Mode::blind_open;
        const auto sense = [&](int c) {
            const auto f = footprint(c, a.genes.elevation >= .5);
            return blind ? Ports{} : expose(f, rx, spectral, green, extra);
        };
        const auto center = sense(neighbor(cell, dir + 1));
        const auto left = sense(l), right = sense(r);
        const auto motor = brain(a.genes, pool(left, center), pool(right, center));
        // Regard dir as the left arm of a randomly oriented body. A symmetric decision goes forward.
        int target = neighbor(cell, dir + 1);
        if (rng.unit() < std::abs(motor.turn)) target = motor.turn > 0 ? l : r;
        const bool contact_bite = mode == Mode::blind_open || rng.unit() < .065 + .925 * motor.strike;
        if (a.hunter) {
            if (a.handling > 0)
                --a.handling;
            else if (contact_bite) {
                Animal& other = animals[target];
                // The jaw can enclose a structure below 540. Armor reduces grip at contact.
                if (other.id && structure(other) < 540 && rng.unit() < (other.armored ? .50 : .92)) {
                    const int meal = other.reserve + structure(other);
                    const int uptake = meal * 70 / 100;
                    a.reserve += uptake;
                    heat += meal - uptake;
                    other.id = 0;
                    a.handling = 2;
                    ++kills;
                }
            }
        } else {
            // A grazing stroke can also touch the local substrate accidentally during blind travel.
            const int harvest = std::min(leaves[target], contact_bite ? 180 : 22);
            leaves[target] -= harvest;
            const int uptake = harvest * 85 / 100;
            a.reserve += uptake;
            heat += harvest - uptake;
            bites += (harvest > 22);
        }
        const int cost = (a.hunter ? 60 : 38) + locomotion + eye_maintenance + (a.armored ? 5 : 0);
        const int paid = std::min(cost, a.reserve);
        a.reserve -= paid;
        heat += paid;
        if (paid < cost || ++a.age >= a.lifespan) {
            die(a);
            return;
        }
        int destination = cell;
        if (!animals[target].id) {
            animals[target] = a;
            a.id = 0;
            destination = target;
        }
        if (animals[destination].reserve >= 690) give_birth(destination, rng);
    }
    void advance() {
        ++tick;
        Random rng{mix(seed + 0x64d91ULL + U64(tick) * 0xba3a9ULL)};
        for (int i = 0; i < cells; ++i) {
            last_high[i] = current_high[i].a;
            last_low[i] = current_low[i];
            const int added = std::min(leaf_cap - leaves[i], influx[i]);
            if (sun < added) throw std::runtime_error("light reservoir exhausted");
            leaves[i] += added;
            sun -= added;
            current_high[i] = upper_surface(i);
            current_low[i] = floor_color(i);
            order[i] = i;
        }
        for (int i = cells - 1; i > 0; --i) std::swap(order[i], order[rng.index(i + 1)]);
        for (int cell : order) act(cell);
        if (total() != initial_total) throw std::runtime_error("nonzero energy residual");
    }
    void report() const;
    U64 digest() const;
};

U64 World::digest() const {
    U64 h = mix(seed);
    auto add = [&](U64 v) { h = mix(h ^ v); };
    auto number = [&](double x) { add(std::bit_cast<U64>(x)); };
    auto color = [&](RGB v) {
        number(v.r);
        number(v.g);
        number(v.b);
    };
    add(tick);
    add(next_id);
    add(sun);
    add(heat);
    add(g_birth);
    add(h_birth);
    add(kills);
    add(bites);
    for (int c = 0; c < cells; ++c) {
        add(leaves[c]);
        add(influx[c]);
        color(current_low[c]);
        color(current_high[c].a);
        color(current_high[c].b);
        const auto& a = animals[c];
        add(a.id);
        if (!a.id) continue;
        add(a.reserve);
        add(a.age);
        add(a.lifespan);
        add(a.generation);
        add(a.acted);
        add(a.handling);
        add(a.hunter);
        add(a.armored);
        const auto& g = a.genes;
        number(g.p);
        number(g.g);
        number(g.q);
        number(g.turn);
        number(g.bite);
        number(g.elevation);
        number(g.pattern);
        color(a.surface.a);
        color(a.surface.b);
    }
    return h;
}

void World::report() const {
    int ng = 0, nh = 0;
    std::array<int, 2> patch_n{};
    std::array<double, 2> err{}, green{}, inherited_error{}, inherited_green{};
    std::array<double, cells> eyes{};
    double p = 0, q = 0, er = 0, eb = 0, joint = 0, qr = 0, qb = 0, pg = 0, hg = 0;
    for (int c = 0; c < cells; ++c) {
        const auto& a = animals[c];
        if (!a.id) continue;
        if (a.hunter) {
            const double v = eye(a).q;
            eyes[nh++] = v;
            q += a.genes.q;
            qr += sq(v);
            qb += sq(1 - v);
            hg += a.generation;
        } else {
            ++ng;
            pg += a.generation;
            p += a.genes.p;
            const int h = c % width >= width / 2;
            const double g = green_albedo(a.genes.g);
            ++patch_n[h];
            inherited_error[h] += std::abs(g - habitat(c));
            inherited_green[h] += g;
            err[h] += std::abs(a.surface.a.g - habitat(c));
            green[h] += a.surface.a.g;
            const double first = (a.surface.a.r - dark) / span, second = (a.surface.b.r - dark) / span;
            const double red = two_taps(first, second), blue = two_taps(1 - first, 1 - second);
            er += red;
            eb += blue;
            joint += red * blue;
        }
    }
    std::sort(eyes.begin(), eyes.begin() + nh);
    const auto mean = [](double v, int n) { return n ? v / n : 0.0; };
    const double lo = nh ? eyes[nh / 10] : 0, hi = nh ? eyes[(nh - 1) * 9 / 10] : 0;
    const double wr = mode == Mode::free_eye ? 1 : mean(qr, nh);
    const double wb = mode == Mode::free_eye ? 1 : mean(qb, nh);
    double silent = 0, gap = 0, transplant = 0;
    for (int c = 0; c < cells; ++c) {
        const auto& a = animals[c];
        if (!a.id || a.hunter) continue;
        const Footprint f{a.surface.a, a.surface.b, background(habitat(c)), a.surface.a, 1, 1};
        const auto s = rates(f, {0, true});
        const auto away_bg = background(habitat((c + width / 2) % width));
        const double away_g = rates({f.first, f.second, away_bg, f.previous, 1, 1}, {0, true}).g;
        const double spectral_miss =
            mode == Mode::free_eye ? (1 - s.r) * (1 - s.b) : 1 - wr * s.r - wb * s.b;
        transplant += (away_g - s.g) * spectral_miss;
        if (mode == Mode::free_eye) {
            silent += (1 - s.g) * (1 - s.r) * (1 - s.b);
        } else {
            silent += (1 - s.g) * (1 - wr * s.r - wb * s.b);
            gap += (1 - s.g) * std::abs((sq(hi) - sq(lo)) * s.r + (sq(1 - hi) - sq(1 - lo)) * s.b);
        }
    }
    std::cout << names[static_cast<int>(mode)] << ',' << seed << ',' << tick << ',' << ng << ',' << nh << ','
              << g_birth << ',' << h_birth << ',' << kills << ',' << bites << ','
              << .5 * (mean(err[0], patch_n[0]) + mean(err[1], patch_n[1])) << ','
              << mean(green[1], patch_n[1]) - mean(green[0], patch_n[0]) << ',' << mean(p, ng) << ','
              << mean(q, nh) << ',' << mean(er, ng) << ',' << mean(eb, ng) << ',' << wr << ',' << wb << ','
              << mean(silent, ng) << ',' << mean(gap, ng) << ',' << mean(pg, ng) << ',' << mean(hg, nh)
              << ',' << mean(transplant, ng) << ',' << mean(joint, ng) << ','
              << .5 * (mean(inherited_error[0], patch_n[0]) + mean(inherited_error[1], patch_n[1])) << ','
              << mean(inherited_green[1], patch_n[1]) - mean(inherited_green[0], patch_n[0]) << ','
              << total() - initial_total << ',' << digest() << '\n';
}

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
void selftest() {
    Random rng{75821};
    auto rgb = [&] { return RGB{rng.unit(), rng.unit(), rng.unit()}; };
    const RGB bg = background(.70);
    const Surface blue{paint(0, .70), paint(0, .70)};
    const Footprint floor{bg, bg, bg, bg, 1, 1}, body{blue.a, blue.b, bg, bg, 1, 1};
    for (int i = 0; i < 4096; ++i) {
        const auto u = rng.unit(), g = rng.unit(), z = rng.unit();
        require(expose(body, {1}, u, g, z) == expose(floor, {1}, u, g, z), "metamer leak");
        require(expose(body, {0}, u, g, z).b == 1, "shifted eye failed");
    }
    for (int i = 0; i < 4096; ++i) {
        const auto u = rng.unit(), g = rng.unit(), z = rng.unit();
        const Receptor eye{rng.unit(), bool(i & 1)};
        std::array<Footprint, 9> f{};
        const int n = 1 + i % 9;
        for (int j = 0; j < n; ++j) f[j] = {rgb(), rgb(), rgb(), rgb(), rng.unit(), rng.unit()};
        auto fields = [&] {
            std::array<Ports, 2> out{};
            for (int j = 0; j < n; ++j) {
                auto v = expose(f[j], eye, u, g, z);
                if (2 * j >= n - 1) out[0] = pool(out[0], v);
                if (2 * j <= n - 1) out[1] = pool(out[1], v);
            }
            return out;
        };
        auto a = fields();
        std::reverse(f.begin(), f.begin() + n);
        auto b = fields();
        require(a[0] == b[1] && a[1] == b[0], "hemifield mirror");
        Genes gene{};
        gene.turn = 1.2;
        gene.bite = 1.3;
        const auto x = brain(gene, a[0], a[1]), y = brain(gene, b[0], b[1]);
        require(x.turn == -y.turn && x.strike == y.strike, "motor mirror");
    }
    std::cout << "4096 exact metamer exposures and 4096 reflected fields and motor outputs passed\n";
}

// End-to-end bounded optical raster: bodies move, the grid is rebuilt, rays are marched and
// history is updated from the visible radiance. Each observer owns all of its temporal state.
void benchmark(int ticks, int workers) {
    constexpr int observers = 500, rays = 32, side = 64, depth = 12;
    if (workers != 1 && workers != 4) throw std::runtime_error("benchmark supports 1 or 4 workers");
    struct Point {
        int x, y;
    };
    std::array<std::array<Point, depth>, rays> offsets{};
    constexpr std::array<Point, 8> octants{
        {{1019, 100}, {980, 297}, {903, 483}, {792, 650}, {650, 792}, {483, 903}, {297, 980}, {100, 1019}}};
    for (int j = 0; j < rays; ++j) {
        auto [x, y] = octants[j % 8];
        for (int k = 0; k < j / 8; ++k) {
            const int old = x;
            x = -y;
            y = old;
        }
        const auto rounded = [](int v) { return v >= 0 ? (v + 512) / 1024 : -((-v + 512) / 1024); };
        for (int k = 0; k < depth; ++k) offsets[j][k] = {rounded((k + 1) * x), rounded((k + 1) * y)};
    }
    std::array<Surface, observers> materials{};
    std::array<Receptor, observers> eyes{};
    std::array<Genes, observers> brain_genes{};
    std::array<Point, observers> positions{};
    std::array<std::array<RGB, rays>, observers> previous{};
    std::array<int, side * side> grid{};
    std::array<U64, observers> sums{};
    Random rng{772991};
    for (int i = 0; i < observers; ++i) {
        const double p = rng.unit(), g = green_albedo(rng.unit()), d = std::min(p, 1 - p) * rng.unit();
        materials[i] = {paint(p + d, g), paint(p - d, g)};
        eyes[i] = {rng.unit()};
        brain_genes[i].turn = 1.25;
        brain_genes[i].bite = 1.3;
    }
    const auto rebuild = [&](int tick) {
        grid.fill(-1);
        for (int i = 0; i < observers; ++i) {
            const int start = (1327 * i + 346) & 4095;
            const int x = ((start % side) + (i % 3 - 1) * (tick / (2 + i % 5))) & (side - 1);
            const int y = ((start / side) + (i % 5 - 2) * (tick / (3 + i % 7))) & (side - 1);
            positions[i] = {x, y};
            int& front = grid[y * side + x];
            if (front < 0) front = i;  // stable tie for equal-depth occupants of a single optical cell
        }
    };
    const auto observe = [&](int tick, int first, int last) {
        for (int i = first; i < last; ++i) {
            Ports left{}, right{};
            const int yaw = (tick / 31 + i) % rays;
            const auto [x, y] = positions[i];
            for (int j = 0; j < rays; ++j) {
                int hit = -1, distance = 0, sample_x = x;
                for (const auto& offset : offsets[(j + yaw) % rays]) {
                    sample_x = (x + offset.x) & (side - 1);
                    hit = grid[((y + offset.y) & (side - 1)) * side + sample_x];
                    ++distance;
                    if (hit >= 0) break;
                }
                const auto bg = background(sample_x < side / 2 ? .18 : .70);
                const auto s = hit >= 0 ? materials[hit] : Surface{bg, bg};
                const double coverage = std::min(1., 2.5 / distance);
                const RGB center{bg.r + coverage * (s.a.r - bg.r), bg.g + coverage * (s.a.g - bg.g),
                                 bg.b + coverage * (s.a.b - bg.b)};
                auto& prior = previous[i][j];
                const Footprint f{s.a, s.b, bg, tick == 0 ? center : prior, coverage, 1. / rays};
                Random noise{mix((U64(tick) << 32) | (U64(i) << 8) | U64(std::min(j, rays - 1 - j)))};
                const double u = noise.unit(), g = noise.unit(), z = noise.unit();
                const auto v = expose(f, eyes[i], u, g, z);
                if (j >= rays / 2)
                    left = pool(left, v);
                else
                    right = pool(right, v);
                prior = center;
            }
            const auto m = brain(brain_genes[i], left, right);
            U64 h = sums[i];
            for (double v :
                 {m.turn, m.strike, left.r, left.g, left.b, left.pattern, left.change, left.extent, right.r,
                  right.g, right.b, right.pattern, right.change, right.extent})
                h = mix(h ^ std::bit_cast<U64>(v));
            sums[i] = h;
        }
    };
    const auto begin = std::chrono::steady_clock::now();
    if (workers == 1) {
        for (int t = 0; t < ticks; ++t) {
            rebuild(t);
            observe(t, 0, observers);
        }
    } else {
        std::barrier gate(workers);
        std::array<std::thread, 4> team;
        for (int w = 0; w < workers; ++w)
            team[w] = std::thread([&, w] {
                for (int t = 0; t < ticks; ++t) {
                    if (w == 0) rebuild(t);
                    gate.arrive_and_wait();
                    observe(t, w * observers / workers, (w + 1) * observers / workers);
                    gate.arrive_and_wait();
                }
            });
        for (auto& worker : team) worker.join();
    }
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
    U64 hash = 0;
    for (auto v : sums) hash = mix(hash ^ v);
    std::cout << ticks << ',' << workers << ',' << ms / ticks << ',' << hash << '\n';
}

int main(int argc, char** argv) {
    std::cout << std::setprecision(10);
    if (argc == 2 && std::string_view(argv[1]) == "selftest") {
        selftest();
        return 0;
    }
    if (argc != 4) return 2;
    if (std::string_view(argv[1]) == "benchmark") {
        const int ticks = std::atoi(argv[2]);
        if (ticks < 1) return 2;
        benchmark(ticks, std::atoi(argv[3]));
        return 0;
    }
    std::string_view mode_name = argv[1];
    auto pos = std::find(names.begin(), names.end(), mode_name);
    if (pos == names.end()) return 2;
    World world(std::strtoull(argv[2], nullptr, 10), Mode(pos - names.begin()));
    const int steps = std::atoi(argv[3]);
    std::cout << "mode,seed,tick,ng,nh,gb,hb,kills,bites,mismatch,separation,p,q,pr,pb,qr,qb,silent,gap,gg,"
                 "hg,transplant,prb,gene_error,gene_split,residual,digest\n";
    world.report();
    for (int i = 1; i <= steps; ++i) {
        world.advance();
        if (i % log_every == 0 || i == steps) world.report();
    }
}
