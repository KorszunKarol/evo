extends Node3D
## LOOK-DEV: Earthy Naturalist Diorama glade. A self-contained scene that exercises the whole
## Option B stack: LookDirector with the diorama_glade preset (AgX, volumetric sunbeams, SSR,
## SSAO, aerial haze, miniature DOF), diorama_terrain fed through the live landscape field
## contract, the diorama_pond, FloraDioramaRenderer fed plant rows, and creatures through the
## real CreatureRenderer.
##
## Synthetic mode (default): hand-placed PlantMorphologyV3 rows (schema 3, eleven texels) and
## landscape fields, deterministic.
## Live mode (-- --live, needs the evolution_sim GDExtension): a product_viewer sim with
## EVOL_FLORA_V2, BiomechanicsV2 and RawOpticsV1 on; its terrain, landscape, plant rows
## (get_flora_v3_trait_state when the extension has it, else the FloraV2 rows) and creature
## rows drive the same renderers.
##
##   godot --path game res://tools/lookdev/DioramaShowcase.tscn -- [--time=golden|day]
##         [--view=glade|creatures|pond|thicket] [--capture=/abs/path.png] [--frames=N] [--live] [--live-ticks=N]
##         [--quality=low|high|ultra] (default: LookQuality's tier for this GPU)

const PRESET := preload("res://assets/look/diorama_glade.tres")
const AmbientDressingScript := preload("res://scripts/look/AmbientDressing.gd")
const CreatureRendererScript := preload("res://scripts/CreatureRenderer.gd")
const SIZE := 140
const SYNTHETIC_CELL := 0.25
const WATER_LEVEL := 0.0
const POND_CENTRE := Vector2(57.0, 111.0)
const POND_RADII := Vector2(11.0, 7.0)
const TRAIL := [Vector2(86, 142), Vector2(83, 122), Vector2(76, 104), Vector2(71, 88), Vector2(66, 70), Vector2(60, 50), Vector2(58, 30)]
const VIEWS := {
	"glade": [Vector3(69.0, 2.6, 134.0), Vector3(72.0, 2.6, 90.0)],
	"creatures": [Vector3(70.0, 1.9, 110.0), Vector3(77.0, 1.0, 99.5)],
	"pond": [Vector3(62.5, 2.8, 119.3), Vector3(57.0, -0.15, 109.0)],
	# Eye level at the woodland edge, inside the young woody understory.
	"thicket": [Vector3(90.0, 1.7, 122.0), Vector3(99.0, 1.4, 108.0)],
}
## Sun height (sine of elevation) for the two looks; golden is a low backlight through trees.
const SUN_HEIGHT := {"golden": 0.2, "day": 0.62}

var look := LookDirector.new()
var flora := FloraDioramaRenderer.new()
var creatures: CreatureRenderer = CreatureRendererScript.new()
var camera := Camera3D.new()
var terrain_material := WorldRenderer.diorama_terrain_material()
var sim: Node
var rng := RandomNumberGenerator.new()
var tree_crowns: Array[Vector3] = []
var kit_metrics: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(FloraDioramaRenderer.KIT_DIR + "kits.json")).kits
var _phase := 0.0
var _time := 0.0
var _args := {}
var eye: Vector3
var target: Vector3

func _ready() -> void:
	for arg in OS.get_cmdline_user_args():
		var kv := arg.trim_prefix("--").split("=", true, 1)
		_args[kv[0]] = kv[1] if kv.size() > 1 else "1"
	rng.seed = 20261126
	var view: Array = VIEWS.get(_args.get("view", "glade"), VIEWS.glade)
	eye = view[0]
	target = view[1]
	camera.fov = 46.0
	camera.near = 0.1
	camera.far = 3000.0
	add_child(camera)
	camera.position = eye
	camera.look_at(target)
	camera.current = true
	var preset: LookPreset = PRESET.duplicate()
	var time_of_day: String = _args.get("time", "golden")
	_phase = _aim_sun(preset, float(SUN_HEIGHT.get(time_of_day, 0.2)))
	var tier: LookQuality = load("res://assets/look/quality_%s.tres" % _args.quality) if _args.has("quality") else LookQuality.from_environment()
	var quality := tier.duplicate() as LookQuality
	quality.volumetric_fog = true
	quality.depth_of_field = _args.get("view") != "pond"
	quality.ssao = true
	add_child(look)
	look.setup(preset, quality)
	look.lookdev_solar_override_phase = _phase
	look.set_focus_distance(eye.distance_to(target))
	flora.setup()
	add_child(flora)
	creatures.setup()
	add_child(creatures)
	if _args.has("live") and ClassDB.class_exists("EvolutionSimNode"):
		_build_live()
	else:
		if _args.has("live"):
			push_warning("DioramaShowcase: evolution_sim GDExtension not loaded; showing the synthetic glade")
		_build_synthetic()
	look.update(1.0)
	if _args.has("capture"):
		_capture.call_deferred(String(_args.capture), int(_args.get("frames", "8")))

