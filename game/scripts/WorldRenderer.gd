class_name WorldRenderer
extends Node3D

const MAX_VISIBLE_PLANTS := 30000
const MAX_VISIBLE_CREATURES := 12000
const PlantRendererScript := preload("res://scripts/PlantRenderer.gd")
const CreatureRendererScript := preload("res://scripts/CreatureRenderer.gd")
const WorldDressingRendererScript := preload("res://scripts/WorldDressingRenderer.gd")
const BIOME_COLORS: Array[Color] = [Color(0.32,0.38,0.17), Color(0.20,0.30,0.15), Color(0.24,0.34,0.23), Color(0.45,0.44,0.37)]

var plant_renderer: Node3D
var creature_renderer: CreatureRendererScript
var dressing_renderer: Node3D
var terrain_instance: MeshInstance3D
var water_instance: MeshInstance3D

var _terrain_signature := ""
var _water_signature := ""
var _terrain_material: Material
var _water_material: Material
var viewCamera: Camera3D
var terrainHeights: PackedFloat32Array
var terrainWidth: int
var terrainHeight: int
var terrainCell: float
var focused: bool = false
var surfaceLevel: float
var biomeIds: PackedInt32Array
var biomeWidth: int
var biomeHeight: int
var biomeCell: float = 1.0
var skirtTop: float = 0.0

func set_biomes(biomes: Dictionary) -> void:
	biomeIds = biomes.get("ids", PackedInt32Array())
	biomeWidth = int(biomes.get("width", 0))
	biomeHeight = int(biomes.get("height", 0))
	biomeCell = maxf(0.001, float(biomes.get("cell_size", 1.0)))

func setup() -> void:
	_create_materials()

	terrain_instance = MeshInstance3D.new()
	terrain_instance.name = "TerrainMesh"
	terrain_instance.material_override = _terrain_material
	add_child(terrain_instance)

	water_instance = MeshInstance3D.new()
	water_instance.name = "WaterSurface"
	water_instance.material_override = _water_material
	add_child(water_instance)

	plant_renderer = PlantRendererScript.new()
	plant_renderer.max_visible = MAX_VISIBLE_PLANTS
	plant_renderer.setup()
	add_child(plant_renderer)

	creature_renderer = CreatureRendererScript.new()
	creature_renderer.max_visible = MAX_VISIBLE_CREATURES
	creature_renderer.setup()
	add_child(creature_renderer)
	dressing_renderer = WorldDressingRendererScript.new()
	dressing_renderer.name = "ShorelineDressing"
	add_child(dressing_renderer)


func apply_static_maps(terrain: Dictionary, water: Dictionary, camera: Camera3D) -> bool:
	viewCamera = camera
	surfaceLevel = float(water.get("water_level", 0.0))
	_terrain_material.set_shader_parameter("water_level", surfaceLevel)
	if terrain_instance.mesh == null:
		_rebuild_terrain(terrain, camera)
	_terrain_material.set_shader_parameter("top_rim", skirtTop)
	if water_instance.mesh == null:
		_rebuild_water(water)
	if dressing_renderer != null:
		dressing_renderer.call("build", terrain, water)
	return terrain_instance.mesh != null

func apply_dynamic_buffers(
	plant_state: Dictionary,
	creature_state: Dictionary
) -> void:
	plant_renderer.apply_state(plant_state)
	creature_renderer.apply_motion_state(creature_state)
	var rows: PackedFloat32Array = creature_state["state"]
	var stride := int(creature_state["stride"])
	if not focused and not rows.is_empty() and not terrainHeights.is_empty():
		var focus := Vector3(rows[0], rows[1], rows[2])
		var bestScore: float = INF
		var mapCenter := Vector2(float(terrainWidth - 1) * terrainCell * 0.5, float(terrainHeight - 1) * terrainCell * 0.5)
		for offset in range(0, rows.size(), stride):
			var candidate := Vector3(rows[offset], rows[offset+1], rows[offset+2])
			var ground: float = sample_height(candidate.x, candidate.z)
			var score: float = absf(ground - surfaceLevel - 0.6) * 8.0 + Vector2(candidate.x,candidate.z).distance_to(mapCenter) * 0.12
			if score < bestScore:
				bestScore = score
				focus = candidate
		focus.y = maxf(sample_height(focus.x, focus.z), surfaceLevel)
		# Keep the first shot close enough to read organisms while retaining the
		# shoreline as the composition anchor.
		viewCamera.frame_world(focus, minf(float(terrainWidth) * terrainCell, 46.0))
		focused = true
		print("[WORLD_VISIBLE] terrain=%dx%d cell=%.2f focus=%s" % [terrainWidth, terrainHeight, terrainCell, focus])

