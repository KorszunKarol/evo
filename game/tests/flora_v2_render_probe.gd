extends SceneTree
## FloraBiomesV2 / RawOpticsV1 / BiomechanicsV2 render contracts, headless:
##   godot --headless --path game -s res://tests/flora_v2_render_probe.gd [-- --native]
## Synthetic checks: PlantMorphology 6-texel packing, dual-snapshot pages and blend, stable-id
## carry-over, kit topology, legacy <-> V2 switching, landscape upload, creature trait texels.
## --native adds the GDExtension contract with all three switches on and off.

const PlantRendererScript := preload("res://scripts/PlantRenderer.gd")
const CreatureRendererScript := preload("res://scripts/CreatureRenderer.gd")
const WorldRendererScript := preload("res://scripts/WorldRenderer.gd")
const Morphology := preload("res://scripts/CreatureMorphology.gd")
const ROWS := 300

var failures := 0
var checks := 0

func _initialize() -> void:
	call_deferred("run")

func check(ok: bool, message: String) -> void:
	checks += 1
	if not ok:
		failures += 1
		push_error(message)

## Row r, field k has a value unique to both, exactly representable in binary32.
static func synthetic_rows(count: int, salt: float) -> PackedFloat32Array:
	var rows := PackedFloat32Array()
	rows.resize(count * 24)
	for row in count:
		for field in 24:
			rows[row * 24 + field] = float(row) + float(field) / 32.0 + salt
	return rows

## Seat s sits at x = 0.5 (s % 40), z = s / 40: seat order is native (z, then x) order.
## Without explicit seats, row r occupies seat 2 r, leaving odd seats free for newcomers.
static func flora_state(ids: PackedInt64Array, rows: PackedFloat32Array, tick: int, seats := PackedInt32Array()) -> Dictionary:
	var positions := PackedFloat32Array()
	positions.resize(ids.size() * 3)
	for row in ids.size():
		var seat := seats[row] if not seats.is_empty() else 2 * row
		positions[3 * row] = 0.5 * (seat % 40)
		positions[3 * row + 1] = 0.25
		positions[3 * row + 2] = float(seat / 40)
	return {"ids": ids, "positions": positions, "texels": rows, "texel_width": 6, "tick_count": tick,
		"landscape_width": 0, "landscape_depth": 0, "landscape_cell_size": 1.0}

static func id_range(first: int, count: int) -> PackedInt64Array:
	var ids := PackedInt64Array()
	for i in count:
		ids.append((1 << 62) | (first + i))
	return ids

## The dummy headless renderer keeps a texture's creation image and ignores update(), so pages
## are read from the uploaded Image (FloraV2Renderer.trait_page) and the committed row arrays.
func page_row(image: Image, row: int) -> PackedFloat32Array:
	var out := PackedFloat32Array()
	for k in 6:
		var texel := image.get_pixel((row % 256) * 6 + k, row / 256)
		out.append_array(PackedFloat32Array([texel.r, texel.g, texel.b, texel.a]))
	return out

func run() -> void:
	_packing_and_snapshots()
	_kits()
	_switching()
	_landscape()
	_creature_traits()
	_shaders()
	if "--native" in OS.get_cmdline_user_args():
		await _native()
	print("[FLORA_V2_RESULT] checks=%d failures=%d" % [checks, failures])
	quit(1 if failures > 0 else 0)

