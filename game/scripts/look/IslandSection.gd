class_name IslandSection
extends Node3D
## The island's cut: vertical cross-section faces under the terrain edge and the
## sculpted rock keel hanging below them. The faces show the hidden machinery of
## the ecosystem, read from the snapshot only:
##   - soil nitrogen and soil water of the edge columns (get_soil_section)
##   - roots under the real plants standing near the edge (plant render state)
##   - the pond's water column where the terrain edge dips below the water level
## Strata bands, rock and keel shape are AMBIENT geology (no sim meaning).
##
## Data reaches the shader as one perimeter texture (one texel per edge cell, in
## ring order); the cut-face vertices carry their perimeter coordinate in UV.x.

const SECTION_SHADER := preload("res://assets/shaders/look_section.gdshader")
const ROCK_SHADER := preload("res://assets/shaders/look_rock.gdshader")
const KEEL_MESH_SCENE := preload("res://assets/look/geo/island_keel.glb")
const ROOT_TEXTURE := preload("res://assets/look/soil_roots.png")
const MACRO_NOISE := preload("res://assets/look/macro_noise.png")

## Depth of the visible cross-section below the lowest edge point (m). The keel
## starts here. Also the depth the root envelope is normalised to.
const SECTION_DEPTH := 7.0
## Keel height as a fraction of the island span (the glb is unit-footprint).
const KEEL_DEPTH_SCALE := 0.62
## Plants whose crown reaches within this distance of the cut show roots on it (m).
const ROOT_REACH := 3.0
## Root depth model (presentation): rooting depth grows with plant height and crown.
const ROOT_DEPTH_PER_HEIGHT := 1.4
const ROOT_DEPTH_PER_CROWN := 0.9
const ROOT_DEPTH_MAX := 5.5
## Plant data refresh (s of wall time): roots change slowly, keep CPU flat.
const PLANT_REFRESH_S := 1.0

var section_material := ShaderMaterial.new()
var rock_material := ShaderMaterial.new()
var faces := MeshInstance3D.new()
var keel := MeshInstance3D.new()
## Lowest point of the whole island (keel tip), for fog pooling.
var island_bottom := 0.0

var _ring: Array[Vector2i] = []
var _ring_index := {}
var _width := 0
var _height := 0
var _cell := 1.0
var _span := Vector2.ZERO
var _image: Image
var _texture: ImageTexture
var _roots := PackedFloat32Array()
var _soil_tick := -1
var _plant_clock := INF

func build(terrain: Dictionary, water: Dictionary) -> void:
	name = "IslandSection"
	_width = int(terrain.get("width", 0))
	_height = int(terrain.get("height", 0))
	_cell = float(terrain.get("cell_size", 1.0))
	var heights: PackedFloat32Array = terrain.get("heights", PackedFloat32Array())
	if _width < 2 or _height < 2 or heights.size() < _width * _height:
		return
	_span = Vector2(float(_width - 1), float(_height - 1)) * _cell
	var water_level := float(water.get("water_level", -INF))
	_build_ring()
	var low := INF
	for c in _ring:
		low = minf(low, heights[c.y * _width + c.x])
	var cut_bottom := low - SECTION_DEPTH
	_image = Image.create_empty(_ring.size(), 1, false, Image.FORMAT_RGBA8)
	_image.fill(Color(0.5, 0.3, 0.0, 0.0))
	_texture = ImageTexture.create_from_image(_image)
	_roots.resize(_ring.size())
	section_material.shader = SECTION_SHADER
	section_material.set_shader_parameter("section_data", _texture)
	section_material.set_shader_parameter("root_texture", ROOT_TEXTURE)
	section_material.set_shader_parameter("macro_noise", MACRO_NOISE)
	section_material.set_shader_parameter("water_level", water_level)
	section_material.set_shader_parameter("cut_bottom", cut_bottom)
	section_material.set_shader_parameter("root_depth_max", ROOT_DEPTH_MAX)
	section_material.set_shader_parameter("perimeter_cells", float(_ring.size()))
	faces.name = "CutFaces"
	faces.mesh = _build_faces(heights, water_level, cut_bottom)
	faces.material_override = section_material
	add_child(faces)
	_build_keel(cut_bottom)

