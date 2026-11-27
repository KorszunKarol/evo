class_name WorldRenderer
extends Node3D

const MAX_VISIBLE_PLANTS := 30000
const MAX_VISIBLE_CREATURES := 12000
const DIORAMA_POND_SHADER := preload("res://assets/shaders/diorama_pond.gdshader")
const PlantRendererScript := preload("res://scripts/PlantRenderer.gd")
const CreatureRendererScript := preload("res://scripts/CreatureRenderer.gd")
const WorldDressingRendererScript := preload("res://scripts/WorldDressingRenderer.gd")
const AmbientDressingScript := preload("res://scripts/look/AmbientDressing.gd")
const ScentOverlayScript := preload("res://scripts/ScentOverlay.gd")
## Splat weights per sim BiomeId (Plains, Forest, Wetland, Alpine); see look_terrain.gdshader.
const BIOME_WEIGHTS: Array[Color] = [Color(0, 0, 0, 1), Color(1, 0, 0, 1), Color(0, 1, 0, 1), Color(0, 0, 1, 1)]
## EVOL_FLORA_V2 landscape fields -> look_terrain.gdshader `landscape_<field>` samplers.
## Uploaded as half floats (linear filtering is guaranteed for 16-bit float formats).
const LANDSCAPE_SCALARS: Array[String] = ["humus", "soil_moisture", "compaction_trail", "canopy_shade"]

## The Diorama look (terrain, pond water, ambient dressing, botanical kits, preset) is the product
## default. EVOL_FLORA_LOOK=legacy selects the previous look until it is retired.
static func diorama_look() -> bool:
	return OS.get_environment("EVOL_FLORA_LOOK") != "legacy"

var plant_renderer: Node3D
var creature_renderer: CreatureRendererScript
var dressing_renderer: Node3D
var terrain_instance: MeshInstance3D
var water_instance: MeshInstance3D

var _terrain_signature := ""
var _water_signature := ""
var _terrain_material: ShaderMaterial
var _water_material: ShaderMaterial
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
## Lowest point of the island (keel tip); LookDirector pools height fog below it.
var skirtTop: float = 0.0
var island_section: IslandSection
var grass: GrassField
var scent_overlay: ScentOverlay
var landscape_active: bool = false
var _landscape_values: Dictionary[String, PackedFloat32Array] = {}
var _landscape_textures: Dictionary[String, ImageTexture] = {}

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
	if _water_material.shader == DIORAMA_POND_SHADER:
		water_instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(water_instance)

	plant_renderer = PlantRendererScript.new()
	plant_renderer.max_visible = MAX_VISIBLE_PLANTS
	plant_renderer.setup()
	add_child(plant_renderer)

	creature_renderer = CreatureRendererScript.new()
	creature_renderer.max_visible = MAX_VISIBLE_CREATURES
	creature_renderer.setup()
	add_child(creature_renderer)
	if diorama_look():
		dressing_renderer = AmbientDressingScript.new()
		dressing_renderer.name = "DioramaAmbientDressing"
	else:
		dressing_renderer = WorldDressingRendererScript.new()
		dressing_renderer.name = "ShorelineDressing"
	add_child(dressing_renderer)
	scent_overlay = ScentOverlayScript.new()
	scent_overlay.name = "ScentOverlay"
	add_child(scent_overlay)
	scent_overlay.setup(_terrain_material, sample_height)


## Collects all active ShaderMaterials that include canopy_gi.gdshaderinc.
func collect_gi_materials() -> Array[ShaderMaterial]:
	var mats: Array[ShaderMaterial] = []
	if _terrain_material != null:
		mats.append(_terrain_material)
	if plant_renderer != null and plant_renderer.flora_v2 is FloraDioramaRenderer:
		for mat in plant_renderer.flora_v2.materials:
			if mat is ShaderMaterial:
				mats.append(mat)
	if creature_renderer != null:
		for bucket in creature_renderer.buckets:
			if bucket.material is ShaderMaterial:
				mats.append(bucket.material)
	return mats


