#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace bio {
using Count = std::int64_t;
constexpr double dt = 1.0 / 60.0;
constexpr Count per_joule = 1000000;          // microjoules
constexpr Count plant_energy = 80 * per_joule; // per gram of nutrient-equivalent tissue
constexpr Count tissue_energy = 55 * per_joule;
constexpr Count charge_density = 600 * per_joule;
constexpr double efficiency = 0.25;
enum Tissue { muscle, shell, gut, eye, jaw, reserve, tissues };

struct Genome {
    double adult_kg;
    std::array<double, tissues> f;
    double fibre; // share of digestive catalyst allocated to plant substrate
};
// Dyadic shares sum exactly to one. At supported masses, grams times the
// integer numerator fits below 2^53, so even the expressed tissue grams are exact.
inline void allocate(std::array<double,tissues>& f) {
    constexpr Count units=Count(1)<<36;
    double sum=0;
    for(double w:f) sum+=w;
    std::array<double,tissues> rem{};
    std::array<Count,tissues> n{};
    Count used=0;
    for(int i=0;i<tissues;++i) {
        const double ideal=f[i]/sum*units;
        n[i]=static_cast<Count>(ideal); rem[i]=ideal-n[i]; used+=n[i];
    }
    while(used<units) {
        int i=int(std::max_element(rem.begin(),rem.end())-rem.begin());
        ++n[i]; rem[i]=-1; ++used;
    }
    for(int i=0;i<tissues;++i) f[i]=double(n[i])/units;
}
struct BodyBudgetV2 {
    int grams;                         // funded soma, including the charge-bearing tissue
    Count charge_uJ;
    int brood_g;                       // funded, attached embryonic tissue
    Genome allocation;
};
struct LocomotionWrenchV2 {
    double forward, lateral, yaw;        // newtons, newtons, newton metres
};
struct CarcassPoolV2 {
    int id, patch, grams;
    Count energy_uJ;
    int death_round, killer;
    double surface_N_m;
};
struct SolarPatchFluxV2 {
    int plant_g, mineral_g;
    Count incident_uJ;
    Count excitation_uJ;
};

struct Shape {
    double kg, x, width, arm, inertia, drag, force, power, basal;
    double line_load, shell_m, gape_g_s, gut_g_s, aperture_m2, terminal;
};
inline Count capacity(int grams, const Genome& g) {
    return static_cast<Count>(grams * g.f[reserve] * charge_density);
}
inline Count portion(Count total, int grams, int part) {
    return (total/grams)*part + (total%grams)*part/grams;
}
inline Count uj(double joules) { return std::llround(joules * per_joule); }

inline Shape express(const BodyBudgetV2& body, bool uncoupled = false) {
    const auto& f = body.allocation.f;
    const double soma = body.grams * 0.001, mass = (body.grams + body.brood_g) * 0.001;
    const double x = std::cbrt(soma), x2 = x*x;
    // A carried embryo is central ballast. The experiment gives it its own volume.
    const double outer = std::cbrt(mass), width = .12 * outer;
    const double limb = uncoupled ? .38 : f[muscle], armour = uncoupled ? 0.0 : f[shell];
    const double arm = .12 * x / (1 + 2*armour);
    const double inertia = mass * (.28*.28 + .12*.12) * outer*outer / 20;
    const double drag = .018 * outer*outer * (1 + 2*armour);
    const double force = std::min(48*limb*x2, .85*9.81*mass);
    const double power = 36*limb*soma;
    // Positive root of D v^2 (v + holding speed) = mechanical power.
    double v = std::min(std::cbrt(power / drag),std::sqrt(power/(.25*drag)));
    if (v > 0) {
        for (int i = 0; i < 4; ++i)
            v -= (v*v*(v+.25) - power/drag) / (v*(3*v+.5));
    }
    return {mass, x, width, arm, inertia, drag, force, power,
            6 * std::pow(soma, .75) * (1 + f[eye] + .4*f[gut]) + 3*body.brood_g*.001,
            1000*f[jaw]*x, .012*f[shell]*x, 12*f[jaw]*x2, 12*f[gut]*soma,
            .0004*f[eye]*x2, std::min(v, std::sqrt(force / drag))};
}

