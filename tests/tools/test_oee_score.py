import importlib.util
import json
import math
from pathlib import Path
import sqlite3

import pytest

spec = importlib.util.spec_from_file_location('oee_score', Path(__file__).resolve().parents[2] / 'tools/oee/score.py')
score = importlib.util.module_from_spec(spec)
spec.loader.exec_module(score)


def make_db(path, populations, births=(), deaths=(), payloads=None, species_ids=None, plant_counts=None):
    con = sqlite3.connect(path)
    con.executescript('''
        CREATE TABLE ticks(tick INTEGER PRIMARY KEY, plant_count INTEGER);
        CREATE TABLE events(id INTEGER PRIMARY KEY, tick INTEGER, type TEXT, entity_id INTEGER, genome_id INTEGER, payload_json TEXT);
        CREATE TABLE entity_snapshots(tick INTEGER, entity_id INTEGER, kind TEXT, genome_id INTEGER, species_id INTEGER, age REAL, alive INTEGER, payload_json TEXT);
    ''')
    birth_times = {entity: tick for tick, entity, genome in births}
    for tick, entities in populations.items():
        con.execute('INSERT INTO ticks VALUES (?,?)', (tick, plant_counts[tick] if plant_counts else 100))
        for entity, genome in entities:
            payload = {'lineage': {'lineage_id': entity}, 'diet': {'plant_energy': 10, 'prey_energy': 0},
                       'complexity': {'brain_modules': 1, 'brain_hidden_units': 8, 'brain_connections': 32, 'body_segments': 2, 'legs': 4}}
            if payloads:
                payload.update(payloads(tick, entity))
            age = (tick - birth_times.get(entity, 0)) / 60
            species_id = species_ids(tick, entity) if species_ids else 1
            con.execute('INSERT INTO entity_snapshots VALUES (?,?,?,?,?,?,?,?)', (tick, entity, 'creature', genome, species_id, age, 1, json.dumps(payload)))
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
    assert any('diet.{plant_energy,prey_energy}' in limitation.get('missing_field', '') for limitation in report['limitations'])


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


def test_realised_diet_roles_include_exact_thresholds_and_unfed(tmp_path):
    diets = [(0, 0), (91, 9), (90, 10), (10, 90), (9, 91)]
    db = make_db(tmp_path / 'diet.sqlite', {tick: [(i + 1, i + 10) for i in range(5)] for tick in (0, 60, 120)},
                 payloads=lambda tick, entity: {'diet': dict(zip(('plant_energy', 'prey_energy'), diets[entity - 1]))})
    report = score.score_run(db, persistence_seconds=1)
    assert report['windows'][0]['trophic_counts'] == dict.fromkeys(('herbivore', 'carnivore', 'omnivore', 'unfed'), 0)
    assert report['windows'][1]['trophic_counts'] == {'herbivore': 1, 'carnivore': 1, 'omnivore': 2, 'unfed': 1}
    assert report['population_series']['herbivore'] == [0, 1, 1]
    assert report['population_series']['carnivore'] == [0, 1, 1]


def test_phenotype_novelty_ignores_raw_genomes_but_detects_log_bucket(tmp_path):
    births = [(1, 2, 20), (61, 3, 30), (121, 4, 40)]
    populations = {tick: [(1, 10)] + [(entity, genome) for born, entity, genome in births if born <= tick] for tick in range(0, 241)}

    def payload(tick, entity):
        return {'complexity': {'brain_modules': 1, 'brain_hidden_units': 8,
                               'brain_connections': {1: 32, 2: 63, 3: 64, 4: 127}[entity],
                               'body_segments': 2, 'legs': 4}}

    report = score.score_run(make_db(tmp_path / 'phenotype.sqlite', populations, births, payloads=payload), persistence_seconds=1)
    assert [w['novelty_genomes'] for w in report['windows']] == [0, 1, 1, 1, 0]
    assert [w['novelty_phenotype_bins'] for w in report['windows']] == [0, 0, 1, 0, 0]
    assert 'uninformative' in report['definitions']['novelty_genomes']
    assert score._phenotype_bin({'diet': {'plant_energy': 0, 'prey_energy': 0},
                                 'complexity': {'brain_modules': 0, 'brain_connections': 0, 'body_segments': 1, 'legs': 0}}) == ('unfed', 1, 0, 0, -1)


