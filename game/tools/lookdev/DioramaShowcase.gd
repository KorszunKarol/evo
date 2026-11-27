extends Node3D
## LOOK-DEV: Earthy Naturalist Diorama glade. A self-contained scene that exercises the whole
## Option B stack: LookDirector with the diorama_glade preset (AgX, volumetric sunbeams, SSR,
## SSAO, aerial haze, miniature DOF), diorama_terrain fed through the live landscape field
## contract, the diorama_pond, FloraDioramaRenderer fed PlantMorphology rows, and creatures
## through the real CreatureRenderer.
##
## Synthetic mode (default): hand-placed trait rows and landscape fields, deterministic.
## Live mode (-- --live, needs the evolution_sim GDExtension): a product_viewer sim with
## EVOL_FLORA_V2, BiomechanicsV2 and RawOpticsV1 on; its terrain, landscape, plant rows and
## creature rows drive the same renderers.
##
##   godot --path game res://tools/lookdev/DioramaShowcase.tscn -- [--time=golden|day]
##         [--view=glade|creatures] [--capture=/abs/path.png] [--frames=N] [--live] [--live-ticks=N]

const PRESET := preload("res://assets/look/diorama_glade.tres")
const TERRAIN_SHADER := preload("res://assets/shaders/diorama_terrain.gdshader")
const POND_SHADER := preload("res://assets/shaders/diorama_pond.gdshader")
const CreatureRendererScript := preload("res://scripts/CreatureRenderer.gd")
const SIZE := 140
const WATER_LEVEL := 0.0
const POND_CENTRE := Vector2(57.0, 111.0)
const POND_RADII := Vector2(11.0, 7.0)
const TRAIL := [Vector2(86, 142), Vector2(83, 122), Vector2(76, 104), Vector2(71, 88), Vector2(66, 70), Vector2(60, 50), Vector2(58, 30)]
const VIEWS := {
	"glade": [Vector3(69.0, 2.6, 134.0), Vector3(72.0, 2.6, 90.0)],
	"creatures": [Vector3(70.0, 1.9, 110.0), Vector3(77.0, 1.0, 99.5)],
}
## Sun height (sine of elevation) for the two looks; golden is a low backlight through trees.
const SUN_HEIGHT := {"golden": 0.2, "day": 0.62}

var look := LookDirector.new()
var flora := FloraDioramaRenderer.new()
var creatures: CreatureRenderer = CreatureRendererScript.new()
var camera := Camera3D.new()
var terrain_material := ShaderMaterial.new()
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
	var quality := LookQuality.from_environment().duplicate() as LookQuality
	quality.volumetric_fog = true
	quality.depth_of_field = true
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
	print("[DIORAMA_CAPTURE] %s %dx%d renderer=%s frames=%d" % [path, image.get_width(), image.get_height(), RenderingServer.get_current_rendering_method(), frames])
	get_tree().quit()

# ---- Synthetic glade --------------------------------------------------------------------------

