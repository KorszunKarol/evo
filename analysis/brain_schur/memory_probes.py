#!/usr/bin/env python3
"""Standalone AffinityBrain memory and odd-mode diagnostic for EVOGCOH1 cohorts."""
from __future__ import annotations

import argparse
import json
import math
from pathlib import Path
import struct
import sys

import numpy as np

PORTS = 42
OUTPUTS = 8
CURL_PAIRS = ((0, 1), (0, 2), (0, 3), (1, 2), (1, 3), (2, 3))


class FlatTable:
    def __init__(self, data: bytes, pos: int):
        self.data = data
        self.pos = pos

    def field(self, index: int):
        vtable = self.pos - struct.unpack_from("<i", self.data, self.pos)[0]
        size = struct.unpack_from("<H", self.data, vtable)[0]
        offset = struct.unpack_from("<H", self.data, vtable + 4 + index * 2)[0] if 4 + index * 2 < size else 0
        return self.pos + offset if offset else None

    def scalar(self, index: int, fmt: str, default=0):
        pos = self.field(index)
        return struct.unpack_from("<" + fmt, self.data, pos)[0] if pos is not None else default

    def table(self, index: int):
        pos = self.field(index)
        return FlatTable(self.data, pos + struct.unpack_from("<I", self.data, pos)[0]) if pos is not None else None

    def vector(self, index: int, fmt: str = "f"):
        pos = self.field(index)
        if pos is None:
            return []
        start = pos + struct.unpack_from("<I", self.data, pos)[0]
        length = struct.unpack_from("<I", self.data, start)[0]
        if not length:
            return []
        return list(struct.unpack_from("<" + fmt * length, self.data, start + 4))


def tanh(x: np.ndarray | float):
    a = np.asarray(x, dtype=np.float64)
    x2 = a * a
    value = a * (945.0 + x2 * (105.0 + x2)) / (945.0 + x2 * (420.0 + 15.0 * x2))
    value = np.clip(value, -1.0, 1.0)
    return np.where(a >= 4.5, 1.0, np.where(a <= -4.5, -1.0, value))


def decay_alpha(dt: float, tau: np.ndarray | float):
    return -np.expm1(-dt / tau)


