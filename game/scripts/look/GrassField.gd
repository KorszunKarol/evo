class_name GrassField
extends Node3D
## Ground-cover carpet over the island (look_grass.gdshader).
##
## The carpet is a picture of sim state, not decoration: three per-cell maps built
## from the snapshot drive it.
##   turf   R cover density (biome base x soil fertility, none under water or on rock),
##          G vigour (soil nitrogen + water), B drought (soil water deficit)
##   biome  forest / wetland / alpine weights -> plant community mixture
##   height terrain heights, so blades root exactly on the rendered ground
## Soil changes slowly; turf is rebuilt only when the sim publishes a new soil tick.
##
## Geometry: one blade-tile mesh per LOD, instanced as a MeshInstance3D per 4 m tile
## with visibility ranges. Blades are sorted by their LOD value, and LOD1 is exactly
## the blades with lod < 0.25, matching the shader's thinning at the hand-over.

const SHADER := preload("res://assets/shaders/look_grass.gdshader")
const CLUMPS := preload("res://assets/look/clumps.png")
const BLADE := preload("res://assets/look/blade.png")
## Visual layer (1-based) reserved for the one-frame ground bake; the main camera
## excludes it.
const BAKE_LAYER := 20
const BAKE_SIZE := 512
const TILE := 4.0
## Blade kinds and their share of the mesh; look_grass.gdshader's kind_keep()
## is written against these shares.
const KIND_SHARES := [0.50, 0.14, 0.14, 0.08, 0.14]
## Height levels of a blade; the last pair is the flower head. A tip vertex closes it.
const LEVELS := [0.0, 0.35, 0.7, 0.92]
## Biome base cover (Plains, Forest, Wetland, Alpine): forest floor is shaded.
const BIOME_COVER := [1.0, 0.85, 1.0, 0.8]
const SEED := 20261107

var material := ShaderMaterial.new()
var _width := 0
var _height := 0
var _cell := 1.0
var _water_level := 0.0
var _heights := PackedFloat32Array()
var _static_cover := PackedFloat32Array()
var _turf_image: Image
var _turf: ImageTexture
var _soil_tick := -1

func build(terrain: Dictionary, water: Dictionary, biomes: Dictionary, quality: LookQuality) -> void:
	name = "GrassField"
	_width = int(terrain.get("width", 0))
	_height = int(terrain.get("height", 0))
	_cell = float(terrain.get("cell_size", 1.0))
	_heights = terrain.get("heights", PackedFloat32Array())
	_water_level = float(water.get("water_level", -INF))
	if _width < 2 or _height < 2 or _heights.size() < _width * _height or quality.grass_tile_blades <= 0:
		return
	var biome_image := _build_biome_image(biomes)
	_build_static_cover(biome_image)
	_turf_image = Image.create_empty(_width, _height, false, Image.FORMAT_RGBA8)
	_fill_turf(PackedFloat32Array(), PackedFloat32Array(), 1, 1, 1.0)
	_turf = ImageTexture.create_from_image(_turf_image)
	var height_image := Image.create_from_data(_width, _height, false, Image.FORMAT_RF, _heights.to_byte_array())
	material.shader = SHADER
	material.set_shader_parameter("turf", _turf)
	material.set_shader_parameter("biome", ImageTexture.create_from_image(biome_image))
	material.set_shader_parameter("height_map", ImageTexture.create_from_image(height_image))
	material.set_shader_parameter("clumps", CLUMPS)
	material.set_shader_parameter("blade_tex", BLADE)
	material.set_shader_parameter("grid_size", Vector2(_width, _height))
	material.set_shader_parameter("cell_size", _cell)
	material.set_shader_parameter("water_level", _water_level if is_finite(_water_level) else -1e6)
	material.set_shader_parameter("fade_distance", quality.grass_distance)
	var lod0 := _blade_mesh(quality.grass_tile_blades, 1.0)
	var lod1 := _blade_mesh(quality.grass_tile_blades, 0.25)
	_place_tiles(lod0, lod1, quality.grass_distance)

## Soil columns from get_soil_section(); turf follows the sim's soil only on a new tick.
func apply_soil(soil: Dictionary) -> void:
	if _turf_image == null or soil.is_empty() or int(soil.get("tick", -1)) == _soil_tick:
		return
	_soil_tick = int(soil.get("tick", -1))
	var w := int(soil.get("width", 0))
	var d := int(soil.get("depth", 0))
	var nitrogen: PackedFloat32Array = soil.get("nitrogen", PackedFloat32Array())
	var water: PackedFloat32Array = soil.get("water", PackedFloat32Array())
	if w < 1 or d < 1 or nitrogen.size() < w * d or water.size() < w * d:
		return
	# Normalise by the sim's own caps so the carpet reads relative fertility.
	var max_n := maxf(float(soil.get("max_nitrogen", 1.0)), 0.001)
	var max_w := maxf(float(soil.get("max_water", 1.0)), 0.001)
	for i in nitrogen.size():
		nitrogen[i] = clampf(nitrogen[i] / max_n, 0.0, 1.0)
		water[i] = clampf(water[i] / max_w, 0.0, 1.0)
	_fill_turf(nitrogen, water, w, d, float(soil.get("voxel_size", 1.0)))
	_turf.update(_turf_image)

