extends SceneTree

const Creatures := preload("res://scripts/CreatureRenderer.gd")
const Plants := preload("res://scripts/PlantRenderer.gd")
const Measurements := preload("res://tests/visual_truth_measurements.gd")
const Tuning := preload("res://scripts/VisualTuning.gd")
var failures: Array[String] = []
var cross_talk: Array[Dictionary] = []
var cases: Array[Dictionary] = []

func _initialize() -> void:
	call_deferred("run")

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
	var raw: Dictionary = sim.get_visual_truth_snapshot()
	var creature: Dictionary = raw.creatures[0]
	var plant: Dictionary = raw.plants[0]
	var specifications: Array[Dictionary] = []
	var creature_allowed: Dictionary = {
		"position_x": ["position", "custom_r", "custom_g"], "position_y": ["position"], "position_z": ["position", "custom_r", "custom_g"],
		"heading_x": ["heading"], "heading_y": [], "heading_z": ["heading"],
		"velocity_x": [], "velocity_y": [], "velocity_z": [], "size": [],
		"energy_fraction": ["color"], "health_fraction": [], "genome_id": [], "species_id": [],
		"diet": ["custom_a"], "body_length": ["scale"], "body_height": ["scale"], "body_width": ["scale"],
		"body_family": ["mesh"], "genome_color_r": ["color"], "genome_color_g": ["color"], "genome_color_b": ["color"],
		"density": ["custom_b"], "brain_complexity": ["custom_a"], "generation": [], "segment_count": [],
		"leg_pairs": [], "hip_height": [], "neck_length": [], "tail_length": [], "armour": [], "mouth": []
	}
	for field: String in creature_allowed:
		var value: float
		if field.begins_with("position_"):
			value = creature.position[field.right(1).unicode_at(0) - "x".unicode_at(0)] + 0.1
		elif field.begins_with("heading_") or field.begins_with("velocity_"):
			var vector: Vector3 = creature[field.get_slice("_", 0)]
			value = vector[field.right(1).unicode_at(0) - "x".unicode_at(0)] + 0.1
		else:
			value = float(creature[field]) + (0.001 if field == "brain_complexity" else (1.0 if field in ["diet", "body_family", "generation", "segment_count", "leg_pairs", "genome_id", "species_id"] else 0.1))
		if field == "diet":
			value = 1.0 - float(creature.diet)
		if field == "body_family":
			value = fmod(float(creature.body_family) + 1.0, 3.0)
		specifications.append({"plant": false, "id": creature.id, "field": field, "value": value, "baseline": float(creature[field]) if creature.has(field) else value - 0.1, "allowed": creature_allowed[field]})
	var plant_allowed: Dictionary = {"position_x": ["position"], "position_y": ["position"], "position_z": ["position"], "radius": [], "energy_fraction": [], "height": ["scale"], "crown_radius": ["scale"], "foliage_fraction": ["custom_r"], "development": [], "stress": ["custom_g"], "species_id": ["mesh"]}
	for field: String in plant_allowed:
		var value: float = float(plant[field]) + 0.1
		if field == "species_id":
			value = fmod(float(plant.species_id) + 1.0, 8.0)
		specifications.append({"plant": true, "id": plant.id, "field": field, "value": value, "baseline": float(plant[field]), "allowed": plant_allowed[field]})
	var measure := Measurements.new()
	for specification in specifications:
		var baseline: Dictionary = sim.probe_visual_truth_field(specification.id, specification.plant, specification.field, specification.baseline)
		var changed: Dictionary = sim.probe_visual_truth_field(specification.id, specification.plant, specification.field, specification.value)
		if not baseline.ok or not changed.ok:
			failures.append("Unsupported probe field " + specification.field)
			continue
		baseline.creatures.snapshot_seq = 1
		baseline.plants.snapshot_seq = 1
		changed.creatures.snapshot_seq = 2
		changed.plants.snapshot_seq = 2
		creatures.apply_motion_state(baseline.creatures)
		creatures.advance(0.0, true)
		plants.apply_state(baseline.plants)
		var before: Dictionary = measure.channels(measure.plant_readback(plants, plant.id) if specification.plant else measure.creature_readback(creatures, creature.id))
		var peers: Dictionary[int, Dictionary] = {}
		for id: int in creatures.slots:
			if id != specification.id:
				peers[id] = {"plant": false, "channels": measure.channels(measure.creature_readback(creatures, id))}
		for id: int in plants.slots:
			if id != specification.id:
				peers[id] = {"plant": true, "channels": measure.channels(measure.plant_readback(plants, id))}
		creatures.apply_motion_state(changed.creatures)
		creatures.advance(0.0, true)
		plants.apply_state(changed.plants)
		var after: Dictionary = measure.channels(measure.plant_readback(plants, plant.id) if specification.plant else measure.creature_readback(creatures, creature.id))
		var observed: Array[String] = []
		for channel: String in before:
			if measure.channel_changed(before[channel], after[channel]):
				observed.append(channel)
				if channel not in specification.allowed:
					cross_talk.append({"plant": specification.plant, "field": specification.field, "unexpected_channel": channel})
		for id: int in peers:
			var peer: Dictionary = peers[id]
			var after_peer: Dictionary = measure.channels(measure.plant_readback(plants, id) if peer.plant else measure.creature_readback(creatures, id))
			for channel: String in peer.channels:
				if measure.channel_changed(peer.channels[channel], after_peer[channel]):
					cross_talk.append({"field": specification.field, "other_entity_id": id, "unexpected_channel": channel})
		cases.append({"plant": specification.plant, "field": specification.field, "changed_channels": observed, "allowed_channels": specification.allowed})
	var report: Dictionary = {"status": "BASELINE", "cases": cases, "cross_talk": cross_talk, "failures": failures, "scope": "Private WorldSnapshot copy -> same native product packers -> actual MultiMesh buffer. All non-target entities checked for isolation; GPU skin channels deferred to Phase 3/4."}
	var path: String = ProjectSettings.globalize_path("res://../output/visual_truth/snapshot_perturbations.json")
	DirAccess.make_dir_recursive_absolute(path.get_base_dir())
	var file := FileAccess.open(path, FileAccess.WRITE)
	file.store_string(JSON.stringify(report, "\t") + "\n")
	print("[VISUAL_TRUTH_SNAPSHOT_PERTURBATIONS] fields=%d cross_talk=%d failures=%d" % [cases.size(), cross_talk.size(), failures.size()])
	sim.free()
	creatures.free()
	plants.free()
	quit(0 if failures.is_empty() else 1)
