#!/usr/bin/env python3
"""Offline scent-v1 calibration; no simulation, build, or network dependencies.

Run: python3 analysis/scent_v1/model_v1.py
Outputs stay beside this script. Ground values are units/m²; air q is
units/m² and air c=q/H is units/m³. Sharing receptor numbers across these
different dimensions is an explicit limitation of the supplied spec.
"""
from __future__ import annotations

import hashlib
import json
import math
import struct
import time
from pathlib import Path

import numpy as np
from scipy.special import k0e


OUT = Path(__file__).resolve().parent
ROOT = OUT.parents[1]
TG = 20.0
LOSS = math.log(2) / 20
K = 4.0 - 1.0 * 4.0 / 2 * (1 - 1.0 * 0.1 / 4.0)
BRAIN_DT = 0.1


def founder_masses(inputs):
    """Decode Genome.cached[17].mass[0], using the earlier model's reader."""
    rows = []
    for relative, expected in inputs['provenance'].items():
        if not relative.endswith('.cohort'):
            continue
        raw = (ROOT / relative).read_bytes()
        assert hashlib.sha256(raw).hexdigest() == expected, relative
        assert raw[:8] == b'EVOGCOH1'
        assert struct.unpack_from('<I', raw, 8)[0] == 1
        pos = 20
        for _ in range(struct.unpack_from('<Q', raw, 12)[0]):
            gid, length = struct.unpack_from('<QQ', raw, pos)
            pos += 16
            buf = raw[pos:pos + length]
            pos += length

            def field(table, index):
                vt = table - struct.unpack_from('<i', buf, table)[0]
                size = struct.unpack_from('<H', buf, vt)[0]
                delta = (struct.unpack_from('<H', buf, vt + 4 + 2 * index)[0]
                         if 4 + 2 * index < size else 0)
                return table + delta if delta else None

            root = struct.unpack_from('<I', buf, 0)[0]
            offset = field(root, 17)
            cache = offset + struct.unpack_from('<I', buf, offset)[0]
            mass_offset = field(cache, 0)
            mass = struct.unpack_from('<f', buf, mass_offset)[0] if mass_offset else 0.0
            role = next(r['diet'] for r in inputs['founders']
                        if r['genome_id'] == gid and r['seed'] == int(Path(relative).parent.name))
            if role == 'prey':
                assert mass > 0
                rows.append(mass)
        assert pos == len(raw)
    assert rows
    return {'count': len(rows), 'mean_kg': float(np.mean(rows)),
            'min_kg': min(rows), 'max_kg': max(rows),
            'source': 'Genome.cached.mass; three SHA256-verified zero-tick cohorts'}


def receptor(c, floor, half, sat):
    return np.clip(np.log1p(np.maximum(0, np.asarray(c) - floor) / half)
                   / np.log1p(sat / half), 0, 1)


def sample(field, x, y, dx, x0, y0):
    """Bilinear cell-centre interpolation; probes must be inside the domain."""
    gx, gy = np.broadcast_arrays((np.asarray(x) - x0) / dx,
                                (np.asarray(y) - y0) / dx)
    ix, iy = np.floor(gx).astype(int), np.floor(gy).astype(int)
    assert np.all((ix >= 0) & (iy >= 0)
                  & (ix + 1 < field.shape[1]) & (iy + 1 < field.shape[0]))
    wx, wy = gx - ix, gy - iy
    return ((1 - wx) * (1 - wy) * field[iy, ix]
            + wx * (1 - wy) * field[iy, ix + 1]
            + (1 - wx) * wy * field[iy + 1, ix]
            + wx * wy * field[iy + 1, ix + 1])


