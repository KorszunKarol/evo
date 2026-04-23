# Module: Render Client

## Overview

The render client is an OpenGL simulation viewer that runs the live ECS simulation and exposes an observability-focused HUD. It renders terrain/water plus instanced creature and plant proxy meshes, physics feedback particles, and selectable debug overlays for system behavior.

## Files

- `client/src/main.cpp` (thin bootstrap)
- `client/src/renderer/renderer_app.cpp`
- `client/src/renderer/camera_controller.cpp`
- `client/src/renderer/scene_extractor.cpp`

## Features

- GLFW + OpenGL 3.3 core rendering pipeline
- Live simulation execution in viewer loop (`SimulationApp` + scenario bootstrap)
- Terrain and water rendering
- Instanced creature silhouette families (multiple archetypes by diet/species class)
- Procedural quadruped creature meshes (body/head/tail/legs) replacing blob-like proxies
- Creature grounding and scale normalization (reduced floating/oversized visuals)
- Procedural gait animation (idle/walk/run/action hints from simulation state)
- Creature visual tuning manifest at `assets/creatures/manifest.json`
- Instanced plant archetypes (tree/reed/lily/shrub/moss/fallback) with strict zone-aware mapping
- Plant zone validity diagnostics (violation counter + shader-highlighted violations)
- Per-entity plant color/scale variation to avoid clone-like vegetation
- Point-render fallback path for low-end/debug modes
- Shader-driven motion cues (locomotion bob, wind sway)
- Distance fog/depth cueing for better scene legibility
- Optional creature readability marker overlay when using instanced meshes
- Physics feedback particles (contact bursts, dust kicks, water transition splashes)
- Visibility counters (visible/culled) and draw-call diagnostics
- Click selection + inspector panel (species/diet/energy/position)
- Follow-selected camera mode
- Focus-population camera recenter helper
- Reset-camera safety control (`R` hotkey + button)
- Runtime pacing controls: pause, step, speed multiplier
- Overlay toggles (species colors, energy heat, contact stress, reproduction-ready)
- Runtime quality presets (Low/Medium/High/Ultra)
- Optional adaptive quality scaler targeting stable frame time by dynamically reducing budgets

## Dependencies

- `glfw` (windowing/input)
- `glad` (OpenGL loader)
- `glm` (math utilities)
- `imgui` (debug HUD)
- Links against the existing `sim_core` library

## Usage

Build target: `render_client`

Windows (recommended for interactive runtime):

```powershell
.\tools\windows\configure.ps1 -BuildDir build-win -BuildType RelWithDebInfo
.\tools\windows\build.ps1 -BuildDir build-win -Targets render_client
.\tools\windows\run_render_client.ps1 -BuildDir build-win
```

Single-command launcher:

```powershell
.\tools\windows\play_render_client.ps1
```

WSL/Linux:

```
cd build
cmake --build . --target render_client
./bin/render_client
```

WSL helper:

```bash
./tools/run_render_client_wsl.sh
```

Controls:

- **Orbit mode**: Arrows rotate, `WASD` pan target, `Q/E` zoom
- **Free mode**: Hold **RMB** to look, `WASD` move, `Q/E` move up/down
- **Space**: pause/resume simulation
- **N**: single simulation step
- **B**: toggle biome overlay
- **Mouse Left Click**: select nearest visible entity
- **Focus Population button**: recenter camera on live creature centroid

## Future Enhancements

- External model import pipeline (glTF/GLB) wired to `mesh_hint` manifest entries
- Asset-pack importer for external low-poly meshes/material manifests
- Frustum culling with GPU-driven instance compaction
- Sensor/combat overlays (vision rays, threat vectors, feeding links)
- Optional telemetry playback mode (replay snapshots without live ticking)
