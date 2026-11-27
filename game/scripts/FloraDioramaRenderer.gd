class_name FloraDioramaRenderer
extends Node3D
## FloraBiomesV2 plants (EVOL_FLORA_V2) drawn as Earthy Naturalist Diorama botanical kits
## (tools/look/blender/diorama_flora_kit.py). Each plant row picks a growth form from its own
## traits (form_weights), never from species or identity; the kit is a unit-tall form that the
## GPU scales to the row's height, crown, stem radius, leaf area, browse line, fruit and leaf
## colour (res://assets/shaders/diorama_flora.gdshaderinc). Rows are either the six-texel
## FloraV2 PlantMorphology or the eleven-texel PlantMorphologyV3 (FloraTraitPages).
##
## Draw structure: one MultiMeshInstance3D per (form, 32 m tile), so tiles frustum-cull and
## groundcover fades out by visibility range. Instances carry only the seat transform (an
## ambient sub-cell jitter and yaw hashed from the seat) and the row index; traits stay on the
## dual-snapshot pages (FloraTraitPages). Instance buffers are rebuilt only when membership
## or a plant's quantised form choice changes; a trait-only commit uploads two textures.
## Same API as FloraV2Renderer, so PlantRenderer can host either.
##
## Tile packing runs natively when `tile_packer` (the EvolutionSimNode) offers
##   pack_flora_diorama_tiles(positions, rows, texel_width, cell_metres, tile_metres, row_slots)
##     -> {choices: PackedInt32Array, keys: Array[Vector3i], buffers: Array[PackedFloat32Array],
##         aabbs: Array[AABB]}
## which must equal classify() and _place_instances() here: same form weights, seat jitter,
## instance layout (16 floats: 3x4 basis/origin rows, row % row_slots, row / row_slots, dither
## lo, hi) and tile keys (form, floor(x / tile), floor(z / tile)). Otherwise the GDScript path
## below does the same work without per-row allocation.

enum Form { FERN, GRASS, REED, BRAMBLE, BROADLEAF, CONIFER }
const KIT_DIR := "res://assets/look/diorama/"
const KIT_NAMES: Array[String] = ["fern", "grass_clump", "reeds", "bramble", "broadleaf_tree", "conifer_tree"]
const TILE_METRES := 32.0
## Per form: visibility range end in metres (0 = always drawn), shadow casting, wind
## stiffness and sway (fraction of height), all viewer-only.
const VISIBLE_TO: Array[float] = [80.0, 60.0, 90.0, 150.0, 0.0, 0.0]
## Half a tile diagonal: a tile's AABB centre is at most this much nearer than its farthest seat.
const TILE_RANGE_MARGIN := 24.0
const CASTS_SHADOW: Array[bool] = [false, false, false, true, true, true]
const STIFFNESS: Array[float] = [1.3, 1.0, 1.5, 2.5, 4.0, 5.0]
const SWAY: Array[float] = [0.08, 0.16, 0.08, 0.03, 0.02, 0.015]
## Widest crown radius / height in kit units (diorama_scale): a grass sward spreads wide. The
## bramble kit is already 0.75 as wide as tall; past 1.15 (crown 0.87 x height) its canes read
## as horizontal rods at eye level.
const MAX_SPREAD: Array[float] = [2.2, 3.0, 1.8, 1.15, 1.8, 1.8]
## Woody forms dither out this close to the camera (metres, start .. fully drawn), so a shrub
## or trunk the eye-level camera stands in never fills the frame. 0 keeps groundcover drawn.
const NEAR_FADE: Array[Vector2] = [Vector2.ZERO, Vector2.ZERO, Vector2.ZERO, Vector2(0.5, 1.6), Vector2(0.6, 2.0), Vector2(0.6, 2.0)]
const INSTANCE_FLOATS := 16
## Fruit look per form: bramble berries stay dark and muted, reed fruit is a cattail head.
const FRUIT_COLOURS := {Form.BRAMBLE: Color(0.17, 0.06, 0.09), Form.REED: Color(0.30, 0.18, 0.09)}

