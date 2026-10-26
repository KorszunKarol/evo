class_name PlantRenderer
extends Node3D

# Authored detail is presentation; identity, size, cover, condition, and placement
# come exclusively from simulation snapshots. Every source surface is retained.
const ASSETS := [
	["forest/grass_medium_01_mid_a_lod0", "forest/grass_medium_01_mid_b_lod0"],
	["wetland/reeds_a"],
	["wetland/water_lily"],
	["forest/shoreline_shrub"],
	["forest/grass_medium_01_mid_b_lod0"],
	["wetland/bush_b"],
	["forest/fern_02_b_lod0", "forest/fern_02_c_lod0"],
	["forest/shoreline_shrub"]
]
const WIND_SHADER := preload("res://assets/shaders/live_foliage.gdshader")
var max_visible := 30000
var batches: Array[MultiMeshInstance3D] = []
var keys: Array[Vector2i] = []
var last_count := -1

func setup(_material: Material) -> void:
	name = "LivingVegetation"
	for species in ASSETS.size():
		for variant in ASSETS[species].size():
			var instance := MultiMeshInstance3D.new()
			instance.name = "Species%d_Variant%d" % [species, variant]
			instance.multimesh = MultiMesh.new()
			instance.multimesh.transform_format = MultiMesh.TRANSFORM_3D
			instance.multimesh.use_custom_data = true
			instance.multimesh.mesh = _load_mesh(ASSETS[species][variant], species)
			add_child(instance)
			batches.append(instance)
			keys.append(Vector2i(species, variant))

func apply_buffer(buffer: PackedFloat32Array, changed: bool) -> void:
	var count := mini(buffer.size() / 16, max_visible)
	if not changed and count == last_count:
		return
	last_count = count
	var grouped: Array[PackedFloat32Array] = []
	for _batch in batches:
		grouped.append(PackedFloat32Array())
	for i in count:
		var base := i * 16
		var species := clampi(int(buffer[base + 12]), 0, ASSETS.size() - 1)
		var variant := mini(int(buffer[base + 15] * ASSETS[species].size()), ASSETS[species].size() - 1)
		var batch := keys.find(Vector2i(species, variant))
		for column in 12:
			grouped[batch].append(buffer[base + column])
		grouped[batch].append(buffer[base + 13]) # Edible foliage fraction.
		grouped[batch].append(buffer[base + 14]) # Water stress.
		grouped[batch].append(buffer[base + 15]) # Stable cosmetic pattern.
		grouped[batch].append(0.0)
	for i in batches.size():
		var mm := batches[i].multimesh
		var instances := grouped[i].size() / 16
		if mm.instance_count != instances:
			mm.instance_count = instances
		mm.visible_instance_count = instances
		if instances > 0:
			mm.buffer = grouped[i]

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

func _collect_meshes(node: Node, parent: Transform3D, parts: Array[Dictionary]) -> void:
	var transform := parent
	if node is Node3D:
		transform = parent * node.transform
	if node is MeshInstance3D and node.mesh != null:
		parts.append({"mesh": node.mesh, "transform": transform})
	for child in node.get_children():
		_collect_meshes(child, transform, parts)

func _material(source: Material, species: int) -> Material:
	var standard := source as StandardMaterial3D
	if standard == null or standard.transparency != BaseMaterial3D.TRANSPARENCY_ALPHA_SCISSOR:
		return source
	var wind := ShaderMaterial.new()
	wind.shader = WIND_SHADER
	wind.set_shader_parameter("albedo_texture", standard.albedo_texture)
	wind.set_shader_parameter("normal_texture", standard.normal_texture)
	wind.set_shader_parameter("base_color", standard.albedo_color)
	wind.set_shader_parameter("wind_strength", 0.025 if species in [3, 5, 7] else 0.045)
	return wind
