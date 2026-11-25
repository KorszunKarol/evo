#!/usr/bin/env python3
"""Paired cue-permutation assortment for recorded mate-choice encounters.

Call measure(encounters, chooser) with the actual chooser replay function.
The chooser receives a fresh encounter and a reset RNG on every invocation
and returns the index of the chosen candidate (or None for no choice).
Only candidate cue vectors are permuted.
"""

from __future__ import annotations

import argparse
import copy
import itertools
import math
import random
from dataclasses import dataclass, replace
from typing import Callable, Iterable


@dataclass(frozen=True)
class Candidate:
    lineage: int
    position: tuple[float, ...]
    cues: tuple[float, ...]
    state: object = None


@dataclass(frozen=True)
class Encounter:
    lineage: int
    position: tuple[float, ...]
    state: object
    rng_seed: int
    candidates: tuple[Candidate, ...]


Chooser = Callable[[Encounter, random.Random], int | None]


@dataclass(frozen=True)
class Assortment:
    observed_rate: float
    permutation_rate: float
    permutation_decisions: int

    @property
    def excess(self) -> float:
        return self.observed_rate - self.permutation_rate


def measure(encounters: Iterable[Encounter], chooser: Chooser) -> Assortment:
    """Average the within-encounter randomization null with equal encounter weights."""

    def same_lineage(encounter: Encounter) -> int:
        result = chooser(copy.deepcopy(encounter), random.Random(encounter.rng_seed))
        if result is None:
            return 0
        if not 0 <= result < len(encounter.candidates):
            raise ValueError(f"Invalid candidate index {result}")
        return int(encounter.candidates[result].lineage == encounter.lineage)

    observed = 0
    null_sum = 0.0
    count = 0
    decisions = 0
    for encounter in encounters:
        if not encounter.candidates:
            raise ValueError("Encounter must contain candidates")
        observed += same_lineage(encounter)
        cue_vectors = tuple(candidate.cues for candidate in encounter.candidates)
        permuted_matches = 0
        for permutation in itertools.permutations(cue_vectors):
            replay = replace(
                encounter,
                candidates=tuple(
                    replace(candidate, cues=cues)
                    for candidate, cues in zip(encounter.candidates, permutation)
                ),
            )
            permuted_matches += same_lineage(replay)
        permutations = math.factorial(len(cue_vectors))
        null_sum += permuted_matches / permutations
        decisions += permutations
        count += 1
    if count == 0:
        raise ValueError("No encounters")
    return Assortment(observed / count, null_sum / count, decisions)


def self_test() -> None:
    encounters = [
        Encounter(
            lineage=1,
            position=(0.0, 0.0),
            state={"ready": True},
            rng_seed=i,
            candidates=tuple(
                Candidate(
                    lineage=1 if j != i % 4 else 2,
                    position=(float(j), 0.0),
                    cues=(float(j == (i + 1) % 4),),
                )
                for j in range(4)
            ),
        )
        for i in range(256)
    ]

    def blind(encounter: Encounter, rng: random.Random) -> int:
        return rng.randrange(len(encounter.candidates))

    def planted(encounter: Encounter, rng: random.Random) -> int:
        maximum = max(candidate.cues for candidate in encounter.candidates)
        eligible = [
            i for i, candidate in enumerate(encounter.candidates)
            if candidate.cues == maximum
        ]
        return rng.choice(eligible)

    blind_result = measure(encounters, blind)
    planted_result = measure(encounters, planted)
    assert blind_result.permutation_decisions + planted_result.permutation_decisions == 12_288
    assert abs(blind_result.excess) <= 1e-6, blind_result
    assert abs(planted_result.excess - 0.25) <= 1e-6, planted_result
    print(f"Cue-blind excess: {blind_result.excess:.6f}")
    print(f"Planted-cue excess: {planted_result.excess:.6f}")
    print("Permutation decisions: 12288")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true", required=True)
    parser.parse_args()
    self_test()
