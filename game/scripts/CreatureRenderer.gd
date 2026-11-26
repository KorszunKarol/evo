class_name CreatureRenderer
extends Node3D
## Snapshot-only presentation. Stable IDs associate poses; they never select appearance.

const Morphology := preload("res://scripts/CreatureMorphology.gd")
const BodyMesh := preload("res://scripts/CreatureBodyMesh.gd")
const BUFFER_STRIDE := 20
## Per-instance trait texels (RGBA32F), indexed by INSTANCE_ID in creature_coat.gdshader:
## texel 0 = BiomechanicsV2 metres (shell, limb radius, mouth, eye), texel 1 = RawOpticsV1 genes.
const TRAIT_TEXELS := 2
const TRAIT_ROW_INSTANCES := 256
## Object-space thigh radius and mouth half-width the SDF baker uses per archetype
## (creature_sdf_baker.cpp); the shader scales them to the BiomechanicsV2 metres.
const LEG_RADIUS := [0.048, 0.048, 0.040, 0.075, 0.048, 0.048]
const MOUTH_HALF_WIDTH := [0.068, 0.068, 0.045, 0.068, 0.068, 0.068]
const Tuning := preload("res://scripts/VisualTuning.gd")

class Track:
	var prev_pos := Vector3.ZERO
	var target_pos := Vector3.ZERO
	var pos := Vector3.ZERO
	var prev_yaw := 0.0
	var target_yaw := 0.0
	var yaw := 0.0
	var speed := 0.0
	var snapshot_speed: float = 0.0
	var phase := 0.0
	var amount: float = 0.0
	var dims := Vector3.ONE
	var visual: Dictionary
	var coat := Color.WHITE
	var body_v2 := Vector4.ZERO
	var optics := Vector4.ZERO
	var seen_seq := -1

class Bucket:
	var instance := MultiMeshInstance3D.new()
	var buffer := PackedFloat32Array()
	var count := 0
	var capacity := 0
	var traits := PackedFloat32Array()
	var uploaded := PackedFloat32Array()
	var traits_texture: ImageTexture
	var material: ShaderMaterial

var max_visible := 12000
var tracks: Dictionary[int, Track] = {}
var slots: Dictionary[int, Vector2i] = {}
var _retired := PackedInt64Array()
var buckets: Array[Bucket] = []
var _active: Array[Track] = []
var _snapshot_seq := -1
var _sim_time := -1.0
var _sim_interval := Tuning.FIXED_TICK_SECONDS
var _arrival := 0.0
var _display_interval := Tuning.DEFAULT_DISPLAY_INTERVAL_SECONDS
var _interpolation := 1.0

func setup() -> void:
	_retired.resize(max_visible)
	name = "CreatureInstances"
	for archetype in 6:
		var bucket := Bucket.new()
		bucket.instance.name = Morphology.NAMES[archetype]
		var mm := MultiMesh.new()
		mm.transform_format = MultiMesh.TRANSFORM_3D
		mm.use_colors = true
		mm.use_custom_data = true
		mm.mesh = BodyMesh.new().build(archetype)
		bucket.instance.multimesh = mm
		var material := ShaderMaterial.new()
		material.shader = preload("res://assets/shaders/creature_coat.gdshader")
		material.set_shader_parameter("gait_type", Morphology.GAITS[archetype])
		material.set_shader_parameter("leg_reach", BodyMesh.REACH[archetype])
		material.set_shader_parameter("duty_factor", 0.75 if archetype == 1 else (0.50 if archetype == 3 else 0.60))
		material.set_shader_parameter("head_pivot", mm.mesh.get_meta("head_pivot"))
		material.set_shader_parameter("bone_pivots", mm.mesh.get_meta("bone_pivots"))
		material.set_shader_parameter("feet", mm.mesh.get_meta("feet"))
		material.set_shader_parameter("capsule_head", archetype == 2 or archetype == 3)
		material.set_shader_parameter("upright_lean", tan(deg_to_rad(25.0)) if archetype == 3 else 0.0)
		material.set_shader_parameter("leg_radius", LEG_RADIUS[archetype])
		material.set_shader_parameter("mouth_half_width", MOUTH_HALF_WIDTH[archetype])
		bucket.instance.material_override = material
		bucket.material = material
		buckets.append(bucket)
		add_child(bucket.instance)
		_reserve(bucket, 64)

