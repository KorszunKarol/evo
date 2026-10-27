class_name CreatureBodyMesh
extends RefCounted

const Morphology := preload("res://scripts/CreatureMorphology.gd")
const REACH := [0.30, 0.30, 0.55, 0.40, 0.40, 0.40]
const HEAD := [Vector3(0.37, 0.64, 0), Vector3(0.37, 0.60, 0), Vector3(0.12, 0.89, 0), Vector3(-0.18, 0.76, 0), Vector3(0.37, 0.76, 0), Vector3(0.37, 0.64, 0)]

var _arrays := {"v": PackedVector3Array(), "n": PackedVector3Array(), "uv": PackedVector2Array(), "uv2": PackedVector2Array(), "c": PackedColorArray(), "i": PackedInt32Array()}
var _round := SphereMesh.new()
var _limb := CylinderMesh.new()

func build(archetype: int) -> ArrayMesh:
	_round.radius = 0.5
	_round.height = 1.0
	_round.radial_segments = 16
	_round.rings = 8
	_limb.height = 1.0
	_limb.top_radius = 0.5
	_limb.bottom_radius = 0.5
	_limb.radial_segments = 10
	_limb.rings = 1
	var reach: float = REACH[archetype]
	var pairs: int = Morphology.LEGS[archetype] / 2
	var head: Vector3 = HEAD[archetype]
	var dorsal := 0.78
	if archetype < 2:
		# Flattened rounded shell, splayed limbs; broad crawler has wider haunches.
		_ellipsoid(Vector3(0, 0.48 if archetype == 0 else 0.46, 0), Vector3(0.96, 0.62 if archetype == 0 else 0.58, 0.96 if archetype == 0 else 0.98), 0)
		dorsal = 0.795 if archetype == 0 else 0.755
	elif archetype == 2:
		_ellipsoid(Vector3(-0.03, 0.66, 0), Vector3(0.42, 0.25, 0.50), 0)
		_ellipsoid(Vector3(0, 0.57, 0), Vector3(0.36, 0.10, 0.68), 0)
		_segment(Vector3(0.02, 0.73, 0), head, 0.14, 0.10, 0)
		dorsal = 0.785
	elif archetype == 3:
		# The shader applies a physical 25-degree lean using each instance's H/L.
		_ellipsoid(Vector3(-0.18, 0.58, 0), Vector3(0.34, 0.25, 0.50), 0)
		_segment(Vector3(-0.18, 0.68, 0), head, 0.15, 0.10, 0)
		_ellipsoid(Vector3(-0.04, 0.43, 0), Vector3(0.35, 0.13, 0.70), 2)
		_segment(Vector3(-0.15, 0.48, 0), Vector3(-0.43, 0.38, 0), 0.23, 0.025, 2)
		dorsal = 0.70
	else:
		var torso_y := 0.59 if archetype == 4 else 0.53
		var torso_h := 0.37 if archetype == 4 else 0.25
		var box := BoxMesh.new()
		box.size = Vector3(0.67, torso_h * 0.72, 0.57)
		_append(box.get_mesh_arrays(), Transform3D(Basis.IDENTITY, Vector3(-0.035, torso_y, 0)), 0, Vector3.ZERO)
		_ellipsoid(Vector3(-0.035, torso_y, 0), Vector3(0.80, torso_h, 0.76), 0)
		for shoulder in [-0.25, 0.25]:
			_ellipsoid(Vector3(shoulder, torso_y, 0), Vector3(0.25, torso_h * 1.05, 0.82), 0)
		_segment(Vector3(0.24, torso_y, 0), head, 0.24, 0.16, 0)
		dorsal = torso_y + torso_h * 0.53
	for pair in pairs:
		var root_x := 0.0 if pairs == 1 else lerpf(0.30, -0.30, float(pair) / (pairs - 1))
		for side in 2:
			var sign_z := -1.0 if side == 0 else 1.0
			var root := Vector3(root_x, reach, sign_z * 0.25)
			var knee := Vector3(root_x - 0.045, reach * 0.50, sign_z * (0.37 if archetype < 2 else 0.27))
			var foot := Vector3(root_x + 0.025, 0.025, sign_z * (0.46 if archetype < 2 else 0.30))
			var part := 10 + pair * 2 + side
			var width := 0.065 if archetype == 2 else (0.15 if archetype == 3 else 0.105)
			_segment(root, knee, width, width * 0.70, part)
			_segment(knee, foot, width * 0.65, width * 0.42, part, 1.0)
			_ellipsoid(knee, Vector3.ONE * width * 0.85, part, 1.0)
			_ellipsoid(foot, Vector3(0.12, 0.05, 0.07), part, 1.0)
		# Plate pairs lie along the dorsal axis; y is their growth pivot.
		var plate_y := dorsal
		if archetype < 2:
			plate_y -= 0.10 * absf(root_x) / 0.30
		for sign_z in [-1.0, 1.0]:
			var pivot := Vector3(-0.18 if archetype == 3 else root_x, plate_y, sign_z * 0.09)
			_ellipsoid(pivot + Vector3(0, 0.02, 0), Vector3(0.21, 0.04, 0.20), 3, 0.0, pivot)
		var spine := CylinderMesh.new()
		spine.height = 0.12
		spine.bottom_radius = 0.045
		spine.top_radius = 0.0
		spine.radial_segments = 8
		var spine_pivot := Vector3(-0.18 if archetype == 3 else root_x, plate_y + 0.035, 0)
		_append(spine.get_mesh_arrays(), Transform3D(Basis.IDENTITY, spine_pivot + Vector3(0, 0.06, 0)), 4, spine_pivot)
	# All head attachments use the same 0.20-envelope rest head, scaled about HEAD.
	_ellipsoid(head, Vector3.ONE * 0.20, 1)
	var muzzle := head + Vector3(0.075, -0.025, 0)
	_ellipsoid(muzzle, Vector3(0.05, 0.075, 0.13), 5, 0.0, muzzle)
	for sign_z in [-1.0, 1.0]:
		var jaw := head + Vector3(0.06, -0.025, sign_z * 0.025)
		_ellipsoid(jaw, Vector3(0.08, 0.065, 0.05), 6, 0.0, jaw)
	for pair in 3:
		for sign_z in [-1.0, 1.0]:
			var eye := head + Vector3(0.065 - pair * 0.04, 0.025, sign_z * 0.085)
			_ellipsoid(eye, Vector3.ONE * 0.032, 7 + pair, 0.0, eye)
	var surface := []
	surface.resize(Mesh.ARRAY_MAX)
	surface[Mesh.ARRAY_VERTEX] = _arrays.v
	surface[Mesh.ARRAY_NORMAL] = _arrays.n
	surface[Mesh.ARRAY_COLOR] = _arrays.c # White vertex colour preserves MultiMesh COLOR.
	surface[Mesh.ARRAY_TEX_UV] = _arrays.uv
	surface[Mesh.ARRAY_TEX_UV2] = _arrays.uv2
	surface[Mesh.ARRAY_INDEX] = _arrays.i
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, surface)
	mesh.custom_aabb = AABB(Vector3(-0.75, 0, -0.55), Vector3(1.5, 1.15, 1.1))
	return mesh

