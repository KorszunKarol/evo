class_name PlantRenderer
extends Node3D

# Authored detail is presentation; identity, size, cover, condition, and placement
# come exclusively from simulation snapshots. Every source surface is retained.
# Painted World kit (tools/look/flora_textures.py + blender/flora_kit.py); index = sim species.
const ASSETS := [
	["look/flora/grass_clump"],
	["look/flora/reeds"],
	["wetland/water_lily"],
	["look/flora/shrub"],
	["look/flora/grass_clump"],
	["look/flora/bush"],
	["look/flora/fern"],
	["look/flora/shrub"]
]
const WIND_SHADER := preload("res://assets/shaders/live_foliage.gdshader")
const LILY_SHADER := preload("res://assets/shaders/lily_pad.gdshader")
const MACRO_NOISE := preload("res://assets/look/macro_noise.png")
## ASSETS indices whose cast shadows read on screen (shrubs; ferns ground the sand). Grass and reeds
## are grounded by SSAO and contact shadows instead: casting from all 1680 plants
## cost 10.75 ms GPU at 1440p (live_capture.py interleaved A/B, run costs1).
const SHADOW_SPECIES := [3, 5, 6, 7]
## ASSETS index of the floating-leaf species; it gets the waxy pad material.
const LILY_SPECIES := 2
const Tuning := preload("res://scripts/VisualTuning.gd")
const FloraV2RendererScript := preload("res://scripts/FloraV2Renderer.gd")
const BUFFER_STRIDE: int = 16

class Batch:
	var instance := MultiMeshInstance3D.new()
	var buffer := PackedFloat32Array()
	var count: int = 0
	var capacity: int = 0

var max_visible: int = 30000
var batches: Array[Batch] = []
var keys: Array[Vector2i] = []
var slots: Dictionary[int, Vector2i] = {}
var _snapshot_seq: int = -1
## EVOL_FLORA_V2 plants. While it has rows the species batches are hidden and not rebuilt.
## They are drawn as Diorama botanical kits; EVOL_FLORA_LOOK=legacy (WorldRenderer.diorama_look)
## keeps the parametric cutouts (same API: setup, apply_state, set_presentation_tick, is_active, clear).
var flora_v2: Node3D = FloraDioramaRenderer.new() if OS.get_environment("EVOL_FLORA_LOOK") != "legacy" else FloraV2RendererScript.new()
## Native tile packer handed to a FloraDioramaRenderer (also after the V3 swap below).
var flora_tile_packer: Object = null:
	set(value):
		flora_tile_packer = value
		if flora_v2 is FloraDioramaRenderer:
			flora_v2.tile_packer = value

## Whether plants are currently drawn as Diorama botanical kits (FloraV2 rows under the default
## Diorama look, or PlantMorphologyV3 rows). Main switches the look preset on this.
func uses_diorama() -> bool:
	return flora_v2 is FloraDioramaRenderer and flora_v2.is_active()

func setup() -> void:
	name = "LivingVegetation"
	flora_v2.setup()
	add_child(flora_v2)
	for species in ASSETS.size():
		for variant in ASSETS[species].size():
			var batch := Batch.new()
			batch.instance.name = "Species%d_Variant%d" % [species, variant]
			var mm := MultiMesh.new()
			mm.transform_format = MultiMesh.TRANSFORM_3D
			mm.use_custom_data = true
			mm.mesh = _load_mesh(ASSETS[species][variant], species)
			batch.instance.multimesh = mm
			if species not in SHADOW_SPECIES:
				batch.instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			add_child(batch.instance)
			batches.append(batch)
			keys.append(Vector2i(species, variant))
			_reserve(batch, Tuning.INITIAL_BATCH_CAPACITY)

func _reserve(batch: Batch, count: int) -> void:
	if count <= batch.capacity:
		return
	batch.capacity = maxi(Tuning.INITIAL_BATCH_CAPACITY, batch.capacity)
	while batch.capacity < count:
		batch.capacity *= 2
	batch.buffer.resize(batch.capacity * BUFFER_STRIDE)
	batch.instance.multimesh.instance_count = batch.capacity
	batch.instance.multimesh.visible_instance_count = 0

## get_flora_trait_state() or get_flora_v3_trait_state() rows; an empty result returns to the
## species batches. PlantMorphologyV3 rows (texel_width 11) only have a Diorama decoder, so they
## switch a cutout FloraV2Renderer over to FloraDioramaRenderer.
func apply_flora_state(state: Dictionary) -> void:
	if FloraTraitPages.is_v3(state) and not (flora_v2 is FloraDioramaRenderer):
		flora_v2.free()
		flora_v2 = FloraDioramaRenderer.new()
		flora_v2.tile_packer = flora_tile_packer
		flora_v2.setup()
		add_child(flora_v2)
	var active: bool = flora_v2.apply_state(state)
	for batch in batches:
		batch.instance.visible = not active
	if active:
		# Rebuild the species batches from the next snapshot if V2 flora goes away.
		_snapshot_seq = -1
		slots.clear()

