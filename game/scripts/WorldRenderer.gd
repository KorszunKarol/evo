class_name WorldRenderer
extends Node3D

const MAX_VISIBLE_PLANTS := 30000
const MAX_VISIBLE_CREATURES := 12000
const PlantRendererScript := preload("res://scripts/PlantRenderer.gd")
const CreatureRendererScript := preload("res://scripts/CreatureRenderer.gd")
const BIOME_COLORS: Array[Color] = [Color(0.32,0.38,0.17), Color(0.20,0.30,0.15), Color(0.24,0.34,0.23), Color(0.45,0.44,0.37)]

var plant_renderer: MultiMeshInstance3D
var creature_renderer: MultiMeshInstance3D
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

func apply_static_maps(terrain: Dictionary, water: Dictionary, camera: Camera3D) -> bool:
	viewCamera = camera
	surfaceLevel = float(water.get("water_level", 0.0))
	if terrain_instance.mesh == null:
		_rebuild_terrain(terrain, camera)
	if water_instance.mesh == null:
		_rebuild_water(water)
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
		viewCamera.frame_world(focus, float(terrainWidth) * terrainCell)
		focused = true
		print("[WORLD_VISIBLE] terrain=%dx%d cell=%.2f focus=%s" % [terrainWidth, terrainHeight, terrainCell, focus])

func sample_height(x: float, z: float) -> float:
	var ix: int = clampi(int(x / terrainCell), 0, terrainWidth - 1)
	var iz: int = clampi(int(z / terrainCell), 0, terrainHeight - 1)
	return terrainHeights[iz * terrainWidth + ix]