func _process(delta: float) -> void:
	_time += delta
	look.apply_hud({"solar_phase": _phase, "daylight": 1.0, "sim_time": _time})
	look.update(1.0)
	creatures.advance(delta)

## Rotates the preset's solar arc so that at sun height `height` the sun stands ahead-right
## of the camera (backlit crowns, shafts through the right-hand trees). Returns the phase.
func _aim_sun(preset: LookPreset, height: float) -> float:
	var lat := deg_to_rad(preset.arc_latitude_deg)
	var phase := acos(clampf(height / cos(lat), -1.0, 1.0)) / TAU
	var glade: Array = VIEWS.glade
	var forward := Vector2(glade[1].x - glade[0].x, glade[1].z - glade[0].z).normalized()
	var wanted := forward.rotated(deg_to_rad(38.0))
	var angle := TAU * phase
	var on_arc := Vector3(sin(angle), cos(angle) * cos(lat), cos(angle) * sin(lat))
	var have := Vector2(on_arc.x, on_arc.z)
	# Vector3.rotated(UP, a) turns (x, z) by -a in the xz plane.
	preset.arc_azimuth_deg = rad_to_deg(have.angle() - wanted.angle())
	return phase

func _capture(path: String, frames: int) -> void:
	for i in frames:
		await RenderingServer.frame_post_draw
	var image := get_viewport().get_texture().get_image()
	image.save_png(path)
	print("[DIORAMA_CAPTURE] %s %dx%d renderer=%s quality=%s adapter=%s frames=%d" % [path, image.get_width(), image.get_height(),
		RenderingServer.get_current_rendering_method(), look.quality.tier_name, RenderingServer.get_video_adapter_name(), frames])
	get_tree().quit()

# ---- Synthetic glade --------------------------------------------------------------------------

func ground(x: float, z: float) -> float:
	var h := 0.55 + 0.35 * sin(0.045 * x + 1.0) * sin(0.038 * z) + 0.18 * sin(0.13 * x + 0.4 * z * 0.3) * cos(0.11 * z)
	h += 0.04 * maxf(0.0, absf(x - 70.0) - 25.0) + 0.03 * maxf(0.0, 60.0 - z)
	var d := _pond_distance(x, z)
	h -= 2.55 * pow(maxf(1.0 - d * d, 0.0), 1.18)
	h -= 0.1 * _trail_value(x, z)
	return h

func _pond_distance(x: float, z: float) -> float:
	return Vector2((x - POND_CENTRE.x) / POND_RADII.x, (z - POND_CENTRE.y) / POND_RADII.y).length()

func _trail_value(x: float, z: float) -> float:
	var best := INF
	var p := Vector2(x, z)
	for i in TRAIL.size() - 1:
		var a: Vector2 = TRAIL[i]
		var b: Vector2 = TRAIL[i + 1]
		var t := clampf((p - a).dot(b - a) / (b - a).length_squared(), 0.0, 1.0)
		best = minf(best, p.distance_to(a + (b - a) * t))
	var width := 1.05 + 0.25 * sin(z * 0.21)
	return exp(-pow(best / width, 2.0))

