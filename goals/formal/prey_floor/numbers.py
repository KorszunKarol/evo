#!/usr/bin/env python3
"""Evaluate the conditional Poisson bound and the closed-cohort transient cap."""

import argparse
import math
from dataclasses import dataclass
from typing import Callable


TICKS_PER_SECOND = 60
SECONDS_PER_MINUTE = 60
MAX_LIFETIME = 900  # Product scenario, sim/src/scenario_registry.cpp.
CONVERSION_CEILING = 0.9
FEED_RATE_CEILING = 20.3  # 14 EU/s times the maximum mouth multiplier of 1.45.
FOUNDER_PREY_CAPACITY = 71.0
MEASURED_ATTACK_SLOPE = 0.016  # Kills per predator-minute per prey.


@dataclass(frozen=True)
class Predator:
    label: str
    basal: float
    top_speed: float
    reach: float
    conversion: float
    capacity: float
    cooldown: float
    healthy_hits: int
    matched_prey_capacity: float

    @property
    def mass(self) -> float:
        # These arena adults use the phenotype-builder capacity of 140 EU/kg.
        return self.capacity / 140.0

    @property
    def cooldown_ticks(self) -> int:
        return math.ceil(self.cooldown * TICKS_PER_SECOND)


# analysis/predation_arena2/diagnostics.json, runs/C2_k1_p3_d4_w1 and
# runs/C2_k1_p1_d4_w1. Matching healthy hit counts are ceil(HP / damage per hit).
PREDATORS = (
    Predator(
        label="Small (pair 3)",
        basal=0.1279909772157112,
        top_speed=5.176747210477712,
        reach=1.5,
        conversion=0.7493470162153244,
        capacity=70.0,
        cooldown=0.7008706450462341,
        healthy_hits=9,
        matched_prey_capacity=103.48154067993164,
    ),
    Predator(
        label="Large (pair 1)",
        basal=0.0971487235712543,
        top_speed=12.0,
        reach=2.4778195977211,
        conversion=0.7495266079902648,
        capacity=440.57323455810547,
        cooldown=0.7006311893463135,
        healthy_hits=4,
        matched_prey_capacity=70.0,
    ),
)


def carcass_yield(capacity: float, conversion: float, *, paid_tissue: bool) -> float:
    gut = 0.35 * capacity
    tissue = 35.0 * capacity / 140.0 if paid_tissue else 0.0
    return conversion * (capacity + gut + tissue)


def encounter_fraction(
    speed: float, radius: float, prey_speed: float, area: float, epoch: float
) -> float:
    """Return q_area(v) * epoch / A, the cap on discovery per prey per epoch."""
    return min(1.0, (math.pi * radius * radius + 2.0 * (speed + prey_speed) * radius * epoch) / area)


def last_feasible(high: float, condition: Callable[[float], bool]) -> float:
    """Return the upper end of a closed interval cut out by a monotone condition."""
    if condition(high):
        return high
    low = 0.0
    for _ in range(60):
        middle = (low + high) / 2.0
        if condition(middle):
            low = middle
        else:
            high = middle
    return low


