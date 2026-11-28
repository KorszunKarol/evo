#include "evolution/sim/components/biomechanics_v2.h"

#include <algorithm>
#include <cmath>

namespace evolution::sim::biomechanics_v2 {
Genome reference_genome() { return {1.85, {.30, .08, .16, .08, .23, .15}, .75}; }

void allocate(std::array<double, tissues>& f) {
    constexpr Count units = Count(1) << 36;
    double sum = 0;
    for (double& share : f) {
        share = std::isfinite(share) ? std::clamp(share, 0.0, 1.0) : 0.0;
        sum += share;
    }
    if (sum == 0.0) {
        f = {.38, .06, .16, .08, .17, .15};
        sum = 1.0;
    }
    std::array<double, tissues> rem{};
    std::array<Count, tissues> n{};
    Count used = 0;
    for (int i = 0; i < tissues; ++i) {
        const double ideal = f[i] / sum * units;
        n[i] = static_cast<Count>(ideal);
        rem[i] = ideal - n[i];
        used += n[i];
    }
    while (used < units) {
        int i = int(std::max_element(rem.begin(), rem.end()) - rem.begin());
        ++n[i];
        rem[i] = -1;
        ++used;
    }
    for (int i = 0; i < tissues; ++i) f[i] = double(n[i]) / units;
}

Count capacity(int grams, const Genome& g) {
    return static_cast<Count>(grams * g.f[reserve] * charge_density);
}

Count portion(Count total, int grams, int part) {
    return (total / grams) * part + (total % grams) * part / grams;
}

Count uj(double joules) { return std::llround(joules * per_joule); }

Shape express(const BodyBudgetV2& body, bool uncoupled) {
    if (body.grams <= 0) return {};
    const auto& f = body.allocation.f;
    const double soma = body.grams * 0.001, mass = (body.grams + body.brood_g) * 0.001;
    const double x = std::cbrt(soma), x2 = x * x;
    // A carried embryo is central ballast. The experiment gives it its own volume.
    const double outer = std::cbrt(mass), width = .12 * outer;
    const double limb = uncoupled ? .38 : f[muscle], armour = uncoupled ? 0.0 : f[shell];
    const double arm = .12 * x / (1 + 2 * armour);
    const double inertia = mass * (.28 * .28 + .12 * .12) * outer * outer / 20;
    const double drag = .018 * outer * outer * (1 + 2 * armour);
    const double force = std::min(48 * limb * x2, .85 * 9.81 * mass);
    const double power = 36 * limb * soma;
    // Positive root of D v^2 (v + holding speed) = mechanical power.
    double v = std::min(std::cbrt(power / drag), std::sqrt(power / (.25 * drag)));
    if (v > 0) {
        for (int i = 0; i < 4; ++i) v -= (v * v * (v + .25) - power / drag) / (v * (3 * v + .5));
    }
    return {mass,
            x,
            width,
            arm,
            inertia,
            drag,
            force,
            power,
            6 * std::pow(soma, .75) * (1 + f[eye] + .4 * f[gut]) + 3 * body.brood_g * .001,
            1000 * f[jaw] * x,
            .012 * f[shell] * x,
            // Oral throughput aligned with the ~900 s evolutionary lifespan so F1 offspring
            // fund soma + first brood by ~7-9 min (before founder senescence at 15 min)
            // and predators finish hunts in ~22 s.
            72 * f[jaw] * x2,
            72 * f[gut] * soma,
            .0004 * f[eye] * x2,
            std::min(v, std::sqrt(force / drag))};
}

BodyVisualV2 visual(const BodyBudgetV2& b, const Shape& s) {
    if (b.grams <= 0) return {};
    constexpr double pi = 3.141592653589793;
    const auto& f = b.allocation.f;
    const double soma = .001 * b.grams, outer = std::cbrt(s.kg);
    return {.28 * outer,
            s.width,
            s.shell_m,
            std::sqrt(soma * f[muscle] / (4 * 1050 * s.arm * pi)),
            2 * std::sqrt(s.gape_g_s / (180000 * pi)),
            2 * std::sqrt(.5 * s.aperture_m2 / pi),
            soma * f[reserve] / 900.,
            .001 * b.brood_g / 1000.};
}

SensorGrantV2 sensory_grant(const BodyBudgetV2& b, const Shape& s, int wanted_rays, std::uint32_t wanted_ops,
                            double elapsed_s) {
    const double capacity_ops = 20000 * b.grams * b.allocation.f[eye] * elapsed_s;
    const Count ops = std::min(static_cast<Count>(capacity_ops), b.charge_uJ);
    const int detectors = static_cast<int>(s.aperture_m2 / 2.5e-6);
    const int rays = int(std::min<Count>({std::max(0, wanted_rays), detectors, ops / 32}));
    const auto net = static_cast<std::uint32_t>(std::min<Count>(wanted_ops, ops - 32 * rays));
    return {rays, net, 32 * rays + net};  // one microjoule per admitted operation
}

Count kinetic(const Shape& s, const Motion& m) {
    return uj(.5 * (s.kg * (m.vx * m.vx + m.vy * m.vy) + s.inertia * m.omega * m.omega));
}

Work step(const Shape& s, Motion& m, LocomotionWrenchV2 w, Count available) {
    if (s.kg <= 0.0 || s.arm <= 0.0) return {};
    const Count before = kinetic(s, m);
    const double norm = std::hypot(w.forward, w.lateral) + std::abs(w.yaw) / s.arm;
    const double angle_c = std::cos(m.heading), angle_s = std::sin(m.heading);
    const double fx = angle_c * w.forward - angle_s * w.lateral;
    const double fy = angle_s * w.forward + angle_c * w.lateral;
    // Each positive axis-group work and holding force must be paid even at rest.
    const double linear =
        dt * (std::max(0., fx * m.vx + fy * m.vy) + std::max(0., w.yaw * m.omega) + .25 * norm);
    const double quad = .5 * dt * dt * ((fx * fx + fy * fy) / s.kg + w.yaw * w.yaw / s.inertia);
    const double budget = std::min(s.power * dt, available * efficiency / per_joule);
    double scale = norm > 0 ? std::min(1., s.force / norm) : 0;
    if (scale * (linear + quad * scale) > budget) {
        scale = budget > 0 ? 2 * budget / (linear + std::sqrt(linear * linear + 4 * quad * budget)) : 0;
    }
    m.vx += fx * scale * dt / s.kg;
    m.vy += fy * scale * dt / s.kg;
    m.omega += w.yaw * scale * dt / s.inertia;
    const double drag = 1 + s.drag * std::hypot(m.vx, m.vy) * dt / s.kg;
    m.vx /= drag;
    m.vy /= drag;
    m.omega /= 1 + s.drag * std::pow(s.arm, 3) * std::abs(m.omega) * dt / s.inertia;
    m.x += dt * m.vx;
    m.y += dt * m.vy;
    m.heading = std::remainder(m.heading + dt * m.omega, 6.283185307179586);
    const Count debit = std::min(
        available, static_cast<Count>(std::ceil(scale * (linear + quad * scale) * per_joule / efficiency)));
    return {debit, debit + before - kinetic(s, m)};
}

double jaw_cut_rate(const Shape& s, double resistance) noexcept {
    if (s.line_load <= resistance) return 0.0;
    return s.gape_g_s * (1.0 - resistance / s.line_load);
}

double oral_rate(const Shape& s, const Genome& g, double resistance, bool plant) {
    const double full = std::min(jaw_cut_rate(s, resistance), s.gut_g_s);
    const double share = plant ? g.fibre : 1.0 - g.fibre;
    if (full <= 0.0 || share <= 0.0) return 0.0;
    const double matched = s.gut_g_s * share;
    return full * (matched / (matched + full * (1.0 - share)));
}

double surface_resistance(const Shape& shape) { return 65.0 + 50000.0 * shape.shell_m; }

Count cutting_work(int grams, double resistance) { return uj(grams * resistance / 600.0); }

Count contact_wound(Count work, double load, double resistance) {
    return load > resistance ? std::llround(work * (1.0 - resistance / load)) : 0;
}

double lifespan(double reference_seconds, double adult_kg) {
    return reference_seconds * std::sqrt(std::sqrt(adult_kg));
}

double energy_units(Count energy) { return static_cast<double>(energy) / uJ_per_energy_unit; }

Count microjoules(double energy) { return std::llround(energy * uJ_per_energy_unit); }

TissuePortion take(CarcassPoolV2& pool, int grams) {
    grams = std::clamp(grams, 0, pool.grams);
    const Count energy = grams > 0 ? portion(pool.energy_uJ, pool.grams, grams) : 0;
    pool.grams -= grams;
    pool.energy_uJ -= energy;
    return {grams, energy};
}

}  // namespace evolution::sim::biomechanics_v2
