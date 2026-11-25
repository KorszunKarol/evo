"""Deterministic behavioral Hankel memory diagnostic for AffinityBrain cohorts."""
from __future__ import annotations

import argparse
import math
from pathlib import Path
import sys
from typing import Callable

import numpy as np

BENCHMARK_DIR = Path(__file__).resolve().parents[1] / "brain_benchmark"
sys.path.insert(0, str(BENCHMARK_DIR))
from behavioral_compression import _FlatTable, load_affinity_cohort

CURL_PAIRS = ((0, 1), (0, 2), (0, 3), (1, 2), (1, 3), (2, 3))
COHORT = Path(
    "/home/karolito/.t3/worktrees/evolution/t3-3271ca21-b235c44d8494072a/"
    ".local/oee/20261125T122943.623757Z_affinity_s3c/1/alive_genomes.cohort"
)


def effective_rank(matrix: np.ndarray) -> tuple[float, np.ndarray]:
    singular = np.linalg.svd(matrix, compute_uv=False)
    power = singular * singular
    total = float(power.sum())
    if total == 0.0:
        return 0.0, singular
    probabilities = power[power > 0.0] / total
    entropy = -float(np.sum(probabilities * np.log(probabilities)))
    return math.exp(entropy), singular


def memory_contrast(matrix: np.ndarray) -> float:
    return float(np.max(np.ptp(matrix, axis=0))) if matrix.size else 0.0


def hankel_matrix(
    pasts: list[tuple[float, ...]],
    futures: list[tuple[float, ...]],
    run: Callable[[tuple[float, ...]], float],
) -> np.ndarray:
    """Each run starts from zero state and the matrix records its final turn output."""
    return np.array(
        [[run(past + future) for future in futures] for past in pasts],
        dtype=np.float64,
    )


# Genuine L/R receptor pairs of the affinity input contract (sim/include/evolution/sim/brain_contract.h).
# Archived results before this fix fed ports 32/33 (air-plant R, air-meat L): two different odours.
SCENT_PORT_PAIRS = {
    "air-plant": (31, 32),  # ScentAirPlantL, ScentAirPlantR
    "air-meat": (33, 34),  # ScentAirMeatL, ScentAirMeatR
}


def scent_input(
    signed_scent: float, ports: tuple[int, int] = SCENT_PORT_PAIRS["air-plant"]
) -> np.ndarray:
    """A positive cue drives the left receptor, a negative one the right receptor of one pair."""
    left, right = ports
    values = np.zeros(42, dtype=np.float32)
    values[0] = 0.5
    values[1] = 0.8
    values[left] = max(signed_scent, 0.0)
    values[right] = max(-signed_scent, 0.0)
    return values


def deterministic_tanh(values: np.ndarray) -> np.ndarray:
    x = np.asarray(values, dtype=np.float32)
    x = np.where(np.isfinite(x), x, np.float32(0.0))
    x2 = x * x
    numerator = x * (np.float32(945.0) + x2 * (np.float32(105.0) + x2))
    denominator = np.float32(945.0) + x2 * (np.float32(420.0) + np.float32(15.0) * x2)
    result = np.clip(numerator / denominator, -1.0, 1.0)
    return np.where(x >= 4.5, 1.0, np.where(x <= -4.5, -1.0, result))


