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
## Widest crown radius / height in kit units (diorama_scale): a grass sward spreads wide.
const MAX_SPREAD: Array[float] = [2.2, 3.0, 1.8, 1.8, 1.8, 1.8]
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

func setup() -> void:
	name = "FloraDiorama"
	var manifest: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(KIT_DIR + "kits.json"))
	var albedo: Texture2D = load(KIT_DIR + "foliage_albedo.png")
	var normal: Texture2D = load(KIT_DIR + "foliage_normal.png")
	var bark: Texture2D = load(KIT_DIR + "bark_albedo.png")
	var bark_normal: Texture2D = load(KIT_DIR + "bark_normal.png")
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
			if leaf:
				material.set_shader_parameter("foliage_albedo", albedo)
				material.set_shader_parameter("foliage_normal", normal)
			else:
				material.set_shader_parameter("bark_albedo", bark)
				material.set_shader_parameter("bark_normal", bark_normal)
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
	var change := pages.commit(state)
	if change == FloraTraitPages.Change.NONE:
		return is_active()
	if not is_active():
		_clear_tiles()
		return false
	cell_metres = float(state.get("landscape_cell_size", cell_metres))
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
	if texels == FloraTraitPages.V3_TEXELS:
		return _form_weights_v3(rows, o)
	var w := PackedFloat32Array()
	w.resize(Form.size())
	var height := rows[o]
	var spread := rows[o + 11] / maxf(height, 0.05)
	if rows[o + 8] <= 0.0 or height < HERB_HEIGHT:
		# Spreading groundcover is fern; narrow groundcover is grass, or reed once it is tall.
		var fern := smoothstep(FERN_SPREAD.x, FERN_SPREAD.y, spread)
		var reed := (1.0 - fern) * smoothstep(REED_HEIGHT.x, REED_HEIGHT.y, height)
		w[Form.FERN] = fern
		w[Form.REED] = reed
		w[Form.GRASS] = 1.0 - fern - reed
		return w
	var tree := smoothstep(TREE_HEIGHT.x, TREE_HEIGHT.y, height)
	var conifer := tree * conifer_share(rows, o)
	w[Form.CONIFER] = conifer
	w[Form.BROADLEAF] = tree - conifer
	w[Form.BRAMBLE] = 1.0 - tree
	return w

## PlantMorphologyV3: t0 height, t1.x stem_count, t2 (lma, dissection, blade_aspect).
static func _form_weights_v3(rows: PackedFloat32Array, o: int) -> PackedFloat32Array:
	var w := PackedFloat32Array()
	w.resize(Form.size())
	var height := rows[o]
	var stems := rows[o + 4]
	if stems < 0.5:
		var fern := maxf(smoothstep(FERN_DISSECTION.x, FERN_DISSECTION.y, rows[o + 9]), 1.0 - smoothstep(BLADE_ASPECT.x, BLADE_ASPECT.y, rows[o + 10]))
		var reed := (1.0 - fern) * smoothstep(REED_ASPECT.x, REED_ASPECT.y, rows[o + 10])
		w[Form.FERN] = fern
		w[Form.REED] = reed
		w[Form.GRASS] = 1.0 - fern - reed
		return w
	var band := TREE_HEIGHT if stems < 1.5 else COPPICE_HEIGHT
	var tree := smoothstep(band.x, band.y, height)
	var conifer := tree * conifer_share(rows, o, FloraTraitPages.V3_TEXELS)
	w[Form.CONIFER] = conifer
	w[Form.BROADLEAF] = tree - conifer
	w[Form.BRAMBLE] = 1.0 - tree
	return w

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
	for row in count:
		var w := form_weights(rows, row * 4 * texels, texels)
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

class TileBuild:
	var buffer := PackedFloat32Array()
	var low := Vector3(INF, INF, INF)
	var high := Vector3(-INF, -INF, -INF)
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
	var h := seat_hash(x, z)
	var seat := Vector3(x + (h.y - 0.5) * 2.0 * JITTER.x * cell_metres, pages.positions[3 * row + 1], z + (h.z - 0.5) * 2.0 * JITTER.y * cell_metres)
	if pages.texel_width == FloraTraitPages.V3_TEXELS:
		var o := row * pages.row_floats
		seat += Vector3(pages.current_rows[o + 42], 0.0, pages.current_rows[o + 43])
	return seat

func _place_instances() -> void:
	var builds: Dictionary[Vector3i, TileBuild] = {}
	var rows := pages.current_rows
	var positions := pages.positions
	var v3 := pages.texel_width == FloraTraitPages.V3_TEXELS
	for row in pages.row_count:
		var o := row * pages.row_floats
		var seat := seat_of(row)
		var turn := seat_hash(positions[3 * row], positions[3 * row + 2]).x
		var reach := maxf(rows[o + 1], 0.3 * rows[o])
		if not v3:
			reach += absf(rows[o + 5]) + absf(rows[o + 6])
		var choice := choices[row]
		var share := float(choice >> 8) / 16.0
		_emit(builds, choice & 15, seat, turn, row, 0.0, share, rows[o], reach)
		if share < 1.0:
			_emit(builds, (choice >> 4) & 15, seat, turn, row, share, 1.0, rows[o], reach)
	for key in tiles:
		if not builds.has(key):
			tiles[key].multimesh.instance_count = 0
			tiles[key].visible = false
	for key in builds:
		var build := builds[key]
		var instance: MultiMeshInstance3D = tiles.get(key)
		if instance == null:
			instance = _new_tile(key)
		var multimesh := instance.multimesh
		multimesh.instance_count = build.buffer.size() / 16
		multimesh.buffer = build.buffer
		var margin := Vector3(build.reach, 0.0, build.reach) + Vector3.ONE
		instance.custom_aabb = AABB(build.low - margin - Vector3(0, 1, 0), build.high - build.low + 2.0 * margin)
		instance.visible = true

func _emit(builds: Dictionary[Vector3i, TileBuild], form: int, seat: Vector3, turn: float, row: int, lo: float, hi: float, height: float, reach: float) -> void:
	var key := Vector3i(form, floori(seat.x / TILE_METRES), floori(seat.z / TILE_METRES))
	var build: TileBuild = builds.get(key)
	if build == null:
		build = TileBuild.new()
		builds[key] = build
	var c := cos(turn * TAU)
	var s := sin(turn * TAU)
	build.buffer.append_array(PackedFloat32Array([c, 0.0, s, seat.x, 0.0, 1.0, 0.0, seat.y, -s, 0.0, c, seat.z,
		float(row % FloraTraitPages.ROW_SLOTS), float(row / FloraTraitPages.ROW_SLOTS), lo, hi]))
	build.low = build.low.min(seat)
	build.high = build.high.max(seat + Vector3(0.0, height * 1.3, 0.0))
	build.reach = maxf(build.reach, reach * 1.8)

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