func _build_synthetic() -> void:
	var rows := PackedFloat32Array()
	var seats: Array[Vector4] = []
	# Woodland edges: 6-10 m single-trunk broadleaves (low LMA) and conifers (high LMA)
	# framing the clearing, mossier toward the wet pond side.
	for i in 150:
		var x: float
		var z := rng.randf_range(8.0, 128.0)
		var side := i % 3
		if side == 0:
			x = rng.randf_range(24.0, 52.0)
		elif side == 1:
			x = rng.randf_range(90.0, 120.0)
		else:
			x = rng.randf_range(40.0, 100.0)
			z = rng.randf_range(6.0, 48.0)
		if _pond_distance(x, z) < 1.4 or _trail_value(x, z) > 0.05 or Vector2(x - 70.0, z - 84.0).length() < 18.0:
			continue
		var conifer := rng.randf() < (0.3 if z > 50.0 else 0.55)
		var height := rng.randf_range(6.0, 10.0)
		var wet := clampf(1.2 - 0.5 * _pond_distance(x, z), 0.15, 1.0)
		seats.append(Vector4(x, ground(x, z), z, rows.size()))
		rows.append_array(_tree_row(height, conifer, wet))
		tree_crowns.append(Vector3(x, z, height * (0.2 if conifer else 0.3)))
	# Misty ridge pines far beyond the glade.
	for i in 520:
		var angle := rng.randf_range(-2.4, -0.6)
		var radius := rng.randf_range(140.0, 420.0)
		var x := 70.0 + cos(angle) * radius
		var z := 70.0 + sin(angle) * radius
		seats.append(Vector4(x, _hill(x, z) - 0.5, z, rows.size()))
		rows.append_array(_tree_row(rng.randf_range(8.5, 10.0), true, 0.4))
	# Continuous meadow sward: jittered-grid grass patches whose crowns overlap their neighbours,
	# clear of the trail and the open water.
	var spacing := 0.8
	for gz in int(98.0 / spacing):
		for gx in int(84.0 / spacing):
			var x := 29.0 + (gx + rng.randf_range(0.1, 0.9)) * spacing
			var z := 40.0 + (gz + rng.randf_range(0.1, 0.9)) * spacing
			if _pond_distance(x, z) < 0.95 or _trail_value(x, z) > 0.22:
				continue
			# A low glade sward, taller in the damp pond margin; trail verges are grazed short.
			var height := rng.randf_range(0.16, 0.3) + 0.14 * exp(-maxf(0.0, _pond_distance(x, z) - 1.0) * 3.0)
			height *= 1.0 - 0.45 * smoothstep(0.02, 0.22, _trail_value(x, z))
			seats.append(Vector4(x, ground(x, z), z, rows.size()))
			rows.append_array(_grass_row(maxf(height, 0.1)))
	# Woodland ferns along the shade line and in layers around the pond margin.
	for i in 2400:
		var x := rng.randf_range(26.0, 114.0)
		var z := rng.randf_range(30.0, 138.0)
		var margin := absf(_pond_distance(x, z) - 1.2) < 0.35
		var shaded := _shade_at(x, z) > 0.2
		if not (margin or shaded) or _pond_distance(x, z) < 0.95 or _trail_value(x, z) > 0.15:
			continue
		seats.append(Vector4(x, ground(x, z), z, rows.size()))
		rows.append_array(_fern_row(rng.randf_range(0.36, 0.48)))
	# Rushes standing in the pond margin.
	for i in 110:
		var angle := rng.randf_range(0.0, TAU)
		var d := rng.randf_range(0.82, 1.04)
		var x := POND_CENTRE.x + cos(angle) * POND_RADII.x * d
		var z := POND_CENTRE.y + sin(angle) * POND_RADII.y * d
		if z > 118.0 and absf(x - 60.0) < 6.0:
			continue
		seats.append(Vector4(x, maxf(ground(x, z), WATER_LEVEL - 0.15), z, rows.size()))
		rows.append_array(_reed_row(rng.randf_range(0.38, 0.48)))
	# Understory brambles at the woodland edge; only two carry a ripe fruit.
	var brambles := [Vector2(92.0, 112.0), Vector2(95.0, 96.0), Vector2(48.0, 92.0), Vector2(88.0, 70.0), Vector2(54.0, 74.0),
		Vector2(44.0, 120.0), Vector2(99.0, 125.0), Vector2(50.0, 60.0), Vector2(93.0, 55.0), Vector2(42.0, 104.0),
		Vector2(97.0, 84.0), Vector2(60.0, 128.0)]
	for i in brambles.size():
		var spot: Vector2 = brambles[i]
		seats.append(Vector4(spot.x, ground(spot.x, spot.y), spot.y, rows.size()))
		rows.append_array(_shrub_row(rng.randf_range(1.1, 1.5), 1 if i in [0, 5] else 0))
	# Young woody understory at the east edge, sized like live PlantMorphologyV3 saplings
	# (multi-stem, 1.7-2.6 m, crown 0.35-0.8 x height; live run seed 1, tick 1800).
	for i in 60:
		var x := rng.randf_range(93.0, 106.0)
		var z := rng.randf_range(96.0, 126.0)
		if _trail_value(x, z) > 0.05:
			continue
		var height := rng.randf_range(1.7, 2.6)
		seats.append(Vector4(x, ground(x, z), z, rows.size()))
		rows.append_array(_sapling_row(height, height * rng.randf_range(0.35, 0.8), rng.randi_range(2, 4)))
	# Native rows arrive in (z, x) seat order; keep the same contract.
	seats.sort_custom(func(a: Vector4, b: Vector4) -> bool: return a.z < b.z or (a.z == b.z and a.x < b.x))
	var ids := PackedInt64Array()
	var positions := PackedFloat32Array()
	var texels := PackedFloat32Array()
	for i in seats.size():
		var seat := seats[i]
		ids.append((1 << 62) | (i + 1))
		positions.append_array(PackedFloat32Array([seat.x, seat.y, seat.z]))
		texels.append_array(rows.slice(int(seat.w), int(seat.w) + V3_FLOATS))
	flora.apply_state({"ids": ids, "positions": positions, "texels": texels, "texel_width": FloraTraitPages.V3_TEXELS,
		"schema_version": 3, "tick_count": 0, "landscape_cell_size": 1.0})
	var grid := int(SIZE / SYNTHETIC_CELL) + 1
	_build_terrain(_synthetic_heights(grid), grid, grid, SYNTHETIC_CELL)
	_apply_synthetic_landscape()
	_build_pond(ground, Rect2(POND_CENTRE - POND_RADII * 1.2, POND_RADII * 2.4), WATER_LEVEL)
	var dressing := AmbientDressingScript.new()
	add_child(dressing)
	var fallen_logs: Array[Vector2] = [
		Vector2(92.8, 117.8), Vector2(100.6, 111.2), Vector2(49.2, 117.7),
		Vector2(44.3, 90.0), Vector2(85.5, 55.0),
	]
	dressing.build(Rect2(32.0, 46.0, 80.0, 84.0), WATER_LEVEL, ground, _shade_at, fallen_logs)
	_build_hills()
	_place_creatures()
	print("[DIORAMA_SHOWCASE] synthetic schema=3 plants=%d forms=%s bearing=%d" % [ids.size(), _form_counts(), _bearing_count()])

