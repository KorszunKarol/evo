extends SceneTree
## Earthy Naturalist Diorama flora contracts:
##   godot --headless --path game -s res://tests/flora_diorama_probe.gd
## Kit vertex contract and budgets (diorama_flora_kit.py), trait-only growth-form choice for
## PlantMorphologyV3 rows (eleven texels), instance placement
## and rebuild rules, dual-snapshot pages, and that every diorama shader compiles.
## With a real renderer (no --headless, e.g. --rendering-method gl_compatibility) it also
## renders V3 rows and checks on pixels that fruit needs ripe_count > 0 and that moss_fraction
## greens the bark.

const Pages := preload("res://scripts/FloraTraitPages.gd")
const Carcasses := preload("res://scripts/CarcassRenderer.gd")
const Form := FloraDioramaRenderer.Form

var failures := 0
var checks := 0

func _initialize() -> void:
	call_deferred("run")

func check(ok: bool, message: String) -> void:
	checks += 1
	if not ok:
		failures += 1
		push_error(message)

func run() -> void:
	_kits()
	_forms_v3()
	_pages_v3()
	_native_trait_pages()
	_renderer()
	_renderer_v3()
	_plant_renderer_v3()
	_fallback_packer()
	_native_packer()
	_woody_reach()
	_creature_fallback()
	_carcass_renderer()
	_shaders()
	_world_default_look()
	if DisplayServer.get_name() != "headless":
		await _pixels()
	else:
		print("[DIORAMA_PIXELS] skipped (headless)")
	print("[DIORAMA_RESULT] checks=%d failures=%d" % [checks, failures])
	quit(1 if failures > 0 else 0)

const LEVELS: Array[float] = [0.05, 0.2, 0.55, 1.2, 2.7, 5.0, 8.0]

## A PlantMorphologyV3 row (44 floats). `bands` holds the seven leaf-band areas.
static func v3row(height: float, stems: int, lma: float, dissection: float, aspect: float, crown := 1.0,
		bands := PackedFloat32Array([0, 0.5, 0, 0, 0, 0, 0])) -> PackedFloat32Array:
	var r := PackedFloat32Array()
	r.resize(44)
	r[0] = height; r[1] = crown; r[4] = stems; r[5] = 0.01 * height if stems > 0 else 0.0; r[6] = 0.3 * r[5]
	r[8] = lma; r[9] = dissection; r[10] = aspect
	r[20] = 0.09; r[21] = 0.21; r[22] = 0.06; r[31] = 0.13; r[32] = 0.2; r[33] = 0.08
	r[24] = 0.135; r[25] = 0.09; r[26] = 0.056; r[28] = 0.066; r[29] = 0.12; r[30] = 0.045
	var area := 0.0
	var floor_m := -1.0
	for b in 7:
		r[35 + b] = bands[b]
		area += bands[b]
		if floor_m < 0.0 and bands[b] > 0.0:
			floor_m = LEVELS[b]
	r[2] = maxf(floor_m, 0.0)
	r[3] = area
	return r

func _kits() -> void:
	var renderer := FloraDioramaRenderer.new()
	renderer.setup()
	check(renderer.kits.size() == 6, "six botanical kits")
	var summary := []
	var budgets := {}
	var clusters := {}
	for form in renderer.kits.size():
		var mesh := renderer.kits[form]
		var leaves := 0
		var wood_ok := true
		var contract := true
		for surface in mesh.get_surface_count():
			check(mesh.surface_get_format(surface) & Mesh.ARRAY_FORMAT_CUSTOM0 != 0, "%s surface %d carries CUSTOM0" % [FloraDioramaRenderer.KIT_NAMES[form], surface])
			var arrays := mesh.surface_get_arrays(surface)
			var uv2: PackedVector2Array = arrays[Mesh.ARRAY_TEX_UV2]
			var custom: PackedFloat32Array = arrays[Mesh.ARRAY_CUSTOM0]
			var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
			var normals: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL]
			var part := roundi(uv2[0].x)
			for v in vertices.size():
				# Surface 1 is all leaf cards; surface 0 holds wood (0) and fruit (2).
				var own := roundi(uv2[v].x)
				contract = contract and (own == 1) == (part == 1) and own in [0, 1, 2] and uv2[v].y > -1e-3 and uv2[v].y < 1.001
				if part == 1:
					contract = contract and custom[4 * v] > 0.0 and custom[4 * v] < 1.0 and custom[4 * v + 1] in [0.0, 1.0]
				# The trunk axis recovered as VERTEX - NORMAL * radius stands on the kit's origin.
				if own == 0 and form in [Form.BROADLEAF, Form.CONIFER] and uv2[v].y < 0.12 and custom[4 * v + 2] > 0.01:
					var axis := vertices[v] - normals[v] * custom[4 * v + 2]
					wood_ok = wood_ok and Vector2(axis.x, axis.z).length() < 0.02
			if part == 1:
				leaves += vertices.size()
		check(contract, "%s: parts, along and ranks follow the vertex contract" % FloraDioramaRenderer.KIT_NAMES[form])
		check(wood_ok, "%s: wood rings recover their axis" % FloraDioramaRenderer.KIT_NAMES[form])
		check(leaves > 0, "%s has leaf cards" % FloraDioramaRenderer.KIT_NAMES[form])
		var aabb := mesh.get_aabb()
		check(absf(aabb.end.y - 1.0) < 0.01, "%s is one unit tall" % FloraDioramaRenderer.KIT_NAMES[form])
		summary.append("%s=%d" % [FloraDioramaRenderer.KIT_NAMES[form], mesh.get_surface_count()])
		var triangles := 0
		var fruit_ranks := {}
		for surface in mesh.get_surface_count():
			var arrays := mesh.surface_get_arrays(surface)
			var index: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
			triangles += (index.size() if not index.is_empty() else (arrays[Mesh.ARRAY_VERTEX] as PackedVector3Array).size()) / 3
			var uv2: PackedVector2Array = arrays[Mesh.ARRAY_TEX_UV2]
			var custom: PackedFloat32Array = arrays[Mesh.ARRAY_CUSTOM0]
			for v in uv2.size():
				if roundi(uv2[v].x) == 2:
					fruit_ranks[snappedf(custom[4 * v], 1e-4)] = true
		budgets[form] = triangles
		clusters[form] = fruit_ranks.size()
	renderer.free()
	check(budgets[Form.BRAMBLE] <= 500, "bramble kit <= 500 triangles (%d)" % budgets[Form.BRAMBLE])
	check(clusters[Form.BROADLEAF] >= 3 and clusters[Form.BRAMBLE] >= 2, "broadleaf and bramble carry fruit clusters (%d, %d)" % [clusters[Form.BROADLEAF], clusters[Form.BRAMBLE]])
	print("[DIORAMA_BUDGET] triangles %s fruit clusters %s" % [budgets, clusters])
	print("[DIORAMA_KITS] surfaces %s contract=PASS" % [" ".join(summary)])

