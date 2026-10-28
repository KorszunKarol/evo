extends SceneTree

const Creatures := preload("res://scripts/CreatureRenderer.gd")
const Plants := preload("res://scripts/PlantRenderer.gd")
const Measurements := preload("res://tests/visual_truth_measurements.gd")
const Tuning := preload("res://scripts/VisualTuning.gd")
const GOLDEN_TICKS: Array[int] = [600, 3600, 18000]
const REPORT_PATH := "res://../output/visual_truth/numeric_baseline.json"
var failures: Array[String] = []
var creature_renderer: Creatures
var plant_renderer: Plants
var samples: Array[Dictionary] = []
var interpolation := Measurements.new()
var membership_cases: int = 0
var perturbation_cases: int = 0
var cross_talk: Array[Dictionary] = []

func _initialize() -> void:
	call_deferred("run")

func check(condition: bool, message: String) -> void:
	if not condition:
		failures.append(message)
		push_error(message)

func run() -> void:
	creature_renderer = Creatures.new()
	plant_renderer = Plants.new()
	root.add_child(creature_renderer)
	root.add_child(plant_renderer)
	creature_renderer.setup()
	plant_renderer.setup()
	_membership_and_pause()
	_perturbations()
	if not "--synthetic-only" in OS.get_cmdline_user_args():
		var sim := EvolutionSimNode.new()
		root.add_child(sim)
		sim.reset_sim(0, 0, true)
		sim.set_scenario_name("product_viewer")
		sim.set_telemetry_profile("off")
		for target in GOLDEN_TICKS:
			while sim.get_tick_count() < target - 1:
				sim.tick_once()
			var prior: Dictionary = sim.get_creature_motion_state()
			creature_renderer.apply_motion_state(prior)
			creature_renderer.advance(0.0, true)
			var previous_positions: Dictionary[int, Vector3] = {}
			var previous_phases: Dictionary[int, float] = {}
			for id: int in creature_renderer.slots:
				var before: Dictionary = Measurements.new().creature_readback(creature_renderer, id)
				previous_positions[id] = before.transform.origin
				previous_phases[id] = before.custom.r
			sim.tick_once()
			var raw: Dictionary = sim.get_visual_truth_snapshot()
			var motion: Dictionary = sim.get_creature_motion_state()
			var plants: Dictionary = sim.get_plant_render_state()
			check(raw.tick_count == target and motion.tick_count == target and plants.tick_count == target, "golden tick identity")
			creature_renderer.apply_motion_state(motion)
			plant_renderer.apply_state(plants)
			_measure_interpolation(raw, "arrival")
			creature_renderer.advance(creature_renderer._display_interval * 0.5)
			_measure_interpolation(raw, "half_interval")
			creature_renderer.advance(0.0, true)
			var measure := Measurements.new()
			for creature: Dictionary in raw.creatures:
				var id: int = creature.id
				var phase: float = previous_phases.get(id, 0.0)
				if previous_positions.has(id):
					var feet: Vector3 = creature.position - Vector3(0.0, creature.ground_clearance, 0.0)
					var start: Vector3 = previous_positions[id]
					var distance: float = Vector2(feet.x - start.x, feet.z - start.z).length()
					phase = fposmod(phase + distance / (Tuning.STRIDE_BODY_LENGTHS * creature.body_length) * TAU, TAU)
					measure.amount_reference[id] = clampf(distance / Tuning.FIXED_TICK_SECONDS / creature.body_length, 0.0, 1.0)
				measure.phase_reference[id] = phase
			measure.measure_creatures(creature_renderer, raw, motion)
			measure.measure_plants(plant_renderer, raw)
			var result: Dictionary = measure.summary()
			result.tick = target
			result.creatures = raw.creatures.size()
			result.plants = raw.plants.size()
			_validate_phase1_sample(result)
			samples.append(result)
			print("[VISUAL_TRUTH_GOLDEN] ", JSON.stringify(result))
			await process_frame
		sim.free()
	var report: Dictionary = {
		"phase1_membership_pause_status": "PASS" if failures.is_empty() else "FAIL",
		"scenario": "product_viewer", "seed_policy": "scenario defaults: genome/terrain=2025, plants=1337, reproduction=48879",
		"golden_samples": samples, "running_interpolation_latest_snapshot_error": interpolation.summary(),
		"membership_assertions": membership_cases, "perturbation_fields": perturbation_cases,
		"perturbation_cross_talk": cross_talk, "failures": failures,
		"dimension_scope": "Actual transform scale and undeformed mesh AABB; GPU skin/foot dimensions remain a Phase 3/4 measurement obligation.",
		"snapshot_perturbation_report": "output/visual_truth/snapshot_perturbations.json",
		"perturbation_scope": "Renderer boundary: one native-stream field changed per synthetic frame; golden samples independently check native streams against raw snapshot fields. Hidden motion fields are tested as unchanged channels.",
		"growth_health": "hidden: development and health have no independent presentation channel"
	}
	var path: String = ProjectSettings.globalize_path(REPORT_PATH)
	DirAccess.make_dir_recursive_absolute(path.get_base_dir())
	var file := FileAccess.open(path, FileAccess.WRITE)
	check(file != null, "numeric evidence file writable")
	if file != null:
		file.store_string(JSON.stringify(report, "\t") + "\n")
	print("[VISUAL_TRUTH_RESULT] phase1_failures=%d cross_talk=%d samples=%d" % [failures.size(), cross_talk.size(), samples.size()])
	creature_renderer.free()
	plant_renderer.free()
	quit(1 if not failures.is_empty() else 0)

