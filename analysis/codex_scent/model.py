#!/usr/bin/env python3
"""Pre-implementation scent field and ideal-controller search predictions.

Not a production microcosm or a simulation of evolved brains. All encounter
and kill-proxy outputs explicitly distinguish these quantities. NumPy/SciPy
are used only by this offline model, never by the product.
"""
from __future__ import annotations

import argparse
import csv
import gzip
import hashlib
import json
import math
import struct
from pathlib import Path

import numpy as np
from scipy.special import k0, k0e


COUNTS = (5, 10, 20, 40, 80, 160, 320)
SIDE = 160.0
CELL = 4.0
MAINTENANCE = 0.6445
HANDLING_MINUTES = 11 / 60  # 10.883 s rounded up to the model's 0.25 s tick.


def percentile(values):
    x = np.asarray(values)
    return dict(zip(('min', 'p10', 'median', 'mean', 'p90', 'max'),
                    map(float, (*np.percentile(x, (0, 10, 50)), x.mean(),
                                *np.percentile(x, (90, 100))))))


def measured_inputs(archive):
    """Read founder cached latents without regenerating genomes or building C++."""
    founder_rows, hashes = [], {}
    for path in sorted((archive / 'analysis/codex_C/founders').glob('*/alive_genomes.cohort')):
        data = path.read_bytes()
        hashes[str(path.relative_to(archive))] = hashlib.sha256(data).hexdigest()
        if data[:8] != b'EVOGCOH1' or struct.unpack_from('<I', data, 8)[0] != 1:
            raise ValueError(f'Unknown cohort format: {path}')
        count = struct.unpack_from('<Q', data, 12)[0]
        pos = 20
        for _ in range(count):
            genome_id, length = struct.unpack_from('<QQ', data, pos)
            pos += 16
            buf = data[pos:pos + length]
            pos += length

            def field(table, index):
                vt = table - struct.unpack_from('<i', buf, table)[0]
                size = struct.unpack_from('<H', buf, vt)[0]
                delta = struct.unpack_from('<H', buf, vt + 4 + 2 * index)[0] if 4 + 2 * index < size else 0
                return table + delta if delta else None

            def indirect(offset):
                return offset + struct.unpack_from('<I', buf, offset)[0]

            root = struct.unpack_from('<I', buf, 0)[0]
            cache = indirect(field(root, 17))
            vector = indirect(field(cache, 5))
            latent = struct.unpack_from('<8f', buf, vector + 4)
            body = indirect(field(root, 5))
            density = struct.unpack_from('<f', buf, field(body, 2))[0]
            founder_rows.append({'seed': int(path.parent.name), 'genome_id': genome_id,
                                 'diet': 'predator' if density > 780 else 'prey',
                                 'range_m': float(np.clip(12 + 4 * latent[6] + 2 * latent[1], 8, 20)),
                                 'fov_degrees': float(np.clip(120 + 30 * latent[0], 70, 170))})
        if pos != len(data):
            raise ValueError('Trailing cohort bytes')
    if not founder_rows:
        raise ValueError('No zero-tick founder cohorts')
    samples = {role: {key: [] for key in ('speed_m_s', 'basal_EU_s', 'movement_EU_s', 'dissipation_EU_s')}
               for role in ('predator', 'prey')}
    paths = sorted((archive / 'analysis/codex_A/runs').glob('C5_*_w1/C5_*.csv.gz'))
    for path in paths:
        hashes[str(path.relative_to(archive))] = hashlib.sha256(path.read_bytes()).hexdigest()
        with gzip.open(path, 'rt') as stream:
            for row in csv.DictReader(stream):
                for role in samples:
                    basal = float(row[role + '_upkeep']) * 60
                    movement = float(row[role + '_movement']) * 60
                    for key, value in (('speed_m_s', float(row[role + '_speed'])),
                                       ('basal_EU_s', basal), ('movement_EU_s', movement),
                                       ('dissipation_EU_s', basal + movement)):
                        samples[role][key].append(value)
    if len(paths) != 15:
        raise ValueError(f'Expected 15 C5 trials, found {len(paths)}')
    return {'provenance': hashes, 'founders': founder_rows,
            'vision': {role: {key: percentile([r[key] for r in founder_rows if r['diet'] == role])
                              for key in ('range_m', 'fov_degrees')}
                       for role in samples},
            'arena': {role: {key: percentile(value) for key, value in data.items()}
                      for role, data in samples.items()},
            'limitations': ['C5 trial ticks are dependent samples of five repeated founder pairs.',
                            'Requested movement cost is a dissipation proxy; energy clamp/jumps may differ.',
                            'No identified predator-free K is available in round2 at protocol time.']}


