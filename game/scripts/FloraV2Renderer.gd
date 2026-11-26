class_name FloraV2Renderer
extends Node3D
## FloraBiomesV2 plants (EVOL_FLORA_V2) drawn from their PlantMorphology rows alone: three
## shared parametric organ kits (stems, leaf cards, fruit and thorns) deformed on the GPU from
## dual-snapshot RGBA32F trait pages. No species or identity selects a mesh.
## Layout and blending rules: res://assets/shaders/flora_v2_traits.gdshaderinc.
##
## Rows carry no instance data: a seat page holds each row's position, and a vertex reads row
## INSTANCE_ID + row_offset. The native packer emits rows in seat order (z-major), so a band of
## z is a contiguous row range; each band is its own frustum-culled draw with identity instances.
## A commit therefore costs array copies and texture uploads; only births and deaths add one
## linear merge pass to carry survivors' previous rows.

const ROW_SLOTS := 256
const ROW_FLOATS := 24
const ROW_TEXELS := 6
const BAND_METRES := 16.0
## Organ kits deform these placeholders far past the seat; bands pad their bounds by this much.
const PLANT_REACH := 10.0
const PLANT_TOP := 40.0
const STEM_RINGS := 4
const STEM_SIDES := 6
const LOW_CARDS := 16
const TIP_CARDS := 12
const FRUITS := 12
const THORNS := 18
const GOLDEN_ANGLE := 2.39996323
## Flora commits every 30 ticks (FloraV2System cadence); used until two commits were seen.
const DEFAULT_COMMIT_TICKS := 30
const STEM_SHADER := preload("res://assets/shaders/flora_v2_stem.gdshader")
const FOLIAGE_SHADER := preload("res://assets/shaders/flora_v2_foliage.gdshader")
const ORGAN_SHADER := preload("res://assets/shaders/flora_v2_fruit_thorn.gdshader")

class Band:
	var layers: Array[MultiMeshInstance3D] = []
	var start: int = 0
	var count: int = 0

var kits: Array[ArrayMesh] = []
var materials: Array[ShaderMaterial] = []
var bands: Array[Band] = []
var row_count: int = 0
var prev_texture: ImageTexture
var curr_texture: ImageTexture
var seat_texture: ImageTexture
var blend: float = 1.0
## Committed rows on the two pages, row-aligned with the current ids.
var previous_rows := PackedFloat32Array()
var current_rows := PackedFloat32Array()
var _ids := PackedInt64Array()
var _positions := PackedFloat32Array()
var _capacity: int = 0
var _commit_tick: int = -1
var _commit_interval: int = DEFAULT_COMMIT_TICKS

func setup() -> void:
	name = "FloraV2"
	kits = [stem_kit(), foliage_kit(), organ_kit()]
	for shader in [STEM_SHADER, FOLIAGE_SHADER, ORGAN_SHADER]:
		var material := ShaderMaterial.new()
		material.shader = shader
		materials.append(material)

func is_active() -> bool:
	return row_count > 0

## Consumes get_flora_trait_state(). Returns whether V2 flora is present.
func apply_state(state: Dictionary) -> bool:
	var ids: PackedInt64Array = state.get("ids", PackedInt64Array())
	var texels: PackedFloat32Array = state.get("texels", PackedFloat32Array())
	var positions: PackedFloat32Array = state.get("positions", PackedFloat32Array())
	if ids.is_empty() or texels.size() != ids.size() * ROW_FLOATS or positions.size() != ids.size() * 3:
		clear()
		return false
	var tick := int(state.get("tick_count", 0))
	var membership := ids != _ids
	if not membership and texels == current_rows:
		return true
	previous_rows = _carry_previous(ids, texels, positions) if membership else current_rows
	_ids = ids
	_positions = positions
	current_rows = texels
	row_count = ids.size()
	_reserve(row_count)
	prev_texture = _upload(prev_texture, trait_page(previous_rows, _capacity))
	curr_texture = _upload(curr_texture, trait_page(current_rows, _capacity))
	if membership:
		seat_texture = _upload(seat_texture, seat_page(positions, _capacity))
		var width := float(state.get("landscape_width", 0)) * float(state.get("landscape_cell_size", 1.0))
		_place_bands(band_ranges(positions), width if width > 0.0 else positions[3 * row_count - 3] + 1.0)
	for material in materials:
		material.set_shader_parameter("flora_prev", prev_texture)
		material.set_shader_parameter("flora_curr", curr_texture)
		material.set_shader_parameter("flora_seats", seat_texture)
	if _commit_tick >= 0 and tick > _commit_tick:
		_commit_interval = tick - _commit_tick
	_commit_tick = tick
	set_presentation_tick(tick)
	return true