func _forms_v3() -> void:
	var cases := {
		Form.GRASS: v3row(0.4, 0, 60.0, 0.05, 17.0),
		Form.FERN: v3row(0.4, 0, 60.0, 0.8, 3.0),
		Form.REED: v3row(0.45, 0, 220.0, 0.02, 24.0),
		Form.BRAMBLE: v3row(1.3, 3, 120.0, 0.1, 6.0),
		Form.BROADLEAF: v3row(8.0, 1, 70.0, 0.1, 2.5),
		Form.CONIFER: v3row(8.0, 1, 220.0, 0.0, 21.0),
	}
	var exact := true
	for form: int in cases:
		var w := FloraDioramaRenderer.form_weights(cases[form], 0)
		var total := 0.0
		for value in w:
			total += value
		exact = exact and w[form] > 0.99 and absf(total - 1.0) < 1e-5
	check(exact, "V3: each archetypal row is wholly its own form")
	# Zero stems is groundcover at any height; any stem is never groundcover.
	var tall_herb := FloraDioramaRenderer.form_weights(v3row(25.0, 0, 60.0, 0.05, 17.0), 0)
	check(tall_herb[Form.GRASS] > 0.99, "V3: stem_count 0 stays groundcover however tall")
	var woody_seedling := FloraDioramaRenderer.form_weights(v3row(0.15, 1, 70.0, 0.1, 2.5), 0)
	check(woody_seedling[Form.BRAMBLE] > 0.99, "V3: a short single stem is a shrub, never groundcover")
	check(FloraDioramaRenderer.form_weights(v3row(4.0, 3, 70.0, 0.1, 2.5), 0)[Form.BRAMBLE] > 0.99, "V3: a 4 m multi-stem plant stays a shrub")
	check(FloraDioramaRenderer.form_weights(v3row(4.0, 1, 70.0, 0.1, 2.5), 0)[Form.BROADLEAF] > 0.99, "V3: a 4 m single stem is a tree")
	check(FloraDioramaRenderer.form_weights(v3row(8.0, 3, 70.0, 0.1, 2.5), 0)[Form.BROADLEAF] > 0.99, "V3: an 8 m multi-stem plant is a coppiced tree")
	# LMA drives needles: x = (lma - 40) / 200, monotonic, 0 at soft leaves and 1 at the top.
	var monotonic := true
	var previous := -1.0
	for lma in range(40, 241, 10):
		var share := FloraDioramaRenderer.conifer_share(v3row(8.0, 1, float(lma), 0.0, 2.0), 0)
		monotonic = monotonic and share >= previous
		previous = share
	check(monotonic, "V3: conifer share rises monotonically with LMA")
	check(FloraDioramaRenderer.conifer_share(v3row(8.0, 1, 40.0, 0.0, 2.0), 0) == 0.0 and FloraDioramaRenderer.conifer_share(v3row(8.0, 1, 240.0, 0.0, 2.0), 0) == 1.0, "V3: lma 40 is broadleaf, lma 240 is conifer")
	var mid := FloraDioramaRenderer.form_weights(v3row(8.0, 1, 145.0, 0.0, 2.0), 0)
	check(mid[Form.CONIFER] > 0.05 and mid[Form.BROADLEAF] > 0.05, "V3: intermediate LMA blends broadleaf and conifer")
	# Dissection drives fronds continuously for blade-shaped groundcover.
	monotonic = true
	previous = -1.0
	for step in 11:
		var fern := FloraDioramaRenderer.form_weights(v3row(0.4, 0, 60.0, step / 10.0, 17.0), 0)[Form.FERN]
		monotonic = monotonic and fern >= previous
		previous = fern
	check(monotonic and previous > 0.99, "V3: fern share rises monotonically with dissection")
	check(FloraDioramaRenderer.form_weights(v3row(0.4, 0, 60.0, 0.0, 17.0), 0)[Form.FERN] == 0.0, "V3: undissected narrow blades are not fern")
	var split := FloraDioramaRenderer.classify(v3row(0.4, 0, 60.0, 0.42, 17.0), 1)[0]
	check((split & 15) != ((split >> 4) & 15) and (split >> 8) < 16, "V3: a fern/grass transition draws two forms")
	print("[DIORAMA_FORMS_V3] archetypes=PASS stems=PASS lma=PASS dissection=PASS")