func _packing_and_snapshots() -> void:
	var flora := FloraV2Renderer.new()
	flora.setup()
	root.add_child(flora)
	var ids := id_range(1, ROWS)
	var first := synthetic_rows(ROWS, 0.0)
	check(flora.apply_state(flora_state(ids, first, 100)), "V2 rows activate the renderer")
	check(flora.curr_texture.get_image().get_format() == Image.FORMAT_RGBAF, "RGBA32F trait page")
	check(flora.curr_texture.get_size() == Vector2(1536, 2), "300 rows -> 512 capacity -> 1536 x 2 texels")
	var exact := true
	var page := FloraV2Renderer.trait_page(first, 512)
	for row in [0, 1, 255, 256, 299]:
		exact = exact and page_row(page, row) == first.slice(row * 24, row * 24 + 24)
		exact = exact and page_row(flora.curr_texture.get_image(), row) == first.slice(row * 24, row * 24 + 24)
	check(exact, "24 floats per row land bit-exact in six texels of line row / 256")
	check(flora.previous_rows == first and flora.current_rows == first, "both pages start from the spawn rows")
	var positions: PackedFloat32Array = flora_state(ids, first, 0).positions
	var seat_image := FloraV2Renderer.seat_page(positions, 512)
	check(seat_image.get_format() == Image.FORMAT_RGBF and seat_image.get_size() == Vector2i(256, 2), "RGB32F seat page")
	var seat := seat_image.get_pixel(299 % 256, 299 / 256)
	check(Vector3(seat.r, seat.g, seat.b) == Vector3(positions[897], positions[898], positions[899]), "seat page holds row positions")
	# 300 rows on seats 0 .. 598 span z 0 .. 14: one 16 m band.
	check(FloraV2Renderer.band_ranges(positions) == PackedInt32Array([0, 300]), "one band for 15 m of z")
	var long := PackedFloat32Array()
	for z in [0.5, 3.0, 15.9, 16.0, 16.5, 40.0, 47.9, 70.0]:
		long.append_array(PackedFloat32Array([1.0, 0.0, z]))
	check(FloraV2Renderer.band_ranges(long) == PackedInt32Array([0, 3, 5, 7, 7, 8]), "band k starts at the first row with z >= 16 k (band 3 empty)")
	var identity := FloraV2Renderer.identity_buffer(100)
	check(identity.size() == 1200 and identity.slice(1188) == PackedFloat32Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0]), "identity instance rows")
	var drawn := 0
	for band in flora.bands:
		drawn += band.count
		for layer in band.layers:
			check(layer.multimesh.visible_instance_count == band.count and layer.get_instance_shader_parameter("row_offset") == band.start, "%s draws its row range" % layer.name)
	check(drawn == ROWS, "bands draw every row once")
	check(flora.blend == 0.0 or flora.blend == 1.0, "first commit shows its own rows")

	var second := synthetic_rows(ROWS, 1000.0)
	flora.apply_state(flora_state(ids, second, 130))
	check(flora.previous_rows == first, "previous page holds the last commit")
	check(flora.current_rows == second, "current page holds the new commit")
	check(flora.blend == 0.0, "blend restarts at a commit")
	flora.set_presentation_tick(145)
	check(is_equal_approx(flora.blend, 0.5), "blend by snapshot time over the commit interval")
	flora.set_presentation_tick(400)
	check(flora.blend == 1.0, "blend saturates")
	var texture := flora.curr_texture
	var previous := flora.previous_rows
	check(flora.apply_state(flora_state(ids, second, 160)), "stationary state stays active")
	check(flora.curr_texture == texture and flora.previous_rows == previous and flora.blend == 1.0, "stationary flora uploads nothing and re-reads identical bits")

	# Membership: row 10 dies, a seedling takes the empty seat before row 150, and a new plant
	# replaces row 200 on its seat; survivors keep their seat order.
	var newborn := (1 << 62) | 9999
	var replacement := (1 << 62) | 8888
	var changed := PackedInt64Array()
	var seats := PackedInt32Array()
	var third := PackedFloat32Array()
	var third_values := synthetic_rows(ROWS + 1, 2000.0)
	for row in ROWS:
		if row == 10:
			continue
		if row == 150:
			changed.append(newborn)
			seats.append(2 * row - 1)
		changed.append(replacement if row == 200 else ids[row])
		seats.append(2 * row)
	for row in changed.size():
		third.append_array(third_values.slice(row * 24, row * 24 + 24))
	flora.apply_state(flora_state(changed, third, 190, seats))
	var carried := true
	for row in changed.size():
		var carried_row := flora.previous_rows.slice(row * 24, row * 24 + 24)
		if changed[row] == newborn or changed[row] == replacement:
			carried = carried and carried_row == third.slice(row * 24, row * 24 + 24)
		else:
			var old := ids.find(changed[row])
			carried = carried and carried_row == second.slice(old * 24, old * 24 + 24)
	carried = carried and flora.current_rows == third and flora.previous_rows.size() == third.size()
	check(carried, "survivors carry their previous row; newborn and seat replacement start from their own")
	check(flora.bands[0].layers[1].multimesh.visible_instance_count == changed.size(), "instances follow membership")
	check(not flora.apply_state(flora_state(PackedInt64Array(), PackedFloat32Array(), 220)), "empty rows deactivate")
	check(flora.bands[0].layers[2].multimesh.visible_instance_count == 0, "deactivated layers draw nothing")
	flora.free()
	print("[FLORA_V2_PACKING] rows=%d texels/row=6 exact=PASS dual-snapshot=PASS blend=PASS carry=PASS" % ROWS)