## Continuous geometry reaches the current commit one commit interval after it arrived.
func set_presentation_tick(tick: int) -> void:
	if row_count == 0:
		return
	var next := clampf(float(tick - _commit_tick) / float(maxi(1, _commit_interval)), 0.0, 1.0)
	if next == blend:
		return
	blend = next
	for material in materials:
		material.set_shader_parameter("flora_blend", blend)

func clear() -> void:
	if row_count == 0 and _ids.is_empty():
		return
	row_count = 0
	_ids = PackedInt64Array()
	_positions = PackedFloat32Array()
	previous_rows = PackedFloat32Array()
	current_rows = PackedFloat32Array()
	_commit_tick = -1
	_commit_interval = DEFAULT_COMMIT_TICKS
	for band in bands:
		band.count = 0
		for layer in band.layers:
			layer.multimesh.visible_instance_count = 0

## Previous rows aligned with the new ids. Survivors keep their last committed row; a newborn,
## or a plant that took over an emptied seat, starts from its own row on both pages. Rows come
## in seat order (z, then x) and a plant never changes seat, so one merge pass over both lists
## matches them; unchanged stretches copy as slices.
func _carry_previous(ids: PackedInt64Array, texels: PackedFloat32Array, positions: PackedFloat32Array) -> PackedFloat32Array:
	var out := PackedFloat32Array()
	var count := ids.size()
	var old_count := _ids.size()
	var row := 0
	var old := 0
	while row < count:
		if old < old_count and ids[row] == _ids[old]:
			var start := old
			while row < count and old < old_count and ids[row] == _ids[old]:
				row += 1
				old += 1
			out.append_array(current_rows.slice(start * ROW_FLOATS, old * ROW_FLOATS))
			continue
		var old_z := _positions[3 * old + 2] if old < old_count else INF
		var old_x := _positions[3 * old] if old < old_count else INF
		var z := positions[3 * row + 2]
		var x := positions[3 * row]
		if old_z < z or (old_z == z and old_x < x):
			old += 1
			continue
		if old_z == z and old_x == x:
			old += 1
		out.append_array(texels.slice(row * ROW_FLOATS, (row + 1) * ROW_FLOATS))
		row += 1
	return out

func _reserve(count: int) -> void:
	if count <= _capacity:
		return
	_capacity = maxi(ROW_SLOTS, _capacity)
	while _capacity < count:
		_capacity *= 2
	prev_texture = null
	curr_texture = null
	seat_texture = null

## Row r occupies texels 6 (r % 256) .. +5 of line r / 256, so the page is the row array padded
## to `capacity` rows (a multiple of ROW_SLOTS).
static func trait_page(rows: PackedFloat32Array, capacity: int) -> Image:
	var page := rows.duplicate()
	page.resize(capacity * ROW_FLOATS)
	return Image.create_from_data(ROW_SLOTS * ROW_TEXELS, capacity / ROW_SLOTS, false, Image.FORMAT_RGBAF, page.to_byte_array())

## Row r's seat position (x, ground y, z) at texel (r % 256, r / 256).
static func seat_page(positions: PackedFloat32Array, capacity: int) -> Image:
	var page := positions.duplicate()
	page.resize(capacity * 3)
	return Image.create_from_data(ROW_SLOTS, capacity / ROW_SLOTS, false, Image.FORMAT_RGBF, page.to_byte_array())

static func _upload(texture: ImageTexture, image: Image) -> ImageTexture:
	if texture == null or texture.get_size() != Vector2(image.get_size()):
		return ImageTexture.create_from_image(image)
	texture.update(image)
	return texture

## First row of each BAND_METRES strip of z, plus the row count: band k is rows [r[k], r[k+1]).
static func band_ranges(positions: PackedFloat32Array) -> PackedInt32Array:
	var count := positions.size() / 3
	var ranges := PackedInt32Array([0])
	var bands_needed := floori(positions[3 * count - 1] / BAND_METRES) + 1
	for band in range(1, bands_needed):
		var limit := band * BAND_METRES
		var low := ranges[ranges.size() - 1]
		var high := count
		while low < high:
			var middle := (low + high) / 2
			if positions[3 * middle + 2] < limit:
				low = middle + 1
			else:
				high = middle
		ranges.append(low)
	ranges.append(count)
	return ranges

