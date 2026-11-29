class_name CreatureRenderer
extends Node3D
## Snapshot-only presentation. Stable IDs associate poses; genome plans select analytical meshes.

const Morphology := preload("res://scripts/CreatureMorphology.gd")
const BodyMesh := preload("res://scripts/CreatureBodyMesh.gd")
const PLAN_SHADER := preload("res://assets/shaders/creature_plan.gdshader")
const LEGACY_SHADER := preload("res://assets/shaders/creature_coat.gdshader")
const PLAN_BAKER_CLASS := &"CreaturePlanMeshBaker"
const BUFFER_STRIDE := 20
const PLAN_STRIDE_MIN := 80
## Rows from 84 floats on carry observed behaviour at 80..83 (bite, attack, courtship, yaw rate).
const BEHAVIOUR_STRIDE_MIN := 84
## Rows from 88 floats on carry the plan expression at 84..87 (soma_scale, brood_wide, shell_sleeve,
## origin_offset_m); soma_scale > 0 marks 33..79 as the unit-soma developed plan in metres.
const EXPRESSED_STRIDE_MIN := 88
## Per-snapshot easing of the behaviour texel, so a lock starting or ending never pops the pose.
const BEHAVIOUR_EASE := 0.5
## Legacy per-instance trait texels (2 RGBA32F texels, 256-slot row width).
const TRAIT_TEXELS := 2
const TRAIT_ROW_INSTANCES := 256
## Expressed-plan per-instance trait texels (4 RGBA32F texels: body_v2, optics, envelope, behaviour).
## Small row width avoids wasting memory on singleton genome buckets.
const PLAN_TRAIT_TEXELS := 4
const PLAN_TRAIT_ROW_INSTANCES := 16
const PLAN_CACHE_MAX_BYTES := 32 * 1024 * 1024
const PLAN_CACHE_MAX_ENTRIES := 512
## A plan bucket left empty this many applied snapshots is evicted (its genome died out or left
## view); the grace keeps a genome that blinks out for a few snapshots from rebaking.
const PLAN_BUCKET_GRACE_SNAPSHOTS := 60
## Index of the first plan bucket; 0..5 are the legacy archetype batches.
const FIRST_PLAN_BUCKET := 6
## Object-space thigh radius and mouth half-width the legacy SDF baker uses per archetype.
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
	var growth := 1.0
	var visual: Dictionary
	var coat := Color.WHITE
	var body_v2 := Vector4.ZERO
	var optics := Vector4.ZERO
	var envelope_scale := Vector4(1.0, 1.0, 1.0, 0.0)
	var origin_offset := 0.0
	var behaviour := Vector4.ZERO
	var bucket_index := 0
	var seen_seq := -1
	## Plan bucket key cached per genome, so a settled population formats no strings per snapshot.
	var genome_id := 0
	var plan_key := ""
	## INSTANCE_CUSTOM.z/.w, resolved once per snapshot instead of per frame.
	var custom_density := 0.0
	var custom_mind := 0.0

class Bucket:
	var instance := MultiMeshInstance3D.new()
	var buffer := PackedFloat32Array()
	var count := 0
	var capacity := 0
	var traits := PackedFloat32Array()
	var uploaded := PackedFloat32Array()
	var traits_texture: ImageTexture
	var material: ShaderMaterial
	var is_plan := false
	var active_plan := false
	var plan_key := ""
	var buffer_bytes := 0
	var last_used_snapshot := -1
	var visible_count := -1
	var trait_texels := TRAIT_TEXELS
	var trait_row_instances := TRAIT_ROW_INSTANCES
	var developed_dims := Vector3.ONE

var max_visible := 12000
var canopy_gi: Object = null
var tracks: Dictionary[int, Track] = {}
var slots: Dictionary[int, Vector2i] = {}
var _retired := PackedInt64Array()
var buckets: Array[Bucket] = []
var _plan_buckets: Dictionary[String, int] = {}
var _free_plan_slots: Array[int] = []
var _resident_plan_bytes := 0
var _plan_baker: Object = null
var _active: Array[Track] = []
var _snapshot_seq := -1
## Snapshots applied since setup; plan bucket ages are measured in these.
var _applied_snapshots := 0
var _sim_time := -1.0
var _sim_interval := Tuning.FIXED_TICK_SECONDS
var _arrival := 0.0
var _display_interval := Tuning.DEFAULT_DISPLAY_INTERVAL_SECONDS
var _interpolation := 1.0

