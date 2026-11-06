class_name WorldDressingRenderer
extends Node3D

const FOLIAGE_SHADER := preload("res://assets/shaders/foliage.gdshader")

## Static presentation layer. It samples the immutable terrain map only to place
## meshes; it never reads or mutates simulation entities.
const ASSETS := {
	"grass_a": "res://assets/wetland/grass_a.glb",
	"grass_b": "res://assets/wetland/grass_b.glb",
	"grass_c": "res://assets/wetland/grass_c.glb",
	"fern_a": "res://assets/wetland/fern_a.glb",
	"fern_b": "res://assets/wetland/fern_b.glb",
	"reeds_a": "res://assets/wetland/reeds_a.glb",
	"shrub_a": "res://assets/wetland/shrub_a.glb",
	"bush_a": "res://assets/wetland/bush_a.glb",
	"bush_b": "res://assets/wetland/bush_b.glb",
	"tree_a": "res://assets/wetland/tree_a.glb",
	"rock_a": "res://assets/wetland/rock_a.glb",
	"fallen_log_a": "res://assets/wetland/fallen_log_a.glb",
}

var _scenes: Dictionary = {}
var _terrain: Dictionary
var _water_level := 0.0
var _width := 0
var _height := 0
var _cell := 1.0
var _heights := PackedFloat32Array()
var _depths := PackedFloat32Array()
var _water_width := 0
var _water_height := 0

func build(terrain: Dictionary, water: Dictionary) -> void:
	if get_child_count() > 0:
		return
	_terrain = terrain
	_water_level = float(water.get("water_level", 0.0))
	_width = int(terrain.get("width", 0))
	_height = int(terrain.get("height", 0))
	_cell = float(terrain.get("cell_size", 1.0))
	_heights = terrain.get("heights", PackedFloat32Array())
	_depths = water.get("depths", PackedFloat32Array())
	_water_width = int(water.get("width", 0))
	_water_height = int(water.get("height", 0))
	for key in ASSETS:
		_scenes[key] = load(ASSETS[key])
	_place_collection()

func _place_collection() -> void:
	var rng := RandomNumberGenerator.new()
	rng.seed = 0x5745544C414E44
	var span_x := float(maxi(1, _width - 1)) * _cell
	var span_z := float(maxi(1, _height - 1)) * _cell
	# The near-bank composition establishes scale and a readable focal shoreline.
	for i in range(16):
		var x := span_x * (0.13 + float(i % 8) * 0.105) + rng.randf_range(-0.8, 0.8)
		var z := span_z * (0.60 + 0.045 * sin(float(i) * 1.7)) + rng.randf_range(-0.65, 0.65)
		_place("grass_%s" % ["a" if i % 3 == 0 else ("b" if i % 3 == 1 else "c")], Vector2(x, z), rng.randf_range(0.86, 1.2), rng.randf_range(-PI, PI))
	for i in range(9):
		var x := span_x * (0.18 + float(i) * 0.085) + rng.randf_range(-0.45, 0.45)
		var z := span_z * (0.54 + 0.04 * cos(float(i) * 1.4))
		_place("fern_%s" % ["a" if i % 2 == 0 else "b"], Vector2(x, z), rng.randf_range(0.85, 1.18), rng.randf_range(-PI, PI))
	for i in range(7):
		var x := span_x * (0.10 + float(i) * 0.13) + rng.randf_range(-0.35, 0.35)
		var z := span_z * (0.50 + 0.03 * sin(float(i) * 1.2))
		_place("reeds_a", Vector2(x, z), rng.randf_range(0.72, 1.0), rng.randf_range(-PI, PI))
	for i in range(4):
		var x := span_x * (0.19 + float(i) * 0.20)
		var z := span_z * (0.48 + 0.025 * (i % 2))
		_place("shrub_a", Vector2(x, z), rng.randf_range(0.44, 0.62), rng.randf_range(-PI, PI))
	for i in range(4):
		var x := span_x * (0.12 + float(i) * 0.24) + rng.randf_range(-0.45, 0.45)
		var z := span_z * (0.68 + 0.035 * (i % 2))
		_place("tree_a", Vector2(x, z), rng.randf_range(0.72, 0.94), rng.randf_range(-PI, PI))
	for i in range(6):
		var x := span_x * (0.14 + float(i) * 0.14) + rng.randf_range(-0.35, 0.35)
		var z := span_z * (0.56 + 0.035 * (i % 3))
		_place("bush_%s" % ("a" if i % 2 == 0 else "b"), Vector2(x, z), rng.randf_range(0.70, 0.96), rng.randf_range(-PI, PI))
	for i in range(10):
		var x := span_x * (0.10 + float(i % 5) * 0.20) + rng.randf_range(-0.8, 0.8)
		var z := span_z * (0.31 + float(i / 5) * 0.10) + rng.randf_range(-0.8, 0.8)
		_place("rock_a", Vector2(x, z), rng.randf_range(0.40, 0.72), rng.randf_range(-PI, PI))
	_place("fallen_log_a", Vector2(span_x * 0.57, span_z * 0.37), 0.78, -0.18)
	_place("fallen_log_a", Vector2(span_x * 0.26, span_z * 0.52), 0.52, 0.82)

func _place(kind: String, point: Vector2, scale: float, yaw: float) -> void:
	var depth := _sample_depth(point.x, point.y)
	var water_tolerant := kind == "reeds_a" or kind == "rock_a" or kind == "fallen_log_a"
	if (not water_tolerant and depth > 0.05) or (kind == "reeds_a" and depth > 1.2) or (kind == "fallen_log_a" and depth > 0.18):
		return
	var packed: PackedScene = _scenes.get(kind)
	if packed == null:
		return
	var instance := packed.instantiate()
	instance.name = "Dressing_%s" % kind
	apply_foliage_materials(instance)
	instance.position = Vector3(point.x, _sample_height(point.x, point.y), point.y)
	instance.rotation.y = yaw
	instance.scale = Vector3.ONE * scale
	add_child(instance)

static func apply_foliage_materials(node: Node) -> void:
	if node is MeshInstance3D:
		for surface in node.mesh.get_surface_count():
			var source: Material = node.get_active_material(surface)
			if source is BaseMaterial3D and source.transparency != BaseMaterial3D.TRANSPARENCY_DISABLED:
				var material := ShaderMaterial.new()
				material.shader = FOLIAGE_SHADER
				material.set_shader_parameter("leaf_albedo", PlantRenderer.bled_texture(source.albedo_texture))
				material.set_shader_parameter("leaf_alpha", source.albedo_texture)
				material.set_shader_parameter("leaf_tint", source.albedo_color)
				node.set_surface_override_material(surface, material)
	for child in node.get_children():
		apply_foliage_materials(child)

func _sample_height(x: float, z: float) -> float:
	if _heights.is_empty() or _width < 1 or _height < 1:
		return _water_level
	var ix := clampi(int(x / _cell), 0, _width - 1)
	var iz := clampi(int(z / _cell), 0, _height - 1)
	return maxf(_water_level + 0.01, float(_heights[iz * _width + ix]))

func _sample_depth(x: float, z: float) -> float:
	if _depths.is_empty() or _water_width < 1 or _water_height < 1:
		return 0.0
	var ix := clampi(int(x / _cell), 0, _water_width - 1)
	var iz := clampi(int(z / _cell), 0, _water_height - 1)
	return float(_depths[iz * _water_width + ix])