def advance(field, dt, diffusion, half_life, cell=CELL):
    """Conservative reflecting five-point stencil, exact decay; fixed 0.25s step."""
    steps = round(dt / .25)
    if not math.isclose(steps * .25, dt):
        raise ValueError('Model cadence must be an integer number of internal steps')
    alpha = diffusion * .25 / cell**2
    if alpha > .25:
        raise ValueError('Unstable stencil')
    for _ in range(steps):
        padded = np.pad(field, 1, mode='edge')
        lap = padded[1:-1, :-2] + padded[1:-1, 2:] + padded[:-2, 1:-1] + padded[2:, 1:-1] - 4 * field
        field += alpha * lap
        field *= math.exp(-math.log(2) * .25 / half_life)


def sample(field, positions):
    # Concentrations are cell-centred. Clamp at reflecting boundaries.
    coords = np.clip(positions / CELL - .5, 0, field.shape[0] - 1)
    lo = np.floor(coords).astype(int)
    hi = np.minimum(lo + 1, field.shape[0] - 1)
    w = coords - lo
    return ((1-w[:, 0])*(1-w[:, 1])*field[lo[:, 1], lo[:, 0]]
            + w[:, 0]*(1-w[:, 1])*field[lo[:, 1], hi[:, 0]]
            + (1-w[:, 0])*w[:, 1]*field[hi[:, 1], lo[:, 0]]
            + w[:, 0]*w[:, 1]*field[hi[:, 1], hi[:, 0]])


def reflect(positions, headings):
    for axis in (0, 1):
        crossed = (positions[:, axis] < 0) | (positions[:, axis] > SIDE)
        headings[crossed] = math.pi - headings[crossed] if axis == 0 else -headings[crossed]
        positions[:, axis] = SIDE - np.abs(positions[:, axis] % (2 * SIDE) - SIDE)


def wrap(angle):
    return (angle + math.pi) % (2 * math.pi) - math.pi


