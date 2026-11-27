// Standalone reference contract. All material inventories count whole recipe lots.
#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <numeric>
#include <stdexcept>
#include <type_traits>

namespace flora {
using Q = std::int64_t;
using Id = std::uint64_t;
constexpr double pi = std::numbers::pi;
inline void check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}
inline Id mix(Id x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
inline double unit(Id key) {
    return (mix(key) >> 11) * 0x1p-53;
}
enum Organ { low, high, root, wood, spine, toxin, fruit, seed, organs };
using Lots = std::array<Q, organs>;
using Elements = std::array<Q, 5>; // C, N, bound or free water, energy, Si
inline constexpr Elements recipe(int k) {
    return {4, k == toxin ? 3 : 1, 1, 4, k == spine ? 1 : 0};
}
inline Q total(const Lots &a) {
    return std::accumulate(a.begin(), a.end(), Q{});
}
inline void move(Q &from, Q &to, Q n) {
    check(n >= 0 && n <= from, "overdraw");
    from -= n;
    to += n;
}
inline Elements atoms(const Lots &a) {
    Elements r{};
    for (int k = 0; k < organs; ++k)
        for (int j = 0; j < 5; ++j)
            r[j] += a[k] * recipe(k)[j];
    return r;
}
struct Genome {
    std::array<double, organs> target{};
    double spread{}; // ratio of lateral tip displacement to design path length
};
inline Genome genome(Id key, const Genome *parent = nullptr) {
    Genome g;
    double sum = 0;
    for (int k = 0; k < organs; ++k) {
        double u = unit(key + k);
        g.target[k] = parent ? parent->target[k] * std::exp(.38 * (2 * u - 1)) : .12 + u;
        sum += g.target[k];
    }
    for (auto &x : g.target)
        x /= sum;
    g.spread = parent ? std::clamp(parent->spread + .08 * (unit(key + 9) - .5), 0., 1.) : unit(key + 9);
    return g;
}

struct PlantMorphology {
    float height, crown_radius, browse_floor, leaf_low_m2;
    float leaf_high_m2, lean_x, lean_z, junction_height;
    float stem_radius, stem_spacing, clearance, tip_span;
    float fruit_radius, fruit_height, thorn_density, toxin_n;
    float leaf_r, leaf_g, leaf_b, leaf_trans_r;
    float leaf_trans_g, leaf_trans_b, root_depth, fruit_count;
};
static_assert(sizeof(PlantMorphology) == 24 * sizeof(float) && sizeof(float) == 4);
static_assert(std::is_trivial_v<PlantMorphology> && std::is_standard_layout_v<PlantMorphology>);
using TraitTexels = std::array<std::array<float, 4>, 6>;
static_assert(std::numeric_limits<float>::is_iec559 && offsetof(PlantMorphology, fruit_count) == 92);
constexpr TraitTexels trait_texels(const PlantMorphology &m) {
    return std::bit_cast<TraitTexels>(m);
}
struct Plant {
    Id id{}, lineage{};
    int cell{}, generation{};
    Genome g{};
    Lots live{};
    // Prefix apportionment prevents a series of tiny bites from rounding away all defense.
    Q attachment_leaves{}, attachment_spines{}, attachment_toxins{}, consumed_leaves{};
    // Unit tangent of the funded shoot. y is vertical.
    std::array<double, 3> tangent{0, 1, 0};
};
inline auto steer(const std::array<double, 3> &t, const std::array<double, 3> &gradient, double dl) {
    double along = std::inner_product(t.begin(), t.end(), gradient.begin(), 0.);
    auto u = t;
    for (int j = 0; j < 3; ++j)
        u[j] += dl * (gradient[j] - along * t[j]);
    double norm = std::sqrt(std::inner_product(u.begin(), u.end(), u.begin(), 0.));
    for (auto &a : u)
        a /= norm;
    return u;
}
constexpr double lot_volume = .00015, area_unit = .003, leaf_area = .035; // m³, m², m²/lot
inline double shared_saving() {
    return 1. - std::cbrt(.5);
}
inline double tip_flux(const Genome &g) {
    return .25 + 3. * (g.target[low] + g.target[high]);
}
inline PlantMorphology express(const Plant &p) {
    const auto &b = p.live;
    // Two candidate embedded networks, same tip flux and vertical/lateral targets.
    // A common unit vertical segment + oblique twigs versus two vertical stems
    // rooted directly beneath the tips. Each twig costs its actual path length.
    const double s = p.g.spread, twig = std::hypot(.5, s);
    const double qtip = tip_flux(p.g);
    const double a = area_unit * std::pow(qtip, 2. / 3.), trunk = a * std::cbrt(4.);
    const bool shared = trunk + 2 * a * twig < 3 * a;
    const double scale = b[wood] * lot_volume / (shared ? trunk + 2 * a * twig : 3 * a);
    const double h = 1.5 * scale * p.tangent[1];
    const double spacing = shared ? 0 : 2 * s * scale;
    const double radius = std::sqrt((shared ? trunk : a) / pi);
    const double low_h = .22 * h, high_h = h;
    // A minimum throat width within the two-stem corridor; one trunk has no inner passage.
    return {float(h),
            float(s * scale + std::sqrt((b[low] + b[high]) * leaf_area / (2 * pi))),
            float(b[low] ? low_h : (b[high] ? high_h : 0)),
            float(b[low] * leaf_area),
            float(b[high] * leaf_area),
            float(1.5 * scale * p.tangent[0]),
            float(1.5 * scale * p.tangent[2]),
            float(shared ? scale * p.tangent[1] : 0),
            float(b[wood] ? radius : 0),
            float(spacing),
            float(std::max(0., spacing - 2 * radius)),
            float(2 * s * scale),
            float(b[fruit] ? .025 : 0),
            float(.83 * h),
            float(b[spine] / double(std::max<Q>(1, b[low] + b[high]))),
            float(3 * b[toxin]),
            .08f,
            .18f,
            .06f,
            .12f,
            .22f,
            .09f,
            float(.035 * std::sqrt(b[root])),
            float(b[fruit])};
}
inline Q bite(Plant &p, Lots &mouth, double reach, Q demand, Q detox_n = 9) {
    const auto m = express(p);
    // Resistance attenuates the actual request. Snapshot both bud heights once per contact.
    demand = Q(demand / (1. + m.thorn_density));
    Q leaves = p.live[low] + p.live[high], eaten = 0;
    auto remaining = [&](Q attached) {
        return attached - (p.attachment_leaves ? p.consumed_leaves * attached / p.attachment_leaves : 0);
    };
    if (leaves != p.attachment_leaves - p.consumed_leaves || remaining(p.attachment_spines) != p.live[spine] ||
        remaining(p.attachment_toxins) != p.live[toxin]) {
        p.attachment_leaves = leaves;
        p.attachment_spines = p.live[spine];
        p.attachment_toxins = p.live[toxin];
        p.consumed_leaves = 0;
    }
    if (p.live[toxin])
        demand = std::min(demand, detox_n * leaves / (3 * p.live[toxin]));
    for (int k : {int(low), int(high)}) {
        if (reach < (k == low ? .22 * m.height : m.height))
            continue;
        Q q = std::min(demand - eaten, p.live[k]);
        move(p.live[k], mouth[k], q);
        eaten += q;
    }
    p.consumed_leaves += eaten;
    if (leaves) {
        move(p.live[spine], mouth[spine], p.live[spine] - remaining(p.attachment_spines));
        move(p.live[toxin], mouth[toxin], p.live[toxin] - remaining(p.attachment_toxins));
    }
    return eaten;
}
struct Cell {
    Q air_c{200000}, mineral{1600}, silica{500}, sky_water{200000}, sun{2000000};
    Q surface{}, top{80}, deep{120}, heat{}, reflected{}, transmitted{}, humus{};
    Q snag{}, log{}, mineral_tag{}, released{}, acquired{};
    Lots litter{}, animal{}, carcass{};
    double z{}, compaction{};
    Q cap() const {
        return 400 + std::min<Q>(400, humus * 2);
    }
};
inline Q fix(Cell &c, Q &light, Plant &p, int k, Q want) {
    auto r = recipe(k);
    Q n = std::min({want, light / 5, c.air_c / 4, c.mineral / r[1], c.top / 3});
    if (r[4])
        n = std::min(n, c.silica);
    check(n >= 0, "negative extent");
    // First-passage tracer in the mineral pool. Retire on uptake. Round toward unlabelled.
    Q tag = c.mineral ? n * r[1] * c.mineral_tag / c.mineral : 0;
    c.mineral_tag -= tag;
    c.acquired += tag;
    c.air_c -= 4 * n;
    c.mineral -= r[1] * n;
    c.top -= 3 * n;
    c.sky_water += 2 * n;
    c.silica -= r[4] * n;
    light -= 5 * n;
    c.heat += n;
    p.live[k] += n;
    return n;
}
inline Q decay_extent(Q n, double kdt, Id key) {
    double x = n * (-std::expm1(-kdt));
    return Q(x) + (unit(key) < x - std::floor(x));
}
inline void decompose(Cell &c, Q &from, int k, Q n, bool wood_tag = false) {
    check(n >= 0 && n <= from, "decay overdraw");
    from -= n;
    c.humus += n;
    c.air_c += 3 * n;
    c.mineral += recipe(k)[1] * n;
    c.top += n;
    c.heat += 3 * n;
    c.silica += recipe(k)[4] * n;
    if (wood_tag) {
        c.mineral_tag += n;
        c.released += n;
    }
}
inline void mortality(Plant &p, Cell &c) {
    for (int k = 0; k < organs; ++k)
        move(p.live[k], k == wood ? c.snag : c.litter[k], p.live[k]);
}
inline double head_flux(double conductance, double a, double b) {
    return conductance * (a - b);
}
inline Q infiltration(Cell &c, Q roots) {
    double seal = 1. - c.compaction;
    double k = 145 * seal * seal * (1. + roots / (20. + roots));
    double hs = c.surface / 400., ht = double(c.top) / c.cap() - 1.;
    Q q = std::min({c.surface, std::max<Q>(0, c.cap() - c.top), Q(std::max(0., head_flux(k, hs, ht)))});
    move(c.surface, c.top, q);
    return q;
}
// Zero-storage xylem junction. Limit exports by donor water before distributing.
inline Q root_exchange(Cell &c, Q roots, Q demand) {
    if (!roots)
        return 0;
    demand = std::clamp<Q>(demand, 0, c.top + c.deep);
    const double kt = 2. * roots, kd = roots;
    const double ht = double(c.top) / c.cap() - 1., hd = c.deep / 400. - 1.15;
    const double hx = (kt * ht + kd * hd - demand) / (kt + kd);
    Q from_deep = std::clamp<Q>(std::llround(head_flux(kd, hd, hx)), demand - c.top, c.deep);
    Q from_top = demand - from_deep;
    c.deep -= from_deep;
    c.top -= from_top;
    c.sky_water += demand;
    return -from_top; // positive means water released at topsoil port
}
using RGB = std::array<double, 3>;
struct Material {
    RGB r, t;
};
inline Material foliage(const PlantMorphology &m) {
    return {{m.leaf_r, m.leaf_g, m.leaf_b}, {m.leaf_trans_r, m.leaf_trans_g, m.leaf_trans_b}};
}
inline constexpr Material berry{{.73, .12, .035}, {.012, .012, .012}};
inline constexpr Material bark{{.12, .085, .045}, {0, 0, 0}};
inline RGB soil_color(Q humus) {
    double w = humus / (20. + humus);
    return {.34 - .27 * w, .23 - .18 * w, .13 - .095 * w};
}
struct Layer {
    RGB p{}, t{1, 1, 1};
};
inline void behind(Layer &f, const Material &b, double coverage = 1.) {
    for (int j = 0; j < 3; ++j) {
        f.p[j] += f.t[j] * coverage * b.r[j];
        f.t[j] *= 1. - coverage * (1. - b.t[j]);
    }
}
struct Packet {
    Id id{}, lineage{};
    Genome g{};
    int generation{}, cell{}, due{};
    Q lots{};
    bool gut{};
};
} // namespace flora
