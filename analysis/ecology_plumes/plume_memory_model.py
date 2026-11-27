"""Single airborne channel, deterministic passive scalar and paired search microcosm."""
import argparse
from collections import deque
import math
from pathlib import Path
import sys
import numpy as np

DX, AIR, BRAIN, D = 4., .1, .05, 2.05
N, LENGTH, SOURCE = 40, 16., (58., 82.)
RATE, FLOOR = .0538 * 2, .00144815 * .6
KEEP = math.exp(-math.log(2) * AIR / 20)
VERT = DX * np.arange(N + 1)
WAVE = 2 * math.pi / 80
DIFF = D * AIR / DX**2
TAUS = (.12, .25, .60, 1.50, 3.20, 6.00)


def wind(pe, period, t, offset=0.):
    # psi = U*z + U/k [0.35 sin(k*z - phase) + cos(k*x + phase)].
    # Shared vertex differences give east/north face velocities. Each component
    # varies only transverse to itself, including at the open boundary faces.
    u = pe * D / LENGTH
    phase = 2 * math.pi * t / period + offset
    ux = u * (1 + .35 * np.diff(np.sin(WAVE * VERT - phase)) / (DX * WAVE))
    uz = -u * np.diff(np.cos(WAVE * VERT + phase)) / (DX * WAVE)
    return ux, uz


def field(pe, period, offset=0.):
    """70 s from empty. Sample after secretion on ticks 0 and 3 of each air step."""
    q = np.zeros((N, N))
    frames, wind_rows, wind_cols = [], [], []
    source_cell = (int(SOURCE[1] / DX), int(SOURCE[0] / DX))
    emitted = exported = lost = max_cfl = 0.
    for step in range(700):
        ux, uz = wind(pe, period, step * AIR, offset)
        ax = ux[:, None] * AIR / DX
        az = uz[None, :] * AIR / DX
        cfl = np.abs(ax) + np.abs(az) + 4 * DIFF
        max_cfl = max(max_cfl, cfl.max())
        assert max_cfl <= .9
        east, west = DIFF + np.maximum(ax, 0), DIFF + np.maximum(-ax, 0)
        north, south = DIFF + np.maximum(az, 0), DIFF + np.maximum(-az, 0)
        adv = (1 - cfl) * q
        adv[:, 1:] += east * q[:, :-1]
        adv[:, :-1] += west * q[:, 1:]
        adv[1:, :] += north * q[:-1, :]
        adv[:-1, :] += south * q[1:, :]
        exported += (east[:, 0] @ q[:, -1] + west[:, 0] @ q[:, 0]
                     + north[0] @ q[-1] + south[0] @ q[0])
        lost += adv.sum() * (1 - KEEP)
        q = adv * KEEP
        # Six equal tick emissions between transports. Snapshot ticks 0 and 3.
        for ticks in (1, 3, 2):
            q[source_cell] += RATE * ticks / 60
            if ticks != 2:
                frames.append(q / DX**2)
        emitted += RATE * AIR
        assert q.min() >= 0
        assert abs(q.sum() + lost + exported - emitted) < 2e-11
        wind_rows.append(ux)
        wind_cols.append(uz)
    assert abs(q.sum() + lost + exported - emitted) < 2e-11
    return np.array(frames), np.array(wind_rows), np.array(wind_cols), max_cfl, exported / emitted


