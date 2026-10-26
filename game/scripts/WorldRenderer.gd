class_name WorldRenderer
extends Node3D

const MAX_VISIBLE_PLANTS := 30000
const MAX_VISIBLE_CREATURES := 12000
const PlantRendererScript := preload("res://scripts/PlantRenderer.gd")
const CreatureRendererScript := preload("res://scripts/CreatureRenderer.gd")
const WorldDressingRendererScript := preload("res://scripts/WorldDressingRenderer.gd")
const BIOME_COLORS: Array[Color] = [Color(0.32,0.38,0.17), Color(0.20,0.30,0.15), Color(0.24,0.34,0.23), Color(0.45,0.44,0.37)]

var plant_renderer: Node3D
var creature_renderer: MultiMeshInstance3D
var dressing_renderer: Node3D
var terrain_instance: MeshInstance3D
var water_instance: MeshInstance3D

var _terrain_signature := ""
var _water_signature := ""
var _terrain_material: Material
var _water_material: Material
var _plant_material: Material
var _creature_material: Material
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
	plant_renderer.setup(_plant_material)
	add_child(plant_renderer)

	creature_renderer = CreatureRendererScript.new()
	creature_renderer.max_visible = MAX_VISIBLE_CREATURES
	creature_renderer.setup(_creature_material)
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
	if water_instance.mesh == null:
		_rebuild_water(water)
	if dressing_renderer != null:
		dressing_renderer.call("build", terrain, water)
	return terrain_instance.mesh != null

