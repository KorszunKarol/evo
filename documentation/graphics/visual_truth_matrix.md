# Visual truth matrix

Baseline: work/graphics after merging work/sim through 4534e82. This inventories
`sim/include/evolution/sim_api/sim_snapshot.h` against the real product paths:
`Main -> WorldRenderer` and `LiveShoreline -> ShorelineStudy`, plus their shared
creature and plant renderers. A source-backed mapping can still be biologically
misleading; those cases are called out. Hidden does not mean absent in the sim.

## Snapshot fields to channels

Paths below are relative to `WorldSnapshot`; `visual` abbreviates `visual_traits`.
Every member of each snapshot value type is included, including fixed-array members.

| Field(s) | Current channel or hidden reason |
|---|---|
| sim_time, tick_count | HUD; motion sequence association; sim-time interval for gait speed |
| terrain.width, terrain.height, terrain.cell_size, terrain.heights | terrain grid geometry and camera framing in Main; LiveShoreline uses a stored map instead (stale-map risk) |
| terrain.min_y, terrain.max_y | hidden: forwarded but no render channel uses these bounds |
| water.width, water.height, water.cell_size, water.depths | Main water triangle coverage; LiveShoreline uses stored map and a full plane |
| water.water_level | water surface elevation, terrain shore tint, camera composition |
| water.shore_band_max | hidden: forwarded but not used to draw the shore band |
| biomes.width, biomes.height, biomes.cell_size, biomes.biome_ids | hidden: copied into WorldRenderer, no biome-driven terrain material |
| plants[].id | native identity hash chooses rotation, asset variant and brightness; biological meaning INVENTED |
| plants[].position | instance translation; no interpolation |
| plants[].radius | hidden: crown_radius is used for mesh width instead |
| plants[].energy_fraction | hidden: foliage_fraction is displayed instead; no direct edible-energy scale |
| plants[].species_id | authored species asset group |
| plants[].zone | hidden: no independent water-zone channel |
| plants[].visual.archetype | hidden: species_id selects the asset |
| plants[].visual.scale | hidden: height/crown_radius supersede it |
| plants[].visual.biome | hidden: no independent biome channel |
| plants[].visual.water_zone | hidden: no independent water-zone channel |
| plants[].height | instance Y scale, minimum 0.02 m; authored asset normalized to unit bounds |
| plants[].crown_radius | instance X/Z scale = 2*crown_radius, minimum 0.02 m |
| plants[].foliage_fraction | custom R -> foliage alpha; shoot geometry does not shrink |
| plants[].development | hidden: not independently forwarded |
| plants[].stress | custom G -> dry tint |
| creatures[].id | Track lookup/removal, camera follow; not appearance input |
| creatures[].position | foot-plane translation = position minus ground_clearance on Y; interpolated |
| creatures[].velocity | X/Z forwarded but ignored by renderer; speed inferred from interpolated distance; Y hidden |
| creatures[].heading | yaw from atan2(Z,X), interpolated shortest angle; Y hidden |
| creatures[].energy_fraction | coat saturation/value dulling |
| creatures[].health_fraction | hidden: forwarded but not rendered; no injury channel |
| creatures[].genome_id | hidden: not forwarded; meshes keyed by six archetypes |
| creatures[].species_id | hidden in appearance; legacy float motion slot only |
| creatures[].diet | custom W integer portion -> jaw/herbivore-mouth deformation |
| creatures[].ground_clearance | lowers physics origin to foot plane |
| creatures[].visual.body_family | legacy classifier input (superseded by body plan) |
| creatures[].visual.size | growth forwarded/clamped but ignored by renderer |
| creatures[].visual.limb_count_hint | hidden: classifier hard-codes leg count |
| creatures[].visual.pattern_seed | hidden: coat uses fixed object-space noise instead |
| creatures[].visual.diet_visual_class | hidden: actual diet used instead |
| creatures[].visual.species_visual_class | hidden: no appearance use |
| creatures[].visual.body_length, body_height, body_width | basis-axis scale; also classifier thresholds, stride length and motion amplitude; shader deforms beyond raw mesh envelope |
| creatures[].visual.genome_color_r, genome_color_g, genome_color_b | HSV pigment transfer -> energy transfer -> instance RGB |
| creatures[].visual.density | custom B -> plates/spines, shell shading; not the actual armour gene |
| creatures[].visual.brain_complexity | custom W fractional portion -> head scale and eye pairs; not an evolved eye count |
| creatures[].visual.generation | hidden: not forwarded |
| creatures[].visual.segment_count, leg_pairs | hidden: not forwarded; native baker still takes an archetype |
| creatures[].visual.hip_height, neck_length, tail_length, armour, mouth | hidden: not forwarded; native baker uses authored geometry |
| creatures[].visual.segments[0..7].length, girth, legs, leg_length, leg_thickness | hidden: no segment data in bridge; immutable per-genome plan is unused |
| overlays[].position, value, kind | hidden: no product overlay consumer |
| hud.plant_count, creature_count | HUD labels |
| hud.total_plant_energy, total_creature_energy | HUD bridge; aggregate energy labels in Main |
| hud.p50_frame_ms, latest_frame_ms | simulation timing HUD; these are not GPU or real viewer frame-time measurements |

