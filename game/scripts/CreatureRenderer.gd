class_name CreatureRenderer
extends MultiMeshInstance3D

var max_visible: int = 12000
var last_count := -1

func setup(material: Material) -> void:
	name = "CreatureInstances"
	visibility_range_begin = 0.0
	visibility_range_end = 420.0
	visibility_range_end_margin = 36.0
	multimesh = MultiMesh.new()
	multimesh.transform_format = MultiMesh.TRANSFORM_3D
	multimesh.use_colors = true
	multimesh.mesh = make_mesh()
	material_override = material

func apply_buffer(buffer: PackedFloat32Array, changed: bool) -> void:
	var count := buffer.size() / 16
	var count_changed := count != last_count
	if not changed and not count_changed:
		return
	if count_changed:
		multimesh.instance_count = count
		multimesh.visible_instance_count = count
		last_count = count
	if count > 0:
		multimesh.buffer = buffer

func make_mesh() -> Mesh:
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)

	var body_segment := SphereMesh.new()
	body_segment.radius = 0.5
	body_segment.height = 0.72
	body_segment.radial_segments = 8
	body_segment.rings = 4
	append_mesh(tool, body_segment, Vector3(-0.34, 0.0, 0.0), Vector3(0.74, 0.44, 0.52))
	append_mesh(tool, body_segment, Vector3(0.00, 0.01, 0.0), Vector3(0.88, 0.48, 0.58))
	append_mesh(tool, body_segment, Vector3(0.38, 0.05, 0.0), Vector3(0.70, 0.50, 0.54))

	var leg_segment := CylinderMesh.new()
	leg_segment.top_radius = 0.052
	leg_segment.bottom_radius = 0.072
	leg_segment.height = 1.0
	leg_segment.radial_segments = 4
	leg_segment.rings = 1
	for x_offset in [-0.42, 0.0, 0.40]:
		add_leg_pair(tool, leg_segment, x_offset)

	# Short feelers distinguish the front segment from the tail at a distance.
	append_segment(tool, leg_segment, Vector3(0.61, 0.10, -0.14), Vector3(0.82, 0.40, -0.30))
	append_segment(tool, leg_segment, Vector3(0.61, 0.10, 0.14), Vector3(0.82, 0.40, 0.30))

	return tool.commit()

func append_mesh(tool: SurfaceTool, mesh: Mesh, position: Vector3, scale: Vector3) -> void:
	tool.append_from(mesh, 0, Transform3D(Basis.from_scale(scale), position))

func add_leg_pair(tool: SurfaceTool, leg_mesh: Mesh, x_offset: float) -> void:
	append_segment(
		tool,
		leg_mesh,
		Vector3(x_offset, -0.08, -0.27),
		Vector3(x_offset + 0.15, -1.04, -0.70)
	)
	append_segment(
		tool,
		leg_mesh,
		Vector3(x_offset, -0.08, 0.27),
		Vector3(x_offset + 0.15, -1.04, 0.70)
	)

func append_segment(tool: SurfaceTool, mesh: Mesh, start: Vector3, end: Vector3) -> void:
	var direction := end - start
	var length := direction.length()
	if length < 0.0001:
		return
	var y_axis := direction / length
	var x_axis := Vector3.FORWARD.cross(y_axis)
	if x_axis.length_squared() < 0.0001:
		x_axis = Vector3.RIGHT
	else:
		x_axis = x_axis.normalized()
	var z_axis := x_axis.cross(y_axis).normalized()
	var basis := Basis(x_axis, y_axis, z_axis).scaled(Vector3(1.0, length, 1.0))
	tool.append_from(mesh, 0, Transform3D(basis, (start + end) * 0.5))