func _build_diorama_dressing() -> void:
	if terrainWidth < 2 or terrainHeight < 2:
		return
	var span_x := float(terrainWidth - 1) * terrainCell
	var span_z := float(terrainHeight - 1) * terrainCell
	var margin := minf(2.0, minf(span_x, span_z) * 0.1)
	var bounds := Rect2(Vector2(margin, margin), Vector2(maxf(1.0, span_x - margin * 2.0), maxf(1.0, span_z - margin * 2.0)))
	var shade_at := func(x: float, z: float) -> float:
		if biomeWidth <= 0 or biomeHeight <= 0 or biomeIds.size() != biomeWidth * biomeHeight:
			return 0.0
		var bx := clampi(int(x / biomeCell), 0, biomeWidth - 1)
		var bz := clampi(int(z / biomeCell), 0, biomeHeight - 1)
		return 0.45 if biomeIds[bz * biomeWidth + bx] == 1 else 0.0
	var rng := RandomNumberGenerator.new()
	rng.seed = 20261128
	var logs: Array[Vector2] = []
	for _i in 400:
		var pt := bounds.position + bounds.size * Vector2(rng.randf(), rng.randf())
		var h := sample_height(pt.x, pt.y)
		if h <= surfaceLevel + 0.35:
			continue
		if float(shade_at.call(pt.x, pt.y)) < 0.25 and logs.size() >= 2:
			continue
		var too_close := false
		for prev in logs:
			if prev.distance_to(pt) < 16.0:
				too_close = true
				break
		if too_close:
			continue
		logs.append(pt)
		if logs.size() >= 8:
			break
	dressing_renderer.call("build", bounds, surfaceLevel, sample_height, shade_at, logs)


func apply_static_maps(terrain: Dictionary, water: Dictionary, camera: Camera3D) -> bool:
	viewCamera = camera
	surfaceLevel = float(water.get("water_level", 0.0))
	_terrain_material.set_shader_parameter("water_level", surfaceLevel)
	if terrain_instance.mesh == null:
		_rebuild_terrain(terrain, camera)
	if water_instance.mesh == null:
		_rebuild_water(water)
	if island_section == null and terrain_instance.mesh != null:
		island_section = IslandSection.new()
		add_child(island_section)
		island_section.build(terrain, water)
		skirtTop = island_section.island_bottom
		grass = GrassField.new()
		add_child(grass)
		grass.build(terrain, water, {"ids": biomeIds, "width": biomeWidth, "height": biomeHeight, "cell_size": biomeCell}, LookQuality.from_environment())
		grass.bake_ground(terrain_instance, camera)
	if dressing_renderer != null:
		if dressing_renderer.get_script() == AmbientDressingScript:
			_build_diorama_dressing()
		else:
			dressing_renderer.call("build", terrain, water)
	return terrain_instance.mesh != null

func apply_dynamic_buffers(
	plant_state: Dictionary,
	creature_state: Dictionary
) -> void:
	plant_renderer.apply_state(plant_state)
	if island_section != null:
		island_section.apply_plants(plant_state, get_process_delta_time())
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

## get_flora_trait_state(): V2 plants plus the living landscape fields.
func apply_flora_state(state: Dictionary) -> void:
	plant_renderer.apply_flora_state(state)
	apply_landscape(state)

## Fields change only on flora commits; each one re-uploads only when its values changed.
func apply_landscape(state: Dictionary) -> void:
	var width := int(state.get("landscape_width", 0))
	var depth := int(state.get("landscape_depth", 0))
	if width <= 0 or depth <= 0:
		if landscape_active:
			landscape_active = false
			_landscape_values.clear()
			_terrain_material.set_shader_parameter("landscape_active", false)
		return
	for field in LANDSCAPE_SCALARS:
		_upload_landscape(field, state.get(field, PackedFloat32Array()), width, depth, Image.FORMAT_RF, Image.FORMAT_RH)
	_upload_landscape("soil_linear_rgb", state.get("soil_linear_rgb", PackedFloat32Array()), width, depth, Image.FORMAT_RGBF, Image.FORMAT_RGBH)
	var cell := float(state.get("landscape_cell_size", 1.0))
	_terrain_material.set_shader_parameter("landscape_size", Vector2(width, depth) * cell)
	_terrain_material.set_shader_parameter("landscape_active", true)
	landscape_active = true

func _upload_landscape(field: String, values: PackedFloat32Array, width: int, depth: int, source: Image.Format, target: Image.Format) -> void:
	var channels := 3 if source == Image.FORMAT_RGBF else 1
	if values.size() != width * depth * channels or (_landscape_values.has(field) and _landscape_values[field] == values):
		return
	var image := Image.create_from_data(width, depth, false, source, values.to_byte_array())
	image.convert(target)
	var texture: ImageTexture = _landscape_textures.get(field)
	if texture == null or texture.get_size() != Vector2(width, depth):
		texture = ImageTexture.create_from_image(image)
		_landscape_textures[field] = texture
		_terrain_material.set_shader_parameter("landscape_" + field, texture)
	else:
		texture.update(image)
	_landscape_values[field] = values

