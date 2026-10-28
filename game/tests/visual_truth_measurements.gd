extends RefCounted

const Tuning := preload("res://scripts/VisualTuning.gd")
const MOTION_FIELDS: Array[String] = ["feet_x", "feet_y", "feet_z", "heading_x", "heading_z", "velocity_x", "velocity_z", "growth", "energy", "health", "species", "diet", "length", "height", "width", "family", "red", "green", "blue", "density", "brain"]
var errors: Dictionary[String, PackedFloat64Array] = {}
var missing: int = 0
var extra: int = 0
var matched: int = 0
var phase_reference: Dictionary[int, float] = {}
var amount_reference: Dictionary[int, float] = {}
var duplicate_slots: int = 0
var unmapped_instances: int = 0

func add(metric: String, error: float) -> void:
	if not errors.has(metric):
		errors[metric] = PackedFloat64Array()
	errors[metric].append(absf(error))

func summary() -> Dictionary:
	var result: Dictionary = {"matched": matched, "missing": missing, "extra": extra, "duplicate_slots": duplicate_slots, "unmapped_instances": unmapped_instances}
	for metric: String in errors:
		var samples: PackedFloat64Array = errors[metric].duplicate()
		samples.sort()
		result[metric] = {"max": samples[-1], "p99": samples[maxi(0, ceili(samples.size() * 0.99) - 1)], "n": samples.size()}
	return result

func expected_motion(raw: Dictionary) -> PackedFloat32Array:
	var p: Vector3 = raw.position
	var h: Vector3 = raw.heading
	var v: Vector3 = raw.velocity
	return PackedFloat32Array([p.x, p.y - raw.ground_clearance, p.z, h.x, h.z, v.x, v.z, clampf(raw.size, 0.35, 3.0), raw.energy_fraction, raw.health_fraction, raw.species_id, raw.diet, raw.body_length, raw.body_height, raw.body_width, raw.body_family, raw.genome_color_r, raw.genome_color_g, raw.genome_color_b, raw.density, raw.brain_complexity])

func creature_readback(renderer: Node3D, id: int) -> Dictionary:
	var slot: Vector2i = renderer.slots[id]
	var mm: MultiMesh = renderer.buckets[slot.x].instance.multimesh
	return _read_slot(mm, slot.y)

func plant_readback(renderer: Node3D, id: int) -> Dictionary:
	var slot: Vector2i = renderer.slots[id]
	var mm: MultiMesh = renderer.batches[slot.x].instance.multimesh
	return _read_slot(mm, slot.y)

func channels(actual: Dictionary) -> Dictionary:
	var transform: Transform3D = actual.transform
	var custom: Color = actual.custom
	var result: Dictionary = {"position": transform.origin, "heading": atan2(transform.basis.x.z, transform.basis.x.x), "scale": transform.basis.get_scale(), "custom_r": custom.r, "custom_g": custom.g, "custom_b": custom.b, "custom_a": custom.a, "mesh": actual.mesh.get_rid()}
	if actual.has("color"):
		result.color = actual.color
	return result

func channel_changed(before: Variant, after: Variant) -> bool:
	if before is Vector3:
		return before.distance_to(after) > Tuning.FIELD_TOLERANCE
	if before is Color:
		for channel in 4:
			if absf(before[channel] - after[channel]) > Tuning.FIELD_TOLERANCE:
				return true
		return false
	if before is float:
		return absf(before - after) > Tuning.FIELD_TOLERANCE
	return before != after

func _read_slot(mm: MultiMesh, slot: int) -> Dictionary:
	# Godot's headless dummy driver returns identity from per-instance getters after
	# bulk upload. The public MultiMesh.buffer getter retains the submitted data.
	var buffer: PackedFloat32Array = mm.buffer
	var stride: int = 12 + (4 if mm.use_colors else 0) + (4 if mm.use_custom_data else 0)
	var base: int = slot * stride
	var basis := Basis(Vector3(buffer[base], buffer[base + 4], buffer[base + 8]), Vector3(buffer[base + 1], buffer[base + 5], buffer[base + 9]), Vector3(buffer[base + 2], buffer[base + 6], buffer[base + 10]))
	var origin := Vector3(buffer[base + 3], buffer[base + 7], buffer[base + 11])
	var custom_base: int = base + 12 + (4 if mm.use_colors else 0)
	var result: Dictionary = {"transform": Transform3D(basis, origin), "custom": Color(buffer[custom_base], buffer[custom_base + 1], buffer[custom_base + 2], buffer[custom_base + 3]), "mesh": mm.mesh}
	if mm.use_colors:
		result.color = Color(buffer[base + 12], buffer[base + 13], buffer[base + 14], buffer[base + 15])
	return result

