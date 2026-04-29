class_name CreatureRenderer
extends MultiMeshInstance3D

var max_visible: int = 12000
var _last_count := -1

func setup(material: Material) -> void:
	name = "CreatureInstances"
	multimesh = MultiMesh.new()
	multimesh.transform_format = MultiMesh.TRANSFORM_3D
	multimesh.use_colors = true
	multimesh.mesh = _make_mesh()
	material_override = material

func apply_buffer(buffer: PackedFloat32Array, changed: bool) -> void:
	var count := buffer.size() / 16
	if not changed and count == _last_count:
		return
	multimesh.instance_count = count
	multimesh.visible_instance_count = count
	_last_count = count
	if count > 0:
		multimesh.buffer = buffer

func _make_mesh() -> Mesh:
	var mesh := SphereMesh.new()
	mesh.radius = 0.5
	mesh.height = 0.8
	mesh.radial_segments = 12
	mesh.rings = 6
	return mesh