## Perimeter cells in ring order: +x along z=0, +z along x=max, -x, -z.
func _build_ring() -> void:
	_ring.clear()
	for x in range(_width - 1):
		_ring.append(Vector2i(x, 0))
	for z in range(_height - 1):
		_ring.append(Vector2i(_width - 1, z))
	for x in range(_width - 1, 0, -1):
		_ring.append(Vector2i(x, _height - 1))
	for z in range(_height - 1, 0, -1):
		_ring.append(Vector2i(0, z))
	for i in _ring.size():
		_ring_index[_ring[i]] = i

## One vertical quad strip per side. Top follows the terrain (or the pond surface
## where the edge is under water), bottom is flat. UV.x = perimeter coordinate,
## UV.y = terrain surface height at that column (the shader measures depth from it).
func _build_faces(heights: PackedFloat32Array, water_level: float, cut_bottom: float) -> ArrayMesh:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var uvs := PackedVector2Array()
	var indices := PackedInt32Array()
	var count := _ring.size()
	for i in count + 1:
		var c := _ring[i % count]
		var side := mini(i, count - 1) / (_width - 1)
		var surface := heights[c.y * _width + c.x]
		var top := maxf(surface, water_level)
		var p := Vector3(float(c.x) * _cell, 0.0, float(c.y) * _cell)
		# The last vertex closes the loop at the first corner.
		if i == count:
			p = Vector3.ZERO
		var n: Vector3 = [Vector3.FORWARD, Vector3.RIGHT, Vector3.BACK, Vector3.LEFT][side]
		var u := float(i) / float(count)
		vertices.append(Vector3(p.x, top, p.z)); normals.append(n); uvs.append(Vector2(u, surface))
		vertices.append(Vector3(p.x, cut_bottom, p.z)); normals.append(n); uvs.append(Vector2(u, surface))
	# Corner columns need a hard normal break: duplicate them per side.
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	var split_v := PackedVector3Array()
	var split_n := PackedVector3Array()
	var split_uv := PackedVector2Array()
	for i in count:
		var side := i / (_width - 1)
		var n: Vector3 = [Vector3.FORWARD, Vector3.RIGHT, Vector3.BACK, Vector3.LEFT][side]
		var base := split_v.size()
		for k in 2:
			for j in 2:
				var src := (i + k) * 2 + j
				split_v.append(vertices[src]); split_n.append(n); split_uv.append(uvs[src])
		# The ring winds counter-clockwise seen from above, so this faces outward.
		indices.append_array(PackedInt32Array([base, base + 1, base + 2, base + 2, base + 1, base + 3]))
	arrays[Mesh.ARRAY_VERTEX] = split_v
	arrays[Mesh.ARRAY_NORMAL] = split_n
	arrays[Mesh.ARRAY_TEX_UV] = split_uv
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh

func _build_keel(cut_bottom: float) -> void:
	var root := KEEL_MESH_SCENE.instantiate()
	var source: MeshInstance3D = root.find_children("*", "MeshInstance3D", true, false)[0]
	keel.mesh = source.mesh
	root.free()
	keel.name = "Keel"
	var span := maxf(_span.x, _span.y)
	keel.transform = Transform3D(Basis.from_scale(Vector3(_span.x, span * KEEL_DEPTH_SCALE, _span.y)), Vector3(0.0, cut_bottom, 0.0))
	rock_material.shader = ROCK_SHADER
	rock_material.set_shader_parameter("macro_noise", MACRO_NOISE)
	rock_material.set_shader_parameter("rim_y", cut_bottom)
	keel.material_override = rock_material
	add_child(keel)
	island_bottom = cut_bottom + keel.mesh.get_aabb().position.y * span * KEEL_DEPTH_SCALE

