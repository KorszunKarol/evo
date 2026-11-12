#!/usr/bin/env python3
"""Fast predator-prey screens: many product_viewer worlds in parallel, one thread each,
telemetry off, census from the stats log line.

A config is a name plus env overrides; each runs on every seed. `--size` below 160 shrinks the
world with plants, patches and founders scaled by area. Warning: shrunk worlds do not reproduce the
product dynamics (2026-11-12: Z config passed 4/4 at 113 m, collapsed 4/4 at 80 m, mixed at 160 m),
because patch radius, vision and terrain features do not scale. Use 160 for anything you will rely on;
one thread per run gives about twice the batch throughput of 4 workers x 4 runs. Output: one row per run against the bar, and a per-config summary.

usage: microcosm_sweep.py --configs configs.json [--size 113] [--minutes 20] [--seeds 1-6]
                          [--parallel 14] [--binary build/linux-dev-fast/bin/sim_app] [--out dir]
configs.json: {"name": {"EVOL_...": "value", ...}, ...}
"""
import argparse, json, os, re, shutil, statistics as st, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PRODUCT = dict(size=160, plants=4200, patches=28, founders=60)
STATS = re.compile(r'\[t=([\d.]+)s\] entities=\d+ metabolism=(\d+) .*? herbivores=(\d+) ')
# Cumulative adult seconds per breeding state, by diet (ReproductionSystem, same cadence as STATS).
REPRO = re.compile(r'\[repro-state t=[\d.]+s\] carn (.*?) \| herb (.*)')
BREED_STATES = ('cooldown', 'feed_gate', 'unfunded', 'funded_no_mate', 'funded_mate_near', 'funded_bred')


def breed_states(text):
    rows = REPRO.findall(text)
    if not rows:
        return None
    parse = lambda part: {k: float(v) for k, v in (kv.split('=') for kv in part.split())}
    return dict(zip(('carn', 'herb'), map(parse, rows[-1])))


def scaled_world(size):
    k = (size / PRODUCT['size']) ** 2
    return {'SIM_TERRAIN_SIZE': str(size),
            'SIM_INITIAL_PLANTS': str(max(50, round(PRODUCT['plants'] * k))),
            'SIM_PLANT_PATCH_COUNT': str(max(3, round(PRODUCT['patches'] * k))),
            'SIM_INITIAL_POPULATION': str(max(8, round(PRODUCT['founders'] * k)))}


def run(binary, name, seed, overrides, size, minutes, out):
    env = {k: v for k, v in os.environ.items() if not k.startswith(('SIM_', 'EVOL_'))}
    env.update(SIM_PRESET='product_viewer', SIM_STEPS=str(int(minutes * 3600)), SIM_TELEMETRY_PROFILE='off',
               SIM_STATS_INTERVAL_S='30', EVOL_LOG_LEVEL='info', EVOL_WORKER_COUNT='1',
               EVOL_GENOME_SEED=str(seed), EVOL_REPRODUCTION_SEED=str(seed), SIM_OUTPUT_DIR=str(out),
               SIM_RUN_ID=f'{name}_s{seed}', **scaled_world(size), **overrides)
    t0 = time.time()
    proc = subprocess.run([str(binary)], env=env, capture_output=True, text=True)
    census = [(float(t), int(h), int(m) - int(h)) for t, m, h in STATS.findall(proc.stdout + proc.stderr)]
    return dict(config=name, seed=seed, wall_s=time.time() - t0, rc=proc.returncode, census=census,
                breed=breed_states(proc.stdout + proc.stderr))


