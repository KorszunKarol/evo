# Module: Brain Inference

## Overview

The brain module provides deterministic inference engines for MLP and NEAT neural networks within the ECS simulation. `BrainInferenceSystem` is the central system that assembles sensor inputs from `PerceptionCache`, evaluates neural networks (single brain or modular architecture with gating), optionally applies hardcoded foraging overrides, and writes decisions to `DecisionBuffer` and `ActuationComponent`.

## Files

- `sim/include/evolution/genetics/brain_mlp.h`
- `sim/src/genetics/brain_mlp.cpp`
- `sim/include/evolution/genetics/brain_neat.h`
- `sim/src/genetics/brain_neat.cpp`
- `sim/include/evolution/sim/brain_inference_system.h`
- `sim/src/brain_inference_system.cpp`

## Classes

### BrainMlp

**Purpose**: Feed-forward inference for multilayer perceptron genomes.

**Responsibilities**:
- Execute forward pass through MLP layers
- Apply activation functions (tanh for hidden, tanh for output)
- Handle variable input/output sizes (truncation/padding)

**Public API**:

```cpp
class BrainMlp {
public:
    static void Evaluate(const evolution::genome::MLP& mlp,
                         std::span<const double> inputs,
                         std::span<double> outputs);
};
```

**Parameters**:

- `Evaluate(mlp, inputs, outputs)`:
  - **Input**:
    - `mlp`: Immutable FlatBuffers table describing network
    - `inputs`: Normalized sensor values (truncated/padded to `mlp.input_count()`)
    - `outputs`: Mutable span receiving network outputs (must match `mlp.output_count()`)
  - **Returns**: `void` (outputs written to span)
  - **Complexity**: O(S) where S = total weight count across layers
  - **Side Effects**: Writes to `outputs` span

**Network Structure**:

- **Input Layer**: `mlp.input_count()` neurons
- **Hidden Layers**: `mlp.hidden_layers()` array (e.g., `[16, 16]`)
- **Output Layer**: `mlp.output_count()` neurons
- **Weights**: Row-major packed array (`weights[i]` = weight for connection i)
- **Biases**: Packed array (`biases[i]` = bias for layer i)

**Activation Functions**:

- **Hidden Layers**: `tanh(x)` (bounded to `[-1, 1]`)
- **Output Layer**: `tanh(x)` (bounded to `[-1, 1]`)

**Weight Layout**:

For a network with `[input_count, hidden1, hidden2, output_count]`:

```
weights = [
    // Layer 1: input → hidden1
    w[0..input_count*hidden1-1],
    // Layer 2: hidden1 → hidden2
    w[input_count*hidden1..input_count*hidden1+hidden1*hidden2-1],
    // Layer 3: hidden2 → output
    w[...]
]
```

**Thread Safety**: Stateless; reentrant if inputs/outputs don't overlap.

### BrainNeat

**Purpose**: Inference engine for NEAT (Neuroevolution of Augmenting Topologies) networks.

**Responsibilities**:
- Topological sorting of enabled connections
- Feed-forward evaluation with recurrent edge support
- Runtime state caching for recurrent networks

**Public API**:

```cpp
class BrainNeat {
public:
    explicit BrainNeat(const evolution::genome::NEAT& neat);
    void evaluate(std::span<const double> inputs, std::span<double> outputs) noexcept;
    void reset_state() noexcept;
};
```

**Parameters**:

- `BrainNeat(neat)`:
  - **Input**: NEAT genome table
  - **Complexity**: O(N + C) where N = node count, C = connection count
  - **Side Effects**: Builds topological order and execution plan

- `evaluate(inputs, outputs)`:
  - **Input**: Sensor values, output span
  - **Returns**: `void` (outputs written)
  - **Complexity**: O(N + C) where N = node count, C = enabled connection count
  - **Side Effects**: Updates recurrent state buffer

- `reset_state()`:
  - **Input**: None
  - **Returns**: `void`
  - **Complexity**: O(N) where N = node count
  - **Side Effects**: Clears recurrent state to zero

**Network Structure**:

- **Nodes**: Array of `NeatNode` (id, type, bias, activation)
  - Types: `Input`, `Hidden`, `Output`
- **Connections**: Array of `NeatConn` (in, out, weight, enabled, innovation, recurrent)
- **Innovation Numbers**: Historical markers for crossover alignment

**Topological Ordering**:

