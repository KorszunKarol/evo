# Visual truth matrix

Current measurement baseline: work/graphics after merging work/sim through 4534e82 and Phase 1 membership fixes. This inventories
`sim/include/evolution/sim_api/sim_snapshot.h` against the real product paths:
`Main -> WorldRenderer` and `LiveShoreline -> ShorelineStudy`, plus their shared
creature and plant renderers. A source-backed mapping can still be biologically
misleading; those cases are called out. Hidden does not mean absent in the sim.

## Snapshot fields to channels

Paths below are relative to `WorldSnapshot`; `visual` abbreviates `visual_traits`.
Every member of each snapshot value type is included, including fixed-array members.

| Field(s) | Class | Current channel or hidden reason |
|---|---|---|
| sim_time, tick_count | SIM | HUD; motion sequence association; sim-time interval for gait speed |
| terrain.width, terrain.height, terrain.cell_size, terrain.heights | SIM | terrain grid geometry and camera framing in Main; LiveShoreline uses a stored map instead (stale-map risk) |
| terrain.min_y, terrain.max_y | SIM | hidden: forwarded but no render channel uses these bounds |
| water.width, water.height, water.cell_size, water.depths | SIM | Main water triangle coverage; LiveShoreline uses stored map and a full plane |
| water.water_level | SIM | water surface elevation, terrain shore tint, camera composition |
| water.shore_band_max | SIM | hidden: forwarded but not used to draw the shore band |
| biomes.width, biomes.height, biomes.cell_size, biomes.biome_ids | SIM | hidden: copied into WorldRenderer, no biome-driven terrain material |
| plants[].id | AMBIENT | AMBIENT identity hash chooses normalized art variant and root yaw only; no state tint |
| plants[].position | SIM | instance translation; no interpolation; lossless stable-ID slots |
| plants[].radius | SIM | hidden: crown_radius is used for mesh width instead |
| plants[].energy_fraction | SIM | hidden: foliage_fraction is displayed instead; no direct edible-energy scale |
| plants[].species_id | SIM | authored species asset group |
| plants[].zone | SIM | hidden: no independent water-zone channel |
| plants[].visual.archetype | SIM | hidden: species_id selects the asset |
| plants[].visual.scale | SIM | hidden: height/crown_radius supersede it |
| plants[].visual.biome | SIM | hidden: no independent biome channel |
| plants[].visual.water_zone | SIM | hidden: no independent water-zone channel |
| plants[].height | SIM | instance Y scale, minimum 0.02 m; authored asset normalized to unit bounds |
| plants[].crown_radius | SIM | instance X/Z scale = 2*crown_radius, minimum 0.02 m |
| plants[].foliage_fraction | SIM | custom R -> foliage alpha; shoot geometry does not shrink |
| plants[].development | SIM | hidden: not independently forwarded |
| plants[].stress | SIM | custom G -> dry tint; id-driven brightness removed |
| creatures[].id | SIM | Track lookup/removal, camera follow; not appearance input |
| creatures[].position | SIM | foot-plane translation = position minus ground_clearance on Y; interpolated |
| creatures[].velocity | SIM | X/Z forwarded but ignored by renderer; speed inferred from interpolated distance; Y hidden |
| creatures[].heading | SIM | yaw from atan2(Z,X), interpolated shortest angle; Y hidden |
| creatures[].energy_fraction | SIM | coat saturation/value dulling |
| creatures[].health_fraction | SIM | hidden: forwarded but not rendered; no injury channel |
| creatures[].genome_id | SIM | hidden: not forwarded; meshes keyed by six archetypes |
| creatures[].species_id | SIM | hidden in appearance; legacy float motion slot only |
| creatures[].diet | SIM | custom W integer portion -> jaw/herbivore-mouth deformation |
| creatures[].ground_clearance | SIM | lowers physics origin to foot plane |
| creatures[].visual.body_family | SIM | legacy classifier input (superseded by body plan) |
| creatures[].visual.size | SIM | growth forwarded/clamped but ignored by renderer |
| creatures[].visual.limb_count_hint | SIM | hidden: classifier hard-codes leg count |
| creatures[].visual.pattern_seed | SIM | hidden: coat uses fixed object-space noise instead |
| creatures[].visual.diet_visual_class | SIM | hidden: actual diet used instead |
| creatures[].visual.species_visual_class | SIM | hidden: no appearance use |
| creatures[].visual.body_length, body_height, body_width | SIM | basis-axis scale; also classifier thresholds, stride length and motion amplitude; shader deforms beyond raw mesh envelope |
| creatures[].visual.genome_color_r, genome_color_g, genome_color_b | SIM | HSV pigment transfer -> energy transfer -> instance RGB |
| creatures[].visual.density | SIM | custom B -> plates/spines, shell shading; not the actual armour gene |
| creatures[].visual.brain_complexity | SIM | custom W fractional portion -> head scale and eye pairs; not an evolved eye count |
| creatures[].visual.generation | SIM | hidden: not forwarded |
| creatures[].visual.segment_count, leg_pairs | SIM | hidden: not forwarded; native baker still takes an archetype |
| creatures[].visual.hip_height, neck_length, tail_length, armour, mouth | SIM | hidden: not forwarded; native baker uses authored geometry |
| creatures[].visual.segments[0..7].length, girth, legs, leg_length, leg_thickness | SIM | hidden: no segment data in bridge; immutable per-genome plan is unused |
| overlays[].position, value, kind | SIM | hidden: no product overlay consumer |
| hud.plant_count, creature_count | SIM | HUD labels |
| hud.total_plant_energy, total_creature_energy | SIM | HUD bridge; aggregate energy labels in Main |
| hud.p50_frame_ms, latest_frame_ms | SIM | simulation timing HUD; these are not GPU or real viewer frame-time measurements |
SnapshotConfig (`max_plants`, `max_creatures`, `include_terrain`, `include_water`,
`include_biomes`) is extraction configuration, not snapshot state. Renderer caps
are 30,000 plants and 12,000 creatures: truncation is possible and must be tested.
The snapshot has no action, action target, lineage, explicit plant alive/crown,
death event list or corpse lifetime. Those cannot truthfully be animated yet.