def search(inputs, count, seed, half_life, threshold, mode, seconds=180, agents=24):
    """Ideal predators share a field; encountered prey respawn uniformly.

    Each predator pauses after an encounter. Encounters within
    reach count once then impose 10.883s handling (a measured successful hunt
    sensitivity, not guaranteed non-overlappable handling). Old trails remain
    after respawn. Same-timestep claims are resolved in predator index order.
    No failed attack, starvation, terrain, vegetation or brain inference here.
    """
    rng = np.random.default_rng(seed)
    prey = rng.uniform(0, SIDE, (count, 2))
    prey_heading = rng.uniform(-math.pi, math.pi, count)
    predators = rng.uniform(0, SIDE, (agents, 2))
    heading = rng.uniform(-math.pi, math.pi, agents)
    # Pre-generate random turns so modes consume exactly the same random stream.
    ticks = int(seconds * 4)
    prey_turns = rng.normal(0, .12, (ticks, count))
    search_turns = rng.normal(0, .20, (ticks, agents))
    replacements = rng.uniform(0, SIDE, (ticks, agents, 2))
    replacement_headings = rng.uniform(-math.pi, math.pi, (ticks, agents))
    vq = inputs['arena']['prey']['speed_m_s']['mean']
    vp = inputs['arena']['predator']['speed_m_s']['mean']
    q = inputs['arena']['prey']['dissipation_EU_s']['mean']
    ranges = np.array([r['range_m'] for r in inputs['founders'] if r['diet'] == 'predator'])
    fovs = np.radians([r['fov_degrees'] for r in inputs['founders'] if r['diet'] == 'predator'])
    ranges = np.resize(ranges, agents)
    fovs = np.resize(fovs, agents)
    field = np.zeros((40, 40))
    diffusion = 36 / (4 * half_life)
    busy = np.zeros(agents)
    encounters = 0
    scent_steps = visible_steps = 0
    warmup = 30
    for step in range(ticks):
        prey_heading += prey_turns[step]
        prey += .25 * vq * np.column_stack((np.cos(prey_heading), np.sin(prey_heading)))
        reflect(prey, prey_heading)
        if mode == 'scent':
            advance(field, .25, diffusion, half_life)
            cells = np.minimum((prey / CELL).astype(int), 39)
            np.add.at(field, (cells[:, 1], cells[:, 0]), q * .25 / CELL**2)
        delta = prey[None, :, :] - predators[:, None, :]
        distances = np.linalg.norm(delta, axis=2)
        bearing = np.arctan2(delta[:, :, 1], delta[:, :, 0])
        angles = wrap(bearing - heading[:, None])
        visible = distances < (64 if mode == 'oracle' else ranges[:, None])
        if mode != 'oracle':
            visible &= np.abs(angles) <= fovs[:, None] / 2
        candidates = np.where(visible, distances, np.inf)
        target = np.argmin(candidates, axis=1)
        has_target = np.any(visible, axis=1)
        desired = heading + search_turns[step]
        if mode == 'scent':
            concentration = sample(field, predators)
            gz, gx = np.gradient(field, CELL)
            grad_x, grad_z = sample(gx, predators), sample(gz, predators)
            smelling = (concentration >= threshold) & (np.hypot(grad_x, grad_z) > 1e-8) & ~has_target
            desired[smelling] = np.arctan2(grad_z[smelling], grad_x[smelling])
            scent_steps += np.count_nonzero(smelling & (busy <= 0))
        desired[has_target] = bearing[np.arange(agents), target][has_target]
        visible_steps += np.count_nonzero(has_target & (busy <= 0))
        heading += np.clip(wrap(desired - heading), -.8, .8)
        reached = has_target & (distances[np.arange(agents), target] < 2.5) & (busy <= 0)
        claimed = set()
        for hunter in np.flatnonzero(reached):
            victim = int(target[hunter])
            if victim in claimed:
                reached[hunter] = False
                continue
            claimed.add(victim)
            prey[victim] = replacements[step, hunter]
            prey_heading[victim] = replacement_headings[step, hunter]
        if step >= warmup * 4:
            encounters += int(reached.sum())
        busy[reached] = 10.8833333333
        moving = busy <= 0
        predators[moving] += .25 * vp * np.column_stack((np.cos(heading[moving]), np.sin(heading[moving])))
        reflect(predators, heading)
        busy -= .25
    minutes = agents * (seconds - warmup) / 60
    rate = encounters / minutes
    return {'mode': mode, 'H': count, 'seed': seed, 'half_life_s': half_life,
            'threshold': threshold, 'encounters': encounters, 'predator_minutes': minutes,
            'ideal_kills_per_predator_minute': rate,
            'realized_f_over_H_per_minute': rate / count,
            'handling_corrected_search_a': rate / (count * (1 - rate * HANDLING_MINUTES)),
            'per_prey_hazard_one_predator_per_minute': rate / count,
            'scent_fraction': scent_steps / (agents * ticks),
            'vision_fraction': visible_steps / (agents * ticks)}


def field_profiles(q, speed):
    rows = []
    profiles = []
    # 256m side makes reflecting boundary effects negligible near point source.
    for half_life in (10., 20., 40.):
        diffusion = 36 / (4 * half_life)
        field = np.zeros((64, 64))
        source = (32, 32)
        for _ in range(round(half_life * 12 * 4)):
            advance(field, .25, diffusion, half_life)
            field[source] += q * .25 / CELL**2
        numeric = field[32, 33:41]
        radii = np.arange(1, 9) * CELL
        analytic = q / (2 * math.pi * diffusion) * k0(radii * math.sqrt(math.log(2) / half_life / diffusion))
        for r, n, a in zip(radii, numeric, analytic):
            profiles.append({'half_life_s': half_life, 'radius_m': float(r),
                             'grid_concentration': float(n), 'point_source_continuum': float(a)})
        for threshold in (.001, .01, .05):
            above = np.argwhere(field >= threshold)
            detection = np.max(np.linalg.norm((above - source) * CELL, axis=1)) if len(above) else 0
            wake_radii = np.arange(1., 201.)
            wake_argument = wake_radii * math.sqrt(math.log(2) / half_life / diffusion
                                                  + speed**2 / (4 * diffusion**2))
            wake = q / (2 * math.pi * diffusion) * np.exp(speed * wake_radii / (2 * diffusion)
                                                         - wake_argument) * k0e(wake_argument)
            detected_wake = wake_radii[wake >= threshold]
            rows.append({'half_life_s': half_life, 'diffusion_m2_s': diffusion,
                         'threshold': threshold, 'stationary_detection_radius_m': float(detection),
                         'half_decay_trail_length_m': speed * half_life,
                         'efold_trail_length_m': speed * half_life / math.log(2),
                         'moving_source_continuum_detectable_wake_m': float(detected_wake[-1]) if len(detected_wake) else 0.,
                         'grid_mass': float(field.sum() * CELL**2),
                         'analytic_mass': q * half_life / math.log(2)})
    return rows, profiles