# ---- PlantMorphologyV3 rows (analysis/flora_v3_architecture/morphology.hpp express()) ---------

const V3_FLOATS := 44
const BAND_LEVELS: Array[float] = [0.05, 0.2, 0.55, 1.2, 2.7, 5.0, 8.0]

## One V3 row. Colours follow express(): leaf, transmittance from x = (lma - 40) / 200, bark
## from the anchor's wetness, constant moss and fruit reflectance. `bands` are the seven
## leaf-band areas (m2); browse floor, total leaf area and fruit height derive from them.
func _v3_row(height: float, crown: float, stems: int, base_radius: float, lma: float, dissection: float, basal: float,
		bands: PackedFloat32Array, wet: float, moss_fraction := 0.0, ripe := 0, fruit_radius := 0.0, thorns := 0.0) -> PackedFloat32Array:
	var l := (lma - 40.0) / 200.0
	var r := PackedFloat32Array()
	r.resize(V3_FLOATS)
	var bottom := 0
	while bottom < 7 and bands[bottom] <= 0.0:
		bottom += 1
	var top := 0
	for b in 7:
		if BAND_LEVELS[b] <= height:
			top = b
	var area := 0.0
	for a in bands:
		area += a
	r[0] = height; r[1] = crown; r[2] = 0.0 if bottom == 7 else BAND_LEVELS[bottom]; r[3] = area
	r[4] = stems; r[5] = base_radius; r[6] = 0.3 * base_radius; r[7] = 0.0 if stems <= 1 else minf(crown, 0.2 * height)
	r[8] = lma; r[9] = dissection * (1.0 - l); r[10] = 2.0 + 24.0 * l * l + (18.0 * basal * (1.0 - l) if stems == 0 else 0.0); r[11] = basal
	r[12] = ceilf(PI * crown * crown); r[13] = 0.025 + (1.0 - basal) * height; r[14] = thorns; r[15] = ripe
	if ripe > 0:
		r[16] = fruit_radius; r[17] = BAND_LEVELS[top]
	r[18] = 0.73; r[19] = 0.12; r[23] = 0.035
	r[20] = 0.095 - 0.035 * l; r[21] = 0.23 - 0.10 * l; r[22] = 0.065 - 0.020 * l
	r[24] = 0.16 - 0.05 * wet; r[25] = 0.105 - 0.03 * wet; r[26] = 0.065 - 0.018 * wet; r[27] = moss_fraction if stems > 0 else 0.0
	r[28] = 0.066; r[29] = 0.12; r[30] = 0.045; r[31] = 0.15 - 0.085 * l
	r[32] = 0.24 - 0.135 * l; r[33] = 0.10 - 0.065 * l; r[34] = 0.3 * height
	for b in 7:
		r[35 + b] = bands[b]
	return r

