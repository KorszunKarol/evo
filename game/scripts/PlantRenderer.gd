class_name PlantRenderer
extends MultiMeshInstance3D

var max_visible: int = 30000
var _last_count := -1

func setup(material: Material) -> void:
	name = "PlantInstances"
	multimesh = MultiMesh.new()
	multimesh.transform_format = MultiMesh.TRANSFORM_3D
	multimesh.use_colors = false
	multimesh.mesh = _make_mesh()
	material_override = material

func apply_buffer(buffer: PackedFloat32Array, changed: bool) -> void:
	var count := buffer.size() / 12
	if not changed and count == _last_count:
		return
	multimesh.instance_count = count
	multimesh.visible_instance_count = count
	_last_count = count
	if count > 0:
		multimesh.buffer = buffer

func _make_mesh() -> Mesh:
	var mesh := SphereMesh.new()
	mesh.radius = 0.42
	mesh.height = 1.2
	mesh.radial_segments = 8
	mesh.rings = 4
	return mesh
