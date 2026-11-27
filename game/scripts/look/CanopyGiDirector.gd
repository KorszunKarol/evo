class_name CanopyGiDirector
extends RefCounted
## Streams live 7-band FloraV3 two-stream canopy bounce-light GI textures from
## EvolutionSimNode.get_canopy_gi_state(sun_elevation_sin) into diorama terrain,
## bark, foliage, living meadow, and creature coat ShaderMaterials.

var active := false
var world_size := Vector2(160.0, 160.0)
var mid_height_m := 1.95
var ground_down_tex: ImageTexture
var ground_up_tex: ImageTexture
var mid_down_tex: ImageTexture
var herb_cover_tex: ImageTexture

var _last_commit_tick := -1
var _last_sun_bin := -1
var _materials: Array[ShaderMaterial] = []

func register_material(mat: ShaderMaterial) -> void:
	if mat == null or _materials.has(mat):
		return
	_materials.append(mat)
	_apply_to_material(mat)

func register_materials(mats: Array) -> void:
	for m in mats:
		if m is ShaderMaterial:
			register_material(m)

func unregister_material(mat: ShaderMaterial) -> void:
	if mat == null:
		return
	var idx := _materials.find(mat)
	if idx >= 0:
		_materials.remove_at(idx)

func clear_materials() -> void:
	_materials.clear()

func update_from_sim(sim_node: Object, sun_elevation_sin: float) -> bool:
	if sim_node == null or not sim_node.has_method("get_canopy_gi_state"):
		return false
	var state: Dictionary = sim_node.call("get_canopy_gi_state", clampf(sun_elevation_sin, -1.0, 1.0))
	if not bool(state.get("valid", false)):
		if active:
			active = false
			_push_all()
		return false
	var commit_tick := int(state.get("commit_tick", -1))
	var sun_bin := int(state.get("sun_bin", -1))
	if active and commit_tick == _last_commit_tick and sun_bin == _last_sun_bin:
		return false
	var w := int(state.get("width", 0))
	var d := int(state.get("depth", 0))
	if w <= 0 or d <= 0:
		return false
	var cell_m := float(state.get("cell_m", 2.0))
	world_size = Vector2(float(w) * cell_m, float(d) * cell_m)
	mid_height_m = float(state.get("mid_height_m", 1.95))
	ground_down_tex = _upload(ground_down_tex, w, d, Image.FORMAT_RGBAH, state.get("ground_down_rgb", PackedByteArray()))
	ground_up_tex = _upload(ground_up_tex, w, d, Image.FORMAT_RGBAH, state.get("ground_up_rgb", PackedByteArray()))
	mid_down_tex = _upload(mid_down_tex, w, d, Image.FORMAT_RGBAH, state.get("mid_down_rgb", PackedByteArray()))
	var hw := int(state.get("herb_width", 0))
	var hd := int(state.get("herb_depth", 0))
	var herb_bytes: PackedByteArray = state.get("herb_cover", PackedByteArray())
	if hw > 0 and hd > 0 and not herb_bytes.is_empty():
		herb_cover_tex = _upload(herb_cover_tex, hw, hd, Image.FORMAT_RF, herb_bytes)
	_last_commit_tick = commit_tick
	_last_sun_bin = sun_bin
	active = ground_down_tex != null and ground_up_tex != null and mid_down_tex != null
	_push_all()
	return true

static func _upload(existing: ImageTexture, w: int, d: int, fmt: Image.Format, bytes: PackedByteArray) -> ImageTexture:
	if bytes.is_empty():
		return existing
	var img := Image.create_from_data(w, d, false, fmt, bytes)
	if img == null:
		return existing
	if existing == null or existing.get_width() != w or existing.get_height() != d:
		return ImageTexture.create_from_image(img)
	existing.update(img)
	return existing

func _push_all() -> void:
	for mat in _materials:
		if is_instance_valid(mat):
			_apply_to_material(mat)

func _apply_to_material(mat: ShaderMaterial) -> void:
	mat.set_shader_parameter("canopy_gi_active", active)
	if not active:
		return
	mat.set_shader_parameter("canopy_gi_size", world_size)
	mat.set_shader_parameter("canopy_gi_mid_height", mid_height_m)
	mat.set_shader_parameter("canopy_gi_ground_down", ground_down_tex)
	mat.set_shader_parameter("canopy_gi_ground_up", ground_up_tex)
	mat.set_shader_parameter("canopy_gi_mid_down", mid_down_tex)