def validate_field():
    rng = np.random.default_rng(90210)
    initial = rng.random((20, 20))
    diffusion_only = initial.copy()
    advance(diffusion_only, 10, .45, math.inf)
    assert abs(diffusion_only.sum() - initial.sum()) < 1e-10
    small, large = initial.copy(), initial.copy()
    for _ in range(40):
        advance(small, .25, .45, 20)
    advance(large, 10, .45, 20)
    assert np.array_equal(small, large)
    expected_mass = initial.sum() * math.exp(-math.log(2) * 10 / 20)
    assert abs(large.sum() - expected_mass) < 1e-10
    return {'diffusion_mass_error': float(diffusion_only.sum() - initial.sum()),
            'decay_mass_error': float(large.sum() - expected_mass),
            'cadence_byte_equal': bool(np.array_equal(small, large))}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, default=Path('/home/karolito/evolution'))
    parser.add_argument('--out', type=Path, default=Path(__file__).parent)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    inputs = measured_inputs(args.archive)
    (args.out / 'inputs.json').write_text(json.dumps(inputs, indent=2) + '\n')
    results = []
    # Baselines need run only once; tau/threshold are unused in them.
    configurations = [('oracle', 20., .01), ('vision', 20., .01)]
    configurations += [('scent', tau, threshold) for tau in (10., 20., 40.) for threshold in (.001, .01, .05)]
    for mode, tau, threshold in configurations:
        for count in COUNTS:
            for seed in (1, 2, 3):
                results.append(search(inputs, count, seed, tau, threshold, mode))
        print(f'Completed {mode} tau={tau} threshold={threshold}', flush=True)
    with (args.out / 'search.csv').open('w') as stream:
        writer = csv.DictWriter(stream, fieldnames=list(results[0]), lineterminator='\n')
        writer.writeheader()
        writer.writerows(results)
    profiles, known_answers = field_profiles(inputs['arena']['prey']['dissipation_EU_s']['mean'],
                                             inputs['arena']['prey']['speed_m_s']['mean'])
    summary = {'field_validation': validate_field(), 'field_parameters': profiles,
               'point_source_profile': known_answers, 'curves': [],
               'K': None, 'maintenance_kills_min': MAINTENANCE,
               'interpretation': 'Ideal-controller encounter/kill scenarios, not a rigorous bound or production kills.',
               'limitations': ['Fixed 30 s warmup implies different transient field ages across half-lives.',
                               'Posthoc rate discounts are sensitivities, not a dynamic model of failed hunts.',
                               '24 predators share a field and respawned prey; interference is included.',
                               'f/H is realized per-prey hazard, not handling-corrected Holling search a.',
                               'No identified K; maintenance gate remains unresolved.'],
               'discrete_handling_minutes': HANDLING_MINUTES}
    for mode, tau, threshold in configurations:
        points = []
        for count in COUNTS:
            matched = [r for r in results if (r['mode'], r['half_life_s'], r['threshold'], r['H']) == (mode, tau, threshold, count)]
            rate = sum(r['encounters'] for r in matched) / sum(r['predator_minutes'] for r in matched)
            points.append({'H': count, 'rate': rate, 'realized_f_over_H': rate / count,
                           'handling_corrected_search_a': rate / (count * (1 - rate * HANDLING_MINUTES))})
        viable = {}
        for capture_success in (.1, .3, 1.):
            crossing = next((p['H'] for p in points if p['rate'] * capture_success >= MAINTENANCE), None)
            viable[str(capture_success)] = crossing
        summary['curves'].append({'mode': mode, 'half_life_s': tau, 'threshold': threshold,
                                  'points': points, 'first_tested_viable_H_by_capture_success': viable,
                                  'realized_coefficient_low_5_20': float(np.mean([p['realized_f_over_H'] for p in points[:3]])),
                                  'realized_coefficient_high_80_320': float(np.mean([p['realized_f_over_H'] for p in points[-3:]]))})
    (args.out / 'model.json').write_text(json.dumps(summary, indent=2, allow_nan=False) + '\n')


if __name__ == '__main__':
    main()
