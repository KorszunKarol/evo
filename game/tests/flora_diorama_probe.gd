extends SceneTree
## Earthy Naturalist Diorama flora contracts, headless:
##   godot --headless --path game -s res://tests/flora_diorama_probe.gd
## Kit vertex contract (diorama_flora_kit.py), trait-only growth-form choice, instance
## placement and rebuild rules, dual-snapshot pages, and that every diorama shader compiles.

const Pages := preload("res://scripts/FloraTraitPages.gd")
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
	_forms()
	_renderer()
	_shaders()
	print("[DIORAMA_RESULT] checks=%d failures=%d" % [checks, failures])
	quit(1 if failures > 0 else 0)

static func row(height: float, stem: float, tip_span: float, crown := 1.0) -> PackedFloat32Array:
	var r := PackedFloat32Array()
	r.resize(24)
	r[0] = height; r[1] = crown; r[3] = 1.0; r[4] = 1.0; r[8] = stem; r[11] = tip_span
	r[16] = 0.08; r[17] = 0.18; r[18] = 0.06
	return r

func _kits() -> void:
	var renderer := FloraDioramaRenderer.new()
	renderer.setup()
	check(renderer.kits.size() == 6, "six botanical kits")
	var summary := []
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
	renderer.free()
	print("[DIORAMA_KITS] surfaces %s contract=PASS" % [" ".join(summary)])

func _forms() -> void:
	var cases := {
		Form.GRASS: row(0.4, 0.0, 0.04),
		Form.FERN: row(0.7, 0.0, 0.9),
		Form.REED: row(1.4, 0.0, 0.14),
		Form.BRAMBLE: row(1.2, 0.012, 0.9),
		Form.BROADLEAF: row(18.0, 0.25, 12.0),
		Form.CONIFER: row(20.0, 0.25, 2.0),
	}
	var exact := true
	for form: int in cases:
		var w := FloraDioramaRenderer.form_weights(cases[form], 0)
		var total := 0.0
		for value in w:
			total += value
		exact = exact and w[form] > 0.99 and absf(total - 1.0) < 1e-5
	check(exact, "each archetypal row is wholly its own form")
	# A woody seedling below HERB_HEIGHT is groundcover; zero wood never becomes a tree.
	check(FloraDioramaRenderer.form_weights(row(0.2, 0.01, 0.05), 0)[Form.GRASS] > 0.99, "woody seedling reads as groundcover")
	check(FloraDioramaRenderer.form_weights(row(25.0, 0.0, 1.0), 0)[Form.REED] > 0.99, "tall herb stays herbaceous")
	var middle := FloraDioramaRenderer.classify(row(2.1, 0.05, 1.2), 1)[0]
	check((middle & 15) != ((middle >> 4) & 15) and (middle >> 8) < 16 and (middle >> 8) >= 8, "transition band draws two forms with a split share")
	check(FloraDioramaRenderer.classify(row(18.0, 0.25, 12.0), 1)[0] >> 8 == 16, "settled form draws once")
	print("[DIORAMA_FORMS] archetypes=PASS seedling=PASS transition=PASS")

func _renderer() -> void:
	var flora := FloraDioramaRenderer.new()
	flora.setup()
	root.add_child(flora)
	var rows := PackedFloat32Array()
	var ids := PackedInt64Array()
	var positions := PackedFloat32Array()
	var forms := [row(0.4, 0.0, 0.04), row(18.0, 0.25, 12.0), row(2.1, 0.05, 1.2)]
	for i in 90:
		rows.append_array(forms[i % 3])
		ids.append((1 << 62) | (i + 1))
		positions.append_array(PackedFloat32Array([float(i % 30) * 2.0, 0.0, float(i / 30) * 20.0]))
	var state := {"ids": ids, "positions": positions, "texels": rows, "tick_count": 30, "landscape_cell_size": 1.0}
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
		grown[i * 24 + 3] *= 0.5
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
		"res://assets/shaders/diorama_bark.gdshader": "kit_trunk_radius",
		"res://assets/shaders/diorama_foliage.gdshader": "kit_leaf_area",
		"res://assets/shaders/diorama_terrain.gdshader": "landscape_compaction_trail",
		"res://assets/shaders/diorama_pond.gdshader": "deep_color",
		"res://assets/shaders/creature_coat.gdshader": "instance_traits",
	}
	for path: String in expected:
		var names: Array[String] = []
		for uniform: Dictionary in (load(path) as Shader).get_shader_uniform_list():
			names.append(uniform.name)
		check(expected[path] in names, "%s compiles and exposes %s" % [path, expected[path]])
	print("[DIORAMA_SHADERS] bark foliage terrain pond coat=PASS")
