# Autonomous Strategy Deep Telemetry Forensics Prompt

You are analyzing `/home/karolito/evolution-sim` on branch `work/sim`.

Do not edit code. Do not delete artifacts. Your job is to deeply inspect the telemetry SQLite databases from the autonomous patch strategy validation sprint and explain what the creatures actually did, not just whether the aggregate report passed.

## Context

The sprint added:

- movement cost into ecological fitness accounting:
  - `sim/src/motor_system.cpp`
  - `sim/src/evolution_pressure_system.cpp`
  - `tests/sim/test_evolution_pressure.cpp`
- validation presets:
  - `patch_autonomous_strategy_validation`
  - `patch_autonomous_strategy_no_scaffold`

Build and tests passed:

```bash
cmake --build --preset linux-release --target sim_tests sim_app -j 2
ctest --test-dir build/linux-release --output-on-failure
```

Full tests were `247/247`.

## Main Artifacts

Analyze both runs:

```text
output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_validation
output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_no_scaffold
```

DB paths:

```text
output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_validation/patch_autonomous_strategy_validation_12000_fullfeed/telemetry.sqlite
output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_no_scaffold/patch_autonomous_strategy_no_scaffold_12000_fullfeed/telemetry.sqlite
```

Reports:

```text
output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_validation/patch_ecology_report.json
output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_no_scaffold/patch_ecology_report.json
```

## Known Facts To Verify And Extend

Both runs reported:

- final tick: `11999`
- final creatures: `511`
- final plants: `857`
- births: `818`
- deaths: `467`
- `offspring_matured`: `621`
- last feeding event tick: `11856`
- births after last feeding event: `36`
- report anomalies:
  - critical: `patch_report_births_after_feeding_ceased`
  - warning: `patch_report_memory_saturation`

Initial manual probes suggested:

- InputOnly and no-scaffold aggregate behavior is identical.
- Late births are mostly asexual: `33` asexual, `3` sexual.
- Late births are spread across `36` unique parent IDs.
- Many late parents still had hundreds of energy in sampled entity snapshots.
- After tick `11856`, sampled brain decisions still have `final_eat=true` around 31%, but no feeding events succeed.
- In late sampled brain decisions, `best_patch_id` and `current_patch_id` are usually invalid, despite patch sensors and memory being enabled.

Treat those as hypotheses to confirm or falsify.

## Questions To Answer

1. Are the 36 late births ecologically plausible delayed reproduction from stored energy, or a reproduction loophole?
2. Why do feeding events stop after tick `11856` while plants remain nonzero and brain decisions still often request eating?
3. Are creatures camping boundaries, stuck on terrain/water, outside plant patches, or failing access checks?
4. Are late successful reproducers spatially clustered, lineage-clustered, species-clustered, or patch-clustered?
5. Do late parents have recent feeding history, high stored energy, or large one-time inherited/invested energy?
6. Does `patch_report_births_after_feeding_ceased` need a better rule, such as considering stored energy, reproduction energy reserves, recent `final_eat` attempts, plant accessibility, or births-per-energy rather than simple last feeding tick?
7. Is `memory_saturation` harmless in these runs, or associated with invalid patch IDs, boundary behavior, or loss of patch discrimination?
8. Is the no-scaffold preset truly autonomous, or is there another non-obvious guidance path still driving survival?

## Suggested Commands

Start with schema and integrity:

```bash
cd /home/karolito/evolution-sim

for preset in patch_autonomous_strategy_validation patch_autonomous_strategy_no_scaffold; do
  run="${preset}_12000_fullfeed"
  db="output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/$preset/$run/telemetry.sqlite"
  echo "== $preset =="
  sqlite3 "$db" "pragma integrity_check; .tables"
done
```

Use Python for JSON-heavy analysis:

