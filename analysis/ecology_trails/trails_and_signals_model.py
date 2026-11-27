"""Pillar 2 mechanism and finite-map checks. Run with python3 -B. Writes no files."""
from collections import defaultdict
from math import ceil, exp, hypot, log, log1p, pi, sqrt

import numpy as np


WORLD = 160
MASS_REF = 1.573
PREY_MASS = 1.99572
PREY_SPEED = 1.02745
BASAL = 0.0921824
TRANSPORT = 1 / 1.13
PAY = 0.00921824
EMISSION = 0.0530806
DISCOUNT = PAY / (BASAL * TRANSPORT)
LOAD_PER_METRE = 0.025
RECOVERY = log(2) / 120
ON, OFF = 0.5, 1 / 3
DX, DT = 4.0, 0.1
SIDE = int(WORLD / DX)
FLOOR = 0.00144815 * (1 - 0.8 * 0.5)
SIGNALS = [(8.0, 20.0, 1.0), (32.0, 120.0, 0.0)]  # length, half-life, wind coupling


def compact(s, active, load_rate, seconds):
    """Held dose rate is in reference-body metres per cell per second."""
    a = LOAD_PER_METRE * load_rate
    equilibrium = a / (a + RECOVERY)
    s = s + (equilibrium - s) * (-np.expm1(-(a + RECOVERY) * seconds))
    return s, (s >= ON) | (active & (s > OFF))


def check_terrain():
    # Concentration factors relative to uniform walking. Hot and cool zones
    # receive the specified shares of total length; neither is a behavioral law.
    fraction = 1 / 16
    for share in (fraction, 0.5, 0.9):
        hot = share / fraction
        cool = (1 - share) / (1 - fraction)
        per_walker = PREY_SPEED * PREY_MASS / MASS_REF / WORLD**2
        critical = RECOVERY / (LOAD_PER_METRE * per_walker)
        print(f"hot area {fraction:g}, traffic share {share:g}: cold onset N "
              f"hot>{critical / hot:.1f}, cool>{critical / cool:.1f}; "
              f"old trails vanish below half these N")

    # Check intermediate crossings as well as the final state of each interval.
    exact = fine = (0.0, False)
    states = []
    for duration, rate in [(30, 2), (30, 0), (120, 0), (60, 0.17)]:
        exact = compact(*exact, rate, duration)
        for _ in range(duration * 60):
            fine = compact(*fine, rate, 1 / 60)
        assert abs(exact[0] - fine[0]) < 2e-13 and exact[1] == fine[1]
        states.append((round(exact[0], 6), bool(exact[1])))
    assert [on for _, on in states] == [True, True, False, False]
    print("matched piecewise history (30, 60, 180, 240 s)", states)
    pulse = compact(*compact(0.0, False, 2.0, 16), 0, 44)
    averaged = compact(0.0, False, 32 / 60, 60)
    assert pulse[1]
    assert not averaged[1]
    print("same 32 m in 60 s: early pulse vs average", pulse, averaged)

    # Closed distance/energy ledger. The ground discount affects only the
    # sustained gait term. Test hard depletion, jumping, and zero velocity.
    for speed in (0, PREY_SPEED, 0.45 * 11.5, 11.5):
        pace = speed / (0.45 * 11.5)
        sustained = BASAL * TRANSPORT * pace * (1 + 3 * max(0, pace - 1)**2)
        saving = DISCOUNT * sustained
        if speed:
            print(f"v={speed:6.3f}, steady gait={sustained:.6f} EU/s, "
                  f"full saving={saving:.6f} EU/s ({saving/speed:.6f} EU/m)")
        for exposure in (0, OFF, ON, 1):
            for effort in (0, 12):
                for jump in (0, 1):
                    bill = ((1 - DISCOUNT * exposure) * sustained
                            + 0.012 * effort * TRANSPORT + 5 * jump) / 60
                    for energy in (0, bill / 2, 10):
                        after = max(0.0, energy - bill)
                        assert after <= energy and abs(energy - after - min(energy, bill)) < 1e-14

    # Target-cover law, 50% low-band cover from LAI=ln2, neutral-range predator.
    # Fully repaired 1%-max-health wounds on an adult with no reserve scaling.
    loss_per_wound = 0.01 * 140 * MASS_REF
    for exposure in (0.5, 1):
        reach = 12 * exp(-(1 - exposure) * log(2))
        extra_wounds_s = PAY * exposure / loss_per_wound
        # Isotropic encounter strip swept by stationary observers, perfect FOV.
        encounter_threshold = extra_wounds_s / (2 * (reach - 6) * 0.45 * 11.5)
        print(f"x={exposure:g} reach={reach:.3f}m, additional wounds/h at cruise "
              f"break-even={3600*extra_wounds_s:.3f}, critical predator density "
              f"times wound probability={encounter_threshold:.7f}/m²")