func _kits() -> void:
	var stem := FloraV2Renderer.stem_kit()
	var stem_arrays := stem.surface_get_arrays(0)
	check(stem_arrays[Mesh.ARRAY_VERTEX].size() == 3 * 5 * 7, "stem kit: 3 tubes x 5 rings x 7 ring vertices")
	check(stem_arrays[Mesh.ARRAY_INDEX].size() == 3 * 4 * 6 * 6, "stem kit triangles")
	var foliage := FloraV2Renderer.foliage_kit()
	check(foliage.surface_get_format(0) & Mesh.ARRAY_FORMAT_CUSTOM0 != 0, "foliage kit carries card tangents in CUSTOM0")
	var strata := [0, 0, 0]
	for value: Vector2 in foliage.surface_get_arrays(0)[Mesh.ARRAY_TEX_UV2]:
		strata[int(value.x)] += 1
	check(strata == [16 * 4, 12 * 4, 12 * 4], "foliage kit strata: 16 low, 12 per tip")
	var organs := FloraV2Renderer.organ_kit().surface_get_arrays(0)
	check(organs[Mesh.ARRAY_VERTEX].size() == 12 * 20 + 18 * 5, "organ kit: 12 fruit spheres + 18 thorns")
	# Front faces wind clockwise seen from outside (Godot convention).
	var vertices: PackedVector3Array = stem_arrays[Mesh.ARRAY_VERTEX]
	var normals: PackedVector3Array = stem_arrays[Mesh.ARRAY_NORMAL]
	var indices: PackedInt32Array = stem_arrays[Mesh.ARRAY_INDEX]
	var outward_ok := true
	for t in range(0, indices.size(), 3):
		var a := vertices[indices[t]]
		var face := (vertices[indices[t + 1]] - a).cross(vertices[indices[t + 2]] - a)
		outward_ok = outward_ok and face.dot(normals[indices[t]]) < 0.0
	check(outward_ok, "stem kit winding faces outward")
	print("[FLORA_V2_KITS] stem=%d foliage=%d organ=%d vertices" % [vertices.size(), foliage.surface_get_arrays(0)[Mesh.ARRAY_VERTEX].size(), organs[Mesh.ARRAY_VERTEX].size()])

func _switching() -> void:
	var plants := PlantRendererScript.new()
	plants.setup()
	root.add_child(plants)
	var legacy := PackedFloat32Array()
	legacy.resize(2 * 16)
	for i in 2:
		legacy[i * 16] = 1.0; legacy[i * 16 + 5] = 1.0; legacy[i * 16 + 10] = 1.0
		legacy[i * 16 + 12] = 3.0
	var legacy_state := {"ids": PackedInt64Array([1, 2]), "buffer": legacy, "snapshot_seq": 1, "tick_count": 10}
	plants.apply_state(legacy_state)
	var group: int = plants.keys.find(Vector2i(3, 0))
	check(plants.batches[group].count == 2 and plants.batches[group].instance.visible, "legacy species batches draw without V2")
	plants.apply_flora_state(flora_state(id_range(1, 5), synthetic_rows(5, 0.0), 10))
	var hidden := true
	for batch in plants.batches:
		hidden = hidden and not batch.instance.visible
	check(hidden and plants.flora_v2.is_active(), "V2 flora hides every species batch")
	legacy_state.snapshot_seq = 2
	legacy_state.ids = PackedInt64Array([1])
	plants.apply_state(legacy_state)
	check(plants.batches[group].count == 2, "species batches are not rebuilt while V2 is active")
	plants.apply_flora_state(flora_state(PackedInt64Array(), PackedFloat32Array(), 20))
	check(plants.batches[group].instance.visible and not plants.flora_v2.is_active(), "empty V2 flora restores the species batches")
	plants.apply_state(legacy_state)
	check(plants.batches[group].count == 1, "species batches rebuild from the next snapshot")
	plants.free()
	print("[FLORA_V2_SWITCH] legacy->V2 hide=PASS V2->legacy restore=PASS")