func _ellipsoid(center: Vector3, size: Vector3, part: int, lower: float = 0.0, pivot: Vector3 = Vector3.ZERO) -> void:
	_append(_round.get_mesh_arrays(), Transform3D(Basis.from_scale(size), center), part, pivot, lower)

func _segment(start: Vector3, end: Vector3, start_width: float, end_width: float, part: int, lower: float = 0.0) -> void:
	var direction := end - start
	var y_axis := direction.normalized()
	var x_axis := Vector3.FORWARD.cross(y_axis).normalized()
	var z_axis := x_axis.cross(y_axis).normalized()
	var source := _limb.get_mesh_arrays()
	var verts: PackedVector3Array = source[Mesh.ARRAY_VERTEX]
	for k in verts.size():
		var v := verts[k]
		var width := lerpf(start_width, end_width, v.y + 0.5)
		verts[k] = Vector3(v.x * width, v.y, v.z * width)
	source[Mesh.ARRAY_VERTEX] = verts
	_append(source, Transform3D(Basis(x_axis, y_axis * direction.length(), z_axis), (start + end) * 0.5), part, Vector3.ZERO, lower)

func _append(source: Array, xform: Transform3D, part: int, pivot: Vector3, lower: float = 0.0) -> void:
	var verts: PackedVector3Array = source[Mesh.ARRAY_VERTEX]
	var normals: PackedVector3Array = source[Mesh.ARRAY_NORMAL]
	var indices: PackedInt32Array = source[Mesh.ARRAY_INDEX]
	var normal_basis := xform.basis.inverse().transposed()
	var offset: int = _arrays.v.size()
	for k in verts.size():
		_arrays.v.append(xform * verts[k])
		_arrays.n.append((normal_basis * normals[k]).normalized())
		var centerline := xform * Vector3(0, verts[k].y, 0)
		_arrays.uv.append(Vector2(centerline.x, 0) if part >= 10 else Vector2(pivot.x, pivot.y))
		_arrays.uv2.append(Vector2(part, lower if part >= 10 else pivot.z))
		_arrays.c.append(Color.WHITE)
	for index in indices:
		_arrays.i.append(offset + index)