def gaps_and_shape(frames):
    # Fixed, cell-centred probes at 4..24 m downstream and +/-12 m laterally.
    cloud = frames[300:, 17:24, 15:21]
    hits = cloud > FLOOR
    lengths = []
    switching = 0
    for line in hits.reshape(len(hits), -1).T:
        edges = np.flatnonzero(np.diff(line))
        if len(edges) >= 2:
            switching += 1
        lengths.extend((b - a) * AIR for a, b in zip(edges[:-1], edges[1:]) if line[a])
    # Shape from concentration-weighted second moments in the whole map.
    q = frames[300::10]
    z, x = np.indices(q.shape[1:])
    q = q / q.sum((1, 2), keepdims=True)
    x = x - (q * x).sum((1, 2), keepdims=True)
    z = z - (q * z).sum((1, 2), keepdims=True)
    xx, zz, xz = [(q * v).sum((1, 2)) for v in (x*x, z*z, x*z)]
    delta = np.hypot(xx - zz, 2 * xz)
    elongation = np.sqrt((xx + zz + delta) / (xx + zz - delta))
    gaps = np.asarray(lengths)
    fraction = np.mean((gaps >= .5) & (gaps <= 3)) if len(gaps) else 0.
    return len(gaps), np.median(gaps) if len(gaps) else 0., fraction, switching, np.median(elongation)


def connected_reach(frames):
    """Downwind cell-centre distance in the source-connected above-floor component."""
    source = (int(SOURCE[1] / DX), int(SOURCE[0] / DX))
    reaches = []
    for grid in frames[600::20]:
        active = grid > FLOOR
        pending = deque([source] if active[source] else [])
        active[source] = False
        far = source[1]
        while pending:
            z, x = pending.popleft()
            far = max(far, x)
            for j, i in ((z-1, x), (z+1, x), (z, x-1), (z, x+1)):
                if 0 <= j < N and 0 <= i < N and active[j, i]:
                    active[j, i] = False
                    pending.append((j, i))
        reaches.append((far-source[1]) * DX)
    return np.percentile(reaches, (0, 50, 100))


def sample(grid, x, z):
    # Zero ghost cells as in concentration(). Agents stay in the interior.
    x, z = x / DX - .5, z / DX - .5
    i, j = np.floor(x).astype(int), np.floor(z).astype(int)
    a, b = x - i, z - j
    return ((1-b) * ((1-a)*grid[j, i] + a*grid[j, i+1])
            + b * ((1-a)*grid[j+1, i] + a*grid[j+1, i+1]))


def turn(cue, contact, upwind_lateral, memory, fast, slow, slow_tau=1.50):
    # Same stereo tracking, speed and wind cues. On blank samples, only the
    # casting term differs. Read old states, then take one triangular Schur step.
    direct = np.clip(cue + .65 * upwind_lateral, -1, 1)
    action = np.where(contact, direct, np.clip(2 * slow, -1, 1) * memory)
    fast_new = fast + (-math.expm1(-BRAIN/.12)) * (cue - fast)
    slow_new = slow + (-math.expm1(-BRAIN/slow_tau)) * (fast - slow)
    return action, fast_new, slow_new


def search(data, slow_tau=1.50, brain_steps=800):
    frames, ux, uz = data[:3]
    rng = np.random.default_rng(731)
    count = 256
    # Both groups get exactly the same starting poses and no source coordinates.
    x, z, heading = [np.tile(v, 2) for v in (
        SOURCE[0] + rng.uniform(5, 24, count),
        SOURCE[1] + rng.uniform(-12, 12, count),
        rng.uniform(-math.pi, math.pi, count))]
    memory = np.arange(2 * count) >= count
    fast, slow = np.zeros_like(x), np.zeros_like(x)
    arrived = np.zeros_like(memory)
    # Record bilateral observations only from the stateless group, so the two
    # controllers replay exactly the same empirical Hankel words.
    cues, contacts, winds = [], [], []
    for n in range(brain_steps):
        i = 300 + n // 2
        cs, sn = np.cos(heading), np.sin(heading)
        grid = frames[600 + n]
        left = sample(grid, x-.15*sn, z+.15*cs)
        right = sample(grid, x+.15*sn, z-.15*cs)
        on = np.maximum(left, right) > FLOOR
        # Stereo shared-EMA difference cancels its common denominator identically.
        cue = np.where(on, np.tanh(30 * np.log((left+FLOOR)/(right+FLOOR))), 0.)
        u = np.interp(z, VERT[:-1]+DX/2, ux[i])
        w = np.interp(x, VERT[:-1]+DX/2, uz[i])
        lateral = (u*sn - w*cs) / np.maximum(np.hypot(u, w), 1e-12)
        cues.append(cue[:count:4])
        contacts.append(on[:count:4])
        winds.append(lateral[:count:4])
        steer, fast, slow = turn(cue, on, lateral, memory, fast, slow, slow_tau)
        heading += 1.8 * BRAIN * steer
        x = np.clip(x + 1.5 * BRAIN * np.cos(heading), 3., N*DX-3)
        z = np.clip(z + 1.5 * BRAIN * np.sin(heading), 3., N*DX-3)
        arrived |= np.hypot(x-SOURCE[0], z-SOURCE[1]) <= 2.0
    base, mem = np.split(arrived, 2)
    return (base.sum(), mem.sum(), (~base & mem).sum(), (base & ~mem).sum(),
            np.stack((cues, contacts, winds), axis=-1))


