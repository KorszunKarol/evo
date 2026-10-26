# Foliage Edge Quality

The Compatibility renderer uses 4x MSAA plus FXAA. Godot 4.4's OpenGL backend
does **not** implement alpha-to-coverage: its renderer leaves that blend mode
unimplemented and still makes alpha-scissor fragments fully opaque. Setting
the material's alpha-antialiasing fields therefore does not smooth leaf cutouts.

Imported cutout foliage now uses `game/assets/shaders/foliage.gdshader`, applied
by `WorldDressingRenderer.apply_foliage_materials()`. It samples anisotropic
mipmaps and blends a narrow edge around the 0.18 alpha cutoff, with its width
derived from screen-space alpha derivatives. Nearly transparent pixels are
discarded; a depth prepass retains opaque leaf interiors in the shadow pass,
and depth writes limit overlap artifacts. This is an approximation to coverage
antialiasing; intersecting transparent surfaces can still have sorting limits.
Diffuse wrap lighting and high roughness keep the foliage readable without
high-frequency normal/specular noise. Opaque bark, stones, and authored opaque
leaves keep their imported materials. No simulation state is involved.

The island tree is reduced by material in `tools/asset_forge/prepare_tree.py`,
which is also called by the wetland preparation pipeline. Trunk and branches
use 10k triangles together; foliage uses about 90k. Leaves are enlarged for
the small runtime tree instead of collapsing the whole scan to 32k triangles.
Automatic Godot mesh LOD generation is disabled for this tree because reducing
disconnected leaf surfaces destroys coverage. This is presentation only.

Use Godot **4.4.1** for both importing and running this graphics worktree.
`tools/run_godot_wsl.sh` now launches that version. Running 4.2 against scene
caches imported by 4.4 fails to load the collection and triggers diagnostic
grass fallback. Downloaded engines and local `tools/godot` links are ignored.

Verified in Godot 4.4.1 Compatibility on WSLg's NVIDIA RTX 3070 Laptop GPU.
The final default-launcher run at 1152x648 averaged 58.2 FPS after warmup
(11 intervals spanning 56.1–59.7 FPS), with simulation p95 1.67–1.79 ms and
no script, shader, or asset-loading errors. Screenshot readback incurs a
one-off roughly 133 ms stall; that frame is outside the warmup sample.
The detailed tree is improved but still needs an authored far LOD for large
worlds and denser tree populations. A closed primitive canopy test was rejected
on visual inspection and removed.

The review tool uses the same foliage material preparation as gameplay.
Set `EVOL_ASSET_REVIEW_ASSET=tree_a` and `EVOL_ASSET_REVIEW_DISTANCE=30` for a
fixed-distance review. `EVOL_ASSET_REVIEW_ORBIT_CAPTURE=/tmp/tree-orbit` captures
16 successive views through a small camera orbit for silhouette inspection.
These are tooling inputs only, not game settings.

Screenshots from the follow-up pass: `/tmp/wetland-edge-final.png` (gameplay),
`/tmp/tree-soft-near.png` (close asset review), and
`/tmp/tree-edge-far-comparison.png` (before/after at 30 m). Orbit contact sheet:
`/tmp/tree-orbit-contact-sheet.png`. These temporary artifacts are not product
assets. The orbit comparison includes lighting changes and parallax; successive
pixel differences are not a measurement of flicker alone.
