"""Matched sexual optics experiments and exact finite-bout checks. Linux, Python 3, C++20."""
import math
import os
import subprocess
import sys
import time
from fractions import Fraction as Q
from functools import lru_cache
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SEEDS = (149, 283, 419, 557, 683, 821)
SPEC = ("optical", "equal", "flat")
WARN = ("learn", "reset", "lethal", "one_frame", "life_9", "visit_reset", "no_gland")
SPEC_COLUMNS = """founder_tails mean_n low high home mixed_encounters cross_births
    garden_within garden_cross foreign f1_breeders bc_breeders all_breeders low_recovery
    high_recovery final_n in_band marker_breeders assigned_fraction restored_within
    restored_cross garden_within_pairs garden_cross_pairs min_n max_n""".split()
WARN_COLUMNS = """original_at_72 mean_n mean_hunters high_upper high_lower original_at_end
    high_lower_at_end lower_at_end model_visits model_deaths cryptic_def_visits cryptic_def_deaths
    mimic_visits mimic_deaths cryptic_edible_visits cryptic_edible_deaths hunter_births
    final_hunters mean_prey in_band mean_lower_coat exact_metamers full_TV green_TV min_n max_n
    upper_censuses lower_censuses low_start_mimics high_start_mimics low_start_models high_start_models""".split()


def naive_visit(green, frames=7, horizon=64):
    """P(survive with j releases) coefficients before multiplying by release-survival ** j."""
    red, touch = Q(31, 256), Q(26, 100)
    masks = ((0, (1-red)*(1-green)), (1, red*(1-green)),
             (2, (1-red)*green), (3, red*green))

    @lru_cache(None)
    def visit(left, doses, red_ttl, green_ttl):
        if left == 0:
            return tuple(Q(j == 2-doses) for j in range(3))
        coef = [Q(0)]*3
        aversive = int(red_ttl>0) + 2*int(green_ttl>0)
        aged = (max(0, red_ttl-1), max(0, green_ttl-1))
        for mask, chance in masks:
            attacks = (0 if mask & aversive else 1) if mask else touch
            skip = visit(left-1, doses, *aged)
            for j in range(3):
                coef[j] += chance*(1-attacks)*skip[j]
            if doses and attacks:
                ttl = max(0, min(horizon-1, left-1))
                release = visit(left-1, doses-1, ttl if mask&1 else aged[0],
                                ttl if mask&2 else aged[1])
                for j in range(3):
                    coef[j] += chance*attacks*release[j]
        return tuple(coef)
    return visit(frames, 2, 0, 0)


def theory():
    def survival(coef, release):
        return sum(v*release**j for j, v in enumerate(coef))

    r = Q(96, 100)
    crypt, signal = (naive_visit(g) for g in (Q(0), Q(78, 100)))
    delta = [b-a for a, b in zip(crypt, signal)]
    roots = sorted(((-float(delta[1])+s*math.sqrt(float(delta[1]**2-4*delta[2]*delta[0])))
                    /(2*float(delta[2]))) for s in (-1, 1))
    assert len([x for x in roots if 0 < x < 1]) == 1
    assert survival(signal, 0) < survival(crypt, 0) and survival(signal, r) > survival(crypt, r)
    print("naive seven-frame signal-minus-cryptic survival polynomial",
          *[f"{float(x):+.8f}" for x in delta], "roots", *[f"{x:.7f}" for x in roots])
    for enabled in (True, False):
        for frames in (1, 7):
            coef = [naive_visit(g, frames, 64 if enabled else 0) for g in (Q(0), Q(78, 100))]
            rates = [survival(c, r) for c in coef]
            doses = [sum(j*v*r**j for j, v in enumerate(c)) for c in coef]
            print("memory frames", int(enabled), frames, "cryptic/signaled survival",
                  *[round(float(x), 7) for x in rates], "surviving released doses",
                  *[round(float(x), 7) for x in doses])
            if frames == 7 and not enabled:
                assert rates[0] > rates[1]
    horizon_gap = [float(survival(naive_visit(Q(78,100), horizon=h),r)
                        - survival(naive_visit(Q(0), horizon=h),r)) for h in range(1,9)]
    print("naive warning advantage, horizon 1..8 frames", *[round(x, 6) for x in horizon_gap])
    acceptance = sum(math.comb(4, j)*.78**j*.22**(4-j) for j in (0, 1))**2
    n, k, cells, bouts = 12, 5, 3, 16
    paired = 1-cells*(1-(1-2/cells)**n)/(2*n)
    h = paired*k/(n-1)
    critical = 1-.5**(1/bouts)
    print("saturated mutual acceptance k=1", f"{acceptance:.9f}",
          "funded-litter critical hazard", f"{critical:.8f}",
          "n=12 same peers=5 pair hazard", f"{h:.8f}")
    assert 0 < acceptance < .01 and h > critical and 0 < critical
    assert Q(6, 14) == Q(3, 7)


def suite(seeds):
    fd = os.memfd_create("sexual-optics")
    binary = f"/proc/self/fd/{fd}"
    try:
        subprocess.run(["c++", "-std=c++20", "-O2", "-pipe", "-ffp-contract=off",
                        "-pthread", "-Wall", "-Wextra", str(ROOT / "speciation_arena.cpp"),
                        "-o", binary], pass_fds=(fd,), env={**os.environ, "TMPDIR": str(ROOT)},
                       check=True)

        def run(args):
            return subprocess.check_output([binary, *map(str, args)], pass_fds=(fd,), text=True)

        result = run(seeds)
        width = len(SPEC)+len(WARN)+4
        assert run(seeds[:1]) == "".join(result.splitlines(keepends=True)[:width])
        assert len(result.splitlines()) == width*len(seeds)
        print("S seed treatment", *SPEC_COLUMNS)
        print("W seed treatment", *WARN_COLUMNS)
        print("P seed upper_access_percent low_start_edible low_start_models low_start_edible_n "
              "high_start_edible high_start_models high_start_edible_n")
        for row in result.splitlines():
            tag, seed, treatment, *values = row.split()
            if tag == "P":
                print(row)
                continue
            names, columns = (SPEC, SPEC_COLUMNS) if tag == "S" else (WARN, WARN_COLUMNS)
            assert len(values) == len(columns)
            print(tag, seed, names[int(treatment)], *values)
        print("B accepted_of_3600 shifted_blue_event_TV_lower_bound")
        print("F defended_percent model_death mimic_death")
        print("R treatment singleton_survived_of_48 doubled_of_48 final_carriers_summed")
        print("D treatment naive_cryptic_survival naive_signal_survival")
        checks = run(["checks"])
        for row in checks.splitlines():
            if row.startswith("D "):
                _, mode, *measurements = row.split()
                s = 0 if mode == "2" else Q(96, 100)
                for green, actual in zip((Q(0), Q(78, 100)), measurements):
                    coef = naive_visit(green, horizon=0 if mode == "1" else 64)
                    prediction = sum(v*s**j for j, v in enumerate(coef))
                    assert abs(float(actual)-float(prediction)) < .012, (row, prediction)
        print(checks, end="")
    finally:
        os.close(fd)


if __name__ == "__main__":
    start = time.monotonic()
    theory()
    suite(tuple(map(int, sys.argv[1:])) or SEEDS)
    print(f"elapsed {time.monotonic()-start:.2f} s")
