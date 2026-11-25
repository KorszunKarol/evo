#!/usr/bin/env python3
"""One-page comparison of finished tools/oee/run.py batches, from retained outputs only.

    python3 -B tools/oee/full_report.py RUN_DIR [RUN_DIR ...] [--json out.json] [--markdown out.md]

Per seed it reads run.json, scoreboard.json, resolved_scenario.json and alive_genomes.cohort and
combines: the score.py scoreboard; a genetic herbivore/carnivore census of the living cohort
(body.mass_density > 780 is a carnivore, as founder seeding and phenotype_builder.cpp read it);
analysis/brain_schur/memory_probes.py odd-mode and memory probes (when that script exists); and
the behavioral_oee.py archive hull expansion of each window's trophic mix. Nothing is written
unless --json/--markdown are given, so run directories stay read-only.
"""
from __future__ import annotations

import argparse
import importlib.util
import json
import math
from pathlib import Path
import statistics
import struct
import sys
import time

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from behavioral_oee import convex_hull_linf_margin  # noqa: E402
from score import _FlatTable  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
CARNIVORE_DENSITY = 780.0
TROPHIC_ROLES = ('herbivore', 'carnivore', 'omnivore', 'unfed')
HULL_DELTA = 0.02  # behavioral_oee.archive_hull_expansion default
PER_SEED_ENV = {'SIM_RUN_ID', 'SIM_OUTPUT_DIR', 'SIM_STEPS', 'EVOL_GENOME_SEED', 'EVOL_REPRODUCTION_SEED',
                'EVOL_EXPORT_ALIVE_GENOME_COHORT'}


def seed_dirs(batch):
    dirs = [d for d in batch.iterdir() if d.is_dir() and d.name != 'pilot' and (d / 'run.json').is_file()]
    return sorted(dirs, key=lambda d: (not d.name.isdigit(), int(d.name) if d.name.isdigit() else 0, d.name))


def read_json(path):
    return json.loads(path.read_text()) if path.is_file() else None


def scoreboard_metrics(board):
    windows = board['windows']
    final = windows[-1]
    novelty = [w['novelty_phenotype_bins'] for w in windows]
    trophic = final['trophic_counts']
    means = (board.get('complexity_end') or {}).get('means') or {}
    corr = board.get('correlations') or {}

    def peak(key):
        value = (corr.get(key) or {}).get('peak')
        return value and value['correlation']

    return {
        'persistent_lineages': final['persistent_lineages'],
        'species': final['species_count'],
        'shannon': final['species_shannon'],
        'species_trend': board['species_trend']['species_count'],
        'shannon_trend': board['species_trend']['species_shannon'],
        'change_total': sum(w['change'] for w in windows),
        'phenotype_novelty_total': None if any(v is None for v in novelty) else sum(novelty),
        **{f'trophic_{role}': trophic[role] if trophic else None for role in TROPHIC_ROLES},
        'brain_connections_end': means.get('brain_connections'),
        'brain_nodes_end': means.get('brain_nodes'),
        'body_segments_end': means.get('body_segments'),
        'corr_herbivore_to_carnivore': peak('herbivore_to_carnivore'),
        'corr_plant_to_herbivore': peak('plant_to_herbivore'),
        'last_snapshot_min': board['last_creature_snapshot_tick'] / 3600 if board.get('last_creature_snapshot_tick') else None,
    }


def read_cohort(path):
    """[(genome_id, genome table)] of an EVOGCOH1 cohort."""
    data = path.read_bytes()
    if data[:8] != b'EVOGCOH1':
        raise ValueError(f'{path} is not an EVOGCOH1 cohort')
    count = struct.unpack_from('<Q', data, 12)[0]
    offset, genomes = 20, []
    for _ in range(count):
        genome_id, size = struct.unpack_from('<QQ', data, offset)
        offset += 16
        blob = data[offset:offset + size]
        offset += size
        genomes.append((genome_id, _FlatTable(blob, struct.unpack_from('<I', blob, 0)[0])))
    return genomes


def genetic_census(genomes):
    carnivores = sum(1 for _, g in genomes if (body := g.table(5)) is not None and body.scalar(2, 'f') > CARNIVORE_DENSITY)
    return {'alive': len(genomes), 'herbivores': len(genomes) - carnivores, 'carnivores': carnivores,
            'carnivore_fraction': carnivores / len(genomes) if genomes else None}