## Leaf-band areas that fill the kit's two strata at this scale: the low-stratum area spread
## over the bands from `crown_base` x height up to the stratum split (0.45 height, as
## diorama_flora.gdshaderinc), the high-stratum area over the bands from the split to the top.
static func _bands(height: float, leaf: Vector2, crown_base: float) -> PackedFloat32Array:
	var out := PackedFloat32Array()
	out.resize(7)
	var split := 0.45 * height
	var low: Array[int] = []
	var high: Array[int] = []
	for b in 7:
		var level := BAND_LEVELS[b]
		if level > height:
			continue
		if level < split:
			if level >= crown_base * height:
				low.append(b)
		else:
			high.append(b)
	if low.is_empty():
		for b in 7:
			if BAND_LEVELS[b] < split:
				low = [b]
	if high.is_empty():
		high = low
	if low.is_empty():
		low = high
	for b in low:
		out[b] += leaf.x / low.size()
	for b in high:
		out[b] += leaf.y / high.size()
	return out

## Full leaf area of a kit stratum at this plant's scale (what diorama_foliage shows as full).
func _full_leaf(form: int, height: float, crown: float) -> Vector2:
	var metrics: Dictionary = kit_metrics[FloraDioramaRenderer.KIT_NAMES[form]]
	var spread := clampf(crown / float(metrics.crown_radius), 0.45 * height, FloraDioramaRenderer.MAX_SPREAD[form] * height)
	return Vector2(metrics.leaf_area[0], metrics.leaf_area[1]) * spread * height

func _tree_row(height: float, conifer: bool, wet: float) -> PackedFloat32Array:
	var crown := height * (0.2 if conifer else 0.28) * rng.randf_range(0.85, 1.15)
	var full := _full_leaf(FloraDioramaRenderer.Form.CONIFER if conifer else FloraDioramaRenderer.Form.BROADLEAF, height, crown)
	var lma := rng.randf_range(190.0, 230.0) if conifer else rng.randf_range(60.0, 100.0)
	var bands := _bands(height, full * rng.randf_range(0.85, 1.0), 0.2 if conifer else 0.3)
	var moss := 0.3 * wet * rng.randf_range(0.5, 1.0)
	return _v3_row(height, crown, 1, height * rng.randf_range(0.011, 0.016), lma, 0.1, 0.0, bands, wet, moss)

func _grass_row(height: float) -> PackedFloat32Array:
	# Patches knit into a sward: each crown reaches its neighbours' (0.8 m grid).
	var crown := rng.randf_range(0.5, 0.65)
	var full := _full_leaf(FloraDioramaRenderer.Form.GRASS, height, crown)
	var bands := _bands(height, full * rng.randf_range(0.85, 1.0), 0.0)
	return _v3_row(height, crown, 0, 0.0, rng.randf_range(50.0, 80.0), rng.randf_range(0.0, 0.15), rng.randf_range(0.85, 1.0), bands, 0.5)

func _fern_row(height: float) -> PackedFloat32Array:
	var crown := height * rng.randf_range(1.1, 1.4)
	var full := _full_leaf(FloraDioramaRenderer.Form.FERN, height, crown)
	var bands := _bands(height, full * rng.randf_range(0.85, 1.0), 0.0)
	return _v3_row(height, crown, 0, 0.0, rng.randf_range(55.0, 75.0), rng.randf_range(0.75, 0.95), 0.2, bands, 0.7)

func _reed_row(height: float) -> PackedFloat32Array:
	var crown := height * 0.35
	var full := _full_leaf(FloraDioramaRenderer.Form.REED, height, crown)
	var bands := _bands(height, full * rng.randf_range(0.85, 1.0), 0.0)
	return _v3_row(height, crown, 0, 0.0, rng.randf_range(215.0, 235.0), 0.05, 0.9, bands, 1.0)

func _shrub_row(height: float, ripe: int) -> PackedFloat32Array:
	var crown := height * 0.9
	var full := _full_leaf(FloraDioramaRenderer.Form.BRAMBLE, height, crown)
	var bands := _bands(height, full * rng.randf_range(0.85, 1.0), 0.0)
	# 40 pulp lots: r = cbrt(3 x 40 / (4 pi 1e6)) m (morphology.hpp).
	return _v3_row(height, crown, 3, 0.012, rng.randf_range(110.0, 140.0), 0.1, 0.0, bands, 0.5, 0.05, ripe, 0.0212, 0.6)

func _sapling_row(height: float, crown: float, stems: int) -> PackedFloat32Array:
	var full := _full_leaf(FloraDioramaRenderer.Form.BRAMBLE, height, crown)
	var bands := _bands(height, full * rng.randf_range(0.7, 0.95), 0.1)
	return _v3_row(height, crown, stems, 0.009, rng.randf_range(80.0, 110.0), 0.1, 0.0, bands, 0.5, 0.1)

