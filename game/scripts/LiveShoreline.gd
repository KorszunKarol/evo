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
var follow_side := 1.0
var capture_caption := ""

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
	living_creatures.setup()
	add_child(living_creatures)
	var layer := CanvasLayer.new()
	add_child(layer)
	ecology_label = Label.new()
	ecology_label.position = Vector2(24, 78)
	ecology_label.add_theme_font_size_override("font_size", 13)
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
		ecology_label.text += "\nSimulated: low plants and creatures (body plan = genome shape and proportions, colour = inherited genome colour.\nplates/spines = density, eyes = brain size, jaws = carnivore, dull coat = low energy).\nScenery only: tall trees, rocks and fallen wood."
		if followed_id >= 0:
			ecology_label.text += "\nFollowing creature #%d  (move the camera to release)" % followed_id
		if elapsed - diagnostic_elapsed >= 5.0:
			diagnostic_elapsed = elapsed
			print("[LIVE_ECOLOGY] ", hud, " creatures_in_pond=", in_pond)
	if not capture_caption.is_empty():
		ecology_label.text = capture_caption
	living_creatures.advance(delta, bool(controller.get("paused")))
	_update_follow_camera(delta)
	var duration := OS.get_environment("EVOL_VIEWER_PERF_SECONDS")
	if duration.is_valid_float() and duration.to_float() > 0.0 and elapsed >= duration.to_float():
		var samples := frame_times.duplicate()
		var total := 0.0
		for ms in samples:
			total += ms
		samples.sort()
		if not samples.is_empty():
			print("[MORPHOLOGY_PERF] n=%d mean_ms=%.4f p95_ms=%.4f creatures=%d renderer=%s" % [samples.size(), total / samples.size(), samples[int(samples.size() * 0.95)], living_creatures.tracks.size(), RenderingServer.get_video_adapter_name()])
		get_tree().quit()

func _capture_due() -> bool:
	# Product pacing runs slower than wall-clock, so compare captures by sim time.
	return elapsed > 6.0 and sim_time >= capture_sim_seconds

func _capture() -> void:
	await super._capture()
	var closeup := OS.get_environment("EVOL_SHORELINE_CLOSEUP")
	if closeup.is_empty():
		return
	var was_paused: bool = controller.get("paused")
	controller.set("paused", true)
	followed_id = -1
	# Drain the last published snapshot before selecting fixed capture poses.
	await get_tree().create_timer(0.25).timeout
	var saved_pose := camera.transform
	for archetype in 6:
		var pick := _capture_pick(archetype)
		if pick.is_empty():
			print("[SHORELINE_CLOSEUP] no_clear_candidate=", CreatureMorphology.NAMES[archetype])
			continue
		var path := _closeup_path(closeup, CreatureMorphology.NAMES[archetype])
		await _capture_creature(pick, path)
	# Natural density extremes of one body plan, at identical camera scale.
	var density_pair: Array[Dictionary] = []
	var widest := 0.0
	var pair_score := -INF
	for archetype in 6:
		var low := _capture_pick(archetype, -1)
		var high := _capture_pick(archetype, 1)
		if low.is_empty() or high.is_empty():
			continue
		var spread: float = living_creatures.tracks[high.id].visual.density_D-living_creatures.tracks[low.id].visual.density_D
		var low_track = living_creatures.tracks[low.id]
		var high_track = living_creatures.tracks[high.id]
		var score := spread+(1.0 if _height(low_track.pos.x,low_track.pos.z)>=level else 0.0)+(1.0 if _height(high_track.pos.x,high_track.pos.z)>=level else 0.0)
		if low.id != high.id and spread>0.2 and score>pair_score:
			pair_score=score
			widest = spread
			density_pair = [low, high]
	if not density_pair.is_empty():
		var images: Array[Image] = []
		var archetype: int = living_creatures.tracks[density_pair[0].id].visual.archetype
		var base_name: String = CreatureMorphology.NAMES[archetype]
		for i in 2:
			images.append(await _capture_creature(density_pair[i], _closeup_path(closeup, base_name+ ("_density_low" if i==0 else "_density_high"))))
		var pair := Image.create(images[0].get_width()*2, images[0].get_height(), false, images[0].get_format())
		for i in 2:
			pair.blit_rect(images[i], Rect2i(Vector2i.ZERO, images[i].get_size()), Vector2i(images[0].get_width()*i, 0))
		var pair_path := _closeup_path(closeup, base_name+"_density_pair")
		pair.save_png(pair_path)
		print("[SHORELINE_DENSITY_PAIR] spread=", widest, " path=", pair_path)
	camera.transform = saved_pose
	controller.set("paused", was_paused)

func _closeup_path(pattern: String, name: String) -> String:
	var path := pattern.replace("%d", name).replace("%s", name)
	if path == pattern:
		path = pattern.get_basename()+"_"+name+".png"
	DirAccess.make_dir_recursive_absolute(path.get_base_dir())
	return path