def certified_floor(
    predator: Predator,
    radius: float,
    prey_speed: float,
    area: float,
    epoch: float,
    yield_per_kill: float,
    *,
    tick_rounded: bool = True,
) -> tuple[float, float]:
    """Return the necessary mean count and the minimizing speed in m/s."""
    cruise = max(0.2, 0.45 * predator.top_speed)
    transport = min(8.0, max(0.2, (1.0 / 1.13) * (predator.mass / 1.573) ** 0.68))
    delta = predator.cooldown_ticks / TICKS_PER_SECOND if tick_rounded else predator.cooldown
    income_cap = min(yield_per_kill / delta, CONVERSION_CEILING * FEED_RATE_CEILING)

    def upkeep(speed: float) -> float:
        pace = speed / cruise
        sprint = max(0.0, pace - 1.0)
        return predator.basal * (1.0 + transport * pace * (1.0 + 3.0 * sprint**2))

    if upkeep(0.0) > income_cap:
        return math.inf, 0.0
    max_speed = last_feasible(predator.top_speed, lambda speed: upkeep(speed) <= income_cap)

    def fraction(speed: float) -> float:
        return encounter_fraction(speed, radius, prey_speed, area, epoch)

    if fraction(0.0) >= 1.0:
        return epoch * upkeep(0.0) / yield_per_kill, 0.0

    # Once the search area saturates, movement adds cost at a fixed encounter cap.
    search_limit = last_feasible(max_speed, lambda speed: fraction(speed) < 1.0)

    def objective(speed: float) -> float:
        return epoch * upkeep(speed) / yield_per_kill / fraction(speed)

    # Before saturation the denominator is proportional to speed + intercept.
    # The derivative numerator u' * (speed + intercept) - u is nondecreasing by
    # convexity of u. It is constant below cruise and continuous at cruise.
    intercept = prey_speed + 0.5 * math.pi * radius / epoch

    def decreasing(speed: float) -> bool:
        pace = speed / cruise
        sprint = max(0.0, pace - 1.0)
        slope = predator.basal * transport / cruise * (1.0 + 3.0 * sprint**2 + 6.0 * pace * sprint)
        return slope * (speed + intercept) <= upkeep(speed)

    candidates = [0.0, search_limit, min(cruise, search_limit)]
    if decreasing(0.0):
        candidates.append(last_feasible(search_limit, decreasing))
    best_speed = min(candidates, key=objective)
    return objective(best_speed), best_speed


