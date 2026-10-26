# Professional Evolution Viewer Roadmap

The current viewer proves that the simulation bridge, native Windows build, GPU rendering, terrain data, water data, and instancing path work. It is still a technical viewer. The next goal is a small, finished wetland vertical slice that establishes the visual bar for the whole product.

## Visual target

The reference image is the composition guide: a readable natural-history scene, clear water edge, layered vegetation, visible organisms, restrained HUD, and a camera that makes the ecosystem feel inhabited. It is not a request to copy its authored animals or scenery.

The finished vertical slice should show a believable wetland-to-grassland transition at gameplay distance. A player should be able to identify water depth, shore, terrain relief, vegetation zones, and at least several individual organisms without enabling a developer overlay.

## Phase 0: establish the review loop

Before adding more effects, make visual review repeatable.

- Add a deterministic showcase scenario with a fixed seed, fixed camera start, and representative population.
- Add an automated Windows capture at 3, 10, and 30 seconds.
- Store screenshots beside performance logs with the seed, quality tier, resolution, renderer, and GPU.
- Review every milestone at overview, gameplay, and close observation distances.
- Keep a small before/after gallery so visual regressions are obvious.

Acceptance: the same seed produces the same composition and the capture command produces a usable screenshot without terminal windows covering the game.

## Phase 1: terrain as a finished landscape

The current heightfield is a useful foundation but reads as a smooth colored plane. Build the land in layers.

- Generate or derive drainage-aware macro forms: basins, shelves, banks, ridges, and shallow depressions.
- Split the terrain into spatial chunks so only changed or visible chunks upload.
- Create a material stack for grass, mud, sand, rock, and wet soil.
- Blend by height, slope, moisture, biome, and distance. Use triplanar or slope-safe mapping for rock and banks.
- Add macro color variation and low-frequency roughness variation to remove tiled repetition.
- Add small geometry or clustered decals for stones, roots, exposed mud, and worn paths.
- Generate normals from the final surface and validate triangle winding and shadow reception.

Acceptance: the camera can travel from dry grass through muddy shore into shallow water; terrain remains readable at close, medium, and overview distances; no broad flat color or repeated grid pattern is visible.

## Phase 2: water and shoreline

Water should communicate depth, motion, and contact with land.

- Render water in regions or chunks with explicit bounds.
- Use depth and shoreline distance for shallow cyan, submerged green, and deep teal transitions.
- Add animated low-frequency normals, Fresnel response, soft specular highlights, and restrained reflection.
- Create a wetness band on adjacent terrain rather than a hard color seam.
- Add shoreline foam, submerged vegetation fade, and small ripple decals driven by actual simulation events.
- Add underwater fog only when the camera enters water.

Acceptance: shallow water and deep water are visually distinct, the shore has a wet transition, and water never becomes a transparent full-map sheet.

## Phase 3: vegetation system

Vegetation is the largest perceived quality gain after terrain. It needs authored visual families while placement remains simulation-driven.

- Build shared meshes for grass clumps, reeds, sedges, broadleaf plants, shrubs, aquatic plants, fungi, and dead vegetation.
- Use spatial chunks with separate near, mid, and far MultiMesh batches.
- Derive family, scale, tint, density, posture, and stress from species bucket, radius, maturity, vigor, moisture, biome, and health.
- Use a shared wind field with per-family stiffness, phase, and height response.
- Add leaf backlighting and subtle transmission for near vegetation.
- Cluster reeds near shallow water and keep dry areas sparse using real moisture and biome fields.
- Add impostors or billboard clusters for distant vegetation.

Acceptance: a screenshot contains several distinguishable plant silhouettes and densities; shoreline reeds look different from upland grass; vegetation follows moisture and biome structure; 600 creatures plus dense plants remain above the viewer frame target.

## Phase 4: organism presentation

The current segmented mesh proves the data path but needs a visual family system.

- Define crawler, grazer, quadruped, swimmer, segmented, and flyer presentation families only where locomotion supports them.
- Build modular body, head, appendage, and tail meshes with shared materials.
- Map actual morphology traits to proportions, appendage count/profile, scale, coloration, and silhouette.
- Add near-range animation with ground contact, gait phases, breathing, feeding posture, and turning arcs.
- Use cheaper vertex animation for mid-range and silhouette-preserving impostors at distance.
- Add eye/marking detail and restrained wetness or health accents without making creatures glow.
- Add stable-ID selection outlines and an inspection card with species, life stage, energy, habitat, and recent events.

Acceptance: organisms are readable at gameplay distance, at least three silhouettes are visibly different, motion is not synchronized, and no creature is represented as a default sphere or capsule.

## Phase 5: lighting, atmosphere, and composition

- Use Forward+ on the native Windows product lane and keep compatibility as fallback.
- Establish one warm low-angle sun, a cool sky, contact shadows, and restrained ambient occlusion.
- Test SDFGI for the showcase scene; keep it optional if its cost is too high.
- Add localized wetland mist and distance haze with controlled density.
- Use exposure, tonemapping, and color grading to preserve earth tones and water highlights.
- Add camera collision, smooth zoom, orbit, follow, topographic, and low observation modes.
- Make the initial camera choose a visually useful shore composition rather than the map center.

Acceptance: the scene has depth and readable silhouettes without excessive bloom, the camera never starts in empty sky, and a player can inspect both an overview and one organism comfortably.

## Phase 6: player-facing presentation

- Replace diagnostic text blocks with anchored translucent panels matching the reference composition.
- Keep the main HUD to time, population, species, speed, pause/step, and selected entity.
- Move bridge, snapshot, GPU, and frame diagnostics behind F3.
- Add a compact biome legend, minimap, event feed, and selection affordance.
- Add subtle birth, death, feeding, attack, reproduction, and ripple effects from real render events.
- Ensure all controls work at 16:9, 16:10, and ultrawide resolutions.

Acceptance: the HUD does not cover the ecosystem, the selected entity is obvious, controls are discoverable, and the screen remains clean when diagnostics are disabled.

## Phase 7: performance and shipping quality

- Keep simulation, snapshot extraction, bridge transfer, interpolation, terrain upload, vegetation upload, creature upload, UI, CPU frame, and GPU frame timings separate.
- Validate 600 and 1,000 creature workloads at near, medium, and far camera distances.
- Preallocate instance buffers and grow capacities outside the frame hot path.
- Cull by chunk and frustum; apply LOD by distance and screen size.
- Build exact debug and release Windows extension binaries; never alias one binary under the other configuration.
- Verify viewer quality settings do not change simulation digests.
- Add startup diagnostics for missing extension, incomplete frame sections, stale frames, and failed GPU paths.

Acceptance: 60 FPS at 600 creatures, 30 FPS minimum at 1,000 creatures, snapshot consume p95 below 2 ms in the standard view, no blank-world startup, and clean shutdown without native resource leaks.

## Recommended execution order

1. Lock the deterministic showcase scenario and screenshot review loop.
2. Finish the terrain and water vertical slice.
3. Build the vegetation family library and chunked placement.
4. Build two excellent organism families, then add more families after the presentation contract is stable.
5. Tune lighting, atmosphere, and camera against captured screenshots.
6. Finish the player HUD and event effects.
7. Profile, add LOD/culling, and package debug/release builds.
8. Expand the same systems across the full simulation world.

The quality bar should be judged by captured gameplay frames, not by whether the scene technically contains a mesh. Every phase ends with a screenshot comparison, a performance log, and a deterministic smoke check.
