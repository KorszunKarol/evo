# Niche Ecology v1 Baseline

Status: working ecological mechanic; long-term biodiversity still requires validation.

## Confirmed

- Plant species expose differentiated ecological traits.
- Creatures receive derived ecological trait vectors.
- Herbivore feeding uses soft trait compatibility.
- Toxic and thorn resources produce real costs in live telemetry.
- Same-niche competition pressure increases under higher density.
- Passive ecology signatures are recorded on creature snapshots.
- Feeding remains performant in live runs.

## Live Baseline Runs

Initial validation used bounded forensic runs:

| Run | Ticks | Feeding Events | Avg Feeding Competition | Feeding Avg | Feeding P99 |
|---|---:|---:|---:|---:|---:|
| `default_1800` | 1800 | 8247 | 0.141 | 0.155 ms | 0.347 ms |
| `high_density_1200` | 1200 | 50480 | 0.256 | 1.004 ms | 1.928 ms |

High-density produced substantially more high-competition feeding events and much larger thorn/toxin exposure, confirming that niche costs and pressure are active in live simulation.

## Not Yet Proven

This baseline does not prove that biodiversity persists over long horizons. The next validation layer is the Biodiversity Validation Suite:

- Resource usage entropy.
- Active consumed resource buckets.
- Ecological trait-cluster entropy.
- Competition pressure mean and p95.
- Toxin/thorn damage per consumed energy.
- Telemetry size budget in sampled mode.
- Longer default and high-density runs.
- Competition ablation and rare-specialist invasion experiments.

## Validation Commands

```bash
./tools/qa/run_quality_loop.sh --profile biodiversity_validation
./tools/qa/run_quality_loop.sh --profile competition_ablation
```

The competition ablation profile runs `stability_high_density` twice, using `EVOL_NICHE_COMPETITION_ALPHA=0.08` and `EVOL_NICHE_COMPETITION_ALPHA=0.0`.