func setup() -> void:
	_retired.resize(max_visible)
	name = "CreatureInstances"
	if ClassDB.class_exists(PLAN_BAKER_CLASS):
		_plan_baker = ClassDB.instantiate(PLAN_BAKER_CLASS)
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
		material.shader = LEGACY_SHADER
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
	var min_cap := 4 if bucket.is_plan else Tuning.INITIAL_BATCH_CAPACITY
	bucket.capacity = maxi(min_cap, bucket.capacity)
	while bucket.capacity < count:
		bucket.capacity *= 2
	bucket.buffer.resize(bucket.capacity * BUFFER_STRIDE)
	bucket.instance.multimesh.instance_count = bucket.capacity
	bucket.instance.multimesh.visible_instance_count = 0
	bucket.visible_count = 0
	var rows := _trait_rows(bucket.capacity, bucket.trait_row_instances)
	bucket.traits.resize(rows * bucket.trait_row_instances * bucket.trait_texels * 4)
	bucket.traits.fill(0.0)
	bucket.uploaded = PackedFloat32Array()
	bucket.traits_texture = null

static func _trait_rows(capacity: int, row_instances: int) -> int:
	return maxi(1, ceili(float(capacity) / float(maxi(1, row_instances))))

## Uploads only when the slot contents changed; a stationary population re-reads identical bits.
func _upload_traits(bucket: Bucket) -> void:
	if bucket.traits.is_empty() or bucket.traits == bucket.uploaded:
		return
	var rows := _trait_rows(bucket.capacity, bucket.trait_row_instances)
	var image := Image.create_from_data(bucket.trait_row_instances * bucket.trait_texels, rows, false, Image.FORMAT_RGBAF, bucket.traits.to_byte_array())
	if bucket.traits_texture == null:
		bucket.traits_texture = ImageTexture.create_from_image(image)
		if bucket.material != null:
			bucket.material.set_shader_parameter("instance_traits", bucket.traits_texture)
	else:
		bucket.traits_texture.update(image)
	bucket.uploaded = bucket.traits.duplicate()

static func _plan_content_hash(rows: PackedFloat32Array, base: int) -> int:
	var h: int = 1469598103934665603
	for k in range(33, PLAN_STRIDE_MIN):
		h = (h ^ int(roundf(rows[base + k] * 10000.0))) * 1099511628211
	return h

func _plan_key(track: Track, rows: PackedFloat32Array, base: int, genome_id: int) -> String:
	if genome_id == 0:
		return "p:%d" % _plan_content_hash(rows, base)
	if track.genome_id != genome_id or track.plan_key.is_empty():
		track.genome_id = genome_id
		track.plan_key = "g:%d" % genome_id
	return track.plan_key

func _acquire_plan_bucket(rows: PackedFloat32Array, base: int, key: String) -> int:
	if _plan_baker == null:
		return -1
	var existing: int = _plan_buckets.get(key, -1)
	if existing >= 0:
		buckets[existing].last_used_snapshot = _applied_snapshots
		return existing
	var baked: Dictionary = _plan_baker.call("bake_plan", rows, base)
	if not bool(baked.get("ok", false)):
		return -1
	var mesh: ArrayMesh = baked["mesh"]
	var idx := -1
	var bucket: Bucket
	if not _free_plan_slots.is_empty():
		# Reuse the lowest free slot, so the pool's tail drains and can be trimmed.
		idx = _free_plan_slots.min()
		_free_plan_slots.erase(idx)
		bucket = buckets[idx]
	else:
		idx = buckets.size()
		bucket = Bucket.new()
		bucket.is_plan = true
		bucket.trait_texels = PLAN_TRAIT_TEXELS
		bucket.trait_row_instances = PLAN_TRAIT_ROW_INSTANCES
		var mm := MultiMesh.new()
		mm.transform_format = MultiMesh.TRANSFORM_3D
		mm.use_colors = true
		mm.use_custom_data = true
		bucket.instance.multimesh = mm
		bucket.instance.name = "PlanBucket_%d" % idx
		buckets.append(bucket)
		add_child(bucket.instance)

	bucket.active_plan = true
	bucket.plan_key = key
	bucket.buffer_bytes = int(baked.get("buffer_bytes", 0))
	bucket.last_used_snapshot = _applied_snapshots
	bucket.developed_dims = baked.get("developed_dims", Vector3.ONE)
	bucket.instance.multimesh.mesh = mesh
	bucket.instance.visible = true

	var material := ShaderMaterial.new()
	material.shader = PLAN_SHADER
	material.set_shader_parameter("leg_count", int(mesh.get_meta("leg_count", 0)))
	material.set_shader_parameter("leg_pairs", int(mesh.get_meta("leg_pairs", 0)))
	material.set_shader_parameter("bone_pivots", mesh.get_meta("bone_pivots"))
	material.set_shader_parameter("feet", mesh.get_meta("feet"))
	material.set_shader_parameter("neck_root", mesh.get_meta("neck_root", mesh.get_meta("head_pivot", Vector3.ZERO)))
	material.set_shader_parameter("developed_dims", bucket.developed_dims)
	material.set_shader_parameter("rest_x_bounds", mesh.get_meta("rest_x_bounds", Vector2(-0.3, 0.3)))
	material.set_shader_parameter("armour_gene", float(mesh.get_meta("armour_gene", 0.0)))
	material.set_shader_parameter("trait_row_instances", bucket.trait_row_instances)
	if bucket.traits_texture != null:
		material.set_shader_parameter("instance_traits", bucket.traits_texture)
	if bucket.material != null and canopy_gi != null and canopy_gi.has_method("unregister_material"):
		canopy_gi.call("unregister_material", bucket.material)
	bucket.material = material
	bucket.instance.material_override = material
	if canopy_gi != null and canopy_gi.has_method("register_material"):
		canopy_gi.call("register_material", material)

	_plan_buckets[key] = idx
	_resident_plan_bytes += bucket.buffer_bytes
	return idx