func ground(x: float, z: float) -> float:
	var h := 0.55 + 0.35 * sin(0.045 * x + 1.0) * sin(0.038 * z) + 0.18 * sin(0.13 * x + 0.4 * z * 0.3) * cos(0.11 * z)
	h += 0.04 * maxf(0.0, absf(x - 70.0) - 25.0) + 0.03 * maxf(0.0, 60.0 - z)
	var d := _pond_distance(x, z)
	h -= 2.3 * pow(clampf(1.0 - d * d, 0.0, 1.0), 0.8)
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
	# Woodland edges: tall slender broadleaves and pines framing the clearing.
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
		var height := rng.randf_range(14.0, 23.0)
		seats.append(Vector4(x, ground(x, z), z, rows.size()))
		rows.append_array(_tree_row(height, conifer))
		tree_crowns.append(Vector3(x, z, height * (0.18 if conifer else 0.28)))
	# Misty ridge pines far beyond the glade.
	for i in 220:
		var angle := rng.randf_range(-2.4, -0.6)
		var radius := rng.randf_range(230.0, 420.0)
		var x := 70.0 + cos(angle) * radius
		var z := 70.0 + sin(angle) * radius
		seats.append(Vector4(x, _hill(x, z) - 0.5, z, rows.size()))
		rows.append_array(_tree_row(rng.randf_range(18.0, 26.0), true))
	# Meadow grass, ferns along the shade line, reeds in the pond margin, brambles by the trail.
	for i in 9000:
		var x := rng.randf_range(30.0, 112.0)
		var z := 138.0 - 98.0 * pow(rng.randf(), 1.6)
		if _pond_distance(x, z) < 0.9 or _trail_value(x, z) > 0.35:
			continue
		seats.append(Vector4(x, ground(x, z), z, rows.size()))
		rows.append_array(_herb_row(rng.randf_range(0.35, 0.6), 0.1, Color(0.075, 0.17, 0.05)))
	for i in 170:
		var x := rng.randf_range(28.0, 112.0)
		var z := rng.randf_range(30.0, 138.0)
		var near_pond := absf(_pond_distance(x, z) - 1.25) < 0.3
		var shaded := _shade_at(x, z) > 0.25
		if not (near_pond or shaded) or _pond_distance(x, z) < 1.0 or _trail_value(x, z) > 0.2:
			continue
		seats.append(Vector4(x, ground(x, z), z, rows.size()))
		rows.append_array(_herb_row(rng.randf_range(0.55, 0.95), 1.25, Color(0.08, 0.19, 0.06)))
	for i in 70:
		var angle := rng.randf_range(0.0, TAU)
		var d := rng.randf_range(0.8, 1.02)
		var x := POND_CENTRE.x + cos(angle) * POND_RADII.x * d
		var z := POND_CENTRE.y + sin(angle) * POND_RADII.y * d
		if z > 118.0 and absf(x - 60.0) < 6.0:
			continue
		var row := _herb_row(rng.randf_range(1.1, 1.6), 0.12, Color(0.09, 0.16, 0.06))
		row[12] = 0.025
		row[23] = float(rng.randi_range(0, 3))
		seats.append(Vector4(x, maxf(ground(x, z), WATER_LEVEL - 0.15), z, rows.size()))
		rows.append_array(row)
	for spot: Vector3 in [Vector3(92.0, 112.0, 14.0), Vector3(95.0, 96.0, 0.0), Vector3(48.0, 92.0, 0.0), Vector3(88.0, 70.0, 0.0), Vector3(54.0, 74.0, 0.0)]:
		seats.append(Vector4(spot.x, ground(spot.x, spot.y), spot.y, rows.size()))
		rows.append_array(_shrub_row(rng.randf_range(1.1, 1.5), spot.z))
	# Native rows arrive in (z, x) seat order; keep the same contract.
	seats.sort_custom(func(a: Vector4, b: Vector4) -> bool: return a.z < b.z or (a.z == b.z and a.x < b.x))
	var ids := PackedInt64Array()
	var positions := PackedFloat32Array()
	var texels := PackedFloat32Array()
	for i in seats.size():
		var seat := seats[i]
		ids.append((1 << 62) | (i + 1))
		positions.append_array(PackedFloat32Array([seat.x, seat.y, seat.z]))
		texels.append_array(rows.slice(int(seat.w), int(seat.w) + 24))
	flora.apply_state({"ids": ids, "positions": positions, "texels": texels, "tick_count": 0, "landscape_cell_size": 1.0})
	_build_terrain(_synthetic_heights(), SIZE + 1, SIZE + 1, 1.0)
	_apply_synthetic_landscape()
	_build_pond(func(x: float, z: float) -> float: return ground(x, z), Rect2(POND_CENTRE - POND_RADII * 1.2, POND_RADII * 2.4))
	_build_hills()
	_place_creatures()
	print("[DIORAMA_SHOWCASE] synthetic plants=%d forms=%s" % [ids.size(), _form_counts()])

static func _row(height: float, crown: float, stem: float, tip_span: float, leaf: Vector2, browse: float, rgb: Color, trans: Color) -> PackedFloat32Array:
	var r := PackedFloat32Array()
	r.resize(24)
	r[0] = height; r[1] = crown; r[2] = browse; r[3] = leaf.x
	r[4] = leaf.y; r[8] = stem; r[11] = tip_span
	r[16] = rgb.r; r[17] = rgb.g; r[18] = rgb.b; r[19] = trans.r
	r[20] = trans.g; r[21] = trans.b; r[22] = 0.3 * height
	return r