func measure_creatures(renderer: Node3D, snapshot: Dictionary, motion: Dictionary) -> void:
	var ids: PackedInt64Array = motion.ids
	var rows: PackedFloat32Array = motion.state
	var stream_slots: Dictionary[int, int] = {}
	for index in ids.size():
		stream_slots[ids[index]] = index
	_membership(renderer, snapshot.creatures, true)
	for raw: Dictionary in snapshot.creatures:
		var id: int = raw.id
		if not renderer.slots.has(id) or not stream_slots.has(id):
			missing += 1
			continue
		matched += 1
		var actual: Dictionary = creature_readback(renderer, id)
		var transform: Transform3D = actual.transform
		add("creature.position_metres", sqrt(pow(transform.origin.x - raw.position_x, 2.0) + pow(transform.origin.y - (raw.position_y - raw.ground_clearance), 2.0) + pow(transform.origin.z - raw.position_z, 2.0)))
		var yaw: float = atan2(raw.heading_z, raw.heading_x)
		add("creature.heading_radians", angle_difference(atan2(transform.basis.x.z, transform.basis.x.x), yaw))
		var dimensions := Vector3(raw.body_length, raw.body_height, raw.body_width)
		var scale: Vector3 = transform.basis.get_scale()
		for axis in 3:
			add("creature.scale_%d_fraction" % axis, scale[axis] / dimensions[axis] - 1.0)
		var mesh: Mesh = actual.mesh
		var rest_dimensions: Vector3 = mesh.get_aabb().size * scale
		for axis in 3:
			add("creature.rest_mesh_dimensions_%d_fraction" % axis, rest_dimensions[axis] / dimensions[axis] - 1.0)
		var expected: PackedFloat32Array = expected_motion(raw)
		var base: int = stream_slots[id] * int(motion.stride)
		for field in MOTION_FIELDS.size():
			add("bridge." + MOTION_FIELDS[field], rows[base + field] - expected[field])
		var custom: Color = actual.custom
		add("creature.custom_phase", custom.r - phase_reference.get(id, 0.0))
		add("creature.custom_amount_paused", custom.g - amount_reference.get(id, 0.0))
		add("creature.custom_density", custom.b - clampf(raw.density, 0.0, 1.0))
		var brain: float = clampf((raw.brain_complexity - 0.992) / 0.0065, 0.0, 1.0)
		add("creature.custom_brain_diet", custom.a - (brain * 0.999 + 2.0 * raw.diet))
		var coat: Color = expected_coat(raw)
		for channel in 4:
			add("creature.color_%d" % channel, actual.color[channel] - coat[channel])

func measure_plants(renderer: Node3D, snapshot: Dictionary) -> void:
	_membership(renderer, snapshot.plants, false)
	for raw: Dictionary in snapshot.plants:
		var id: int = raw.id
		if not renderer.slots.has(id):
			missing += 1
			continue
		matched += 1
		var actual: Dictionary = plant_readback(renderer, id)
		var transform: Transform3D = actual.transform
		add("plant.position_metres", sqrt(pow(transform.origin.x - raw.position_x, 2.0) + pow(transform.origin.y - raw.position_y, 2.0) + pow(transform.origin.z - raw.position_z, 2.0)))
		var width: float = maxf(Tuning.MIN_PLANT_DIMENSION_METRES, raw.crown_radius * 2.0)
		var height: float = maxf(Tuning.MIN_PLANT_DIMENSION_METRES, raw.height)
		var scale: Vector3 = transform.basis.get_scale()
		var expected := Vector3(width, height, width)
		var raw_dimensions := Vector3(raw.crown_radius * 2.0, raw.height, raw.crown_radius * 2.0)
		var rest_dimensions: Vector3 = actual.mesh.get_aabb().size * scale
		for axis in 3:
			add("plant.scale_%d_fraction" % axis, scale[axis] / expected[axis] - 1.0)
			if raw_dimensions[axis] > 0.0:
				add("plant.rest_mesh_dimensions_%d_fraction" % axis, rest_dimensions[axis] / raw_dimensions[axis] - 1.0)
			else:
				add("plant.zero_dimension_%d_metres" % axis, rest_dimensions[axis])
		var pattern: int = (id * 2654435761) & 0xffff
		var ambient_yaw: float = -pattern * TAU / 65536.0
		add("plant.ambient_heading_radians", angle_difference(atan2(transform.basis.x.z, transform.basis.x.x), ambient_yaw))
		var custom: Color = actual.custom
		add("plant.custom_foliage", custom.r - raw.foliage_fraction)
		add("plant.custom_stress", custom.g - raw.stress)
		add("plant.custom_unused_b", custom.b)
		add("plant.custom_unused_a", custom.a)

func _membership(renderer: Node3D, expected: Array, creatures: bool) -> void:
	var reference: Dictionary[int, bool] = {}
	for raw: Dictionary in expected:
		reference[raw.id] = true
	var occupied: Dictionary[Vector2i, bool] = {}
	for id: int in renderer.slots:
		if not reference.has(id):
			extra += 1
		var slot: Vector2i = renderer.slots[id]
		if occupied.has(slot):
			duplicate_slots += 1
		occupied[slot] = true
	var visible: int = 0
	if creatures:
		for bucket in renderer.buckets:
			visible += bucket.instance.multimesh.visible_instance_count
	else:
		for batch in renderer.batches:
			visible += batch.instance.multimesh.visible_instance_count
	unmapped_instances += absi(visible - renderer.slots.size())

func expected_coat(raw: Dictionary) -> Color:
	# Independent reference for the documented pigment and energy transfer curves.
	var rgb := Color(raw.genome_color_r, raw.genome_color_g, raw.genome_color_b)
	var hue: float = rgb.h * 360.0
	if hue < 30.0:
		hue += 360.0
	var start: float = 30.0 if hue < 100.0 else (100.0 if hue < 210.0 else 210.0)
	var finish: float = 100.0 if hue < 100.0 else (210.0 if hue < 210.0 else 390.0)
	var earth: float = lerpf(start, finish, smoothstep(0.35, 0.65, (hue - start) / (finish - start)))
	var mapped_hue: float = fposmod(lerpf(hue, earth, 0.55), 360.0) / 360.0
	var chroma: float = smoothstep(0.0, 0.08, rgb.s) * smoothstep(0.0, 0.08, rgb.v)
	var dull: float = 1.0 - smoothstep(0.1, 0.5, raw.energy_fraction)
	return Color.from_hsv(mapped_hue, chroma * (0.12 + 0.33 * rgb.s) * (1.0 - 0.6 * dull), (0.18 + 0.42 * rgb.v) * (1.0 - 0.25 * dull))