func _capture_creature(pick: Dictionary, path: String) -> Image:
	var track = living_creatures.tracks[pick.id]
	camera.position = pick.eye
	camera.look_at(track.pos+Vector3.UP*track.dims.y*0.5, Vector3.UP)
	var caption := ecology_label.text
	capture_caption = "%s • D=%.4f • B=%.4f • diet=%d • L/H/W=%s\nPaused snapshot • inherited pigment • natural density relief" % [CreatureMorphology.NAMES[track.visual.archetype], track.visual.density_D, track.visual.brain_B, track.visual.diet, track.dims]
	await get_tree().create_timer(0.65).timeout
	await RenderingServer.frame_post_draw
	var image := get_viewport().get_texture().get_image()
	var error := image.save_png(path)
	if error != OK:
		push_error("Creature close-up failed: %s (%d)" % [path,error])
	print("[SHORELINE_CLOSEUP] archetype=%s id=%d D=%.5f dims=%s land=%s speed=%.5f coat=%s clear_ray=true scenery_blocks=%d path=%s" % [CreatureMorphology.NAMES[track.visual.archetype],pick.id,track.visual.density_D,track.dims,_height(track.pos.x,track.pos.z)>=level,track.speed,track.coat,pick.scenery_blocks,path])
	capture_caption = ""
	ecology_label.text = caption
	return image

func _capture_pick(archetype: int, density_extreme: int = 0) -> Dictionary:
	var best := -INF
	var pick := {}
	var scenery := _capture_scenery_bounds()
	for id in living_creatures.tracks:
		var track = living_creatures.tracks[id]
		if track.visual.archetype != archetype:
			continue
		var forward := living_creatures.track_forward(id)
		for flank in [1.0,-1.0,2.0,-2.0]:
			for orbit in [-0.3,0.0,0.3]:
				var eye := _follow_eye(track.pos,forward,track.dims,flank,orbit)
				if _creature_occludes(id,eye,track.pos+Vector3.UP*track.dims.y*0.5):
					continue
				var blocked := 0
				var look: Vector3 = track.pos+Vector3.UP*track.dims.y*0.5
				for box in scenery:
					if box.intersects_segment(eye,look)!=null:
						blocked+=1
				var land := _height(track.pos.x,track.pos.z)>=level
				var score: float = (10000.0 if land else 0.0)+minf(track.speed,5.0)+track.dims.x/track.dims.y-blocked*2000.0
				if density_extreme != 0:
					score = density_extreme*track.visual.density_D*1000000.0+(100000000.0 if land else 0.0)-blocked*10.0
				if score>best:
					best=score
					pick={"id":id,"eye":eye,"scenery_blocks":blocked}
	return pick

func _capture_scenery_bounds() -> Array[AABB]:
	var bounds: Array[AABB] = []
	for node in find_children("*","VisualInstance3D",true,false):
		if not node.is_visible_in_tree() or living_creatures.is_ancestor_of(node):
			continue
		if node is MultiMeshInstance3D and node.multimesh != null:
			var mm: MultiMesh = node.multimesh
			var count := mm.visible_instance_count if mm.visible_instance_count>=0 else mm.instance_count
			for i in count:
				var box: AABB = node.global_transform*mm.get_instance_transform(i)*mm.mesh.get_aabb()
				if box.size.length()<15.0:
					bounds.append(box)
		elif node is MeshInstance3D and node.mesh != null:
			var box: AABB = node.global_transform*node.get_aabb()
			if box.size.length()<15.0:
				bounds.append(box)
	return bounds

func _creature_occludes(chosen: int, eye: Vector3, look: Vector3) -> bool:
	for id in living_creatures.tracks:
		if id == chosen:
			continue
		var other = living_creatures.tracks[id]
		var forward := living_creatures.track_forward(id)
		var basis := Basis(forward, Vector3.UP, Vector3(-forward.z,0,forward.x))
		var inverse := Transform3D(basis,other.pos).affine_inverse()
		var box := AABB(Vector3(-other.dims.x*0.5,0,-other.dims.z*0.5),other.dims).grow(0.08)
		if box.intersects_segment(inverse*eye,inverse*look)!=null:
			return true
	return false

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

func _follow_next_creature() -> void:
	var ids: Array = living_creatures.tracks.keys()
	if ids.is_empty():
		return
	ids.sort()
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
	var eye := _follow_eye(target, forward, dims, follow_side)
	var blend := 1.0 - exp(-delta * 2.5)
	camera.position = camera.position.lerp(eye, blend)
	follow_look = follow_look.lerp(target + Vector3.UP * 0.5 * dims.y, 1.0 - exp(-delta * 6.0))
	camera.look_at(follow_look, Vector3.UP)

func _follow_eye(target: Vector3, forward: Vector3, dims: Vector3, flank: float, orbit: float = 0.0) -> Vector3:
	var side := Vector3(-forward.z,0,forward.x)*signf(flank)
	# At FOV 58, this distance puts the full envelope near 40% of frame height.
	var distance := maxf(dims.y,dims.x)/(0.8*tan(deg_to_rad(camera.fov)*0.5))
	var eye := target+(side*0.86+forward*(0.50 if absf(flank)<1.5 else -0.50)).normalized().rotated(Vector3.UP,orbit)*distance
	eye.y = maxf(target.y+dims.y*0.62,maxf(level,_height(eye.x,eye.z))+0.12)
	return eye

func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventKey and event.pressed and not event.echo and event.keycode == KEY_SPACE:
		controller.set("paused", not bool(controller.get("paused")))
	elif event is InputEventKey and event.pressed and not event.echo and event.keycode == KEY_TAB:
		_follow_next_creature()
	else:
		if event is InputEventKey and event.pressed and event.keycode == KEY_HOME:
			followed_id = -1
		super._unhandled_input(event)
