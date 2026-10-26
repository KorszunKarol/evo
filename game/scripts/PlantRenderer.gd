class_name PlantRenderer
extends MultiMeshInstance3D

var max_visible: int = 30000
var last_count := -1

func setup(material: Material) -> void:
	name = "PlantInstances"
	visibility_range_begin = 0.0
	visibility_range_end = 260.0
	visibility_range_end_margin = 24.0
	multimesh = MultiMesh.new()
	multimesh.transform_format = MultiMesh.TRANSFORM_3D
	multimesh.use_colors = false
	multimesh.mesh = make_mesh()
	material_override = material

func apply_buffer(buffer: PackedFloat32Array, changed: bool) -> void:
	var count := buffer.size() / 12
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

	# The native transform controls size and placement. These crossed blades
	# give each real plant a visible, low-poly marsh-grass silhouette.
	add_blade(tool, Vector3.ZERO, Vector3(0.08, 0.80, 0.03), Vector3(0.48, 2.25, 0.14), 0.23)
	add_blade(tool, Vector3.ZERO, Vector3(-0.12, 0.92, 0.04), Vector3(-0.42, 2.05, 0.17), 0.25)
	add_blade(tool, Vector3.ZERO, Vector3(0.02, 0.98, -0.10), Vector3(0.10, 2.42, -0.34), 0.22)
	add_blade(tool, Vector3.ZERO, Vector3(-0.06, 0.76, -0.10), Vector3(-0.35, 1.86, -0.31), 0.26)
	add_blade(tool, Vector3.ZERO, Vector3(0.00, 1.12, 0.00), Vector3(0.03, 2.82, -0.02), 0.16)

	tool.generate_normals()
	return tool.commit()

func add_blade(
	tool: SurfaceTool,
	base: Vector3,
	bend: Vector3,
	tip: Vector3,
	half_width: float
) -> void:
	var rise := tip - base
	var side := Vector3(-rise.z, 0.0, rise.x).normalized()
	if side.length_squared() < 0.0001:
		side = Vector3.RIGHT
	side *= half_width
	var base_left := base - side * 0.65
	var base_right := base + side * 0.65
	var bend_left := bend - side
	var bend_right := bend + side
	var tip_left := tip - side * 0.22
	var tip_right := tip + side * 0.22
	add_quad(tool, base_left, base_right, bend_right, bend_left)
	add_quad(tool, bend_left, bend_right, tip_right, tip_left)

func add_quad(tool: SurfaceTool, a: Vector3, b: Vector3, c: Vector3, d: Vector3) -> void:
	tool.add_vertex(a)
	tool.add_vertex(b)
	tool.add_vertex(c)
	tool.add_vertex(a)
	tool.add_vertex(c)
	tool.add_vertex(d)
