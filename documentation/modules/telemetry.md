# Telemetry Module

## Overview

The telemetry module captures event-based and aggregate simulation data into a per-run SQLite database. It is designed for post-run agent investigation: an agent can query ticks, system timings, entity snapshots, brain traces, reproduction state, anomalies, and important lifecycle events from one durable file. The system is registered during the **Accounting** stage and accessed by other systems via `SimulationWorld`.

## Files

- `sim/include/evolution/sim/telemetry_system.h`
- `sim/src/telemetry/telemetry_system.cpp`

## Classes

### TelemetrySystem

Central telemetry recorder. It batches prepared SQLite writes inside short transactions, uses WAL mode for low-friction reads, and periodically flushes based on tick cadence or buffered write count.

```cpp
explicit TelemetrySystem(TelemetryConfig config);
TelemetrySystem(const std::filesystem::path& output_dir,
                std::string_view run_id = "default");

void tick(SimulationContext& context);
void flush();
```

### BrainOutputData

Emitted by `BrainInferenceSystem` for each inference step.

```cpp
struct BrainOutputData {
    std::uint32_t entity_id;
    float impulse_x, impulse_z;
    bool jump, eat, attack;
    float hunger, energy_frac, speed;
    std::uint64_t genome_id;
    std::uint32_t species_id;
};
```

### TelemetryConfig

```cpp
struct TelemetryConfig {
    bool enabled{true};
    TelemetryProfile profile{TelemetryProfile::Standard};
    std::filesystem::path output_dir{"output/telemetry"};
    std::string run_id{"default"};
    TelemetryCaptureMode tick_metrics_mode{TelemetryCaptureMode::Always};
    TelemetryCaptureMode system_timing_mode{TelemetryCaptureMode::Always};
    TelemetryCaptureMode event_mode{TelemetryCaptureMode::Important};
    std::uint64_t entity_snapshot_interval_ticks{100};
    bool anomaly_snapshots{true};
    double plant_snapshot_sample_rate{0.05};
    double brain_trace_sample_rate{0.02};
    double movement_trace_sample_rate{0.02};
    std::uint64_t flush_interval_ticks{60};
    std::size_t max_buffered_events{10000};
    bool fail_on_db_error{false};
};
```

Profiles:

| Profile | Purpose |
|---|---|
| `Off` | Disable telemetry entirely. |
| `Lean` | Tick metrics and system timings only; no snapshots or traces. |
| `Standard` | Agent-friendly default with metrics, timings, important events, full creature snapshots, sampled plant snapshots, and sampled traces. |
| `Forensic` | High-detail debugging profile with frequent snapshots and full trace capture. |
| `Custom` | Respect caller-provided capture modes and sample rates. |

## Event Types

Schema version **1**. Complete list of event types:

| Type | Description |
|---|---|
| `SPECIES_CREATED` | A new species has been registered in the species index. |
| `SPECIES_EXTINCT` | A species has no remaining living members. |
| `ENTITY_SPAWN` | An entity has been spawned into the simulation. |
| `ENTITY_DEATH` | An entity has died and been removed. |
| `FEEDING_EVENT` | An entity consumed a food resource. |
| `BRAIN_OUTPUT` | Brain inference output for an entity (emitted by `BrainInferenceSystem`). |
| `GENOME_TRAITS` | Snapshot of an entity's genome trait values. |
| `LINEAGE_LINK` | Parent-child lineage relationship recorded. |
| `MOVEMENT_METRIC` | Per-entity movement statistics. |
| `POPULATION_RESCUE` | Adaptive control triggered a population rescue intervention. |
| `OVERPOPULATION_CULL` | Population control culled excess entities. |
| `REPRODUCTION_FUNNEL` | Aggregate reproduction readiness and blocking counters. |
| `ANOMALY` | Telemetry detected a suspicious runtime condition. |

## Typed Emit API

Instead of a single generic `emit_event()`, TelemetrySystem exposes typed emit methods:

```cpp
void emit_spawn(double sim_time, const SpawnEventData& data);
void emit_feeding(double sim_time, const FeedingEventData& data);
void emit_death(double sim_time, const DeathEventData& data);
void emit_brain_output(double sim_time, const BrainOutputData& data);
void emit_species_created(double sim_time, const SpeciesCreatedData& data);
void emit_species_extinct(double sim_time, const SpeciesExtinctData& data);
void emit_actuation(double sim_time, const ActuationData& data);
void emit_rescue(double sim_time, const RescueEventData& data);
void emit_cull(double sim_time, const CullEventData& data);
void emit_lineage(double sim_time, genetics::GenomeId child, genetics::GenomeId parent_a,
                  genetics::GenomeId parent_b, bool asexual);
void emit_traits(double sim_time, genetics::GenomeId genome_id, const std::vector<float>& traits);
```

Each method stores a compact row in `events` with indexed tick/entity/type columns and a JSON payload for details that do not deserve separate columns.

## Database Schema

The database is written to:

```text
<output_dir>/<run_id>/telemetry.sqlite
```

Primary tables:

| Table | Purpose |
|---|---|
| `runs` | Run metadata, schema version, profile, and resolved config JSON. |
| `ticks` | Per-tick simulation metrics: wall time, population, births/deaths, energy stats, soil nitrogen, anomaly flags. |
| `system_timings` | Per-system timing samples recorded by the scheduler. |
| `events` | Important domain events with indexed tick/entity/type columns and JSON payloads. |
| `entity_snapshots` | Periodic or anomaly-triggered creature/plant state snapshots. |
| `brain_traces` | Sampled brain output traces for selected entities. |
| `reproduction_funnel` | Reproduction readiness counters per tick. |
| `anomalies` | Detected slow ticks, population drops, and future anomaly types. |

## Sampling

Brain and movement traces are deterministic samples based on entity id and tick. Important lifecycle and population-control events are always kept when the event mode is enabled. `Forensic` profile captures all trace opportunities.

## Data Contracts

### Access via SimulationWorld

TelemetrySystem is registered during the **Accounting** stage. A raw pointer is stored in `SimulationWorld`:

```cpp
auto* telem = context.world().telemetry_system();
if (telem) {
    telem->emit_spawn(sim_time, data);
}
```

Systems **must** check for null before emitting, since telemetry may be disabled.

### Scenario Configuration

Telemetry is configured as one nested object:

```cpp
TelemetryConfig telemetry{};
```

### Outputs

- **Database**: `output/telemetry/<run_id>/telemetry.sqlite`
- **WAL sidecars**: SQLite may create `telemetry.sqlite-wal` and `telemetry.sqlite-shm` while a run is active.

## Related Documentation

- [Scenario Configuration](scenario.md)
- [Core Simulation](core_simulation.md)
- [Brain System](brain.md)
- [Components](components.md)