def load_memory_probes(path):
    if path is None or not path.is_file():
        return None
    spec = importlib.util.spec_from_file_location('memory_probes', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def memory_summary(mp, cohort, curl, limit):
    """memory_probes.main's per-seed census, with a smaller trajectory-probe sample."""
    brains = [mp.Brain(affinity, curl) for _, affinity in mp.read_cohort(cohort)]
    if not brains:
        return {'affinity_brains': 0}
    gains = [mp.odd_self_gains(b) for b in brains]
    candidates = [(b, pair) for b, g in zip(brains, gains) for pair, gain in enumerate(g) if gain > 1.0]
    trials = [mp.pitchfork_trial(b, pair) for b, pair in candidates]
    persistent = sum(1 for t in trials if min(abs(v) for v in t) > 0.05)
    rng = np.random.default_rng(20261125)  # memory_probes.main's sampling seed
    sample = np.sort(rng.choice(len(brains), size=min(limit, len(brains)), replace=False))
    probes = [mp.probe(brains[int(i)]) for i in sample]

    def half_life(group, label):
        values = [p[group][label]['half_life_steps'] for p in probes]
        decayed = [v for v in values if v is not None]
        return statistics.median(decayed) if decayed else None

    return {'affinity_brains': len(brains), 'odd_pairs_gt_1': len(candidates),
            'brains_with_odd_pair_gt_1': len({id(b) for b, _ in candidates}),
            'pitchfork_persistent': persistent, 'probe_sample': len(probes),
            'half_life_visual_small': half_life('visual', 'small_animal'),
            'half_life_visual_large': half_life('visual', 'large_animal'),
            'half_life_plume_plant': half_life('plume', 'air_plant'),
            'half_life_plume_meat': half_life('plume', 'air_meat'),
            'hankel_eff_rank': statistics.median(p['plume']['history_hankel_eff_rank'] for p in probes)}


def trophic_hull(board):
    """Coordinate 2 of behavioral_oee.py on window trophic-mix vectors (fractions of persistent
    rows by realised role): a window expands when its mix is outside the convex hull of all
    earlier windows by more than delta in L-infinity."""
    vectors, expansions = [], []
    for window in board['windows']:
        counts = window['trophic_counts']
        total = sum(counts.values()) if counts else 0
        if not total:
            continue
        v = np.array([counts[role] / total for role in TROPHIC_ROLES])
        if vectors:
            margin, _ = convex_hull_linf_margin(v, np.array(vectors))
            expansions.append(max(0.0, margin - HULL_DELTA))
        vectors.append(v)
    if not expansions:
        return None
    return {'windows_scored': len(expansions), 'windows_expanding': sum(e > 0 for e in expansions),
            'expansion_total': sum(expansions), 'expansion_max': max(expansions)}


def seed_report(directory, mp, probe_limit):
    run = read_json(directory / 'run.json')
    report = {'seed': directory.name, 'status': run.get('status'), 'error': run.get('error'),
              'wall_s': run.get('wall_seconds'), 'peak_telemetry_mb': (run.get('peak_telemetry_bytes') or 0) / 1e6,
              'environment': run.get('environment', {})}
    board = read_json(directory / 'scoreboard.json')
    if board is not None:
        report['scoreboard'] = scoreboard_metrics(board)
        report['trophic_hull'] = trophic_hull(board)
    cohort = directory / 'alive_genomes.cohort'
    if cohort.is_file():
        genomes = read_cohort(cohort)
        report['census'] = genetic_census(genomes)
        if mp is not None:
            scenario = read_json(directory / 'resolved_scenario.json') or {}
            curl = scenario.get('reproduction', {}).get('affinity_curl', True)
            report['memory'] = memory_summary(mp, cohort, curl, probe_limit)
    return report


def batch_report(path, mp, probe_limit):
    summary = read_json(path / 'run_summary.json') or {}
    seeds = [seed_report(d, mp, probe_limit) for d in seed_dirs(path)]
    return {'name': path.name, 'path': str(path), 'minutes': summary.get('minutes'),
            'binary_sha256': summary.get('sim_binary_sha256'), 'status': summary.get('status'), 'seeds': seeds}


def environment_differences(batches):
    envs = []
    for batch in batches:
        env = batch['seeds'][0]['environment'] if batch['seeds'] else {}
        envs.append({k: v for k, v in env.items() if k not in PER_SEED_ENV})
    keys = sorted({k for env in envs for k in env})
    return {k: [env.get(k) for env in envs] for k in keys if len({env.get(k) for env in envs}) > 1}


def fmt(value):
    if value is None:
        return '—'
    if isinstance(value, float):
        if not math.isfinite(value):
            return str(value)
        return f'{value:.0f}' if abs(value) >= 100 else f'{value:.2f}' if abs(value) >= 1 else f'{value:.3f}'
    return str(value)


def cell(batch, section, key):
    values = [(s.get(section) or {}).get(key) for s in batch['seeds']]
    numbers = [v for v in values if isinstance(v, (int, float)) and not isinstance(v, bool)]
    per_seed = ' / '.join(fmt(v) for v in values)
    if not numbers:
        return per_seed or '—'
    return f'**{fmt(sum(numbers) / len(numbers))}** ({per_seed})'


SECTIONS = [
    ('Scoreboard (score.py; diversity and trophic counts at the final window)', 'scoreboard', [
        ('persistent_lineages', 'persistent lineages'), ('species', 'species'), ('shannon', 'Shannon (nats)'),
        ('species_trend', 'species slope / window'), ('shannon_trend', 'Shannon slope / window'),
        ('change_total', 'change (new persistent lineages)'), ('phenotype_novelty_total', 'phenotype novelty bins'),
        ('trophic_herbivore', 'realised herbivores'), ('trophic_carnivore', 'realised carnivores'),
        ('trophic_omnivore', 'realised omnivores'), ('trophic_unfed', 'unfed'),
        ('brain_connections_end', 'brain connections (end, persistent)'), ('brain_nodes_end', 'brain hidden units (end)'),
        ('body_segments_end', 'body segments (end)'),
        ('corr_herbivore_to_carnivore', 'peak corr herbivore→carnivore'), ('corr_plant_to_herbivore', 'peak corr plant→herbivore'),
        ('last_snapshot_min', 'last snapshot (sim min)')]),
    (f'Genetic census of the living cohort (mass_density > {CARNIVORE_DENSITY:.0f} = carnivore)', 'census', [
        ('alive', 'alive genomes'), ('herbivores', 'genetic herbivores'), ('carnivores', 'genetic carnivores'),
        ('carnivore_fraction', 'carnivore fraction')]),
    ('AffinityBrain memory (analysis/brain_schur/memory_probes.py; half-lives in 0.05 s steps)', 'memory', [
        ('affinity_brains', 'AffinityBrains'), ('odd_pairs_gt_1', 'odd pitchfork pairs > 1'),
        ('brains_with_odd_pair_gt_1', 'brains with a pair > 1'), ('pitchfork_persistent', 'persistent bistable pairs'),
        ('probe_sample', 'brains probed'), ('half_life_visual_small', 'visual half-life, small animal'),
        ('half_life_visual_large', 'visual half-life, large animal'), ('half_life_plume_plant', 'olfactory half-life, plant plume'),
        ('half_life_plume_meat', 'olfactory half-life, meat plume'), ('hankel_eff_rank', 'plume history Hankel eff. rank')]),
    ('Behavioural OEE (behavioral_oee.py coordinate 2: trophic-mix archive hull expansion)', 'trophic_hull', [
        ('windows_scored', 'windows scored'), ('windows_expanding', 'windows outside past hull'),
        ('expansion_total', 'Σ N_t'), ('expansion_max', 'max N_t')]),
]


def markdown(batches, elapsed, memory_path):
    labels = [chr(ord('A') + i) for i in range(len(batches))]
    lines = ['# OEE full report', '']
    for label, batch in zip(labels, batches):
        sha = (batch['binary_sha256'] or '')[:12] or '—'
        lines.append(f"- **{label}** `{batch['name']}`: {batch['minutes']} min, batch {batch['status']}, sim_app {sha}")
    differences = environment_differences(batches)
    if differences:
        lines += ['', 'Environment differences: ' + '; '.join(
            f"`{k}` " + ' vs '.join(f'{label}={v if v is not None else "unset"}' for label, v in zip(labels, values))
            for k, values in differences.items())]
    lines += ['', '## Runs', '', '| batch | seed | status | wall (s) | peak telemetry (MB) | note |', '|---|---|---|---|---|---|']
    for label, batch in zip(labels, batches):
        for s in batch['seeds']:
            lines.append(f"| {label} | {s['seed']} | {s['status']} | {fmt(s['wall_s'])} | {fmt(s['peak_telemetry_mb'])} | {s['error'] or ''} |")
    header = '| metric | ' + ' | '.join(labels) + ' |'
    for title, section, rows in SECTIONS:
        lines += ['', f'## {title}', '', 'Mean over seeds that report it, then per seed in seed order.', '',
                  header, '|---|' + '---|' * len(batches)]
        lines += [f'| {name} | ' + ' | '.join(cell(b, section, key) for b in batches) + ' |' for key, name in rows]
    lines += ['', 'Behavioural OEE coordinates 1 (conditional MI of cell and outcome) and 3 (Hodge cycling, '
              'security value) need per-individual behaviour cells and cross-play payoffs, which OEE runs do not retain.']
    if memory_path is None:
        lines.append('memory_probes.py not found; memory section skipped (pass --memory-probes).')
    lines += ['', f'_Report built in {elapsed:.1f} s._']
    return '\n'.join(lines) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('runs', nargs='+', type=Path, help='tools/oee/run.py batch directories')
    parser.add_argument('--json', type=Path, help='write the full report as JSON here')
    parser.add_argument('--markdown', type=Path, help='also write the markdown here')
    parser.add_argument('--memory-probes', type=Path, default=ROOT / 'analysis/brain_schur/memory_probes.py')
    parser.add_argument('--probe-limit', type=int, default=2, help='brains per seed for trajectory probes')
    args = parser.parse_args()
    started = time.monotonic()
    memory_path = args.memory_probes if args.memory_probes.is_file() else None
    mp = load_memory_probes(memory_path)
    for path in args.runs:
        if not path.is_dir():
            parser.error(f'{path} is not a directory')
    batches = [batch_report(path.resolve(), mp, args.probe_limit) for path in args.runs]
    elapsed = time.monotonic() - started
    text = markdown(batches, elapsed, memory_path)
    print(text, end='')
    if args.markdown:
        args.markdown.write_text(text)
    if args.json:
        args.json.write_text(json.dumps({'elapsed_s': elapsed, 'memory_probes': str(memory_path) if memory_path else None,
                                         'environment_differences': environment_differences(batches),
                                         'batches': batches}, indent=2) + '\n')


if __name__ == '__main__':
    main()
