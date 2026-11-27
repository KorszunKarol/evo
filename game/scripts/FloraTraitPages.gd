class_name FloraTraitPages
extends RefCounted
## Dual-snapshot plant morphology pages for FloraDioramaRenderer: the previous and current
## committed rows as RGBA32F textures (texel_width texels per row, 256 rows per line) and the
## blend between them by snapshot time. Two row schemas, chosen by the state's texel_width:
##   6 texels  schema_version 2, the locked FloraV2 PlantMorphology (24 floats)
##   11 texels schema_version 3, PlantMorphologyV3 (44 floats,
##             analysis/flora_v3_architecture/flora_v3.hpp)
## Same carry-over rules as FloraV2Renderer, which this replaces; delete the copy there when the
## V2 cutout renderer is retired.

const ROW_SLOTS := 256
const V2_TEXELS := 6
const V3_TEXELS := 11
## Flora commits every 30 ticks (FloraV2System cadence); used until two commits were seen.
const DEFAULT_COMMIT_TICKS := 30

enum Change { NONE, TRAITS, MEMBERSHIP }

var ids := PackedInt64Array()
var positions := PackedFloat32Array()
## CPU copy used by the GDScript fallback. Native commits write the previous image directly.
var previous_rows := PackedFloat32Array()
var current_rows := PackedFloat32Array()
var prev_texture: ImageTexture
var curr_texture: ImageTexture
var row_count := 0
## Texels per row of the committed pages (V2_TEXELS or V3_TEXELS); row_floats = 4 x texels.
var texel_width := V2_TEXELS
var row_floats := 4 * V2_TEXELS
var blend := 1.0
var _capacity := 0
var _commit_tick := -1
var _commit_interval := DEFAULT_COMMIT_TICKS
var _active_packer: Object

func has_native_packer(packer: Object) -> bool:
	return is_instance_valid(packer) and packer.has_method("prepare_flora_trait_pages")

static func is_v3(state: Dictionary) -> bool:
	return int(state.get("texel_width", V2_TEXELS)) == V3_TEXELS

## Commits get_flora_trait_state() (6 texels) or get_flora_v3_trait_state() (11 texels).
## Returns a Change; invalid or empty rows clear the pages and return MEMBERSHIP when
## something was drawn before. A schema switch restarts both pages from the new rows.
func commit(state: Dictionary, page_packer: Object = null) -> Change:
	var next_ids: PackedInt64Array = state.get("ids", PackedInt64Array())
	var texels: PackedFloat32Array = state.get("texels", PackedFloat32Array())
	var next_positions: PackedFloat32Array = state.get("positions", PackedFloat32Array())
	var width := int(state.get("texel_width", V2_TEXELS))
	var tick := int(state.get("tick_count", 0))
	if has_native_packer(page_packer):
		return _commit_native(page_packer, next_ids, next_positions, texels, width, tick)
	_active_packer = null
	if width not in [V2_TEXELS, V3_TEXELS] or next_ids.is_empty() or texels.size() != next_ids.size() * 4 * width or next_positions.size() != next_ids.size() * 3:
		var had_rows := row_count > 0
		clear()
		return Change.MEMBERSHIP if had_rows else Change.NONE
	if width != texel_width:
		clear()
		texel_width = width
		row_floats = 4 * width
		_capacity = 0
		prev_texture = null
		curr_texture = null
	var membership := next_ids != ids
	if not membership and texels == current_rows:
		return Change.NONE
	previous_rows = _carry_previous(next_ids, texels, next_positions) if membership else current_rows
	if next_ids.size() > _capacity:
		_capacity = maxi(ROW_SLOTS, _capacity)
		while _capacity < next_ids.size():
			_capacity *= 2
		prev_texture = null
		curr_texture = null
	if membership:
		prev_texture = _upload(prev_texture, page(previous_rows, _capacity, texel_width))
	else:
		var old_prev := prev_texture
		prev_texture = curr_texture
		curr_texture = old_prev
	curr_texture = _upload(curr_texture, page(texels, _capacity, texel_width))
	_finish_commit(next_ids, next_positions, texels, tick)
	return Change.MEMBERSHIP if membership else Change.TRAITS