func _bearing_count() -> int:
	var count := 0
	for row in flora.pages.row_count:
		if flora.pages.texel_width == FloraTraitPages.V3_TEXELS and flora.pages.current_rows[row * V3_FLOATS + 15] > 0.0:
			count += 1
	return count

func _form_counts() -> Dictionary:
	var counts := {}
	for choice in flora.choices:
		var name: String = FloraDioramaRenderer.KIT_NAMES[choice & 15]
		counts[name] = counts.get(name, 0) + 1
	return counts

func _shade_at(x: float, z: float) -> float:
	var shade := 0.0
	for crown in tree_crowns:
		var d := Vector2(x - crown.x, z - crown.y).length()
		shade += 0.55 * exp(-pow(d / maxf(crown.z, 1.0), 2.0))
	return clampf(shade, 0.0, 1.0)

func _synthetic_heights(grid: int) -> PackedFloat32Array:
	var heights := PackedFloat32Array()
	for z in grid:
		for x in grid:
			heights.append(ground(x * SYNTHETIC_CELL, z * SYNTHETIC_CELL))
	return heights

func _apply_synthetic_landscape() -> void:
	var fields := {"humus": PackedFloat32Array(), "soil_moisture": PackedFloat32Array(), "compaction_trail": PackedFloat32Array(), "canopy_shade": PackedFloat32Array()}
	var soil := PackedFloat32Array()
	var noise := FastNoiseLite.new()
	noise.seed = 7
	noise.frequency = 0.08
	for z in SIZE:
		for x in SIZE:
			var cx := x + 0.5
			var cz := z + 0.5
			var shade := _shade_at(cx, cz)
			var n := noise.get_noise_2d(cx, cz)
			var pond := exp(-maxf(0.0, _pond_distance(cx, cz) - 0.9) * 2.5)
			fields.humus.append(clampf(0.15 + 0.7 * shade + 0.1 * n, 0.0, 1.0))
			fields.soil_moisture.append(clampf(0.15 + 0.75 * pond + 0.2 * shade + 0.1 * n, 0.0, 1.0))
			fields.compaction_trail.append(clampf(_trail_value(cx, cz) * (1.0 + 0.35 * n), 0.0, 1.0))
			fields.canopy_shade.append(shade)
			soil.append_array(PackedFloat32Array([0.12 + 0.02 * n, 0.07 + 0.01 * n, 0.04 - 0.005 * pond]))
	_apply_landscape(fields, soil, SIZE, SIZE, 1.0)

func _apply_landscape(fields: Dictionary, soil: PackedFloat32Array, width: int, depth: int, cell: float) -> void:
	for field: String in fields:
		var values: PackedFloat32Array = fields[field]
		if values.size() != width * depth:
			continue
		var image := Image.create_from_data(width, depth, false, Image.FORMAT_RF, values.to_byte_array())
		terrain_material.set_shader_parameter("landscape_" + field, ImageTexture.create_from_image(image))
	if soil.size() == width * depth * 3:
		var image := Image.create_from_data(width, depth, false, Image.FORMAT_RGBF, soil.to_byte_array())
		terrain_material.set_shader_parameter("landscape_soil_linear_rgb", ImageTexture.create_from_image(image))
	terrain_material.set_shader_parameter("landscape_size", Vector2(width, depth) * cell)
	terrain_material.set_shader_parameter("landscape_active", true)

func _build_terrain(heights: PackedFloat32Array, width: int, depth: int, cell: float) -> void:
	var st := SurfaceTool.new()
	st.begin(Mesh.PRIMITIVE_TRIANGLES)
	for z in depth:
		for x in width:
			var i := z * width + x
			var hx := heights[z * width + mini(x + 1, width - 1)] - heights[z * width + maxi(x - 1, 0)]
			var hz := heights[mini(z + 1, depth - 1) * width + x] - heights[maxi(z - 1, 0) * width + x]
			st.set_normal(Vector3(-hx, 2.0 * cell, -hz).normalized())
			st.add_vertex(Vector3(x * cell, heights[i], z * cell))
	for z in depth - 1:
		for x in width - 1:
			var a := z * width + x
			st.add_index(a); st.add_index(a + 1); st.add_index(a + width)
			st.add_index(a + 1); st.add_index(a + width + 1); st.add_index(a + width)
	var instance := MeshInstance3D.new()
	instance.name = "Terrain"
	instance.mesh = st.commit()
	terrain_material.set_shader_parameter("water_level", WATER_LEVEL)
	instance.material_override = terrain_material
	add_child(instance)

