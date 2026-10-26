# Asset Forge

Local, free image-to-3D experiments for Godot assets.

The current setup uses a repo-local TripoSR checkout under `.local/asset_forge/`.
Generated models and downloaded ML dependencies stay ignored by Git.

## Convert an Image

```sh
tools/asset_forge/triposr_image_to_glb.py \
  .local/asset_forge/inputs/grazer.png \
  --name grazer_001 \
  --mc-resolution 64 \
  --chunk-size 1024
```

The generated model is written to:

```text
.local/asset_forge/outputs/grazer_001/0/mesh.glb
```

Use `--copy-to game/assets/generated/creatures/grazer_001.glb` when the asset is
good enough to move into the Godot project.

## GPT Image Prompt

```text
Create a single clean image for image-to-3D generation.

Subject: stylized alien grazing creature for a low-poly evolution sandbox game.
Camera: 3/4 view, full body visible, centered.
Pose: neutral standing pose, legs clearly separated, no action pose.
Shape: compact oval body, small head, four short legs, subtle sensory fronds, simple shell plates.
Style: beautiful stylized 3D game asset, low-poly friendly, strong readable silhouette, not realistic, not cute mascot.
Materials: matte organic skin, muted earth colors with one small bright species accent.
Lighting: soft neutral studio lighting.
Background: plain light gray.

Important constraints: one creature only, no text, no labels, no environment, no ground clutter, no shadows hiding the feet, no thin fragile details, no weapons, no clothing.
```

For TripoSR, start with a plain light-gray background and omit `--remove-bg`.
Only use `--remove-bg` when the generated image has a messy background.
