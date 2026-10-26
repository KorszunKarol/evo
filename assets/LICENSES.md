# Asset Licenses

This file tracks third-party visual assets used by `render_client`.

## Creature Placeholders

- Current creature rendering uses procedural meshes generated in code.
- `assets/creatures/manifest.json` includes `mesh_hint` fields for planned external models.
- No external creature model files are committed yet.

## Environment Baseline

The following models come from the same Kenney Nature Kit CC0 release:

- `game/assets/vendor/kenney_nature_kit/Models/DAE format/grass.dae`
- `game/assets/vendor/kenney_nature_kit/Models/DAE format/grass_leafs.dae`
- `game/assets/vendor/kenney_nature_kit/Models/DAE format/grass_leafsLarge.dae`
- `game/assets/vendor/kenney_nature_kit/Models/DAE format/plant_bush.dae`
- `game/assets/vendor/kenney_nature_kit/Models/DAE format/plant_bushDetailed.dae`
- `game/assets/vendor/kenney_nature_kit/Models/DAE format/rock_smallA.dae`
- `game/assets/vendor/kenney_nature_kit/Models/DAE format/rock_smallB.dae`
- `game/assets/vendor/kenney_nature_kit/Models/DAE format/rock_largeA.dae`
  - Source: https://kenney.nl/assets/nature-kit
  - License: CC0 1.0 (public domain dedication)
  - Attribution: not required; the project retains this source record for provenance.
  - Commercial use: allowed.
  - Modification and redistribution: allowed under CC0 terms.
  - Pack author: Kenney (https://kenney.nl/)

## Policy

- Every imported asset must be logged in this file with:
  - source URL
  - license type
  - attribution text requirements
  - allowed commercial use status
  - modification/redistribution constraints

## Wetland Collection

The runtime collection in `game/assets/wetland/` was prepared from Poly Haven
models and textures. Poly Haven assets are CC0 1.0: commercial use,
modification, and redistribution are allowed; attribution is not required.

- Grass source: https://polyhaven.com/a/grass_medium_01 (authors Rob Tuytel and Rico Cilliers)
- Fern source: https://polyhaven.com/a/fern_02 (authors Rob Tuytel and Rico Cilliers)
- Shrub source: https://polyhaven.com/a/shrub_04 (author Rico Cilliers)
- Rock source: https://polyhaven.com/a/rock_07 (author Jenelle van Heerden)
- Fallen trunk source: https://polyhaven.com/a/dead_tree_trunk (author Rob Tuytel)
- Tree source: https://polyhaven.com/a/island_tree_01 (author Rob Tuytel)
- Bush source: https://polyhaven.com/a/wild_rooibos_bush (modeling James Ray Cock; photography Jenelle van Heerden)
- License terms: https://polyhaven.com/license

The editable Blender scenes are kept under `assets/source/wetland/`. The reed
cluster is original project work authored by `tools/asset_forge/prepare_wetland.py`.
The tree is adapted by `tools/asset_forge/prepare_tree.py`: bark and branches
are reduced separately, while leaf tessellation and leaf size are adjusted
for the 5.2 m runtime scale. The original CC0 source remains preserved.

### Original water-lily clump

`game/assets/wetland/water_lily.glb`, `lily_albedo.png`, `lily_normal.png`, and
`assets/source/wetland/water_lily.blend` were created for this project and are
released under CC0-1.0. The editable Blender file packs both textures. Rebuild
with `tools/asset_forge/create_water_lily.py`; the source preview is retained for
visual review. Units are metres; the GLB uses Godot Y-up and a grounded origin.
