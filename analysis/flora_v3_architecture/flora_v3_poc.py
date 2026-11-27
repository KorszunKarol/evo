#!/usr/bin/env python3
"""Build and measure the C++ ecology kernel. Requires Linux, Python 3.8+, g++ and OpenMP."""
import csv
import os
from pathlib import Path
import statistics
import subprocess
import sys
import time


def summarize(output):
    records = csv.DictReader(line for line in output.splitlines()
                             if line.startswith(("seed,", "740")))
    pairs = {}
    for row in records:
        pairs.setdefault(row["seed"], {})[row["mode"]] = {
            field: float(value) for field, value in row.items()
            if field not in ("seed", "mode", "digest")
        }
    if not pairs:
        return
    assert len(pairs) == 6 and all(len(group) == 5 for group in pairs.values())
    for group in pairs.values():
        for row in group.values():
            row["sorting"] = row["dry_locus"] - row["shade_locus"]
            row["pulp_recruit_pct"] = 100 * row["fruit_births"] / row["births"]
    for mode, metric, sign in (
        ("local", "tall", -1), ("local", "nn_m", 1), ("local", "overhead", 1),
        ("flat_lma", "sorting", 1), ("ungrazed", "basal_grazed", 1),
        ("ungrazed", "floor_m", 1), ("ungrazed", "meadow", 1),
        ("no_transport", "pulp_recruit_pct", 1),
    ):
        deltas = [group["full"][metric] - group[mode][metric] for group in pairs.values()]
        wins = sum(d * sign > 0 for d in deltas)
        ties = deltas.count(0)
        print(f"paired full-minus-{mode} {metric} mean={statistics.mean(deltas):.5f}"
              f" predicted_sign={wins}/6 ties={ties} criterion={'pass' if wins >= 5 else 'miss'}")
    full = [group["full"] for group in pairs.values()]
    print("actual_NN_4_to_8m", sum(4 <= row["nn_m"] <= 8 for row in full), "/ 6")
    print("all_5_form_proxies", sum(all(row[k] > 0 for k in ("meadow", "fern", "shrub", "broad", "needle"))
                                     for row in full), "/ 6")
    print("projected_low_LAI_below_0.5_under_tall_range",
          *(f"{fn(row['clear_projected'] / row['overhead'] for row in full):.4f}" for fn in (min, max)))


def main():
    directory = Path(__file__).resolve().parent
    started = time.monotonic()
    # The binary stays in anonymous memory. Compiler scratch is confined to this
    # directory. Reproduction leaves the source tree and previous results intact.
    fd = os.memfd_create("flora3")
    try:
        binary = f"/proc/{os.getpid()}/fd/{fd}"
        env = dict(os.environ, TMPDIR=str(directory), OMP_DYNAMIC="FALSE")
        subprocess.run(["g++", "-std=c++20", "-O2", "-pipe", "-fopenmp", "-Wall", "-Wextra",
                        "bench.cpp", "-o", binary], cwd=directory, env=env, check=True)
        result = subprocess.run([binary, *sys.argv[1:]], cwd=directory, env=env,
                                check=True, stdout=subprocess.PIPE, text=True)
    finally:
        os.close(fd)
    print(result.stdout, end="")
    summarize(result.stdout)
    print(f"compile_and_run_seconds={time.monotonic()-started:.3f}")


if __name__ == "__main__":
    main()