func _reserve(bucket: Bucket, count: int) -> void:
	if count <= bucket.capacity:
		return
	bucket.capacity = maxi(Tuning.INITIAL_BATCH_CAPACITY, bucket.capacity)
	while bucket.capacity < count:
		bucket.capacity *= 2
	bucket.buffer.resize(bucket.capacity * BUFFER_STRIDE)
	bucket.instance.multimesh.instance_count = bucket.capacity
	bucket.instance.multimesh.visible_instance_count = 0
	bucket.traits.resize(_trait_rows(bucket.capacity) * TRAIT_ROW_INSTANCES * TRAIT_TEXELS * 4)
	bucket.traits.fill(0.0)
	bucket.uploaded = PackedFloat32Array()
	bucket.traits_texture = null

static func _trait_rows(capacity: int) -> int:
	return maxi(1, ceili(float(capacity) / TRAIT_ROW_INSTANCES))

## Uploads only when the slot contents changed; a stationary population re-reads identical bits.
func _upload_traits(bucket: Bucket) -> void:
	if bucket.traits == bucket.uploaded:
		return
	var rows := _trait_rows(bucket.capacity)
	var image := Image.create_from_data(TRAIT_ROW_INSTANCES * TRAIT_TEXELS, rows, false, Image.FORMAT_RGBAF, bucket.traits.to_byte_array())
	if bucket.traits_texture == null:
		bucket.traits_texture = ImageTexture.create_from_image(image)
		bucket.material.set_shader_parameter("instance_traits", bucket.traits_texture)
	else:
		bucket.traits_texture.update(image)
	bucket.uploaded = bucket.traits.duplicate()

func apply_motion_state(state: Dictionary) -> void:
	var seq := int(state.get("snapshot_seq", -1))
	if seq == _snapshot_seq:
		return
	var sim_time := float(state.get("sim_time", 0.0))
	var reset := seq < _snapshot_seq or sim_time < _sim_time
	if reset:
		tracks.clear()
	var now := Time.get_ticks_usec() / 1000000.0
	if _arrival > 0.0:
		_display_interval = clampf(now - _arrival, Tuning.MIN_DISPLAY_INTERVAL_SECONDS, Tuning.MAX_DISPLAY_INTERVAL_SECONDS)
	_arrival = now
	_sim_interval = maxf(sim_time - _sim_time, Tuning.FIXED_TICK_SECONDS) if _sim_time >= 0.0 and not reset else Tuning.FIXED_TICK_SECONDS
	_sim_time = sim_time
	_snapshot_seq = seq
	_interpolation = 0.0
	var ids: PackedInt64Array = state["ids"]
	var rows: PackedFloat32Array = state["state"]
	var stride := int(state["stride"])
	_active.clear()
	slots.clear()
	for bucket in buckets:
		bucket.count = 0
	for i in mini(ids.size(), max_visible):
		var base := i * stride
		var feet := Vector3(rows[base], rows[base + 1], rows[base + 2])
		var yaw := atan2(rows[base + 4], rows[base + 3])
		var track: Track = tracks.get(ids[i])
		if track == null:
			track = Track.new()
			track.pos = feet
			track.target_pos = feet
			track.yaw = yaw
			tracks[ids[i]] = track
		track.dims = Vector3(rows[base + 12], rows[base + 13], rows[base + 14])
		# A discontinuity is a teleport, never a many-metre stride.
		var teleport: bool = track.pos.distance_to(feet) > maxf(Tuning.TELEPORT_MIN_METRES, track.dims.x * Tuning.TELEPORT_BODY_LENGTHS)
		if teleport:
			track.pos = feet
			track.phase = 0.0
		track.snapshot_speed = 0.0 if teleport else Vector2(feet.x - track.target_pos.x, feet.z - track.target_pos.z).length() / _sim_interval
		track.prev_pos = track.pos
		track.prev_yaw = track.yaw
		track.target_pos = feet
		track.target_yaw = yaw
		track.visual = Morphology.visual_for(rows, base)
		track.coat = Morphology.energy_coat(track.visual.coat, rows[base + 8])
		track.body_v2 = Morphology.body_v2_for(rows, base, stride)
		track.optics = Morphology.optics_for(rows, base, stride)
		track.seen_seq = seq
		_active.append(track)
		var bucket: Bucket = buckets[track.visual.archetype]
		slots[ids[i]] = Vector2i(track.visual.archetype, bucket.count)
		bucket.count += 1
	var retired_count: int = 0
	for id: int in tracks:
		if tracks[id].seen_seq != seq:
			_retired[retired_count] = id
			retired_count += 1
	for index in retired_count:
		tracks.erase(_retired[index])
	for bucket in buckets:
		_reserve(bucket, bucket.count)
		bucket.count = 0
	# Slot order matches advance(): _active order within each archetype bucket.
	for track in _active:
		var bucket := buckets[track.visual.archetype]
		var t := bucket.count * TRAIT_TEXELS * 4
		bucket.traits[t] = track.body_v2.x; bucket.traits[t + 1] = track.body_v2.y
		bucket.traits[t + 2] = track.body_v2.z; bucket.traits[t + 3] = track.body_v2.w
		bucket.traits[t + 4] = track.optics.x; bucket.traits[t + 5] = track.optics.y
		bucket.traits[t + 6] = track.optics.z; bucket.traits[t + 7] = track.optics.w
		bucket.count += 1
	for bucket in buckets:
		_upload_traits(bucket)
	# Upload initialized slots before any membership becomes visible.
	advance(0.0)

