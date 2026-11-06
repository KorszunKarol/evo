extends Node
## Deterministic visual-review capture rig.
##
## Loads the product viewer, lets the simulation warm up, then captures three
## standard framings (wide, medium, close follow on one creature) as PNGs plus a
## short frame sequence for a clip. Comparing these images across changes is how
## visual work is judged.
##
## Environment:
##   EVOL_CAPTURE_DIR      output directory (required)
##   EVOL_CAPTURE_WARMUP   sim seconds before the first shot (default 20)
##   EVOL_CAPTURE_CLIP     clip length in seconds, 0 disables (default 6)
##   EVOL_CAPTURE_SOLAR    look-dev only: fixed solar phase 0..1 (0 noon, 0.5 midnight)

const MainScene := preload("res://scenes/Main.tscn")
const CLIP_FPS := 30

enum Phase { WARMUP, HERO, WIDE, MEDIUM, CLOSE, CLIP, DONE }

var out_dir := ""
var warmup_s := 20.0
var clip_s := 6.0

var _main: Node
var _phase := Phase.WARMUP
var _elapsed := 0.0
var _settle := 0
var _clip_frame := 0
var _follow_id := -1

func _ready() -> void:
	out_dir = OS.get_environment("EVOL_CAPTURE_DIR")
	if out_dir.is_empty():
		push_error("EVOL_CAPTURE_DIR is required")
		get_tree().quit(2)
		return
	DirAccess.make_dir_recursive_absolute(out_dir)
	warmup_s = _env_float("EVOL_CAPTURE_WARMUP", warmup_s)
	clip_s = _env_float("EVOL_CAPTURE_CLIP", clip_s)
	_main = MainScene.instantiate()
	add_child(_main)
	var solar := _env_float("EVOL_CAPTURE_SOLAR", -1.0)
	if solar >= 0.0:
		_main.get("look").set("lookdev_solar_override_phase", solar)
	_hide_hud.call_deferred()

func _process(delta: float) -> void:
	_elapsed += delta
	# A script error in Main leaves it without a controller; fail fast instead of spinning.
	if _main.get("sim_controller") == null:
		push_error("[CAPTURE] Main failed to initialise")
		get_tree().quit(3)
		return
	match _phase:
		Phase.WARMUP:
			if _sim_time() >= warmup_s:
				_frame_hero()
				_advance(Phase.HERO)
		Phase.HERO:
			if _settled():
				_capture("00_hero")
				_frame_wide()
				_advance(Phase.WIDE)
		Phase.WIDE:
			if _settled():
				_capture("01_wide")
				_frame_medium()
				_advance(Phase.MEDIUM)
		Phase.MEDIUM:
			if _settled():
				_capture("02_medium")
				_follow_id = _pick_subject()
				_advance(Phase.CLOSE)
		Phase.CLOSE:
			_frame_close()
			if _settled():
				_capture("03_close")
				_advance(Phase.CLIP if clip_s > 0.0 else Phase.DONE)
		Phase.CLIP:
			_frame_close()
			_capture("clip/%04d" % _clip_frame)
			_clip_frame += 1
			if _clip_frame >= int(clip_s * CLIP_FPS):
				_advance(Phase.DONE)
		Phase.DONE:
			print("[CAPTURE] done dir=%s sim_time=%.1fs clip_frames=%d subject=%d" % [out_dir, _sim_time(), _clip_frame, _follow_id])
			get_tree().quit()

## Review captures show the world only; the HUD is judged separately.
func _hide_hud() -> void:
	for child in _main.get_children():
		if child is CanvasLayer:
			child.visible = false

func _advance(next: Phase) -> void:
	_phase = next
	_settle = 0

## Waits a few rendered frames after moving the camera so shadows and LOD settle.
func _settled() -> bool:
	_settle += 1
	return _settle > 4

func _camera() -> Camera3D:
	return _main.get("camera")

func _creatures() -> Node:
	return _main.get("world_renderer").get("creature_renderer")

func _sim_time() -> float:
	return float(_main.get("sim_controller").call("get_sim_time"))

func _world_center() -> Vector3:
	var positions: Array[Vector3] = []
	for track in _creatures().get("tracks").values():
		positions.append(track.pos)
	if positions.is_empty():
		return Vector3(32.0, 0.0, 32.0)
	var sum := Vector3.ZERO
	for p in positions:
		sum += p
	return sum / float(positions.size())

## Whole island from outside and slightly above, showing the cliff skirt and sky.
func _frame_hero() -> void:
	var terrain: Dictionary = _main.get("sim_controller").call("get_static_terrain")
	var span := float(terrain.get("width", 64)) * float(terrain.get("cell_size", 1.0))
	var c := Vector3(span * 0.5, 0.0, span * 0.5)
	_place(c + Vector3(-span * 0.55, span * 0.42, span * 0.95), c + Vector3(0.0, -span * 0.08, 0.0))

func _frame_wide() -> void:
	var c := _world_center()
	_place(c + Vector3(0.0, 38.0, 46.0), c)

func _frame_medium() -> void:
	var c := _world_center()
	_place(c + Vector3(-9.0, 9.0, 14.0), c)

## Picks the dry-land creature nearest the population centre so the close-up shows
## activity rather than a body on the pond floor.
func _pick_subject() -> int:
	var c := _world_center()
	var water: Dictionary = _main.get("sim_controller").call("get_static_water")
	var water_level: float = float(water.get("water_level", -INF))
	var best := -1
	var best_d := INF
	var tracks: Dictionary = _creatures().get("tracks")
	for id in tracks:
		if tracks[id].pos.y < water_level:
			continue
		var d: float = tracks[id].pos.distance_squared_to(c)
		if d < best_d:
			best_d = d
			best = id
	return best

func _frame_close() -> void:
	var tracks: Dictionary = _creatures().get("tracks")
	if not tracks.has(_follow_id):
		_follow_id = _pick_subject()
		if _follow_id < 0:
			return
	var t = tracks[_follow_id]
	# Matches CreatureRenderer: yaw = atan2(heading.z, heading.x).
	var forward := Vector3(cos(t.yaw), 0.0, sin(t.yaw))
	var side := Vector3(-forward.z, 0.0, forward.x)
	# Frame so the body fills roughly a third of the image height regardless of size.
	var size: float = maxf(0.25, maxf(t.dims.x, t.dims.y))
	var distance: float = size * 1.7
	var eye: Vector3 = t.pos - forward * distance * 0.8 + side * distance * 0.6 + Vector3.UP * distance * 0.45
	_place(eye, t.pos + Vector3.UP * t.dims.y * 0.45)

func _place(eye: Vector3, target: Vector3) -> void:
	var cam := _camera()
	cam.set_process(false)
	cam.set_process_unhandled_input(false)
	cam.global_position = eye
	cam.look_at(target, Vector3.UP)

func _capture(name: String) -> void:
	var image := get_viewport().get_texture().get_image()
	var path := out_dir.path_join(name + ".png")
	DirAccess.make_dir_recursive_absolute(path.get_base_dir())
	if image == null or image.save_png(path) != OK:
		push_error("[CAPTURE] failed to save %s" % path)

func _env_float(name: String, fallback: float) -> float:
	var text := OS.get_environment(name)
	return text.to_float() if text.is_valid_float() else fallback