def ground(rate, speed):
    # Axis-aligned movement permits exact segment/cell intersections without a DDA.
    values = np.zeros((160, 160))
    last = np.zeros_like(values)
    decay = math.log(2) / TG
    deposited = 0.0
    dt = 1 / 60
    for tick in range(1, 7201):
        a = 10.5 + speed * (tick - 1) * dt
        b = 10.5 + speed * tick * dt
        for cell in range(math.floor(a), math.floor(b) + 1):
            length = max(0, min(b, cell + 1) - max(a, cell))
            addition = rate * dt * length / (b - a)
            values[80, cell] *= math.exp(-decay * (tick - last[80, cell]) * dt)
            values[80, cell] += addition
            last[80, cell] = tick
            deposited += addition
        if tick == 7194:
            previous = values * np.exp(-decay * (tick - last) * dt)
    field = values * np.exp(-decay * (7200 - last) * dt)
    assert abs(deposited - rate * 120) < 1e-10
    # Independent exact integral of continuously decaying emission in each cell.
    expected = np.zeros(160)
    end = 10.5 + 120 * speed
    for cell in range(160):
        begin = max(0, (cell - 10.5) / speed)
        finish = min(120, (cell + 1 - 10.5) / speed)
        if finish > begin:
            expected[cell] = rate / decay * (math.exp(-decay * (120 - finish))
                                            - math.exp(-decay * (120 - begin)))
    relative = float(np.max(np.abs(field[80] - expected)) / expected.max())
    assert relative < 0.0006  # End-of-tick deposits: <= lambda_g/60 relative bias.
    return field, previous, end, {'emitted': deposited, 'stock': float(field.sum()),
                                'analytic_relative_error': relative}


def air(rate, wind, dx=4.0, dt=0.1):
    """Unsplit donor-cell + explicit five-point diffusion, then exact loss/source.

    Uniform wind is along +x. Zero exterior ghost cells absorb diffusive flux;
    advective inflow is zero and advective outflow is booked. Cell centres
    start at (-40,-80), aligning the injected source at (0,0) on both grids.
    """
    n = round(160 / dx)
    q = np.zeros((n, n))
    courant = wind * dt / dx
    diffusion = K * dt / dx**2
    assert courant <= 0.5 and diffusion <= 0.25
    assert courant + 4 * diffusion <= 1
    survival = math.exp(-LOSS * dt)
    emitted = lost = outflow = 0.0
    midpoint = None
    for step in range(round(360 / dt)):
        pad = np.pad(q, 1)
        left, right = pad[1:-1, :-2], pad[1:-1, 2:]
        down, up = pad[:-2, 1:-1], pad[2:, 1:-1]
        outflow += dt * (wind * dx * q[:, -1].sum()
                         + K * (q[:, 0].sum() + q[:, -1].sum()
                                + q[0].sum() + q[-1].sum()))
        q = q + courant * (left - q) + diffusion * (left + right + down + up - 4 * q)
        assert q.min() >= 0
        lost += float(q.sum()) * dx**2 * (1 - survival)
        q *= survival
        q[round(80 / dx), round(40 / dx)] += rate * dt / dx**2
        emitted += rate * dt
        if step + 1 == round(180 / dt):
            midpoint = q.copy()
    stock = float(q.sum()) * dx**2
    residual = emitted - lost - outflow - stock
    assert abs(residual) < 1e-9
    probes = np.array([10., 20., 30., 40.])
    final_profile = sample(q, probes, 0, dx, -40, -80)
    convergence = float(np.max(np.abs(final_profile - sample(midpoint, probes, 0, dx, -40, -80))
                               / final_profile))
    return q, {'wind_m_s': wind, 'dx_m': dx, 'dt_s': dt, 'emitted': emitted,
               'decayed': lost, 'outflow': float(outflow), 'stock': stock,
               'ledger_residual': residual, '180_to_360s_max_relative_change': convergence}


def cutoff(field, dx, depth, rate_scale, floor, half, sat, source_x=0, ground_probe=False):
    distances = np.linspace(0.1, 100, 9991)
    if ground_probe:
        c = sample(field, source_x - distances, 80.65, dx, .5, .5)
    else:
        # Mean of the two concentrations equals their common value on this centreline.
        c = sample(field, distances, .15, dx, -40, -80) / depth * rate_scale
    r = receptor(c, floor, half, sat)
    return {label: float(distances[r > threshold][-1]) if np.any(r > threshold) else 0.0
            for label, threshold in [('r_positive_m', 0), ('r_0.01_m', .01)]}