## Full leaf area of a kit stratum at this plant's scale (what diorama_foliage shows as full).
func _full_leaf(form: int, height: float, crown: float) -> Vector2:
	var metrics: Dictionary = kit_metrics[FloraDioramaRenderer.KIT_NAMES[form]]
	var spread := clampf(crown / float(metrics.crown_radius), 0.45 * height, 1.8 * height)
	return Vector2(metrics.leaf_area[0], metrics.leaf_area[1]) * spread * height

func _tree_row(height: float, conifer: bool) -> PackedFloat32Array:
	var crown := height * (0.2 if conifer else 0.27) * rng.randf_range(0.85, 1.15)
	var full := _full_leaf(FloraDioramaRenderer.Form.CONIFER if conifer else FloraDioramaRenderer.Form.BROADLEAF, height, crown)
	var lineage := rng.randf()
	var rgb := Color(0.05, 0.12, 0.06) if conifer else Color(0.08 + 0.04 * lineage, 0.17, 0.055 - 0.01 * lineage)
	var row := _row(height, crown, height * rng.randf_range(0.011, 0.016), height * (0.12 if conifer else 0.7), full * rng.randf_range(0.85, 1.0), 0.22 * height, rgb, Color(0.12, 0.22, 0.09))
	row[5] = rng.randf_range(-0.04, 0.04) * height
	row[6] = rng.randf_range(-0.04, 0.04) * height
	return row

func _herb_row(height: float, spread: float, rgb: Color) -> PackedFloat32Array:
	# Meadow grass grows as broad, overlapping tussocks; reeds stay narrow stands.
	var crown := height * (0.85 if spread > 0.6 else (0.3 if height > 0.85 else 0.85))
	var form := FloraDioramaRenderer.Form.FERN if spread > 0.6 else (FloraDioramaRenderer.Form.REED if height > 0.85 else FloraDioramaRenderer.Form.GRASS)
	var full := _full_leaf(form, height, crown)
	return _row(height, crown, 0.0, height * spread, full * rng.randf_range(0.8, 1.0), 0.22 * height, rgb, Color(0.13, 0.22, 0.08))

func _shrub_row(height: float, fruit: float) -> PackedFloat32Array:
	var crown := height * 0.9
	var full := _full_leaf(FloraDioramaRenderer.Form.BRAMBLE, height, crown)
	var row := _row(height, crown, 0.012, height * 0.8, full * rng.randf_range(0.85, 1.0), 0.22 * height, Color(0.07, 0.15, 0.06), Color(0.1, 0.18, 0.08))
	row[12] = 0.025 if fruit > 0.0 else 0.0
	row[13] = 0.83 * height
	row[14] = 0.6
	row[23] = fruit
	return row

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

func _synthetic_heights() -> PackedFloat32Array:
	var heights := PackedFloat32Array()
	for z in SIZE + 1:
		for x in SIZE + 1:
			heights.append(ground(x, z))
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
	terrain_material.shader = TERRAIN_SHADER
	terrain_material.set_shader_parameter("ground_detail", load("res://assets/look/diorama/ground_detail.png"))
	terrain_material.set_shader_parameter("macro_noise", load("res://assets/look/macro_noise.png"))
	terrain_material.set_shader_parameter("water_level", WATER_LEVEL)
	instance.material_override = terrain_material
	add_child(instance)

## Water mesh over `rect` with COLOR.a = depth / 3 m (the live water contract).
func _build_pond(height_at: Callable, rect: Rect2) -> void:
	var st := SurfaceTool.new()
	st.begin(Mesh.PRIMITIVE_TRIANGLES)
	var steps := Vector2i(ceili(rect.size.x / 0.5), ceili(rect.size.y / 0.5))
	for j in steps.y + 1:
		for i in steps.x + 1:
			var p := rect.position + rect.size * Vector2(float(i) / steps.x, float(j) / steps.y)
			var depth := clampf((WATER_LEVEL - float(height_at.call(p.x, p.y))) / 3.0, 0.0, 1.0)
			st.set_color(Color(1, 1, 1, depth))
			st.set_normal(Vector3.UP)
			st.add_vertex(Vector3(p.x, WATER_LEVEL, p.y))
	var row := steps.x + 1
	for j in steps.y:
		for i in steps.x:
			var a := j * row + i
			st.add_index(a); st.add_index(a + 1); st.add_index(a + row)
			st.add_index(a + 1); st.add_index(a + row + 1); st.add_index(a + row)
	var pond := MeshInstance3D.new()
	pond.name = "Pond"
	pond.mesh = st.commit()
	var material := ShaderMaterial.new()
	material.shader = POND_SHADER
	material.set_shader_parameter("water_normal", load("res://assets/look/water_normal.png"))
	pond.material_override = material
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
	material.albedo_color = Color(0.2, 0.26, 0.17)
	material.roughness = 1.0
	hills.material_override = material
	hills.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(hills)