func _pages_v3() -> void:
	var pages := Pages.new()
	var rows := PackedFloat32Array()
	var ids := PackedInt64Array()
	var positions := PackedFloat32Array()
	for i in 300:
		var r := v3row(0.4 + 0.01 * i, i % 3, 60.0 + i, 0.1, 17.0)
		r[15] = float(i % 2)
		r[27] = 0.001 * i
		rows.append_array(r)
		ids.append(i + 1)
		positions.append_array(PackedFloat32Array([float(i), 0.0, 0.0]))
	var state := {"ids": ids, "positions": positions, "texels": rows, "texel_width": 11, "schema_version": 3, "tick_count": 30}
	check(pages.commit(state) == Pages.Change.MEMBERSHIP and pages.texel_width == 11 and pages.row_floats == 44, "V3 rows commit with 11 texels")
	var image := pages.curr_texture.get_image()
	check(image.get_width() == 256 * 11 and image.get_height() == 2, "V3 page: 256 rows x 11 texels per line")
	var exact := true
	for row in [0, 1, 255, 256, 299]:
		for k in 11:
			var c := image.get_pixel((row % 256) * 11 + k, row / 256)
			var o: int = row * 44 + 4 * k
			exact = exact and c.r == rows[o] and c.g == rows[o + 1] and c.b == rows[o + 2] and c.a == rows[o + 3]
	check(exact, "V3 page texel k of row r holds floats 44r + 4k .. +3")
	check(pages.commit({"ids": ids, "positions": positions, "texels": rows.slice(0, rows.size() - 4), "texel_width": 11}) == Pages.Change.MEMBERSHIP and pages.row_count == 0, "a V3 state with a short texel array clears")
	pages.commit(state)
	check(pages.texel_width == 11 and pages.previous_rows == rows and pages.current_rows == rows, "a commit after a clear restarts both pages from the new rows")
	check(pages.commit({"ids": ids, "positions": positions, "texels": rows.slice(0, 300 * 24), "texel_width": 6}) == Pages.Change.MEMBERSHIP and pages.row_count == 0, "six-texel rows are rejected")
	pages.commit(state)
	check(pages.commit({"ids": ids, "positions": positions, "texels": rows, "texel_width": 7}) == Pages.Change.MEMBERSHIP and pages.row_count == 0, "unknown texel widths are rejected")
	print("[DIORAMA_PAGES_V3] packing=PASS restart=PASS")

func _renderer_v3() -> void:
	var flora := FloraDioramaRenderer.new()
	flora.setup()
	root.add_child(flora)
	var rows := PackedFloat32Array()
	var ids := PackedInt64Array()
	var positions := PackedFloat32Array()
	var forms := [v3row(0.4, 0, 60.0, 0.05, 17.0), v3row(8.0, 1, 220.0, 0.0, 21.0), v3row(1.3, 3, 120.0, 0.1, 6.0)]
	for i in 60:
		var r: PackedFloat32Array = forms[i % 3].duplicate()
		if i == 2:
			r[42] = 0.11
			r[43] = -0.07
		rows.append_array(r)
		ids.append((1 << 62) | (i + 1))
		positions.append_array(PackedFloat32Array([float(i % 30) * 2.0, 0.0, float(i / 30) * 20.0]))
	check(flora.apply_state({"ids": ids, "positions": positions, "texels": rows, "texel_width": 11, "tick_count": 30, "landscape_cell_size": 1.0}), "V3 rows activate the renderer")
	var counts := {}
	var uniform_ok := true
	var h := FloraDioramaRenderer.seat_hash(4.0, 0.0)
	var expected := Vector3(4.0 + (h.y - 0.5) * 2.0 * FloraDioramaRenderer.JITTER.x + 0.11, 0.0, (h.z - 0.5) * 2.0 * FloraDioramaRenderer.JITTER.y - 0.07)
	var anchored := flora.seat_of(2).distance_to(expected) < 1e-5 and flora.seat_of(5).distance_to(Vector3(10.0 + (FloraDioramaRenderer.seat_hash(10.0, 0.0).y - 0.5) * 2.0 * FloraDioramaRenderer.JITTER.x, 0.0, (FloraDioramaRenderer.seat_hash(10.0, 0.0).z - 0.5) * 2.0 * FloraDioramaRenderer.JITTER.y)) < 1e-5
	for key in flora.tiles:
		var multimesh := flora.tiles[key].multimesh
		counts[key.x] = counts.get(key.x, 0) + multimesh.instance_count
		# With a real renderer the instance buffer is readable: the seat is the instance origin.
		if DisplayServer.get_name() != "headless":
			for i in multimesh.instance_count:
				if int(multimesh.get_instance_custom_data(i).r) == 2:
					anchored = anchored and multimesh.get_instance_transform(i).origin.distance_to(expected) < 1e-4
	for material in flora.materials:
		uniform_ok = uniform_ok and int(material.get_shader_parameter("flora_texels")) == 11
	check(counts.get(Form.GRASS, 0) == 20 and counts.get(Form.CONIFER, 0) == 20 and counts.get(Form.BRAMBLE, 0) == 20, "V3 rows place grass, conifer and shrub instances (%s)" % counts)
	check(anchored, "V3 anchor_dx / anchor_dz move the seat")
	check(uniform_ok, "materials decode 11 texels per row")
	flora.free()
	print("[DIORAMA_RENDERER_V3] instances=PASS anchors=PASS")

func _plant_renderer_v3() -> void:
	var plants := PlantRenderer.new()
	root.add_child(plants)
	plants.setup()
	var flora := plants.flora
	check(plants.get_child_count() == 1 and plants.get_child(0) == flora, "Diorama is the sole plant renderer")
	flora.apply_state({"ids": PackedInt64Array([1]), "positions": PackedFloat32Array([0.0, 0.0, 0.0]),
		"texels": v3row(0.4, 0, 60.0, 0.05, 17.0), "texel_width": 11, "tick_count": 30, "landscape_cell_size": 1.0})
	check(flora.is_active() and plants.flora == flora, "PlantRenderer draws V3 rows with its existing Diorama renderer")
	flora.apply_state({})
	check(not flora.is_active() and plants.get_child_count() == 1, "empty flora does not activate another renderer")
	plants.free()

