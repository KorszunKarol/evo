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
    std::uint8_t brain_kind;
    std::uint16_t module_count;
    float impulse_x, impulse_z;
    bool jump, eat, attack;
    float hunger, energy_frac, speed;
    std::uint64_t genome_id;
    std::uint32_t species_id;
};
```

Forensic `brain_traces` include `brain_kind` and `module_count` in their JSON payload so
controller demand can be stratified by architecture without inferring type from an opaque
genome identifier.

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
    double debug_event_sample_rate{0.02};
    double feeding_event_sample_rate{0.05};
    double rare_event_competition_threshold{1.0};
    double rare_event_damage_threshold{0.25};
    double brain_trace_sample_rate{0.02};
    double movement_trace_sample_rate{0.02};
    std::uint64_t flush_interval_ticks{60};
    std::size_t max_buffered_events{10000};
    bool fail_on_db_error{false};
    bool runtime_metrics_enabled{true};
};
```

Profiles:

| Profile | Purpose |
|---|---|
| `Off` | Disable telemetry entirely. |
| `Lean` | Tick metrics and important lifecycle events only; no profiling rows, snapshots, or debug traces. Intended for long ecological validation. |
| `Summary` | Tick metrics, system timings, runtime metrics, and important lifecycle events; no snapshots or debug traces. |
| `Sampled` / `Standard` | Routine experiment profile with sampled debug events, sampled feeding events, rare high-damage/high-competition feeding events, full creature snapshots, sampled plant snapshots, and sampled traces. |
| `Forensic` | High-detail debugging profile with frequent snapshots and full trace capture. |
| `Custom` | Respect caller-provided capture modes and sample rates. |

### BrainPredictionSampleData

Emitted by `BrainInferenceSystem` when a delayed EvoRNN prediction matures. These rows are telemetry-only: prediction heads do not directly affect action selection.

```cpp
struct BrainPredictionSampleData {
    std::uint32_t entity_id;
    std::uint64_t genome_id;
    std::uint32_t species_id;
    std::uint32_t patch_id;
    float hidden_state_norm;
    float hidden_state_hash0, hidden_state_hash1;
    float pred_food_gain_32, actual_food_gain_32;
    float pred_hazard_32, actual_hazard_32;
    float pred_energy_32, actual_energy_32;
    float pred_patch_value_256, actual_patch_value_256;
    float pred_local_plant_density_256, actual_local_plant_density_256;
    float pred_alive_256, actual_alive_256;
    float abs_error_sum, squared_error_sum;
    float empowerment_estimate, information_gain_proxy, homeostatic_deviation;
};
```

### BrainOptionEventData

Emitted when option persistence switches the selected brain option. These rows make option rhythms analyzable without scraping sampled `brain_traces`.

```cpp
struct BrainOptionEventData {
    std::uint32_t entity_id;
    std::uint64_t genome_id;
    std::uint32_t species_id;
    std::uint8_t old_option, new_option;
    float option_age_s, option_strength, option_margin;
    std::uint32_t patch_id;
    float energy_frac, hunger;
    float local_grazing, local_danger, local_food_density;
    std::uint8_t reason_code;
};
```

### PatchMemoryEventData

Emitted when a creature updates a personal patch-memory slot from feeding experience. These rows make patch revisit, switch, gain, risk, and depletion patterns analyzable without inferring them from snapshots.

```cpp
struct PatchMemoryEventData {
    std::uint32_t entity_id;
    std::uint64_t genome_id;
    std::uint32_t species_id;
    std::uint8_t event_type, slot_index;
    std::uint32_t patch_id;
    float old_expected_food, new_expected_food;
    float old_expected_risk, new_expected_risk;
    std::uint32_t visit_count;
    std::uint64_t time_since_last_visit;
    float food_gain_since_entry, hazard_since_entry;
    float grazing_at_entry, grazing_at_exit;
    float plant_density_at_entry, plant_density_at_exit;
};
```

## Event Types

Schema version **18**. Complete list of event types:

| Type | Description |
|---|---|
| `SPECIES_CREATED` | A new species has been registered in the species index. |
| `SPECIES_EXTINCT` | A species has no remaining living members. |
| `ENTITY_SPAWN` | An entity has been spawned into the simulation. |
| `ENTITY_DEATH` | An entity has died and been removed. |
| `FEEDING_EVENT` | An entity consumed a food resource. |
| `BRAIN_OUTPUT` | Brain inference output for an entity (emitted by `BrainInferenceSystem`). |
| `BRAIN_OPTION_EVENT` | Option persistence selected a different brain option. |
| `PATCH_MEMORY_EVENT` | A personal patch-memory slot was updated from experience. |
| `GENOME_TRAITS` | Snapshot of an entity's genome trait values. |
| `LINEAGE_LINK` | Parent-child lineage relationship recorded. |
| `MOVEMENT_METRIC` | Per-entity movement statistics. |
| `POPULATION_RESCUE` | Adaptive control triggered a population rescue intervention. |
| `OVERPOPULATION_CULL` | Population control culled excess entities. |
| `REPRODUCTION_FUNNEL` | Aggregate reproduction readiness and blocking counters. |
| `ANOMALY` | Telemetry detected a suspicious runtime condition. |
| `ACTUATION_APPLIED` | Motor system applied actuation to an entity. |
| `TICK_SNAPSHOT` | Periodic full tick-level state snapshot. |
| `SELECTION_SUMMARY` | Ecological selection pressure summary. |
| `DRINK_EVENT` | A creature drank from an aquatic or shoreline water source. |

