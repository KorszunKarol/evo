extends Node3D
## Paused art study. All terrain/water values come from a simulation snapshot.
## Scenic props are composition only; they never implement ecological state.

const FOREST := "res://assets/forest/"
var heights: PackedFloat32Array
var width := 64
var level := 0.0
var camera: Camera3D
var rng := RandomNumberGenerator.new()
var elapsed := 0.0
var captured := false
var frame_times := PackedFloat32Array()

func _ready() -> void:
	get_viewport().use_taa = RenderingServer.get_current_rendering_method() == "forward_plus"
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	RenderingServer.viewport_set_measure_render_time(get_viewport().get_viewport_rid(), true)
	rng.seed = 20261001
	var snapshot: Dictionary = _load_world_maps()
	heights = PackedFloat32Array(snapshot.terrain.heights)
	width = int(snapshot.terrain.width)
	level = float(snapshot.water.water_level)
	_build_lighting()
	_build_ground()
	_build_water()
	_build_collection()
	camera = Camera3D.new()
	camera.fov = 58.0
	camera.far = 160.0
	add_child(camera)
	camera.position = Vector3(25.0, level + 2.4, 49.0)
	camera.look_at(Vector3(27.0, level + 0.7, 37.0))
	camera.current = true
	var layer := CanvasLayer.new()
	add_child(layer)
	var label := Label.new()
	label.text = "SHORELINE • paused environment study\nWASD move   Q/E height   Right drag look   Wheel zoom   Home reset"
	label.position = Vector2(24, 20)
	label.add_theme_color_override("font_color", Color(0.92, 0.94, 0.88))
	label.add_theme_color_override("font_shadow_color", Color.BLACK)
	label.add_theme_constant_override("shadow_offset_x", 1)
	label.add_theme_constant_override("shadow_offset_y", 1)
	layer.add_child(label)

func _load_world_maps() -> Dictionary:
	return JSON.parse_string(FileAccess.get_file_as_string("res://assets/shoreline/terrain_snapshot.json"))

func _height(x: float, z: float) -> float:
	var gx := clampf(x, 0, width - 1.001)
	var gz := clampf(z, 0, width - 1.001)
	var ix := int(gx)
	var iz := int(gz)
	return lerpf(lerpf(float(heights[iz * width + ix]), float(heights[iz * width + ix + 1]), gx - ix), lerpf(float(heights[(iz + 1) * width + ix]), float(heights[(iz + 1) * width + ix + 1]), gx - ix), gz - iz)

func _build_lighting() -> void:
	var sky_material := ProceduralSkyMaterial.new()
	sky_material.sky_top_color = Color(0.25, 0.38, 0.49)
	sky_material.sky_horizon_color = Color(0.65, 0.72, 0.72)
	sky_material.ground_bottom_color = Color(0.12, 0.14, 0.12)
	sky_material.ground_horizon_color = Color(0.65, 0.72, 0.72)
	var sky := Sky.new()
	sky.sky_material = sky_material
	var env := Environment.new()
	env.background_mode = Environment.BG_SKY
	env.sky = sky
	env.ambient_light_source = Environment.AMBIENT_SOURCE_SKY
	env.ambient_light_energy = 0.65
	env.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	env.ssao_enabled = RenderingServer.get_current_rendering_method() == "forward_plus"
	env.ssao_radius = 0.65
	env.ssao_intensity = 1.5
	env.ssr_enabled = RenderingServer.get_current_rendering_method() == "forward_plus"
	env.fog_enabled = true
	env.fog_light_color = Color(0.64, 0.72, 0.72)
	env.fog_density = 0.004
	var world_env := WorldEnvironment.new()
	world_env.environment = env
	add_child(world_env)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-32, -48, 0)
	sun.light_color = Color(1.0, 0.98, 0.93)
	sun.light_energy = 1.1
	sun.shadow_enabled = true
	sun.directional_shadow_max_distance = 28.0
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_ORTHOGONAL
	sun.shadow_bias = 0.03
	add_child(sun)

