class_name CreatureRenderer
extends MultiMeshInstance3D
## Batched creature presentation.
##
## Animated mode keeps one display track per stable ID, interpolates between the
## two most recent snapshots at display frame rate, and drives a procedural gait
## in creature_coat.gdshader through per-instance custom data. All motion comes
## from snapshot state; nothing here feeds back into the simulation.
## Legacy mode accepts the native transform buffer used by the main viewer.

const MOTION_STRIDE := 15
const BUFFER_STRIDE := 20
## Display-only turn smoothing; the simulated heading remains authoritative.
const MAX_DISPLAY_TURN_RATE := 7.0
## Must match COATS in creature_coat.gdshader.
const COAT_COUNT := 8

class Track:
	var prev_pos := Vector3.ZERO
	var target_pos := Vector3.ZERO
	var pos := Vector3.ZERO
	var prev_yaw := 0.0
	var target_yaw := 0.0
	var yaw := 0.0
	var speed := 0.0
	var phase := 0.0
	var dims := Vector3.ONE
	var energy := 1.0
	var coat_code := 0.0

var max_visible: int = 12000
var last_count := -1
var animated := false
var tracks := {}
var _snapshot_seq := -1
var _last_arrival := -1.0
var _snapshot_interval := 0.05
var _buffer := PackedFloat32Array()

func setup(material: Material, animated_mode: bool = false) -> void:
	name = "CreatureInstances"
	animated = animated_mode
	multimesh = MultiMesh.new()
	multimesh.transform_format = MultiMesh.TRANSFORM_3D
	multimesh.use_colors = true
	multimesh.use_custom_data = animated
	multimesh.mesh = make_animated_mesh() if animated else make_mesh()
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

## Ingests a get_creature_motion_state() result. Tracks restart from their
## currently displayed pose so a new snapshot never pops the creature.
func apply_motion_state(state: Dictionary) -> void:
	var seq := int(state.get("snapshot_seq", -1))
	if seq == _snapshot_seq:
		return
	_snapshot_seq = seq
	var now := Time.get_ticks_usec() / 1000000.0
	if _last_arrival >= 0.0:
		_snapshot_interval = lerpf(_snapshot_interval, clampf(now - _last_arrival, 0.016, 0.5), 0.25)
	_last_arrival = now
	var ids: PackedInt64Array = state.get("ids", PackedInt64Array())
	var rows: PackedFloat32Array = state.get("state", PackedFloat32Array())
	var seen := {}
	for i in mini(ids.size(), max_visible):
		var base := i * MOTION_STRIDE
		var id := ids[i]
		seen[id] = true
		var feet := Vector3(rows[base], rows[base + 1], rows[base + 2])
		var yaw := atan2(rows[base + 4], rows[base + 3])
		var track: Track = tracks.get(id)
		if track == null:
			track = Track.new()
			track.pos = feet
			track.yaw = yaw
			track.phase = fposmod(float(id) * 2.39996, TAU)
			# Coat and pattern follow species; the fraction varies individuals.
			var species_hash := (int(rows[base + 10]) * 2654435761) & 0x7fffffff
			var coat := species_hash % COAT_COUNT
			var pattern := (species_hash >> 8) % 3
			track.coat_code = float(coat * 3 + pattern) + fposmod(float(id) * 0.6180339, 0.97)
			tracks[id] = track
		track.prev_pos = track.pos
		track.prev_yaw = track.yaw
		track.target_pos = feet
		track.target_yaw = yaw
		track.energy = clampf(rows[base + 8], 0.0, 1.0)
		track.dims = _body_dims(rows[base + 7], rows[base + 12], rows[base + 13], rows[base + 14])
	for id in tracks.keys():
		if not seen.has(id):
			tracks.erase(id)

## Advances display interpolation and gait, then uploads one batched buffer.
func advance(delta: float) -> void:
	if not animated:
		return
	var now := Time.get_ticks_usec() / 1000000.0
	var alpha := clampf((now - _last_arrival) / maxf(_snapshot_interval, 0.001), 0.0, 1.0)
	var count := tracks.size()
	if count != last_count:
		multimesh.instance_count = count
		multimesh.visible_instance_count = count
		_buffer.resize(count * BUFFER_STRIDE)
		last_count = count
	if count == 0:
		return
	var speed_blend := 1.0 - exp(-delta * 8.0)
	var i := 0
	for track: Track in tracks.values():
		var next_pos := track.prev_pos.lerp(track.target_pos, alpha)
		var moved := Vector2(next_pos.x - track.pos.x, next_pos.z - track.pos.z).length()
		track.pos = next_pos
		var goal_yaw := lerp_angle(track.prev_yaw, track.target_yaw, alpha)
		var turn := wrapf(goal_yaw - track.yaw, -PI, PI)
		track.yaw += clampf(turn, -MAX_DISPLAY_TURN_RATE * delta, MAX_DISPLAY_TURN_RATE * delta)
		track.speed = lerpf(track.speed, moved / maxf(delta, 0.0001), speed_blend)
		var stride := maxf(0.9 * track.dims.x, 0.2)
		track.phase = fposmod(track.phase + track.speed * delta / stride * TAU, TAU)
		var gait := smoothstep(0.03, 0.8 * track.dims.x, track.speed)
		_write_instance(i, track, gait)
		i += 1
	multimesh.buffer = _buffer

