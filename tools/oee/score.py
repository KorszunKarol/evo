"""Offline persistence-filtered OEE measurements; no simulation state is changed."""
from __future__ import annotations

import argparse
from collections import Counter
import itertools
import json
import math
import os
from pathlib import Path
import random
import sqlite3
import struct


def lagged_cross_correlation(leading, following, max_lag=None):
    """Positive lag means `following` trails `leading`; Pearson on overlapping samples."""
    n = len(leading)
    if n != len(following):
        raise ValueError('population series lengths differ')
    limit = min(n - 3, max_lag if max_lag is not None else n // 4)
    points = []
    for lag in range(-max(0, limit), max(0, limit) + 1):
        x = leading[max(0, -lag):min(n, n - lag)]
        y = following[max(0, lag):min(n, n + lag)]
        if len(x) < 3:
            continue
        mx, my = sum(x) / len(x), sum(y) / len(y)
        vx, vy = sum((v - mx) ** 2 for v in x), sum((v - my) ** 2 for v in y)
        value = sum((a - mx) * (b - my) for a, b in zip(x, y)) / math.sqrt(vx * vy) if vx and vy else None
        points.append({'lag_samples': lag, 'correlation': value, 'overlap': len(x)})
    valid = [p for p in points if p['correlation'] is not None]
    peak = max(valid, key=lambda p: (p['correlation'], -abs(p['lag_samples']))) if valid else None
    return {'peak': peak, 'series': points, 'convention': 'positive lag: second series follows first; maximum positive Pearson correlation'}


def population_correlations(population_series):
    """Use the dominant observed snapshot grid; anomaly snapshots do not set cadence."""
    ticks = population_series['ticks']
    fields = ('herbivore', 'carnivore', 'plants')
    if len(ticks) < 3 or any(population_series[field] is None for field in fields):
        return None
    if any(len(population_series[field]) != len(ticks) for field in fields):
        raise ValueError('population series lengths differ')
    intervals = Counter(b - a for a, b in zip(ticks, ticks[1:]) if b > a)
    if not intervals:
        return None
    cadence = max(intervals, key=lambda interval: (intervals[interval], interval))
    phases = Counter(tick % cadence for tick in ticks)
    phase = max(phases, key=lambda offset: (phases[offset], -offset))
    indices = [index for index, tick in enumerate(ticks) if tick % cadence == phase]
    selected_ticks = [ticks[index] for index in indices]
    if len(selected_ticks) < 3 or any(b - a != cadence for a, b in zip(selected_ticks, selected_ticks[1:])):
        return None
    series = {field: [population_series[field][index] for index in indices] for field in fields}
    return {'herbivore_to_carnivore': lagged_cross_correlation(series['herbivore'], series['carnivore']),
            'plant_to_herbivore': lagged_cross_correlation(series['plants'], series['herbivore']),
            'sample_interval_ticks': cadence, 'selected_ticks': selected_ticks,
            'excluded_snapshot_ticks': [tick for tick in ticks if tick % cadence != phase],
            'cadence_selection': 'most frequent positive adjacent tick interval, modal phase; recorded contiguous grid only, no interpolation'}


class _FlatTable:
    # Field indices follow proto/genome.fbs. Bounds are checked by struct/unpack and slicing checks.
    def __init__(self, data, pos):
        self.data, self.pos = data, pos

    def field(self, index):
        vtable = self.pos - struct.unpack_from('<i', self.data, self.pos)[0]
        size = struct.unpack_from('<H', self.data, vtable)[0]
        offset = struct.unpack_from('<H', self.data, vtable + 4 + index * 2)[0] if 4 + index * 2 < size else 0
        return self.pos + offset if offset else None

    def scalar(self, index, fmt='I', default=0):
        p = self.field(index)
        return struct.unpack_from('<' + fmt, self.data, p)[0] if p is not None else default

    def table(self, index):
        p = self.field(index)
        return _FlatTable(self.data, p + struct.unpack_from('<I', self.data, p)[0]) if p is not None else None

    def vector(self, index, tables=False, fmt='I'):
        p = self.field(index)
        if p is None:
            return []
        start = p + struct.unpack_from('<I', self.data, p)[0]
        length = struct.unpack_from('<I', self.data, start)[0]
        if start + 4 + length * struct.calcsize(fmt) > len(self.data):
            raise ValueError('truncated FlatBuffer vector')
        if tables:
            return [_FlatTable(self.data, start + 4 + i * 4 + struct.unpack_from('<I', self.data, start + 4 + i * 4)[0]) for i in range(length)]
        return list(struct.unpack_from('<' + fmt * length, self.data, start + 4))


GROWN_LABEL_BASE = 0x00100000  # genome_ops.cpp kGrownLabelBase: links added by NEAT growth


def _f32(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]


def _finite(x, fallback=0.0):
    return x if math.isfinite(x) else fallback


CURL_PAIRS = ((0, 1), (0, 2), (0, 3), (1, 2), (1, 3), (2, 3))  # kCurlPairs in brain_affinity.cpp


def _affinity_counts(brain):
    """(hidden units, physical synapses) of CompileAffinityBrain (brain_affinity.cpp), replayed in
    float32 so the soft-threshold edge set matches the compiled brain exactly. Physical synapses are
    developed edges W = soft_thresh(rx_eff_j . tx_i, theta), rx_eff = (I + J) rx with J the
    block-diagonal skew curl, plus modulator couplings |U| > 0.05."""
    n_in = min(brain.scalar(0, 'H', 41), 42)  # absent field = schema default 41; contract has 42
    n_out = min(brain.scalar(1, 'H', 8), 8)
    n_hp = min(brain.scalar(2, 'B', 6), 12)
    dim = min(max(brain.scalar(3, 'B', 8), 2), 8)
    theta = _f32(min(max(_finite(brain.scalar(4, 'f', 0.65), 0.65), 0.25), 2.0))
    in_tx, hid_tx, hid_rx, out_rx, ch_u, curl_sym, curl_anti = (
        brain.vector(i, fmt='f') for i in (5, 6, 7, 10, 16, 21, 22))
    n_hid = 2 * n_hp
    tx = [[0.0] * dim for _ in range(n_in + n_hid)]
    rx = [[0.0] * dim for _ in range(n_hid + n_out)]
    sign = [1.0 if c < dim // 2 else -1.0 for c in range(dim)]  # reflection: antisymmetric channels flip
    for i in range(n_in):
        if (i + 1) * dim <= len(in_tx):
            tx[i] = [_finite(in_tx[i * dim + c]) for c in range(dim)]
    for k in range(n_hp):
        if (k + 1) * dim <= len(hid_tx):
            tx[n_in + 2 * k] = [_finite(hid_tx[k * dim + c]) for c in range(dim)]
            tx[n_in + 2 * k + 1] = [_finite(hid_tx[k * dim + c]) * sign[c] for c in range(dim)]
        if (k + 1) * dim <= len(hid_rx):
            rx[2 * k] = [_finite(hid_rx[k * dim + c]) for c in range(dim)]
            rx[2 * k + 1] = [_finite(hid_rx[k * dim + c]) * sign[c] for c in range(dim)]
    for o in range(n_out):
        if (o + 1) * dim <= len(out_rx):
            rx[n_hid + o] = [_finite(out_rx[o * dim + c]) for c in range(dim)]
    half = dim // 2
    curl = [[0.0] * dim for _ in range(dim)]
    for n, (a, b) in enumerate(CURL_PAIRS):
        if b >= half:
            continue
        s = _f32(min(max(_finite(curl_sym[n]), -2.0), 2.0)) if n < len(curl_sym) else 0.0
        t = _f32(min(max(_finite(curl_anti[n]), -2.0), 2.0)) if n < len(curl_anti) else 0.0
        curl[a][b], curl[b][a] = s, -s
        curl[a + half][b + half], curl[b + half][a + half] = t, -t
    if any(v != 0.0 for row in curl for v in row):
        for j, r in enumerate(rx):
            eff = []
            for c in range(dim):
                lo = 0 if c < half else half
                acc = r[c]
                for b in range(lo, lo + half):
                    if b != c:
                        acc = _f32(acc + _f32(curl[c][b] * r[b]))
                eff.append(acc)
            rx[j] = eff
    edges = 0
    for r in rx:
        for t in tx:  # output nodes carry no ligand (tx = 0), so they never source an edge
            raw = 0.0
            for c in range(dim):
                raw = _f32(raw + _f32(r[c] * t[c]))
            if _f32(abs(raw) - theta) > 1e-6:
                edges += 1
    u_couplings = sum(1 for idx in range(min(len(ch_u), dim * 4)) if abs(min(max(_finite(ch_u[idx]), -2.5), 2.5)) > 0.05)
    return n_hid, edges + u_couplings


def _brain_counts(kind, mlp, neat, rnn, affinity=None):
    """(hidden units, expressed connections, NEAT hidden nodes, NEAT grown links); matches
    BrainComponent telemetry: inputs/outputs are not hidden units, disabled NEAT genes don't count."""
    if kind == 3 and affinity:
        return (*_affinity_counts(affinity), 0, 0)
    if kind == 0 and mlp:
        return sum(mlp.vector(2)), len(mlp.vector(3)), 0, 0
    if kind == 1 and neat:
        hidden = sum(1 for node in neat.vector(2, True) if node.scalar(1, 'B') == 1)
        enabled = [conn for conn in neat.vector(3, True) if conn.scalar(3, '?')]
        return hidden, len(enabled), hidden, sum(1 for conn in enabled if conn.scalar(4) >= GROWN_LABEL_BASE)
    if kind == 2 and rnn:
        return rnn.scalar(2, default=16), sum(len(rnn.vector(i)) for i in (3, 4, 5, 6, 9)), 0, 0
    raise ValueError('missing brain table in cohort genome')


def cohort_complexity(path, persistent_genomes):
    if path is None:
        return None
    data = Path(path).read_bytes()
    if data[:8] != b'EVOGCOH1' or len(data) < 20 or struct.unpack_from('<I', data, 8)[0] != 1:
        raise ValueError('invalid genome cohort header (expected EVOGCOH1 version 1)')
    count = struct.unpack_from('<Q', data, 12)[0]
    offset, records = 20, []
    for _ in range(count):
        genome_id, size = struct.unpack_from('<QQ', data, offset)
        offset += 16
        genome_data = data[offset:offset + size]
        if len(genome_data) != size:
            raise ValueError('truncated genome cohort')
        offset += size
        if genome_id not in persistent_genomes:
            continue
        genome = _FlatTable(genome_data, struct.unpack_from('<I', genome_data, 0)[0])
        modules = genome.vector(11, True)
        brains = [_brain_counts(m.scalar(0, 'B'), m.table(1), m.table(2), m.table(3)) for m in modules]
        if not modules:
            brains = [_brain_counts(genome.scalar(7, 'B'), genome.table(8), genome.table(9), genome.table(10), genome.table(20))]
        for field in (12, 13):
            auxiliary = genome.table(field)
            if auxiliary and auxiliary.table(2 if field == 12 else 0):
                brains.append(_brain_counts(0, auxiliary.table(2 if field == 12 else 0), None, None))
        body = genome.table(5)
        plan = body.table(4) if body else None
        segments = plan.vector(0, True) if plan else None
        records.append({'genome_id': genome_id, 'brain_nodes': sum(b[0] for b in brains),
                        'brain_connections': sum(b[1] for b in brains),
                        'neat_hidden': sum(b[2] for b in brains), 'neat_grown_links': sum(b[3] for b in brains),
                        'body_segments': len(segments) if segments is not None else None,
                        'legs': sum(2 for s in segments if s.scalar(2, '?')) if segments is not None else None})
    if offset != len(data):
        raise ValueError('unexpected trailing bytes in genome cohort')
    return {'scope': 'end-of-run cohort intersected with genomes of persistent lineages alive at last snapshot; excludes unobserved final snapshot interval; modules plus gating/preference networks; brain_nodes = hidden units only; NEAT counts enabled links; EvoRnn counts all gate matrices',
            'cohort_genomes': count, 'persistent_genomes': len(records), 'genomes': records,
            'means': {key: sum(values) / len(values) if values else None for key in ('brain_nodes', 'brain_connections', 'neat_hidden', 'neat_grown_links', 'body_segments', 'legs')
                      for values in [[r[key] for r in records if r[key] is not None]]}}


def _diet(payload):
    diet = payload.get('diet', {})
    if 'plant_energy' not in diet or 'prey_energy' not in diet:
        return None
    plant, prey = max(0, diet['plant_energy']), max(0, diet['prey_energy'])
    total = plant + prey
    if not total:
        return 'unfed'
    fraction = prey / total
    return 'herbivore' if fraction < 0.1 else 'carnivore' if fraction > 0.9 else 'omnivore'


def _phenotype_bin(payload):
    role = _diet(payload)
    complexity = payload.get('complexity', {})
    if role is None or any(key not in complexity for key in ('body_segments', 'legs', 'brain_modules', 'brain_connections')):
        return None
    connections = complexity['brain_connections']
    bucket = math.floor(math.log2(connections)) if connections > 0 else -1
    return role, complexity['body_segments'], complexity['legs'], complexity['brain_modules'], bucket


def _slope(points):
    if len(points) < 2:
        return None
    mean_x = sum(x for x, _ in points) / len(points)
    mean_y = sum(y for _, y in points) / len(points)
    variance = sum((x - mean_x) ** 2 for x, _ in points)
    return sum((x - mean_x) * (y - mean_y) for x, y in points) / variance


def score_run(db_path, cohort_path=None, persistence_seconds=60, shadow_seed=0):
    if persistence_seconds <= 0:
        raise ValueError('persistence_seconds must be positive')
    window_ticks = round(persistence_seconds * 60)
    connection = sqlite3.connect(Path(db_path).resolve().as_uri() + '?mode=ro', uri=True)
    connection.row_factory = sqlite3.Row
    try:
        schema = {table: [row['name'] for row in connection.execute(f'PRAGMA table_info({table})')]
                  for table in ('ticks', 'events', 'entity_snapshots')}
        required = {'ticks': {'tick', 'plant_count'}, 'events': {'id', 'tick', 'type', 'entity_id', 'genome_id', 'payload_json'},
                    'entity_snapshots': {'tick', 'entity_id', 'kind', 'genome_id', 'species_id', 'age', 'alive', 'payload_json'}}
        for table, columns in required.items():
            if columns - set(schema[table]):
                raise ValueError(f'{table} missing columns: {sorted(columns - set(schema[table]))}')
        tick_rows = list(connection.execute('SELECT tick,plant_count FROM ticks ORDER BY tick'))
        if not tick_rows:
            raise ValueError('telemetry has no ticks')
        end_tick = tick_rows[-1]['tick']
        event_types = dict(connection.execute('SELECT type,count(*) FROM events GROUP BY type'))
        events = connection.execute("SELECT tick,type,entity_id,genome_id,payload_json FROM events WHERE type IN ('entity_spawn','entity_death') ORDER BY tick,id")
        event_iter = iter(events)
        next_event = next(event_iter, None)
        snapshots = connection.execute("SELECT tick,entity_id,genome_id,species_id,age,alive,payload_json FROM entity_snapshots WHERE kind='creature' ORDER BY tick,entity_id")
        first_seen, lineage_by_entity = {}, {}
        founders, seen_genomes, seen_bins, qualified, ever_counted = set(), set(), set(), set(), set()
        activity, shadow_activity, living = Counter(), Counter(), {}
        rng = random.Random(shadow_seed)
        windows = []
        n_windows = math.ceil((end_tick + 1) / window_ticks)
        for index in range(n_windows):
            windows.append({'index': index, 'start_tick': index * window_ticks, 'end_tick': min((index + 1) * window_ticks - 1, end_tick),
                            'partial': (index + 1) * window_ticks > end_tick + 1,
                            'change': 0, 'novelty_genomes': 0, 'novelty_phenotype_bins': 0,
                            'persistent_lineages': 0, 'species_count': 0, 'species_unindexed': 0,
                            'species_shannon': None, 'trophic_counts': None,
                            'activity': None, 'complexity': None})
        series_h, series_c, series_p, sample_ticks = [], [], [], []
        missing_diet = missing_complexity = missing_phenotype = False
        complexity_fields = ('brain_hidden_units', 'brain_connections', 'body_segments', 'legs')
        last_plant = tick_rows[0]['plant_count']
        plant_iter = iter(tick_rows)
        next_plant = next(plant_iter, None)
        birth_events, missing_shadow_parents = 0, 0
        initial_tick = None
        for tick, group in itertools.groupby(snapshots, key=lambda row: row['tick']):
            rows = [(dict(row), json.loads(row['payload_json'])) for row in group if row['alive']]
            for row, _ in rows:
                # SQLite stores the C++ uint64 genome handle through signed int64.
                row['genome_id'] &= (1 << 64) - 1
            if initial_tick is None:
                initial_tick = tick
                for row, payload in rows:
                    lineage = payload.get('lineage', {}).get('lineage_id')
                    if lineage is None:
                        raise ValueError('entity_snapshots.payload_json.lineage.lineage_id is required')
                    founders.add(lineage)
                    seen_genomes.add(row['genome_id'])
                    phenotype = _phenotype_bin(payload)
                    if phenotype is not None:
                        seen_bins.add(phenotype)
                    living[row['entity_id']] = row['genome_id']
                    first_seen[lineage] = tick
            while next_event is not None and next_event['tick'] <= tick:
                event = next_event
                payload = json.loads(event['payload_json'])
                if event['type'] == 'entity_spawn':
                    birth_events += 1
                    lineage = payload.get('lineage_id')
                    if lineage is not None:
                        first_seen.setdefault(lineage, event['tick'])
                    if living:
                        living[event['entity_id']] = rng.choice(list(living.values()))
                    else:
                        missing_shadow_parents += 1
                elif event['type'] == 'entity_death':
                    living.pop(event['entity_id'], None)
                next_event = next(event_iter, None)
            if any(_diet(payload) is None for _, payload in rows):
                missing_diet = True
            current_lineages = set()
            for row, payload in rows:
                lineage = payload.get('lineage', {}).get('lineage_id')
                if lineage is None:
                    raise ValueError('entity_snapshots.payload_json.lineage.lineage_id is required')
                lineage_by_entity[row['entity_id']] = lineage
                first_seen.setdefault(lineage, tick)
                current_lineages.add(lineage)
                if tick - first_seen[lineage] >= window_ticks:
                    qualified.add(lineage)
            index = min(tick // window_ticks, max(0, n_windows - 1))
            if not windows:
                continue
            window = windows[index]
            persistent_rows = [(row, payload) for row, payload in rows if lineage_by_entity[row['entity_id']] in qualified]
            persistent = current_lineages & qualified
            new = persistent - ever_counted
            ever_counted.update(persistent)
            window['change'] += len(new - founders)
            genomes = {r['genome_id'] for r, _ in persistent_rows}
            new_genomes = genomes - seen_genomes
            window['novelty_genomes'] += len(new_genomes)
            seen_genomes.update(genomes)
            diet_rows = [(row, _diet(payload)) for row, payload in persistent_rows]
            if any(diet is None for _, diet in diet_rows):
                missing_diet = True
            phenotypes = [_phenotype_bin(payload) for _, payload in persistent_rows]
            if any(phenotype is None for phenotype in phenotypes):
                missing_phenotype = True
            bins = {phenotype for phenotype in phenotypes if phenotype is not None}
            window['novelty_phenotype_bins'] += len(bins - seen_bins)
            seen_bins.update(bins)
            counts = Counter(row['species_id'] for row, _ in persistent_rows if row['species_id'] != 0)
            total = sum(counts.values())
            entropy = -sum((v / total) * math.log(v / total) for v in counts.values()) if total else 0
            trophic = Counter(role for _, role in diet_rows if role is not None)
            structures = [payload.get('complexity', {}) for _, payload in persistent_rows]
            complete_structures = all(all(key in structure for key in complexity_fields) for structure in structures)
            if not complete_structures:
                missing_complexity = True
            window_complexity = None
            if structures and complete_structures:
                window_complexity = {
                    'lineage_count': len(persistent),
                    'mean': {key: sum(s[key] for s in structures) / len(structures) for key in complexity_fields},
                    'max': {key: max(s[key] for s in structures) for key in complexity_fields},
                }
            activity.update(genomes)
            shadow_genomes = {living[row['entity_id']] for row, _ in persistent_rows if row['entity_id'] in living}
            shadow_activity.update(shadow_genomes)
            real_total, shadow_total = sum(activity.values()), sum(shadow_activity.values())
            real_mean = real_total / len(activity) if activity else 0
            shadow_mean = shadow_total / len(shadow_activity) if shadow_activity else 0
            window.update({'persistent_lineages': len(persistent), 'species_count': len(counts),
                           'species_unindexed': sum(row['species_id'] == 0 for row, _ in persistent_rows),
                           'species_shannon': entropy,
                           'trophic_counts': {role: trophic[role] for role in ('herbivore', 'carnivore', 'omnivore', 'unfed')} if not missing_diet else None,
                           'complexity': window_complexity,
                           'activity': {'real_total': real_total, 'real_mean': real_mean,
                                        'shadow_total': shadow_total, 'shadow_mean': shadow_mean,
                                        'excess_total': real_total - shadow_total, 'excess_mean': real_mean - shadow_mean,
                                        'real_by_genome': dict(activity), 'shadow_by_genome': dict(shadow_activity)}})
            while next_plant is not None and next_plant['tick'] <= tick:
                last_plant = next_plant['plant_count']
                next_plant = next(plant_iter, None)
            series_h.append(trophic['herbivore'])
            series_c.append(trophic['carnivore'])
            series_p.append(last_plant)
            sample_ticks.append(tick)
        limitations = [{'metric': 'Bedau-Packard excess activity',
                        'status': 'the clone shadow is not a neutral-selection model; excess activity signs are not interpretable yet'}]
        if missing_diet or not sample_ticks:
            for window in windows:
                window['trophic_counts'] = None
            limitations.append({'metric': 'trophic counts and predator/prey/plant correlations',
                                'missing_field': 'entity_snapshots.payload_json.diet.{plant_energy,prey_energy}',
                                'where': 'sim/src/telemetry/telemetry_system.cpp creature_payload', 'status': 'skipped'})
        if missing_phenotype or missing_diet:
            for window in windows:
                window['novelty_phenotype_bins'] = None
            limitations.append({'metric': 'phenotype novelty',
                                'missing_field': 'entity_snapshots.payload_json.diet.{plant_energy,prey_energy} and complexity.{brain_modules,brain_connections,body_segments,legs}',
                                'where': 'sim/src/telemetry/telemetry_system.cpp creature_payload', 'status': 'skipped'})
        if missing_complexity:
            limitations.append({'metric': 'per-window complexity',
                                'missing_field': 'entity_snapshots.payload_json.complexity.{brain_hidden_units,brain_connections,body_segments,legs}',
                                'where': 'sim/src/telemetry/telemetry_system.cpp creature_payload', 'status': 'incomplete windows skipped'})
        complexity_trend = {summary: {key: _slope([(w['index'], w['complexity'][summary][key]) for w in windows if w['complexity'] is not None])
                                     for key in complexity_fields} for summary in ('mean', 'max')}
        species_trend = {key: _slope([(w['index'], w[key]) for w in windows if w['persistent_lineages']])
                         for key in ('species_count', 'species_shannon')}
        persistent_genomes = genomes if sample_ticks else set()
        complexity = cohort_complexity(cohort_path, persistent_genomes)
        if cohort_path is None:
            limitations.append({'metric': 'end-of-run complexity', 'missing_field': 'EVOL_EXPORT_ALIVE_GENOME_COHORT output', 'where': 'runner environment', 'status': 'skipped'})
        population_series = {'ticks': sample_ticks, 'herbivore': None if missing_diet else series_h,
                             'carnivore': None if missing_diet else series_c, 'plants': series_p}
        correlations = population_correlations(population_series)
        return {'format_version': 2, 'source': str(db_path), 'persistence_seconds': persistence_seconds,
                'end_tick': end_tick, 'last_creature_snapshot_tick': sample_ticks[-1] if sample_ticks else None, 'schema': schema, 'event_types': event_types,
                'definitions': {'baseline': 'initial cohort genomes and phenotype bins are already seen; initial lineages do not count as change',
                                'persistence': 'lineage_id alive for >= window duration; birth events/initial snapshot establish start; qualification only at observed alive snapshots; no lookahead',
                                'windows': 'change/novelty sum within window; diversity/trophic counts/complexity at final available snapshot; partial final window marked',
                                'activity': 'cumulative one presence per genome per creature snapshot, restricted to lineages qualified at that snapshot; extinct genome activity retained; mean over all previously active genomes',
                                'shadow': 'offline clone inheritance null: exact observed birth/death entity schedule; birth inherits genome of a uniformly random living shadow creature; identical observed lineage persistence mask for real and shadow; fixed world/demography, no mutation; not a neutral simulation or canonical selection-free mutation model',
                                'diet': 'cumulative realised prey/(plant+prey); <0.1 herbivore, >0.9 carnivore, otherwise omnivore; zero total=unfed',
                                'novelty': 'phenotype bin=(trophic role,body_segments,legs,brain_modules,floor(log2(brain_connections))); zero connections bucket=-1; first persistent observation counts once',
                                'novelty_genomes': 'uninformative: raw genome identity novelty closely tracks births/change because every birth mutates',
                                'complexity_trend': 'OLS slope per persistence window across window-end means/maxima; empty windows omitted',
                                'species_trend': 'OLS slope per persistence window, omitting windows with no persistent lineages',
                                'species_shannon': 'natural logarithms, creature abundance weighted; species 0 excluded from count and Shannon denominator'},
                'windows': windows, 'complexity_end': complexity, 'complexity_trend': complexity_trend,
                'species_trend': species_trend, 'correlations': correlations,
                'population_series': population_series,
                'activity_by_genome': dict(activity), 'shadow_activity_by_genome': dict(shadow_activity),
                'shadow_seed': shadow_seed, 'birth_events_replayed': birth_events,
                'shadow_births_without_living_parent': missing_shadow_parents, 'limitations': limitations}
    finally:
        connection.close()


def write_scoreboard(report, output_dir):
    output = Path(output_dir).resolve()
    allowed = Path(__file__).resolve().parents[2] / '.local/oee'
    if not output.is_relative_to(allowed):
        raise ValueError('scoreboard output must be inside .local/oee')
    output.mkdir(parents=True, exist_ok=True)
    (output / 'scoreboard.json').write_text(json.dumps(report, indent=2, allow_nan=False) + '\n')
    os.environ['MPLCONFIGDIR'] = str(output / 'matplotlib')
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    runs = report.get('runs', [report])
    fig, axes = plt.subplots(3, 1, figsize=(10, 10), constrained_layout=True)
    for index, run in enumerate(runs):
        windows = run['windows']
        x = [w['end_tick'] / 3600 for w in windows]
        axes[0].plot(x, [w['change'] for w in windows], label=f'run {index + 1} change')
        axes[0].plot(x, [w['novelty_phenotype_bins'] for w in windows], '--', label=f'run {index + 1} phenotype novelty')
        axes[1].plot(x, [w['species_shannon'] for w in windows], label=f'run {index + 1}')
        axes[2].plot(x, [w['activity']['excess_total'] if w['activity'] else None for w in windows], label=f'run {index + 1}')
    for ax, title in zip(axes, ('Persistent change and novelty', 'Persistent species Shannon diversity (nats)', 'Cumulative presence activity: real minus offline clone shadow')):
        ax.set_title(title)
        ax.set_xlabel('sim minutes')
        ax.legend()
        ax.grid(alpha=.2)
    fig.savefig(output / 'scoreboard.png', dpi=140)
    plt.close(fig)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('databases', nargs='+', type=Path)
    parser.add_argument('--cohort', type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--persistence-seconds', type=float, default=60)
    parser.add_argument('--shadow-seed', type=int, default=0)
    args = parser.parse_args()
    if args.cohort and len(args.databases) > 1:
        parser.error('--cohort requires exactly one database')
    runs = [score_run(db, args.cohort, args.persistence_seconds, args.shadow_seed) for db in args.databases]
    write_scoreboard(runs[0] if len(runs) == 1 else {'runs': runs}, args.output)


if __name__ == '__main__':
    main()