## Visual channels to source

Each row is one reviewed channel group. `MISLEADING` marks apparent simulation state without an authoritative source.
`AMBIENT` is reviewed environmental art, with no biological state meaning.
Fixed transfer curves for real fields are documented separately from false anatomy.

| Channel | Class | Source | Implementation / consequence |
|---|---|---|---|
| creature translation | SIM | position, ground_clearance | CreatureRenderer Track position; arrival-clock interpolation |
| creature yaw | SIM | heading.X/Z | shortest-angle interpolation; pause settles exactly to latest snapshot |
| creature basis scale | SIM | body_length/height/width | raw basis only; not a shader envelope guarantee |
| coat hue/saturation/value | SIM | genome_color RGB, energy_fraction | CreatureMorphology pigment_for and energy_coat |
| creature custom R phase | SIM | accumulated rendered planar displacement / body_length | distance-driven; replay/display history affects phase |
| creature custom G amount | SIM | snapshot-to-snapshot displacement / sim interval / body_length | clamped to [0,1]; independent of frame subdivision; snapshot velocity unused |
| creature custom B | SIM | density | clamp [0,1] |
| creature custom A | SIM | brain_complexity and diet | normalized brain*.999 + 2*diet |
| six body silhouettes, segment/leg topology, neck/tail proportions | MISLEADING | no snapshot source | CreatureMorphology classifier and native anatomy(type); no body-plan genes consumed |
| leg reach, duty factors, gait pattern and permanent stalker lean | MISLEADING | no snapshot source | per-archetype arrays/constants, not actual limbs or Froude state |
| dorsal plates/spines as apparent armour | MISLEADING | no snapshot source | density thresholds; actual armour gene ignored |
| head proportions and eye count | MISLEADING | no snapshot source | brain-complexity proxy; no eye-count field |
| mouth/jaw gape | MISLEADING | no snapshot source | diet-specific displacement; actual mouth gene ignored |
| coat mottling/countershade/extremity pigment | MISLEADING | no snapshot source | creature_coat object-space noise and fixed shading masks, not inherited markings |
| plant position and dimensions | SIM | position, height, crown_radius | PlantRenderer instances; dimensions clamped to 0.02 m |
| plant species silhouette | SIM | species_id | reviewed authored assets; variants below have no sim meaning |
| plant foliage alpha and dry tint | SIM | foliage_fraction, stress | live_foliage custom R/G; does not remove shoot geometry |
| plant rotation and normalized art variant | AMBIENT | no snapshot source | native stable-id multiplicative hash selects yaw/variant; custom B is now zero |
| foliage bending and gusts | AMBIENT | no snapshot source | reviewed ambient_foliage include and shoreline_foliage shader; secondary leaf motion only, no root or condition changes |
| terrain surface geometry | SIM | terrain heights/cell size | Main current snapshot; shoreline study uses stored snapshot asset |
| terrain material patches | AMBIENT | no snapshot source | WorldRenderer value noise; ShorelineStudy seeded FastNoiseLite; not soil/resource state |
| water coverage/elevation | SIM | water depths and level | Main clipped triangles; shoreline study full plane not exact coverage |
| water ripples/caustic animation | AMBIENT | no snapshot source | shader TIME, no snapshot wave/wind field |
| scenic trees, ferns, reeds, shrubs, rocks and wood | AMBIENT | no snapshot source | authored placements plus seeded random transforms; labeled scenery in LiveShoreline, not simulated plants |
| authored sun/sky/fog and lighting intensity | AMBIENT | no snapshot source | ShorelineStudy and scene settings, no sim lighting fields |
| static plant textures and surface response | AMBIENT | no snapshot source | imported art, not snapshot physiology/material data |
| action poses, hit particles/flashes, action glyphs | SIM | hidden: not implemented | no action source fields in current snapshot |
| corpses and death fades | SIM | hidden: not implemented | entities disappear by snapshot membership; no death-event source |
| minimap and aggregate HUD | SIM | snapshot maps, positions and hud | Main UI; existing inspection uses inspect_entity and needs Phase 6 snapshot-only replacement |
| follow camera | SIM | stable id and Track pose | existing LiveShoreline follow; camera movement is user input, not creature behavior |
## Interpolation and identity limitations

