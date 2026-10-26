class_name CreatureRenderer
extends MultiMeshInstance3D

var max_visible: int = 12000
var last_count := -1

func setup(material: Material) -> void:
	name = "CreatureInstances"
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

	# A single combined mesh keeps the renderer batched, while the silhouette reads
	# as a small grazing animal instead of a stack of debug primitives.
	var body := SphereMesh.new()
	body.radius = 0.5
	body.height = 1.0
	body.radial_segments = 10
	body.rings = 5
	append_mesh(tool, body, Vector3(-0.18, 0.22, 0.0), Vector3(1.18, 0.66, 0.70))
	append_mesh(tool, body, Vector3(-0.68, 0.18, 0.0), Vector3(0.72, 0.55, 0.58))
	append_mesh(tool, body, Vector3(0.42, 0.28, 0.0), Vector3(0.72, 0.62, 0.64))

	# Sloped neck, head and muzzle establish a clear forward-facing profile.
	append_mesh(tool, body, Vector3(0.70, 0.50, 0.0), Vector3(0.42, 0.54, 0.45))
	append_mesh(tool, body, Vector3(0.98, 0.72, 0.0), Vector3(0.43, 0.36, 0.36))
	append_mesh(tool, body, Vector3(1.27, 0.64, 0.0), Vector3(0.30, 0.23, 0.27))

	var ear := CylinderMesh.new()
	ear.top_radius = 0.025
	ear.bottom_radius = 0.16
	ear.height = 0.34
	ear.radial_segments = 6
	append_mesh(tool, ear, Vector3(0.89, 1.04, -0.21), Vector3(0.72, 0.85, 0.62))
	append_mesh(tool, ear, Vector3(0.89, 1.04, 0.21), Vector3(0.72, 0.85, 0.62))

	# Four bent legs and small hooves give the body believable contact points.
	var leg_segment := CylinderMesh.new()
	leg_segment.top_radius = 0.085
	leg_segment.bottom_radius = 0.12
	leg_segment.height = 1.0
	leg_segment.radial_segments = 6
	leg_segment.rings = 1
	for x_offset in [-0.50, 0.38]:
		add_leg_pair(tool, leg_segment, x_offset)
		append_mesh(tool, body, Vector3(x_offset + 0.14, -1.23, -0.30), Vector3(0.17, 0.10, 0.13))
		append_mesh(tool, body, Vector3(x_offset + 0.14, -1.23, 0.30), Vector3(0.17, 0.10, 0.13))

	# A raised, tapered tail completes the rear silhouette.
	append_segment(tool, leg_segment, Vector3(-0.84, 0.33, 0.0), Vector3(-1.20, 0.68, 0.0))
	append_segment(tool, leg_segment, Vector3(-1.17, 0.66, 0.0), Vector3(-1.42, 0.52, 0.0))

	# Tiny eye volumes are picked out by the material shader using their local
	# coordinates, avoiding a second material or a per-instance node.
	append_mesh(tool, body, Vector3(1.20, 0.79, -0.27), Vector3(0.055, 0.055, 0.055))
	append_mesh(tool, body, Vector3(1.20, 0.79, 0.27), Vector3(0.055, 0.055, 0.055))

	return tool.commit()

func append_mesh(tool: SurfaceTool, mesh: Mesh, position: Vector3, scale: Vector3) -> void:
	tool.append_from(mesh, 0, Transform3D(Basis.from_scale(scale), position))

func add_leg_pair(tool: SurfaceTool, leg_mesh: Mesh, x_offset: float) -> void:
	append_segment(
		tool,
		leg_mesh,
		Vector3(x_offset, 0.12, -0.34),
		Vector3(x_offset + 0.12, -0.54, -0.34)
	)
	append_segment(
		tool,
		leg_mesh,
		Vector3(x_offset + 0.12, -0.54, -0.34),
		Vector3(x_offset + 0.14, -1.22, -0.30)
	)
	append_segment(
		tool,
		leg_mesh,
		Vector3(x_offset, 0.12, 0.34),
		Vector3(x_offset + 0.12, -0.54, 0.34)
	)
	append_segment(
		tool,
		leg_mesh,
		Vector3(x_offset + 0.12, -0.54, 0.34),
		Vector3(x_offset + 0.14, -1.22, 0.30)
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