func _commit_native(packer: Object, next_ids: PackedInt64Array, next_positions: PackedFloat32Array,
		texels: PackedFloat32Array, width: int, tick: int) -> Change:
	var packed: Dictionary = packer.call("prepare_flora_trait_pages", next_ids, next_positions, texels,
		width, row_count == 0 or _active_packer != packer)
	if packed.is_empty():
		var had_rows := row_count > 0
		clear()
		return Change.MEMBERSHIP if had_rows else Change.NONE
	var change: Change = packed.change
	if change == Change.NONE:
		return Change.NONE
	if packed.restart:
		clear()
	_active_packer = packer
	texel_width = width
	row_floats = 4 * width
	_capacity = packed.capacity
	if change == Change.MEMBERSHIP:
		prev_texture = _upload(prev_texture, _page_image(packed.prev_bytes, _capacity, width))
	else:
		var old_prev := prev_texture
		prev_texture = curr_texture
		curr_texture = old_prev
	curr_texture = _upload(curr_texture, _page_image(packed.curr_bytes, _capacity, width))
	_finish_commit(next_ids, next_positions, texels, tick)
	return change

func _finish_commit(next_ids: PackedInt64Array, next_positions: PackedFloat32Array,
		texels: PackedFloat32Array, tick: int) -> void:
	ids = next_ids
	positions = next_positions
	current_rows = texels
	row_count = ids.size()
	if _commit_tick >= 0 and tick > _commit_tick:
		_commit_interval = tick - _commit_tick
	_commit_tick = tick
	blend = -1.0
	advance(tick)

## Continuous geometry reaches the current commit one commit interval after it arrived.
## Returns whether the blend changed.
func advance(tick: int) -> bool:
	if row_count == 0:
		return false
	var next := clampf(float(tick - _commit_tick) / float(maxi(1, _commit_interval)), 0.0, 1.0)
	if next == blend:
		return false
	blend = next
	return true

func clear() -> void:
	_active_packer = null
	row_count = 0
	ids = PackedInt64Array()
	positions = PackedFloat32Array()
	previous_rows = PackedFloat32Array()
	current_rows = PackedFloat32Array()
	_commit_tick = -1
	_commit_interval = DEFAULT_COMMIT_TICKS
	blend = 1.0

## Row r occupies texels width * (r % 256) .. + width - 1 of line r / 256.
static func page(rows: PackedFloat32Array, capacity: int, width := V2_TEXELS) -> Image:
	var padded := rows.duplicate()
	padded.resize(capacity * 4 * width)
	return _page_image(padded.to_byte_array(), capacity, width)

static func _page_image(bytes: PackedByteArray, capacity: int, width: int) -> Image:
	return Image.create_from_data(ROW_SLOTS * width, capacity / ROW_SLOTS, false, Image.FORMAT_RGBAF, bytes)

static func _upload(texture: ImageTexture, image: Image) -> ImageTexture:
	if texture == null or texture.get_size() != Vector2(image.get_size()):
		return ImageTexture.create_from_image(image)
	texture.update(image)
	return texture

## Previous rows aligned with the new ids. Survivors keep their last committed row; a newborn,
## or a plant that took over an emptied seat, starts from its own row on both pages. Rows come
## in seat order (z, then x) and a plant never changes seat, so one merge pass matches them.
func _carry_previous(next_ids: PackedInt64Array, texels: PackedFloat32Array, next_positions: PackedFloat32Array) -> PackedFloat32Array:
	var out := PackedFloat32Array()
	var count := next_ids.size()
	var old_count := ids.size()
	var row := 0
	var old := 0
	while row < count:
		if old < old_count and next_ids[row] == ids[old]:
			var start := old
			while row < count and old < old_count and next_ids[row] == ids[old]:
				row += 1
				old += 1
			out.append_array(current_rows.slice(start * row_floats, old * row_floats))
			continue
		var old_z := positions[3 * old + 2] if old < old_count else INF
		var old_x := positions[3 * old] if old < old_count else INF
		var z := next_positions[3 * row + 2]
		var x := next_positions[3 * row]
		if old_z < z or (old_z == z and old_x < x):
			old += 1
			continue
		if old_z == z and old_x == x:
			old += 1
		out.append_array(texels.slice(row * row_floats, (row + 1) * row_floats))
		row += 1
	return out