## Growth-form boundaries (metres, or tip_span / height). Each is a smooth band; a plant in a
## band draws in both forms with a complementary dither (diorama_dither_out).
## Schema 2 (FloraV2 rows) uses wood, height and tip_span; schema 3 uses the V3 traits below.
## Shorter than HERB_HEIGHT, or without wood (stem_radius 0), a plant is groundcover.
const HERB_HEIGHT := 0.25
const REED_HEIGHT := Vector2(0.55, 0.85)
const FERN_SPREAD := Vector2(0.3, 0.6)
const TREE_HEIGHT := Vector2(1.6, 2.6)
const CONIFER_SPREAD := Vector2(0.2, 0.45)
## Schema 3. Zero stems is groundcover: dissected fronds (dissection) or broad laminae (low
## blade_aspect) read as fern; narrow blades as grass, and the toughest, narrowest (high
## blade_aspect, which rises with LMA) as reed. A single stem is a tree once tall; a multi-stem
## plant stays a shrub until it is as tall as a coppiced tree. Needles come from leaf mass per
## area, x = (lma - 40) / 200 (morphology.hpp).
const FERN_DISSECTION := Vector2(0.3, 0.55)
const BLADE_ASPECT := Vector2(4.0, 8.0)
const REED_ASPECT := Vector2(18.0, 24.0)
const COPPICE_HEIGHT := Vector2(5.0, 7.0)
const CONIFER_LMA := Vector2(0.4, 0.65)
## A second form with less than this share is dropped; shares quantise to the 16 dither levels.
const BLEND_MIN := 0.12
## Seats sit at x = (0.3 | 0.7) cell, z = 0.5 cell; jitter keeps each plant inside its half cell.
const JITTER := Vector2(0.14, 0.3)

const BARK_SHADER := preload("res://assets/shaders/diorama_bark.gdshader")
const FOLIAGE_SHADER := preload("res://assets/shaders/diorama_foliage.gdshader")

var pages := FloraTraitPages.new()
var kits: Array[ArrayMesh] = []
var materials: Array[ShaderMaterial] = []
var tiles: Dictionary[Vector3i, MultiMeshInstance3D] = {}
## Per row: primary form, secondary form, primary share in 1/16ths (the rebuild key).
var choices := PackedInt32Array()
var cell_metres := 1.0
## Optional native tile packer (EvolutionSimNode); see the class notes.
var tile_packer: Object = null