def passage_fixture():
    """Food-stand endpoints only. Straight commutes are an imposed test input."""
    # Integer axis-aligned 1 m passes avoid any spatial rasterization error.
    # Animals are phase staggered in both directions between two stand centres.
    walkers, span, load_s = 48, 24, 36
    phases = np.arange(walkers)
    s = np.zeros(span)
    active = np.zeros(span, dtype=bool)
    for tick in range(60):
        p = (phases + tick) % (2 * span)
        cells = np.minimum(p, 2 * span - 1 - p)
        rates = np.bincount(cells, minlength=span) if tick < load_s else np.zeros(span)
        s, active = compact(s, active, rates, 1)
    background, background_open = compact(0.0, False, walkers / WORLD**2, load_s)
    background, background_open = compact(background, background_open, 0.0, 60 - load_s)
    assert active.all() and not background_open
    print(f"60 s stand-to-stand input: {span} connected cells, {active.sum()/WORLD**2:.6%} "
          f"of map, s={s.min():.6f}; uniformly spread control s={background:.6f}")
    # A persistent equal input lies between the two relay boundaries.
    moderate = 0.75 * RECOVERY / LOAD_PER_METRE
    assert compact(3/7, True, moderate, 60)[1]
    assert not compact(3/7, False, moderate, 60)[1]


def stand_crossings():
    """Rasterize independent straight passages between two small food stands.

    Each segment contributes mass times its true in-cell length. Processing
    boundary events gives an independent check on the fixed-tick closure.
    """
    rng = np.random.default_rng(2)
    stands = np.array([[70.5, 70.5], [82.5, 79.5]])
    events = defaultdict(list)
    total_length = 0.0
    for i in range(96):
        destinations = stands if i % 2 else stands[::-1]
        endpoints = destinations + rng.uniform(-0.7, 0.7, (2, 2))
        start, end = endpoints
        delta = end - start
        length = np.linalg.norm(delta)
        total_length += length
        cuts = [0.0, 1.0]
        for axis in range(2):
            low, high = sorted(endpoints[:, axis])
            edges = np.arange(np.floor(low) + 1, np.ceil(high))
            cuts.extend((edges - start[axis]) / delta[axis])
        cuts.sort()
        depart = rng.uniform(0, 20)
        for lo, hi in zip(cuts, cuts[1:]):
            cell = tuple(np.floor(start + (lo + hi) / 2 * delta).astype(int))
            events[cell].append((depart + lo * length / PREY_SPEED, 1))
            events[cell].append((depart + hi * length / PREY_SPEED, -1))

    active_cells = set()
    length_sum = 0.0
    for cell, crossings in events.items():
        s, opened, walkers, last = 0.0, False, 0, 0.0
        for t, change in sorted(crossings):
            rate = walkers * PREY_SPEED
            length_sum += rate * (t - last)
            s, opened = compact(s, opened, rate * PREY_MASS/MASS_REF, t - last)
            walkers += change
            last = t
        assert walkers == 0 and last < 60
        if compact(s, opened, 0, 60 - last)[1]:
            active_cells.add(cell)
    assert abs(total_length - length_sum) < 1e-9
    start_cell, end_cell = [tuple(pos.astype(int)) for pos in stands]
    reached = {start_cell} & active_cells
    front = list(reached)
    while front:
        x, z = front.pop()
        for neighbor in [(x-1, z), (x+1, z), (x, z-1), (x, z+1)]:
            if neighbor in active_cells and neighbor not in reached:
                reached.add(neighbor)
                front.append(neighbor)
    print(f"oblique stand crossings: {length_sum:.1f} m, {len(active_cells)} open cells, "
          f"four-connected endpoints={end_cell in reached}")
    assert end_cell in reached and reached == active_cells and len(active_cells) < WORLD



def coefficients(length, half_life, wind_coupling, wind):
    loss = log(2) / half_life
    diffusivity = length**2 * loss
    ux, uz = (wind_coupling * u for u in wind)
    courant = DT * ((abs(ux) + abs(uz)) / DX + 4 * diffusivity / DX**2)
    steps = max(1, ceil(courant / 0.9))
    h = DT / steps
    return steps, ux*h/DX, uz*h/DX, diffusivity*h/DX**2, exp(-loss*h)


