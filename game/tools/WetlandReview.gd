extends SceneTree

const DressingRenderer := preload("res://scripts/WorldDressingRenderer.gd")

func _initialize() -> void:
	call_deferred("_review")

func _review() -> void:
	root.size = Vector2i(1600, 900)
	var world := Node3D.new()
	root.add_child(world)
	var environment := WorldEnvironment.new()
	environment.environment = Environment.new()
	environment.environment.background_mode = Environment.BG_COLOR
	environment.environment.background_color = Color(0.30, 0.35, 0.36)
	environment.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.environment.ambient_light_color = Color(0.73, 0.78, 0.83)
	environment.environment.ambient_light_energy = 0.55
	world.add_child(environment)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-48, -25, 0)
	sun.light_energy = 0.9
	sun.shadow_enabled = true
	world.add_child(sun)
	var floor := MeshInstance3D.new()
	floor.mesh = PlaneMesh.new()
	floor.mesh.size = Vector2(200, 200)
	var floor_material := StandardMaterial3D.new()
	floor_material.albedo_color = Color(0.27, 0.29, 0.25)
	floor_material.roughness = 1.0
	floor.material_override = floor_material
	world.add_child(floor)
	var names := ["grass_b", "fern_b", "reeds_a", "bush_a", "rock_a", "fallen_log_a", "tree_a"]
	var points := [Vector3(-4, 0, 0), Vector3(-2, 0, 0), Vector3(0, 0, 0), Vector3(2.1, 0, 0), Vector3(3.9, 0, 0), Vector3(0, 0, 2), Vector3(-3, 0, -4)]
	var bounds := AABB()
	var focus_asset := OS.get_environment("EVOL_ASSET_REVIEW_ASSET")
	if not focus_asset.is_empty():
		names = [focus_asset]
		points = [Vector3.ZERO]
	for i in names.size():
		var asset := load("res://assets/wetland/%s.glb" % names[i]) as PackedScene
		var instance := asset.instantiate()
		DressingRenderer.apply_foliage_materials(instance)
		world.add_child(instance)
		instance.position = points[i]
		if not focus_asset.is_empty():
			bounds = _mesh_bounds(instance)
	var camera := Camera3D.new()
	world.add_child(camera)
	camera.position = Vector3(5.5, 4, 10)
	camera.look_at(Vector3(0, 0.65, 0.5))
	camera.fov = 52
	if not focus_asset.is_empty():
		var center := bounds.get_center()
		var extent := maxf(bounds.size.x, maxf(bounds.size.y, bounds.size.z))
		var distance_text := OS.get_environment("EVOL_ASSET_REVIEW_DISTANCE")
		var distance := extent * 1.9 if distance_text.is_empty() else maxf(1.0, distance_text.to_float())
		camera.position = center + Vector3(0.8, 0.35, 1.4).normalized() * distance
		camera.look_at(center)
	camera.current = true
	await create_timer(3).timeout
	await RenderingServer.frame_post_draw
	var path := OS.get_environment("EVOL_ASSET_REVIEW_SCREENSHOT")
	if path.is_empty():
		path = "/tmp/evolution-asset-review.png"
	root.get_texture().get_image().save_png(path)
	print("[ASSET_REVIEW] ", path)
	var orbit_folder := OS.get_environment("EVOL_ASSET_REVIEW_ORBIT_CAPTURE")
	if not orbit_folder.is_empty():
		DirAccess.make_dir_recursive_absolute(orbit_folder)
		var offset := camera.position - bounds.get_center()
		for frame in range(16):
			camera.position = bounds.get_center() + offset.rotated(Vector3.UP, float(frame) * 0.01)
			camera.look_at(bounds.get_center())
			await process_frame
			await RenderingServer.frame_post_draw
			root.get_texture().get_image().save_png(orbit_folder.path_join("orbit_%02d.png" % frame))
	quit()

func _mesh_bounds(node: Node3D) -> AABB:
	var result := AABB()
	var initialized := false
	for child in node.get_children():
		if child is Node3D:
			var child_bounds := _mesh_bounds(child)
			if child_bounds.size != Vector3.ZERO:
				result = result.merge(child_bounds) if initialized else child_bounds
				initialized = true
	if node is MeshInstance3D and node.mesh != null:
		var own: AABB = node.global_transform * node.mesh.get_aabb()
		result = result.merge(own) if initialized else own
	return result