def transient_cap(
    predator: Predator, count: int, capacity: float, prey_count: int, *, matched: bool
) -> tuple[int, int]:
    """Return the attack-hit and kill caps in the closed no-subsidy cohort."""
    h = predator.healthy_hits if matched else 1
    prey_capacity = predator.matched_prey_capacity if matched else FOUNDER_PREY_CAPACITY
    yield_per_kill = carcass_yield(prey_capacity, CONVERSION_CEILING, paid_tissue=True)
    ticks_per_lifetime = MAX_LIFETIME * TICKS_PER_SECOND
    lifetime_cap = count * (1 + ticks_per_lifetime // predator.cooldown_ticks)
    # Use integer ratios so a nearly integral energy budget cannot round up a hit.
    reserve_num, reserve_den = capacity.as_integer_ratio()
    meal_num, meal_den = yield_per_kill.as_integer_ratio()
    basal_num, basal_den = predator.basal.as_integer_ratio()
    energy_num = count * reserve_num * meal_den + prey_count * meal_num * reserve_den
    energy_den = reserve_den * meal_den
    interval_num = basal_num * predator.cooldown_ticks
    interval_den = basal_den * TICKS_PER_SECOND
    funded_intervals = (energy_num * interval_den) // (energy_den * interval_num)
    hit_cap = min(lifetime_cap, count + funded_intervals)
    return hit_cap, min(prey_count, hit_cap // h)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--range", dest="ranges", type=float, nargs="+", default=[8.0, 20.0, 64.0],
                        metavar="R", help="detection radii in m (default: 8 20 64)")
    parser.add_argument("--reach", type=float, help="replace both bodies' attack reach, 1.5 to 5 m")
    parser.add_argument("--prey-speed", type=float, default=12.0, help="prey speed cap in m/s (default: 12)")
    parser.add_argument("--area", type=float, default=25600.0, help="square map area in m² (default: 25600)")
    parser.add_argument("--epoch", type=float, default=60.0, help="independent batch period in s (default: 60)")
    parser.add_argument("--prey-count", type=int, default=43, help="initial count for the transient (default: 43)")
    parser.add_argument("--continuous-cooldown", action="store_true",
                        help="use real cooldowns in the break-even bound (transient keeps tick rounding)")
    args = parser.parse_args()
    if not all(math.isfinite(r) and r >= 0.0 for r in args.ranges):
        parser.error("--range requires finite nonnegative radii")
    if args.reach is not None and not 1.5 <= args.reach <= 5.0:
        parser.error("--reach must lie in [1.5, 5]")
    if not 0.0 <= args.prey_speed <= 12.0:
        parser.error("--prey-speed must lie in [0, 12]")
    if not math.isfinite(args.area) or args.area <= 0.0:
        parser.error("--area must be finite and positive")
    if not math.isfinite(args.epoch) or args.epoch <= 0.0:
        parser.error("--epoch must be finite and positive")
    if args.prey_count < 1:
        parser.error("--prey-count must be at least 1")

    paid_yield = carcass_yield(FOUNDER_PREY_CAPACITY, CONVERSION_CEILING, paid_tissue=True)
    free_yield = carcass_yield(FOUNDER_PREY_CAPACITY, CONVERSION_CEILING, paid_tissue=False)
    print(f"Square area {args.area:g} m², independent Poisson batches every {args.epoch:g} s, "
          f"prey speed cap {args.prey_speed:g} m/s")
    print("Break-even uses real cooldowns." if args.continuous_cooldown
          else "Break-even uses cooldowns rounded up to a whole tick.")
    print("H_cert is a necessary mean prey count for break-even under these assumptions. "
          "The measured H* is an ecological estimate.")
    print(f"Carcass caps for 71 EU prey at 90% conversion are {paid_yield:g} EU with tissue "
          f"and {free_yield:g} EU without. The geometry uses s = max(R, reach).")
    print(f"Measured attack slope {MEASURED_ATTACK_SLOPE:g} kills per predator-minute per prey, "
          f"giving H* ≈ {12.0 / (17.5 * MEASURED_ATTACK_SLOPE):.3g} at u=12 EU/min and w=17.5 EU. "
          "The ruling gives about 25–95 prey across runs.")
    tick_rounded = not args.continuous_cooldown
    for predator in PREDATORS:
        reach = predator.reach if args.reach is None else args.reach
        print(f"\n{predator.label} | m≈{predator.mass:.4f} kg, b={predator.basal:.6f} EU/s, "
              f"Vp={predator.top_speed:.4f} m/s, r={reach:.4f} m, c={predator.conversion:.5f}, "
              f"C={predator.capacity:.2f} EU, δ={predator.cooldown:.7f} s ({predator.cooldown_ticks} ticks)")
        print("R (m)    H_cert tissue   no tissue  body c+tissue  v*(m/s)  area slope  constant-loss H_cert range")
        body_yield = carcass_yield(FOUNDER_PREY_CAPACITY, predator.conversion, paid_tissue=True)
        for detection in args.ranges:
            radius = max(detection, reach)
            params = (predator, radius, args.prey_speed, args.area, args.epoch)
            physical, speed = certified_floor(*params, paid_yield, tick_rounded=tick_rounded)
            no_tissue, _ = certified_floor(*params, free_yield, tick_rounded=tick_rounded)
            body_conversion, _ = certified_floor(*params, body_yield, tick_rounded=tick_rounded)
            area_slope = SECONDS_PER_MINUTE / args.epoch * encounter_fraction(speed, *params[1:])
            free_slope = SECONDS_PER_MINUTE / args.epoch * encounter_fraction(predator.top_speed, *params[1:])
            lower = 10.0 / (19.0 * free_slope)
            upper = 14.0 / (10.0 * free_slope)
            central = 12.0 / (17.5 * free_slope)
            print(f"{detection:5g}    {physical:13.6g}   {no_tissue:9.6g}   {body_conversion:13.6g}"
                  f"  {speed:7.4f}  {area_slope:10.5f}  [{lower:.5g}, {upper:.5g}] (central {central:.5g})")

    print("\nThe sensitivity uses 10–14 EU/min total loss and 10–19 EU per kill "
          "with free choice of speed. Area slope is kills per predator-minute per prey before service caps.")
    print(f"\nClosed-cohort kill caps for H0={args.prey_count}, no births, no other energy inputs, "
          f"{MAX_LIFETIME} s lifetime ceiling.")
    for predator in PREDATORS:
        print(f"{predator.label} | entries are h=1 / matching healthy h={predator.healthy_hits} kill caps")
        print(f"P        C=200 EU        C=640 EU        C={predator.capacity:.2f} EU (body)")
        for count in (10, 20, 30, 40, 50):
            entries = []
            for capacity in (200.0, 640.0, predator.capacity):
                _, wounded = transient_cap(predator, count, capacity, args.prey_count, matched=False)
                _, healthy = transient_cap(predator, count, capacity, args.prey_count, matched=True)
                entries.append(f"{wounded}/{healthy}")
            print(f"{count:2}  " + "".join(f"{entry:>16}" for entry in entries))
    print("A cap equal to H0 leaves complete removal consistent with the inequality. "
          "The healthy column uses the matching prey's capacity and fixed per-hit damage.")


if __name__ == "__main__":
    main()
