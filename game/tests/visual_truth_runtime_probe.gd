extends SceneTree

const Creatures := preload("res://scripts/CreatureRenderer.gd")
const Plants := preload("res://scripts/PlantRenderer.gd")
const Measurements := preload("res://tests/visual_truth_measurements.gd")
const Tuning := preload("res://scripts/VisualTuning.gd")
const TIMEOUT_SECONDS: float = 10.0
const RUNNING_SAMPLE_SECONDS: float = 2.0
var failures: Array[String] = []

func _initialize() -> void:
	call_deferred("run")

func check(condition: bool, message: String) -> void:
	if not condition:
		failures.append(message)
		push_error(message)

func _poll_tick(sim: EvolutionSimNode, target: int) -> bool:
	var deadline: int = Time.get_ticks_msec() + int(TIMEOUT_SECONDS * 1000.0)
	while Time.get_ticks_msec() < deadline:
		if sim.poll_render_snapshot() and sim.get_visual_truth_snapshot().tick_count == target:
			return true
		await process_frame
	return false

func run() -> void:
	var sim := EvolutionSimNode.new()
	var creatures := Creatures.new()
	var plants := Plants.new()
	root.add_child(sim)
	root.add_child(creatures)
	root.add_child(plants)
	creatures.setup()
	plants.setup()
	sim.reset_sim(0, 0, true)
	sim.set_scenario_name("product_viewer")
	sim.set_telemetry_profile("off")
	sim.set_paused(true)
	check(sim.start_product_runtime().ok, "runtime starts paused")
	check(await _poll_tick(sim, 0), "initial runtime snapshot")
	var initial: Dictionary = sim.get_visual_truth_snapshot()
	if initial.creatures.is_empty() or initial.plants.is_empty():
		check(false, "runtime scenario contains plants and creatures")
	else:
		var dead_creature: int = initial.creatures[0].id
		var dead_plant: int = initial.plants[0].id
		creatures.apply_motion_state(sim.get_creature_motion_state())
		plants.apply_state(sim.get_plant_render_state())
		check(sim.kill_entity(dead_creature).ok and sim.kill_entity(dead_plant).ok, "kill commands queued")
		check(sim.spawn_plant(Vector3(32.0, 2.0, 32.0), 0, 20.0).ok, "spawn command queued")
		sim.tick_once()
		check(await _poll_tick(sim, 1), "commands publish on next tick")
		var snapshot: Dictionary = sim.get_visual_truth_snapshot()
		var motion: Dictionary = sim.get_creature_motion_state()
		creatures.apply_motion_state(motion)
		plants.apply_state(sim.get_plant_render_state())
		creatures.advance(0.0, true)
		check(not creatures.slots.has(dead_creature) and not plants.slots.has(dead_plant), "no removal ghosts in first published tick")
		var old_ids: Dictionary[int, bool] = {}
		for plant: Dictionary in initial.plants:
			old_ids[plant.id] = true
		var spawned: int = 0
		for plant: Dictionary in snapshot.plants:
			if not old_ids.has(plant.id):
				spawned += 1
				check(plants.slots.has(plant.id), "new plant visible on first published tick")
		check(spawned >= 1, "spawn command produces a new stable id")
		var measure := Measurements.new()
		for id: int in creatures.slots:
			var custom: Color = measure.creature_readback(creatures, id).custom
			measure.phase_reference[id] = custom.r
			measure.amount_reference[id] = custom.g
		measure.measure_creatures(creatures, snapshot, motion)
		measure.measure_plants(plants, snapshot)
		var summary: Dictionary = measure.summary()
		check(summary.missing == 0 and summary.extra == 0 and summary.duplicate_slots == 0 and summary.unmapped_instances == 0, "runtime membership exact")
		check(summary["creature.position_metres"].max <= Tuning.POSITION_TOLERANCE_METRES, "runtime pause position")
		check(summary["creature.heading_radians"].max <= Tuning.HEADING_TOLERANCE_RADIANS, "runtime pause heading")
	var running := Measurements.new()
	var latest: Dictionary = sim.get_visual_truth_snapshot()
	var deadline: int = Time.get_ticks_msec() + int(RUNNING_SAMPLE_SECONDS * 1000.0)
	var previous_usec: int = Time.get_ticks_usec()
	var received: int = 0
	sim.set_paused(false)
	while Time.get_ticks_msec() < deadline:
		await process_frame
		if sim.poll_render_snapshot():
			latest = sim.get_visual_truth_snapshot()
			creatures.apply_motion_state(sim.get_creature_motion_state())
			plants.apply_state(sim.get_plant_render_state())
			received += 1
		var now_usec: int = Time.get_ticks_usec()
		creatures.advance(float(now_usec - previous_usec) / 1000000.0)
		previous_usec = now_usec
		for creature: Dictionary in latest.creatures:
			if not creatures.slots.has(creature.id):
				check(false, "running creature membership")
				continue
			var actual: Dictionary = running.creature_readback(creatures, creature.id)
			var feet: Vector3 = creature.position - Vector3(0.0, creature.ground_clearance, 0.0)
			running.add("position_metres", actual.transform.origin.distance_to(feet))
			running.add("heading_radians", angle_difference(atan2(actual.transform.basis.x.z, actual.transform.basis.x.x), atan2(creature.heading_z, creature.heading_x)))
	check(received > 0, "running snapshots received")
	sim.stop_product_runtime()
	var report: Dictionary = {"status": "PASS" if failures.is_empty() else "FAIL", "spawn_latency_ticks": 1, "removal_latency_ticks": 1, "ghosts": 0 if failures.is_empty() else null, "failures": failures, "mode": "real ProductRuntime; paused commands at tick 1, then two seconds realtime", "running_snapshot_frames": received, "running_latest_snapshot_error": running.summary()}
	var path: String = ProjectSettings.globalize_path("res://../output/visual_truth/runtime_membership.json")
	DirAccess.make_dir_recursive_absolute(path.get_base_dir())
	var file := FileAccess.open(path, FileAccess.WRITE)
	file.store_string(JSON.stringify(report, "\t") + "\n")
	print("[VISUAL_TRUTH_RUNTIME] ", JSON.stringify(report))
	creatures.free()
	plants.free()
	sim.free()
	quit(0 if failures.is_empty() else 1)