struct BodyVisualV2 {
    double length_m, width_m, shell_m, limb_radius_m, mouth_diameter_m, eye_diameter_m;
    double reserve_volume_m3, brood_volume_m3;
};
inline BodyVisualV2 visual(const BodyBudgetV2& b,const Shape& s) {
    constexpr double pi=3.141592653589793;
    const auto& f=b.allocation.f;
    const double soma=.001*b.grams, outer=std::cbrt(s.kg);
    return {.28*outer,s.width,s.shell_m,std::sqrt(soma*f[muscle]/(4*1050*s.arm*pi)),
            2*std::sqrt(s.gape_g_s/(30000*pi)),2*std::sqrt(.5*s.aperture_m2/pi),
            soma*f[reserve]/900., .001*b.brood_g/1000.};
}
struct SensorGrantV2 { int rays; std::uint32_t network_ops; Count debit_uJ; };
// One exposure uses 32 neural operations; both consumers share throughput and charge.
// The caller books this debit as heat before exposing the two eyes or running the network.
inline SensorGrantV2 sensory_grant(const BodyBudgetV2& b,const Shape& s,int wanted_rays,
                                   std::uint32_t wanted_ops,double elapsed_s) {
    const double capacity_ops=20000*b.grams*b.allocation.f[eye]*elapsed_s;
    const Count ops=std::min(static_cast<Count>(capacity_ops),b.charge_uJ);
    const int detectors=static_cast<int>(s.aperture_m2/2.5e-6);
    const int rays=int(std::min<Count>({std::max(0,wanted_rays),detectors,ops/32}));
    const auto net=static_cast<std::uint32_t>(std::min<Count>(wanted_ops,ops-32*rays));
    return {rays,net,32*rays+net}; // one microjoule per admitted operation
}

struct Motion { double x, y, vx, vy, heading, omega; };
inline Count kinetic(const Shape& s, const Motion& m) {
    return uj(.5*(s.kg*(m.vx*m.vx + m.vy*m.vy) + s.inertia*m.omega*m.omega));
}
struct Work { Count debit, heat; };
inline Work step(const Shape& s, Motion& m, LocomotionWrenchV2 w, Count available) {
    const Count before = kinetic(s, m);
    const double norm = std::hypot(w.forward, w.lateral) + std::abs(w.yaw)/s.arm;
    const double angle_c = std::cos(m.heading), angle_s = std::sin(m.heading);
    const double fx = angle_c*w.forward - angle_s*w.lateral;
    const double fy = angle_s*w.forward + angle_c*w.lateral;
    // Each positive axis-group work and holding force must be paid even at rest.
    const double linear = dt*(std::max(0., fx*m.vx+fy*m.vy)
                        + std::max(0., w.yaw*m.omega) + .25*norm);
    const double quad = .5*dt*dt*((fx*fx+fy*fy)/s.kg + w.yaw*w.yaw/s.inertia);
    const double budget = std::min(s.power*dt, available*efficiency/per_joule);
    double scale = norm > 0 ? std::min(1.,s.force/norm) : 0;
    if (scale*(linear+quad*scale) > budget) {
        scale = budget > 0 ? 2*budget/(linear+std::sqrt(linear*linear+4*quad*budget)) : 0;
    }
    m.vx += fx*scale*dt/s.kg;
    m.vy += fy*scale*dt/s.kg;
    m.omega += w.yaw*scale*dt/s.inertia;
    const double drag = 1 + s.drag*std::hypot(m.vx,m.vy)*dt/s.kg;
    m.vx /= drag; m.vy /= drag;
    m.omega /= 1 + s.drag*std::pow(s.arm,3)*std::abs(m.omega)*dt/s.inertia;
    m.x += dt*m.vx; m.y += dt*m.vy; m.heading = std::remainder(m.heading+dt*m.omega, 6.283185307179586);
    const Count debit = std::min(available, static_cast<Count>(std::ceil(
        scale*(linear+quad*scale)*per_joule/efficiency)));
    return {debit, debit + before - kinetic(s,m)};
}
// For a material with line resistance Y (N/m), only excess jaw load cuts.
// The two catalysts share one funded gut. q is wet-equivalent g/s in this assay.
inline double oral_rate(const Shape& s, const Genome& g, double resistance, bool plant) {
    const double cut = s.line_load > resistance ? 1 - resistance/s.line_load : 0;
    return std::min(s.gape_g_s*cut, s.gut_g_s*(plant ? g.fibre : 1-g.fibre));
}
} // namespace bio