def affinity_runner(
    affinity: _FlatTable,
    dt: float = 0.05,
    scent_ports: tuple[int, int] = SCENT_PORT_PAIRS["air-plant"],
):
    n_in = min(affinity.scalar(0, "H", 41), 42)
    n_out = min(affinity.scalar(1, "H", 8), 8)
    n_pairs = min(affinity.scalar(2, "B", 6), 12)
    dim = min(max(affinity.scalar(3, "B", 8), 2), 8)
    theta = float(np.clip(affinity.scalar(4, "f", 0.52), 0.25, 2.0))
    n_hidden = 2 * n_pairs
    n_non_input = n_hidden + n_out
    n_total = n_in + n_hidden
    reflection_sign = np.array([1.0 if c < dim // 2 else -1.0 for c in range(dim)])

    tx = np.zeros((n_total, dim), dtype=np.float64)
    rx = np.zeros((n_non_input, dim), dtype=np.float64)
    biases = np.zeros(n_non_input, dtype=np.float64)
    taus = np.full(n_non_input, 0.15, dtype=np.float64)
    in_tx = np.asarray(affinity.vector(5, "f"), dtype=np.float64)
    hid_tx = np.asarray(affinity.vector(6, "f"), dtype=np.float64)
    hid_rx = np.asarray(affinity.vector(7, "f"), dtype=np.float64)
    hid_bias = np.asarray(affinity.vector(8, "f"), dtype=np.float64)
    hid_tau = np.asarray(affinity.vector(9, "f"), dtype=np.float64)
    out_rx = np.asarray(affinity.vector(10, "f"), dtype=np.float64)
    out_bias = np.asarray(affinity.vector(11, "f"), dtype=np.float64)
    out_tau = np.asarray(affinity.vector(12, "f"), dtype=np.float64)
    for i in range(n_in):
        if (i + 1) * dim <= in_tx.size:
            tx[i] = in_tx[i * dim : (i + 1) * dim]
    for pair in range(n_pairs):
        left, right = 2 * pair, 2 * pair + 1
        if (pair + 1) * dim <= hid_tx.size:
            tx[n_in + left] = hid_tx[pair * dim : (pair + 1) * dim]
            tx[n_in + right] = tx[n_in + left] * reflection_sign
        if (pair + 1) * dim <= hid_rx.size:
            rx[left] = hid_rx[pair * dim : (pair + 1) * dim]
            rx[right] = rx[left] * reflection_sign
        if pair < hid_bias.size:
            biases[left : right + 1] = hid_bias[pair]
        if pair < hid_tau.size:
            taus[left : right + 1] = max(0.03, float(hid_tau[pair]))
    for output in range(n_out):
        row = n_hidden + output
        if (output + 1) * dim <= out_rx.size:
            rx[row] = out_rx[output * dim : (output + 1) * dim]
        if output < out_bias.size:
            biases[row] = out_bias[output]
        if output < out_tau.size:
            taus[row] = max(0.03, float(out_tau[output]))
    if n_out > 1:
        biases[n_hidden + 1] = 0.0

    # Curl develops every receptor field as rx_eff = (I + J) rx, J skew and block diagonal on the
    # symmetric and antisymmetric channel halves (CompileFromView in brain_affinity.cpp).
    curl_sym = np.asarray(affinity.vector(21, "f"), dtype=np.float64)
    curl_anti = np.asarray(affinity.vector(22, "f"), dtype=np.float64)
    half = dim // 2
    curl = np.zeros((dim, dim), dtype=np.float64)
    for n, (a, b) in enumerate(CURL_PAIRS):
        if b >= half:
            continue
        s = float(np.clip(curl_sym[n], -2.0, 2.0)) if n < curl_sym.size else 0.0
        t = float(np.clip(curl_anti[n], -2.0, 2.0)) if n < curl_anti.size else 0.0
        curl[a, b], curl[b, a] = s, -s
        curl[a + half, b + half], curl[b + half, a + half] = t, -t
    if np.any(curl != 0.0):
        rx = rx + rx @ curl.T

    raw_terms = rx[:, None, :] * tx[None, :, :]
    raw = raw_terms.sum(axis=2)
    dominant_channel = np.abs(raw_terms).argmax(axis=2)
    weights_by_channel = np.zeros((dim, n_non_input, n_total), dtype=np.float64)
    for output in range(n_out):
        raw[n_hidden + output, n_in + n_hidden :] = 0.0
    base_genes = np.asarray(affinity.vector(15, "f"), dtype=np.float64)
    channel_base = np.ones(dim, dtype=np.float64)
    channel_base[: min(dim, base_genes.size)] = np.clip(base_genes[:dim], -1.0, 1.5)
    thresholded = np.sign(raw) * np.maximum(0.0, np.abs(raw) - theta)
    thresholded[np.abs(thresholded) <= 1e-6] = 0.0
    for channel in range(dim):
        weights_by_channel[channel] = np.where(
            dominant_channel == channel, thresholded, 0.0
        )

    mod_bias = np.zeros(4, dtype=np.float64)
    mod_tau = np.full(4, 1.2, dtype=np.float64)
    saved_mod_bias = np.asarray(affinity.vector(13, "f"), dtype=np.float64)
    saved_mod_tau = np.asarray(affinity.vector(14, "f"), dtype=np.float64)
    mod_bias[: min(4, saved_mod_bias.size)] = saved_mod_bias[:4]
    mod_tau[: min(4, saved_mod_tau.size)] = np.maximum(0.15, saved_mod_tau[:4])
    channel_u = np.zeros((dim, 4), dtype=np.float64)
    saved_channel_u = np.asarray(affinity.vector(16, "f"), dtype=np.float64)
    if saved_channel_u.size >= dim * 4:
        channel_u = np.clip(saved_channel_u[: dim * 4].reshape(dim, 4), -2.5, 2.5)
    channel_eta = np.zeros(dim, dtype=np.float64)
    saved_eta = np.asarray(affinity.vector(17, "f"), dtype=np.float64)
    channel_eta[: min(dim, saved_eta.size)] = np.clip(saved_eta[:dim], -3.0, 3.0)
    channel_lmod = np.zeros(dim, dtype=np.int64)
    saved_lmod = np.asarray(affinity.vector(18, "B"), dtype=np.int64)
    channel_lmod[: min(dim, saved_lmod.size)] = saved_lmod[:dim] % 4
    channel_lam = np.full(dim, 0.18, dtype=np.float64)
    saved_lam = np.asarray(affinity.vector(19, "f"), dtype=np.float64)
    channel_lam[: min(dim, saved_lam.size)] = np.clip(saved_lam[:dim], 0.02, 1.0)
    channel_tau_e = np.full(dim, 2.0, dtype=np.float64)
    saved_tau_e = np.asarray(affinity.vector(20, "f"), dtype=np.float64)
    channel_tau_e[: min(dim, saved_tau_e.size)] = np.clip(saved_tau_e[:dim], 0.2, 10.0)
    channel_active = np.abs(channel_eta) > 1e-5
    in_abs_tx = np.abs(tx[:n_in])
    alpha = 1.0 - np.exp(-dt / taus)
    mod_alpha = 1.0 - np.exp(-dt / mod_tau)
    eligibility_alpha = 1.0 - np.exp(-dt / channel_tau_e)
    plastic_decay = np.exp(-channel_lam * dt)

    def run(sequence: tuple[float, ...]) -> float:
        state = np.zeros(n_non_input, dtype=np.float64)
        mod = np.zeros(4, dtype=np.float64)
        eligibility = np.zeros(dim, dtype=np.float64)
        plastic_v = np.zeros(dim, dtype=np.float64)
        for cue in sequence:
            inputs = scent_input(cue, scent_ports).astype(np.float64)
            gains = np.clip(channel_base + channel_u @ mod + plastic_v, -2.0, 2.0)
            sources = np.concatenate((inputs[:n_in], state[:n_hidden]))
            drive = biases.copy()
            for channel in range(dim):
                drive += gains[channel] * (weights_by_channel[channel] @ sources)
            target = deterministic_tanh(np.clip(drive, -20.0, 20.0))
            state += alpha * (target - state)

            hunger = 1.0 - np.clip(inputs[0], 0.0, 1.0)
            thirst = 1.0 - np.clip(inputs[1], 0.0, 1.0)
            mod_target = deterministic_tanh(
                mod_bias + np.array([1.8 * hunger, 1.8 * thirst, 0.0, 0.0])
            )
            mod += mod_alpha * (mod_target - mod)
            if np.any(channel_active):
                presence = np.abs(inputs[:n_in]) @ in_abs_tx
                presence = deterministic_tanh(presence)
                eligibility += eligibility_alpha * (presence - eligibility)
                h = mod[channel_lmod] * eligibility
                plastic_v = plastic_decay * plastic_v + (
                    channel_eta * h / channel_lam
                ) * (1.0 - plastic_decay)
                plastic_v = np.clip(plastic_v, -2.5, 2.5)
        return float(state[n_hidden + 1])

    return run


def synthetic_fixtures() -> dict[str, dict[str, float]]:
    pasts = [(), (-1.0,), (1.0,), (-1.0, -1.0), (1.0, 1.0)]
    futures = [(-1.0, 0.0), (1.0, 0.0), (0.0, -1.0), (0.0, 1.0)]

    def stateless(sequence: tuple[float, ...]) -> float:
        return sequence[-1]

    def leaky(sequence: tuple[float, ...]) -> float:
        state = 0.0
        for cue in sequence:
            state = 0.65 * state + 0.35 * cue
        return math.tanh(state)

    def schur_delay(sequence: tuple[float, ...]) -> float:
        first = second = 0.0
        for cue in sequence:
            first, second = 0.2 * first + 0.8 * cue, 0.4 * second + 0.35 * first
        return math.tanh(second)

    fixtures = {}
    for name, runner in (
        ("stateless", stateless),
        ("leaky_integrator", leaky),
        ("nonnormal_schur_delay", schur_delay),
    ):
        matrix = hankel_matrix(pasts, futures, runner)
        rank, _ = effective_rank(matrix)
        fixtures[name] = {"eff_rank": rank, "mem_contrast": memory_contrast(matrix)}
    return fixtures


def load_cohort_affinity_tables(path: Path):
    brains = load_affinity_cohort(path)
    data = path.read_bytes()
    count = int.from_bytes(data[12:20], "little")
    offset = 20
    records = []
    for _ in range(count):
        genome_id = int.from_bytes(data[offset : offset + 8], "little")
        size = int.from_bytes(data[offset + 8 : offset + 16], "little")
        offset += 16
        genome_data = data[offset : offset + size]
        offset += size
        genome = _FlatTable(genome_data, int.from_bytes(genome_data[:4], "little"))
        if genome.scalar(7, "B") != 3:
            continue
        affinity = genome.table(20)
        if affinity is None:
            continue
        records.append((genome_id, affinity))
    by_id = {gid: affinity for gid, affinity in records}
    return [(brain, by_id[brain[0]]) for brain in brains]


def run_cohort(
    path: Path,
    limit: int = 100,
    scent_ports: tuple[int, int] = SCENT_PORT_PAIRS["air-plant"],
) -> dict[str, object]:
    candidates = load_cohort_affinity_tables(path)
    if not candidates:
        raise ValueError(f"no AffinityBrain genomes found in {path}")
    rng = np.random.default_rng(20261125)
    selected = np.sort(rng.choice(len(candidates), size=min(limit, len(candidates)), replace=False))
    pasts = [(), (-1.0,), (1.0,), (-1.0, 1.0), (1.0, -1.0), (-1.0, -1.0), (1.0, 1.0)]
    futures = [
        (left, right, last)
        for left, right, last in (
            (0.0, 0.0, -1.0),
            (0.0, 0.0, 1.0),
            (-1.0, 0.0, 0.0),
            (1.0, 0.0, 0.0),
            (0.0, -1.0, 0.0),
            (0.0, 1.0, 0.0),
            (-1.0, 1.0, 0.0),
            (1.0, -1.0, 0.0),
        )
    ]
    ranks, contrasts, spectra = [], [], []
    for index in selected:
        _, affinity = candidates[int(index)]
        matrix = hankel_matrix(pasts, futures, affinity_runner(affinity, scent_ports=scent_ports))
        rank, singular = effective_rank(matrix)
        ranks.append(rank)
        contrasts.append(memory_contrast(matrix))
        spectra.append(singular)
    spectral_array = np.stack(spectra)
    return {
        "cohort_affinity_brains": len(candidates),
        "sampled": len(selected),
        "eff_rank": summary(np.asarray(ranks)),
        "mem_contrast": summary(np.asarray(contrasts)),
        "singular_values_median": np.median(spectral_array, axis=0).tolist(),
        "singular_values_mean": np.mean(spectral_array, axis=0).tolist(),
    }


def summary(values: np.ndarray) -> dict[str, float]:
    return {
        "min": float(values.min()),
        "median": float(np.median(values)),
        "q25": float(np.quantile(values, 0.25)),
        "q75": float(np.quantile(values, 0.75)),
        "mean": float(values.mean()),
        "max": float(values.max()),
        "fraction_positive": float(np.count_nonzero(values > 1e-10) / values.size),
    }


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cohort", type=Path, default=COHORT)
    parser.add_argument("--limit", type=int, default=100)
    parser.add_argument(
        "--scent-pair",
        choices=sorted(SCENT_PORT_PAIRS),
        default="air-plant",
        help="receptor pair the signed scent cue drives",
    )
    args = parser.parse_args()

    fixtures = synthetic_fixtures()
    stateless = fixtures["stateless"]
    leaky = fixtures["leaky_integrator"]
    delay = fixtures["nonnormal_schur_delay"]
    assert stateless["eff_rank"] == 1.0 and stateless["mem_contrast"] == 0.0
    assert leaky["eff_rank"] > 1.0 and leaky["mem_contrast"] > 0.0
    assert delay["eff_rank"] > leaky["eff_rank"] and delay["mem_contrast"] > 0.0
    print("fixtures", fixtures)
    ports = SCENT_PORT_PAIRS[args.scent_pair]
    print("scent ports", args.scent_pair, ports)
    print("cohort", run_cohort(args.cohort, args.limit, ports))


if __name__ == "__main__":
    main()