def rank(pasts, futures, memory):
    # H[p,f] = final turn after p concatenated with f, cold state per entry.
    # Vectorize the Cartesian product. All words in one block have equal length.
    fast = np.zeros((len(pasts), len(futures)))
    slow = np.zeros_like(fast)
    for block in (pasts[:, None, :, :], futures[None, :, :, :]):
        for sample_index in range(block.shape[2]):
            cue, on, wind_lat = block[:, :, sample_index, :].transpose(2, 0, 1)
            action, fast, slow = turn(cue, on, wind_lat, memory, fast, slow)
    power = np.linalg.svd(np.broadcast_to(action, fast.shape), compute_uv=False)**2
    if power.sum() == 0:
        return 0.
    p = power[power > 0] / power.sum()
    return np.exp(-p @ np.log(p))


def rank_checks(trace):
    rng = np.random.default_rng(140)
    def words(duration):
        # Sample starts uniformly from the common observer traces.
        t = rng.integers(0, len(trace)-duration+1, 64)
        j = rng.integers(0, trace.shape[1], 64)
        return trace[t[:, None] + np.arange(duration), j[:, None]]
    past, future = words(30), words(3)
    return [rank(past, future, use_memory) for use_memory in (False, True)]


def standard_rank():
    # Shorter pasts padded on the left with neutral input leave cold state at zero.
    past = [(0,0), (0,-1), (0,1), (-1,1), (1,-1), (-1,-1), (1,1)]
    future = [(0,0,-1), (0,0,1), (-1,0,0), (1,0,0), (0,-1,0), (0,1,0),
              (-1,1,0), (1,-1,0)]
    def encode(words):
        s = np.asarray(words)
        return np.stack((s, s != 0, np.zeros_like(s)), axis=-1)
    return [rank(encode(past), encode(future), use) for use in (False, True)]


def adaptation():
    scales = np.geomspace(1, 100, 9)[:, None]
    gamma = -math.expm1(-BRAIN/1.5)
    for eps in (0., FLOOR):
        for shared in (True, False):
            m = scales * np.ones((1, 2)) * .002
            max_scale_error = 0.
            for tick in range(600):
                pair = np.array([.003, .0015]) * (1 + .4*math.sin(tick/12) if tick < 100 else 1.)
                c = scales * pair
                y = np.log((c+eps)/(m+eps))
                max_scale_error = max(max_scale_error, np.abs(y-y[0]).max())
                m += gamma*((c.mean(axis=1, keepdims=True) if shared else c)-m)
            diff = y[:, 0]-y[:, 1]
            print(f"EMA shared={shared} eps={eps:.7f} stereo[1x,100x]={diff[[0,-1]]}"
                  f" max output scale error={max_scale_error:.6g}")