def width_and_receptors(field, dx, depth, floor, half, sat, speed):
    rows = []
    ys = np.linspace(-60, 60, 2401)
    for x in (10., 20., 30.):
        cross = sample(field, x, ys, dx, -40, -80) / depth
        centre = float(sample(field, x, 0, dx, -40, -80) / depth)
        sigma = math.sqrt(float(np.sum(cross * ys**2) / np.sum(cross)))
        fwhm = 2 * float(np.interp(centre / 2, cross[ys >= 0][::-1], ys[ys >= 0][::-1]))
        row = {'x_m': x, 'sigma_m': sigma, 'fwhm_m': fwhm,
               'centre_r': float(receptor(sample(field, x, .15, dx, -40, -80) / depth,
                                         floor, half, sat))}
        for label, y in [('centre', 0), ('half_sigma', sigma / 2), ('flank', sigma)]:
            l = receptor(sample(field, x, y - .15, dx, -40, -80) / depth, floor, half, sat)
            r = receptor(sample(field, x, y + .15, dx, -40, -80) / depth, floor, half, sat)
            old_l = receptor(sample(field, x + speed * BRAIN_DT, y - .15, dx, -40, -80) / depth,
                             floor, half, sat)
            old_r = receptor(sample(field, x + speed * BRAIN_DT, y + .15, dx, -40, -80) / depth,
                             floor, half, sat)
            row[label + '_mean_r'] = float((l + r) / 2)
            row[label + '_lr'] = float(l - r)
            row[label + '_temporal'] = float((l + r - old_l - old_r) / 2)
        rows.append(row)
    return rows


