class_name WorldRenderer
extends Node3D

const MAX_VISIBLE_PLANTS := 30000
const MAX_VISIBLE_CREATURES := 12000
const PlantRendererScript := preload("res://scripts/PlantRenderer.gd")
const CreatureRendererScript := preload("res://scripts/CreatureRenderer.gd")

var plant_renderer: MultiMeshInstance3D
var creature_renderer: MultiMeshInstance3D
var terrain_instance: MeshInstance3D
var water_instance: MeshInstance3D

var _terrain_signature := ""
var _water_signature := ""
var _terrain_material: StandardMaterial3D
var _water_material: StandardMaterial3D
var _plant_material: StandardMaterial3D
var _creature_material: StandardMaterial3D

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

func apply_static_maps(terrain: Dictionary, water: Dictionary, camera: Camera3D) -> void:
	if terrain_instance.mesh == null:
		_rebuild_terrain(terrain, camera)
	if water_instance.mesh == null:
		_rebuild_water(water)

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

func _create_materials() -> void:
	_terrain_material = StandardMaterial3D.new()
	_terrain_material.vertex_color_use_as_albedo = true
	_terrain_material.roughness = 0.88

	_water_material = StandardMaterial3D.new()
	_water_material.albedo_color = Color(0.05, 0.42, 0.58, 0.52)
	_water_material.vertex_color_use_as_albedo = true
	_water_material.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	_water_material.roughness = 0.18

	_plant_material = StandardMaterial3D.new()
	_plant_material.albedo_color = Color(0.18, 0.62, 0.19, 1.0)
	_plant_material.roughness = 0.7

	_creature_material = StandardMaterial3D.new()
	_creature_material.vertex_color_use_as_albedo = true
	_creature_material.roughness = 0.62

func _rebuild_terrain(terrain: Dictionary, camera: Camera3D) -> void:
	var width := int(terrain.get("width", 0))
	var height := int(terrain.get("height", 0))
	var cell_size := float(terrain.get("cell_size", 1.0))
	var heights: PackedFloat32Array = terrain.get("heights", PackedFloat32Array())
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
			normals[i] = Vector3.UP
			colors[i] = _terrain_color(h)

	for z in range(height - 1):
		for x in range(width - 1):
			var i0 := z * width + x
			var i1 := i0 + 1
			var i2 := i0 + width
			var i3 := i2 + 1
			indices.push_back(i0)
			indices.push_back(i2)
			indices.push_back(i1)
			indices.push_back(i1)
			indices.push_back(i2)
			indices.push_back(i3)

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
	if signature == _water_signature or width < 2 or height < 2:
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
				depth = clamp(float(depths[i]) / 6.0, 0.0, 1.0)
			colors[i] = Color(0.02, 0.34 + 0.22 * depth, 0.48 + 0.32 * depth, 0.28 + 0.32 * depth)

	for z in range(height - 1):
		for x in range(width - 1):
			var i0 := z * width + x
			var i1 := i0 + 1
			var i2 := i0 + width
			var i3 := i2 + 1
			indices.push_back(i0)
			indices.push_back(i2)
			indices.push_back(i1)
			indices.push_back(i1)
			indices.push_back(i2)
			indices.push_back(i3)

	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices

	var mesh := ArrayMesh.new()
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
	camera.global_position = center + Vector3(0.0, span * 0.34, span * 0.46)
	camera.look_at(center, Vector3.UP)

func _terrain_color(height: float) -> Color:
	if height < -0.2:
		return Color(0.10, 0.23, 0.18, 1.0)
	if height < 0.25:
		return Color(0.18, 0.34, 0.18, 1.0)
	if height < 1.5:
		return Color(0.26, 0.43, 0.20, 1.0)
	if height < 3.5:
		return Color(0.38, 0.34, 0.25, 1.0)
	return Color(0.58, 0.55, 0.48, 1.0)
