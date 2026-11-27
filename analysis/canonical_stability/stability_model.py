"""Run with python3 -B. Paths in comments are relative to sim/. Time is simulated seconds.

Controlled assays use reference tissue shares, not a fitted founder population.
Scenario quantities (travel speed, routes, meal size, encounter success) are imposed
experimental conditions. Geometric station spacing, Poisson strip encounters and
steady renewal budgets are analytical assumptions, not C++ rules. Height and width
come from src/biomechanics_runtime.cpp:44-61 and src/environment/feeding_system.cpp:420-449.
Service carry/lock and per-gram plant credit: src/environment/feeding_system.cpp:478-539;
charge clipping and food bank: src/biomechanics_runtime.cpp:107-114.
Birth size and maximum age: src/genetics/phenotype_builder.cpp:545-553;
source of the fixture newborn charge: src/reproduction_system.cpp:349-378,1460-1481.
Time step and carcass clock: include/evolution/sim/components/biomechanics_v2.h:8-9
and src/carcass_system.cpp:131-145. See findings.md for the limits of the reductions.
"""
from math import ceil, floor, inf, log, pi, sqrt

# src/biomechanics_v2.cpp:7,38-40,48-80,143-154; include/evolution/sim/components/biomechanics_v2.h:8-15
M_REF, MUSCLE, SHELL, GUT, EYE, JAW, RESERVE, FIBRE = 1.85, .30, .08, .16, .08, .23, .15, .75
PLANT, TISSUE, CHARGE, EFF = 80, 55, 600, .25
# src/scenario_registry.cpp:18-26,50-60; src/scenario.cpp:886-892. product_viewer inherits default.
BASAL_SCALE, LIFETIME, START, SEXUAL, SIDE = .75, 900, .70, .40, 160
# Midpoints of founder intervals: src/genetics/founder_genomes.cpp:170-183.
JUV, MATURITY = .8, 25
# src/lifecycle_update_system.cpp:163-185
BUILD = TISSUE * 5 / 4
# src/environment/flora_v3.cpp:71-79,131-146,216-220; include/evolution/sim/environment/flora_v3.h:50-53
LEAVES = 12
LMA = 40 + 200 * 128 // 255  # example integer allele
LEAF_Y = 38 + 72 * (LMA - 40) / 200  # unthorned seedling
CROWN = sqrt(LEAVES / LMA / pi)
# Assay input: level cruise speed, m/s. Mouth always engaged during a visit.
SPEED = 1.


def basal(m, brood=0):
    return BASAL_SCALE * (6 * m**.75 * (1 + EYE + .4 * GUT) + 3 * brood)


def capacity(m):
    return 1000 * m * RESERVE * CHARGE


def rate(m, resistance, catalyst):
    jaw_load = 1000 * JAW * m**(1/3)
    return min(12 * JAW * m**(2/3) * max(0., 1 - resistance / jaw_load),
               12 * GUT * m * catalyst)


def cruise(m, brood=0):
    # Straight, continuous steady-speed limit of src/biomechanics_v2.cpp:58-65,119-139.
    drag = .018 * (m + brood)**(2/3) * (1 + 2 * SHELL)
    return drag * SPEED**2 * (SPEED + .25) / EFF