func _build_biome_image(biomes: Dictionary) -> Image:
	var image := Image.create_empty(_width, _height, false, Image.FORMAT_RGBA8)
	image.fill(Color(0, 0, 0, 1))
	var ids: PackedInt32Array = biomes.get("ids", PackedInt32Array())
	var bw := int(biomes.get("width", 0))
	var bh := int(biomes.get("height", 0))
	var bcell := maxf(0.001, float(biomes.get("cell_size", 1.0)))
	if bw < 1 or bh < 1 or ids.size() < bw * bh:
		return image
	for z in _height:
		for x in _width:
			var bx := clampi(int(float(x) * _cell / bcell), 0, bw - 1)
			var bz := clampi(int(float(z) * _cell / bcell), 0, bh - 1)
			var id := ids[bz * bw + bx]
			image.set_pixel(x, z, Color(1.0 if id == 1 else 0.0, 1.0 if id == 2 else 0.0, 1.0 if id == 3 else 0.0, 1.0))
	return image

## Cover that depends only on static maps: biome base, shoreline, rock slopes.
## Matches look_terrain's rock and shore bands so blades never grow on sand or cliffs.
func _build_static_cover(biome_image: Image) -> void:
	_static_cover.resize(_width * _height)
	for z in _height:
		for x in _width:
			var i := z * _width + x
			var h := _heights[i]
			var dx := _heights[z * _width + mini(x + 1, _width - 1)] - _heights[z * _width + maxi(x - 1, 0)]
			var dz := _heights[mini(z + 1, _height - 1) * _width + x] - _heights[maxi(z - 1, 0) * _width + x]
			var normal_y := 2.0 * _cell / Vector3(dx, 2.0 * _cell, dz).length()
			var rock := smoothstep(0.34, 0.56, 1.0 - normal_y)
			var b := biome_image.get_pixel(x, z)
			var plains := maxf(0.0, 1.0 - b.r - b.g - b.b)
			var base: float = plains * BIOME_COVER[0] + b.r * BIOME_COVER[1] + b.g * BIOME_COVER[2] + b.b * BIOME_COVER[3]
			# Sedge reaches the waterline in wetland; elsewhere cover stops above the sand.
			var above := h - _water_level
			var shore := lerpf(smoothstep(0.35, 1.0, above), smoothstep(0.02, 0.3, above), b.g)
			_static_cover[i] = base * shore * (1.0 - rock)

func _fill_turf(nitrogen: PackedFloat32Array, water: PackedFloat32Array, w: int, d: int, voxel: float) -> void:
	var has_soil := not nitrogen.is_empty()
	for z in _height:
		for x in _width:
			var n := 0.5
			var wat := 0.6
			if has_soil:
				var k := clampi(int(float(z) * _cell / voxel), 0, d - 1) * w + clampi(int(float(x) * _cell / voxel), 0, w - 1)
				n = nitrogen[k]
				wat = water[k]
			var fertility := clampf(0.25 + 0.75 * n, 0.0, 1.0) * clampf(0.4 + 0.6 * wat, 0.0, 1.0)
			var density := _static_cover[z * _width + x] * lerpf(0.55, 1.0, fertility)
			_turf_image.set_pixel(x, z, Color(density, clampf(0.5 * n + 0.5 * wat, 0.0, 1.0), clampf(1.0 - wat * 1.4, 0.0, 1.0), 1.0))

## Blades on a jittered grid over one tile, centred on the tile origin. All random
## values are baked here (fixed seed), so the shader needs no runtime hash noise.
func _blade_mesh(count: int, lod_fraction: float) -> ArrayMesh:
	var rng := RandomNumberGenerator.new()
	rng.seed = SEED
	var side := int(ceilf(sqrt(float(count))))
	var blades: Array[Dictionary] = []
	for i in side * side:
		var gx := float(i % side) + rng.randf()
		var gz := float(i / side) + rng.randf()
		var pick := rng.randf()
		var kind := 0
		var acc := 0.0
		for k in KIND_SHARES.size():
			acc += KIND_SHARES[k]
			if pick < acc:
				kind = k
				break
		blades.append({
			"x": (gx / side - 0.5) * TILE, "z": (gz / side - 0.5) * TILE,
			"keep": rng.randf(), "lod": rng.randf(), "size": rng.randf(),
			"kind": kind, "hue": rng.randf(), "facing": rng.randf(),
		})
	blades.sort_custom(func(a, b): return a.lod < b.lod)
	var vertices := PackedVector3Array()
	var uvs := PackedVector2Array()
	var uv2s := PackedVector2Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	for blade in blades:
		if blade.lod >= lod_fraction:
			break
		var base := vertices.size()
		var color := Color(blade.keep, blade.lod, blade.size, float(blade.kind) / 4.0)
		for t in LEVELS:
			for s in [-1.0, 1.0]:
				vertices.append(Vector3(blade.x, t, blade.z))
				uvs.append(Vector2(s, t))
				uv2s.append(Vector2(blade.hue, blade.facing))
				colors.append(color)
		vertices.append(Vector3(blade.x, 1.0, blade.z))
		uvs.append(Vector2(0.0, 1.0))
		uv2s.append(Vector2(blade.hue, blade.facing))
		colors.append(color)
		for l in LEVELS.size() - 1:
			var a := base + l * 2
			indices.append_array(PackedInt32Array([a, a + 1, a + 2, a + 2, a + 1, a + 3]))
		var top := base + (LEVELS.size() - 1) * 2
		indices.append_array(PackedInt32Array([top, top + 1, top + 2]))
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_TEX_UV2] = uv2s
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	mesh.surface_set_material(0, material)
	return mesh

