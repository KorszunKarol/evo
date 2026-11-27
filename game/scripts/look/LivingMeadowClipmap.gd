extends Node3D

const BAKE_SIZE := 512
const TILE_METRES := 8.0
const TILE_RADIUS := 7
const RING_SIZE := 2 * TILE_RADIUS + 1
const SITES_PER_TILE := 49
const RANKS := 64
const LANDSCAPE_FIELDS := ["soil_moisture", "compaction_trail", "canopy_shade", "humus"]

var _material := ShaderMaterial.new()
var _tiles: Array[MultiMeshInstance3D] = []
var _tile_coordinates: Array[Vector2i] = []
var _tile_counts := PackedInt32Array()
var _visible_prefixes := PackedInt32Array()
var _camera_tile := Vector2i(2147483647, 2147483647)
var _map_tiles: Vector2i
var _landscape_size := Vector2.ZERO
var _landscape_textures: Array[Texture2D] = []

func build(terrain: WorldRenderer) -> void:
	name = "LivingMeadow"
	var grid := Vector2(terrain.terrainWidth, terrain.terrainHeight)
	var cell := terrain.terrainCell
	_map_tiles = Vector2i(((grid - Vector2.ONE) * cell / TILE_METRES).ceil())
	_material.shader = load("res://assets/shaders/living_meadow.gdshader")
	var heights := Image.create_from_data(int(grid.x), int(grid.y), false, Image.FORMAT_RF,
		terrain.terrainHeights.to_byte_array())
	_material.set_shader_parameter("height_map", ImageTexture.create_from_image(heights))
	_material.set_shader_parameter("grid_size", grid)
	_material.set_shader_parameter("cell_size", cell)
	_material.set_shader_parameter("water_level", terrain.surfaceLevel)

	var vertices := PackedVector3Array()
	var uvs := PackedVector2Array()
	var uv2s := PackedVector2Array()
	var indices := PackedInt32Array()
	for blade_idx in 2:
		var base := blade_idx * 7
		for segment in 3:
			var t := float(segment) / 3.0
			for side in [-1.0, 1.0]:
				vertices.append(Vector3(side * 0.014, t, 0.0))
				uvs.append(Vector2(side, t))
				uv2s.append(Vector2(float(blade_idx), 0.0))
			if segment < 2:
				var i := base + segment * 2
				indices.append_array(PackedInt32Array([i, i + 1, i + 2, i + 2, i + 1, i + 3]))
		vertices.append(Vector3.UP)
		uvs.append(Vector2(0.0, 1.0))
		uv2s.append(Vector2(float(blade_idx), 0.0))
		indices.append_array(PackedInt32Array([base + 4, base + 5, base + 6]))
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_TEX_UV2] = uv2s
	arrays[Mesh.ARRAY_INDEX] = indices
	var ribbon := ArrayMesh.new()
	ribbon.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	ribbon.surface_set_material(0, _material)

	var instances := PackedFloat32Array()
	instances.resize(SITES_PER_TILE * RANKS * 12)
	for i in SITES_PER_TILE * RANKS:
		instances[12 * i] = 1.0
		instances[12 * i + 5] = 1.0
		instances[12 * i + 10] = 1.0
	var low := INF
	var high := -INF
	for height in terrain.terrainHeights:
		low = minf(low, height)
		high = maxf(high, height)
	var bounds := AABB(Vector3(-1.0, low - 0.1, -1.0),
		Vector3(TILE_METRES + 2.0, high - low + 1.3, TILE_METRES + 2.0))
	# The distance between two tile rectangles gives a conservative rank prefix
	# for every camera and root within those tiles. It depends only on tile offset.
	_visible_prefixes.resize(RING_SIZE * RING_SIZE)
	for dz in range(-TILE_RADIUS, TILE_RADIUS + 1):
		for dx in range(-TILE_RADIUS, TILE_RADIUS + 1):
			var gap := Vector2(maxi(absi(dx) - 1, 0), maxi(absi(dz) - 1, 0)) * TILE_METRES
			var r2 := gap.length_squared()
			if r2 < 3136.0:
				var p := 1.0 - 0.55 * smoothstep(144.0, 576.0, r2) \
					- 0.32 * smoothstep(576.0, 1600.0, r2) - 0.13 * smoothstep(1600.0, 3136.0, r2)
				var prefix_index := (dz + TILE_RADIUS) * RING_SIZE + dx + TILE_RADIUS
				_visible_prefixes[prefix_index] = SITES_PER_TILE * ceili(RANKS * p)
	_tile_coordinates.resize(_visible_prefixes.size())
	_tile_coordinates.fill(Vector2i(-1, -1))
	_tile_counts.resize(_visible_prefixes.size())
	for i in _tile_coordinates.size():
		var tile := MultiMeshInstance3D.new()
		tile.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		tile.gi_mode = GeometryInstance3D.GI_MODE_DISABLED
		tile.multimesh = MultiMesh.new()
		tile.multimesh.transform_format = MultiMesh.TRANSFORM_3D
		tile.multimesh.mesh = ribbon
		tile.multimesh.instance_count = SITES_PER_TILE * RANKS
		tile.multimesh.buffer = instances
		tile.multimesh.visible_instance_count = 0
		tile.multimesh.custom_aabb = bounds
		_tiles.append(tile)
		add_child(tile)
	_landscape_textures.resize(LANDSCAPE_FIELDS.size())
	_bake_ground(terrain.terrain_instance, maxf(grid.x, grid.y) * cell)