def main():
    started = time.perf_counter()
    inputs_path = ROOT / 'analysis/codex_scent/inputs.json'
    inputs = json.loads(inputs_path.read_text())
    prey, predator = inputs['arena']['prey'], inputs['arena']['predator']
    rate, speed = prey['dissipation_EU_s']['mean'], prey['speed_m_s']['mean']
    masses = founder_masses(inputs)
    trail, previous, source_x, ground_checks = ground(rate, speed)
    floor = float(sample(trail, source_x - 30, 80.65, 1, .5, .5))
    half, sat = floor, 10 * floor
    fields, checks = {}, []
    for wind, dx, dt in ((.5, 4, .1), (1, 4, .1), (2, 4, .1), (1, 2, .1), (1, 4, .05)):
        field, check = air(rate, wind, dx, dt)
        fields[wind, dx, dt] = field
        checks.append(check)
    reference = fields[1, 4, .1]
    # Two symmetric nostrils, not a point probe, determine the calibrated cutoffs.
    c40 = float(sample(reference, 40, .15, 4, -40, -80))
    depth = c40 / floor
    signal_rate = rate * c40 / float(sample(reference, 25, .15, 4, -40, -80))
    constants = {'q0_units_kg_s': rate / masses['mean_kg'], 'T_g_s': TG, 'H_m': depth,
                 'K_explicit_physical_m2_s': K, 'lambda_a_s_inv': LOSS,
                 'c_floor_effective_acuity_0.5': floor, 'c_floor0': floor / .6,
                 'c_half': half, 'c_sat': sat, 'q_sig_units_s': signal_rate,
                 'c_sig_EU_s_per_channel': .1 * prey['basal_EU_s']['mean']}
    detections = {'ground': cutoff(trail, 1, 1, 1, floor, half, sat, source_x, True),
                  'air': {str(w): cutoff(fields[w, 4, .1], 4, depth, 1, floor, half, sat)
                          for w in (.5, 1, 2)},
                  'signal_U1': cutoff(reference, 4, depth, signal_rate / rate, floor, half, sat),
                  'air_dx2': cutoff(fields[1, 2, .1], 2, depth, 1, floor, half, sat),
                  'air_dt0.05': cutoff(fields[1, 4, .05], 4, depth, 1, floor, half, sat)}
    half_share_ground = cutoff(trail * .5, 1, 1, 1, floor, half, sat, source_x, True)
    half_share_air = cutoff(reference, 4, depth, .5, floor, half, sat)
    acuity = {}
    for a in (.3, .5, .7):
        f = constants['c_floor0'] * (1 - .8 * a)
        acuity[str(a)] = {'ground': cutoff(trail, 1, 1, 1, f, half, sat, source_x, True),
                          'air': cutoff(reference, 4, depth, 1, f, half, sat),
                          'signal': cutoff(reference, 4, depth, signal_rate / rate, f, half, sat)}
    gradients = {str(dx): width_and_receptors(fields[1, dx, .1], dx, depth, floor, half, sat,
                                             predator['speed_m_s']['mean']) for dx in (4, 2)}
    ground_receptors = []
    for d in (10, 20, 30):
        x = source_x - d
        now = receptor(sample(trail, x, 80.65, 1, .5, .5), floor, half, sat)
        before = receptor(sample(previous, x - predator['speed_m_s']['mean'] * BRAIN_DT,
                                 80.65, 1, .5, .5), floor, half, sat)
        ground_receptors.append({'distance_m': d, 'mean_r': float(now), 'lr': 0.,
                                  'temporal': float(now - before)})
    # Independent infinite-domain steady solution for the physical isotropic K.
    xs = np.array([10., 20., 30., 40.])
    argument = xs * math.sqrt(LOSS / K + 1 / (4 * K**2))
    continuum = rate / (2 * math.pi * K) * np.exp(xs / (2 * K) - argument) * k0e(argument)
    numeric = sample(reference, xs, 0, 4, -40, -80)
    continuum_check = [{'x_m': float(x), 'grid_q': float(n), 'continuum_q': float(c),
                        'relative_error': float(n / c - 1)} for x, n, c in zip(xs, numeric, continuum)]
    # Known-answer and symmetry checks are independent of the fitted ranges.
    assert np.allclose(receptor([0, floor, floor + sat, 1e6], floor, half, sat), [0, 0, 1, 1])
    ramp = np.array([[0., 2.], [3., 5.]])
    assert sample(ramp, .25, .5, 1, 0, 0) == 2.0
    for row in gradients['4']:
        assert abs(row['centre_lr']) < 1e-12
    assert 20 <= detections['ground']['r_positive_m'] <= 40
    assert 30 <= detections['air']['1']['r_positive_m'] <= 50
    assert 20 <= detections['signal_U1']['r_positive_m'] <= 30
    alternative_floor = floor * depth  # H=1 keeps the same air response after scaling all c constants.
    fresh_ground = .85 * rate / speed
    alternative_trail_range = speed * TG / math.log(2) * math.log(fresh_ground / alternative_floor)
    results = {'constants': constants, 'prey_mass': masses,
               'inputs_sha256': hashlib.sha256(inputs_path.read_bytes()).hexdigest(),
               'prey_speed_m_s': speed, 'predator_speed_m_s': predator['speed_m_s']['mean'],
               'prey_emission_units_s': rate, 'prey_basal_EU_s': prey['basal_EU_s']['mean'],
               'detection': detections, 'acuity': acuity, 'air_receptors_and_widths': gradients,
               'half_diet_share_detection': {'ground': half_share_ground, 'air': half_share_air},
               'signal_receptors': width_and_receptors(reference * signal_rate / rate, 4, depth,
                                                       floor, half, sat, predator['speed_m_s']['mean']),
               'ground_receptors': ground_receptors, 'ground_checks': ground_checks,
               'air_checks': checks, 'continuum_comparison': continuum_check,
               'H1_air_calibrated_floor': alternative_floor,
               'H1_shared_floor_analytic_ground_range_m': alternative_trail_range,
               'elapsed_s': time.perf_counter() - started}
    (OUT / 'measurements.json').write_text(json.dumps(results, indent=2) + '\n')
    print(json.dumps(results, indent=2))


if __name__ == '__main__':
    main()