func _place_bands(ranges: PackedInt32Array, width: float) -> void:
	var needed := ranges.size() - 1
	while bands.size() < needed:
		bands.append(_new_band(bands.size()))
	for index in bands.size():
		var band := bands[index]
		band.start = ranges[index] if index < needed else 0
		band.count = ranges[index + 1] - ranges[index] if index < needed else 0
		var bounds := AABB(Vector3(-PLANT_REACH, -2.0, index * BAND_METRES - PLANT_REACH),
			Vector3(width + 2.0 * PLANT_REACH, PLANT_TOP, BAND_METRES + 2.0 * PLANT_REACH))
		for layer in band.layers:
			var multimesh := layer.multimesh
			if multimesh.instance_count < band.count:
				multimesh.instance_count = _pow2(band.count)
				multimesh.buffer = identity_buffer(multimesh.instance_count)
			multimesh.visible_instance_count = band.count
			layer.set_instance_shader_parameter("row_offset", band.start)
			layer.custom_aabb = bounds

static func _pow2(count: int) -> int:
	var size := 64
	while size < count:
		size *= 2
	return size

## TRANSFORM_3D rows of identity, doubled by array copies.
static func identity_buffer(count: int) -> PackedFloat32Array:
	var buffer := PackedFloat32Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0])
	while buffer.size() < count * 12:
		buffer.append_array(buffer)
	buffer.resize(count * 12)
	return buffer

func _new_band(index: int) -> Band:
	var band := Band.new()
	for layer in 3:
		var multimesh := MultiMesh.new()
		multimesh.transform_format = MultiMesh.TRANSFORM_3D
		multimesh.mesh = kits[layer]
		var instance := MultiMeshInstance3D.new()
		instance.name = "Band%d_%s" % [index, ["Stems", "Foliage", "FruitThorns"][layer]]
		instance.multimesh = multimesh
		instance.material_override = materials[layer]
		# Only stems cast shadows; the ground takes canopy shade from the sim's light field.
		if layer != 0:
			instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		add_child(instance)
		band.layers.append(instance)
	return band

# ---- Kits -----------------------------------------------------------------------------------

## Appends triangle (i, j, k) wound clockwise as seen from `outward` (Godot front faces).
static func _triangle(vertices: PackedVector3Array, indices: PackedInt32Array, i: int, j: int, k: int, outward: Vector3) -> void:
	if (vertices[j] - vertices[i]).cross(vertices[k] - vertices[i]).dot(outward) > 0.0:
		indices.append_array(PackedInt32Array([i, k, j]))
	else:
		indices.append_array(PackedInt32Array([i, j, k]))

static func _kit(vertices: PackedVector3Array, normals: PackedVector3Array, uv: PackedVector2Array, uv2: PackedVector2Array, indices: PackedInt32Array, custom0: PackedFloat32Array = PackedFloat32Array()) -> ArrayMesh:
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TEX_UV] = uv
	arrays[Mesh.ARRAY_TEX_UV2] = uv2
	arrays[Mesh.ARRAY_INDEX] = indices
	var flags := 0
	if not custom0.is_empty():
		arrays[Mesh.ARRAY_CUSTOM0] = custom0
		flags = Mesh.ARRAY_CUSTOM_RGBA_FLOAT << Mesh.ARRAY_FORMAT_CUSTOM0_SHIFT
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays, [], {}, flags)
	return mesh

## Three tubes (trunk, two twigs or stems). The placeholder ring uses the shader's frame for a
## vertical axis (u = -z, w = -x), so the winding survives the shader's rotation.
static func stem_kit() -> ArrayMesh:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var uv := PackedVector2Array()
	var uv2 := PackedVector2Array()
	var indices := PackedInt32Array()
	for tube in 3:
		var base := vertices.size()
		for ring in STEM_RINGS + 1:
			var along := float(ring) / STEM_RINGS
			for side in STEM_SIDES + 1:
				var turn := float(side) / STEM_SIDES
				var radial := Vector3(-sin(turn * TAU), 0.0, -cos(turn * TAU))
				vertices.append(radial + Vector3(0.0, along, 0.0))
				normals.append(radial)
				uv.append(Vector2(turn, along))
				uv2.append(Vector2(tube, 0.0))
		for ring in STEM_RINGS:
			for side in STEM_SIDES:
				var a := base + ring * (STEM_SIDES + 1) + side
				var b := a + STEM_SIDES + 1
				var outward := normals[a] + normals[a + 1]
				_triangle(vertices, indices, a, a + 1, b, outward)
				_triangle(vertices, indices, a + 1, b + 1, b, outward)
	return _kit(vertices, normals, uv, uv2, indices)