## Random PlantMorphologyV3 rows spanning every growth-form band.
func _random_rows(rng: RandomNumberGenerator, count: int) -> PackedFloat32Array:
	var rows := PackedFloat32Array()
	for i in count:
		var bands := PackedFloat32Array([0, rng.randf(), rng.randf(), 0, 0, 0, 0])
		var r := v3row(rng.randf_range(0.05, 9.0), rng.randi_range(0, 4), rng.randf_range(40.0, 260.0), rng.randf(), rng.randf_range(1.0, 30.0), rng.randf_range(0.05, 3.0), bands)
		r[42] = rng.randf_range(-0.2, 0.2)
		r[43] = rng.randf_range(-0.2, 0.2)
		rows.append_array(r)
	return rows

## The allocation-free GDScript fallback equals the per-row reference: classify() against
## form_weights(), and each instance against the documented 16-float layout and tile key.
func _fallback_packer() -> void:
	var rng := RandomNumberGenerator.new()
	rng.seed = 7
	var same := true
	var instances_ok := true
	var timings := []
	for pass_index in 2:
		var texels := Pages.V3_TEXELS
		var count := 600
		var rows := _random_rows(rng, count)
		var choices := FloraDioramaRenderer.classify(rows, count)
		for r in count:
			var w := FloraDioramaRenderer.form_weights(rows, r * 4 * texels)
			var first := 0
			for f in range(1, w.size()):
				if w[f] > w[first]:
					first = f
			var second := 0 if first != 0 else 1
			for f in w.size():
				if f != first and w[f] > w[second]:
					second = f
			var share := 16
			if w[second] >= FloraDioramaRenderer.BLEND_MIN:
				share = clampi(roundi(16.0 * w[first] / (w[first] + w[second])), 8, 16)
			same = same and choices[r] == (first | (second << 4) | (share << 8))
		var flora := FloraDioramaRenderer.new()
		flora.setup()
		root.add_child(flora)
		var ids := PackedInt64Array()
		var positions := PackedFloat32Array()
		for r in count:
			ids.append((1 << 62) | (r + 1))
			positions.append_array(PackedFloat32Array([float(r % 40) * 1.7, 0.3, float(r / 40) * 4.1]))
		var start := Time.get_ticks_usec()
		flora.apply_state({"ids": ids, "positions": positions, "texels": rows, "texel_width": texels, "tick_count": 30, "landscape_cell_size": 1.25})
		timings.append("pass %d %.2f ms" % [pass_index, (Time.get_ticks_usec() - start) / 1000.0])
		same = same and flora.choices == choices
		var builds: Dictionary[Vector3i, FloraDioramaRenderer.TileBuild] = {}
		for r in count:
			var seat := flora.seat_of(r)
			var turn := FloraDioramaRenderer.seat_hash(positions[3 * r], positions[3 * r + 2]).x
			flora._emit(builds, choices[r] & 15, seat, turn, r, 0.0, 1.0, 1.0, 1.0)
			var key := Vector3i(choices[r] & 15, floori(seat.x / FloraDioramaRenderer.TILE_METRES), floori(seat.z / FloraDioramaRenderer.TILE_METRES))
			var build: FloraDioramaRenderer.TileBuild = builds[key]
			var b := build.buffer.slice((build.count - 1) * 16, build.count * 16)
			var c := cos(turn * TAU)
			var s := sin(turn * TAU)
			var expected := PackedFloat32Array([c, 0.0, s, seat.x, 0.0, 1.0, 0.0, seat.y, -s, 0.0, c, seat.z, float(r % 256), float(r / 256), 0.0, 1.0])
			instances_ok = instances_ok and b == expected
		var drawn := 0
		for key in flora.tiles:
			drawn += flora.tiles[key].multimesh.instance_count
		var expected_drawn := 0
		for choice in choices:
			expected_drawn += 1 if (choice >> 8) == 16 else 2
		instances_ok = instances_ok and drawn == expected_drawn
		flora.free()
	check(same, "classify() equals the form_weights() reference")
	check(instances_ok, "fallback instances follow the 16-float layout and tile keys")
	print("[DIORAMA_FALLBACK] classify=PASS layout=PASS apply_state 600 rows: %s" % ", ".join(timings))

## Stands in for EvolutionSimNode.pack_flora_diorama_tiles().
class MockPacker:
	extends RefCounted
	var calls: Array = []
	var choices := PackedInt32Array()
	var buffer := PackedFloat32Array()
	func pack_flora_diorama_tiles(positions: PackedFloat32Array, rows: PackedFloat32Array, texel_width: int, cell_metres: float, tile_metres: float, row_slots: int) -> Dictionary:
		calls.append([positions.size(), rows.size(), texel_width, cell_metres, tile_metres, row_slots])
		return {"choices": choices, "keys": [Vector3i(Form.BRAMBLE, 0, 0)], "buffers": [buffer], "aabbs": [AABB(Vector3(-1, -2, -1), Vector3(34, 9, 34))]}

