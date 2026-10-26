extends "res://scripts/ShorelineStudy.gd"

const PlantRendererScript := preload("res://scripts/PlantRenderer.gd")
const CreatureRendererScript := preload("res://scripts/CreatureRenderer.gd")
const CREATURE_STRIDE := 16
var controller: Node
var living_plants: Node3D
var living_creatures: MultiMeshInstance3D
var ecology_label: Label
var diagnostic_elapsed := 0.0
var sim_time := 0.0
var creature_buffer := PackedFloat32Array()
var focus_index := -1
var capture_sim_seconds := 22.0

func _ready() -> void:
	controller = EvolutionSimNode.new()
	controller.set_script(load("res://scripts/SimController.gd"))
	add_child(controller)
	controller.call("reset_product_sim")
	super._ready()
	var requested_capture := OS.get_environment("EVOL_SHORELINE_CAPTURE_SIM_SECONDS")
	if requested_capture.is_valid_float():
		capture_sim_seconds = requested_capture.to_float()
	living_plants = PlantRendererScript.new()
	living_plants.setup(null)
	add_child(living_plants)
	living_creatures = CreatureRendererScript.new()
	# Species colour and vitality arrive per instance from the snapshot bridge.
	var creature_material := ShaderMaterial.new()
	creature_material.shader = load("res://assets/shaders/creature_coat.gdshader")
	living_creatures.setup(creature_material)
	add_child(living_creatures)
	var layer := CanvasLayer.new()
	add_child(layer)
	ecology_label = Label.new()
	ecology_label.position = Vector2(24, 78)
	ecology_label.add_theme_color_override("font_color", Color(0.92, 0.94, 0.88))
	ecology_label.add_theme_color_override("font_shadow_color", Color.BLACK)
	ecology_label.add_theme_constant_override("shadow_offset_x", 1)
	layer.add_child(ecology_label)
	# Replace the study caption; this scene runs the live deterministic core.
	for child in get_children():
		if child is CanvasLayer and child != layer:
			for label in child.get_children():
				if label is Label:
					label.text = "LIVING SHORELINE • live simulation\nWASD move   Q/E height   Right drag look   Wheel zoom   Tab next creature   Home reset   Space pause"

func _load_world_maps() -> Dictionary:
	return {"terrain": controller.call("get_static_terrain"), "water": controller.call("get_static_water")}

func _build_collection() -> void:
	# Non-interactive rocks, fallen wood, and distant backdrop trees remain scenic
	# assets. Every foreground living plant comes from a simulation entity.
	for placement in [["pine_01", 16.0, 25.0, 0.75], ["silver_fir_01", 24.0, 22.0, 0.72], ["pine_01", 35.0, 25.0, 0.8], ["silver_fir_01", 43.0, 27.0, 0.75]]:
		_place_distant_tree(placement[0], placement[1], placement[2], placement[3], rng.randf_range(-PI, PI))
	_place("dead_tree_lod1", 31.0, 40.5, 0.95, -0.9)
	_place("dead_tree_lod1", 20.0, 42.5, 0.65, 0.6)
	_scatter("rock_moss_set_01_a_lod0", 60, 0.8, 2.1, Vector2(17, 40), Vector2(34, 51))
	_scatter("rock_moss_set_01_c_lod0", 45, 0.7, 1.8, Vector2(17, 40), Vector2(34, 51))

func _process(delta: float) -> void:
	super._process(delta)
	if controller == null:
		return
	controller.call("update_product_runtime")
	if bool(controller.call("poll_render_snapshot")):
		var diff: Dictionary = controller.call("get_current_snapshot_diff")
		living_plants.apply_buffer(controller.call("build_plant_multimesh_buffer", 30000), bool(diff.get("plants_changed", true)))
		creature_buffer = controller.call("build_creature_multimesh_buffer", 12000)
		living_creatures.apply_buffer(creature_buffer, bool(diff.get("creatures_changed", true)))
		var hud: Dictionary = controller.call("get_current_render_hud")
		sim_time = float(hud.get("sim_time", 0.0))
		var creature_count := int(hud.get("creature_count", 0))
		var in_pond := _creatures_over_water()
		ecology_label.text = "%.1f s • %d living plants • %d creatures (%d on land, %d in the pond) • %s" % [sim_time, int(hud.get("plant_count", 0)), creature_count, creature_count - in_pond, in_pond, "PAUSED" if controller.get("paused") else "RUNNING"]
		var species: PackedInt32Array = hud.get("plant_species_counts", PackedInt32Array())
		if species.size() == 8:
			ecology_label.text += "\nGrass %d  •  reeds %d  •  lilies %d  •  ferns %d  •  shrubs %d" % [species[0], species[1], species[2], species[6], species[3] + species[5] + species[7]]
		ecology_label.text += "\nSimulated: low plants and creatures (coat colour = species, brightness = vitality).\nScenery only: tall trees, rocks and fallen wood."
		if elapsed - diagnostic_elapsed >= 5.0:
			diagnostic_elapsed = elapsed
			print("[LIVE_ECOLOGY] ", hud, " creatures_in_pond=", in_pond)
	var duration := OS.get_environment("EVOL_VIEWER_PERF_SECONDS")
	if duration.is_valid_float() and duration.to_float() > 0.0 and elapsed >= duration.to_float():
		get_tree().quit()

func _capture_due() -> bool:
	# Product pacing runs slower than wall-clock, so compare captures by sim time.
	return elapsed > 6.0 and sim_time >= capture_sim_seconds

func _creatures_over_water() -> int:
	var count := 0
	for base in range(0, creature_buffer.size(), CREATURE_STRIDE):
		if _height(creature_buffer[base + 3], creature_buffer[base + 11]) < level:
			count += 1
	return count

func _focus_next_creature() -> void:
	var count := creature_buffer.size() / CREATURE_STRIDE
	if count == 0:
		return
	focus_index = (focus_index + 1) % count
	var base := focus_index * CREATURE_STRIDE
	var target := Vector3(creature_buffer[base + 3], creature_buffer[base + 7], creature_buffer[base + 11])
	var heading := Vector3(creature_buffer[base + 0], 0.0, creature_buffer[base + 2]).normalized()
	if heading.is_zero_approx():
		heading = Vector3.FORWARD
	# Frame from the creature's flank so its silhouette and ground contact read clearly.
	var side := Vector3(-heading.z, 0.0, heading.x)
	var eye := target + side * 4.5 - heading * 1.5
	eye.y = maxf(_height(eye.x, eye.z), level) + 2.2
	camera.position = eye
	camera.look_at(target, Vector3.UP)

func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventKey and event.pressed and not event.echo and event.keycode == KEY_SPACE:
		controller.set("paused", not bool(controller.get("paused")))
	elif event is InputEventKey and event.pressed and not event.echo and event.keycode == KEY_TAB:
		_focus_next_creature()
	else:
		super._unhandled_input(event)