func sample_height(x: float, z: float) -> float:
	if terrainHeights.is_empty():
		return surfaceLevel
	var gx := clampf(x / terrainCell, 0.0, float(terrainWidth - 1))
	var gz := clampf(z / terrainCell, 0.0, float(terrainHeight - 1))
	var ix := mini(int(gx), terrainWidth - 2)
	var iz := mini(int(gz), terrainHeight - 2)
	return lerpf(lerpf(terrainHeights[iz * terrainWidth + ix], terrainHeights[iz * terrainWidth + ix + 1], gx - ix), lerpf(terrainHeights[(iz + 1) * terrainWidth + ix], terrainHeights[(iz + 1) * terrainWidth + ix + 1], gx - ix), gz - iz)

static func diorama_terrain_material() -> ShaderMaterial:
	var material := ShaderMaterial.new()
	material.shader = preload("res://assets/shaders/diorama_terrain.gdshader")
	material.set_shader_parameter("ground_detail", preload("res://assets/look/diorama/ground_detail.png"))
	material.set_shader_parameter("macro_noise", preload("res://assets/look/macro_noise.png"))
	var texture_paths: Dictionary[String, String] = {}
	for layer in ["meadow", "humus", "mud", "shore", "cliff"]:
		for channel in ["diffuse", "nor_gl", "rough"]:
			var name := "%s_%s" % [layer, channel]
			var path := "res://assets/vendor/pbr/textures/%s.jpg" % name
			if not ResourceLoader.exists(path, "Texture2D"):
				return material
			texture_paths[name] = path
	for name in texture_paths:
		var texture := load(texture_paths[name]) as Texture2D
		if DisplayServer.get_name() != "headless":
			# Optional JPEG imports use no mipmaps by default. The projected layers need
			# them at grazing angles, including the lower-frequency meadow sample.
			var image := texture.get_image()
			if image != null and not image.has_mipmaps() and not image.is_compressed():
				if image.generate_mipmaps(name.ends_with("_nor_gl")) == OK:
					texture = ImageTexture.create_from_image(image)
		material.set_shader_parameter(name, texture)
	material.set_shader_parameter("pbr_active", true)
	return material

static func water_material(diorama: bool) -> ShaderMaterial:
	var material := ShaderMaterial.new()
	if diorama:
		material.shader = DIORAMA_POND_SHADER
	else:
		material.shader = preload("res://assets/shaders/look_water.gdshader")
		material.set_shader_parameter("macro_noise", preload("res://assets/look/macro_noise.png"))
	material.set_shader_parameter("water_normal", preload("res://assets/look/water_normal.png"))
	return material

func _create_materials() -> void:
	var diorama := diorama_look()
	if diorama:
		_terrain_material = diorama_terrain_material()
	else:
		_terrain_material = ShaderMaterial.new()
		_terrain_material.shader = preload("res://assets/shaders/look_terrain.gdshader")
		_terrain_material.set_shader_parameter("kit_albedo", load("res://assets/look/kit/kit_albedo.png"))
		_terrain_material.set_shader_parameter("kit_normal", load("res://assets/look/kit/kit_normal.png"))
		_terrain_material.set_shader_parameter("macro_noise", load("res://assets/look/macro_noise.png"))
		_terrain_material.set_shader_parameter("brush", load("res://assets/look/brush.png"))
		_terrain_material.set_shader_parameter("ground_detail", load("res://assets/look/ground_detail.png"))
	_water_material = water_material(diorama and RenderingServer.get_current_rendering_method() == "forward_plus")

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
			# Vertex COLOR = sim biome as splat weights: R forest, G wetland, B alpine
			# (plains is the remainder). The terrain shader picks ground layers from it.
			colors[i] = Color(0.0, 0.0, 0.0, 1.0)
			if biomeWidth > 0 and biomeHeight > 0 and biomeIds.size() == biomeWidth * biomeHeight:
				var bx: int = clampi(int(float(x) * cell_size / biomeCell), 0, biomeWidth - 1)
				var bz: int = clampi(int(float(z) * cell_size / biomeCell), 0, biomeHeight - 1)
				colors[i] = BIOME_WEIGHTS[clampi(biomeIds[bz * biomeWidth + bx], 0, BIOME_WEIGHTS.size() - 1)]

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
	# The island's cut faces: vegetation shaders clip anything hanging past them.
	var extent := Vector2(float(width - 1), float(height - 1)) * cell_size
	RenderingServer.global_shader_parameter_set(&"look_world_bounds", Vector4(0.0, 0.0, extent.x, extent.y))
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
	camera.fov = 52.0
	camera.near = 0.05
	# Far enough to reach the cloud sea's horizon fade (reversed-Z keeps depth precision).
	camera.far = maxf(3000.0, span * 40.0)
	camera.global_position = center + Vector3(0.0, maxf(18.0, span * 0.42), maxf(24.0, span * 0.58))
	camera.look_at(center, Vector3.UP)