func _validate_phase1_sample(result: Dictionary) -> void:
	check(result.missing == 0 and result.extra == 0 and result.duplicate_slots == 0 and result.unmapped_instances == 0, "100% stable-id membership")
	for prefix: String in ["creature", "plant"]:
		if result.has(prefix + ".position_metres"):
			check(result[prefix + ".position_metres"].max <= Tuning.POSITION_TOLERANCE_METRES, prefix + " pause position")
	if result.has("creature.heading_radians"):
		check(result["creature.heading_radians"].max <= Tuning.HEADING_TOLERANCE_RADIANS, "paused heading")
	for key: String in result:
		if key.begins_with("bridge.") or key.contains(".custom_") or key.contains(".color_"):
			check(result[key].max <= Tuning.FIELD_TOLERANCE, "native field " + key)

func _measure_interpolation(raw: Dictionary, stage: String) -> void:
	for creature: Dictionary in raw.creatures:
		var id: int = creature.id
		if not creature_renderer.slots.has(id):
			continue
		var actual: Dictionary = interpolation.creature_readback(creature_renderer, id)
		var feet: Vector3 = creature.position - Vector3(0.0, creature.ground_clearance, 0.0)
		interpolation.add(stage + ".position_metres", actual.transform.origin.distance_to(feet))
		var yaw: float = atan2(creature.heading.z, creature.heading.x)
		interpolation.add(stage + ".heading_radians", angle_difference(atan2(actual.transform.basis.x.z, actual.transform.basis.x.x), yaw))

func _creature_state(ids: PackedInt64Array, sequence: int) -> Dictionary:
	var rows := PackedFloat32Array()
	rows.resize(ids.size() * 21)
	for index in ids.size():
		var base: int = index * 21
		rows[base] = 10.0 + index
		rows[base + 2] = 20.0
		rows[base + 3] = 1.0
		rows[base + 7] = 1.0
		rows[base + 8] = 0.8
		rows[base + 9] = 1.0
		rows[base + 12] = 0.6
		rows[base + 13] = 0.6
		rows[base + 14] = 0.6
		rows[base + 16] = 0.5
		rows[base + 17] = 0.4
		rows[base + 18] = 0.3
		rows[base + 19] = 0.3
		rows[base + 20] = 0.995
	return {"snapshot_seq": sequence, "sim_time": sequence * Tuning.FIXED_TICK_SECONDS, "stride": 21, "ids": ids, "state": rows}

func _plant_state(ids: PackedInt64Array, sequence: int) -> Dictionary:
	var rows := PackedFloat32Array()
	rows.resize(ids.size() * 16)
	for index in ids.size():
		var base: int = index * 16
		rows[base] = 1.0
		rows[base + 5] = 0.5
		rows[base + 10] = 1.0
		rows[base + 3] = 10.0 + index
		rows[base + 11] = 20.0
		rows[base + 13] = 0.8
		rows[base + 14] = 0.2
	return {"snapshot_seq": sequence, "ids": ids, "buffer": rows}