class Brain:
    def __init__(self, affinity: FlatTable, curl_enabled: bool):
        self.n_in = min(affinity.scalar(0, "H", 42), PORTS)
        self.n_out = min(affinity.scalar(1, "H", OUTPUTS), OUTPUTS)
        self.n_pairs = min(affinity.scalar(2, "B", 6), 12)
        self.dim = min(max(affinity.scalar(3, "B", 8), 2), 8)
        self.n_hidden = 2 * self.n_pairs
        self.n_noninput = self.n_hidden + self.n_out
        self.theta = float(np.clip(affinity.scalar(4, "f", 0.65), 0.25, 2.0))
        reflection = np.array([1.0 if c < self.dim // 2 else -1.0 for c in range(self.dim)])

        tx = np.zeros((self.n_in + self.n_hidden, self.dim), dtype=np.float64)
        rx = np.zeros((self.n_noninput, self.dim), dtype=np.float64)
        self.bias = np.zeros(self.n_noninput, dtype=np.float64)
        self.tau = np.full(self.n_noninput, 0.15, dtype=np.float64)
        fields = {idx: np.asarray(affinity.vector(idx, "f"), dtype=np.float64)
                  for idx in (5, 6, 7, 8, 9, 10, 11, 12)}
        in_tx, hid_tx, hid_rx, hid_bias, hid_tau, out_rx, out_bias, out_tau = (fields[i] for i in (5, 6, 7, 8, 9, 10, 11, 12))
        for i in range(self.n_in):
            if (i + 1) * self.dim <= in_tx.size:
                tx[i] = in_tx[i * self.dim:(i + 1) * self.dim]
        for pair in range(self.n_pairs):
            left, right = pair * 2, pair * 2 + 1
            start = pair * self.dim
            if start + self.dim <= hid_tx.size:
                tx[self.n_in + left] = hid_tx[start:start + self.dim]
                tx[self.n_in + right] = tx[self.n_in + left] * reflection
            if start + self.dim <= hid_rx.size:
                rx[left] = hid_rx[start:start + self.dim]
                rx[right] = rx[left] * reflection
            if pair < hid_bias.size:
                self.bias[left:right + 1] = hid_bias[pair]
            if pair < hid_tau.size:
                self.tau[left:right + 1] = max(0.03, float(hid_tau[pair]))
        for out in range(self.n_out):
            row = self.n_hidden + out
            start = out * self.dim
            if start + self.dim <= out_rx.size:
                rx[row] = out_rx[start:start + self.dim]
            if out < out_bias.size:
                self.bias[row] = out_bias[out]
            if out == 1:
                self.bias[row] = 0.0
            if out < out_tau.size:
                self.tau[row] = max(0.03, float(out_tau[out]))

        curl = np.zeros((self.dim, self.dim), dtype=np.float64)
        if curl_enabled:
            curl_sym = np.asarray(affinity.vector(21, "f"), dtype=np.float64)
            curl_anti = np.asarray(affinity.vector(22, "f"), dtype=np.float64)
            for index, (a, b) in enumerate(CURL_PAIRS):
                if b >= self.dim // 2:
                    continue
                sym = float(np.clip(curl_sym[index], -2.0, 2.0)) if index < curl_sym.size else 0.0
                anti = float(np.clip(curl_anti[index], -2.0, 2.0)) if index < curl_anti.size else 0.0
                curl[a, b], curl[b, a] = sym, -sym
                half = self.dim // 2
                curl[a + half, b + half], curl[b + half, a + half] = anti, -anti
            rx += rx @ curl.T

        terms = rx[:, None, :] * tx[None, :, :]
        raw = terms.sum(axis=2)
        self.dominant = np.abs(terms).argmax(axis=2)
        self.weights = np.sign(raw) * np.maximum(0.0, np.abs(raw) - self.theta)
        self.weights[np.abs(self.weights) <= 1e-6] = 0.0
        self.weights_by_channel = np.zeros((self.dim, self.n_noninput, self.n_in + self.n_hidden))
        for channel in range(self.dim):
            self.weights_by_channel[channel] = np.where(self.dominant == channel, self.weights, 0.0)
        self.channel_base = np.ones(self.dim)
        base = np.asarray(affinity.vector(15, "f"), dtype=np.float64)
        self.channel_base[:min(self.dim, base.size)] = np.clip(base[:self.dim], -1.0, 1.5)
        self.channel_u = np.zeros((self.dim, 4))
        u = np.asarray(affinity.vector(16, "f"), dtype=np.float64)
        if u.size >= self.dim * 4:
            self.channel_u = np.clip(u[:self.dim * 4].reshape(self.dim, 4), -2.5, 2.5)
        self.mod_bias = np.zeros(4)
        values = np.asarray(affinity.vector(13, "f"), dtype=np.float64)
        self.mod_bias[:min(4, values.size)] = values[:4]
        self.mod_tau = np.full(4, 1.2)
        values = np.asarray(affinity.vector(14, "f"), dtype=np.float64)
        self.mod_tau[:min(4, values.size)] = np.maximum(0.15, values[:4])
        self.channel_eta = np.zeros(self.dim)
        values = np.asarray(affinity.vector(17, "f"), dtype=np.float64)
        self.channel_eta[:min(self.dim, values.size)] = np.clip(values[:self.dim], -3.0, 3.0)
        self.channel_lmod = np.zeros(self.dim, dtype=np.int64)
        values = np.asarray(affinity.vector(18, "B"), dtype=np.int64)
        self.channel_lmod[:min(self.dim, values.size)] = values[:self.dim] % 4
        self.channel_lam = np.full(self.dim, 0.18)
        values = np.asarray(affinity.vector(19, "f"), dtype=np.float64)
        self.channel_lam[:min(self.dim, values.size)] = np.clip(values[:self.dim], 0.02, 1.0)
        self.channel_tau_e = np.full(self.dim, 2.0)
        values = np.asarray(affinity.vector(20, "f"), dtype=np.float64)
        self.channel_tau_e[:min(self.dim, values.size)] = np.clip(values[:self.dim], 0.2, 10.0)
        self.in_abs_tx = np.abs(tx[:self.n_in])

    def run(self, sequence: list[np.ndarray], dt: float = 0.05, initial_odd: float = 0.0) -> np.ndarray:
        x = np.zeros(self.n_noninput)
        if initial_odd and self.n_pairs:
            x[0], x[1] = initial_odd, -initial_odd
        mod = np.zeros(4)
        eligibility = np.zeros(self.dim)
        plastic = np.zeros(self.dim)
        turns = []
        alpha = decay_alpha(dt, self.tau)
        mod_alpha = decay_alpha(dt, self.mod_tau)
        elig_alpha = decay_alpha(dt, self.channel_tau_e)
        for inputs in sequence:
            gains = np.clip(self.channel_base + self.channel_u @ mod + plastic, -2.0, 2.0)
            sources = np.concatenate((inputs[:self.n_in], x[:self.n_hidden]))
            drive = self.bias.copy()
            for channel in range(self.dim):
                drive += gains[channel] * (self.weights_by_channel[channel] @ sources)
            x += alpha * (tanh(drive) - x)
            hunger = 1.0 - float(np.clip(inputs[0], 0.0, 1.0))
            thirst = 1.0 - float(np.clip(inputs[1], 0.0, 1.0))
            mod_target = tanh(self.mod_bias + np.array([1.8 * hunger, 1.8 * thirst, 0.0, 0.0]))
            mod += mod_alpha * (mod_target - mod)
            if np.any(np.abs(self.channel_eta) > 1e-5):
                presence = tanh(np.abs(inputs[:self.n_in]) @ self.in_abs_tx)
                eligibility += elig_alpha * (presence - eligibility)
                h = mod[self.channel_lmod] * eligibility
                decay = np.exp(-self.channel_lam * dt)
                plastic = decay * plastic + (self.channel_eta * h / self.channel_lam) * (1.0 - decay)
                plastic = np.clip(plastic, -2.5, 2.5)
            turns.append(float(x[self.n_hidden + 1]))
        return np.asarray(turns)


def load_brains(path: Path, curl_enabled: bool):
    if path.is_dir():
        files = sorted(path.glob("*/alive_genomes.cohort"))
        if not files:
            files = sorted(path.glob("alive_genomes.cohort"))
        if not files:
            raise ValueError(f"no alive_genomes.cohort found under {path}")
        cohorts = []
        for file in files:
            cohorts.extend((file.parent.name, gid, Brain(affinity, curl_enabled))
                           for gid, affinity in read_cohort(file))
        return cohorts
    return [(path.parent.name, gid, Brain(affinity, curl_enabled)) for gid, affinity in read_cohort(path)]


def read_cohort(path: Path):
    data = path.read_bytes()
    if data[:8] != b"EVOGCOH1":
        raise ValueError(f"{path} is not an EVOGCOH1 cohort")
    count = struct.unpack_from("<Q", data, 12)[0]
    offset = 20
    records = []
    for _ in range(count):
        gid, size = struct.unpack_from("<QQ", data, offset)
        offset += 16
        genome_data = data[offset:offset + size]
        offset += size
        genome = FlatTable(genome_data, struct.unpack_from("<I", genome_data, 0)[0])
        if genome.scalar(7, "B") == 3:
            affinity = genome.table(20)
            if affinity is not None:
                records.append((gid, affinity))
    return records


def vector(values: dict[int, float]) -> np.ndarray:
    result = np.zeros(PORTS, dtype=np.float64)
    for index, value in values.items():
        result[index] = value
    return result


def odd_self_gains(brain: Brain) -> np.ndarray:
    if not brain.n_pairs:
        return np.zeros(0)
    zero_input_mod = tanh(brain.mod_bias + np.array([1.8, 1.8, 0.0, 0.0]))
    gains = np.clip(brain.channel_base + brain.channel_u @ zero_input_mod, -2.0, 2.0)
    pair_rows = np.arange(brain.n_pairs) * 2
    left_cols = brain.n_in + pair_rows
    right_cols = left_cols + 1
    return np.sum(gains[:, None] * (
        brain.weights_by_channel[:, pair_rows, left_cols]
        - brain.weights_by_channel[:, pair_rows, right_cols]
    ), axis=0)


def stats(values: list[float]):
    a = np.asarray(values, dtype=np.float64)
    return {"n": int(a.size), "min": float(a.min()), "q25": float(np.quantile(a, .25)),
            "median": float(np.median(a)), "q75": float(np.quantile(a, .75)),
            "mean": float(a.mean()), "max": float(a.max()), "gt_1": int(np.count_nonzero(a > 1.0)),
            "abs_gt_1": int(np.count_nonzero(np.abs(a) > 1.0))}


def divergence(brain: Brain, left_prefix: list[np.ndarray], right_prefix: list[np.ndarray], blank_steps: int):
    blank = [np.zeros(PORTS) for _ in range(blank_steps)]
    left = brain.run(left_prefix + blank)
    right = brain.run(right_prefix + blank)
    delta = np.abs(left - right)
    tail = delta[len(left_prefix):]
    below = np.flatnonzero(tail < 0.05)
    half_life = int(below[0] + 1) if below.size else None
    return {"max_turn_div": float(delta.max()), "integrated_l1_turn_div": float(delta.sum() * 0.05),
            "half_life_steps": half_life, "turn_div": tail.tolist()}


def effective_rank(matrix: np.ndarray) -> float:
    singular = np.linalg.svd(matrix, compute_uv=False)
    power = singular * singular
    if power.sum() == 0.0:
        return 0.0
    p = power[power > 0.0] / power.sum()
    return float(np.exp(-np.sum(p * np.log(p))))


def pitchfork_trial(brain: Brain, pair: int) -> tuple[float, float]:
    final = []
    for sign in (-1.0, 1.0):
        state = np.zeros(brain.n_noninput)
        if brain.n_pairs:
            state[pair * 2], state[pair * 2 + 1] = sign * 1e-3, -sign * 1e-3
        mod = np.zeros(4)
        for _ in range(200):
            mod_target = tanh(brain.mod_bias + np.array([1.8, 1.8, 0.0, 0.0]))
            mod += decay_alpha(0.05, brain.mod_tau) * (mod_target - mod)
            gains = np.clip(brain.channel_base + brain.channel_u @ mod, -2.0, 2.0)
            sources = np.concatenate((np.zeros(brain.n_in), state[:brain.n_hidden]))
            drive = brain.bias.copy()
            for channel in range(brain.dim):
                drive += gains[channel] * (brain.weights_by_channel[channel] @ sources)
            state += decay_alpha(0.05, brain.tau) * (tanh(drive) - state)
        final.append(float((state[pair * 2] - state[pair * 2 + 1]) / 2.0) if brain.n_pairs else 0.0)
    return final[0], final[1]


def probe(brain: Brain):
    left_small = vector({14: 0.8})
    right_small = vector({15: 0.8})
    left_large = vector({16: 0.8})
    right_large = vector({17: 0.8})
    visual = {
        "small_animal": divergence(brain, [left_small] * 10, [right_small] * 10, 40),
        "large_animal": divergence(brain, [left_large] * 10, [right_large] * 10, 40),
    }
    plume_left = [vector({31: 0.8 * (1.0 - step / 30.0)}) for step in range(30)]
    plume_right = [vector({32: 0.8 * (1.0 - step / 30.0)}) for step in range(30)]
    meat_left = [vector({33: 0.8 * (1.0 - step / 30.0)}) for step in range(30)]
    meat_right = [vector({34: 0.8 * (1.0 - step / 30.0)}) for step in range(30)]
    plume = {
        "air_plant": divergence(brain, plume_left, plume_right, 40),
        "air_meat": divergence(brain, meat_left, meat_right, 40),
    }
    histories = []
    blank = [np.zeros(PORTS) for _ in range(40)]
    for length in range(1, 31):
        prefix = [vector({31: 0.8}) for _ in range(length)] + [np.zeros(PORTS) for _ in range(30 - length)]
        histories.append(brain.run(prefix + blank)[30:])
    plume["history_hankel_eff_rank"] = effective_rank(np.asarray(histories))
    return {"visual": visual, "plume": plume}


def summarize_probe(results):
    fields = ("max_turn_div", "integrated_l1_turn_div", "half_life_steps")
    summary = {}
    for group in ("visual", "plume"):
        summary[group] = {}
        for label in results[0][group]:
            if label == "history_hankel_eff_rank":
                summary[group][label] = stats([r[group][label] for r in results])
                continue
            summary[group][label] = {}
            for field in fields:
                values = [r[group][label][field] for r in results if r[group][label][field] is not None]
                summary[group][label][field] = stats(values) if values else None
    return summary


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("cohort_path", type=Path, help="cohort file or run directory containing seed cohorts")
    parser.add_argument("--limit", type=int, default=4, help="maximum brains per seed for trajectory probes")
    parser.add_argument("--curl", choices=("on", "off"), default="on")
    args = parser.parse_args()
    brains = load_brains(args.cohort_path, args.curl == "on")
    groups = {}
    for seed, gid, brain in brains:
        groups.setdefault(seed, []).append((gid, brain))
    report = {"cohort": str(args.cohort_path), "curl": args.curl, "seeds": {}}
    rng = np.random.default_rng(20261125)
    for seed, members in sorted(groups.items()):
        odd_by_brain = [odd_self_gains(brain) for _, brain in members]
        odd = np.concatenate(odd_by_brain) if odd_by_brain else np.zeros(0)
        count = min(args.limit, len(members))
        indexes = np.sort(rng.choice(len(members), size=count, replace=False))
        trajectory = [probe(members[int(i)][1]) for i in indexes]
        candidates = [(brain, pair) for (_, brain), gains in zip(members, odd_by_brain)
                      for pair, gain in enumerate(gains) if gain > 1.0]
        trials = [pitchfork_trial(brain, pair) for brain, pair in candidates]
        persistent = [pair for pair in trials if min(abs(value) for value in pair) > 0.05]
        pitchfork_census = {"positive_pairs_gt_1": len(candidates),
                            "distinct_brains_with_pair_gt_1": len({id(brain) for brain, _ in candidates}),
                            "tested": len(trials), "persistent_count": len(persistent),
                            "max_abs_x200": max((abs(value) for pair in trials for value in pair), default=0.0)}
        trajectory_summary = summarize_probe(trajectory)
        trajectory_summary["bistability"] = pitchfork_census
        report["seeds"][seed] = {"affinity_brains": len(members), "odd_self_gain": stats(odd),
                                 "probe_sample": count, "probes": trajectory_summary}
    print(json.dumps(report, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
