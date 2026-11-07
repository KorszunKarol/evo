import importlib.util
import json
import math
from pathlib import Path
import sqlite3

import pytest

spec = importlib.util.spec_from_file_location('oee_score', Path(__file__).resolve().parents[2] / 'tools/oee/score.py')
score = importlib.util.module_from_spec(spec)
spec.loader.exec_module(score)


def make_db(path, populations, births=(), deaths=()):
    con = sqlite3.connect(path)
    con.executescript('''
        CREATE TABLE ticks(tick INTEGER PRIMARY KEY, plant_count INTEGER);
        CREATE TABLE events(id INTEGER PRIMARY KEY, tick INTEGER, type TEXT, entity_id INTEGER, genome_id INTEGER, payload_json TEXT);
        CREATE TABLE entity_snapshots(tick INTEGER, entity_id INTEGER, kind TEXT, genome_id INTEGER, species_id INTEGER, age REAL, alive INTEGER, payload_json TEXT);
    ''')
    birth_times = {entity: tick for tick, entity, genome in births}
    for tick, entities in populations.items():
        con.execute('INSERT INTO ticks VALUES (?,?)', (tick, 100))
        for entity, genome in entities:
            payload = {'lineage': {'lineage_id': entity}, 'ecology_signature': {'grass_energy': 10, 'prey_energy': 0}}
            age = (tick - birth_times.get(entity, 0)) / 60
            con.execute('INSERT INTO entity_snapshots VALUES (?,?,?,?,?,?,?,?)', (tick, entity, 'creature', genome, 1, age, 1, json.dumps(payload)))
    for tick, entity, genome in births:
        con.execute('INSERT INTO events(tick,type,entity_id,genome_id,payload_json) VALUES (?,?,?,?,?)', (tick, 'entity_spawn', entity, genome, json.dumps({'lineage_id': entity, 'parent_a': 1})))
    for tick, entity, genome in deaths:
        con.execute('INSERT INTO events(tick,type,entity_id,genome_id,payload_json) VALUES (?,?,?,?,?)', (tick, 'entity_death', entity, genome, '{}'))
    con.commit()
    con.close()
    return path


def test_static_population_has_no_change_or_novelty(tmp_path):
    db = make_db(tmp_path / 'static.sqlite', {tick: [(1, 10), (2, 20)] for tick in range(0, 241, 10)})
    report = score.score_run(db, persistence_seconds=1)
    assert len(report['windows']) == 5
    assert all(w['change'] == 0 and w['novelty_genomes'] == 0 for w in report['windows'])
    assert report['windows'][-1]['persistent_lineages'] == 2
    assert report['windows'][-1]['activity']['real_total'] > 0


def test_injected_genotypes_become_novel_only_after_persistence(tmp_path):
    births = [(1 + 60 * i, 2 + i, 20 + i) for i in range(4)]
    populations = {tick: [(1, 10)] + [(entity, genome) for born, entity, genome in births if born <= tick] for tick in range(0, 301, 1)}
    report = score.score_run(make_db(tmp_path / 'new.sqlite', populations, births), persistence_seconds=1)
    assert report['windows'][0]['novelty_genomes'] == 0
    assert all(w['novelty_genomes'] == 1 and w['change'] == 1 for w in report['windows'][1:5])
    assert report['windows'][-1]['partial']


def test_clonal_population_equals_its_neutral_shadow(tmp_path):
    births = [(30, 2, 10), (90, 3, 10)]
    populations = {tick: [(1, 10)] + [(entity, genome) for born, entity, genome in births if born <= tick] for tick in range(0, 241, 10)}
    report = score.score_run(make_db(tmp_path / 'clone.sqlite', populations, births), persistence_seconds=1)
    assert report['birth_events_replayed'] == 2
    for window in report['windows']:
        assert window['activity']['excess_mean'] == pytest.approx(0)
        assert window['activity']['excess_total'] == pytest.approx(0)


def test_predator_series_lags_prey_by_injected_offset():
    prey = [math.sin(i * 0.09) for i in range(400)]
    predators = [math.sin((i - 7) * 0.09) for i in range(400)]
    result = score.lagged_cross_correlation(prey, predators, max_lag=20)
    assert result['peak']['lag_samples'] == 7
    assert result['peak']['correlation'] == pytest.approx(1)


def test_missing_prey_diet_is_skipped_not_called_herbivore(tmp_path):
    db = make_db(tmp_path / 'missing.sqlite', {tick: [(1, 10)] for tick in (0, 60, 120)})
    con = sqlite3.connect(db)
    con.execute("UPDATE entity_snapshots SET payload_json = ?", (json.dumps({'lineage': {'lineage_id': 1}, 'ecology_signature': {'grass_energy': 20}}),))
    con.commit()
    con.close()
    report = score.score_run(db, persistence_seconds=1)
    assert report['correlations'] is None
    assert all(w['trophic_counts'] is None and w['novelty_phenotype_bins'] is None for w in report['windows'])
    assert any('ecology_signature.prey_energy' in limitation['missing_field'] for limitation in report['limitations'])


def test_extinct_short_lived_injection_never_scores(tmp_path):
    populations = {tick: [(1, 10)] + ([(2, 20)] if 10 <= tick < 40 else []) for tick in range(0, 181, 10)}
    db = make_db(tmp_path / 'short.sqlite', populations, [(10, 2, 20)], [(40, 2, 20)])
    report = score.score_run(db, persistence_seconds=1)
    assert all(w['change'] == 0 and w['novelty_genomes'] == 0 for w in report['windows'])
    assert 20 not in report['activity_by_genome']


def test_constant_correlation_is_undefined():
    assert score.lagged_cross_correlation([1] * 50, [1] * 50)['peak'] is None


def test_initial_random_creature_age_does_not_prove_lineage_persistence(tmp_path):
    db = make_db(tmp_path / 'age.sqlite', {tick: [(1, 10)] for tick in range(0, 60)})
    con = sqlite3.connect(db)
    con.execute('UPDATE entity_snapshots SET age=1000')
    con.commit()
    con.close()
    report = score.score_run(db, persistence_seconds=1)
    assert len(report['windows']) == 1
    assert not report['windows'][0]['partial']
    assert report['windows'][0]['persistent_lineages'] == 0
    assert report['windows'][0]['activity']['real_total'] == 0
    assert report['windows'][0]['activity']['shadow_total'] == 0


def test_shadow_uses_same_lineage_persistence_mask_after_parent_death(tmp_path):
    populations = {tick: ([(1, 10)] if tick < 80 else []) + ([(2, 10)] if tick >= 50 else []) for tick in range(0, 181, 10)}
    db = make_db(tmp_path / 'replacement.sqlite', populations, [(50, 2, 10)], [(80, 1, 10)])
    report = score.score_run(db, persistence_seconds=1)
    assert all(w['activity']['excess_total'] == 0 for w in report['windows'])
    # Both lose the persistent parent at 80; child's genotype has old ancestry,
    # but child's observed lineage does not qualify until tick 110.
    assert report['windows'][1]['activity']['real_total'] == 3


def test_genome_handles_recover_unsigned_cpp_identity(tmp_path):
    report = score.score_run(make_db(tmp_path / 'unsigned.sqlite', {tick: [(1, -1)] for tick in (0, 60, 120)}), persistence_seconds=1)
    assert (1 << 64) - 1 in report['activity_by_genome']
    assert -1 not in report['activity_by_genome']