func _membership_and_pause() -> void:
	var measure := Measurements.new()
	for population in [1, 65, 3, 0, 2]:
		var ids := PackedInt64Array()
		for index in population:
			ids.append(9007199254740993 + index)
		var sequence: int = 20000 + membership_cases
		creature_renderer.apply_motion_state(_creature_state(ids, sequence))
		plant_renderer.apply_state(_plant_state(ids, sequence))
		check(creature_renderer.slots.size() == population and plant_renderer.slots.size() == population, "spawn/removal membership without advance")
		var creature_visible: int = 0
		for bucket in creature_renderer.buckets:
			creature_visible += bucket.instance.multimesh.visible_instance_count
		var plant_visible: int = 0
		for batch in plant_renderer.batches:
			plant_visible += batch.instance.multimesh.visible_instance_count
		check(creature_visible == population and plant_visible == population, "zero ghost/hidden slots")
		for index in population:
			var creature: Dictionary = measure.creature_readback(creature_renderer, ids[index])
			var plant: Dictionary = measure.plant_readback(plant_renderer, ids[index])
			var expected := Vector3(10.0 + index, 0.0, 20.0)
			check(creature.transform.origin.distance_to(expected) <= Tuning.POSITION_TOLERANCE_METRES, "initialized creature slot")
			check(plant.transform.origin.distance_to(expected) <= Tuning.POSITION_TOLERANCE_METRES, "initialized plant slot")
		membership_cases += 1
	var moving: Dictionary = _creature_state(PackedInt64Array([9007199254740993]), 30000)
	creature_renderer.apply_motion_state(moving)
	moving = _creature_state(PackedInt64Array([9007199254740993]), 30001)
	moving.state[0] += 0.25
	moving.state[3] = cos(0.5)
	moving.state[4] = sin(0.5)
	creature_renderer.apply_motion_state(moving)
	creature_renderer.advance(creature_renderer._display_interval * 0.25)
	creature_renderer.advance(0.0, true)
	var settled: Dictionary = measure.creature_readback(creature_renderer, moving.ids[0])
	check(settled.transform.origin.distance_to(Vector3(10.25, 0, 20)) <= Tuning.POSITION_TOLERANCE_METRES, "pause settles latest snapshot")
	check(absf(angle_difference(atan2(settled.transform.basis.x.z, settled.transform.basis.x.x), 0.5)) <= Tuning.HEADING_TOLERANCE_RADIANS, "pause heading")
	creature_renderer.advance(1.0, true)
	check(var_to_bytes(settled) == var_to_bytes(measure.creature_readback(creature_renderer, moving.ids[0])), "repeated pause is stable")
	membership_cases += 1

func _perturbations() -> void:
	var allowed: Array[Array] = [["position"], ["position"], ["position"], ["heading"], ["heading"], [], [], [], ["color"], [], [], ["custom_a"], ["scale"], ["scale"], ["scale"], ["mesh"], ["color"], ["color"], ["color"], ["custom_b"], ["custom_a"]]
	var measure := Measurements.new()
	for field in 21:
		creature_renderer.apply_motion_state(_creature_state(PackedInt64Array(), -2))
		var base: Dictionary = _creature_state(PackedInt64Array([44]), 1)
		creature_renderer.apply_motion_state(base)
		creature_renderer.advance(0.0, true)
		var before: Dictionary = measure.channels(measure.creature_readback(creature_renderer, 44))
		var changed: Dictionary = _creature_state(PackedInt64Array([44]), 0)
		changed.state[field] += 1.0 if field in [11, 15] else (0.001 if field == 20 else 0.1)
		creature_renderer.apply_motion_state(changed)
		creature_renderer.advance(0.0, true)
		var after: Dictionary = measure.channels(measure.creature_readback(creature_renderer, 44))
		for channel: String in before:
			if measure.channel_changed(before[channel], after[channel]) and channel not in allowed[field]:
				cross_talk.append({"field": Measurements.MOTION_FIELDS[field], "unexpected_channel": channel})
		perturbation_cases += 1
	for field in 16:
		var base: Dictionary = _plant_state(PackedInt64Array([55]), 1)
		plant_renderer.apply_state(base)
		var before: Dictionary = measure.plant_readback(plant_renderer, 55)
		var changed: Dictionary = _plant_state(PackedInt64Array([55]), 0)
		changed.buffer[field] += 0.1
		plant_renderer.apply_state(changed)
		var after: Dictionary = measure.plant_readback(plant_renderer, 55)
		if field < 12:
			check(before.custom == after.custom, "plant transform perturbation preserves condition")
		elif field == 12 or field == 15:
			check(before.transform == after.transform and before.custom == after.custom, "plant art perturbation preserves state")
		else:
			check(before.transform == after.transform, "plant condition preserves transform")
		perturbation_cases += 1