CreatureRenderer measures arrival intervals with the wall clock, clamps them to
1–500 ms, and interpolates from the last displayed pose to the latest snapshot.
This bound is measured in `numeric_baseline.json` at arrival and half interval;
it is not a bound on arbitrary wall-clock snapshot stalls. Pause settles translation
and heading to the latest snapshot and freezes the resulting phase on repeated calls.
Both renderers initialize uploaded slots before exposing membership and publish
lossless stable-ID-to-batch-slot maps. Removed slots are hidden in the same apply call.

Growth (`plants[].development`, creature lifecycle `size`) and health are **hidden**
as independent channels: current plant dimensions already come from simulation
plant_dimensions, and no new growth or health cue is invented in Phase 1.

## Ambient review policy

`visual_truth_ambient_allowlist.json` pins each approved file's SHA-256, exact
forbidden-input expressions, and review reason. Changed files require re-review;
there is no directory-wide exemption. Shader TIME is allowed only in explicitly
AMBIENT shader/include files. SIM live foliage uses a separate ambient include for
secondary leaf sway; state tint/alpha remains in the SIM shader. Wind does not alter
root pose, instance dimensions, condition tint or visibility values. This secondary
motion is the explicitly permitted foliage-wind exception to biological pose cues.
Plant id hashes are permitted only for normalized art variant and yaw, never tint.
A fixed base texture is art; per-entity brightness/saturation variation needs SIM data.

The source gate reports a failing Phase 5 baseline while Phase 1's own exit gates
are pause and immediate membership correctness. Geometry, gait and misleading
channels are enforced at their respective later phase exits.