def test_complexity_window_means_maxima_and_known_slopes(tmp_path):
    def payload(tick, entity):
        value = 2 * (tick // 60) + (2 if entity == 1 else 6)
        return {'complexity': {'brain_modules': 1, 'brain_hidden_units': value,
                               'brain_connections': value * 10, 'body_segments': value, 'legs': value * 2}}

    report = score.score_run(make_db(tmp_path / 'complexity.sqlite', {tick: [(1, 10), (2, 20)] for tick in (0, 60, 120, 180)}, payloads=payload), persistence_seconds=1)
    assert report['windows'][0]['complexity'] is None
    assert report['windows'][1]['complexity']['mean'] == {'brain_hidden_units': 6, 'brain_connections': 60, 'body_segments': 6, 'legs': 12}
    assert report['windows'][1]['complexity']['max'] == {'brain_hidden_units': 8, 'brain_connections': 80, 'body_segments': 8, 'legs': 16}
    for summary in ('mean', 'max'):
        assert report['complexity_trend'][summary] == {'brain_hidden_units': 2, 'brain_connections': 20, 'body_segments': 2, 'legs': 4}


def test_species_zero_excluded_from_shannon_and_species_trend(tmp_path):
    def species(tick, entity):
        return 0 if entity == 3 else 2 if entity == 2 and tick < 120 else 1

    report = score.score_run(make_db(tmp_path / 'species.sqlite', {tick: [(1, 10), (2, 20), (3, 30)] for tick in (0, 60, 120, 180)}, species_ids=species), persistence_seconds=1)
    assert [w['species_count'] for w in report['windows']] == [0, 2, 1, 1]
    assert report['windows'][1]['species_unindexed'] == 1
    assert report['windows'][1]['species_shannon'] == pytest.approx(math.log(2))
    assert report['windows'][2]['species_shannon'] == 0
    assert report['species_trend']['species_count'] == pytest.approx(-0.5)
    assert report['species_trend']['species_shannon'] == pytest.approx(-math.log(2) / 2)


def test_population_correlations_use_diet_and_recorded_plant_counts(tmp_path):
    import random
    rng = random.Random(8)
    plants = [0] + [rng.randrange(5) for _ in range(49)]
    herbivores = [plants[i - 2] if i >= 2 else 0 for i in range(50)]
    carnivores = [plants[i - 5] if i >= 5 else 0 for i in range(50)]

    def payload(tick, entity):
        i = tick // 60
        diet = (10, 0) if entity <= herbivores[i] else (0, 10) if entity <= herbivores[i] + carnivores[i] else (5, 5)
        return {'diet': dict(zip(('plant_energy', 'prey_energy'), diet))}

    report = score.score_run(make_db(tmp_path / 'correlation.sqlite', {tick: [(entity, entity + 10) for entity in range(1, 11)] for tick in range(0, 3000, 60)},
                                     payloads=payload, plant_counts={i * 60: count for i, count in enumerate(plants)}), persistence_seconds=1)
    assert report['population_series']['herbivore'] == herbivores
    assert report['population_series']['carnivore'] == carnivores
    assert report['correlations']['herbivore_to_carnivore']['peak']['lag_samples'] == 3
    assert report['correlations']['plant_to_herbivore']['peak']['lag_samples'] == 2
    assert report['correlations']['herbivore_to_carnivore']['peak']['correlation'] == pytest.approx(1)


def test_clone_shadow_limitation_disallows_sign_interpretation(tmp_path):
    report = score.score_run(make_db(tmp_path / 'shadow.sqlite', {tick: [(1, 10)] for tick in (0, 60)}), persistence_seconds=1)
    limitation = next(item for item in report['limitations'] if item['metric'] == 'Bedau-Packard excess activity')
    assert 'not a neutral-selection model' in limitation['status']
    assert 'signs are not interpretable' in limitation['status']


def test_correlations_ignore_extra_anomaly_snapshots_without_interpolation():
    ticks = sorted(list(range(0, 40000, 100)) + [452, 1234, 21871])
    series = {'ticks': ticks,
              'herbivore': [math.sin(tick / 100 * 0.09) if tick % 100 == 0 else 999 for tick in ticks],
              'carnivore': [math.sin((tick / 100 - 7) * 0.09) if tick % 100 == 0 else -999 for tick in ticks],
              'plants': [math.sin((tick / 100 + 3) * 0.09) if tick % 100 == 0 else 555 for tick in ticks]}
    result = score.population_correlations(series)
    assert result['sample_interval_ticks'] == 100
    assert result['selected_ticks'] == list(range(0, 40000, 100))
    assert result['excluded_snapshot_ticks'] == [452, 1234, 21871]
    assert result['herbivore_to_carnivore']['peak']['lag_samples'] == 7
    assert result['plant_to_herbivore']['peak']['lag_samples'] == 3
    assert result['herbivore_to_carnivore']['peak']['correlation'] == pytest.approx(1)


def test_correlations_do_not_fill_missing_regular_snapshots():
    ticks = [tick for tick in range(0, 40000, 100) if tick != 500]
    assert score.population_correlations({'ticks': ticks, 'herbivore': ticks, 'carnivore': ticks, 'plants': ticks}) is None