func setup() -> void:
	name = "FloraDiorama"
	var manifest: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(KIT_DIR + "kits.json"))
	var albedo: Texture2D = load(KIT_DIR + "foliage_albedo.png")
	var normal: Texture2D = load(KIT_DIR + "foliage_normal.png")
	var bark: Texture2D = load(KIT_DIR + "bark_albedo.png")
	var bark_normal: Texture2D = load(KIT_DIR + "bark_normal.png")
	const PBR_TEX := "res://assets/vendor/pbr/textures/"
	var has_oak_pbr := ResourceLoader.exists(PBR_TEX + "oak_bark_diffuse.jpg") and ResourceLoader.exists(PBR_TEX + "oak_bark_nor_gl.jpg")
	var has_pine_pbr := ResourceLoader.exists(PBR_TEX + "pine_bark_diffuse.jpg") and ResourceLoader.exists(PBR_TEX + "pine_bark_nor_gl.jpg")
	var oak_pbr := [load(PBR_TEX + "oak_bark_diffuse.jpg"), load(PBR_TEX + "oak_bark_nor_gl.jpg"), load(PBR_TEX + "oak_bark_rough.jpg"), load(PBR_TEX + "oak_bark_displacement.jpg")] if has_oak_pbr else []
	var pine_pbr := [load(PBR_TEX + "pine_bark_diffuse.jpg"), load(PBR_TEX + "pine_bark_nor_gl.jpg"), load(PBR_TEX + "pine_bark_rough.jpg"), load(PBR_TEX + "pine_bark_displacement.jpg")] if has_pine_pbr else []
	for form in KIT_NAMES.size():
		var metrics: Dictionary = manifest.kits[KIT_NAMES[form]]
		var mesh := _kit_mesh(KIT_DIR + metrics.file)
		for surface in mesh.get_surface_count():
			var material := ShaderMaterial.new()
			var leaf := _surface_part(mesh, surface) == 1
			material.shader = FOLIAGE_SHADER if leaf else BARK_SHADER
			material.set_shader_parameter("kit_crown_radius", metrics.crown_radius)
			material.set_shader_parameter("kit_trunk_radius", maxf(metrics.trunk_radius, 1e-3))
			material.set_shader_parameter("kit_leaf_area", Vector2(metrics.leaf_area[0], metrics.leaf_area[1]))
			material.set_shader_parameter("kit_crown_mid", metrics.crown_mid)
			material.set_shader_parameter("kit_stiffness", STIFFNESS[form])
			material.set_shader_parameter("kit_sway", SWAY[form])
			material.set_shader_parameter("kit_groundcover", form <= Form.REED)
			material.set_shader_parameter("kit_max_spread", MAX_SPREAD[form])
			material.set_shader_parameter("kit_far_fade", VISIBLE_TO[form])
			material.set_shader_parameter("kit_near_fade", NEAR_FADE[form])
			if leaf:
				material.set_shader_parameter("foliage_albedo", albedo)
				material.set_shader_parameter("foliage_normal", normal)
			else:
				var pbr_set: Array = pine_pbr if (form == Form.CONIFER and has_pine_pbr) else (oak_pbr if (form in [Form.BROADLEAF, Form.BRAMBLE] and has_oak_pbr) else [])
				if pbr_set.size() == 4 and pbr_set[0] != null and pbr_set[1] != null:
					material.set_shader_parameter("bark_albedo", pbr_set[0])
					material.set_shader_parameter("bark_normal", pbr_set[1])
					material.set_shader_parameter("bark_roughness", pbr_set[2])
					material.set_shader_parameter("bark_height", pbr_set[3])
					material.set_shader_parameter("use_pbr_bark", true)
				else:
					material.set_shader_parameter("bark_albedo", bark)
					material.set_shader_parameter("bark_normal", bark_normal)
					material.set_shader_parameter("use_pbr_bark", false)
				material.set_shader_parameter("kit_fruit_slots", float(maxi(1, int(metrics.fruits))))
				material.set_shader_parameter("kit_fruit_mid", float(metrics.get("fruit_mid", 0.0)))
				if FRUIT_COLOURS.has(form):
					material.set_shader_parameter("fruit_color", FRUIT_COLOURS[form])
			mesh.surface_set_material(surface, material)
			materials.append(material)
		kits.append(mesh)

func is_active() -> bool:
	return pages.row_count > 0

## Consumes get_flora_trait_state() or get_flora_v3_trait_state(). Returns whether flora rows
## are present.
func apply_state(state: Dictionary) -> bool:
	var change := pages.commit(state, tile_packer)
	if change == FloraTraitPages.Change.NONE:
		return is_active()
	if not is_active():
		_clear_tiles()
		return false
	cell_metres = float(state.get("landscape_cell_size", cell_metres))
	if has_native_packer():
		if pages.has_native_packer(tile_packer):
			var previous := choices if change == FloraTraitPages.Change.TRAITS else PackedInt32Array()
			var packed: Dictionary = tile_packer.call("pack_flora_diorama_tiles", pages.positions, pages.current_rows,
				pages.texel_width, cell_metres, TILE_METRES, FloraTraitPages.ROW_SLOTS, previous)
			if packed.tiles_changed:
				choices = packed.choices
				_upload_tiles(packed.keys, packed.buffers, packed.aabbs)
		else:
			var packed: Dictionary = tile_packer.call("pack_flora_diorama_tiles", pages.positions, pages.current_rows,
				pages.texel_width, cell_metres, TILE_METRES, FloraTraitPages.ROW_SLOTS)
			var native: PackedInt32Array = packed.get("choices", PackedInt32Array())
			if change == FloraTraitPages.Change.MEMBERSHIP or native != choices:
				choices = native
				_upload_tiles(packed.get("keys", []), packed.get("buffers", []), packed.get("aabbs", []))
	else:
		var next := classify(pages.current_rows, pages.row_count, pages.texel_width)
		if change == FloraTraitPages.Change.MEMBERSHIP or next != choices:
			choices = next
			_place_instances()
	for material in materials:
		material.set_shader_parameter("flora_texels", pages.texel_width)
		material.set_shader_parameter("flora_prev", pages.prev_texture)
		material.set_shader_parameter("flora_curr", pages.curr_texture)
		material.set_shader_parameter("flora_blend", pages.blend)
	return true