## The native packer contract: called with the committed pages, its choices and tiles are used
## as given and a commit with unchanged choices and membership does not re-upload.
func _native_packer() -> void:
	var packer := MockPacker.new()
	packer.choices = PackedInt32Array([Form.BRAMBLE | (16 << 8), Form.BRAMBLE | (16 << 8)])
	packer.buffer = PackedFloat32Array([1, 0, 0, 2, 0, 1, 0, 0, 0, 0, 1, 3, 0, 0, 0, 1, 1, 0, 0, 5, 0, 1, 0, 0, 0, 0, 1, 6, 1, 0, 0, 1])
	var flora := FloraDioramaRenderer.new()
	flora.setup()
	root.add_child(flora)
	flora.tile_packer = packer
	var rows := v3row(0.4, 0, 60.0, 0.05, 17.0)
	rows.append_array(v3row(0.4, 0, 60.0, 0.05, 17.0))
	var state := {"ids": PackedInt64Array([1, 2]), "positions": PackedFloat32Array([2, 0, 3, 5, 0, 6]), "texels": rows, "texel_width": 11, "tick_count": 30, "landscape_cell_size": 1.25}
	check(flora.has_native_packer() and flora.apply_state(state), "a native packer activates the renderer")
	var call: Array = packer.calls[0] if not packer.calls.is_empty() else []
	check(call == [6, 88, 11, 1.25, FloraDioramaRenderer.TILE_METRES, Pages.ROW_SLOTS], "packer receives positions, rows, texel width, cell, tile and row slots (%s)" % [call])
	var tile: MultiMeshInstance3D = flora.tiles.get(Vector3i(Form.BRAMBLE, 0, 0))
	check(flora.choices == packer.choices and tile != null and tile.visible and tile.multimesh.instance_count == 2 and tile.custom_aabb == AABB(Vector3(-1, -2, -1), Vector3(34, 9, 34)),
		"packer choices, buffers and boxes are used as given (grass rows drawn as brambles)")
	var grown := rows.duplicate()
	grown[0] = 0.5
	var next := state.duplicate()
	next.texels = grown
	next.tick_count = 60
	packer.buffer = PackedFloat32Array()
	flora.apply_state(next)
	check(packer.calls.size() == 2 and tile.multimesh.instance_count == 2, "unchanged choices and membership keep the uploaded tiles")
	flora.free()
	print("[DIORAMA_PACKER] contract=PASS reuse=PASS")

func _native_trait_pages() -> void:
	if not ClassDB.class_has_method("EvolutionSimNode", "prepare_flora_trait_pages"):
		print("[DIORAMA_NATIVE_PAGES] skipped (page packer unavailable)")
		return
	var sim: Node = ClassDB.instantiate("EvolutionSimNode")
	var fallback := Pages.new()
	var v3 := PackedFloat32Array()
	var ids := PackedInt64Array()
	var positions := PackedFloat32Array()
	for i in 257:
		ids.append((1 << 62) | (i + 1))
		positions.append_array(PackedFloat32Array([2.0 * i, 0.0, 1.0]))
		v3.append_array(v3row(0.1 + i * 0.001, 0, 60.0, 0.05, 17.0))
	var initial := {"ids": ids, "positions": positions, "texels": v3, "texel_width": 11, "tick_count": 30}
	var growth := initial.duplicate()
	var grown := v3.duplicate()
	for i in ids.size():
		grown[44 * i] += 0.01
	growth.texels = grown
	growth.tick_count = 60
	# Remove the first seat and add a newborn before the first survivor. Replace another
	# plant in its seat, and append a newborn after the last old seat.
	var churn_ids := ids.slice(1)
	var churn_positions := positions.slice(3)
	var churn_rows := grown.slice(44)
	churn_positions[0] = 1.0
	churn_ids[0] = (1 << 62) | 258
	churn_ids[2] = (1 << 62) | 259
	churn_ids[3] = (1 << 62) | 260
	churn_ids.append((1 << 62) | 261)
	churn_positions.append_array(PackedFloat32Array([514.0, 0.0, 1.0]))
	churn_rows.append_array(v3row(0.9, 0, 60.0, 0.05, 17.0))
	for i in churn_ids.size():
		churn_rows[44 * i] += 0.02
	var churn := {"ids": churn_ids, "positions": churn_positions, "texels": churn_rows, "texel_width": 11, "tick_count": 90}
	var smaller := {"ids": churn_ids.slice(1, 5), "positions": churn_positions.slice(3, 15),
		"texels": churn_rows.slice(44, 220), "texel_width": 11, "tick_count": 120}
	var invalid := smaller.duplicate()
	invalid.texels = smaller.texels.slice(1)
	_check_native_page_bytes(sim, fallback, initial, "first commit")
	_check_native_page_bytes(sim, fallback, growth, "trait changes")
	_check_native_page_bytes(sim, fallback, growth, "unchanged state")
	_check_native_page_bytes(sim, fallback, churn, "membership churn and seat takeover")
	_check_native_page_bytes(sim, fallback, smaller, "unused rows after shrink")
	_check_native_page_bytes(sim, fallback, invalid, "malformed rows")
	_check_native_page_bytes(sim, fallback, smaller, "repopulate after clear")

	var native := Pages.new()
	check(native.commit(initial, sim) == Pages.Change.MEMBERSHIP and native.curr_texture.get_size() == Vector2(2816, 2),
		"FloraTraitPages uploads both native pages at their padded size")
	check(native.commit(growth, sim) == Pages.Change.TRAITS and native.advance(75) and is_equal_approx(native.blend, 0.5),
		"native trait commits share presentation timing with the fallback")
	native.clear()
	check(native.commit(growth, sim) == Pages.Change.MEMBERSHIP, "clearing the renderer restarts native pages")
	sim.call("reset_sim", 1, true)
	fallback.clear()
	_check_native_page_bytes(sim, fallback, growth, "simulation reset with identical ids and traits")
	sim.free()