# Sample the Diorama terrain's unlit albedo at blade roots.
func _bake_ground(terrain: MeshInstance3D, size: float) -> void:
	var viewport := SubViewport.new()
	viewport.own_world_3d = true
	viewport.size = Vector2i(BAKE_SIZE, BAKE_SIZE)
	viewport.render_target_update_mode = SubViewport.UPDATE_ONCE
	add_child(viewport)
	var proxy := MeshInstance3D.new()
	proxy.mesh = terrain.mesh
	var bake_material: ShaderMaterial = terrain.material_override.duplicate()
	bake_material.set_shader_parameter("albedo_bake", true)
	proxy.material_override = bake_material
	viewport.add_child(proxy)
	proxy.global_transform = terrain.global_transform

	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = size
	camera.far = 2000.0
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_DISABLED
	camera.environment = environment
	viewport.add_child(camera)
	camera.position = Vector3(size * 0.5, 800.0, size * 0.5)
	camera.rotation.x = -PI * 0.5
	camera.current = true
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	viewport.queue_free()
	if image == null or image.is_empty():
		return
	var capture_plan := OS.get_environment("EVOL_VIEWER_CAPTURE")
	if not capture_plan.is_empty():
		image.save_png(capture_plan.get_base_dir().path_join("ground_bake.png"))
	_material.set_shader_parameter("ground_albedo", ImageTexture.create_from_image(image))
	_material.set_shader_parameter("ground_rect", Vector4(0.0, 0.0, size, 1.0))

func get_material() -> ShaderMaterial:
	return _material

func set_herb_cover(tex: Texture2D, size: Vector2) -> void:
	_material.set_shader_parameter("herb_cover_active", tex != null and size.x > 0.0 and size.y > 0.0)
	if tex != null:
		_material.set_shader_parameter("herb_cover", tex)
		_material.set_shader_parameter("herb_cover_size", size)

func apply_landscape(terrain: WorldRenderer) -> void:
	var terrain_material := terrain.terrain_instance.material_override as ShaderMaterial
	var size := Vector2.ZERO
	if terrain.landscape_active:
		size = terrain_material.get_shader_parameter("landscape_size")
		for i in LANDSCAPE_FIELDS.size():
			var field: String = LANDSCAPE_FIELDS[i]
			var texture: Texture2D = terrain_material.get_shader_parameter("landscape_" + field)
			if texture == null:
				size = Vector2.ZERO
			elif texture != _landscape_textures[i]:
				_landscape_textures[i] = texture
				_material.set_shader_parameter(field, texture)
	if size != _landscape_size:
		_landscape_size = size
		_material.set_shader_parameter("landscape_size", size)

func follow(camera_position: Vector3) -> void:
	# floori is required for cameras on the ocean side of the origin.
	var camera_tile := Vector2i(floori(camera_position.x / TILE_METRES), floori(camera_position.z / TILE_METRES))
	if camera_tile == _camera_tile:
		return
	_camera_tile = camera_tile
	for z in RING_SIZE:
		var world_z := camera_tile.y - TILE_RADIUS + z
		var slot_row := posmod(world_z, RING_SIZE) * RING_SIZE
		var inside_z := world_z >= 0 and world_z < _map_tiles.y
		for x in RING_SIZE:
			var world_x := camera_tile.x - TILE_RADIUS + x
			var slot := slot_row + posmod(world_x, RING_SIZE)
			var count := 0
			if inside_z and world_x >= 0 and world_x < _map_tiles.x:
				count = _visible_prefixes[z * RING_SIZE + x]
			var tile := _tiles[slot]
			var coordinate := Vector2i(world_x, world_z)
			if count > 0 and _tile_coordinates[slot] != coordinate:
				tile.position = Vector3(world_x * TILE_METRES, 0.0, world_z * TILE_METRES)
				_tile_coordinates[slot] = coordinate
			if _tile_counts[slot] != count:
				tile.multimesh.visible_instance_count = count
				_tile_counts[slot] = count