func _evict_plan_bucket(idx: int) -> void:
	var bucket := buckets[idx]
	if not bucket.active_plan:
		return
	_plan_buckets.erase(bucket.plan_key)
	_resident_plan_bytes = maxi(0, _resident_plan_bytes - bucket.buffer_bytes)
	if bucket.material != null and canopy_gi != null and canopy_gi.has_method("unregister_material"):
		canopy_gi.call("unregister_material", bucket.material)
	bucket.material = null
	bucket.instance.material_override = null
	bucket.instance.visible = false
	# Release the GPU instance buffer, trait texture and their CPU mirrors; a reused slot regrows.
	bucket.instance.multimesh.instance_count = 0
	bucket.instance.multimesh.mesh = null
	bucket.visible_count = -1
	bucket.capacity = 0
	bucket.buffer = PackedFloat32Array()
	bucket.traits = PackedFloat32Array()
	bucket.uploaded = PackedFloat32Array()
	bucket.traits_texture = null
	bucket.active_plan = false
	bucket.plan_key = ""
	bucket.buffer_bytes = 0
	bucket.count = 0
	_free_plan_slots.append(idx)

## Frees pooled plan buckets at the end of the array; earlier free slots wait for reuse because
## live tracks address buckets by index.
func _trim_plan_pool() -> void:
	while buckets.size() > FIRST_PLAN_BUCKET and not buckets[-1].active_plan:
		var idx := buckets.size() - 1
		_free_plan_slots.erase(idx)
		var bucket: Bucket = buckets.pop_back()
		remove_child(bucket.instance)
		bucket.instance.queue_free()

func _clear_plan_buckets() -> void:
	for idx in range(FIRST_PLAN_BUCKET, buckets.size()):
		if buckets[idx].active_plan:
			_evict_plan_bucket(idx)
	_trim_plan_pool()

## Evicts plan buckets that no creature has used for the grace period.
func _evict_stale_plan_buckets() -> void:
	var evicted := false
	for idx in range(FIRST_PLAN_BUCKET, buckets.size()):
		var b := buckets[idx]
		if b.active_plan and b.count == 0 and _applied_snapshots - b.last_used_snapshot >= PLAN_BUCKET_GRACE_SNAPSHOTS:
			_evict_plan_bucket(idx)
			evicted = true
	if evicted:
		_trim_plan_pool()

func _enforce_plan_cache_budget() -> void:
	if _resident_plan_bytes <= PLAN_CACHE_MAX_BYTES and _plan_buckets.size() <= PLAN_CACHE_MAX_ENTRIES:
		return
	var inactive: Array[int] = []
	for idx in range(FIRST_PLAN_BUCKET, buckets.size()):
		var b := buckets[idx]
		if b.active_plan and b.count == 0:
			inactive.append(idx)
	inactive.sort_custom(func(a: int, b: int) -> bool: return buckets[a].last_used_snapshot < buckets[b].last_used_snapshot)
	for idx in inactive:
		if _resident_plan_bytes <= PLAN_CACHE_MAX_BYTES and _plan_buckets.size() <= PLAN_CACHE_MAX_ENTRIES:
			break
		_evict_plan_bucket(idx)
	_trim_plan_pool()