func track_position(id: int) -> Vector3:
	var track: Track = tracks.get(id)
	return track.pos if track != null else Vector3.INF

func track_dims(id: int) -> Vector3:
	var track: Track = tracks.get(id)
	return track.dims if track != null else Vector3.ONE

func track_forward(id: int) -> Vector3:
	var track: Track = tracks.get(id)
	return Vector3(cos(track.yaw), 0.0, sin(track.yaw)) if track != null else Vector3.FORWARD

func _body_dims(growth: float, length: float, height: float, width: float) -> Vector3:
	# Genome collider extents set proportions; aspect limits keep extreme genomes
	# readable as animals instead of slabs.
	var h := maxf(height, 0.2)
	var l := clampf(length, h * 0.9, h * 2.2)
	var w := clampf(width, h * 0.45, h * 1.0)
	return Vector3(l, h, w) * clampf(growth, 0.35, 3.0)

func _write_instance(i: int, track: Track, gait: float) -> void:
	var f := Vector3(cos(track.yaw), 0.0, sin(track.yaw))
	var x := f * track.dims.x
	var y := Vector3.UP * track.dims.y
	var z := Vector3(-f.z, 0.0, f.x) * track.dims.z
	var b := i * BUFFER_STRIDE
	_buffer[b + 0] = x.x; _buffer[b + 1] = y.x; _buffer[b + 2] = z.x; _buffer[b + 3] = track.pos.x
	_buffer[b + 4] = x.y; _buffer[b + 5] = y.y; _buffer[b + 6] = z.y; _buffer[b + 7] = track.pos.y
	_buffer[b + 8] = x.z; _buffer[b + 9] = y.z; _buffer[b + 10] = z.z; _buffer[b + 11] = track.pos.z
	_buffer[b + 12] = 1.0; _buffer[b + 13] = 1.0; _buffer[b + 14] = 1.0; _buffer[b + 15] = 1.0
	_buffer[b + 16] = track.phase
	_buffer[b + 17] = gait
	_buffer[b + 18] = track.energy
	_buffer[b + 19] = track.coat_code