def juvenile(adult, sites, step=0.25):
    """Cycle-average directed travel between square-lattice stations, each paying 12 g.
    sites=infinity means uninterrupted replacement at mouth. Integrate average service in subsecond bins.
    Free acceleration, no pursuit, no other costs. Body construction follows C++ integer gates.
    """
    grams = floor(1000 * adult * JUV + .5)
    birth = grams
    adult_g = floor(1000 * adult + .5)
    charge = SEXUAL * capacity(grams / 1000)
    stored = carry = brood = 0
    travel = 1 / (sqrt(sites) * SPEED)
    for i in range(1, floor(LIFETIME * adult**.25 / step) + 1):
        t = i * step
        m = grams / 1000
        oral = rate(m, LEAF_Y, FIBRE)
        cycle = travel + LEAVES / oral
        carry += step * LEAVES / cycle
        eaten = floor(carry)
        carry -= eaten
        stored += eaten
        charge -= step * (basal(m, brood / 1000) + cruise(m, brood / 1000) * travel / cycle)
        charge = min(capacity(m), charge + eaten * (PLANT - LEAF_Y / 150))
        if charge <= 0:
            break
        # src/lifecycle_update_system.cpp:166-191. Store cost, reserve and age horizon.
        target = birth + int((adult_g - birth) * min(1, t / (MATURITY * adult**.25)))
        needed = birth - brood if grams == adult_g else target - grams
        build = min(needed, stored, max(0, floor((charge - capacity(m) / 10) / BUILD)))
        stored -= build
        charge -= BUILD * build
        if grams == adult_g:
            brood += build
        else:
            grams += build
        if brood == birth:
            return t
    return inf