func apply_motion_state(state: Dictionary) -> void:
	var seq := int(state.get("snapshot_seq", -1))
	if seq == _snapshot_seq:
		return
	var sim_time := float(state.get("sim_time", 0.0))
	var reset := seq < _snapshot_seq or sim_time < _sim_time
	if reset:
		tracks.clear()
		_clear_plan_buckets()
	var now := Time.get_ticks_usec() / 1000000.0
	if _arrival > 0.0:
		_display_interval = clampf(now - _arrival, Tuning.MIN_DISPLAY_INTERVAL_SECONDS, Tuning.MAX_DISPLAY_INTERVAL_SECONDS)
	_arrival = now
	_sim_interval = maxf(sim_time - _sim_time, Tuning.FIXED_TICK_SECONDS) if _sim_time >= 0.0 and not reset else Tuning.FIXED_TICK_SECONDS
	_sim_time = sim_time
	_snapshot_seq = seq
	_applied_snapshots += 1
	_interpolation = 0.0
	var ids: PackedInt64Array = state["ids"]
	var rows: PackedFloat32Array = state["state"]
	var stride := int(state["stride"])
	var has_genome_ids := state.has("genome_ids")
	var genome_ids: PackedInt64Array = state["genome_ids"] if has_genome_ids else PackedInt64Array()
	var use_plans := stride >= PLAN_STRIDE_MIN and _plan_baker != null and (not has_genome_ids or genome_ids.size() == ids.size())
	var count := mini(ids.size(), max_visible)
	if stride <= 0 or rows.size() < count * stride:
		count = 0
	_active.clear()
	slots.clear()
	for bucket in buckets:
		bucket.count = 0
	for i in count:
		var base := i * stride
		var feet := Vector3(rows[base], rows[base + 1], rows[base + 2])
		var yaw := atan2(rows[base + 4], rows[base + 3])
		var track: Track = tracks.get(ids[i])
		var behaviour := Vector4.ZERO
		if stride >= BEHAVIOUR_STRIDE_MIN:
			behaviour = Vector4(rows[base + 80], rows[base + 81], rows[base + 82], rows[base + 83])
		if track == null:
			track = Track.new()
			track.pos = feet
			track.target_pos = feet
			track.yaw = yaw
			track.behaviour = behaviour
			tracks[ids[i]] = track
		# Snap once close, so a settled creature republishes identical trait bits and skips the upload.
		track.behaviour = behaviour if track.behaviour.distance_to(behaviour) < 0.002 else track.behaviour.lerp(behaviour, BEHAVIOUR_EASE)
		track.dims = Vector3(rows[base + 12], rows[base + 13], rows[base + 14])
		track.growth = clampf(rows[base + 7], 0.35, 3.0)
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
		track.custom_density = track.visual.density_D
		track.custom_mind = track.visual.brain_B * 0.999 + 2.0 * track.visual.diet
		track.seen_seq = seq

		var bucket_idx: int = track.visual.archetype
		var v2_mode: bool = track.body_v2.y > 0.0
		var expressed: bool = stride >= EXPRESSED_STRIDE_MIN and rows[base + 84] > 0.0
		track.origin_offset = rows[base + 87] if expressed else 0.0
		if use_plans:
			var gid := genome_ids[i] if has_genome_ids else 0
			var plan_idx := _acquire_plan_bucket(rows, base, _plan_key(track, rows, base, gid))
			if plan_idx >= 0:
				bucket_idx = plan_idx
				var dev := buckets[plan_idx].developed_dims
				if expressed:
					# The bucket mesh is the unit-soma body; the shader applies this creature's growth,
					# brood dilation and shell sleeve, so neither growth nor pregnancy rebakes it.
					track.envelope_scale = Vector4(rows[base + 84], rows[base + 85], rows[base + 86], 2.0)
				elif v2_mode:
					# BiomechanicsV2 publishes an isotropic mass-proxy envelope (width == height);
					# scale uniformly by cubic root of volume ratio so evolved PlanGenes proportions
					# (long legs, neck, tail, slender vs broad segments) are never squashed.
					var live_vol := maxf(track.dims.x * track.dims.y * track.dims.z, 1e-6)
					var dev_vol := maxf(dev.x * dev.y * dev.z, 1e-6)
					var iso := clampf(pow(live_vol / dev_vol, 1.0 / 3.0), 0.30, 3.0)
					track.envelope_scale = Vector4(iso, iso, iso, 1.0)
				else:
					track.envelope_scale = Vector4(track.growth, track.growth, track.growth, 0.0)
		track.bucket_index = bucket_idx
		_active.append(track)
		var bucket: Bucket = buckets[bucket_idx]
		slots[ids[i]] = Vector2i(bucket_idx, bucket.count)
		bucket.count += 1

	var retired_count: int = 0
	for id: int in tracks:
		if tracks[id].seen_seq != seq:
			_retired[retired_count] = id
			retired_count += 1
	for index in retired_count:
		tracks.erase(_retired[index])

	_evict_stale_plan_buckets()
	_enforce_plan_cache_budget()

	for bucket in buckets:
		if bucket.count > 0:
			_reserve(bucket, bucket.count)
		if bucket.active_plan:
			# Empty plan buckets in their grace period skip culling and drawing.
			bucket.instance.visible = bucket.count > 0
		bucket.count = 0
	# Slot order matches advance(): _active order within each bucket.
	for track in _active:
		var bucket := buckets[track.bucket_index]
		var t := bucket.count * bucket.trait_texels * 4
		bucket.traits[t] = track.body_v2.x; bucket.traits[t + 1] = track.body_v2.y
		bucket.traits[t + 2] = track.body_v2.z; bucket.traits[t + 3] = track.body_v2.w
		bucket.traits[t + 4] = track.optics.x; bucket.traits[t + 5] = track.optics.y
		bucket.traits[t + 6] = track.optics.z; bucket.traits[t + 7] = track.optics.w
		if bucket.is_plan:
			bucket.traits[t + 8] = track.envelope_scale.x
			bucket.traits[t + 9] = track.envelope_scale.y
			bucket.traits[t + 10] = track.envelope_scale.z
			bucket.traits[t + 11] = track.envelope_scale.w
			bucket.traits[t + 12] = track.behaviour.x
			bucket.traits[t + 13] = track.behaviour.y
			bucket.traits[t + 14] = track.behaviour.z
			bucket.traits[t + 15] = track.behaviour.w
		bucket.count += 1
	for bucket in buckets:
		if bucket.count > 0:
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
		track.phase = fposmod(track.phase + distance / (Tuning.STRIDE_BODY_LENGTHS * maxf(track.dims.x, 0.05)) * TAU, TAU)
		if not paused or sim_delta > 0.0:
			track.amount = clampf(track.speed / maxf(track.dims.x, 0.05), 0.0, 1.0)
		var bucket := buckets[track.bucket_index]
		_write_instance(bucket, track, track.amount)
		bucket.count += 1
	for bucket in buckets:
		if bucket.count > 0:
			bucket.instance.multimesh.buffer = bucket.buffer
		if bucket.visible_count != bucket.count and bucket.instance.multimesh != null:
			bucket.instance.multimesh.visible_instance_count = bucket.count
			bucket.visible_count = bucket.count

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
	var x: Vector3
	var y: Vector3
	var z: Vector3
	if bucket.is_plan:
		# Unscaled yaw + translation basis; metre-space geometry & envelope scaling live in the vertex shader.
		x = f
		y = Vector3.UP
		z = Vector3(-f.z, 0, f.x)
	else:
		x = f * track.dims.x
		y = Vector3.UP * track.dims.y
		z = Vector3(-f.z, 0, f.x) * track.dims.z
	# An expressed plan mesh's origin sits origin_offset forward of the live centre of mass.
	var origin := track.pos + f * track.origin_offset if bucket.is_plan else track.pos
	var b := bucket.count * BUFFER_STRIDE
	bucket.buffer[b] = x.x; bucket.buffer[b + 1] = y.x; bucket.buffer[b + 2] = z.x; bucket.buffer[b + 3] = origin.x
	bucket.buffer[b + 4] = x.y; bucket.buffer[b + 5] = y.y; bucket.buffer[b + 6] = z.y; bucket.buffer[b + 7] = origin.y
	bucket.buffer[b + 8] = x.z; bucket.buffer[b + 9] = y.z; bucket.buffer[b + 10] = z.z; bucket.buffer[b + 11] = origin.z
	bucket.buffer[b + 12] = track.coat.r; bucket.buffer[b + 13] = track.coat.g; bucket.buffer[b + 14] = track.coat.b; bucket.buffer[b + 15] = 1.0
	bucket.buffer[b + 16] = track.phase
	bucket.buffer[b + 17] = amount
	bucket.buffer[b + 18] = track.custom_density
	bucket.buffer[b + 19] = track.custom_mind
