class_name FloraTraitPages
extends RefCounted
## Dual-snapshot PlantMorphology pages for FloraDioramaRenderer: the previous and current
## committed rows as RGBA32F textures (six texels per row, 256 rows per line) and the blend
## between them by snapshot time. Same layout and carry-over rules as FloraV2Renderer, which
## this replaces; delete the copy there when the V2 cutout renderer is retired.

const ROW_SLOTS := 256
const ROW_FLOATS := 24
const ROW_TEXELS := 6
## Flora commits every 30 ticks (FloraV2System cadence); used until two commits were seen.
const DEFAULT_COMMIT_TICKS := 30

enum Change { NONE, TRAITS, MEMBERSHIP }

var ids := PackedInt64Array()
var positions := PackedFloat32Array()
var previous_rows := PackedFloat32Array()
var current_rows := PackedFloat32Array()
var prev_texture: ImageTexture
var curr_texture: ImageTexture
var row_count := 0
var blend := 1.0
var _capacity := 0
var _commit_tick := -1
var _commit_interval := DEFAULT_COMMIT_TICKS

## Commits get_flora_trait_state(). Returns a Change; invalid or empty rows clear the pages
## and return MEMBERSHIP when something was drawn before.
func commit(state: Dictionary) -> Change:
	var next_ids: PackedInt64Array = state.get("ids", PackedInt64Array())
	var texels: PackedFloat32Array = state.get("texels", PackedFloat32Array())
	var next_positions: PackedFloat32Array = state.get("positions", PackedFloat32Array())
	if next_ids.is_empty() or texels.size() != next_ids.size() * ROW_FLOATS or next_positions.size() != next_ids.size() * 3:
		var had_rows := row_count > 0
		clear()
		return Change.MEMBERSHIP if had_rows else Change.NONE
	var membership := next_ids != ids
	if not membership and texels == current_rows:
		return Change.NONE
	previous_rows = _carry_previous(next_ids, texels, next_positions) if membership else current_rows
	ids = next_ids
	positions = next_positions
	current_rows = texels
	row_count = ids.size()
	if row_count > _capacity:
		_capacity = maxi(ROW_SLOTS, _capacity)
		while _capacity < row_count:
			_capacity *= 2
		prev_texture = null
		curr_texture = null
	prev_texture = _upload(prev_texture, page(previous_rows, _capacity))
	curr_texture = _upload(curr_texture, page(current_rows, _capacity))
	var tick := int(state.get("tick_count", 0))
	if _commit_tick >= 0 and tick > _commit_tick:
		_commit_interval = tick - _commit_tick
	_commit_tick = tick
	blend = -1.0
	advance(tick)
	return Change.MEMBERSHIP if membership else Change.TRAITS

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
	row_count = 0
	ids = PackedInt64Array()
	positions = PackedFloat32Array()
	previous_rows = PackedFloat32Array()
	current_rows = PackedFloat32Array()
	_commit_tick = -1
	_commit_interval = DEFAULT_COMMIT_TICKS
	blend = 1.0

## Row r occupies texels 6 (r % 256) .. +5 of line r / 256.
static func page(rows: PackedFloat32Array, capacity: int) -> Image:
	var padded := rows.duplicate()
	padded.resize(capacity * ROW_FLOATS)
	return Image.create_from_data(ROW_SLOTS * ROW_TEXELS, capacity / ROW_SLOTS, false, Image.FORMAT_RGBAF, padded.to_byte_array())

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
			out.append_array(current_rows.slice(start * ROW_FLOATS, old * ROW_FLOATS))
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
		out.append_array(texels.slice(row * ROW_FLOATS, (row + 1) * ROW_FLOATS))
		row += 1
	return out