func sample_height(x: float, z: float) -> float:
	if terrainHeights.is_empty():
		return surfaceLevel
	var gx := clampf(x / terrainCell, 0.0, float(terrainWidth - 1))
	var gz := clampf(z / terrainCell, 0.0, float(terrainHeight - 1))
	var ix := mini(int(gx), terrainWidth - 2)
	var iz := mini(int(gz), terrainHeight - 2)
	return lerpf(lerpf(terrainHeights[iz * terrainWidth + ix], terrainHeights[iz * terrainWidth + ix + 1], gx - ix), lerpf(terrainHeights[(iz + 1) * terrainWidth + ix], terrainHeights[(iz + 1) * terrainWidth + ix + 1], gx - ix), gz - iz)

func _create_materials() -> void:
	var macro := load("res://assets/look/macro_noise.png")
	_terrain_material = ShaderMaterial.new()
	_terrain_material.shader = preload("res://assets/shaders/look_terrain.gdshader")
	_terrain_material.set_shader_parameter("grass_albedo", load("res://assets/textures/terrain/leafy_grass/albedo.jpg"))
	_terrain_material.set_shader_parameter("dirt_albedo", load("res://assets/textures/terrain/mud_forest/albedo.jpg"))
	_terrain_material.set_shader_parameter("rock_albedo", load("res://assets/textures/terrain/rock_albedo.png"))
	_terrain_material.set_shader_parameter("grass_normal", load("res://assets/textures/terrain/leafy_grass/normal_gl.jpg"))
	_terrain_material.set_shader_parameter("dirt_normal", load("res://assets/textures/terrain/mud_forest/normal_gl.jpg"))
	_terrain_material.set_shader_parameter("macro_noise", macro)
	_water_material = ShaderMaterial.new()
	_water_material.shader = preload("res://assets/shaders/look_water.gdshader")
	_water_material.set_shader_parameter("water_normal", load("res://assets/look/water_normal.png"))
	_water_material.set_shader_parameter("macro_noise", macro)

func _rebuild_terrain(terrain: Dictionary, camera: Camera3D) -> void:
	var width := int(terrain.get("width", 0))
	var height := int(terrain.get("height", 0))
	var cell_size := float(terrain.get("cell_size", 1.0))
	var heights: PackedFloat32Array = terrain.get("heights", PackedFloat32Array())
	terrainHeights = heights
	terrainWidth = width
	terrainHeight = height
	terrainCell = cell_size
	if camera != null:
		camera.set_terrain(heights, width, height, cell_size)
	var signature := "%d:%d:%d" % [width, height, heights.size()]
	if signature == _terrain_signature or width < 2 or height < 2 or heights.size() < width * height:
		return

	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var tangents := PackedFloat32Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	vertices.resize(width * height)
	normals.resize(width * height)
	tangents.resize(width * height * 4)
	colors.resize(width * height)

	for z in range(height):
		for x in range(width):
			var i := z * width + x
			var h := float(heights[i])
			vertices[i] = Vector3(float(x) * cell_size, h, float(z) * cell_size)
			var left: int = maxi(0, x - 1)
			var right: int = mini(width - 1, x + 1)
			var back: int = maxi(0, z - 1)
			var front: int = mini(height - 1, z + 1)
			var dx := Vector3((right-left)*cell_size, heights[z*width+right]-heights[z*width+left],0)
			var dz := Vector3(0, heights[front*width+x]-heights[back*width+x],(front-back)*cell_size)
			normals[i] = dz.cross(dx).normalized()
			# Ground UVs run along world X/Z. Supply a matching tangent frame
			# for the scanned normal maps instead of relying on missing mesh UVs.
			var tangent := (Vector3.RIGHT - normals[i] * normals[i].x).normalized()
			tangents[i * 4] = tangent.x
			tangents[i * 4 + 1] = tangent.y
			tangents[i * 4 + 2] = tangent.z
			tangents[i * 4 + 3] = -1.0
			colors[i] = _terrain_color(h)
			if biomeWidth > 0 and biomeHeight > 0 and biomeIds.size() == biomeWidth * biomeHeight and h > surfaceLevel + 0.35:
				var bx: int = clampi(int(float(x) * cell_size / biomeCell), 0, biomeWidth - 1)
				var bz: int = clampi(int(float(z) * cell_size / biomeCell), 0, biomeHeight - 1)
				colors[i] = colors[i].lerp(BIOME_COLORS[clampi(biomeIds[bz*biomeWidth+bx], 0, BIOME_COLORS.size()-1)], 0.45)

	for z in range(height - 1):
		for x in range(width - 1):
			var i0 := z * width + x
			var i1 := i0 + 1
			var i2 := i0 + width
			var i3 := i2 + 1
			indices.push_back(i0)
			indices.push_back(i1)
			indices.push_back(i2)
			indices.push_back(i1)
			indices.push_back(i3)
			indices.push_back(i2)

	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TANGENT] = tangents
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices

	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, _build_skirt(heights, width, height, cell_size))
	terrain_instance.mesh = mesh
	_terrain_signature = signature
	# The island's cut faces: vegetation shaders clip anything hanging past them.
	var extent := Vector2(float(width - 1), float(height - 1)) * cell_size
	RenderingServer.global_shader_parameter_set(&"look_world_bounds", Vector4(0.0, 0.0, extent.x, extent.y))
	_frame_camera(camera, width, height, cell_size)