func has_native_packer() -> bool:
	return tile_packer != null and is_instance_valid(tile_packer) and tile_packer.has_method("pack_flora_diorama_tiles")

func set_presentation_tick(tick: int) -> void:
	if pages.advance(tick):
		for material in materials:
			material.set_shader_parameter("flora_blend", pages.blend)

func clear() -> void:
	pages.clear()
	choices = PackedInt32Array()
	_clear_tiles()

# ---- Growth form ------------------------------------------------------------------------------

## Share of each Form for one plant row at float offset `o` (sums to 1). `texels` is the row
## schema's width (FloraTraitPages.V2_TEXELS or V3_TEXELS).
static func form_weights(rows: PackedFloat32Array, o: int, texels := FloraTraitPages.V2_TEXELS) -> PackedFloat32Array:
	var w := PackedFloat32Array()
	w.resize(Form.size())
	weights_into(rows, o, texels, w)
	return w

## form_weights() written into `w` (Form.size() floats, shared by reference): no allocation.
static func weights_into(rows: PackedFloat32Array, o: int, texels: int, w: PackedFloat32Array) -> void:
	w.fill(0.0)
	var v3 := texels == FloraTraitPages.V3_TEXELS
	var height := rows[o]
	var groundcover: bool
	if v3:
		groundcover = rows[o + 4] < 0.5
	else:
		groundcover = rows[o + 8] <= 0.0 or height < HERB_HEIGHT
	if groundcover:
		var fern: float
		var reed: float
		if v3:
			# Dissected fronds or broad laminae are fern; narrow blades grass; the toughest reed.
			fern = maxf(smoothstep(FERN_DISSECTION.x, FERN_DISSECTION.y, rows[o + 9]), 1.0 - smoothstep(BLADE_ASPECT.x, BLADE_ASPECT.y, rows[o + 10]))
			reed = (1.0 - fern) * smoothstep(REED_ASPECT.x, REED_ASPECT.y, rows[o + 10])
		else:
			# Spreading groundcover is fern; narrow groundcover is grass, or reed once it is tall.
			fern = smoothstep(FERN_SPREAD.x, FERN_SPREAD.y, rows[o + 11] / maxf(height, 0.05))
			reed = (1.0 - fern) * smoothstep(REED_HEIGHT.x, REED_HEIGHT.y, height)
		w[Form.FERN] = fern
		w[Form.REED] = reed
		w[Form.GRASS] = 1.0 - fern - reed
		return
	# PlantMorphologyV3: a multi-stem plant stays a shrub until it is as tall as a coppiced tree.
	var band := COPPICE_HEIGHT if v3 and rows[o + 4] >= 1.5 else TREE_HEIGHT
	var tree := smoothstep(band.x, band.y, height)
	var conifer := tree * conifer_share(rows, o, texels)
	w[Form.CONIFER] = conifer
	w[Form.BROADLEAF] = tree - conifer
	w[Form.BRAMBLE] = 1.0 - tree

## Needle-leaved share of a tree. Schema 3: leaf mass per area (high LMA -> needles).
## Schema 2 has no LMA: a narrow stem network (small tip span for its height) reads as a
## columnar conifer.
static func conifer_share(rows: PackedFloat32Array, o: int, texels := FloraTraitPages.V2_TEXELS) -> float:
	if texels == FloraTraitPages.V3_TEXELS:
		return smoothstep(CONIFER_LMA.x, CONIFER_LMA.y, (rows[o + 8] - 40.0) / 200.0)
	var spread := rows[o + 11] / maxf(rows[o], 0.05)
	return 1.0 - smoothstep(CONIFER_SPREAD.x, CONIFER_SPREAD.y, spread)