## Water mesh over `rect` with COLOR.a = depth / 3 m (the live water contract).
func _build_pond(height_at: Callable, rect: Rect2, level: float) -> void:
	var st := SurfaceTool.new()
	st.begin(Mesh.PRIMITIVE_TRIANGLES)
	var steps := Vector2i(ceili(rect.size.x / 0.5), ceili(rect.size.y / 0.5))
	for j in steps.y + 1:
		for i in steps.x + 1:
			var p := rect.position + rect.size * Vector2(float(i) / steps.x, float(j) / steps.y)
			var depth := clampf((level - float(height_at.call(p.x, p.y))) / 3.0, 0.0, 1.0)
			st.set_color(Color(1, 1, 1, depth))
			st.set_normal(Vector3.UP)
			st.add_vertex(Vector3(p.x, level, p.y))
	var row := steps.x + 1
	for j in steps.y:
		for i in steps.x:
			var a := j * row + i
			st.add_index(a); st.add_index(a + 1); st.add_index(a + row)
			st.add_index(a + 1); st.add_index(a + row + 1); st.add_index(a + row)
	var pond := MeshInstance3D.new()
	pond.name = "Pond"
	pond.mesh = st.commit()
	pond.material_override = WorldRenderer.water_material(true)
	pond.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(pond)

## Rolling forested hills that fade into the aerial haze, beyond the glade on every side.
func _hill(x: float, z: float) -> float:
	var r := Vector2(x - 70.0, z - 70.0).length()
	var ridge := 0.5 + 0.5 * sin(x * 0.011 + 1.3) * cos(z * 0.009) + 0.25 * sin(x * 0.027 - z * 0.019)
	return smoothstep(110.0, 320.0, r) * (25.0 + 75.0 * ridge) + 0.3

func _build_hills() -> void:
	var st := SurfaceTool.new()
	st.begin(Mesh.PRIMITIVE_TRIANGLES)
	var rings := 40
	var spokes := 96
	for ring in rings + 1:
		var r := 60.0 + 1400.0 * pow(float(ring) / rings, 1.6)
		for spoke in spokes:
			var a := TAU * spoke / spokes
			var x := 70.0 + cos(a) * r
			var z := 70.0 + sin(a) * r
			var e := 2.0
			st.set_normal(Vector3(_hill(x - e, z) - _hill(x + e, z), 2.0 * e, _hill(x, z - e) - _hill(x, z + e)).normalized())
			st.add_vertex(Vector3(x, _hill(x, z) - 0.6, z))
	for ring in rings:
		for spoke in spokes:
			var a := ring * spokes + spoke
			var b := ring * spokes + (spoke + 1) % spokes
			st.add_index(a); st.add_index(a + spokes); st.add_index(b)
			st.add_index(b); st.add_index(a + spokes); st.add_index(b + spokes)
	var hills := MeshInstance3D.new()
	hills.name = "Hills"
	hills.mesh = st.commit()
	var material := StandardMaterial3D.new()
	# Forested ridges: dark canopy mottling that the cool distance haze turns blue-grey.
	material.albedo_color = Color(0.09, 0.14, 0.08)
	material.albedo_texture = load("res://assets/look/macro_noise.png")
	material.uv1_triplanar = true
	material.uv1_scale = Vector3(0.025, 0.025, 0.025)
	material.roughness = 1.0
	hills.material_override = material
	hills.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(hills)

## Four evolved bodies in the sunlit clearing, drawn through the product CreatureRenderer from
## stride-33 motion rows: three russet upright grazers (one plated) and a dark umber carnivore
## crawler stalking the pond margin.
func _place_creatures() -> void:
	var rows := PackedFloat32Array()
	var ids := PackedInt64Array()
	var specs := [
		[Vector2(73.0, 99.0), 0.4, Vector3(1.55, 1.6, 0.5), 2, Color(0.74, 0.4, 0.2), 0.12, Vector4(0.0, 0.035, 0.06, 0.028), 0],
		[Vector2(77.5, 101.5), -0.2, Vector3(1.6, 1.55, 0.52), 2, Color(0.68, 0.38, 0.19), 0.12, Vector4(0.0, 0.036, 0.06, 0.028), 0],
		[Vector2(81.0, 97.0), 2.6, Vector3(1.5, 1.5, 0.5), 2, Color(0.6, 0.42, 0.24), 0.3, Vector4(0.018, 0.04, 0.06, 0.026), 0],
		[Vector2(66.5, 113.5), 2.2, Vector3(0.65, 0.34, 0.3), 0, Color(0.2, 0.14, 0.1), 0.1, Vector4(0.0, 0.022, 0.034, 0.016), 1],
	]
	for i in specs.size():
		var spec: Array = specs[i]
		var at: Vector2 = spec[0]
		var row := PackedFloat32Array()
		row.resize(33)
		row[0] = at.x; row[1] = ground(at.x, at.y); row[2] = at.y
		row[3] = cos(spec[1]); row[4] = sin(spec[1])
		row[8] = 0.8
		row[11] = spec[7]
		var dims: Vector3 = spec[2]
		row[12] = dims.x; row[13] = dims.y; row[14] = dims.z
		row[15] = spec[3]
		var coat: Color = spec[4]
		row[16] = coat.r; row[17] = coat.g; row[18] = coat.b
		row[19] = spec[5]; row[20] = 0.996
		var body: Vector4 = spec[6]
		row[23] = body.x; row[24] = body.y; row[25] = body.z; row[26] = body.w
		rows.append_array(row)
		ids.append(i + 1)
	creatures.apply_motion_state({"snapshot_seq": 1, "sim_time": 0.0, "stride": 33, "ids": ids, "state": rows})