## Island underside: the terrain border drops as a strata cliff into a tapered
## rock keel, so the world reads as a floating specimen instead of a cut slab.
## Purely presentational; the keel shape is a fixed function of the edge position.
func _build_skirt(heights: PackedFloat32Array, width: int, height: int, cell_size: float) -> Array:
	var ring: Array[Vector2i] = []
	for x in range(width - 1):
		ring.append(Vector2i(x, 0))
	for z in range(height - 1):
		ring.append(Vector2i(width - 1, z))
	for x in range(width - 1, 0, -1):
		ring.append(Vector2i(x, height - 1))
	for z in range(height - 1, 0, -1):
		ring.append(Vector2i(0, z))
	var low := INF
	var high := -INF
	for h in heights:
		low = minf(low, h)
		high = maxf(high, h)
	skirtTop = low
	var center := Vector2(float(width - 1), float(height - 1)) * cell_size * 0.5
	var span := maxf(float(width - 1), float(height - 1)) * cell_size
	var drops := [0.0, 2.2, 7.0, 16.0, 30.0, 40.0, 45.0]
	var insets := [0.0, 0.02, 0.07, 0.2, 0.42, 0.68, 0.88]
	var rings := drops.size()
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var uv2 := PackedVector2Array()
	var indices := PackedInt32Array()
	var count := ring.size()
	for i in count:
		var cell := ring[i]
		var top := Vector3(float(cell.x) * cell_size, heights[cell.y * width + cell.x], float(cell.y) * cell_size)
		var planar := Vector2(top.x, top.z) - center
		var angle := atan2(planar.y, planar.x)
		var lumps := 0.5 + 0.25 * sin(angle * 5.0 + 1.3) + 0.15 * sin(angle * 11.0 + 0.4) + 0.1 * sin(angle * 23.0 + 2.1)
		for r in rings:
			var inset: float = insets[r] * (0.7 + 0.6 * lumps)
			var p2 := center + planar * (1.0 - inset)
			var y: float = top.y if r == 0 else low - drops[r] * (0.75 + 0.5 * lumps) * span / 64.0
			vertices.append(Vector3(p2.x, y, p2.y))
			uv2.append(Vector2(1.0, 0.0))
	# Normals from the actual ring geometry: the keel tapers inward, so its faces
	# lean outward-and-down and fall into shade instead of catching the sun.
	normals.resize(vertices.size())
	for i in count:
		var prev := ((i - 1 + count) % count) * rings
		var next := ((i + 1) % count) * rings
		for r in rings:
			var along := vertices[next + r] - vertices[prev + r]
			var down := vertices[i * rings + mini(r + 1, rings - 1)] - vertices[i * rings + maxi(r - 1, 0)]
			var n := down.cross(along).normalized()
			var outward := Vector3(vertices[i * rings + r].x - center.x, 0.0, vertices[i * rings + r].z - center.y)
			if n.dot(outward) < 0.0:
				n = -n
			normals[i * rings + r] = n
	for i in count:
		var j := (i + 1) % count
		for r in rings - 1:
			var a := i * rings + r
			var b := j * rings + r
			indices.append_array(PackedInt32Array([a, b, a + 1, b, b + 1, a + 1]))
	# Close the keel tip.
	var tip := vertices.size()
	vertices.append(Vector3(center.x, low - drops[rings - 1] * 1.12 * span / 64.0, center.y))
	normals.append(Vector3.DOWN)
	uv2.append(Vector2(1.0, 0.0))
	for i in count:
		var j := (i + 1) % count
		indices.append_array(PackedInt32Array([i * rings + rings - 1, j * rings + rings - 1, tip]))
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TEX_UV2] = uv2
	arrays[Mesh.ARRAY_INDEX] = indices
	return arrays

