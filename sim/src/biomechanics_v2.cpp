#include "evolution/sim/components/biomechanics_v2.h"

#include <algorithm>
#include <cmath>
#include <limits>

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

Shape express(const BodyBudgetV2& body, int food_g) {
    if (body.grams <= 0) return {};
    const auto& f = body.allocation.f;
    const double soma = body.grams * 0.001, mass = (body.grams + body.brood_g + food_g) * 0.001;
    const double x = std::cbrt(soma), x2 = x * x;
    // A carried embryo and retained food are central ballast with their own volume.
    const double outer = std::cbrt(mass), width = .12 * outer;
    const double limb = f[muscle], armour = f[shell];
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

namespace {
constexpr double pi = 3.141592653589793;
constexpr double gravity = 9.81;
constexpr double density = 1000.0;  // kg/m^3, every primitive

double cylinder(double diameter, double length) { return pi / 4 * diameter * diameter * length; }

// Positive root of D v^2 (v + holding speed) = P, capped where drag balances the force.
double terminal_speed(double force, double power, double drag) {
    if (power <= 0.0 || drag <= 0.0) return 0.0;
    const double p = power / drag;
    double v = std::min(std::cbrt(p), std::sqrt(p / .25));
    for (int i = 0; i < 5; ++i) v -= (v * v * (v + .25) - p) / (v * (3 * v + .5));
    return std::min(v, std::sqrt(force / drag));
}
}  // namespace

PlanGeometry develop(const BodyBudgetV2& body, const genetics::BodyPlanGenes& plan, int food_g) noexcept {
    PlanGeometry g{};
    if (body.grams <= 0) return g;
    const auto& f = body.allocation.f;
    // b is the carried central ballast: brood and retained food. Neither is soma.
    const double m = body.grams * .001, b = std::max(0, body.brood_g + food_g) * .001, x = std::cbrt(m);
    const int n = std::clamp<int>(plan.segment_count, 1, 8);

    // Reference frame: gene lengths as proportions, primitives in segment order.
    std::array<double, 8> l{}, d{}, leg{}, dia{}, trunk{}, legs{};
    std::array<bool, 8> feet{};
    double v_trunk = 0, v_legs = 0, L = 0, d_max = 0, min_leg = std::numeric_limits<double>::infinity();
    int pairs = 0;
    for (int i = 0; i < n; ++i) {
        const auto& gene = plan.segments[i];
        l[i] = gene.length;
        d[i] = gene.girth;
        feet[i] = gene.legs;
        if (feet[i]) {
            leg[i] = gene.leg_length;
            dia[i] = std::max<double>(gene.leg_thickness, leg[i] / 12);
            min_leg = std::min(min_leg, leg[i]);
            ++pairs;
        }
        trunk[i] = cylinder(d[i], l[i]);
        legs[i] = 2 * cylinder(dia[i], leg[i]);
        v_trunk += trunk[i];
        v_legs += legs[i];
        L += l[i];
        d_max = std::max(d_max, d[i]);
    }
    const double neck = plan.neck_length, tail = plan.tail_length, d0 = d[0];
    const double dn = std::max(.40 * d0, neck / 8), dt_ = std::max(.32 * d0, tail / 12), head = .35 * d0;
    const double vn = cylinder(dn, neck), vt = cylinder(dt_, tail), vh = 4 * pi / 3 * head * head * head;
    const double s = std::cbrt(m / (density * (v_trunk + v_legs + vn + vt + vh)));
    // Central ballast dilates only the trunk, from its soma-funded volume.
    const double wide = std::sqrt(1 + b / (density * v_trunk * s * s * s));
    const double hip = pairs > 0 ? .9 * min_leg : 0.0;

    // Centres and second moments about each primitive's own vertical axis (reference units).
    // Folded legs: two equal sagittal links, knee forward by half the horizontal span.
    std::array<double, 8> ux{}, bend{}, diam{};
    double mass_sum = 0, moment = 0, front_face = L;
    for (int i = 0; i < n; ++i) {
        ux[i] = front_face - .5 * l[i];
        front_face -= l[i];
        diam[i] = d[i] * wide;
        bend[i] = .5 * std::sqrt(std::max(0.0, leg[i] * leg[i] - hip * hip));
        const double m_trunk = trunk[i] * wide * wide;
        mass_sum += m_trunk + legs[i];
        moment += m_trunk * ux[i] + legs[i] * (ux[i] + .5 * bend[i]);
    }
    const double neck_x = L + .8 * neck;
    const double c_neck = L + .4 * neck, c_tail = -.5 * tail, c_head = neck_x + head;
    mass_sum += vn + vt + vh;
    moment += vn * c_neck + vt * c_tail + vh * c_head;
    const double com = moment / mass_sum;
    const auto sq = [](double v) { return v * v; };
    double second = vn * ((sq(.8 * neck) / 12 + (2 - .8 * .8) * dn * dn / 16) + sq(c_neck - com)) +
                    vt * ((tail * tail / 12 + dt_ * dt_ / 16) + sq(c_tail - com)) +
                    vh * (.4 * head * head + sq(c_head - com));
    for (int i = 0; i < n; ++i) {
        const double along = leg[i] > 0 ? 2 * bend[i] / leg[i] : 0.0;
        second += trunk[i] * wide * wide * ((l[i] * l[i] / 12 + diam[i] * diam[i] / 16) + sq(ux[i] - com));
        second += legs[i] * ((sq(diam[i] / 2) + bend[i] * bend[i] / 12 + (2 - along * along) * dia[i] * dia[i] / 16) +
                             sq(ux[i] + .5 * bend[i] - com));
    }

    // Coaxial dermal sleeves of existing shell tissue; carried ballast dilutes the soma share.
    const double z = std::clamp(plan.armour * f[shell] * m / (m + b), 0.0, 1.0);
    const double sleeve = z / (1 + std::sqrt(1 - z));
    double width = 0, shell_m = std::numeric_limits<double>::infinity(), append = 0;
    for (int i = 0; i < n; ++i) {
        auto& seg = g.segments[i];
        seg.x_m = ux[i] * s;
        seg.length_m = l[i] * s;
        seg.diameter_m = diam[i] * s;
        seg.legs = feet[i];
        seg.leg_length_m = leg[i] * s;
        seg.leg_diameter_m = dia[i] * s;
        seg.knee_offset_m = bend[i] * s;
        seg.shell_depth_m = .5 * seg.diameter_m * sleeve;
        width = std::max(width, seg.diameter_m);
        shell_m = std::min(shell_m, seg.shell_depth_m);
        append += 2 * leg[i] * dia[i];
    }
    append *= s * s;
    g.segment_count = static_cast<std::uint8_t>(n);
    g.leg_pairs = static_cast<std::uint8_t>(pairs);
    g.trunk_length_m = L * s;
    g.trunk_width_m = width;
    g.hip_m = hip * s;
    g.com_x_m = com * s;
    g.neck_m = neck * s;
    g.neck_diameter_m = dn * s;
    g.tail_m = tail * s;
    g.tail_diameter_m = dt_ * s;
    g.head_radius_m = head * s;
    g.length_m = (L + .8 * neck + 2 * head + tail) * s;
    // Standing head top reflects the resting walking posture; browse reach adds vertical neck
    // extension and (for legged plans) forebody rearing supported by the hind legs.
    const double rest_mouth_m = g.hip_m + .5 * width + .6 * g.neck_m;
    const double rear_lift_m = pairs > 0 ? std::min(.9 * g.trunk_length_m, 2.0 * g.hip_m) : 0.0;
    g.reach_height_m = standing_reach_m(g) + rear_lift_m;
    g.head_top_m = rest_mouth_m + g.head_radius_m;
    g.reach_forward_m = (neck_x + 2 * head - com) * s;
    g.inertia_kg_m2 = density * s * s * s * s * s * second;
    g.shell_volume_fraction = z;
    g.shell_m = shell_m;
    g.mouth = plan.mouth;

    // Funded muscle drives limbs and axial undulation from one continuous transmission budget.
    const double axial = .03 * v_trunk + vt;
    const double p = v_legs / (v_legs + axial);
    const double e = L / d_max;
    const double land = .10 + .90 * p;
    const double swim = (.10 + .90 * (1 - p)) * (.35 + .65 * e / (1 + e)) * (.50 + .50 * vt / (vt + .04 * v_trunk));
    const double front = pi / 4 * width * width, neck_proj = .6 * neck * dn * s * s;
    const double x2 = x * x, armour = plan.armour * f[shell];
    const double clearance_ratio = width > 0.0 ? g.hip_m / width : 0.0;
    g.leg_drag_kg_m = 425 * append;
    g.arm_m = .12 * x + .5 * g.hip_m;
    g.dry.drag_kg_m = .018 * x2 * (1 + 2 * armour) + .60 * (front + append + neck_proj) +
                      .25 * (m + b) / (1 + 100 * clearance_ratio * clearance_ratio);
    g.wet.drag_kg_m = .30 * x2 + 500 * (.22 * front + .85 * append + .60 * neck_proj);
    g.dry.power_W = 36 * f[muscle] * m * land;
    g.wet.power_W = 36 * f[muscle] * m * swim;
    // Borelli vertical burst-spring reach from funded leg muscle (20 J/kg_muscle burst work,
    // ~40% of vertebrate extensor capacity; zero when legless or muscle-free, diluted by carried ballast).
    if (pairs > 0 && g.hip_m > 0.0) {
        const double jump_m = (20.0 * f[muscle] * m * land) / ((m + b) * gravity) * (g.hip_m / (g.hip_m + 0.04 * x));
        g.reach_height_m += jump_m;
    }
    // Muscular ground traction is separate from the kinematic gallop Froude speed ceiling,
    // so grounded animals retain real push/steering traction while staying capped by stride length.
    g.dry.force_N = std::min(48 * f[muscle] * x2 * land, .85 * gravity * (m + b));
    g.wet.force_N = 48 * f[muscle] * x2 * swim;
    g.dry_froude_m_s = std::sqrt(gravity * (12 * g.hip_m + .08 * width));
    g.dry.terminal_m_s = std::min(terminal_speed(g.dry.force_N, g.dry.power_W, g.dry.drag_kg_m), g.dry_froude_m_s);
    g.wet.terminal_m_s = terminal_speed(g.wet.force_N, g.wet.power_W, g.wet.drag_kg_m);
    return g;
}

UnitSomaPlan unit_soma(const BodyBudgetV2& body, const genetics::BodyPlanGenes& plan, int food_g) noexcept {
    if (body.grams <= 0) return {};
    auto unit_body = body;
    unit_body.grams = 1000;
    unit_body.brood_g = 0;
    UnitSomaPlan out{.unit = develop(unit_body, plan)};
    const double m = body.grams * .001, b = std::max(0, body.brood_g + food_g) * .001;
    double v_trunk = 0;  // m^3 per kg of soma
    for (int i = 0; i < out.unit.segment_count; ++i) {
        v_trunk += cylinder(out.unit.segments[i].diameter_m, out.unit.segments[i].length_m);
    }
    const double z = std::clamp(plan.armour * body.allocation.f[shell] * m / (m + b), 0.0, 1.0);
    out.soma_scale = std::cbrt(m);
    out.brood_wide = std::sqrt(1 + b / (density * m * v_trunk));
    out.shell_sleeve = z / (1 + std::sqrt(1 - z));
    return out;
}

Shape express(const BodyBudgetV2& body, const PlanGeometry& g, int food_g) noexcept {
    if (body.grams <= 0) return {};
    const auto& f = body.allocation.f;
    const double soma = body.grams * 0.001, mass = (body.grams + body.brood_g + food_g) * 0.001;
    const double x = std::cbrt(soma), x2 = x * x;
    return {mass,
            x,
            g.trunk_width_m,
            g.arm_m,
            g.inertia_kg_m2,
            g.dry.drag_kg_m,
            g.dry.force_N,
            g.dry.power_W,
            6 * std::pow(soma, .75) * (1 + f[eye] + .4 * f[gut]) + 3 * body.brood_g * .001,
            // A long neck lengthens the jaw lever against trunk bracing; a wider mouth opens
            // gape around the 0.5 reference opening while spreading bite force across a wider edge.
            1000 * f[jaw] * x / ((0.5 + g.mouth) * (1 + g.neck_m / (g.trunk_width_m + .12 * x))),
            g.shell_m,
            72 * f[jaw] * x2 * (2.0 * g.mouth),
            72 * f[gut] * soma,
            .0004 * f[eye] * x2,
            g.dry.terminal_m_s};
}

MediumLoad medium(const PlanGeometry& g, double immersion_depth_m, double planar_speed_m_s) noexcept {
    const double depth = std::max(0.0, immersion_depth_m), H = g.hip_m, T = g.tail_m;
    // Water above the hip floats the trunk over one trunk diameter; a wader pays the
    // submerged share of its leg area before that.
    const double u = g.trunk_width_m > 0 ? std::clamp((depth - H) / g.trunk_width_m, 0.0, 1.0) : 0.0;
    const double k = H > 0 ? std::min(1.0, depth / H) : 0.0;
    const double drag = (1 - u) * (g.dry.drag_kg_m + k * g.leg_drag_kg_m) + u * g.wet.drag_kg_m;
    return {(1 - u) * g.dry.force_N + u * g.wet.force_N,
            (1 - u) * g.dry.power_W + u * g.wet.power_W,
            drag,
            drag * g.arm_m * g.arm_m * g.arm_m + u * g.wet.drag_kg_m * T * T * T / 12,
            u * g.wet.drag_kg_m * T * T * std::abs(planar_speed_m_s) / 4,
            u,
            (u < 1.0 && g.dry_froude_m_s > 0.0) ? g.dry_froude_m_s / (1.0 - u) : 0.0};
}

BodyVisualV2 visual(const BodyBudgetV2& b, const Shape& s, const PlanGeometry& g) {
    auto out = visual(b, s);
    if (b.grams <= 0) return out;
    out.length_m = g.length_m;
    out.width_m = g.trunk_width_m;
    double legs = 0;
    for (const auto& seg : g.segments) legs += seg.legs ? seg.leg_diameter_m : 0.0;
    out.limb_radius_m = g.leg_pairs > 0 ? .5 * legs / g.leg_pairs : 0.0;
    return out;
}

BodyVisualV2 visual(const BodyBudgetV2& b, const Shape& s) {
    if (b.grams <= 0) return {};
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
    return step(s, {s.force, s.power, s.drag, s.drag * std::pow(s.arm, 3), 0.0, 0.0}, m, w, available);
}

Work step(const Shape& s, const MediumLoad& load, Motion& m, LocomotionWrenchV2 w, Count available) {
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
    const double budget = std::min(load.power_W * dt, available * efficiency / per_joule);
    double scale = norm > 0 ? std::min(1., load.force_N / norm) : 0;
    if (scale * (linear + quad * scale) > budget) {
        scale = budget > 0 ? 2 * budget / (linear + std::sqrt(linear * linear + 4 * quad * budget)) : 0;
    }
    m.vx += fx * scale * dt / s.kg;
    m.vy += fy * scale * dt / s.kg;
    m.omega += w.yaw * scale * dt / s.inertia;
    // Semi-implicit reciprocal damping: finite and sign-preserving at any coefficient.
    const double drag = 1 + load.drag_kg_m * std::hypot(m.vx, m.vy) * dt / s.kg;
    m.vx /= drag;
    m.vy /= drag;
    if (load.froude_limit_m_s > 0.0) {
        const double speed_after = std::hypot(m.vx, m.vy);
        if (speed_after > load.froude_limit_m_s) {
            const double cap = load.froude_limit_m_s / speed_after;
            m.vx *= cap;
            m.vy *= cap;
        }
    }
    m.omega /= 1 + (load.yaw_quadratic_kg_m2 * std::abs(m.omega) + load.yaw_linear_kg_m2_s) * dt / s.inertia;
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