def archived_replay(path, traces):
    # Preserve the historic input placement for a within-genome comparison.
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "brain_schur"))
    import hankel_memory as hm

    records = hm.load_cohort_affinity_tables(path)
    ids = np.random.default_rng(20261125).choice(len(records), min(12, len(records)), replace=False)
    banks = [([(), (-1,), (1,), (-1,1), (1,-1), (-1,-1), (1,1)],
              [(0,0,-1), (0,0,1), (-1,0,0), (1,0,0), (0,-1,0), (0,1,0),
               (-1,1,0), (1,-1,0)])]
    # Same 7x8 design and same sample indices on the two empirical fields.
    for trace in traces:
        rng = np.random.default_rng(140)
        def words(count, duration):
            times = rng.integers(0, len(trace)-duration+1, count)
            agents = rng.integers(0, trace.shape[1], count)
            return [tuple(trace[t:t+duration, a, 0]) for t, a in zip(times, agents)]
        banks.append(([()] + words(2, 1) + words(4, 2), words(8, 3)))
    ranks = []
    for i in ids:
        run = hm.affinity_runner(records[i][1])
        ranks.append([hm.effective_rank(hm.hankel_matrix(p, f, run))[0] for p, f in banks])
    ranks = np.asarray(ranks)
    print("nonzero counts", (ranks > 0).sum(axis=0), "medians among nonzero",
          [np.median(column[column > 0]) if np.any(column > 0) else 0. for column in ranks.T])
    print("archived paired brains", len(ids), "of", len(records),
          "median ranks [original, calm, shifting]", np.median(ranks, axis=0),
          "counts above 1.06", (ranks > 1.06).sum(axis=0))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cohort", type=Path, help="also replay 12 frozen archived AffinityBrains")
    args = parser.parse_args()
    print("Pe16 T | complete gaps / median s / fraction 0.5..3 s / switching of 42 / aspect / CFL / export")
    candidates = []
    for pe in (0, 4, 8, 10, 12, 14, 16, 20, 24, 32, 80):
        periods = (4, 6, 8) if pe in (8, 10, 14, 16, 20, 24) else (2, 4, 6, 8, 12, 24)
        for period in ((8,) if pe == 0 else periods):
            data = field(pe, period)
            n, med, frac, switch, shape = gaps_and_shape(data[0][::2])
            cfl, exported = data[-2:]
            print(f"{pe:2d} {period:2d} | {n:3d} {med:4.1f} {frac:5.2f} {switch:2d} {shape:5.2f} {cfl:.4f} {exported:.4f}")
            # Geometry and occupancy alone choose the field for held-out navigation.
            if n >= 10 and frac >= .5 and switch >= 3 and shape >= 1.5 and exported < .2:
                candidates.append((pe, period))
    print("qualifying sampled settings", candidates)
    # Mid-grid fixed hypothesis, or first qualifying setting by Pe then period.
    chosen = (12, 6) if (12, 6) in candidates or not candidates else candidates[0]
    cohort_traces = []
    for pe, period in ((0, 8), chosen):
        for phase in ((0.,) if pe == 0 else (0., 1.7, 3.4)):
            base, mem, wins, losses, trace = search(field(pe, period, phase))
            if phase == 0.:
                cohort_traces.append(trace)
            print(f"navigation Pe={pe} T={period} phase={phase}: {base}/256 {mem}/256;"
                  f" paired +{wins}/-{losses}; empirical ranks {rank_checks(trace)}")
    for pe, period in ((0, 8), (chosen[0], math.inf), chosen):
        print(f"60 s microcosm Pe={pe}, T={period}, arrivals/discordant",
              search(field(pe, period), brain_steps=600)[:4])
    frozen = search(field(chosen[0], math.inf))
    print("frozen phase=0, matched Pe, arrivals/256 and discordant counts", frozen[:4])
    data = field(*chosen)
    print("source-connected reach, min/median/max m", connected_reach(data[0]))
    for tau in TAUS:
        print(f"T/tau={chosen[1]/tau:.2f} tau={tau:.2f} arrivals={search(data,tau)[:2]}")
    print("standard word ranks", standard_rank())
    print("founder 20 Hz alphas", -np.expm1(-BRAIN / np.array(TAUS)))
    adaptation()
    if args.cohort:
        archived_replay(args.cohort, cohort_traces)


if __name__ == "__main__":
    main()
