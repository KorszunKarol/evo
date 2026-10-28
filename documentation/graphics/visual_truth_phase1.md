# Phase 1: truth harness design

**Problem.** Every rendered state must be traceable to a snapshot. Baseline checks
must fail honestly; no visual fixes or Phase 2 work may follow a failed gate.

| State / policy | Owner | Mutation | Source of truth |
|---|---|---|---|
| Field/channel inventory | visual_truth_matrix.md | documentation edits | sim_snapshot.h, bridge and renderer code |
| Forbidden visual inputs | visual_truth_source_gate.gd | test invocation only | source text under game/scripts and game/assets/shaders, plus native bridge |
| Gate evidence | output/visual_truth/source_gate.json | headless test | scan results with path/line evidence |

**Units.** `visual_truth_source_gate.gd`: `_initialize` runs either scanner self-tests
or the gate and writes evidence; `_scan_tree` visits presentation sources;
`_scan_source` finds forbidden state inputs after removing line comments;
`_self_test` tests positive and negative fixtures. No runtime renderer changes.

**Common path.** Headless Godot -> scan source -> count INVENTED inventory rows ->
write evidence -> nonzero exit on either failure -> stop mission.

**Abstractions.** Introduced: none. Rejected: a test-only renderer or duplicate mesh
implementation; those could certify something the product never displays.

**Deferred at the first failure.** Exact tick readback (600/3600/18000), synthetic
field perturbations, removal/spawn latency, interpolation bounds and dimensions.
Their eventual implementation must read the actual MultiMesh transforms, colours,
custom data and shader-deformed bounds, with stable-ID-to-batch-slot ownership for
both plants and creatures. Raw buffer equality alone cannot certify shader poses.
These checks are NOT implemented by the source gate and must not be reported green.

**Next changes.** After a failed gate is resolved or the phase order is explicitly
revised: add native snapshot-only reference export; add plant/creature slot identity
readback; add deterministic golden/perturbation tests. No EnTT access is needed.

**Risks.** Source scanning is a regression tripwire, not proof of semantic truth.
Manual channel review catches identity hashes and incorrect biological mappings.
The baseline already contains forbidden channels. Enforcing the requested stop
rule prevents implementing later phases that would remove some of them; report
this sequencing constraint instead of silently changing phase order.
