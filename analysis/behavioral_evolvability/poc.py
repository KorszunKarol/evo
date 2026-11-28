"""Run the small-N experiment using the checked-in C++ brain kernels, on Linux."""
import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import subprocess
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
CALIBRATION = 17
HOLDOUT = (11009, 11201, 11429, 11601, 11801, 12011)
ARMS = ("baseline", "mouth", "tail", "both", "no_decay", "sham_port")


def once(source, old, new):
    if source.count(old) != 1:
        raise RuntimeError(f"Production anchor changed: {old}")
    return source.replace(old, new)


def build(fd):
    # Extend the contract only in this translation unit. Control brains retain exactly
    # 42 inputs in development, mutation, eligibility and the count of developed edges.
    def read(name):
        return (ROOT / name).read_text().replace("#pragma once\n", "")

    contract = read("sim/include/evolution/sim/brain_contract.h")
    contract = once(contract, "kBilateralInputCount = 42", "kBilateralInputCount = 43")
    contract = once(contract, "{41, +1.0f, 0},", "{41, +1.0f, 0}, {42, +1.0f, 0},")
    contract = once(contract, '"wind_fwd", "wind_lat", "prey_in_reach",',
                    '"wind_fwd", "wind_lat", "prey_in_reach", "mouth_purchase",')
    header = read("sim/include/evolution/genetics/brain_affinity.h")
    header = once(header, '#include "evolution/sim/brain_contract.h"', '')
    brain = read("sim/src/genetics/brain_affinity.cpp")
    brain = once(brain, '#include "evolution/genetics/brain_affinity.h"',
                 "static thread_local bool use_tail_mutation = false, disable_decay = false;")
    brain = once(brain, "if (b.input_count < sim::kBilateralInputCount) b.input_count = sim::kBilateralInputCount;",
                 "if (b.input_count < 42) b.input_count = 42;")
    brain = once(brain, "b.input_count = sim::kBilateralInputCount;", "b.input_count = 42;")
    brain = once(brain, "rng.next_unit() < p_in", "rng.next_unit() < p_in / (use_tail_mutation ? 4 : 1)")
    brain = once(brain, "b.in_tx[i * dim + c] + static_cast<float>(rng.normal(0.0, sig))",
                 "b.in_tx[i * dim + c] + static_cast<float>(rng.normal(0.0, sig * (use_tail_mutation ? 2 : 1)))")
    brain = once(brain, "static_cast<float>(0.04 * rs * ss)", "static_cast<float>(disable_decay ? 0 : 0.04 * rs * ss)")
    if "set_out(sim::OutputPort::Brake, 0, 1.25f)" not in brain:
        raise RuntimeError("The Phase 1 founder must be available")
    code = "\n".join((contract, header, brain, read("sim/src/genetics/rng.cpp"),
                      read("sim/src/perception/raw_optics.cpp"), (HERE / "arena.cpp").read_text()))
    tree = ROOT / "build/linux-dev-fast"
    cmd = ["g++", "-pipe", "-w", "-std=c++20", "-O2", "-ffp-contract=off", "-fopenmp",
           "-I", str(ROOT / "sim/include"), "-I", str(tree / "generated/genome"),
           "-I", str(tree / "_deps/flatbuffers-src/include"), "-x", "c++", "-",
           "-o", f"/proc/self/fd/{fd}"]
    subprocess.run(cmd, input=code, text=True, check=True, pass_fds=(fd,),
                   env={**os.environ, "TMPDIR": str(HERE)})


def experiment(fd, seed, arm, workers):
    result = subprocess.check_output([f"/proc/self/fd/{fd}", str(seed), str(arm), str(workers)],
                                     pass_fds=(fd,), text=True, env={**os.environ, "OMP_DYNAMIC": "FALSE"})
    return [json.loads(line) for line in result.splitlines()]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--calibrate", action="store_true")
    args = parser.parse_args()
    start = time.monotonic()
    fd = os.memfd_create("affinity-arena")
    try:
        build(fd)
        calibration = experiment(fd, CALIBRATION, 0, 1)
        print(json.dumps({"calibration": calibration}), flush=True)
        print(json.dumps({"abundant_calibration": experiment(fd, CALIBRATION, 8, 1)}), flush=True)
        if args.calibrate:
            return
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
            futures = [(seed, arm, pool.submit(experiment, fd, seed, arm, 1))
                       for seed in HOLDOUT for arm in range(len(ARMS))]
            rows = {}
            for seed, arm, future in futures:
                rows[seed, arm] = future.result()
                print(json.dumps({"seed": seed, "arm": ARMS[arm], "runs": rows[seed, arm]}))
        for seed in HOLDOUT:
            for arm in range(4):
                assert rows[seed, arm] == experiment(fd, seed, arm, 4)
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
            futures = [(seed+20000, arm, pool.submit(experiment, fd, seed+20000, 8+arm, 1))
                       for seed in HOLDOUT for arm in range(4)]
            abundant = {}
            for seed, arm, future in futures:
                abundant[seed, arm] = future.result()
                print(json.dumps({"abundant_seed": seed, "arm": ARMS[arm], "runs": abundant[seed, arm]}))
        for (seed, arm), result in abundant.items():
            assert result == experiment(fd, seed, 8+arm, 4)
        from accessibility import certificates
        print(json.dumps({"accessibility": certificates()}))
        print(json.dumps({"worker_parity": {"sparse": HOLDOUT, "dense": [s+20000 for s in HOLDOUT],
                                             "arms": ARMS[:4]}, "seconds": time.monotonic() - start}))
    finally:
        os.close(fd)


if __name__ == "__main__":
    main()
