# Evolution Viewer Asset Brief

Use this brief when asking GPT-6 Astra to design or generate final visual assets. The
assets must support a deterministic evolution sandbox, not replace simulation-driven
placement or morphology.

## Art Direction

Create a grounded wetland-to-grassland natural-history scene: muted olive grass,
reeds, dark wet soil, warm sand, weathered stone, blue-green shallow water, and
restrained sunlight. Avoid neon colors, glossy toy materials, fantasy armor, and
generic asset-pack repetition. The reference composition is
`assets/style_reference/evolution_viewer_style_reference.png`; use it for density,
scale, and camera readability only.

## Required Environment Kit

Produce low-poly, game-ready assets with clean pivots at ground level:

- upland grass tuft, broadleaf ground plant, sedge clump, wetland reed cluster
- small shrub, dead stalk cluster, aquatic plant clump, exposed root cluster
- three small wetland stones and one flat mud/shore decal

Each asset needs a near-quality mesh and a cheaper mid/far variant or an explicit
impostor recommendation. Keep silhouettes readable at 10 to 35 metres. Use shared
materials and texture atlases where possible. Do not bake world lighting into the
textures.

## Required Organism Families

Design two initial families only:

- a compact ground grazer with a readable head, four contact-capable legs, and a
  flexible torso
- a small shoreline swimmer or wader with a distinct body profile and appendages

Each family needs neutral, walk, feed, turn, and idle poses, plus a modular mapping
for body length, body height, head size, appendage count, tail profile, and color
variation. The model must remain recognizable when reduced to a low-detail impostor.
Do not prescribe species outcomes; the renderer will map simulation morphology and
species data onto these families.

## Technical Constraints

- Preferred delivery: `.glb` with embedded or explicitly listed textures.
- Godot 4.2-compatible materials; no engine-specific plugins.
- Ground pivot, metres as units, correct normals, no unapplied scale, no hidden
  cameras/lights, and no animation-only geometry tricks.
- Target budgets: environment mesh under 2,000 triangles per near asset; organism
  near mesh under 8,000 triangles; mid mesh under 2,000; impostor under 2 triangles.
- Supply albedo, normal, roughness, and optional opacity maps only when they improve
  the silhouette or material response. Keep atlases small enough for instancing.
- Include a preview render, triangle counts, texture dimensions, animation names,
  and a short note mapping each visual control to simulation traits.

## Licensing

Prefer original generated assets or CC0 sources. For every non-original asset,
record the source URL, license, attribution text, commercial-use status, and
modification/redistribution constraints in `assets/LICENSES.md` before integration.

## Acceptance Review

Review assets in the deterministic showcase scene at overview, gameplay, and close
camera distances. Reject assets that read as bright placeholders, lose their
silhouette at gameplay distance, require per-instance scene nodes, or make species
variation independent of simulation data.