func _check_native_page_bytes(sim: Node, fallback: Pages, state: Dictionary, label: String) -> void:
	var packed: Dictionary = sim.call("prepare_flora_trait_pages", state.ids, state.positions, state.texels, state.texel_width, false)
	var change := fallback.commit(state)
	if fallback.row_count == 0:
		check(packed.is_empty(), "%s clears native pages" % label)
		return
	check(packed.get("change", -1) == change, "%s matches fallback change" % label)
	if change == Pages.Change.NONE:
		check(not packed.has("curr_bytes"), "%s skips page packing" % label)
		return
	var capacity := int(fallback.curr_texture.get_height()) * Pages.ROW_SLOTS
	var prev := Pages.page(fallback.previous_rows, capacity, fallback.texel_width).get_data()
	var curr := Pages.page(fallback.current_rows, capacity, fallback.texel_width).get_data()
	check(packed.get("capacity", 0) == capacity, "%s matches padded capacity" % label)
	check(packed.get("prev_bytes") == prev, "%s previous RGBAF bytes match" % label)
	check(packed.get("curr_bytes") == curr, "%s current RGBAF bytes match" % label)

## Young woody plants: the bramble kit stays a compact bush (drawn crown <= height at the
## widest spread) and woody forms fade out at the camera; groundcover never does.
func _woody_reach() -> void:
	var manifest: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(FloraDioramaRenderer.KIT_DIR + "kits.json"))
	var bramble := float(manifest.kits.bramble.crown_radius)
	check(bramble < 1.0, "bramble kit is narrower than tall (crown %.3f)" % bramble)
	check(FloraDioramaRenderer.MAX_SPREAD[Form.BRAMBLE] * bramble <= 1.0, "widest bramble crown <= its height (%.2f)" % [FloraDioramaRenderer.MAX_SPREAD[Form.BRAMBLE] * bramble])
	var fades := true
	for form in Form.size():
		var fade: Vector2 = FloraDioramaRenderer.NEAR_FADE[form]
		fades = fades and (fade == Vector2.ZERO if form <= Form.REED else fade.x > 0.0 and fade.y > fade.x)
	var flora := FloraDioramaRenderer.new()
	flora.setup()
	for material in flora.materials:
		fades = fades and material.get_shader_parameter("kit_near_fade") is Vector2
	flora.free()
	check(fades, "woody forms fade at the camera, groundcover does not")
	print("[DIORAMA_WOODY] bramble crown=%.3f max drawn crown/height=%.2f near fade=PASS" % [bramble, FloraDioramaRenderer.MAX_SPREAD[Form.BRAMBLE] * bramble])

## Without the native baker and its cache, a creature body still has the rig CreatureRenderer reads.
func _creature_fallback() -> void:
	var mesh := CreatureBodyMesh.placeholder()
	var bones: PackedVector3Array = mesh.get_meta("bone_pivots", PackedVector3Array())
	var feet: PackedVector3Array = mesh.get_meta("feet", PackedVector3Array())
	check(mesh.get_surface_count() == 1 and bones.size() == 19 and feet.size() == 8 and mesh.get_meta("head_pivot") is Vector3, "placeholder creature body carries the rig metadata")
	check(not FileAccess.get_file_as_string("res://scripts/CreatureBodyMesh.gd").contains("CreatureSdfBaker.new"), "CreatureBodyMesh compiles without the native baker class")
	print("[CREATURE_FALLBACK] placeholder=PASS baker by name=PASS")

## Carcass rows: one instance per body, scaled by radius_m, shrinking smoothly as grams go;
## the procedural body is a closed mesh wound clockwise from outside (Godot front faces).
func _carcass_renderer() -> void:
	var mesh := Carcasses.build_mesh()
	var arrays: Array = mesh.surface_get_arrays(0)
	var verts: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var idxs: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
	var edges := {}
	var signed_volume := 0.0
	var min_y := INF
	for v in verts:
		min_y = minf(min_y, v.y)
	for i in range(0, idxs.size(), 3):
		var a := verts[idxs[i]]; var b := verts[idxs[i + 1]]; var c := verts[idxs[i + 2]]
		signed_volume += a.dot((b - a).cross(c - a)) / 6.0
		for e in [[idxs[i], idxs[i + 1]], [idxs[i + 1], idxs[i + 2]], [idxs[i + 2], idxs[i]]]:
			var key := Vector2i(mini(e[0], e[1]), maxi(e[0], e[1]))
			edges[key] = int(edges.get(key, 0)) + 1
	var open_edges := 0
	for count in edges.values():
		if int(count) != 2:
			open_edges += 1
	check(open_edges == 0, "carcass body is closed (%d open edges)" % open_edges)
	# Clockwise from outside makes the signed volume negative; its size is the unit body's.
	check(signed_volume < -1.5 and signed_volume > -5.0, "carcass body winds clockwise with unit-radius volume (%.3f)" % signed_volume)
	check(min_y > -0.1 and min_y < 0.05, "carcass belly rests on the ground plane (min_y=%.3f)" % min_y)

	var carcasses := Carcasses.new()
	carcasses.setup(func(_x: float, _z: float) -> float: return 2.0)
	root.add_child(carcasses)
	var row := func(x: float, grams: float) -> PackedFloat32Array:
		return PackedFloat32Array([x, 3.0, 4.0, 0.06 * pow(grams * 0.001, 1.0 / 3.0), grams, grams * 0.2])
	var state := {"ids": PackedInt64Array([3, 7]), "born_ticks": PackedInt64Array([0, 540]), "stride": 6, "tick_count": 600,
		"state": row.call(1.0, 1000.0) + row.call(5.0, 8000.0)}
	carcasses.apply_state(state)
	var multimesh := carcasses.instance.multimesh
	# Headless Dummy renderer keeps MultiMesh.buffer intact while get_instance_transform returns identity.
	var scale_y := func(idx: int) -> float: return multimesh.buffer[idx * 16 + 5]
	var origin_y := func(idx: int) -> float: return multimesh.buffer[idx * 16 + 7]
	var custom_r := func(idx: int) -> float: return multimesh.buffer[idx * 16 + 12]
	var custom_g := func(idx: int) -> float: return multimesh.buffer[idx * 16 + 13]
	check(multimesh.visible_instance_count == 2, "one instance per carcass")
	check(is_equal_approx(scale_y.call(0), 0.06) and is_equal_approx(origin_y.call(0), 2.0), "body scaled by radius_m and seated on sampled ground")
	check(custom_r.call(1) > custom_r.call(0) and is_equal_approx(custom_g.call(1), 1.0), "younger body is fresher, untouched body is whole")
	state = state.duplicate()
	state.tick_count = 601
	state.state = row.call(1.0, 125.0) + row.call(5.0, 8000.0)
	carcasses.apply_state(state)
	check(is_equal_approx(scale_y.call(0), 0.06), "a bite does not pop the body size")
	carcasses.advance(0.1)
	var bitten: float = scale_y.call(0)
	check(bitten > 0.03 and bitten < 0.06, "scale eases toward the shrunken radius (%.4f)" % bitten)
	carcasses.advance(5.0)
	check(is_equal_approx(scale_y.call(0), 0.03), "scale settles on the new radius")
	check(is_equal_approx(custom_g.call(0), 0.125), "remaining fraction follows grams eaten")
	state = state.duplicate()
	state.tick_count = 602
	state.ids = PackedInt64Array([7])
	state.born_ticks = PackedInt64Array([540])
	state.state = row.call(5.0, 8000.0)
	carcasses.apply_state(state)
	check(multimesh.visible_instance_count == 1 and carcasses.bodies.size() == 1, "consumed carcass leaves the scene")
	carcasses.free()
	print("[CARCASS_RENDERER] mesh=closed clockwise instances=PASS shrink=PASS removal=PASS")