def judge(census, lo_min, hi_min, area_scale):
    """Bar from the arbiter ruling, with head counts scaled to the product map's area."""
    w = [(h, p) for t, h, p in census if lo_min * 60 <= t <= hi_min * 60]
    if not w:
        return None
    H = [h / area_scale for h, _ in w]; P = [p / area_scale for _, p in w]
    hm = lambda x: st.harmonic_mean(x) if min(x) > 0 else 0.0
    ok = hm(P) >= 15 and min(P) >= 8 and hm(H) >= 100 and min(H) >= 60
    return dict(H_hm=hm(H), H_min=min(H), P_hm=hm(P), P_min=min(P), passed=ok,
                H_gone=next((t / 60 for t, h, _ in census if h == 0), None),
                P_gone=next((t / 60 for t, _, p in census if p == 0), None))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--configs', required=True)
    ap.add_argument('--size', type=int, default=160)
    ap.add_argument('--minutes', type=float, default=20)
    ap.add_argument('--seeds', default='1-6')
    ap.add_argument('--parallel', type=int, default=14)
    ap.add_argument('--binary', default=str(ROOT / 'build/linux-dev-fast/bin/sim_app'))
    ap.add_argument('--out', default=str(ROOT / '.local/microcosm'))
    a = ap.parse_args()
    lo, hi = (int(x) for x in a.seeds.split('-'))
    configs = json.loads(Path(a.configs).read_text())
    out = Path(a.out); out.mkdir(parents=True, exist_ok=True)
    # Run a private copy so a rebuild of the tree cannot replace the binary mid-sweep.
    binary = out / 'sim_app'
    shutil.copy2(a.binary, binary)
    a.binary = str(binary)
    jobs = [(n, s, o) for n, o in configs.items() for s in range(lo, hi + 1)]
    area_scale = (a.size / PRODUCT['size']) ** 2
    t0 = time.time()
    with ThreadPoolExecutor(a.parallel) as pool:
        results = list(pool.map(lambda j: run(a.binary, j[0], j[1], j[2], a.size, a.minutes, out), jobs))
    (out / 'results.json').write_text(json.dumps(results))
    if all(not r['census'] for r in results):
        sys.exit('no run printed a census: the binary predates SIM_STATS_INTERVAL_S (19999c5)')
    window = (a.minutes / 2, a.minutes)
    print(f'{len(jobs)} runs, {a.size} m world ({area_scale:.2f} of product area), {a.minutes:g} min, '
          f'wall {time.time() - t0:.0f} s. Head counts scaled to the product area; bar judged over '
          f'minutes {window[0]:g}-{window[1]:g}.')
    by = {}
    for r in results:
        j = judge(r['census'], *window, area_scale)
        by.setdefault(r['config'], []).append(j)
        if j is None:
            print(f"  {r['config']:>14s} s{r['seed']}: no census (rc {r['rc']})"); continue
        print(f"  {r['config']:>14s} s{r['seed']}: H hm {j['H_hm']:6.1f} min {j['H_min']:6.1f} | "
              f"P hm {j['P_hm']:5.1f} min {j['P_min']:5.1f} | H gone {j['H_gone']} P gone {j['P_gone']} | "
              f"{'PASS' if j['passed'] else 'fail'} ({r['wall_s']:.0f} s)")
    print('summary (per config: passes, both species alive at the end, median H hm, median P hm)')
    for n, js in by.items():
        js = [j for j in js if j]
        alive = sum(j['H_gone'] is None and j['P_gone'] is None for j in js)
        print(f"  {n:>14s}: pass {sum(j['passed'] for j in js)}/{len(js)}, coexist {alive}/{len(js)}, "
              f"H {st.median(j['H_hm'] for j in js):.0f}, P {st.median(j['P_hm'] for j in js):.1f}")
    rows = [r for r in results if r.get('breed')]
    if rows:
        print('adult time by breeding state, all seeds pooled (% of adult seconds; first failing gate wins)')
        for n in by:
            for diet in ('carn', 'herb'):
                tot = {k: sum(r['breed'][diet][k] for r in rows if r['config'] == n) for k in BREED_STATES}
                adult = sum(tot.values()) or 1.0
                body = [r['breed'][diet] for r in rows if r['config'] == n and 'adult_mass' in r['breed'][diet]]
                extra = (f" | adult mass {st.median(b['adult_mass'] for b in body):.3f}"
                         f" cmax {st.median(b['adult_cmax'] for b in body):.0f}") if body else ''
                print(f"  {n:>14s} {diet}: " + ' '.join(f"{k} {100 * v / adult:4.1f}" for k, v in tot.items()) + extra)


if __name__ == '__main__':
    sys.exit(main())