func _rebuild_water(water: Dictionary) -> void:
	var width := int(water.get("width", 0))
	var height := int(water.get("height", 0))
	var cell_size := float(water.get("cell_size", 1.0))
	var water_level := float(water.get("water_level", 0.0))
	var depths: PackedFloat32Array = water.get("depths", PackedFloat32Array())
	var signature := "%d:%d:%d:%.3f" % [width, height, depths.size(), water_level]
	if signature == _water_signature or width < 2 or height < 2 or depths.size() != width * height:
		return

	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()

	for z in range(height - 1):
		for x in range(width - 1):
			var i0 := z * width + x
			var i1 := i0 + 1
			var i2 := i0 + width
			var i3 := i2 + 1
			if maxf(maxf(depths[i0], depths[i1]), maxf(depths[i2], depths[i3])) <= 0.001:
				continue
			var p0 := Vector3(x * cell_size, sample_height(x * cell_size, z * cell_size), z * cell_size)
			var p1 := Vector3((x + 1) * cell_size, sample_height((x + 1) * cell_size, z * cell_size), z * cell_size)
			var p2 := Vector3(x * cell_size, sample_height(x * cell_size, (z + 1) * cell_size), (z + 1) * cell_size)
			var p3 := Vector3((x + 1) * cell_size, sample_height((x + 1) * cell_size, (z + 1) * cell_size), (z + 1) * cell_size)
			_append_water_triangle([p0, p1, p2], water_level, vertices, normals, colors, indices)
			_append_water_triangle([p1, p3, p2], water_level, vertices, normals, colors, indices)

	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices

	var mesh := ArrayMesh.new()
	if not indices.is_empty():
		mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	water_instance.mesh = mesh
	_water_signature = signature

func _append_water_triangle(points: Array[Vector3], level: float, vertices: PackedVector3Array, normals: PackedVector3Array, colors: PackedColorArray, indices: PackedInt32Array) -> void:
	# Clip the visual water polygon against the immutable terrain triangle. This
	# preserves the terrain shoreline instead of exposing whole grid squares.
	var polygon: Array[Vector3] = []
	var previous := points[-1]
	for point in points:
		var previous_wet := previous.y < level
		var current_wet := point.y < level
		if previous_wet != current_wet:
			polygon.append(previous.lerp(point, (level - previous.y) / (point.y - previous.y)))
		if current_wet:
			polygon.append(point)
		previous = point
	if polygon.size() < 3:
		return
	var start := vertices.size()
	for point in polygon:
		vertices.append(Vector3(point.x, level + 0.015, point.z))
		normals.append(Vector3.UP)
		colors.append(Color(1, 1, 1, clampf((level - point.y) / 3.0, 0.0, 1.0)))
	for i in range(1, polygon.size() - 1):
		indices.append_array(PackedInt32Array([start, start + i, start + i + 1]))

func _frame_camera(camera: Camera3D, width: int, height: int, cell_size: float) -> void:
	if camera == null:
		return
	var world_w := float(width) * cell_size
	var world_h := float(height) * cell_size
	var center := Vector3(world_w * 0.5, 0.0, world_h * 0.5)
	var span: float = maxf(world_w, world_h)
	# Keep the whole ecosystem in view while retaining enough elevation to read
	# terrain relief and creature motion. The previous framing put shallow worlds
	# inside the fog band and made the viewer appear empty blue.
	camera.fov = 52.0
	camera.near = 0.05
	camera.far = maxf(500.0, span * 4.0)
	camera.global_position = center + Vector3(0.0, maxf(18.0, span * 0.42), maxf(24.0, span * 0.58))
	camera.look_at(center, Vector3.UP)

func _terrain_color(height: float) -> Color:
	if height < surfaceLevel - 0.2:
		return Color(0.035, 0.13, 0.16, 1.0)
	if height < surfaceLevel + 0.35:
		return Color(0.38, 0.34, 0.22, 1.0)
	if height < surfaceLevel + 4.5:
		return Color(0.32, 0.38, 0.17, 1.0)
	if height < surfaceLevel + 10.0:
		return Color(0.39, 0.38, 0.24, 1.0)
	return Color(0.46, 0.44, 0.35, 1.0)