## Soil columns from get_soil_section(); applied only when the sim published a new one.
func apply_soil(soil: Dictionary) -> void:
	if _image == null or soil.is_empty() or int(soil.get("tick", -1)) == _soil_tick:
		return
	_soil_tick = int(soil.get("tick", -1))
	var w := int(soil.get("width", 0))
	var d := int(soil.get("depth", 0))
	var voxel := float(soil.get("voxel_size", 1.0))
	var nitrogen: PackedFloat32Array = soil.get("nitrogen", PackedFloat32Array())
	var water: PackedFloat32Array = soil.get("water", PackedFloat32Array())
	if w < 1 or d < 1 or nitrogen.size() < w * d:
		return
	var max_n := maxf(float(soil.get("max_nitrogen", 1.0)), 0.001)
	var max_w := maxf(float(soil.get("max_water", 1.0)), 0.001)
	for i in _ring.size():
		var c := _ring[i]
		var sx := clampi(int(float(c.x) * _cell / voxel), 0, w - 1)
		var sz := clampi(int(float(c.y) * _cell / voxel), 0, d - 1)
		var k := sz * w + sx
		var px := _image.get_pixel(i, 0)
		px.r = clampf(nitrogen[k] / max_n, 0.0, 1.0)
		px.g = clampf(water[k] / max_w, 0.0, 1.0) if water.size() > k else 0.0
		_image.set_pixel(i, 0, px)
	_texture.update(_image)

## Root envelope under FloraV3 plants near the cut, from positions (stride 3)
## and PlantMorphologyV3 texels (stride 44: height=0, crown=1, root_depth=34).
func apply_flora(flora_state: Dictionary) -> void:
	if _image == null:
		return
	var positions: PackedFloat32Array = flora_state.get("positions", PackedFloat32Array())
	var texels: PackedFloat32Array = flora_state.get("texels", PackedFloat32Array())
	var stride := int(flora_state.get("texel_width", 11)) * 4
	var count: int = mini(positions.size() / 3, texels.size() / maxi(1, stride))
	_roots.fill(0.0)
	var cells := _ring.size()
	for p in count:
		var x := positions[p * 3]
		var z := positions[p * 3 + 2]
		var t := p * stride
		var height := texels[t]
		var crown := texels[t + 1]
		var to_edge := minf(minf(x, _span.x - x), minf(z, _span.y - z))
		if to_edge - crown > ROOT_REACH:
			continue
		var root_depth := texels[t + 34] if stride > 34 else 0.0
		var depth := minf(ROOT_DEPTH_MAX, maxf(root_depth, height * ROOT_DEPTH_PER_HEIGHT + crown * ROOT_DEPTH_PER_CROWN))
		# Roots seen on the face fade with the plant's distance from it.
		depth *= 1.0 - clampf((to_edge - crown * 0.5) / ROOT_REACH, 0.0, 1.0) * 0.6
		var centre := _perimeter_coordinate(x, z, to_edge)
		var reach_cells := int(ceilf((crown + 0.6) / _cell))
		for o in range(-reach_cells, reach_cells + 1):
			var j := posmod(centre + o, cells)
			var falloff := 1.0 - absf(float(o)) / float(reach_cells + 1)
			_roots[j] = maxf(_roots[j], depth * falloff)
	for i in cells:
		var px := _image.get_pixel(i, 0)
		px.b = clampf(_roots[i] / ROOT_DEPTH_MAX, 0.0, 1.0)
		_image.set_pixel(i, 0, px)
	_texture.update(_image)

## Ring index of the nearest edge cell to a point already known to be to_edge away.
func _perimeter_coordinate(x: float, z: float, to_edge: float) -> int:
	var gx := clampi(roundi(x / _cell), 0, _width - 1)
	var gz := clampi(roundi(z / _cell), 0, _height - 1)
	var cell: Vector2i
	if is_equal_approx(to_edge, z):
		cell = Vector2i(mini(gx, _width - 2), 0)
	elif is_equal_approx(to_edge, _span.x - x):
		cell = Vector2i(_width - 1, mini(gz, _height - 2))
	elif is_equal_approx(to_edge, _span.y - z):
		cell = Vector2i(maxi(gx, 1), _height - 1)
	else:
		cell = Vector2i(0, maxi(gz, 1))
	return _ring_index.get(cell, 0)