func apply_state(state: Dictionary) -> void:
	flora_v2.set_presentation_tick(int(state.get("tick_count", 0)))
	if flora_v2.is_active():
		return
	var sequence: int = state.snapshot_seq
	if sequence == _snapshot_seq:
		return
	_snapshot_seq = sequence
	var buffer: PackedFloat32Array = state.buffer
	var ids: PackedInt64Array = state.ids
	var count: int = mini(ids.size(), max_visible)
	slots.clear()
	for batch in batches:
		batch.count = 0
	for index in count:
		var base: int = index * BUFFER_STRIDE
		var species: int = clampi(int(buffer[base + 12]), 0, ASSETS.size() - 1)
		var variant: int = mini(int(buffer[base + 15] * ASSETS[species].size()), ASSETS[species].size() - 1)
		var group: int = keys.find(Vector2i(species, variant))
		var batch: Batch = batches[group]
		_reserve(batch, batch.count + 1)
		slots[ids[index]] = Vector2i(group, batch.count)
		var destination: int = batch.count * BUFFER_STRIDE
		for column in 12:
			batch.buffer[destination + column] = buffer[base + column]
		batch.buffer[destination + 12] = buffer[base + 13]
		batch.buffer[destination + 13] = buffer[base + 14]
		batch.buffer[destination + 14] = 0.0
		batch.buffer[destination + 15] = 0.0
		batch.count += 1
	for batch in batches:
		var mm: MultiMesh = batch.instance.multimesh
		if batch.count > 0:
			mm.buffer = batch.buffer
		mm.visible_instance_count = batch.count

func _load_mesh(asset: String, species: int) -> ArrayMesh:
	var scene := load("res://assets/%s.glb" % asset) as PackedScene
	if scene == null:
		push_error("Missing reviewed vegetation asset: " + asset)
		return ArrayMesh.new()
	var root := scene.instantiate() as Node3D
	var parts: Array[Dictionary] = []
	_collect_meshes(root, Transform3D.IDENTITY, parts)
	var bounds := AABB()
	var first := true
	for part in parts:
		var part_bounds: AABB = part.transform * part.mesh.get_aabb()
		bounds = part_bounds if first else bounds.merge(part_bounds)
		first = false
	var dimensions := Vector3(maxf(bounds.size.x, 0.001), maxf(bounds.size.y, 0.001), maxf(bounds.size.z, 0.001))
	var normalize := Transform3D(Basis.from_scale(Vector3.ONE / dimensions), Vector3.ZERO)
	normalize.origin = -(normalize.basis * Vector3(bounds.get_center().x, bounds.position.y, bounds.get_center().z))
	var result := ArrayMesh.new()
	for part in parts:
		var mesh: Mesh = part.mesh
		for surface in mesh.get_surface_count():
			var st := SurfaceTool.new()
			st.begin(Mesh.PRIMITIVE_TRIANGLES)
			st.append_from(mesh, surface, normalize * part.transform)
			st.commit(result)
			result.surface_set_material(result.get_surface_count() - 1, _material(mesh.surface_get_material(surface), species))
	root.free()
	return result

static var _bled := {}

## glb-embedded leaf textures keep white RGB under alpha 0, so every mip level
## averages toward white and distant leaves read as pale speckle. Returns a
## colour-only copy composited over the mean leaf colour (alpha stays in the
## source texture, which shaders sample separately). Built once per texture.
static func bled_texture(source: Texture2D) -> Texture2D:
	if source == null:
		return null
	if _bled.has(source):
		return _bled[source]
	var image := source.get_image()
	if image == null or not image.detect_alpha():
		_bled[source] = source
		return source
	image = image.duplicate()
	if image.is_compressed():
		image.decompress()
	image.clear_mipmaps()
	image.convert(Image.FORMAT_RGBA8)
	# Mean colour of the opaque texels, from a small resample of the premultiplied image.
	var probe := image.duplicate()
	probe.premultiply_alpha()
	probe.resize(16, 16, Image.INTERPOLATE_BILINEAR)
	var sum := Color(0, 0, 0, 0)
	for y in 16:
		for x in 16:
			sum += probe.get_pixel(x, y)
	var mean := Color(sum.r / maxf(sum.a, 0.001), sum.g / maxf(sum.a, 0.001), sum.b / maxf(sum.a, 0.001), 1.0)
	var color := Image.create_empty(image.get_width(), image.get_height(), false, Image.FORMAT_RGBA8)
	color.fill(mean)
	color.blend_rect(image, Rect2i(Vector2i.ZERO, image.get_size()), Vector2i.ZERO)
	color.generate_mipmaps()
	var texture := ImageTexture.create_from_image(color)
	_bled[source] = texture
	return texture

func _collect_meshes(node: Node, parent: Transform3D, parts: Array[Dictionary]) -> void:
	var transform := parent
	if node is Node3D:
		transform = parent * node.transform
	if node is MeshInstance3D and node.mesh != null:
		parts.append({"mesh": node.mesh, "transform": transform})
	for child in node.get_children():
		_collect_meshes(child, transform, parts)

## Every simulated plant surface goes through a shader that reads the condition
## channels (foliage, stress); authored opaque materials would silently hide them.
func _material(source: Material, species: int) -> Material:
	var standard := source as StandardMaterial3D
	if standard == null:
		return source
	if species == LILY_SPECIES:
		var lily := ShaderMaterial.new()
		lily.shader = LILY_SHADER
		lily.set_shader_parameter("albedo_texture", standard.albedo_texture)
		lily.set_shader_parameter("macro_noise", MACRO_NOISE)
		return lily
	var wind := ShaderMaterial.new()
	wind.shader = WIND_SHADER
	wind.set_shader_parameter("albedo_texture", bled_texture(standard.albedo_texture))
	wind.set_shader_parameter("alpha_texture", standard.albedo_texture)
	wind.set_shader_parameter("normal_texture", standard.normal_texture)
	wind.set_shader_parameter("base_color", standard.albedo_color)
	wind.set_shader_parameter("wind_strength", 0.025 if species in [3, 5, 7] else 0.045)
	return wind