func _build_ground() -> void:
	var st := SurfaceTool.new()
	st.begin(Mesh.PRIMITIVE_TRIANGLES)
	for z in range(width - 1):
		for x in range(width - 1):
			for corner in [Vector2(0,0), Vector2(1,0), Vector2(0,1), Vector2(1,0), Vector2(1,1), Vector2(0,1)]:
				var p: Vector2 = Vector2(x, z) + corner
				st.set_uv(p * 0.4)
				st.add_vertex(Vector3(p.x, _height(p.x, p.y), p.y))
	st.generate_normals()
	st.generate_tangents()
	st.index()
	var ground := MeshInstance3D.new()
	ground.mesh = st.commit()
	var material := ShaderMaterial.new()
	material.shader = load("res://assets/shaders/shoreline_ground.gdshader")
	material.set_shader_parameter("litter_albedo", load(FOREST + "textures/forest_ground_04_diff.png"))
	material.set_shader_parameter("litter_normal", load(FOREST + "textures/forest_ground_04_nor_gl.png"))
	material.set_shader_parameter("moss_albedo", load("res://assets/textures/terrain/leafy_grass/albedo.jpg"))
	material.set_shader_parameter("water_level", level)
	var noise := FastNoiseLite.new()
	noise.seed = 41
	noise.frequency = 0.012
	var patches := NoiseTexture2D.new()
	patches.noise = noise
	patches.seamless = true
	material.set_shader_parameter("patch_noise", patches)
	ground.material_override = material
	add_child(ground)

func _build_water() -> void:
	var water := MeshInstance3D.new()
	var mesh := PlaneMesh.new()
	mesh.size = Vector2(63,63)
	mesh.subdivide_width = 96
	mesh.subdivide_depth = 96
	water.mesh = mesh
	water.layers = 2
	water.position = Vector3(31.5, level + 0.015, 31.5)
	var material := ShaderMaterial.new()
	material.shader = load("res://assets/shaders/shoreline_water.gdshader")
	water.material_override = material
	add_child(water)
	var reflection := ReflectionProbe.new()
	reflection.position = Vector3(29, level + 0.6, 36)
	reflection.size = Vector3(75, 35, 80)
	reflection.max_distance = 90.0
	reflection.cull_mask = 1
	reflection.mesh_lod_threshold = 2.0
	add_child(reflection)

func _configure_materials(node: Node) -> void:
	if node is MeshInstance3D:
		node.lod_bias = 1.5
		for i in node.mesh.get_surface_count():
			var mat := node.mesh.surface_get_material(i) as StandardMaterial3D
			if mat and mat.transparency == BaseMaterial3D.TRANSPARENCY_ALPHA_SCISSOR:
				mat.alpha_antialiasing_mode = BaseMaterial3D.ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE
				mat.alpha_scissor_threshold = 0.4
				mat.cull_mode = BaseMaterial3D.CULL_DISABLED
				mat.diffuse_mode = BaseMaterial3D.DIFFUSE_BURLEY
				if "grass" in mat.resource_name or "fern" in mat.resource_name:
					var wind := ShaderMaterial.new()
					wind.shader = load("res://assets/shaders/shoreline_foliage.gdshader")
					wind.set_shader_parameter("albedo_texture", mat.albedo_texture)
					wind.set_shader_parameter("normal_texture", mat.normal_texture)
					wind.set_shader_parameter("wind_strength", 0.05 if "grass" in mat.resource_name else 0.025)
					node.mesh.surface_set_material(i, wind)
	for child in node.get_children():
		_configure_materials(child)

func _place(name: String, x: float, z: float, size: float, yaw: float) -> void:
	if name in ["pine_01", "silver_fir_01"] and z < 37.0:
		_place_distant_tree(name, x, z, size, yaw)
		return
	var scene := load(FOREST + name + ".glb") as PackedScene
	if scene == null:
		return
	var instance := scene.instantiate() as Node3D
	_configure_materials(instance)
	add_child(instance)
	instance.position = Vector3(x, _height(x,z) - (0.20 * size if name in ["pine_01", "silver_fir_01"] else 0.025), z)
	instance.scale = Vector3.ONE * size
	instance.rotation.y = yaw
	if name in ["pine_01", "silver_fir_01"] and z < 30:
		_set_shadow_casting(instance, false)

