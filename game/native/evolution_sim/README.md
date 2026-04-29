# Evolution Godot Native Extension

This directory contains the Godot 4.x GDExtension implementation for the Evolution product frontend.

The extension should stay thin:

- own Godot binding code,
- translate Godot-friendly arrays/resources into `evolution::sim_api`,
- avoid simulation rules,
- avoid direct EnTT access,
- avoid renderer state affecting deterministic simulation behavior.

The compiled target wraps `EvolutionSim` and exposes reset, tick, pause/step controls, snapshot fetch, selected-entity inspection, and command submission.
