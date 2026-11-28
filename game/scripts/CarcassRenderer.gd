class_name CarcassRenderer
extends Node3D
## BiomechanicsV2 carcasses as fallen bodies, from EvolutionSimNode.get_carcass_state(). One MultiMesh;
## each body is sized by the sim's sphere-equivalent radius (0.06 m * cbrt(kg)), so it shrinks
## as mouths and mineralisation take its grams. Presentation only: nothing here reaches the sim.

const SHADER := preload("res://assets/shaders/carcass.gdshader")
const MAX_CARCASSES := 4096
## 12 transform floats + 4 custom floats per instance (MultiMesh TRANSFORM_3D, custom data, no colours).
const BUFFER_STRIDE := 16
const TICKS_PER_SECOND := 60.0
## Hide freshness e-folds over two minutes; CarcassSystem mineralises 1/13 of the grams every
## 30 s, so the mass itself e-folds over ~6.5 min and a body reads dried well before it is gone.
const FRESH_SECONDS := 120.0
## Displayed radius approaches the sim radius at this rate (1/s): bites and decay steps glide.
const SIZE_EASE_RATE := 6.0
## Body semi-axes in units of the sphere-equivalent radius; their product is 1, so the mesh
## keeps the sim's volume. A low, long mound lying on its side.
const SEMI := Vector3(1.75, 0.62, 0.92)
const RINGS := 24
const SIDES := 20

class Body:
	var ground := Vector3.ZERO
	var radius := 0.0
	var target_radius := 0.0
	var initial_grams := 0.0
	var remaining := 1.0
	var freshness := 1.0
	var yaw := 0.0
	var pattern_seed := 0.0
	var seen_tick := -1

var height_sampler: Callable
var material: ShaderMaterial
var instance: MultiMeshInstance3D
var bodies: Dictionary[int, Body] = {}
var _order: Array[Body] = []
var _buffer := PackedFloat32Array()
var _tick := -1
var _settled := true

func setup(sampler: Callable) -> void:
	name = "CarcassRenderer"
	height_sampler = sampler
	material = ShaderMaterial.new()
	material.shader = SHADER
	var multimesh := MultiMesh.new()
	multimesh.transform_format = MultiMesh.TRANSFORM_3D
	multimesh.use_custom_data = true
	multimesh.mesh = build_mesh()
	instance = MultiMeshInstance3D.new()
	instance.name = "CarcassInstances"
	instance.multimesh = multimesh
	instance.material_override = material
	add_child(instance)

## get_carcass_state(): ascending ids, "born_ticks", and stride-6 rows [x, y, z, radius_m, grams, energy].
func apply_state(state: Dictionary) -> void:
	if state.is_empty():
		return
	var tick := int(state.get("tick_count", -1))
	if tick == _tick:
		return
	if tick < _tick:
		bodies.clear()
	_tick = tick
	var ids: PackedInt64Array = state.get("ids", PackedInt64Array())
	var rows: PackedFloat32Array = state.get("state", PackedFloat32Array())
	var born: PackedInt64Array = state.get("born_ticks", PackedInt64Array())
	var stride := int(state.get("stride", 6))
	var count := mini(ids.size(), MAX_CARCASSES)
	if stride < 6 or rows.size() < count * stride:
		count = 0
	_order.clear()
	for i in count:
		var b := i * stride
		var body: Body = bodies.get(ids[i])
		if body == null:
			body = Body.new()
			var h := _hash01(ids[i])
			body.yaw = h * TAU
			body.pattern_seed = fposmod(h * 97.13, 1.0)
			body.radius = rows[b + 3]
			body.initial_grams = rows[b + 4]
			bodies[ids[i]] = body
		# Terrain may arrive after the first carcasses, so the contact point is re-sampled.
		var ground := rows[b + 1]
		if height_sampler.is_valid():
			ground = float(height_sampler.call(rows[b], rows[b + 2]))
		body.ground = Vector3(rows[b], ground, rows[b + 2])
		body.target_radius = rows[b + 3]
		body.initial_grams = maxf(body.initial_grams, rows[b + 4])
		body.remaining = clampf(rows[b + 4] / maxf(body.initial_grams, 1.0), 0.0, 1.0)
		var age_s := 0.0
		if born.size() == ids.size():
			age_s = maxf(0.0, float(tick - born[i]) / TICKS_PER_SECOND)
		body.freshness = exp(-age_s / FRESH_SECONDS)
		body.seen_tick = tick
		_order.append(body)
	var gone: Array[int] = []
	for id: int in bodies:
		if bodies[id].seen_tick != tick:
			gone.append(id)
	for id in gone:
		bodies.erase(id)
	_reserve(_order.size())
	_settled = false
	advance(0.0)

func _process(delta: float) -> void:
	if not _settled:
		advance(delta)

func advance(delta: float) -> void:
	var blend := 1.0 - exp(-SIZE_EASE_RATE * delta)
	var settled := true
	for i in _order.size():
		var body := _order[i]
		body.radius = lerpf(body.radius, body.target_radius, blend)
		if absf(body.radius - body.target_radius) > 1e-5:
			settled = false
		else:
			body.radius = body.target_radius
		_write(i, body)
	_settled = settled
	var multimesh := instance.multimesh
	if not _order.is_empty():
		multimesh.buffer = _buffer
	multimesh.visible_instance_count = _order.size()