func _landscape() -> void:
	var world := WorldRendererScript.new()
	world._create_materials()
	var width := 4
	var depth := 3
	var state := {"landscape_width": width, "landscape_depth": depth, "landscape_cell_size": 1.25}
	for field in WorldRendererScript.LANDSCAPE_SCALARS:
		var values := PackedFloat32Array()
		for i in width * depth:
			values.append(float(i) / 16.0)
		state[field] = values
	var rgb := PackedFloat32Array()
	for i in width * depth * 3:
		rgb.append(0.25)
	state["soil_linear_rgb"] = rgb
	world.apply_landscape(state)
	var material: ShaderMaterial = world._terrain_material
	check(material.get_shader_parameter("landscape_active") == true, "landscape activates the terrain blend")
	check(material.get_shader_parameter("landscape_size") == Vector2(5.0, 3.75), "landscape spans width x depth cells")
	var humus: ImageTexture = material.get_shader_parameter("landscape_humus")
	check(humus != null and humus.get_size() == Vector2(width, depth), "humus field texture")
	check(humus.get_image().get_format() == Image.FORMAT_RH, "scalar fields upload as half floats")
	# Row-major x then z: cell (x=3, z=2) is index 11.
	check(is_equal_approx(humus.get_image().get_pixel(3, 2).r, 11.0 / 16.0), "field layout x-major per z row")
	var soil: ImageTexture = material.get_shader_parameter("landscape_soil_linear_rgb")
	check(soil != null and soil.get_image().get_format() == Image.FORMAT_RGBH, "soil colour uploads as RGB half")
	world.apply_landscape(state)
	check(material.get_shader_parameter("landscape_humus") == humus, "unchanged fields keep their texture")
	world.apply_landscape({"landscape_width": 0, "landscape_depth": 0})
	check(material.get_shader_parameter("landscape_active") == false, "flora V2 off restores the legacy ground")
	world.free()
	print("[FLORA_V2_LANDSCAPE] fields=5 layout=PASS on/off=PASS")

func _creature_traits() -> void:
	var renderer := CreatureRendererScript.new()
	renderer.setup()
	root.add_child(renderer)
	var row := PackedFloat32Array()
	row.resize(33)
	row[12] = 0.6; row[13] = 0.6; row[14] = 0.6
	row[16] = 0.5; row[17] = 0.5; row[18] = 0.5
	row[23] = 0.004; row[24] = 0.031; row[25] = 0.052; row[26] = 0.018
	var p := 0.375
	var g := 0.625
	row[29] = 0.12 + 0.64 * p; row[30] = 0.10 + 0.68 * g; row[31] = 0.12 + 0.64 * (1.0 - p); row[32] = 0.8
	var optics := Morphology.optics_for(row, 0, 33)
	check(absf(optics.x - p) < 1e-6 and absf(optics.y - g) < 1e-6 and optics.z == row[32] and optics.w == 1.0, "RawOpticsV1 genes decode from the stripe-mean coat")
	check(Morphology.optics_for(row, 0, 29) == Vector4.ZERO, "stride-29 rows carry no optics")
	check(Morphology.body_v2_for(row, 0, 22) == Vector4.ZERO, "pre-V2 rows carry no body geometry")
	renderer.apply_motion_state({"snapshot_seq": 1, "sim_time": 0.0, "stride": 33, "ids": PackedInt64Array([7]), "state": row})
	var bucket = renderer.buckets[Morphology.visual_for(row).archetype]
	var texels: PackedFloat32Array = bucket.traits.slice(0, 8)
	check(texels == PackedFloat32Array([row[23], row[24], row[25], row[26], optics.x, optics.y, optics.z, 1.0]), "instance trait texels hold V2 metres and optics genes")
	var texture: ImageTexture = bucket.material.get_shader_parameter("instance_traits")
	check(texture != null and texture.get_image().get_format() == Image.FORMAT_RGBAF, "instance trait texture is RGBA32F")
	var legacy := row.slice(0, 22)
	renderer.apply_motion_state({"snapshot_seq": 2, "sim_time": 0.1, "stride": 22, "ids": PackedInt64Array([7]), "state": legacy})
	check(bucket.traits.slice(0, 8) == PackedFloat32Array([0, 0, 0, 0, 0, 0, 0, 0]), "legacy rows clear the trait texels")
	renderer.free()
	print("[CREATURE_TRAITS] optics decode=PASS V2 texels=PASS legacy=PASS")

func _shaders() -> void:
	var expected := {
		"res://assets/shaders/flora_v2_stem.gdshader": "flora_curr",
		"res://assets/shaders/flora_v2_foliage.gdshader": "flora_blend",
		"res://assets/shaders/flora_v2_fruit_thorn.gdshader": "flora_prev",
		"res://assets/shaders/creature_coat.gdshader": "instance_traits",
		"res://assets/shaders/look_terrain.gdshader": "landscape_compaction_trail"
	}
	for path: String in expected:
		var names: Array[String] = []
		for uniform: Dictionary in (load(path) as Shader).get_shader_uniform_list():
			names.append(uniform.name)
		check(expected[path] in names, "%s compiles and exposes %s" % [path, expected[path]])
	print("[SHADERS] flora_v2 x3 + creature_coat + look_terrain uniforms=PASS")