func _place_distant_tree(name: String, x: float, z: float, size: float, yaw: float) -> void:
	var dimensions: Array = JSON.parse_string(FileAccess.get_file_as_string(FOREST + "impostors/impostors.json"))
	var spec: Dictionary = dimensions[0] if name == "silver_fir_01" else dimensions[1]
	var height := float(spec.height) * size
	var quad := QuadMesh.new()
	quad.size = Vector2(float(spec.width) * size, height)
	var material := StandardMaterial3D.new()
	material.albedo_texture = load(FOREST + "impostors/%s_%d.png" % [name, posmod(int(yaw / TAU * 4.0), 4)])
	material.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA_SCISSOR
	material.alpha_scissor_threshold = 0.25
	material.alpha_antialiasing_mode = BaseMaterial3D.ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE
	material.billboard_mode = BaseMaterial3D.BILLBOARD_FIXED_Y
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.cull_mode = BaseMaterial3D.CULL_DISABLED
	quad.material = material
	var tree := MeshInstance3D.new()
	tree.mesh = quad
	tree.position = Vector3(x, _height(x,z) + height * 0.5 - height * 0.04, z)
	tree.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(tree)

func _set_shadow_casting(node: Node, enabled: bool) -> void:
	if node is GeometryInstance3D:
		node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_ON if enabled else GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	for child in node.get_children():
		_set_shadow_casting(child, enabled)

func _scatter(name: String, count: int, minimum: float, maximum: float, x_range: Vector2, z_range: Vector2) -> void:
	var scene := load(FOREST + name + ".glb") as PackedScene
	if scene == null:
		return
	var root := scene.instantiate()
	_configure_materials(root)
	var meshes: Array[MeshInstance3D] = []
	_find_meshes(root, meshes)
	var transforms: Array[Transform3D] = []
	for i in count:
		var x := rng.randf_range(x_range.x, x_range.y)
		var z := rng.randf_range(z_range.x, z_range.y)
		var h := _height(x,z)
		if h < level + 0.03 or h > level + 5.5:
			continue
		# Spatial clustering is an art distribution, never a plant population.
		if sin(x * 1.4 + cos(z * 0.8) + float(name.hash() % 7)) + cos(z * 1.1) < -1.3:
			continue
		var scale_value := rng.randf_range(minimum, maximum)
		var basis := Basis(Vector3.UP, rng.randf() * TAU).scaled(Vector3.ONE * scale_value)
		transforms.append(Transform3D(basis, Vector3(x,h - 0.012,z)))
	# Small spatial batches let Godot cull and select LOD per patch. A single
	# field-sized MultiMesh keeps distant blades at near-camera detail.
	var patches := {}
	for transform in transforms:
		var key := Vector2i(floori(transform.origin.x / 5.0), floori(transform.origin.z / 5.0))
		if not patches.has(key):
			patches[key] = []
		patches[key].append(transform)
	for source in meshes:
		for patch in patches.values():
			var batch := MultiMesh.new()
			batch.transform_format = MultiMesh.TRANSFORM_3D
			batch.mesh = source.mesh
			batch.instance_count = patch.size()
			for i in patch.size():
				batch.set_instance_transform(i, patch[i] * source.transform)
			var instance := MultiMeshInstance3D.new()
			instance.multimesh = batch
			if name.begins_with("grass") or name.begins_with("fern"):
				instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
				instance.lod_bias = 1.5
			add_child(instance)
	root.free()

func _find_meshes(node: Node, meshes: Array[MeshInstance3D]) -> void:
	if node is MeshInstance3D:
		meshes.append(node)
	for child in node.get_children():
		_find_meshes(child, meshes)