1. Build dependency graph from enabled connections
2. Topological sort (Kahn's algorithm)
3. Generate execution plan: array of `(dst_node, src_start, src_end)` operations
4. Cache-friendly iteration over sorted nodes

**Recurrent Edges**:

- Recurrent connections use previous-tick node values
- State buffer stores node activations from last evaluation
- `reset_state()` clears state (used when entity respawns)

**Activation Functions**:

- `Linear`: `x`
- `Tanh`: `tanh(x)`
- `Relu`: `max(0, x)`
- `Sigmoid`: `1 / (1 + exp(-x))`

**Thread Safety**: Not thread-safe; each instance maintains mutable state buffers.

### BrainInferenceSystem

**Purpose**: ECS system that assembles sensor inputs, evaluates neural networks (single or modular with gating), applies hardcoded foraging overrides, and writes decisions to both `DecisionBuffer` and `ActuationComponent`.

**Public API**:

```cpp
class BrainInferenceSystem final : public ISystem {
public:
    struct Timing {
        std::uint32_t interval_ticks{1};
        std::uint32_t bucket_salt{0xB0A17U};
        double max_perception_age_s{0.25};
    };

    explicit BrainInferenceSystem(genetics::GenomeStorage& storage,
                                  bool enable_hardcoded_foraging = true) noexcept;
    BrainInferenceSystem(genetics::GenomeStorage& storage,
                         bool enable_hardcoded_foraging,
                         Timing timing) noexcept;
    void tick(SimulationContext& context) override;
    [[nodiscard]] std::string_view name() const noexcept override;
};
```

**Constructors**:

- `BrainInferenceSystem(storage, enable_hardcoded_foraging)`:
  - `storage`: Reference to `GenomeStorage` (must outlive system)
  - `enable_hardcoded_foraging`: Legacy Boolean constructor mapping to the diagnostic `full_override` scaffold when true and `off` when false. Product scenarios use the explicit scaffold-mode constructor; the default closure path is `input_only`.

- `BrainInferenceSystem(storage, enable_hardcoded_foraging, timing)`:
  - Same as above, plus explicit `Timing` configuration for update interval, bucket salt, and perception staleness threshold

**Private Members**:

- `storage_`: Reference to genome storage
- `enable_hardcoded_foraging_`: Toggle for hardcoded foraging override
- `timing_`: `Timing` struct controlling inference cadence
- `neat_runtimes_`: `unordered_map<NeatRuntimeKey, BrainNeat, NeatRuntimeKeyHash>` — cached NEAT runtimes keyed by `(entity, genome_id, module_index)`
- `input_buffer_`, `output_buffer_`, `context_buffer_`, `gating_buffer_`, `module_buffer_`: Reusable scratch buffers

**NEAT Runtime Caching**:

- Key: `NeatRuntimeKey` struct with fields `(entity: entt::entity, genome_id: GenomeId, module_index: uint32_t)` plus custom `NeatRuntimeKeyHash` hasher
- Each `BrainNeat` instance maintains recurrent state across ticks
- Looked up or created on first evaluation via `fetch_neat_runtime()`

**Execution Flow**:

1. Iterate entities with `BrainComponent`
2. For each entity:
   - Read `PerceptionSnapshot` from `context.perception()` (indexed by entity)
   - Read `MemoryComponent` from registry
   - Assemble `input_buffer_` from sensor groups (see Sensor Input Groups below)
   - Retrieve genome from `GenomeStorage`
   - If genome has `modules` array → evaluate modular architecture (see Modular Brain Architecture)
   - Else → evaluate single brain (`MLP` via `BrainMlp::Evaluate` or `NEAT` via cached `BrainNeat`)
   - Apply hardcoded foraging override if eligible (see Hardcoded Foraging Override)
   - Write outputs to `DecisionSnapshot` via `context.decisions().get_or_create(entity)`
   - Write outputs to `ActuationComponent` (legacy/debug path)

## Sensor Input Groups

Inputs are written sequentially to `input_buffer_` in this order:

| # | Group | Features | Description |
|---|-------|----------|-------------|
| 1 | Proprioception | 8 | Internal body state: `energy_frac`, `hunger_signal`, `age_frac`, `speed_norm`, `slope`, `soil_factor`, `density`, `on_ground` |
| 2 | Contact Sense | 4 | Physical contact data: `contact_count_norm`, `contact_normal.x`, `contact_normal.z`, `contact_force_norm` |
| 3 | Threat | 1 | `threat_signal` (1.0 if threat present, 0.0 otherwise) |
| 4 | Pursuit | 2 | `pursuit_distance_norm`, `pursuit_bearing` |
| 5 | Vision | N×3 | Per active ray: `[distance_norm, hit_type_norm, hit_energy_frac]`; count = `active_ray_count × 3` |
| 6 | Aggregate Context | 16 | Nearest plant/prey bearings and distances, food affordances, local resource means, and same-niche competition |
| 7 | Ecological Memory | 15 | World trace-field samples and gradients from traffic, grazing, danger, and corpse-nutrient memory |
| 8 | Personal Patch Memory | 8 | Best/current remembered patch value, risk, bearing, distance, recency, and dwell age |
| 9 | Eco-Informational Signals | 8 | Empowerment, information-gain, novelty, homeostatic deviation, depletion cost, health, fatigue, and reproduction readiness |
| 10 | Memory | 3 | `last_feed_bearing`, `ticks_since_feed / 1000`, `last_threat_bearing` |

**Total fixed inputs**: 8 + 4 + 1 + 2 + 16 + 15 + 8 + 8 + 3 = 65

**Total with vision**: 65 + (`active_ray_count` × 3)

### Feature Details

**Proprioception (8 features)**:

| Feature | Formula | Range |
|---------|---------|-------|
| `energy_frac` | `energy / max_energy` | [0, 1] |
| `hunger_signal` | `1.0 - energy_frac` | [0, 1] |
| `age_frac` | `lifecycle.age / lifecycle.max_stage_age` | [0, 1] |
| `speed_norm` | `sqrt(vx² + vz²) / 12.0` | [0, 1] |
| `slope` | terrain slope magnitude | [0, 1] |
| `soil_factor` | soil nutrient fraction | [0, 1] |
| `density` | `registry.alive() / 250.0` | [0, 1] |
| `on_ground` | 1.0 if within 0.2m of ground, else 0.0 | {0, 1} |

**Contact Sense (4 features)**: Populated from `PerceptionSnapshot`.

| Feature | Description | Range |
|---------|-------------|-------|
| `contact_count_norm` | Normalized contact count | [0, 1] |
| `contact_normal.x` | Contact normal X component (clamped) | [-1, 1] |
| `contact_normal.z` | Contact normal Z component (clamped) | [-1, 1] |
| `contact_force_norm` | Normalized contact force | [0, 1] |

**Threat (1 feature)**: Binary threat presence from `PerceptionSnapshot`.

**Pursuit (2 features)**: Target pursuit data from `PerceptionSnapshot`.

**Vision (variable)**: Raw ray-cast data from `PerceptionSnapshot.vision_buffer`. Each active ray contributes 3 values: distance, hit type, and hit energy — all normalized.

**Aggregate Context (16 features)**: Pre-computed nearest-entity bearings/distances plus ecology affordances. Sourced from `PerceptionSnapshot`.

| Feature Group | Count | Description |
|---|---:|---|
| Plant/prey basics | 6 | Nearest plant/prey bearings, distances, and ray fractions |
| Food affordances | 6 | Nearest easy, high-energy, and toxic food distances and bearings |
| Local resource means | 3 | Toxicity, hardness, and energy means for nearby food |
| Competition | 1 | Local same-niche competition pressure |

**Memory (3 features)**: Sourced from `MemoryComponent` attached to the entity.

| Feature | Formula | Range |
|---------|---------|-------|
| `last_feed_bearing` | Bearing of last feeding event | [-1, 1] |
| `ticks_since_feed` | `ticks_since_feed / 1000` | [0, 1] |
| `last_threat_bearing` | Bearing of last threat event | [-1, 1] |

## Output Mapping

The network (single brain or combined modular output) produces 16 values. Outputs 10-15 are prediction heads only; they are logged with delayed actuals and do not directly steer behavior.

| Index | Output | Mapping | Range/Threshold |
|-------|--------|---------|-----------------|
| 0 | `impulse_x` | Direct, clamped | [-1, 1] |
| 1 | `impulse_z` | Direct, clamped | [-1, 1] |
| 2 | `jump` | Threshold | > 0.5 → true; the motor applies one take-off impulse only when the body's support point is within 0.25 m of the terrain and it is not already rising |
| 3 | `eat` | Threshold | > 0.5 → true |
| 4 | `attack` | Threshold | > 0.5 → true |
| 5 | `forage_here` | Option logit | sigmoid |
| 6 | `leave_patch` | Option logit | sigmoid |
| 7 | `travel_to_memory` | Option logit | sigmoid |
| 8 | `avoid_danger` | Option logit | sigmoid |
| 9 | `explore` | Option logit | sigmoid |
| 10 | `pred_food_gain_32` | Prediction head | sigmoid |
| 11 | `pred_hazard_32` | Prediction head | sigmoid |
| 12 | `pred_energy_32` | Prediction head | sigmoid |
| 13 | `pred_patch_value_256` | Prediction head | sigmoid |
| 14 | `pred_local_plant_density_256` | Prediction head | sigmoid |
| 15 | `pred_alive_256` | Prediction head | sigmoid |

### Founder behavioral priors

Random founder genomes carry mutable navigation priors, not runtime command overrides.
Food locomotion is initialized from hunger-gated distant-food forward/lateral inputs. Local
vision supplies an optical payoff direction when edible shoots are visible. Outside visual
range, `VisionSystem` samples the gradient of a deterministic low-pass field derived from
authoritative plant shoot EU; it receives neither a plant identity nor an exact best-patch
target. The distance channel represents directional confidence, not exact range to a remote
plant. The reachable-food motor contract then reduces desired speed and brakes inside grazing
range. These remain ordinary heritable
brain inputs rather than a runtime steering command;
mate locomotion is initialized from seeker-readiness-gated courtship inputs. The seeker
must be fully funded, while a prospective target need only be mature, feed-qualified, and
off cooldown; mating itself still requires both parents to be fully funded. Proximal food, patch,
pursuit, and memory features remain normal genome inputs available to mutation, but do not
provide unconditional founder locomotion gain. This makes rest and low-effort states
expressible while preserving heritable variation and the ability to evolve other policies.

## Modular Brain Architecture

When the genome contains a `modules` array, the brain uses a modular architecture with optional gating:

### Module Evaluation

1. Each module in the `modules` array is evaluated independently using the same `input_buffer_`
2. Module kind can be `MLP` or `NEAT` independently
3. Each module produces its own output vector (16 values)

### Gating Network

1. A separate `gating` network (if present) receives 6 context features from `context_buffer_`
2. The gating network outputs one scalar gate value per module, clamped to [0, 1]
3. Gate values weight each module's contribution to the final output

### Output Combination

```
for each module m:
    gate_value = gating_network_output[m]  (or 1.0 if no gating network)
    for each output out:
        adjusted = module_output[m][out] * bias/scale adjustments from plasticity
        outputs[out] += gate_value * adjusted
        output_weight[out] += gate_value

final_output[out] = outputs[out] / max(1, output_weight[out])
```

The final division makes modular inference a bounded weighted mixture. Gate totals below
one still attenuate an action, while adding or duplicating active modules cannot silently
increase actuator gain or make thresholded actions more likely solely because the genome
contains more modules.

### Plasticity

Each module can have bias and scale adjustments computed from context features, allowing modules to specialize their responses based on the agent's current situation.

### Fallback

If the genome has no `modules` array, the system evaluates a single brain defined by `brain.kind` (either `MLP` or `NEAT`).

## Foraging scaffold modes

`Off` and `InputOnly` never steer or force eating. `InputOnly` exposes the configured food
affordance sensors to the genome and is the product default. `SoftHint` and `FullOverride`
may blend nearest-plant steering for diagnostics; only `FullOverride` can force eating.
These diagnostic modes are not valid evidence of autonomous behavioral closure.

## Frame-Level AI State

### PerceptionCache

- **Type**: Entity-indexed `std::vector<PerceptionSnapshot>`
- **Access**: `context.perception()`
- **Populated by**: `VisionSystem`, `DerivedStateRefreshSystem`
- **Contains**: Per-entity sensor data (vision rays, contacts, threats, pursuit, aggregate context)

### DecisionBuffer

- **Type**: Entity-indexed `std::vector<DecisionSnapshot>`
- **Access**: `context.decisions()`
- **Populated by**: `BrainInferenceSystem`
- **Contains**: Per-entity actuation commands (impulse_x, impulse_z, jump, eat, attack)

### PerceptionSnapshot

Stores the complete sensory state for one entity:

- `vision_buffer`: Raw ray-cast results (distance, hit_type, hit_energy per ray)
- `active_ray_count`: Number of valid rays
- Contact data (count, normal, force)
- Threat signal
- Pursuit data (distance, bearing)
- Aggregate context (visually nearest plant/prey bearings, ray fractions, local food affordances, a coarse derived biomass-field direction, local resource means, and competition pressure)

### DecisionSnapshot

Stores the decided actions for one entity:

- `impulse_x`, `impulse_z`: Movement direction
- `jump`, `eat`, `attack`: Boolean action flags

## Data Contracts

### BrainInferenceSystem ↔ GenomeStorage

**Contract**: System reads genomes from storage.

**Data Flow**:
- `storage.get(genome_id)` → genome with brain definition and optional modules
- System reads brain kind, MLP/NEAT parameters, module definitions, gating network

**Guarantees**:
- Genome pointer valid during evaluation
- Storage not mutated during tick

### BrainInferenceSystem ↔ PerceptionCache

**Contract**: System reads pre-computed sensor data.

**Data Flow**:
- `context.perception()[entity]` → `PerceptionSnapshot`
- System reads contact, threat, pursuit, vision, and aggregate context data

**Guarantees**:
- Perception populated by `VisionSystem` and `DerivedStateRefreshSystem` before brain tick
- Snapshot valid for the current frame

### BrainInferenceSystem ↔ DecisionBuffer

**Contract**: System writes neural network decisions.

**Data Flow**:
- `context.decisions().get_or_create(entity)` → `DecisionSnapshot`
- System writes impulse and action decisions

**Guarantees**:
- Decision written once per entity per tick
- Available to downstream systems (MotorSystem, etc.)

### BrainInferenceSystem ↔ ActuationComponent

**Contract**: System writes actuation commands (legacy/debug path).

**Data Flow**:
- `registry.try_get<ActuationComponent>(entity)` → optional component
- If present, writes impulses and actions

**Guarantees**:
- Outputs clamped to valid ranges
- Dual-written alongside `DecisionSnapshot`

### BrainInferenceSystem ↔ MotorSystem

**Contract**: Brain inference runs before motor integration.

**Execution Order**:
1. `VisionSystem::tick()` — populates `PerceptionCache`
2. `DerivedStateRefreshSystem::tick()` — enriches `PerceptionSnapshot`
3. `BrainInferenceSystem::tick()` — evaluates brains, writes `DecisionBuffer`
4. `MotorSystem::tick()` — consumes decisions, applies forces

**Guarantees**:
- Decisions available for motor system
- Commands reset after motor consumption

## Performance Considerations

- **MLP Evaluation**: O(S) where S = weight count (cache-friendly sequential access)
- **NEAT Evaluation**: O(N + C) where N = nodes, C = connections (topological order)
- **Modular Overhead**: Each module evaluated independently; gating adds one extra forward pass
- **Buffer Reuse**: `input_buffer_`, `output_buffer_`, `context_buffer_`, `gating_buffer_`, `module_buffer_` are reused across entities to avoid allocations
- **NEAT Caching**: `neat_runtimes_` map avoids reconstructing topological sort each tick; recurrent state persists across ticks
- **Hardcoded Foraging**: `PlantSpatialIndex` query is O(log N) for spatial lookup

## Extension Points

### Adding New Sensor Inputs

1. Add the feature to `PerceptionSnapshot` or `MemoryComponent`
2. Extend the assembly code in `BrainInferenceSystem::tick()` to write to `input_buffer_`
3. Ensure normalization to [0, 1] or [-1, 1]
4. Update the sensor input groups table in this documentation

### Adding New Output Actions

1. Extend `DecisionSnapshot` and `ActuationComponent` with new fields
2. Add a new output index in `BrainInferenceSystem` output mapping
3. Update `MotorSystem` to consume the new action
4. Update the output mapping table in this documentation

### Adding New Module Kinds

1. Define the module kind in the genome FlatBuffers schema
2. Add evaluation dispatch in the modular brain architecture code path
3. Ensure the module produces the standard 5 output values

### Custom Activation Functions

1. Add enum value to `Activation` in `genome.fbs`
2. Implement function in `BrainMlp` or `BrainNeat`
3. Update evaluation code to dispatch to new function

## Related Documentation

- [Genome Module](./genome.md) — Genome storage and MLP/NEAT definitions
- [Motor System](./core_simulation.md#motorsystem) — Force application from actuation
- [Components Module](./components.md) — BrainComponent, ActuationComponent, MemoryComponent definitions
- [Data Contracts](../data-contracts/genetics.md) — Inter-module data flow
