# Phase 2: read-only action contract — blocked before implementation

## Problem and ownership
The snapshot must report committed actions/targets and exact deaths. No renderer
inference, optional telemetry dependency, or system mutation is permitted.
EvolutionSim owns extraction; existing systems own the observations. No sim_api
code is changed until the mandatory observations exist at extraction time.

## Existing sources
| Requested state | Existing source | Read-only feasibility |
|---|---|---|
| Hunting | PursuitComponent target handle -> stable ID | available |
| Attacking | CombatComponent.attack_timer | timer available; exact hit events not retained |
| Fleeing | ThreatComponent presence | available |
| Drinking | HydrationComponent.last_drink_amount | available |
| Lineage | LineageComponent IDs | available |
| Plant alive/shoot/crown | PlantComponent alive/energy/reserves | available; extraction currently filters dead plants |
| Grazing + committed plant ID | legacy feeding claim local to feeding update | unavailable at snapshot boundary |
| Exact death cause/list | queued destruction closure, then entity destroyed | unavailable at snapshot boundary |
| Corpse lifetime | no retained body/corpse entity | does not exist |
| Courting/mating | no retained committed action/partner | optional: hidden |

## Units and common path
No new code units. Intended path would be committed system result -> retained
value-only observation -> existing sim_api extraction -> immutable snapshot.
The first retention step is outside the permitted paths, so this phase stops here.

## Evidence
`scenario_registry.cpp:18–58` builds product_viewer from defaults; `scenario.h:117`
defaults to Legacy feeding. In `feeding_system.cpp:2190–2200`, successful feeding
stores only a bearing and ticks-since-feed in MemoryComponent. The actual target
is passed only to optional/sampled telemetry. Product telemetry is disabled.
Nonlegacy outcomes do not help: Accounting installs DerivedStateRefreshSystem at
`scenario.cpp:704`; `derived_state_refresh_system.cpp:42–46` calls
RuntimeAiState::clear_feeding_buffers (`frame_ai_state.h:241–246`), erasing outcomes.

`creature_death_settlement.cpp:219–233` captures cause in a queued callback.
`frame_command_buffer.h:114–123` runs that callback and destroys the entity;
`simulation_app.cpp:74–78` applies commands before the tick ends. Snapshot extraction
cannot read a destroyed entity or recover its cause from absence. BiologicalCorpse
settles nutrients immediately (`creature_death_settlement.cpp:124–148`), rather than
retaining a drawable body. `patch_ecology.cpp:270–278` decays a nutrient field;
its corpse_half_life_s is not a physical corpse lifetime.

## Alternatives, scope, next decision
Rejected: guessing targets from proximity/bearing; inferring cause from final
health; treating patch nutrients as corpses; enabling telemetry as an event ledger.
No partial action API is landed, no simulation systems are edited, and later phases
are not started. Proposed follow-up is a retained committed-result observation
contract plus an explicit decision on whether physical corpses should exist.