## Typed Emit API

Instead of a single generic `emit_event()`, TelemetrySystem exposes typed emit methods:

```cpp
void emit_spawn(double sim_time, const SpawnEventData& data);
void emit_feeding(double sim_time, const FeedingEventData& data);
void emit_drink(double sim_time, const DrinkEventData& data);
void emit_death(double sim_time, const DeathEventData& data);
void emit_brain_output(double sim_time, const BrainOutputData& data);
void emit_brain_prediction_sample(double sim_time, const BrainPredictionSampleData& data);
void emit_brain_option_event(double sim_time, const BrainOptionEventData& data);
void emit_patch_memory_event(double sim_time, const PatchMemoryEventData& data);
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

`FeedingEventData` payloads include ecology fields for herbivore plant feeding when available: `plant_species_id`, `feeding_access`, `local_competition_pressure`, `toxin_damage`, and `thorn_damage`.

Periodic creature snapshots include passive ecology data:
- `ecology_traits`: reach, bite force, gut efficiency, detox capacity, armor, water mobility, movement efficiency, sensory acuity, and niche width.
- `ecology_signature`: resource consumption breakdown, damage taken, mean access, mean competition, and feeding event count.

Plant snapshots include species trait payloads when `PlantSpeciesRegistry` is available.

Water-ecology telemetry includes:
- `drink_event` rows with drink amount, hydration, water zone, depth, shore distance, and position.
- `entity_death` rows with `cause="dehydration"` when hydration pressure kills a creature.
- Periodic `tick_snapshot` payload fields: `mean_hydration`, `p10_hydration`, `thirsty_count`, `dehydrated_count`, `mean_plant_water_availability`, `mean_plant_water_stress`, and `drought_stressed_plants`.
- Creature snapshots include hydration state and water-use ecology signature fields.
- Plant snapshots include `plant_water` availability, stress, growth multiplier, drought time, and water zone.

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
| `energy_accounting` | Unsampled schema-20 EU/NU opening/closing stocks, declared inputs/exports, closure residuals, proximal ecological ratios, and recovery state. |
| `system_timings` | Per-system timing samples recorded by the scheduler. |
| `events` | Important domain events with indexed tick/entity/type columns and JSON payloads. |
| `entity_snapshots` | Periodic or anomaly-triggered creature/plant state snapshots. |
| `brain_traces` | Sampled brain output traces for selected entities. |
| `brain_prediction_samples` | Delayed prediction-head actuals, errors, hidden-state norm, and intrinsic/homeostatic signal samples. |
| `brain_option_events` | Option transitions with age, margin, patch id, and local context. |
| `patch_memory_events` | Personal patch-memory slot updates with expected food/risk, revisit delay, gain, hazard, grazing, and density context. |
| `reproduction_funnel` | Reproduction readiness counters per tick. |
| `anomalies` | Detected slow ticks, population drops, and future anomaly types. |

Schema 20 requires every audited tick to include energy and nitrogen closure rows. It records atomic reproduction as same-tick parent-reserve debit and child-reserve credit; no persistent reproductive-energy stock is reported. `edible_biomass_local_demand_ratio` divides final live plant EU in demand-active patches by the herbivore EU requested in those patches during that fixed tick, yielding a dimensionless local food-cover value.
Legacy patch seed-bank, nutrient, and moisture columns remain compatible but emit
zero because those values are no longer authoritative ecology. Lean telemetry keeps
the accounting and lifecycle evidence needed for closure while disabling subsystem
timing samples; use a matched Summary run for p50/p95/p99 subsystem costs.

## Sampling

Brain, movement, and sampled feeding traces are deterministic samples based on entity id and tick. Important lifecycle and population-control events are always kept when the event mode is enabled. `Forensic` profile captures all trace opportunities.

Useful environment controls:

```text
SIM_TELEMETRY_PROFILE=off|summary|lean|sampled|standard|forensic
SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE=0.05
SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE=0.02
SIM_TELEMETRY_RARE_COMPETITION_THRESHOLD=1.0
SIM_TELEMETRY_RARE_DAMAGE_THRESHOLD=0.25
```

Use `sampled` for biodiversity experiments and `forensic` only when debugging a specific short run.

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