def field_trial(params, wind, continuous):
    """Open-edge five-point amount stencil. Book outward flux before decay."""
    steps, ax, az, d, keep = coefficients(*params, wind)
    center = 1 - abs(ax) - abs(az) - 4*d
    assert center >= 0.1 - 1e-14
    q = np.zeros((SIDE, SIDE))
    mid = SIDE // 2
    q[mid, mid] = 0.0 if continuous else 1.0
    emitted, lost, outflow = q.sum(), 0.0, 0.0
    for _ in range(round(60 / DT)):
        for _ in range(steps):
            outflow += (q[:, 0].sum() * (d + max(-ax, 0))
                        + q[:, -1].sum() * (d + max(ax, 0))
                        + q[0, :].sum() * (d + max(-az, 0))
                        + q[-1, :].sum() * (d + max(az, 0)))
            nxt = center * q
            nxt[:, 1:] += (d + max(ax, 0)) * q[:, :-1]
            nxt[:, :-1] += (d + max(-ax, 0)) * q[:, 1:]
            nxt[1:, :] += (d + max(az, 0)) * q[:-1, :]
            nxt[:-1, :] += (d + max(-az, 0)) * q[1:, :]
            lost += (1 - keep) * nxt.sum()
            q = keep * nxt
        if continuous:
            q[mid, mid] += EMISSION * DT
            emitted += EMISSION * DT
    assert q.min() >= 0 and abs(q.sum() + lost + outflow - emitted) < 1e-11
    return q, lost, outflow


def check_signals():
    mid = SIDE // 2
    zz, xx = np.indices((SIDE, SIDE)) - mid
    freq = np.arange(1, SIDE + 1) * pi / (SIDE + 1)
    mu_axis = 4 * np.sin(freq/2)**2 / DX**2
    mu = mu_axis[:, None] + mu_axis
    for idx, params in enumerate(SIGNALS, 1):
        length, half_life, _ = params
        loss = log(2) / half_life
        d = length**2 * loss
        q, _, edge = field_trial(params, (0, 0), False)
        radial_rms = DX * sqrt(((xx**2 + zz**2) * q).sum() / q.sum())
        print(f"S{idx}: D={d:.6f}, loss={loss:.7f}, calm C={4*d*DT/DX**2:.5f}, "
              f"pulse stock60={q.sum():.7f}, edge={edge:.7f}, rms={radial_rms:.3f}m")
        continuous, _, _ = field_trial(params, (0, 0), True)
        # Independent solution of the absorbing-wall difference equation,
        # including discrete source timing. Eigenvectors vanish on ghost cells.
        basis = sqrt(2/(SIDE + 1)) * np.sin(np.outer(np.arange(1, SIDE + 1), freq))
        amp = exp(-loss*DT) * (1 - d*DT*mu)
        forcing = EMISSION*DT * np.outer(basis[mid], basis[mid])
        steady = forcing / (1 - amp)
        closed = basis @ (steady * (1 - amp**round(60/DT))) @ basis.T
        assert np.max(np.abs(closed - continuous)) < 1e-12
        for name, stock in [("60s", continuous), ("steady", basis @ steady @ basis.T)]:
            # Observer faces along +x at cell centre, nostrils +/- 0.15 m.
            nose = 0.15 / DX
            line = ((1 - nose)*stock[mid] + nose*stock[mid+1]) / DX**2
            response = np.clip(np.log1p(np.maximum(line-FLOOR, 0)/0.000868891)
                               / log1p(0.00868891/0.000868891), 0, 1)
            cell = mid + int(length/DX)
            print(f"  {name}: C(ell)={line[cell]:.7f}, nose response={response[cell]:.4f}, "
                  f"co-located full callers needed for detection={int(FLOOR/line[cell])+1}")
        for wind in [(1, 0), (40, 0), (64, -16)]:
            q, _, _ = field_trial(params, wind, False)
            print(f"  wind={wind}, substeps={coefficients(*params, wind)[0]}, "
                  f"stock60={q.sum():.6g}")

    # Paid outputs share the affordability factor. Validate the absolute
    # founder bill and the zero-energy case independently of field transport.
    for reserve in (0, 0.001, 1.0):
        demand = PAY * 2 / 60
        paid = min(reserve, demand)
        total_units = EMISSION * 2 / 60 * paid / demand
        assert abs(total_units * PAY / EMISSION - paid) < 1e-14
        assert reserve - paid >= 0
    assert abs(60 * 2 * PAY - 1.1061888) < 1e-12

    l1, l2 = [params[0] for params in SIGNALS]
    gain = 1/(1+l1*l1*mu) - 1/(1+l2*l2*mu)
    i, j = np.unravel_index(gain.argmax(), gain.shape)
    wave = 2*pi*sqrt(l1*l2)
    geometric_wave = 2*pi*DX / hypot(freq[i], freq[j])
    print(f"equal-DC susceptibility peak {wave:.2f}m, finite modes {(i+1, j+1)}, "
          f"geometric wavelength {geometric_wave:.2f}m, gain={gain[i,j]:.6f}, "
          f"critical gain/motility={1/gain[i,j]:.5f}")
    for n in (200, 1000):
        density = n/WORLD**2
        print(f"N={n}, spacing={1/sqrt(density):.2f}m, per air cell={density*DX**2:.3f}, "
              f"per short disk={density*pi*l1*l1:.2f}, per wavelength square={density*wave**2:.1f}")


if __name__ == "__main__":
    check_terrain()
    passage_fixture()
    stand_crossings()
    check_signals()