func _renderer() -> void:
	var flora := FloraDioramaRenderer.new()
	flora.setup()
	root.add_child(flora)
	var rows := PackedFloat32Array()
	var ids := PackedInt64Array()
	var positions := PackedFloat32Array()
	var forms := [v3row(0.4, 0, 60.0, 0.05, 17.0), v3row(8.0, 1, 70.0, 0.1, 2.5), v3row(0.4, 0, 60.0, 0.42, 17.0)]
	for i in 90:
		rows.append_array(forms[i % 3])
		ids.append((1 << 62) | (i + 1))
		positions.append_array(PackedFloat32Array([float(i % 30) * 2.0, 0.0, float(i / 30) * 20.0]))
	var state := {"ids": ids, "positions": positions, "texels": rows, "texel_width": 11, "tick_count": 30, "landscape_cell_size": 1.0}
	check(flora.apply_state(state), "rows activate the renderer")
	var drawn := 0
	var decoded := true
	for key in flora.tiles:
		var multimesh := flora.tiles[key].multimesh
		drawn += multimesh.instance_count
		for i in multimesh.instance_count:
			var custom := multimesh.get_instance_custom_data(i)
			var index := int(custom.r) + 256 * int(custom.g)
			decoded = decoded and index < 90 and custom.b < custom.a
			var origin := multimesh.get_instance_transform(i).origin
			decoded = decoded and absf(origin.x - positions[3 * index]) <= FloraDioramaRenderer.JITTER.x + 1e-4
	check(drawn == 90 + 30, "one instance per settled plant, two per transition plant")
	check(decoded, "instances decode their row and stay inside their half cell")
	check(flora.tiles.has(Vector3i(Form.BROADLEAF, 0, 0)) and flora.tiles.has(Vector3i(Form.GRASS, 1, 1)), "instances tile by form and 32 m cell")
	var before := {}
	for key in flora.tiles:
		before[key] = flora.tiles[key].multimesh.buffer
	var grown := rows.duplicate()
	for i in 90:
		grown[i * 44 + 3] *= 0.5
	var next := state.duplicate()
	next.texels = grown
	next.tick_count = 60
	flora.apply_state(next)
	var kept := true
	for key in flora.tiles:
		kept = kept and flora.tiles[key].multimesh.buffer == before[key]
	check(kept and flora.pages.previous_rows == rows and flora.pages.current_rows == grown, "trait-only commit keeps instances and shifts pages")
	check(flora.pages.blend == 0.0, "blend restarts at a commit")
	flora.set_presentation_tick(75)
	check(is_equal_approx(flora.pages.blend, 0.5), "blend by snapshot time")
	check(not flora.apply_state({"ids": PackedInt64Array(), "texels": PackedFloat32Array(), "positions": PackedFloat32Array()}), "empty rows deactivate")
	var hidden := true
	for key in flora.tiles:
		hidden = hidden and not flora.tiles[key].visible
	check(hidden, "deactivated tiles draw nothing")
	flora.free()
	print("[DIORAMA_RENDERER] instances=PASS tiles=PASS trait-only commit=PASS blend=PASS")

func _shaders() -> void:
	var expected := {
		"res://assets/shaders/diorama_bark.gdshader": "kit_fruit_mid",
		"res://assets/shaders/diorama_foliage.gdshader": "turf_color",
		"res://assets/shaders/diorama_terrain.gdshader": "landscape_compaction_trail",
		"res://assets/shaders/diorama_pond.gdshader": "deep_color",
		"res://assets/shaders/diorama_cloud_sky.gdshader": "star_tex",
		"res://assets/shaders/living_meadow.gdshader": "height_map",
		"res://assets/shaders/creature_coat.gdshader": "instance_traits",
		"res://assets/shaders/creature_plan.gdshader": "neck_root",
		"res://assets/shaders/carcass.gdshader": "canopy_gi_active",
	}
	for path: String in expected:
		var names: Array[String] = []
		for uniform: Dictionary in (load(path) as Shader).get_shader_uniform_list():
			names.append(uniform.name)
		check(expected[path] in names, "%s compiles and exposes %s" % [path, expected[path]])
	for path in ["res://assets/shaders/diorama_bark.gdshader", "res://assets/shaders/diorama_foliage.gdshader"]:
		var names: Array[String] = []
		for uniform: Dictionary in (load(path) as Shader).get_shader_uniform_list():
			names.append(uniform.name)
		check("flora_texels" in names and "kit_far_fade" in names, "%s decodes flora rows and has distance LOD" % path)
	print("[DIORAMA_SHADERS] bark foliage terrain pond sky meadow coat plan carcass=PASS")