func _reserve(count: int) -> void:
	var multimesh := instance.multimesh
	if count <= multimesh.instance_count:
		return
	var capacity := maxi(16, multimesh.instance_count)
	while capacity < count:
		capacity *= 2
	multimesh.instance_count = capacity
	_buffer.resize(capacity * BUFFER_STRIDE)
	_buffer.fill(0.0)

func _write(i: int, body: Body) -> void:
	var s := maxf(body.radius, 0.0)
	var f := Vector3(cos(body.yaw), 0.0, sin(body.yaw)) * s
	var z := Vector3(-f.z, 0.0, f.x)
	var o := i * BUFFER_STRIDE
	_buffer[o] = f.x; _buffer[o + 1] = 0.0; _buffer[o + 2] = z.x; _buffer[o + 3] = body.ground.x
	_buffer[o + 4] = f.y; _buffer[o + 5] = s; _buffer[o + 6] = z.y; _buffer[o + 7] = body.ground.y
	_buffer[o + 8] = f.z; _buffer[o + 9] = 0.0; _buffer[o + 10] = z.z; _buffer[o + 11] = body.ground.z
	_buffer[o + 12] = body.freshness
	_buffer[o + 13] = body.remaining
	_buffer[o + 14] = body.pattern_seed
	_buffer[o + 15] = s

static func _hash01(id: int) -> float:
	var h := (id * 2654435761) & 0xFFFFFFFF
	h = ((h ^ (h >> 16)) * 0x45D9F3B) & 0xFFFFFFFF
	h = h ^ (h >> 16)
	return float(h & 0xFFFFFF) / float(0x1000000)

## Rest surface in radius units: +X toward the head end, +Y up with the belly near Y = 0, Z lateral.
## t runs rear (0) to head (1), angle around the long axis (0 = +Z flank, PI/2 = back).
static func surface(t: float, angle: float) -> Vector3:
	var u := 2.0 * t - 1.0
	var r := pow(maxf(1.0 - u * u, 0.0), 0.45)
	r *= 1.0 + 0.08 * exp(-pow((t - 0.26) / 0.10, 2.0))  # haunch
	r *= 1.0 - 0.30 * smoothstep(0.70, 0.84, t)  # neck
	r += 0.16 * exp(-pow((t - 0.91) / 0.05, 2.0)) * (1.0 - u * u)  # head
	r *= 1.0 + 0.045 * sin(3.0 * angle + 9.0 * t) * sin(PI * t)  # slumped lumps
	var s := sin(angle)
	var lift := s if s >= 0.0 else s + 0.55 * s * s  # belly flattened against the ground
	return Vector3(
		SEMI.x * u,
		SEMI.y * (r * lift + 0.40),
		SEMI.z * r * cos(angle) * (1.0 + 0.08 * (1.0 - s)))

static func build_mesh() -> ArrayMesh:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var uvs := PackedVector2Array()
	var indices := PackedInt32Array()
	const T0 := 0.02
	const T1 := 0.98
	const H := 1e-3
	for ring in RINGS:
		var t := lerpf(T0, T1, float(ring) / float(RINGS - 1))
		for side in SIDES:
			var angle := TAU * float(side) / float(SIDES)
			var p := surface(t, angle)
			var dt := surface(t + H, angle) - surface(t - H, angle)
			var da := surface(t, angle + H) - surface(t, angle - H)
			var n := dt.cross(da).normalized()
			var axis := Vector3(p.x, SEMI.y * 0.40, 0.0)
			if n.dot(p - axis) < 0.0:
				n = -n
			vertices.append(p)
			normals.append(n)
			uvs.append(Vector2(t, float(side) / float(SIDES)))
	var rear := vertices.size()
	vertices.append(Vector3(-SEMI.x, SEMI.y * 0.40, 0.0))
	normals.append(Vector3.LEFT)
	uvs.append(Vector2(0.0, 0.0))
	var head := vertices.size()
	vertices.append(Vector3(SEMI.x, SEMI.y * 0.40, 0.0))
	normals.append(Vector3.RIGHT)
	uvs.append(Vector2(1.0, 0.0))
	for ring in RINGS - 1:
		for side in SIDES:
			var a := ring * SIDES + side
			var b := ring * SIDES + (side + 1) % SIDES
			_triangle(indices, vertices, normals, a, b, a + SIDES)
			_triangle(indices, vertices, normals, b, b + SIDES, a + SIDES)
	var last := (RINGS - 1) * SIDES
	for side in SIDES:
		_triangle(indices, vertices, normals, rear, (side + 1) % SIDES, side)
		_triangle(indices, vertices, normals, head, last + side, last + (side + 1) % SIDES)
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh

## Godot front faces wind clockwise seen from outside: orient each triangle against its normals.
static func _triangle(indices: PackedInt32Array, vertices: PackedVector3Array, normals: PackedVector3Array, a: int, b: int, c: int) -> void:
	var face := (vertices[b] - vertices[a]).cross(vertices[c] - vertices[a])
	if face.dot(normals[a] + normals[b] + normals[c]) > 0.0:
		indices.append_array(PackedInt32Array([a, c, b]))
	else:
		indices.append_array(PackedInt32Array([a, b, c]))