# ---- Live sim ---------------------------------------------------------------------------------

func _build_live() -> void:
	sim = ClassDB.instantiate("EvolutionSimNode")
	add_child(sim)
	sim.call("set_scenario_name", "product_viewer")
	sim.call("set_telemetry_profile", "off")
	var use_v3: bool = _args.get("flora", "v3" if sim.has_method("get_flora_v3_trait_state") else "v2") == "v3"
	var flora_flag := "EVOL_FLORA_V3=1" if use_v3 else "EVOL_FLORA_V2=1"
	sim.call("set_scenario_overrides", PackedStringArray([flora_flag, "EVOL_RAW_OPTICS=1", "EVOL_BIOMECHANICS_V2=1", "EVOL_GAME_TRAILS=1"]))
	sim.call("reset_sim", 1, true)
	flora.tile_packer = sim
	for tick in int(_args.get("live-ticks", "600")):
		sim.call("tick_once")
	var terrain: Dictionary = sim.call("get_static_terrain")
	var water: Dictionary = sim.call("get_static_water")
	var width := int(terrain.get("width", 0))
	var depth := int(terrain.get("height", 0))
	var cell := float(terrain.get("cell_size", 1.0))
	var heights: PackedFloat32Array = terrain.get("heights", PackedFloat32Array())
	var level := float(water.get("water_level", -1000.0))
	_build_terrain(heights, width, depth, cell)
	terrain_material.set_shader_parameter("water_level", level)
	var height_at := func(x: float, z: float) -> float:
		var i := clampi(roundi(x / cell), 0, width - 1)
		var j := clampi(roundi(z / cell), 0, depth - 1)
		return heights[j * width + i]
	_build_pond(height_at, Rect2(0.0, 0.0, (width - 1) * cell, (depth - 1) * cell), level)
	# PlantMorphologyV3 rows when the extension publishes them, else the FloraV2 rows.
	var state: Dictionary = {}
	if sim.has_method("get_flora_v3_trait_state"):
		state = sim.call("get_flora_v3_trait_state", 1 << 17)
	if PackedInt64Array(state.get("ids", PackedInt64Array())).is_empty():
		state = sim.call("get_flora_trait_state", 1 << 17)
	flora.apply_state(state)
	var lw := int(state.get("landscape_width", 0))
	var ld := int(state.get("landscape_depth", 0))
	var fields := {}
	for field in ["humus", "soil_moisture", "compaction_trail", "canopy_shade"]:
		fields[field] = state.get(field, PackedFloat32Array())
	_apply_landscape(fields, state.get("soil_linear_rgb", PackedFloat32Array()), lw, ld, float(state.get("landscape_cell_size", 1.0)))
	creatures.apply_motion_state(sim.call("get_creature_motion_state", 12000))
	var centre := Vector3(width * cell * 0.5, 0.0, depth * cell * 0.5)
	centre.y = float(height_at.call(centre.x, centre.z))
	camera.position = centre + Vector3(0.0, 9.0, 34.0)
	camera.look_at(centre + Vector3(0.0, 2.0, 0.0))
	look.set_focus_distance(camera.position.distance_to(centre))
	var heights_m := PackedFloat32Array()
	for row in flora.pages.row_count:
		heights_m.append(flora.pages.current_rows[row * flora.pages.row_floats])
	heights_m.sort()
	var tail := heights_m.size() - 1
	print("[DIORAMA_SHOWCASE] live plants=%d forms=%s creatures=%d height p50=%.2f p95=%.2f max=%.2f m" % [flora.pages.row_count, _form_counts(), creatures.tracks.size(),
		heights_m[tail / 2] if tail >= 0 else 0.0, heights_m[tail * 95 / 100] if tail >= 0 else 0.0, heights_m[tail] if tail >= 0 else 0.0])