## The product world is unconditionally the Diorama look: diorama terrain, pond
## water, ambient dressing and kit plants.
func _world_default_look() -> void:
	var world: Node3D = load("res://scripts/WorldRenderer.gd").new()
	root.add_child(world)
	world.setup()
	check(world.terrain_instance.material_override.shader.resource_path == "res://assets/shaders/diorama_terrain.gdshader",
		"default terrain uses diorama_terrain (got %s)" % world.terrain_instance.material_override.shader.resource_path)
	var water_path: String = world.water_instance.material_override.shader.resource_path
	check(water_path == "res://assets/shaders/diorama_pond.gdshader",
		"default water is diorama_pond (got %s)" % water_path)
	check(world.dressing_renderer.name == "DioramaAmbientDressing", "default dressing is AmbientDressing (got %s)" % world.dressing_renderer.name)
	check(world.plant_renderer.flora is FloraDioramaRenderer, "default plants are Diorama kits")
	check(world.carcass_renderer is Carcasses and world.carcass_renderer.material in world.collect_gi_materials(),
		"world draws carcasses and registers their material for CanopyGI")
	world.free()
	print("[DIORAMA_DEFAULT] terrain=PASS water=pond dressing=PASS plants=PASS")

# ---- Pixels (real renderer only) --------------------------------------------------------------

## Renders one V3 row in its own world and returns the frame.
func _render(row: PackedFloat32Array, eye: Vector3, target: Vector3) -> Image:
	var viewport := SubViewport.new()
	viewport.size = Vector2i(192, 192)
	viewport.own_world_3d = true
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color(0.5, 0.5, 0.5)
	var world := WorldEnvironment.new()
	world.environment = environment
	viewport.add_child(world)
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-50.0, 30.0, 0.0)
	viewport.add_child(light)
	var camera := Camera3D.new()
	camera.fov = 50.0
	viewport.add_child(camera)
	camera.position = eye
	camera.look_at_from_position(eye, target)
	var flora := FloraDioramaRenderer.new()
	flora.setup()
	viewport.add_child(flora)
	root.add_child(viewport)
	flora.apply_state({"ids": PackedInt64Array([1]), "positions": PackedFloat32Array([0.0, 0.0, 0.0]), "texels": row, "texel_width": 11, "tick_count": 0, "landscape_cell_size": 0.0})
	for i in 6:
		await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	viewport.queue_free()
	return image

static func _red_pixels(image: Image) -> int:
	var count := 0
	for y in image.get_height():
		for x in image.get_width():
			var c := image.get_pixel(x, y)
			if c.r > 0.08 and c.r > 2.5 * c.g and c.r > 2.5 * c.b:
				count += 1
	return count

## Mean green / red over lit pixels.
static func _green_ratio(image: Image) -> float:
	var g := 0.0
	var r := 0.0
	for y in image.get_height():
		for x in image.get_width():
			var c := image.get_pixel(x, y)
			if c.r + c.g + c.b > 0.03:
				g += c.g
				r += c.r
	return g / maxf(r, 1e-6)

func _pixels() -> void:
	# Fruit: a bramble with one ripe fruit shows red berries; with ripe_count 0 it shows none,
	# even though the row still carries a fruit radius and colour.
	var bramble := v3row(1.3, 3, 120.0, 0.1, 6.0, 1.1, PackedFloat32Array([0.05, 0.05, 0.05, 0.05, 0, 0, 0]))
	bramble[16] = 0.05; bramble[17] = 1.2; bramble[18] = 1.0; bramble[19] = 0.0; bramble[23] = 0.0
	bramble[15] = 1.0
	var ripe := _red_pixels(await _render(bramble, Vector3(0.0, 1.0, 2.8), Vector3(0.0, 0.8, 0.0)))
	bramble[15] = 0.0
	var unripe := _red_pixels(await _render(bramble, Vector3(0.0, 1.0, 2.8), Vector3(0.0, 0.8, 0.0)))
	check(ripe > 10 and unripe == 0, "fruit drawn only with ripe_count > 0 (red pixels ripe=%d unripe=%d)" % [ripe, unripe])
	# Moss: the same trunk with moss_fraction 0.3 is greener than bare bark.
	var tree := v3row(3.0, 1, 70.0, 0.0, 2.0, 0.8, PackedFloat32Array([0, 0, 0, 0, 0.2, 0, 0]))
	tree[5] = 0.15; tree[6] = 0.045
	var bare := _green_ratio(await _render(tree, Vector3(0.0, 0.45, 1.1), Vector3(0.0, 0.4, 0.0)))
	tree[27] = 0.3
	var mossy := _green_ratio(await _render(tree, Vector3(0.0, 0.45, 1.1), Vector3(0.0, 0.4, 0.0)))
	check(mossy > bare * 1.1, "moss_fraction greens the bark (g/r bare=%.3f mossy=%.3f)" % [bare, mossy])
	print("[DIORAMA_PIXELS] renderer=%s ripe=%d unripe=%d bark g/r=%.3f moss g/r=%.3f" % [RenderingServer.get_current_rendering_method(), ripe, unripe, bare, mossy])
