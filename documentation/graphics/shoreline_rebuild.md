# Forest shoreline art study

The new visual baseline uses the **Poly Haven Pine Forest** collection rather
than primitive generated plants. The composition target is a grounded conifer
riverbank: detailed needles and fern fronds, mossy scanned rocks, weathered wood,
forest litter, layered understory, and a restrained reflective water surface.

## Source and licensing

- Collection: https://polyhaven.com/collections/pine_forest
- Original scene: https://dl.polyhaven.org/file/ph-assets/Scenes/pine_forest.zip
- Reference and artist discussion: https://blenderartists.org/t/fir-and-pine-forest/1463567
- License: **CC0**, https://polyhaven.com/license
- Modification, commercial use, and redistribution are permitted. No purchased
  or ambiguously licensed models are included.

The downloaded original remains at
`C:\dev\evolution-art-cache\pine_forest\polyhaven_pine_fir_forest.blend`.
The adapted editable collection is `assets/source/forest/forest_collection.blend`;
the Godot exports and resized PBR textures live in `game/assets/forest/`.
`tools/asset_forge/prepare_forest_collection.py` performs the repeatable adaptation.
Original meshes are authored assets; this tool does not design replacement
plants from primitive geometry. Mature offline-render trees require reduction
for real-time rendering; review their silhouettes and needle coverage in-engine.

## Preview contract

Run `game/scenes/ShorelineStudy.tscn` with Windows-native Godot Forward+.
`game/assets/shoreline/terrain_snapshot.json` is exported from the paused
`product_viewer` simulation by `game/tools/ExportShorelineSnapshot.gd`.
The preview consumes recorded heights and water level. Decorative placement
has no biomass, species, growth, feeding, or reproduction state. The paused
label makes this distinction explicit; this is an environment quality study.

WASD moves, Q/E changes height, right drag looks, wheel moves toward/away from
the view, Shift moves faster, and Home restores the intended composition.
Grass and understory are batched with MultiMesh. Forward+ MSAA uses genuine
alpha-to-coverage for foliage rather than the Compatibility approximation.

Actual screenshots and p50/p95 frame times are required before promoting this
art foundation to the live viewer. Successful exports alone are insufficient.

## Current quality checkpoint

The native preview was inspected at 1600 × 900 on Godot 4.7.2 Forward+ with an
RTX 3070 Laptop GPU. The initial dense-tree implementation measured roughly
72 ms of GPU time. Spatial cover batches, a bounded foreground shadow pass,
and full-source baked distant trees reduced the latest measured GPU time to
about 17.5 ms (median frame time about 20.4 ms; p95 37.1 ms during the first
sampling interval). This remains a quality study, not a finished performance
or gameplay benchmark. Additional warm measurements accompany the final run.

Nearby props retain actual geometry; distant tree images are four-view bakes
from the original complete tree models, not simplified geometric drawings.
Their fixed-Y billboard representation is a distant preview LOD. Dynamic
near/far transitions and correct view selection are still needed for unrestricted
live-world camera travel. Grass and fern wind and water ripples are presentation
only and have no effect on simulation outcomes.

`tools/windows/preview_shoreline_from_wsl.sh` syncs this graphics worktree into
the isolated native staging project and launches a persistent preview through
`preview_shoreline.ps1`. It preserves the built native extension and local cache.
The large editable/runtime forest files are explicitly managed with Git LFS.

## Simulation versus presentation

Species, location, biomass, growth, mortality, resource use, and responses to
water/soil/light belong to the simulation. The renderer chooses a mesh variant,
visual clump detail, material variation, interpolation, wind, and LOD from that
state. Detailed licensed/authored assets can therefore be placed procedurally
without lowering their visual quality. Ecological distribution must eventually
come from simulation rules; the current art-study placement is scenic dressing.
The additional shrub is a CC0 Poly Haven wild-rooibos scan adapted in
`assets/source/wetland/bush_a.blend`; its appearance does not define a species
in the paused simulation fixture.

The final shrub/cover run completed with an empty runtime error log. Its warm
6–12 second sample measured **20.83 ms p50 / 24.89 ms p95**, with **0.80 ms CPU
setup / 18.56 ms GPU** at capture. The native screenshot and logs are preserved
under `output/viewer_quality/shoreline/` (local, ignored by Git). The interactive
window remains open. This confirms the paused scene's presentation/performance;
it does not validate live ecological behavior or unrestricted camera LOD travel.

## Live Shoreline creature placement (2026-10-24)

The first Live Shoreline capture showed every creature stacked over the pond,
one several metres above the water. Tracing stable creature IDs from snapshots
to rendered transforms found two causes, neither in the renderer:

- The staged native DLL predated its staged sources (it spawned 420 plants
  instead of 1680 and lacked `ground_clearance`). Always compare the DLL time
  and exported symbols with the staged `sim/` and `game/native/` before treating
  a capture as current-source evidence. `windows.debug` is the library Godot's
  editor binary loads, so it must be refreshed too.
- The simulation's soft world-boundary return used a fixed 28 m band, which in
  the 63 m `product_viewer` world pushed every body toward the map centre (the
  pond) at up to 10 m/s. Bodies piled up on the pond floor. The band is now
  capped at 10% of each axis (see `apply_soft_boundary_return` in `sim/src/physics_system.cpp`).

`LiveShoreline` now colours creatures by species and vitality with the shared
`creature_coat.gdshader`, reports land/pond counts, names every scenic element
in the HUD, captures at a fixed simulation time
(`EVOL_SHORELINE_CAPTURE_SIM_SECONDS`, default 22 s) because product pacing runs
at 20 ticks/s, and frames the next live creature on Tab. Creatures still stack on
one another in crowds because box-to-box contacts separate along the smallest
overlap axis, which is often vertical on slopes.