func _create_materials() -> void:
	_terrain_material = make_material("""
shader_type spatial;
varying vec3 worldPoint;
void vertex() { worldPoint = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz; }
float noise(vec2 p) {
 vec2 i = floor(p); vec2 f = fract(p); f = f*f*(3.0-2.0*f);
 vec2 k = vec2(127.1,311.7);
 return mix(mix(fract(sin(dot(i,k))*43758.5453),fract(sin(dot(i+vec2(1,0),k))*43758.5453),f.x),mix(fract(sin(dot(i+vec2(0,1),k))*43758.5453),fract(sin(dot(i+vec2(1,1),k))*43758.5453),f.x),f.y);
}
void fragment() {
 float patch = noise(worldPoint.xz * 0.35);
 float grit = noise(worldPoint.xz * 18.0);
 float slope = 1.0 - NORMAL.y;
 vec3 base = COLOR.rgb * (0.78 + 0.30 * patch + 0.18 * grit);
 vec3 rock = vec3(0.34, 0.32, 0.27) * (0.82 + 0.18 * patch);
 float wet_band = 1.0 - COLOR.a;
 ALBEDO = mix(base, rock, smoothstep(0.38, 0.82, slope) * 0.55);
 ALBEDO = mix(ALBEDO, ALBEDO * vec3(0.58, 0.72, 0.68), wet_band * 0.45);
 ROUGHNESS = mix(0.94, 0.72, smoothstep(0.0, 0.25, slope));
}
""")
	_water_material = make_material("""
shader_type spatial;
render_mode cull_disabled;
varying vec3 worldPoint;
void vertex() { worldPoint = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz; }
void fragment() {
 float depth = COLOR.a;
 float ripple = sin(worldPoint.x * 3.0 + TIME * 1.1) * cos(worldPoint.z * 2.1 - TIME * 0.8);
 float depth_mix = smoothstep(0.0, 1.0, depth);
 float shore = 1.0 - smoothstep(0.05, 0.24, depth);
 ALBEDO = mix(vec3(0.21,0.32,0.25),vec3(0.025,0.13,0.16),depth_mix);
 ALBEDO = mix(ALBEDO, vec3(0.52, 0.66, 0.58), shore * 0.24);
 ALBEDO += vec3(ripple * 0.025);
 float fresnel = pow(1.0 - max(dot(normalize(VIEW), NORMAL), 0.0), 3.0);
 ALBEDO += vec3(0.08, 0.14, 0.16) * fresnel;
 ROUGHNESS = 0.19; METALLIC = 0.25; SPECULAR = 0.8;
}
""")
	_plant_material = make_material("""
shader_type spatial;
render_mode cull_disabled;
varying float plantTone;
void vertex() {
 plantTone = fract(sin(float(INSTANCE_ID)*12.9898)*43758.5453);
 float stiffness = mix(0.55, 1.35, plantTone);
 float gust = sin(TIME*0.72 + MODEL_MATRIX[3].x*0.17 + MODEL_MATRIX[3].z*0.11 + plantTone*6.2831);
 VERTEX.x += gust*0.075*stiffness*max(VERTEX.y,0.0);
 VERTEX.z += cos(TIME*0.58 + MODEL_MATRIX[3].z*0.13 + plantTone*4.0)*0.035*stiffness*max(VERTEX.y,0.0);
}
void fragment() {
 ALBEDO = COLOR.rgb * mix(vec3(0.46,0.57,0.26),vec3(0.70,0.72,0.40),plantTone);
 ROUGHNESS = 0.88;
}
""")
	_creature_material = make_material("""
shader_type spatial;
varying vec3 bodyPoint;
void vertex() {
 bodyPoint = VERTEX;
 float phase = fract(sin(float(INSTANCE_ID)*91.17)*43758.5453) * 6.2831;
 float gait = sin(TIME*5.0 + phase + MODEL_MATRIX[3].x*0.2);
 float breathing = sin(TIME*2.1 + phase) * 0.018;
 VERTEX.y += breathing * clamp(VERTEX.y + 0.4, 0.0, 1.0);
 VERTEX.z += gait * 0.025 * clamp(abs(VERTEX.y), 0.0, 1.0);
}
void fragment() {
 float stripe = smoothstep(0.45,0.7,sin(bodyPoint.x*13.0+bodyPoint.z*4.0)*0.5+0.5);
 ALBEDO = mix(COLOR.rgb,vec3(0.24,0.19,0.12),0.48) * mix(0.65,1.0,stripe);
 ROUGHNESS = 0.78;
}
""")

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
	var signature := "%d:%d:%d" % [width, height, heights.size()]
	if signature == _terrain_signature or width < 2 or height < 2 or heights.size() < width * height:
		return

	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	vertices.resize(width * height)
	normals.resize(width * height)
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
	vertices.resize(width * height)
	normals.resize(width * height)
	colors.resize(width * height)

	for z in range(height):
		for x in range(width):
			var i := z * width + x
			vertices[i] = Vector3(float(x) * cell_size, water_level + 0.02, float(z) * cell_size)
			normals[i] = Vector3.UP
			var depth := 0.0
			if depths.size() > i:
				depth = clampf(float(depths[i]) / 3.0, 0.0, 1.0)
			colors[i] = Color(1.0, 1.0, 1.0, depth)

	for z in range(height - 1):
		for x in range(width - 1):
			var i0 := z * width + x
			var i1 := i0 + 1
			var i2 := i0 + width
			var i3 := i2 + 1
			# Only generate water in wet cells; winding faces the camera above.
			if maxf(maxf(depths[i0], depths[i1]), maxf(depths[i2], depths[i3])) <= 0.001:
				continue
			indices.append_array(PackedInt32Array([i0, i1, i2, i1, i3, i2]))

	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices

	var mesh := ArrayMesh.new()
	if not indices.is_empty():
		mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	water_instance.mesh = mesh
	_water_signature = signature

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
		return Color(0.035, 0.13, 0.16, 0.35)
	if height < surfaceLevel + 0.35:
		return Color(0.38, 0.34, 0.22, 0.28)
	if height < surfaceLevel + 4.5:
		return Color(0.32, 0.38, 0.17, 1.0)
	if height < surfaceLevel + 10.0:
		return Color(0.39, 0.38, 0.24, 1.0)
	return Color(0.46, 0.44, 0.35, 1.0)