SnapshotConfig (`max_plants`, `max_creatures`, `include_terrain`, `include_water`,
`include_biomes`) is extraction configuration, not snapshot state. Renderer caps
are 30,000 plants and 12,000 creatures: truncation is possible and must be tested.
The snapshot has no action, action target, lineage, explicit plant alive/crown,
death event list or corpse lifetime. Those cannot truthfully be animated yet.

## Visual channels to source

Each row is one reviewed channel group. `INVENTED` marks semantic state without
an authoritative snapshot source, even where a deterministic cosmetic proxy exists.
Fixed transfer curves for real fields are documented separately from false anatomy.

| Channel | Source | Implementation / consequence |
|---|---|---|
| creature translation | position, ground_clearance | CreatureRenderer Track position; arrival-clock interpolation |
| creature yaw | heading.X/Z | shortest-angle interpolation; pause currently freezes mid-interpolation |
| creature basis scale | body_length/height/width | raw basis only; not a shader envelope guarantee |
| coat hue/saturation/value | genome_color RGB, energy_fraction | CreatureMorphology pigment_for and energy_coat |
| creature custom R phase | accumulated rendered planar displacement / body_length | distance-driven; replay/display history affects phase |
| creature custom G amount | rendered displacement / sim interval / body_length | clamped to [0,1]; snapshot velocity unused |
| creature custom B | density | clamp [0,1] |
| creature custom A | brain_complexity and diet | normalized brain*.999 + 2*diet |
| six body silhouettes, segment/leg topology, neck/tail proportions | INVENTED | CreatureMorphology classifier and native anatomy(type); no body-plan genes consumed |
| leg reach, duty factors, gait pattern and permanent stalker lean | INVENTED | per-archetype arrays/constants, not actual limbs or Froude state |
| dorsal plates/spines as apparent armour | INVENTED | density thresholds; actual armour gene ignored |
| head proportions and eye count | INVENTED | brain-complexity proxy; no eye-count field |
| mouth/jaw gape | INVENTED | diet-specific displacement; actual mouth gene ignored |
| coat mottling/countershade/extremity pigment | INVENTED | creature_coat object-space noise and fixed shading masks, not inherited markings |
| plant position and dimensions | position, height, crown_radius | PlantRenderer instances; dimensions clamped to 0.02 m |
| plant species silhouette | species_id | reviewed authored assets; variants below have no sim meaning |
| plant foliage alpha and dry tint | foliage_fraction, stress | live_foliage custom R/G; does not remove shoot geometry |
| plant rotation, asset variant and brightness | INVENTED | native stable-id multiplicative hash; custom B cosmetic pattern |
| foliage bending and gusts | INVENTED | live_foliage and shoreline_foliage use shader TIME; no wind field |
| terrain surface geometry | terrain heights/cell size | Main current snapshot; shoreline study uses stored snapshot asset |
| terrain material patches | INVENTED | WorldRenderer value noise; ShorelineStudy seeded FastNoiseLite; not soil/resource state |
| water coverage/elevation | water depths and level | Main clipped triangles; shoreline study full plane not exact coverage |
| water ripples/caustic animation | INVENTED | shader TIME, no snapshot wave/wind field |
| scenic trees, ferns, reeds, shrubs, rocks and wood | INVENTED | authored placements plus seeded random transforms; labeled scenery in LiveShoreline, not simulated plants |
| authored sun/sky/fog and lighting intensity | INVENTED | ShorelineStudy and scene settings, no sim lighting fields |
| static plant textures and surface response | INVENTED | imported art, not snapshot physiology/material data |
| action poses, hit particles/flashes, action glyphs | hidden: not implemented | no action source fields in current snapshot |
| corpses and death fades | hidden: not implemented | entities disappear by snapshot membership; no death-event source |
| minimap and aggregate HUD | snapshot maps, positions and hud | Main UI; inspection also uses inspect_entity, not snapshot-only values |
| follow camera | stable id and Track pose | existing LiveShoreline follow; camera movement is user input, not creature behavior |

## Interpolation and identity limitations

CreatureRenderer measures arrival intervals with the wall clock, clamps them to
1–500 ms, then interpolates from the last displayed pose to the new snapshot.
This permits up to a snapshot-to-snapshot displacement of lag and freezes whatever
pose exists on pause (`advance(..., true)` returns before writing buffers). There
is no proved spatial/heading bound. New snapshot membership updates visible counts
before transforms are uploaded, so a paused spawn can expose unwritten slots.

Plants have no exported stable-ID-to-batch-slot mapping. Creature IDs exist in
Track dictionaries but are not stored alongside MultiMesh slots. A future numeric
harness must instrument these associations and read actual instance values; it must
not match entities by nearest position or certify CPU Track values as rendered poses.

This matrix records a failing baseline. Hiding an unsupported field with a reason
is permitted by the inventory requirement; labeling an invented channel does not
make the zero-INVENTED gate pass.