def predation():
    # Equal reference adults, unbrooded, fresh 70%-charged victim, no stored food.
    # src/biomechanics_runtime.cpp:65-68,116-130; src/environment/feeding_system.cpp:722-758;
    # src/carcass_system.cpp:44-58,125-146,189-205. No repair in this assay.
    m = M_REF
    y = 65 + 50000 * .012 * SHELL * m**(1/3)
    load = 1000 * JAW * m**(1/3)
    oral = rate(m, y, FIBRE)  # carnivore's animal catalyst: src/genetics/founder_genomes.cpp:100-107
    wound = y / 600 * (1 - y / load)
    strike_g = ceil(19 * m / wound)
    attack = strike_g / oral
    # Meal length and effective strip radius are experimental inputs. 30 s = one decay epoch.
    # src/carcass_system.cpp:131-147. Proportional removal preserves energy per gram.
    egram = TISSUE + START * capacity(m) / (1000 * m)
    life = LIFETIME * m**.25
    print(f'Y={y:.2f} meat={oral:.3f} g/s strike={attack:.1f}s yield={egram:.1f}J/g')
    for hunt, feeding_s in [(True, 30), (True, 240), (False, 240)]:
        meal = floor(feeding_s * oral)
        # Check availability with decay at each 30s pulse, including a pulse before last mouthful.
        remaining = round(1000 * m)
        for pulse in range(1, feeding_s // 30 + 1):
            remaining -= (remaining + 12) // 13
            remaining -= floor(pulse * 30 * oral) - floor((pulse - 1) * 30 * oral)
        assert remaining >= 0
        handling = (attack if hunt else 0) + feeding_s
        net = meal * (egram - y / 150) - (strike_g * y / 150 if hunt else 0)
        for replacement in [False, True]:
            # Adult provisioning budget per life, including charge exported to young.
            burden = (BUILD * 1000 * JUV * m + SEXUAL * capacity(JUV * m)) / life if replacement else 0
            energy_time = (net - (basal(m) + burden) * handling) / (basal(m) + cruise(m) + burden)
            mass_time = meal * life / (1000 * JUV * m) - handling if replacement else inf
            budget = min(energy_time, mass_time)
            # Search strip geometry, expected wait 1/(2 R v p H); p=1 is imposed.
            # Mouth contact: src/biomechanics_runtime.cpp:44-61; src/environment/feeding_system.cpp:733.
            # 4m equals corpse optical cap src/perception/raw_optics_geometry.cpp:368-374.
            for radius in (.20 * m**(1/3), 4.):
                threshold = 1 / (2 * radius * SPEED * budget) if budget > 0 else inf
                print(f'hunt={hunt} meal={meal}g replace={replacement} R={radius:.3f} '
                      f'search_budget={budget:.1f}s density_min={threshold:.6g}/m2')


def nitrogen():
    # src/environment/flora_v3.cpp:350-380,650-679; flora_v3.h:40-43,68-74,109-112
    # root for flora_v3.h: include/evolution/sim/environment/.
    mineral, carbon = 1_500_000, 4_000_000
    assert mineral - carbon // 4 == 500_000
    q = rate(M_REF, LEAF_Y, FIBRE)
    # A one-cell path: only the limiting demands change, including cases at zero C
    # and substrate exhaustion. Mineral return alone must never change fixation.
    for air in (0, 4, carbon):
        for carbon_demand in (1, carbon):
            base_n = air // 4 + 500_000
            fixed = min(air // 4, base_n, carbon_demand)
            for returned_n in (1, 32, mineral):
                assert min(air // 4, base_n + returned_n, carbon_demand) == fixed
            assert base_n - fixed - (air - 4 * fixed) // 4 == 500_000
    print('constant full-contact export scenario, inventory/flux in days')
    for animals in (50, 200, 400):
        day_flux = animals * q * 86400
        print(f'H={animals} nominal N={SIDE**2 * mineral / day_flux:.1f}d '
              f'C-equivalent={SIDE**2 * carbon / 4 / day_flux:.1f}d '
              f'900s export={animals*q*900:.0f} lots')
    print(f'large-pool half lives: litter={.5*log(.5)/log(.8):.3f}s '
          f'corpse={30*log(.5)/log(12/13):.1f}s')
    # Exact isolated decay recurrences: src/carcass_system.cpp:131-145; flora_v3.cpp:360-365.
    g, steps = round(1000*M_REF), 0
    while g:
        g -= (g + 12) // 13
        steps += 1
    print(f'isolated corpse gone after {steps} pulses')
    litter = 32  # one embryo worth of lots, flora_v3.h:34
    while litter >= 5:
        litter -= litter // 5
    assert litter == 4


if __name__ == '__main__':
    for m in (M_REF / 2, M_REF, M_REF * 2):  # chosen sensitivity scan
        q = rate(m, LEAF_Y, FIBRE)
        # Optimistic mass-only bound: at least adult_g - birth_g + birth_g; q increases with soma.
        floor_s = round(1000 * m) / q
        hold = 2 * (CROWN + .14 * m**(1/3)) * q  # maximum service on central flyby at SPEED=1
        # Density assay: 1 or 1/16 reachable stations per m², and an unlimited station.
        print(f'M={m:.3f}kg q={q:.3f} min duty={basal(m)/(q*(PLANT-LEAF_Y/150)):.3f} '
              f'mass floor={floor_s:.1f}s flyby service={hold:.2f}g '
              f'brood s [1/16,1,continuous]={[juvenile(m,d) for d in (1/16,1,inf)]}')
    print(f'ref founder coasting (basal only)={START*capacity(M_REF)/basal(M_REF,JUV*M_REF):.1f}s '
          f'newborn={SEXUAL*capacity(JUV*M_REF)/basal(JUV*M_REF):.1f}s')
    # Source stoichiometry above; balancing one adult from juvenile through full brood.
    g_per_s = 1000 * M_REF / (LIFETIME * M_REF**.25)
    print(f'reference whole-life intake floor={g_per_s:.3f} g/s; '
          f'per 100 g/s reachable renewal, at most {100/g_per_s:.1f} developing animals')
    for sites in (1/16, 1, inf):
        coarse = juvenile(M_REF, sites, step=1)
        fine = juvenile(M_REF, sites, step=1/16)
        assert coarse == fine or abs(coarse - fine) < 2
    print(f'600s required gut*fibre={1000/(12*600):.4f}; '
          f'900s required duty={1000*M_REF/(900*rate(M_REF, LEAF_Y, FIBRE)):.4f}; '
          f'construction={BUILD*1000*M_REF:.1f}J')
    # include/evolution/sim/environment/scent_field.h:53-57. Continuous still-air reduction.
    print(f'scent screening length={sqrt(2.05 * 20 / log(2)):.3f}m')
    predation()
    nitrogen()