## Four evolved bodies in the sunlit clearing, drawn through the product CreatureRenderer from
## stride-33 motion rows: three upright grazers (one plated) and a striped crawler at the pond.
func _place_creatures() -> void:
	var rows := PackedFloat32Array()
	var ids := PackedInt64Array()
	var specs := [
		[Vector2(73.0, 99.0), 0.4, Vector3(1.55, 1.6, 0.5), 2, Color(0.78, 0.48, 0.26), 0.12, Vector4(0.0, 0.035, 0.06, 0.028), Vector4.ZERO],
		[Vector2(77.5, 101.5), -0.2, Vector3(1.6, 1.55, 0.52), 2, Color(0.72, 0.42, 0.22), 0.12, Vector4(0.0, 0.036, 0.06, 0.028), Vector4.ZERO],
		[Vector2(81.0, 97.0), 2.6, Vector3(1.5, 1.5, 0.5), 2, Color(0.62, 0.5, 0.3), 0.3, Vector4(0.018, 0.04, 0.06, 0.026), Vector4.ZERO],
		[Vector2(66.5, 113.5), 2.2, Vector3(0.65, 0.34, 0.3), 0, Color(0.45, 0.32, 0.2), 0.1, Vector4(0.0, 0.02, 0.03, 0.016), Vector4(0.7, 0.35, 0.9, 1.0)],
	]
	for i in specs.size():
		var spec: Array = specs[i]
		var at: Vector2 = spec[0]
		var row := PackedFloat32Array()
		row.resize(33)
		row[0] = at.x; row[1] = ground(at.x, at.y); row[2] = at.y
		row[3] = cos(spec[1]); row[4] = sin(spec[1])
		row[8] = 0.8
		var dims: Vector3 = spec[2]
		row[12] = dims.x; row[13] = dims.y; row[14] = dims.z
		row[15] = spec[3]
		var coat: Color = spec[4]
		row[16] = coat.r; row[17] = coat.g; row[18] = coat.b
		row[19] = spec[5]; row[20] = 0.996
		var body: Vector4 = spec[6]
		row[23] = body.x; row[24] = body.y; row[25] = body.z; row[26] = body.w
		var genes: Vector4 = spec[7]
		if genes.w > 0.0:
			row[29] = 0.12 + 0.64 * genes.x; row[30] = 0.10 + 0.68 * genes.y; row[31] = 0.12 + 0.64 * (1.0 - genes.x); row[32] = genes.z
		rows.append_array(row)
		ids.append(i + 1)
	creatures.apply_motion_state({"snapshot_seq": 1, "sim_time": 0.0, "stride": 33, "ids": ids, "state": rows})

# ---- Live sim ---------------------------------------------------------------------------------

func _build_live() -> void:
	sim = ClassDB.instantiate("EvolutionSimNode")
	add_child(sim)
	sim.call("set_scenario_name", "product_viewer")
	sim.call("set_telemetry_profile", "off")
	sim.call("set_scenario_overrides", PackedStringArray(["EVOL_FLORA_V2=1", "EVOL_RAW_OPTICS=1", "EVOL_BIOMECHANICS_V2=1"]))
	sim.call("reset_sim", 1, true)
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
	_build_pond(height_at, Rect2(0.0, 0.0, width * cell, depth * cell))
	var state: Dictionary = sim.call("get_flora_trait_state", 1 << 17)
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
		heights_m.append(flora.pages.current_rows[row * FloraTraitPages.ROW_FLOATS])
	heights_m.sort()
	var tail := heights_m.size() - 1
	print("[DIORAMA_SHOWCASE] live plants=%d forms=%s creatures=%d height p50=%.2f p95=%.2f max=%.2f m" % [flora.pages.row_count, _form_counts(), creatures.tracks.size(),
		heights_m[tail / 2] if tail >= 0 else 0.0, heights_m[tail * 95 / 100] if tail >= 0 else 0.0, heights_m[tail] if tail >= 0 else 0.0])