```bash
python3 - <<'PY'
import sqlite3, json, pathlib, collections, statistics, math

base = pathlib.Path("output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521")
presets = ["patch_autonomous_strategy_validation", "patch_autonomous_strategy_no_scaffold"]

for preset in presets:
    db = base / preset / f"{preset}_12000_fullfeed" / "telemetry.sqlite"
    con = sqlite3.connect(db)
    print("\\n==", preset, "==")

    print("tables:", [r[0] for r in con.execute("select name from sqlite_master where type='table' order by name")])
    print("ticks:", con.execute("select max(tick), creature_count, plant_count, births_total, deaths_total, mean_energy from ticks order by tick desc limit 1").fetchone())
    print("events:", con.execute("select type,count(*) from events group by type order by type").fetchall())
    print("anomalies:", con.execute("select code,severity,count(*) from anomalies group by code,severity").fetchall())

    # Windowed ecology.
    print("bin, feeds, births, deaths, matured, mean_creatures, mean_plants, mean_energy")
    for row in con.execute("""
        with bins as (
          select (tick/600)*600 b,
                 avg(creature_count) mean_creatures,
                 avg(plant_count) mean_plants,
                 avg(mean_energy) mean_energy,
                 max(births_total)-min(births_total) births,
                 max(deaths_total)-min(deaths_total) deaths
          from ticks group by b
        ),
        f as (select (tick/600)*600 b, count(*) feeds from events where type='feeding_event' group by b),
        m as (select (tick/600)*600 b, count(*) matured from events where type='offspring_matured' group by b)
        select bins.b, coalesce(f.feeds,0), births, deaths, coalesce(m.matured,0),
               round(mean_creatures,1), round(mean_plants,1), round(mean_energy,2)
        from bins left join f on f.b=bins.b left join m on m.b=bins.b order by bins.b
    """):
        print(row)

    # Late births.
    late_births = []
    for tick, entity_id, payload in con.execute("select tick,entity_id,payload_json from events where type='entity_spawn' and tick>11856 order by tick,id"):
        late_births.append((tick, entity_id, json.loads(payload)))
    print("late_birth_count", len(late_births))
    print("late_asexual_vs_sexual", collections.Counter("asexual" if p.get("asexual") else "sexual" for _,_,p in late_births))
    print("late_founder_lineages", collections.Counter(p.get("founder_lineage") for _,_,p in late_births).most_common())
    print("late_birth_patches", collections.Counter(p.get("birth_patch_id") for _,_,p in late_births).most_common(20))
    print("late_parent_a_top", collections.Counter(p.get("parent_a") for _,_,p in late_births).most_common(20))

    # Feeding distribution by windows.
    for lo, hi in [(0,600), (9000,9600), (10800,11400), (11400,11857), (11857,12000)]:
        rows = con.execute("""
          select entity_id, count(*) feeds, sum(json_extract(payload_json,'$.energy_transferred')) energy
          from events where type='feeding_event' and tick>=? and tick<?
          group by entity_id order by feeds desc limit 20
        """, (lo, hi)).fetchall()
        print("feeders", lo, hi, rows)

    # Brain decisions around stop.
    for lo, hi in [(11400,11857), (11857,12000)]:
        cnt = eat = best_valid = current_valid = 0
        energies = []
        forage = []
        desired = []
        for (payload,) in con.execute("select payload_json from events where type='brain_output' and tick>=? and tick<?", (lo, hi)):
            p = json.loads(payload)
            if "final_eat" not in p:
                continue
            cnt += 1
            eat += int(bool(p.get("final_eat")))
            if p.get("best_patch_id", 4294967295) != 4294967295:
                best_valid += 1
            if p.get("current_patch_id", 4294967295) != 4294967295:
                current_valid += 1
            energies.append(float(p.get("energy_frac", 0.0)))
            forage.append(float(p.get("forage_option", 0.0)))
            desired.append(float(p.get("desired_speed", 0.0)))
        print("brain_window", lo, hi, {
            "decisions": cnt,
            "eat_frac": eat / cnt if cnt else None,
            "best_valid_frac": best_valid / cnt if cnt else None,
            "current_valid_frac": current_valid / cnt if cnt else None,
            "energy_mean": statistics.mean(energies) if energies else None,
            "forage_mean": statistics.mean(forage) if forage else None,
            "desired_speed_mean": statistics.mean(desired) if desired else None,
        })

    # Parent snapshots for late parents.
    parents = sorted({p.get("parent_a") for _,_,p in late_births if p.get("parent_a")} |
                     {p.get("parent_b") for _,_,p in late_births if p.get("parent_b")})
    print("unique_late_parents", len(parents))
    for pid in parents[:80]:
        rows = con.execute("""
          select tick, energy, age, x, z
          from entity_snapshots
          where entity_id=? and tick>=10800
          order by tick
        """, (pid,)).fetchall()
        if rows:
            print("parent_snapshot", pid, rows[:3], "...", rows[-3:])
PY
```

## Extra Analyses To Add

Please go beyond the script above:

- Build per-entity timelines for the late-birth parents:
  - feeding events
  - brain `final_eat`
  - movement/actuation cost
  - patch memory events
  - entity snapshots
  - reproduction attempts from `reproduction_funnel`
- Compare late reproducers vs non-reproducers with similar age:
  - energy
  - position
  - species
  - founder lineage
  - patch memory quality
  - recent eating attempts
  - movement cost
- Inspect whether `entity_id` values with large jumps are stable IDs or EnTT IDs; do not assume they are dense.
- Inspect whether plants are present but inaccessible:
  - use `patch_snapshots`
  - `plant_patch_summaries`
  - feeding event payloads
  - entity positions near bounds
- Investigate invalid patch IDs in brain decisions:
  - are creatures outside `EcoPatchGrid`?
  - are perception snapshots stale?
  - are patch sensors disabled accidentally?
  - is `best_patch_id` only emitted when memory has a viable target?
- Compare both presets directly:
  - if tables are identical, prove that with table-level counts/hashes or row checks.
  - if not identical, identify the earliest divergent tick and subsystem.

## Deliverable

Write a concise but evidence-heavy report:

1. Verdict: real bug, plausible ecology, report-gate false positive, or inconclusive.
2. Timeline of the feeding shutdown and late births.
3. Individual-creature evidence for late parents.
4. Behavioral diagnosis: what are agents doing after feeding stops?
5. Whether no-scaffold autonomy is still credible.
6. Specific code or telemetry improvements recommended next.
7. Exact SQL/Python snippets used, plus artifact paths.

Do not hide warnings. If the evidence says the run is alive but behaviorally shallow, say that directly.