func advance(delta: float, paused: bool = false) -> void:
	var previous_alpha := _interpolation
	_interpolation = 1.0 if paused else minf(1.0, _interpolation + delta / _display_interval)
	var sim_delta := (_interpolation - previous_alpha) * _sim_interval
	for bucket in buckets:
		bucket.count = 0
	for track in _active:
		var next_pos := track.prev_pos.lerp(track.target_pos, _interpolation)
		var distance := Vector2(next_pos.x - track.pos.x, next_pos.z - track.pos.z).length()
		track.pos = next_pos
		track.yaw = lerp_angle(track.prev_yaw, track.target_yaw, _interpolation)
		track.speed = track.snapshot_speed if sim_delta > 0.0 else 0.0
		track.phase = fposmod(track.phase + distance / (Tuning.STRIDE_BODY_LENGTHS * track.dims.x) * TAU, TAU)
		if not paused or sim_delta > 0.0:
			track.amount = clampf(track.speed / track.dims.x, 0.0, 1.0)
		var bucket := buckets[track.visual.archetype]
		_write_instance(bucket, track, track.amount)
		bucket.count += 1
	for bucket in buckets:
		if bucket.count > 0:
			bucket.instance.multimesh.buffer = bucket.buffer
		bucket.instance.multimesh.visible_instance_count = bucket.count

func track_position(id: int) -> Vector3:
	var track: Track = tracks.get(id)
	return track.pos if track != null else Vector3.INF

func track_dims(id: int) -> Vector3:
	var track: Track = tracks.get(id)
	return track.dims if track != null else Vector3.ONE

func track_forward(id: int) -> Vector3:
	var track: Track = tracks.get(id)
	return Vector3(cos(track.yaw), 0, sin(track.yaw)) if track != null else Vector3.RIGHT

func _write_instance(bucket: Bucket, track: Track, amount: float) -> void:
	var f := Vector3(cos(track.yaw), 0, sin(track.yaw))
	var x := f * track.dims.x
	var y := Vector3.UP * track.dims.y
	var z := Vector3(-f.z, 0, f.x) * track.dims.z
	var b := bucket.count * BUFFER_STRIDE
	bucket.buffer[b] = x.x; bucket.buffer[b + 1] = y.x; bucket.buffer[b + 2] = z.x; bucket.buffer[b + 3] = track.pos.x
	bucket.buffer[b + 4] = x.y; bucket.buffer[b + 5] = y.y; bucket.buffer[b + 6] = z.y; bucket.buffer[b + 7] = track.pos.y
	bucket.buffer[b + 8] = x.z; bucket.buffer[b + 9] = y.z; bucket.buffer[b + 10] = z.z; bucket.buffer[b + 11] = track.pos.z
	bucket.buffer[b + 12] = track.coat.r; bucket.buffer[b + 13] = track.coat.g; bucket.buffer[b + 14] = track.coat.b; bucket.buffer[b + 15] = 1.0
	bucket.buffer[b + 16] = track.phase
	bucket.buffer[b + 17] = amount
	bucket.buffer[b + 18] = track.visual.density_D
	bucket.buffer[b + 19] = track.visual.brain_B * 0.999 + 2.0 * track.visual.diet