## Leaf cards per stratum on a Fibonacci ball, top first, so the lowest cards go first when
## leaf area falls (a crown browsed from below).
static func foliage_kit() -> ArrayMesh:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var uv := PackedVector2Array()
	var uv2 := PackedVector2Array()
	var custom0 := PackedFloat32Array()
	var indices := PackedInt32Array()
	for stratum in 3:
		var cards := LOW_CARDS if stratum == 0 else TIP_CARDS
		for card in cards:
			var height := 1.0 - 2.0 * (card + 0.5) / cards
			var ring := sqrt(maxf(0.0, 1.0 - height * height))
			var direction := Vector3(ring * cos(card * GOLDEN_ANGLE), height, ring * sin(card * GOLDEN_ANGLE))
			var depth := 0.55 + 0.45 * fposmod(card * 0.618034, 1.0)
			var normal := (direction * 0.7 + Vector3.UP * 0.3).normalized()
			var reference := Vector3.RIGHT if absf(normal.y) > 0.99 else Vector3.UP
			var tangent := normal.cross(reference).normalized().rotated(normal, card * 1.7)
			var base := vertices.size()
			for corner in [Vector2(0, 0), Vector2(1, 0), Vector2(1, 1), Vector2(0, 1)]:
				vertices.append(direction * depth)
				normals.append(normal)
				uv.append(corner)
				uv2.append(Vector2(stratum, card))
				custom0.append_array(PackedFloat32Array([tangent.x, tangent.y, tangent.z, 0.0]))
			indices.append_array(PackedInt32Array([base, base + 1, base + 2, base, base + 2, base + 3]))
	return _kit(vertices, normals, uv, uv2, indices, custom0)

## FRUITS unit spheres (kind 0) and THORNS four-sided cones along +y (kind 1).
static func organ_kit() -> ArrayMesh:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var uv := PackedVector2Array()
	var uv2 := PackedVector2Array()
	var indices := PackedInt32Array()
	const SIDES := 6
	const BANDS := 4
	for fruit in FRUITS:
		var base := vertices.size()
		var points: Array[Vector3] = [Vector3.UP]
		for band in range(1, BANDS):
			var polar := PI * band / BANDS
			for side in SIDES:
				points.append(Vector3(sin(polar) * cos(TAU * side / SIDES), cos(polar), sin(polar) * sin(TAU * side / SIDES)))
		points.append(Vector3.DOWN)
		for point in points:
			vertices.append(point)
			normals.append(point)
			uv.append(Vector2.ZERO)
			uv2.append(Vector2(0, fruit))
		var bottom := base + points.size() - 1
		for side in SIDES:
			var next := (side + 1) % SIDES
			_triangle(vertices, indices, base, base + 1 + side, base + 1 + next, vertices[base + 1 + side])
			var last := base + 1 + (BANDS - 2) * SIDES
			_triangle(vertices, indices, bottom, last + next, last + side, vertices[last + side])
			for band in BANDS - 2:
				var ring := base + 1 + band * SIDES
				_triangle(vertices, indices, ring + side, ring + SIDES + side, ring + SIDES + next, vertices[ring + SIDES + side])
				_triangle(vertices, indices, ring + side, ring + SIDES + next, ring + next, vertices[ring + next])
	for thorn in THORNS:
		var base := vertices.size()
		var points: Array[Vector3] = [Vector3.UP, Vector3(1, 0, 0), Vector3(0, 0, 1), Vector3(-1, 0, 0), Vector3(0, 0, -1)]
		for point in points:
			vertices.append(point)
			normals.append((point + Vector3.UP * 0.25).normalized())
			uv.append(Vector2.ZERO)
			uv2.append(Vector2(1, thorn))
		for side in 4:
			var a := base + 1 + side
			var b := base + 1 + (side + 1) % 4
			_triangle(vertices, indices, base, a, b, vertices[a] + vertices[b])
		_triangle(vertices, indices, base + 1, base + 2, base + 3, Vector3.DOWN)
		_triangle(vertices, indices, base + 1, base + 3, base + 4, Vector3.DOWN)
	return _kit(vertices, normals, uv, uv2, indices)