func _place_tiles(lod0: ArrayMesh, lod1: ArrayMesh, distance: float) -> void:
	var span := Vector2(float(_width - 1), float(_height - 1)) * _cell
	var nx := int(ceilf(span.x / TILE))
	var nz := int(ceilf(span.y / TILE))
	var handover := distance * 0.45
	for tz in nz:
		for tx in nx:
			var centre := Vector3((float(tx) + 0.5) * TILE, 0.0, (float(tz) + 0.5) * TILE)
			var low := INF
			var high := -INF
			var cells := int(ceilf(TILE / _cell)) + 1
			var cx0 := int(float(tx) * TILE / _cell)
			var cz0 := int(float(tz) * TILE / _cell)
			for z in range(cz0, mini(cz0 + cells, _height)):
				for x in range(cx0, mini(cx0 + cells, _width)):
					var h := _heights[z * _width + x]
					low = minf(low, h)
					high = maxf(high, h)
			if high < _water_level - 0.5:
				continue
			# Blades lean and sway up to ~1 m past the tile; tallest sedge is ~1.2 m.
			var bounds := AABB(Vector3(-TILE * 0.5 - 1.0, low - centre.y - 0.2, -TILE * 0.5 - 1.0),
				Vector3(TILE + 2.0, high - low + 1.6, TILE + 2.0))
			for lod in 2:
				var tile := MeshInstance3D.new()
				tile.mesh = lod0 if lod == 0 else lod1
				tile.position = centre
				tile.custom_aabb = bounds
				tile.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
				tile.visibility_range_begin = 0.0 if lod == 0 else handover
				tile.visibility_range_end = handover if lod == 0 else distance + TILE
				add_child(tile)

## Bake the terrain's unlit ground colour once, top-down, into a map the blades
## read at their roots. A proxy of the terrain with look_terrain's albedo_bake
## switch renders on BAKE_LAYER through an orthographic camera with a neutral
## environment (linear tonemap, no fog or AO), so the map is the painted albedo.
func bake_ground(terrain: MeshInstance3D, view_camera: Camera3D) -> void:
	if terrain == null or terrain.mesh == null or not (terrain.material_override is ShaderMaterial):
		return
	var size := maxf(_width, _height) * _cell
	var bake_bit := 1 << (BAKE_LAYER - 1)
	if view_camera != null:
		view_camera.cull_mask &= ~bake_bit
	var proxy := MeshInstance3D.new()
	proxy.top_level = true
	proxy.mesh = terrain.mesh
	var bake_material: ShaderMaterial = terrain.material_override.duplicate()
	bake_material.set_shader_parameter("albedo_bake", true)
	proxy.material_override = bake_material
	proxy.layers = bake_bit
	proxy.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(proxy)
	proxy.global_transform = terrain.global_transform
	var viewport := SubViewport.new()
	viewport.size = Vector2i(BAKE_SIZE, BAKE_SIZE)
	viewport.render_target_update_mode = SubViewport.UPDATE_ONCE
	add_child(viewport)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_DISABLED
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var bake_camera := Camera3D.new()
	bake_camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	bake_camera.size = size
	bake_camera.cull_mask = bake_bit
	bake_camera.environment = environment
	bake_camera.near = 1.0
	bake_camera.far = 2000.0
	viewport.add_child(bake_camera)
	# Looking straight down: image right = +x, image down = +z.
	bake_camera.global_transform = Transform3D(Basis.from_euler(Vector3(-PI * 0.5, 0.0, 0.0)), Vector3(size * 0.5, 800.0, size * 0.5))
	bake_camera.current = true
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	viewport.queue_free()
	proxy.queue_free()
	if image == null or image.is_empty():
		return
	var capture_plan := OS.get_environment("EVOL_VIEWER_CAPTURE")
	if not capture_plan.is_empty():
		image.save_png(capture_plan.get_base_dir().path_join("ground_bake.png"))
	material.set_shader_parameter("ground_albedo", ImageTexture.create_from_image(image))
	material.set_shader_parameter("ground_rect", Vector4(0.0, 0.0, size, 1.0))