func _native() -> void:
	var native_ticks := 31
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--native-ticks="):
			native_ticks = int(arg.get_slice("=", 1))
	var counts := {}
	for mode in ["on", "off"]:
		var sim := EvolutionSimNode.new()
		root.add_child(sim)
		sim.set_scenario_name("product_viewer")
		sim.set_telemetry_profile("off")
		var value := "1" if mode == "on" else "0"
		sim.set_scenario_overrides(PackedStringArray(["EVOL_FLORA_V2=" + value, "EVOL_RAW_OPTICS=" + value, "EVOL_BIOMECHANICS_V2=" + value]))
		sim.reset_sim(1, true)
		for tick in native_ticks:
			sim.tick_once()
		var flora: Dictionary = sim.get_flora_trait_state(1 << 17)
		var motion: Dictionary = sim.get_creature_motion_state(12000)
		var rows: PackedFloat32Array = motion.state
		var stride := int(motion.stride)
		check(stride == 33, "creature motion stride 33 (%s)" % mode)
		var with_optics := 0
		var with_body := 0
		var genes_in_range := true
		for offset in range(0, rows.size(), stride):
			var genes := Morphology.optics_for(rows, offset, stride)
			if genes.w > 0.0:
				with_optics += 1
				genes_in_range = genes_in_range and genes.x >= -1e-5 and genes.x <= 1.00001 and genes.y >= -1e-5 and genes.y <= 1.00001
			if Morphology.body_v2_for(rows, offset, stride).y > 0.0:
				with_body += 1
		var plants: int = flora.ids.size()
		var renderer := FloraV2Renderer.new()
		renderer.setup()
		root.add_child(renderer)
		var start := Time.get_ticks_usec()
		var active := renderer.apply_state(flora)
		var first_ms := (Time.get_ticks_usec() - start) / 1000.0
		if mode == "on":
			check(plants > 0 and active, "V2 plants reach the renderer")
			var seat_order := true
			var positions: PackedFloat32Array = flora.positions
			for row in range(1, plants):
				var z := positions[3 * row + 2]
				var previous_z := positions[3 * row - 1]
				seat_order = seat_order and (z > previous_z or (z == previous_z and positions[3 * row] > positions[3 * row - 3]))
			check(seat_order, "native rows arrive in strict (z, x) seat order (band and carry contract)")
			var drawn := 0
			for band in renderer.bands:
				drawn += band.count
			check(drawn == plants, "bands cover every native row")
			# Timing: a commit with unchanged membership, and one where every 50th plant is replaced.
			var texels: PackedFloat32Array = flora.texels.duplicate()
			texels[0] += 0.001
			var moved := flora.duplicate()
			moved.texels = texels
			moved.tick_count = int(flora.tick_count) + 30
			start = Time.get_ticks_usec()
			renderer.apply_state(moved)
			var commit_ms := (Time.get_ticks_usec() - start) / 1000.0
			var reborn := moved.duplicate()
			var ids: PackedInt64Array = flora.ids.duplicate()
			for row in range(0, plants, 50):
				ids[row] = ids[row] ^ (1 << 40)
			reborn.ids = ids
			reborn.tick_count = int(moved.tick_count) + 30
			start = Time.get_ticks_usec()
			renderer.apply_state(reborn)
			var turnover_ms := (Time.get_ticks_usec() - start) / 1000.0
			print("[NATIVE_TIMING] rows=%d bands=%d first=%.2f ms commit=%.2f ms turnover(2%%)=%.2f ms" % [plants, renderer.bands.size(), first_ms, commit_ms, turnover_ms])
			check(flora.texels.size() == 24 * plants, "24 floats per native row")
			check(flora.humus.size() == flora.landscape_width * flora.landscape_depth and flora.soil_linear_rgb.size() == 3 * flora.humus.size(), "native landscape field sizes")
			check(with_optics == rows.size() / stride and genes_in_range, "every creature carries decodable optics")
			check(with_body == rows.size() / stride, "every creature carries BiomechanicsV2 geometry")
		else:
			check(plants == 0 and not active and int(flora.landscape_width) == 0, "flora V2 off yields no rows or fields")
			check(with_optics == 0 and with_body == 0, "optics and V2 bodies off yield legacy rows")
		counts[mode] = [plants, rows.size() / stride, with_optics, with_body, int(flora.landscape_width), int(flora.landscape_depth)]
		renderer.free()
		sim.queue_free()
		await process_frame
	print("[NATIVE] [plants, creatures, optics, v2 bodies, landscape w, d] on=%s off=%s" % [counts.on, counts.off])