func apply_dynamic_buffers(
	plant_buffer: PackedFloat32Array,
	creature_buffer: PackedFloat32Array,
	snapshot_diff: Dictionary
) -> void:
	var full_refresh := bool(snapshot_diff.get("full_refresh", true))
	var plant_changed: bool = full_refresh \
		or snapshot_diff.get("dirty_plant_ranges", PackedInt32Array()).size() > 0 \
		or snapshot_diff.get("spawned_plants", PackedInt64Array()).size() > 0 \
		or snapshot_diff.get("removed_plants", PackedInt64Array()).size() > 0
	var creature_changed: bool = full_refresh \
		or snapshot_diff.get("dirty_creature_ranges", PackedInt32Array()).size() > 0 \
		or snapshot_diff.get("spawned_creatures", PackedInt64Array()).size() > 0 \
		or snapshot_diff.get("removed_creatures", PackedInt64Array()).size() > 0
	plant_renderer.apply_buffer(plant_buffer, plant_changed)
	creature_renderer.apply_buffer(creature_buffer, creature_changed)
	if not focused and creature_buffer.size() >= 16 and not terrainHeights.is_empty():
		var focus := Vector3(creature_buffer[3], creature_buffer[7], creature_buffer[11])
		var bestScore: float = INF
		var mapCenter := Vector2(float(terrainWidth - 1) * terrainCell * 0.5, float(terrainHeight - 1) * terrainCell * 0.5)
		for offset in range(0, creature_buffer.size(), 16):
			var candidate := Vector3(creature_buffer[offset+3], creature_buffer[offset+7], creature_buffer[offset+11])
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
	_terrain_material = make_material("""
shader_type spatial;
varying vec3 worldPoint;
uniform sampler2D grass_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D dirt_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D sand_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D grass_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D dirt_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D grass_roughness : filter_linear_mipmap, repeat_enable;
uniform sampler2D dirt_roughness : filter_linear_mipmap, repeat_enable;
uniform float water_level;
void vertex() {
 worldPoint = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}
float noise(vec2 p) {
 vec2 i = floor(p); vec2 f = fract(p); f = f*f*(3.0-2.0*f);
 vec2 k = vec2(127.1,311.7);
 return mix(mix(fract(sin(dot(i,k))*43758.5453),fract(sin(dot(i+vec2(1,0),k))*43758.5453),f.x),mix(fract(sin(dot(i+vec2(0,1),k))*43758.5453),fract(sin(dot(i+vec2(1,1),k))*43758.5453),f.x),f.y);
}
void fragment() {
 float patch = noise(worldPoint.xz * 0.13);
 float small_patch = noise(worldPoint.xz * 0.47);
 vec2 uv = worldPoint.xz * 0.38;
 // Automatic derivatives select distance-appropriate mips; the extra bias
 // suppresses scanned leaf noise without erasing close ground detail.
 vec3 grass_scan = texture(grass_albedo, uv, 1.2).rgb;
 vec3 grass = mix(vec3(0.10, 0.145, 0.047), grass_scan * vec3(0.72, 0.92, 0.52), 0.55);
 grass *= mix(vec3(0.78, 0.84, 0.72), vec3(1.17, 1.10, 0.90), patch);
 vec3 dirt = texture(dirt_albedo, uv * 0.77, 1.2).rgb * vec3(0.83, 0.88, 0.78);
 vec3 sand = texture(sand_albedo, uv * 0.62, 1.2).rgb;
 vec3 rock = texture(rock_albedo, uv * 0.55, 1.5).rgb;
 float shore = 1.0 - smoothstep(water_level + 0.12, water_level + 1.25, worldPoint.y + (patch - 0.5) * 0.65);
 float bare_patch = smoothstep(0.64, 0.86, small_patch) * 0.28;
 float highland = smoothstep(water_level + 5.0, water_level + 10.0, worldPoint.y);
 vec3 bank = mix(dirt, sand * vec3(0.54, 0.56, 0.43), smoothstep(0.58, 0.85, patch) * 0.36);
 ALBEDO = mix(mix(grass, dirt, bare_patch), bank, shore);
 ALBEDO = mix(ALBEDO, rock, highland * 0.22);
 vec3 ground_normal = mix(texture(grass_normal, uv, 1.7).rgb, texture(dirt_normal, uv * 0.77, 1.7).rgb, shore);
 NORMAL_MAP = mix(vec3(0.5, 0.5, 1.0), ground_normal, 0.32);
 ROUGHNESS = mix(0.96, 0.79, shore);
 SPECULAR = 0.16;
}
""")
	_terrain_material.set_shader_parameter("grass_albedo", load("res://assets/textures/terrain/leafy_grass/albedo.jpg"))
	_terrain_material.set_shader_parameter("dirt_albedo", load("res://assets/textures/terrain/mud_forest/albedo.jpg"))
	_terrain_material.set_shader_parameter("sand_albedo", load("res://assets/textures/terrain/sand_albedo.png"))
	_terrain_material.set_shader_parameter("rock_albedo", load("res://assets/textures/terrain/rock_albedo.png"))
	_terrain_material.set_shader_parameter("grass_normal", load("res://assets/textures/terrain/leafy_grass/normal_gl.jpg"))
	_terrain_material.set_shader_parameter("dirt_normal", load("res://assets/textures/terrain/mud_forest/normal_gl.jpg"))
	_terrain_material.set_shader_parameter("grass_roughness", load("res://assets/textures/terrain/leafy_grass/roughness.jpg"))
	_terrain_material.set_shader_parameter("dirt_roughness", load("res://assets/textures/terrain/mud_forest/roughness.jpg"))
	_water_material = make_material("""
shader_type spatial;
	render_mode cull_disabled;
varying vec3 worldPoint;
uniform sampler2D water_normal;
uniform sampler2D water_caustics;
void vertex() { worldPoint = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz; }
void fragment() {
 float depth = COLOR.a;
 vec2 uv = worldPoint.xz * 0.035;
 vec3 normal_a = texture(water_normal, uv + vec2(TIME * 0.008, TIME * 0.004)).rgb;
 vec3 normal_b = texture(water_normal, uv * 1.7 - vec2(TIME * 0.005, TIME * 0.009)).rgb;
 NORMAL_MAP = mix(normal_a, normal_b, 0.5);
 float caustic = texture(water_caustics, uv * 1.8 + vec2(TIME * 0.01, -TIME * 0.006)).r;
 vec3 shallow = vec3(0.08, 0.30, 0.28);
 vec3 deep = vec3(0.015, 0.075, 0.11);
	 ALBEDO = mix(shallow, deep, smoothstep(0.02, 0.9, depth)) + vec3(caustic * 0.02);
	 ALPHA = 0.58 + depth * 0.18;
	 ROUGHNESS = 0.62; METALLIC = 0.0; SPECULAR = 0.12;
}
""")
	_water_material.set_shader_parameter("water_normal", load("res://assets/textures/water/water_normal.png"))
	_water_material.set_shader_parameter("water_caustics", load("res://assets/textures/water/water_caustics.png"))
	_plant_material = make_material("""
shader_type spatial;
render_mode cull_disabled;
uniform vec3 prop_tint = vec3(0.42, 0.58, 0.20);
uniform int prop_kind = 0;
varying float plantTone;
varying float heightFactor;
void vertex() {
 plantTone = fract(sin(float(INSTANCE_ID)*12.9898)*43758.5453);
 float height = mix(0.88, 1.10, fract(plantTone * 17.0));
 float width = mix(0.90, 1.10, fract(plantTone * 31.0));
 if (prop_kind < 4) {
  VERTEX.y *= height;
  VERTEX.xz *= width;
  VERTEX.x += sin(TIME*1.2 + MODEL_MATRIX[3].x + MODEL_MATRIX[3].z)*0.035*max(VERTEX.y,0.0);
 }
 heightFactor = VERTEX.y;
}
void fragment() {
	float vertical = clamp(heightFactor * 0.35 + 0.5, 0.0, 1.0);
	vec3 base = prop_tint * mix(0.64, 0.98, plantTone);
	if (prop_kind < 4) {
	 base *= mix(0.76, 1.02, vertical);
	} else {
	 base *= mix(0.76, 1.00, vertical);
	}
	ALBEDO = COLOR.rgb * base;
	ROUGHNESS = prop_kind >= 4 ? 0.84 : 0.92;
	SPECULAR = prop_kind >= 4 ? 0.18 : 0.12;
}
""")
	var creature_coat := ShaderMaterial.new()
	creature_coat.shader = load("res://assets/shaders/creature_coat.gdshader")
	_creature_material = creature_coat

func make_material(code: String) -> ShaderMaterial:
	var shader := Shader.new()
	shader.code = code
	var material := ShaderMaterial.new()
	material.shader = shader
	return material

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
	terrain_instance.mesh = mesh
	_terrain_signature = signature
	_frame_camera(camera, width, height, cell_size)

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