## Packs each row's two strongest forms and the first's share in 1/16ths: primary | secondary
## << 4 | share << 8. Share 16 means a single form.
static func classify(rows: PackedFloat32Array, count: int, texels := FloraTraitPages.V2_TEXELS) -> PackedInt32Array:
	var out := PackedInt32Array()
	out.resize(count)
	var w := PackedFloat32Array()
	w.resize(Form.size())
	for row in count:
		weights_into(rows, row * 4 * texels, texels, w)
		var first := 0
		for form in range(1, w.size()):
			if w[form] > w[first]:
				first = form
		var second := 0 if first != 0 else 1
		for form in w.size():
			if form != first and w[form] > w[second]:
				second = form
		var share := 16
		if w[second] >= BLEND_MIN:
			share = clampi(roundi(16.0 * w[first] / (w[first] + w[second])), 8, 16)
		out[row] = first | (second << 4) | (share << 8)
	return out

# ---- Instances --------------------------------------------------------------------------------

## One (form, tile) MultiMesh under construction. A seat lies inside its tile, so the box
## only tracks heights: the lowest root and the highest top.
class TileBuild:
	var buffer := PackedFloat32Array()
	var count := 0
	var floor_y := INF
	var top_y := -INF
	var reach := 0.0

## AMBIENT: a fixed function of the seat position (an R2 sequence), never of identity or state.
static func seat_hash(x: float, z: float) -> Vector3:
	return Vector3(fposmod(x * 0.7548777 + z * 0.5698403, 1.0), fposmod(x * 0.5698403 + z * 0.4301597 + 0.31, 1.0),
		fposmod(x * 0.3247179 + z * 0.8191725 + 0.67, 1.0))

## Instance origin of committed row `row`: the seat plus the ambient sub-cell jitter, plus the
## PlantMorphologyV3 anchor offsets (t10.zw; both zero while two bases may share a seat).
func seat_of(row: int) -> Vector3:
	var x := pages.positions[3 * row]
	var z := pages.positions[3 * row + 2]
	var seat := jittered(x, pages.positions[3 * row + 1], z, seat_hash(x, z), cell_metres)
	if pages.texel_width == FloraTraitPages.V3_TEXELS:
		var o := row * pages.row_floats
		seat += Vector3(pages.current_rows[o + 42], 0.0, pages.current_rows[o + 43])
	return seat

## The seat moved by its ambient hash `h` (seat_hash) within its half cell.
static func jittered(x: float, y: float, z: float, h: Vector3, cell: float) -> Vector3:
	return Vector3(x + (h.y - 0.5) * 2.0 * JITTER.x * cell, y, z + (h.z - 0.5) * 2.0 * JITTER.y * cell)

func _place_instances() -> void:
	var builds: Dictionary[Vector3i, TileBuild] = {}
	var rows := pages.current_rows
	var positions := pages.positions
	var stride := pages.row_floats
	var v3 := pages.texel_width == FloraTraitPages.V3_TEXELS
	for row in pages.row_count:
		var o := row * stride
		var x := positions[3 * row]
		var z := positions[3 * row + 2]
		var h := seat_hash(x, z)
		var seat := jittered(x, positions[3 * row + 1], z, h, cell_metres)
		var reach := maxf(rows[o + 1], 0.3 * rows[o])
		if v3:
			seat.x += rows[o + 42]
			seat.z += rows[o + 43]
		else:
			reach += absf(rows[o + 5]) + absf(rows[o + 6])
		var choice := choices[row]
		var share := float(choice >> 8) / 16.0
		_emit(builds, choice & 15, seat, h.x, row, 0.0, share, rows[o], reach)
		if share < 1.0:
			_emit(builds, (choice >> 4) & 15, seat, h.x, row, share, 1.0, rows[o], reach)
	var keys: Array[Vector3i] = []
	var buffers: Array[PackedFloat32Array] = []
	var aabbs: Array[AABB] = []
	for key in builds:
		var build := builds[key]
		build.buffer.resize(build.count * INSTANCE_FLOATS)
		var margin := build.reach * 1.8 + 1.0
		var low := Vector3(key.y * TILE_METRES - margin, build.floor_y - 2.0, key.z * TILE_METRES - margin)
		var high := Vector3((key.y + 1) * TILE_METRES + margin, build.top_y, (key.z + 1) * TILE_METRES + margin)
		keys.append(key)
		buffers.append(build.buffer)
		aabbs.append(AABB(low, high - low))
	_upload_tiles(keys, buffers, aabbs)

