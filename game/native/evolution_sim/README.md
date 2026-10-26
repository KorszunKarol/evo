# Evolution Godot Native Extension

This directory contains the Godot 4.x GDExtension implementation for the Evolution product frontend.

The extension should stay thin:

- own Godot binding code,
- translate Godot-friendly arrays/resources into `evolution::sim_api`,
- avoid simulation rules,
- avoid direct EnTT access,
- avoid renderer state affecting deterministic simulation behavior.

The compiled target wraps `EvolutionSim` and exposes reset, tick, pause/step controls, snapshot fetch, selected-entity inspection, and command submission.

The viewer presents an explicit connection/degraded state while waiting for a complete
render snapshot. `EVOL_VIEWER_QUALITY=low` selects the compatibility presentation tier
by disabling glow and dynamic directional shadows; this changes only rendering cost.
`EVOL_VIEWER_PERF_LOG_INTERVAL` and `EVOL_VIEWER_PERF_SECONDS` enable the runtime frame
timing probe used for viewer profiling.