func _build_collection() -> void:
	# Deliberate tree framing leaves a view into the pond; varied understory
	# and scanned rocks break up the water/ground seam.
	for point in [Vector3(18,0,40), Vector3(34,0,41), Vector3(16,0,33), Vector3(39,0,32), Vector3(13,0,26), Vector3(44,0,25), Vector3(43,0,39)]:
		_place("silver_fir_01", point.x, point.z, rng.randf_range(0.65,0.95), rng.randf()*TAU)
	for point in [Vector3(13,0,41),Vector3(40,0,46),Vector3(14,0,28),Vector3(43,0,28)]:
		_place("pine_01", point.x, point.z, 0.8, rng.randf()*TAU)
	for i in 28:
		var x := rng.randf_range(9, 17) if i % 2 == 0 else rng.randf_range(42, 51)
		var z := rng.randf_range(5, 34)
		_place("silver_fir_01" if i % 3 else "pine_01", x, z, rng.randf_range(0.45,0.85), rng.randf()*TAU)
	_place("dead_tree_lod1", 24, 44, 1.5, -0.6)
	_scatter("shoreline_shrub", 45, 0.45, 0.85, Vector2(16,43), Vector2(35,52))
	_scatter("pine_sapling_small_a", 20, 0.9, 1.8, Vector2(14,43), Vector2(28,50))
	_scatter("fir_sapling_small_01", 20, 0.8, 1.7, Vector2(14,43), Vector2(28,50))
	_scatter("rock_moss_set_01_a_lod0", 170, 1.0, 3.4, Vector2(17,39), Vector2(33,51))
	_scatter("rock_moss_set_01_c_lod0", 120, 0.8, 2.8, Vector2(17,39), Vector2(33,51))
	_scatter("fern_02_b_lod0", 1000, 1.1, 2.5, Vector2(14,43), Vector2(29,53))
	_scatter("fern_02_c_lod0", 800, 0.9, 2.1, Vector2(14,43), Vector2(29,53))
	_scatter("grass_medium_01_mid_a_lod0", 5000, 1.4, 2.7, Vector2(13,44), Vector2(27,55))
	_scatter("grass_medium_01_mid_b_lod0", 3500, 1.1, 2.2, Vector2(13,44), Vector2(27,55))

func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventMouseMotion and Input.is_mouse_button_pressed(MOUSE_BUTTON_RIGHT):
		camera.rotation.y -= event.relative.x * 0.003
		camera.rotation.x = clampf(camera.rotation.x - event.relative.y * 0.003, -1.4, 1.4)
	if event is InputEventMouseButton and event.pressed:
		if event.button_index == MOUSE_BUTTON_WHEEL_UP:
			camera.position -= camera.basis.z * 0.8
		if event.button_index == MOUSE_BUTTON_WHEEL_DOWN:
			camera.position += camera.basis.z * 0.8
	if event is InputEventKey and event.pressed and event.keycode == KEY_HOME:
		camera.position = Vector3(25, level + 2.4,49)
		camera.look_at(Vector3(27,level + 0.7,37))

func _process(delta: float) -> void:
	if camera == null:
		return
	var direction := Vector3(float(Input.is_key_pressed(KEY_D)) - float(Input.is_key_pressed(KEY_A)), float(Input.is_key_pressed(KEY_E)) - float(Input.is_key_pressed(KEY_Q)), float(Input.is_key_pressed(KEY_S)) - float(Input.is_key_pressed(KEY_W)))
	camera.position += camera.basis * direction * delta * (8.0 if Input.is_key_pressed(KEY_SHIFT) else 3.0)
	elapsed += delta
	if elapsed > 6.0:
		frame_times.append(delta * 1000.0)
	if not captured and _capture_due():
		captured = true
		_capture()

func _capture_due() -> bool:
	return elapsed > 12.0

func _capture() -> void:
	await RenderingServer.frame_post_draw
	var path := OS.get_environment("EVOL_SHORELINE_CAPTURE")
	if not path.is_empty():
		if not path.get_base_dir().is_empty():
			DirAccess.make_dir_recursive_absolute(path.get_base_dir())
		var error := get_viewport().get_texture().get_image().save_png(path)
		if error != OK:
			push_error("Shoreline capture failed: %s (error %d)" % [path, error])
	print("[SHORELINE_RENDER] cpu_ms=", RenderingServer.viewport_get_measured_render_time_cpu(get_viewport().get_viewport_rid()), " gpu_ms=", RenderingServer.viewport_get_measured_render_time_gpu(get_viewport().get_viewport_rid()), " triangles=", Performance.get_monitor(Performance.RENDER_TOTAL_PRIMITIVES_IN_FRAME))
	frame_times.sort()
	if not frame_times.is_empty():
		print("[SHORELINE] renderer=", RenderingServer.get_video_adapter_name(), " p50_ms=", frame_times[int(frame_times.size()*0.5)], " p95_ms=", frame_times[int(frame_times.size()*0.95)])