## Shows exactly the given tiles (MultiMesh buffers of INSTANCE_FLOATS per instance and their
## culling boxes) and hides every other tile.
func _upload_tiles(keys: Array, buffers: Array, aabbs: Array) -> void:
	var shown := {}
	for i in keys.size():
		var key: Vector3i = keys[i]
		var buffer: PackedFloat32Array = buffers[i]
		var instance: MultiMeshInstance3D = tiles.get(key)
		if instance == null:
			instance = _new_tile(key)
		instance.multimesh.instance_count = buffer.size() / INSTANCE_FLOATS
		instance.multimesh.buffer = buffer
		instance.custom_aabb = aabbs[i]
		instance.visible = true
		shown[key] = true
	for key in tiles:
		if not shown.has(key):
			tiles[key].multimesh.instance_count = 0
			tiles[key].visible = false

func _emit(builds: Dictionary[Vector3i, TileBuild], form: int, seat: Vector3, turn: float, row: int, lo: float, hi: float, height: float, reach: float) -> void:
	var key := Vector3i(form, floori(seat.x / TILE_METRES), floori(seat.z / TILE_METRES))
	var build: TileBuild = builds.get(key)
	if build == null:
		build = TileBuild.new()
		builds[key] = build
	var i := build.count * INSTANCE_FLOATS
	if i + INSTANCE_FLOATS > build.buffer.size():
		build.buffer.resize(maxi(64 * INSTANCE_FLOATS, 2 * build.buffer.size()))
	build.count += 1
	var b := build.buffer
	var c := cos(turn * TAU)
	var s := sin(turn * TAU)
	b[i] = c; b[i + 1] = 0.0; b[i + 2] = s; b[i + 3] = seat.x
	b[i + 4] = 0.0; b[i + 5] = 1.0; b[i + 6] = 0.0; b[i + 7] = seat.y
	b[i + 8] = -s; b[i + 9] = 0.0; b[i + 10] = c; b[i + 11] = seat.z
	b[i + 12] = float(row % FloraTraitPages.ROW_SLOTS); b[i + 13] = float(row / FloraTraitPages.ROW_SLOTS)
	b[i + 14] = lo; b[i + 15] = hi
	build.floor_y = minf(build.floor_y, seat.y)
	build.top_y = maxf(build.top_y, seat.y + height * 1.3)
	build.reach = maxf(build.reach, reach)

func _new_tile(key: Vector3i) -> MultiMeshInstance3D:
	var multimesh := MultiMesh.new()
	multimesh.transform_format = MultiMesh.TRANSFORM_3D
	multimesh.use_custom_data = true
	multimesh.mesh = kits[key.x]
	var instance := MultiMeshInstance3D.new()
	instance.name = "%s_%d_%d" % [KIT_NAMES[key.x], key.y, key.z]
	instance.multimesh = multimesh
	instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_ON if CASTS_SHADOW[key.x] else GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	# The shader fades and collapses each plant at VISIBLE_TO (diorama_lod); the tile range only
	# drops whole tiles once every seat in them is past it.
	instance.visibility_range_end = VISIBLE_TO[key.x] + TILE_RANGE_MARGIN if VISIBLE_TO[key.x] > 0.0 else 0.0
	add_child(instance)
	tiles[key] = instance
	return instance

func _clear_tiles() -> void:
	for key in tiles:
		tiles[key].multimesh.instance_count = 0
		tiles[key].visible = false

# ---- Kits -------------------------------------------------------------------------------------

static func _kit_mesh(path: String) -> ArrayMesh:
	var scene: Node = (load(path) as PackedScene).instantiate()
	var found: Array[Node] = scene.find_children("*", "MeshInstance3D", true, false)
	var mesh: ArrayMesh = (found[0] as MeshInstance3D).mesh.duplicate()
	scene.free()
	return mesh

## UV2.x of the surface's first vertex: 0 wood, 1 leaf, 2 fruit.
static func _surface_part(mesh: ArrayMesh, surface: int) -> int:
	var uv2: PackedVector2Array = mesh.surface_get_arrays(surface)[Mesh.ARRAY_TEX_UV2]
	return roundi(uv2[0].x)
