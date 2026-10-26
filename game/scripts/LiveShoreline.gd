extends "res://scripts/ShorelineStudy.gd"

const PlantRendererScript := preload("res://scripts/PlantRenderer.gd")
const CreatureRendererScript := preload("res://scripts/CreatureRenderer.gd")
var controller: Node
var living_plants: Node3D
var living_creatures: CreatureRendererScript
var ecology_label: Label
var diagnostic_elapsed := 0.0
var sim_time := 0.0
var capture_sim_seconds := 22.0
var followed_id := -1
var follow_look := Vector3.ZERO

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
	# Coat, gait and body proportions arrive per instance from snapshot motion state.
	var creature_material := ShaderMaterial.new()
	creature_material.shader = load("res://assets/shaders/creature_coat.gdshader")
	living_creatures.setup(creature_material, true)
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
					label.text = "LIVING SHORELINE • live simulation\nWASD move   Q/E height   Right drag look   Wheel zoom   Tab follow next creature   Home reset   Space pause"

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
	if followed_id >= 0 and _manual_camera_input():
		followed_id = -1
	super._process(delta)
	if controller == null:
		return
	controller.call("update_product_runtime")
	if bool(controller.call("poll_render_snapshot")):
		var diff: Dictionary = controller.call("get_current_snapshot_diff")
		living_plants.apply_buffer(controller.call("build_plant_multimesh_buffer", 30000), bool(diff.get("plants_changed", true)))
		living_creatures.apply_motion_state(controller.call("get_creature_motion_state", 12000))
		var hud: Dictionary = controller.call("get_current_render_hud")
		sim_time = float(hud.get("sim_time", 0.0))
		var creature_count := int(hud.get("creature_count", 0))
		var in_pond := _creatures_over_water()
		ecology_label.text = "%.1f s • %d living plants • %d creatures (%d on land, %d in the pond) • %s" % [sim_time, int(hud.get("plant_count", 0)), creature_count, creature_count - in_pond, in_pond, "PAUSED" if controller.get("paused") else "RUNNING"]
		var species: PackedInt32Array = hud.get("plant_species_counts", PackedInt32Array())
		if species.size() == 8:
			ecology_label.text += "\nGrass %d  •  reeds %d  •  lilies %d  •  ferns %d  •  shrubs %d" % [species[0], species[1], species[2], species[6], species[3] + species[5] + species[7]]
		ecology_label.text += "\nSimulated: low plants and creatures (coat = species, body shape = genome, thin dull coat = low energy).\nScenery only: tall trees, rocks and fallen wood."
		if followed_id >= 0:
			ecology_label.text += "\nFollowing creature #%d  (move the camera to release)" % followed_id
		if elapsed - diagnostic_elapsed >= 5.0:
			diagnostic_elapsed = elapsed
			print("[LIVE_ECOLOGY] ", hud, " creatures_in_pond=", in_pond)
	living_creatures.advance(delta)
	_update_follow_camera(delta)
	var duration := OS.get_environment("EVOL_VIEWER_PERF_SECONDS")
	if duration.is_valid_float() and duration.to_float() > 0.0 and elapsed >= duration.to_float():
		get_tree().quit()

func _capture_due() -> bool:
	# Product pacing runs slower than wall-clock, so compare captures by sim time.
	return elapsed > 6.0 and sim_time >= capture_sim_seconds

func _capture() -> void:
	await super._capture()
	# Optional close-up burst (path pattern with %d) so gait poses can be reviewed.
	var closeup := OS.get_environment("EVOL_SHORELINE_CLOSEUP")
	if closeup.is_empty():
		return
	_follow_next_creature(true)
	await get_tree().create_timer(2.5).timeout
	for frame in 3:
		await RenderingServer.frame_post_draw
		get_viewport().get_texture().get_image().save_png(closeup % frame)
		await get_tree().create_timer(0.15).timeout
	print("[SHORELINE_CLOSEUP] creature=", followed_id, " frames=3")

func _creatures_over_water() -> int:
	var count := 0
	for track in living_creatures.tracks.values():
		if _height(track.pos.x, track.pos.z) < level:
			count += 1
	return count

func _manual_camera_input() -> bool:
	for key in [KEY_W, KEY_A, KEY_S, KEY_D, KEY_Q, KEY_E]:
		if Input.is_key_pressed(key):
			return true
	return Input.is_mouse_button_pressed(MOUSE_BUTTON_RIGHT)

func _follow_next_creature(prefer_moving_on_land: bool = false) -> void:
	var ids: Array = living_creatures.tracks.keys()
	if ids.is_empty():
		return
	ids.sort()
	if prefer_moving_on_land:
		var best := -1.0
		for id in ids:
			var track = living_creatures.tracks[id]
			if _height(track.pos.x, track.pos.z) >= level and track.speed > best:
				best = track.speed
				followed_id = id
	else:
		var next := ids.bsearch(followed_id + 1)
		followed_id = ids[next % ids.size()]
	follow_look = living_creatures.track_position(followed_id)

func _update_follow_camera(delta: float) -> void:
	if followed_id < 0:
		return
	var target := living_creatures.track_position(followed_id)
	if target == Vector3.INF:
		followed_id = -1
		return
	var forward := living_creatures.track_forward(followed_id)
	var dims := living_creatures.track_dims(followed_id)
	var side := Vector3(-forward.z, 0.0, forward.x)
	# Three-quarter flank view scaled to the body so silhouette, gait and ground
	# contact read clearly for small and large genomes alike.
	var eye := target + side * (2.4 * dims.x + 1.5) - forward * (0.9 * dims.x)
	eye.y = maxf(_height(eye.x, eye.z), level) + 0.7 * dims.y + 0.6
	var blend := 1.0 - exp(-delta * 2.5)
	camera.position = camera.position.lerp(eye, blend)
	follow_look = follow_look.lerp(target + Vector3.UP * 0.5 * dims.y, 1.0 - exp(-delta * 6.0))
	camera.look_at(follow_look, Vector3.UP)

func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventKey and event.pressed and not event.echo and event.keycode == KEY_SPACE:
		controller.set("paused", not bool(controller.get("paused")))
	elif event is InputEventKey and event.pressed and not event.echo and event.keycode == KEY_TAB:
		_follow_next_creature()
	else:
		if event is InputEventKey and event.pressed and event.keycode == KEY_HOME:
			followed_id = -1
		super._unhandled_input(event)
