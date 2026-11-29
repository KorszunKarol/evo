extends SceneTree

const Morphology := preload("res://scripts/CreatureMorphology.gd")
const Renderer := preload("res://scripts/CreatureRenderer.gd")
## Lives in the repository, outside res://; a standalone synced game/ folder has no census.
const CENSUS_PATH := "res://../documentation/graphics/data/genome_census_seed_default.json"
var failures := 0
var checks := 0

func _initialize() -> void:
	call_deferred("run")

func check(ok: bool, message: String) -> void:
	checks += 1
	if not ok:
		failures += 1
		push_error(message)

func run() -> void:
	var row := PackedFloat32Array()
	row.resize(22) # Last slot is a test-only stable-id sentinel; not an appearance input.
	row[12] = 0.6; row[13] = 0.6; row[14] = 0.6
	row[16] = 0.9; row[17] = 0.2; row[18] = 0.4
	row[19] = 0.3; row[20] = 0.996
	for archetype in 6:
		row[15] = archetype / 2
		row[12] = 0.6 if archetype % 2 == 0 else 0.8
		row[13] = [0.6, 0.8, 2.5, 2.5, 0.7, 0.5][archetype]
		if archetype == 2 or archetype == 3:
			row[12] = 0.5 if archetype == 2 else 0.7
		var original := Morphology.visual_for(row)
		check(original.archetype == archetype, "synthetic archetype %d" % archetype)
		row[10] = 999; row[21] = 12345
		check(var_to_bytes(original) == var_to_bytes(Morphology.visual_for(row)), "ID/species invariance %d" % archetype)
		for field in [16, 17, 18, 19, 20]:
			var varied := row.duplicate()
			varied[field] = 1.0 if field != 20 else 0.992
			var visual := Morphology.visual_for(varied)
			for key in ["archetype", "leg_count", "gait"]:
				check(visual[key] == original[key], "topology invariant %d field%d %s" % [archetype, field, key])
	row[16] = 0.5; row[17] = 0.5; row[18] = 0.5
	var grey: Color = Morphology.visual_for(row).coat
	check(grey.r == grey.g and grey.g == grey.b, "grey remains achromatic")
	row[16] = 2.0; row[17] = -1.0; row[18] = 0.0
	var limited: Color = Morphology.visual_for(row).coat
	check(limited.s <= 0.450001 and limited.v <= 0.600001 and limited.v >= 0.18, "pigment bounds")
	row[16] = 0; row[17] = 0; row[18] = 0
	check(is_equal_approx(Morphology.visual_for(row).coat.v, 0.18), "pigment black value floor")
	# Exactly representable thresholds, plus neighbours on either side.
	row[15] = 1; row[12] = 0.5; row[13] = 2.0
	check(Morphology.visual_for(row).archetype == 2, "capsule equality >= 4")
	row[13] = 1.999
	check(Morphology.visual_for(row).archetype == 3, "capsule below 4")
	row[15] = 2; row[13] = 0.5
	check(Morphology.visual_for(row).archetype == 4, "box equality >= 1")
	row[13] = 0.499
	check(Morphology.visual_for(row).archetype == 5, "box below 1")
	row[15] = 0; row[12] = 0.699
	check(Morphology.visual_for(row).archetype == 0, "sphere below .70")
	row[12] = 0.701
	check(Morphology.visual_for(row).archetype == 1, "sphere above .70")
	print("[INVARIANCE] identity/species=6/6 topology perturbations=90/90 grey=PASS HSV=PASS thresholds=6/6")
	var renderer := Renderer.new()
	renderer.setup()
	root.add_child(renderer)
	check(renderer.buckets.size() == 6, "six instance batches")
	for bucket in renderer.buckets:
		var arrays: Array = bucket.instance.multimesh.mesh.surface_get_arrays(0)
		var colors: PackedColorArray = arrays[Mesh.ARRAY_COLOR]
		check(colors.size() == arrays[Mesh.ARRAY_VERTEX].size(), "vertex color channel present")
		for color in colors:
			check(color == Color.WHITE, "white vertex color")
	row[12] = 1.0; row[13] = 1.0; row[14] = 1.0; row[3] = 1.0
	var state := {"snapshot_seq": 1, "sim_time": 0.0, "stride": row.size(), "ids": PackedInt64Array([44]), "state": row}
	renderer.apply_motion_state(state)
	renderer.advance(1.0)
	row[0] = 0.1
	state.state = row; state.snapshot_seq = 2; state.sim_time = 0.1
	renderer.apply_motion_state(state)
	renderer.advance(1.0)
	var track = renderer.tracks[44]
	check(absf(track.phase - 0.1 / 0.8 * TAU) < 0.00001, "distance-driven phase")
	var before: PackedFloat32Array = renderer.buckets[1].buffer.duplicate()
	renderer.advance(1.0, true)
	check(before.to_byte_array() == renderer.buckets[1].buffer.to_byte_array(), "pause freezes instance buffer")
	var phase: float = track.phase
	renderer.advance(1.0)
	check(track.phase == phase and track.speed == 0.0, "stationary phase")
	state.snapshot_seq = 1; state.sim_time = 0.0
	renderer.apply_motion_state(state)
	check(renderer.tracks[44].phase == 0.0, "replay reset phase")
	print("[MOTION] distance phase=PASS pause byte equality=PASS stationary=PASS replay reset=PASS vertex colours=6/6")
	renderer.queue_free()
	await process_frame
	if "--visual-only" in OS.get_cmdline_user_args():
		print("[MORPHOLOGY_RESULT] checks=%d failures=%d" % [checks, failures])
		quit(1 if failures > 0 else 0)
		return
	var sim := EvolutionSimNode.new()
	root.add_child(sim)
	sim.reset_sim(0, true)
	sim.set_scenario_name("product_viewer")
	sim.set_telemetry_profile("off")
	var census: Variant = JSON.parse_string(FileAccess.get_file_as_string(CENSUS_PATH)) if FileAccess.file_exists(CENSUS_PATH) else null
	var has_census: bool = census is Dictionary and (census as Dictionary).has("samples")
	var expected := [[16,16,15,25,8,13], [26,28,37,42,24,23], [6,15,9,43,12,9]]
	if has_census:
		print("[CENSUS] tick | compact broad wader stalker upright_box low_box | expected | matched IDs")
	else:
		print("[CENSUS] skipped (missing census json)")
	for sample in 3:
		var target: int = [3600,7200,18000][sample]
		while sim.get_tick_count() < target:
			sim.tick_once()
		var motion := sim.get_creature_motion_state()
		check(motion.stride == 88, "native row stride 88 (got %d)" % int(motion.stride))
		check(motion.has("genome_ids") and (motion.genome_ids as PackedInt64Array).size() == (motion.ids as PackedInt64Array).size(), "parallel genome_ids array")
		check(motion.tick_count == target, "exact deterministic tick")
		if not has_census:
			print("[LIVE] tick=%d stride=%d creatures=%d" % [int(motion.tick_count), int(motion.stride), (motion.ids as PackedInt64Array).size()])
			continue
		var counts := [0,0,0,0,0,0]
		var ids: PackedInt64Array = motion.ids
		var rows: PackedFloat32Array = motion.state
		var reference := {}
		for creature in census.samples[sample].creatures:
			reference[int(creature.stable_id)] = creature
		var matched := 0
		for i in ids.size():
			var visual := Morphology.visual_for(rows, i * int(motion.stride))
			counts[visual.archetype] += 1
			if reference.has(ids[i]):
				var creature: Dictionary = reference[ids[i]]
				var extents: Array = creature.collider_extents_xyz
				var length: float = maxf(extents[0], extents[2])
				var aspect: float = extents[1] / length
				var expected_type: int
				match int(creature.body_shape):
					0: expected_type = 0 if length < 0.70 else 1
					1: expected_type = 2 if aspect >= 4.00 else 3
					_: expected_type = 4 if aspect >= 1.00 else 5
				check(visual.archetype == expected_type, "census per-id classification %d" % ids[i])
				matched += 1
		check(counts == expected[sample], "census tick %d: %s != %s" % [target, counts, expected[sample]])
		check(matched == ids.size(), "all IDs match census")
		print("[CENSUS] %d | %s | %s | %d/%d" % [target, counts, expected[sample], matched, ids.size()])
	sim.queue_free()
	await process_frame
	print("[MORPHOLOGY_RESULT] checks=%d failures=%d" % [checks, failures])
	quit(1 if failures > 0 else 0)
