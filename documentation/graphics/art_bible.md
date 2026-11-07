# Painted World art bible

The rules every viewer asset and shader is judged against. Evidence comes from
`tools/look/live_capture.py` (the real viewer, player cameras, live sim), not from
frozen bench worlds. Targets: Gemini paintovers of live frames
(`.local/look/live_targets`, `--paintover`) and `.local/look/styles/r1/painted_world__*`.

## Look in one line
Lush hand-painted landscape: big simple value shapes, warm yellow-green light,
teal-blue shade, cream clouds, jewel-teal water. Close up it still reads as a
painting, never as a photo scan or as flat untextured geometry.

## Value structure (measured on live captures, noon)
| view | luminance p2 | p50 | p98 | crush (<0.045) |
|---|---|---|---|---|
| close (4 m) | 0.08-0.15 | 0.45-0.62 | <= 0.94 | < 0.1 % |
| orbit (default) | 0.12-0.20 | 0.55-0.68 | <= 0.94 | < 0.1 % |
| wide (island) | 0.17-0.30 | 0.60-0.75 | <= 0.95 | 0 |
- Creatures always separate from their background by value (LookBench mask metric).
- Shade is coloured (teal / blue-green), never black. Lit planes are flat and warm.

## Light (one model: `game/assets/shaders/look_light.gdshaderinc`)
- Every lit material includes it. Forms turn across a short terminator, then the
  lit side flattens. Thin leaves/blades use `LOOK_FOLIAGE` (lit from both sides,
  warm light-through).
- Energy, colour and sky come only from `LookPreset` via `LookDirector`. No
  material adds its own ambient or rim hacks beyond a documented sky fill.
- Water keeps Godot's physical specular (reflections); clouds are unshaded and
  coloured by the same colour script.

## Palette
- Light: warm cream to yellow-green. Shade: teal (noon darks ~ 0.14/0.37/0.42 sRGB).
- Clouds lit cream (~0.98/0.95/0.84), shade teal-grey. Water teal, never pool cyan.
- Plant greens stay within the ground kit's palette (texture_kit.py palette match).

## Shape language and detail
- Soft clumped masses with a few crisp silhouette accents; no photo noise.
- Brush texture scale: strokes ~2-6 px at the view's intended distance.
- Texel density: ground >= 256 px/m within 10 m of the camera (detail layer),
  plants >= 128 px/m on their cards; nothing smears into flat colour at 4 m.
- Grass: textured painted blades/clumps, roots take the ground colour, no blade
  on sand, never thinner than ~0.7 px.

## Asset sources
- One pipeline: Blender procedural meshes (`tools/look/blender/`) + painted
  textures (Gemini via Vilao, or texture_kit.py), matched to one palette.
- No mixed photo scans in the final look; scans are placeholders to replace.

## Budgets (RTX 3070 Laptop, 2560x1369, high tier, sim running)
- Target 60 fps: frame p50 <= 16.7 ms, p95 <= 20 ms.
- Measured per-feature costs with `live_capture.py --toggles` (interleaved A/B;
  separate runs drift with laptop thermals).
- Plants: <= 6 ms total including shadows; only plants whose shadows read cast.

## Gates before calling look work done
1. Live capture sheet reviewed at close / orbit / side / wide, noon and golden.
2. Still-camera flicker < 1 % per view; crush within the table above.
3. Frame p50/p95 within budget, uncontended (report says contended=0).
4. Side by side with the paintover target for the same view.