# Animated body in normalised units: feet at the origin, +X forward, torso length
# and height ~1. UV2.x tags the part (0 torso, 1 head and neck, 2 tail, 4 eyes,
# 10-13 legs FL/FR/BL/BR); UV2.y marks the lower leg below the knee.
func make_animated_mesh() -> ArrayMesh:
	var sphere := SphereMesh.new()
	sphere.radius = 0.5
	sphere.height = 1.0
	sphere.radial_segments = 18
	sphere.rings = 10
	var limb := CylinderMesh.new()
	limb.top_radius = 0.5
	limb.bottom_radius = 0.5
	limb.height = 1.0
	limb.radial_segments = 10
	limb.rings = 1
	var arrays := { "v": PackedVector3Array(), "n": PackedVector3Array(), "uv2": PackedVector2Array(), "i": PackedInt32Array() }

	var capsule := CapsuleMesh.new()
	capsule.radius = 0.5
	capsule.height = 2.0
	capsule.radial_segments = 20
	capsule.rings = 8
	# One smooth torso: the capsule's long Y axis becomes body length on X.
	_append_arrays(arrays, capsule.get_mesh_arrays(), Transform3D(Basis(Vector3(0.0, 0.40, 0.0), Vector3(0.56, 0.0, 0.0), Vector3(0.0, 0.0, -0.48)), Vector3(0.0, 0.63, 0.0)), 0.0, 0.0)
	_add_segment(arrays, limb, Vector3(0.40, 0.68, 0.0), Vector3(0.60, 0.90, 0.0), 0.22, 0.13, 1.0)
	_add_ellipsoid(arrays, sphere, Vector3(0.70, 0.92, 0.0), Vector3(0.30, 0.18, 0.17), 1.0)
	_add_ellipsoid(arrays, sphere, Vector3(0.83, 0.87, 0.0), Vector3(0.15, 0.11, 0.12), 1.0)
	for side: float in [-1.0, 1.0]:
		_add_ellipsoid(arrays, sphere, Vector3(0.63, 1.01, 0.07 * side), Vector3(0.05, 0.12, 0.07), 1.0)
		_add_ellipsoid(arrays, sphere, Vector3(0.75, 0.95, 0.075 * side), Vector3(0.035, 0.035, 0.035), 4.0)
	_add_segment(arrays, limb, Vector3(-0.52, 0.72, 0.0), Vector3(-0.66, 0.58, 0.0), 0.07, 0.05, 2.0)
	_add_segment(arrays, limb, Vector3(-0.66, 0.58, 0.0), Vector3(-0.70, 0.44, 0.0), 0.05, 0.03, 2.0)

	var leg_part := 10.0
	for hip_x: float in [0.30, -0.30]:
		var hock := 0.04 if hip_x > 0.0 else -0.06
		for side: float in [-1.0, 1.0]:
			var z := 0.17 * side
			var hip := Vector3(hip_x, 0.56, z)
			var knee := Vector3(hip_x + hock, 0.28, z)
			var foot := Vector3(hip_x, 0.03, z)
			_add_segment(arrays, limb, hip, knee, 0.15, 0.09, leg_part, 0.0)
			_add_segment(arrays, limb, knee, foot, 0.08, 0.06, leg_part, 1.0)
			# Joint cap pivots with the lower leg, hiding the seam when the knee bends.
			_add_ellipsoid(arrays, sphere, knee, Vector3(0.10, 0.10, 0.10), leg_part, 1.0)
			_add_ellipsoid(arrays, sphere, foot + Vector3(0.015, 0.0, 0.0), Vector3(0.10, 0.06, 0.08), leg_part, 1.0)
			leg_part += 1.0

	var surface := []
	surface.resize(Mesh.ARRAY_MAX)
	surface[Mesh.ARRAY_VERTEX] = arrays.v
	surface[Mesh.ARRAY_NORMAL] = arrays.n
	surface[Mesh.ARRAY_TEX_UV2] = arrays.uv2
	surface[Mesh.ARRAY_INDEX] = arrays.i
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, surface)
	# Animated legs and bob leave the static bounds; pad to avoid culling pops.
	mesh.custom_aabb = AABB(Vector3(-1.0, -0.2, -0.7), Vector3(2.2, 1.6, 1.4))
	return mesh

func _add_ellipsoid(arrays: Dictionary, mesh: PrimitiveMesh, center: Vector3, size: Vector3, part: float, lower: float = 0.0) -> void:
	_append_arrays(arrays, mesh.get_mesh_arrays(), Transform3D(Basis.from_scale(size), center), part, lower)

func _add_segment(arrays: Dictionary, mesh: PrimitiveMesh, start: Vector3, end: Vector3, start_width: float, end_width: float, part: float, lower: float = 0.0) -> void:
	var direction := end - start
	var length := direction.length()
	if length < 0.0001:
		return
	var y_axis := direction / length
	var x_axis := Vector3.FORWARD.cross(y_axis)
	x_axis = Vector3.RIGHT if x_axis.length_squared() < 0.0001 else x_axis.normalized()
	var z_axis := x_axis.cross(y_axis).normalized()
	# The unit cylinder runs -0.5..0.5 on Y; taper its rings from start to end.
	var source := mesh.get_mesh_arrays()
	var verts: PackedVector3Array = source[Mesh.ARRAY_VERTEX]
	for k in verts.size():
		var v := verts[k]
		var width := lerpf(start_width, end_width, v.y + 0.5)
		verts[k] = Vector3(v.x * width, v.y, v.z * width)
	source[Mesh.ARRAY_VERTEX] = verts
	_append_arrays(arrays, source, Transform3D(Basis(x_axis, y_axis * length, z_axis), (start + end) * 0.5), part, lower)

func _append_arrays(arrays: Dictionary, source: Array, xform: Transform3D, part: float, lower: float) -> void:
	var verts: PackedVector3Array = source[Mesh.ARRAY_VERTEX]
	var normals: PackedVector3Array = source[Mesh.ARRAY_NORMAL]
	var indices: PackedInt32Array = source[Mesh.ARRAY_INDEX]
	var normal_basis := xform.basis.inverse().transposed()
	var offset: int = arrays.v.size()
	for k in verts.size():
		arrays.v.append(xform * verts[k])
		arrays.n.append((normal_basis * normals[k]).normalized())
		arrays.uv2.append(Vector2(part, lower))
	for index in indices:
		arrays.i.append(offset + index)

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
