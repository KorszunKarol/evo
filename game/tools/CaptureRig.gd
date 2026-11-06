extends Node
## Deterministic visual-review capture rig (LookBench).
##
## Loads the product viewer, warms the real simulation, then pauses it and renders
## the capture matrix: every requested solar phase x framing, each with a beauty
## pass and a creature mask pass (creatures flat white, everything else black)
## for the readability metric. A short clip can follow. tools/look/bench.py drives
## this and composes the contact sheet; frames are judged there.
##
## Environment:
##   EVOL_CAPTURE_DIR      output directory (required)
##   EVOL_CAPTURE_WARMUP   sim seconds before the first shot (default 20)
##   EVOL_CAPTURE_PHASES   comma list of PHASES names; empty = live sim clock only
##   EVOL_CAPTURE_SHOTS    comma list of SHOTS (default all)
##   EVOL_CAPTURE_MASK     1 renders mask passes (default 1 when phases are given)
##   EVOL_CAPTURE_CLIP     clip length in seconds after the stills, 0 disables (default 0)
##   EVOL_CAPTURE_PERF     frames of GPU timing per shot (default 12)
##
## The phase override is a LOOK-DEV TOOL: it replaces the snapshot's solar phase in
## LookDirector only, never the simulation's clock.

const MainScene := preload("res://scenes/Main.tscn")
const CLIP_FPS := 30
## Solar phases as fractions of the sim day; 0 is noon. Picked against
## LookDirector.sun_direction(): golden ~ sun height 0.14, sunset just above the
## horizon, dusk just below it.
const PHASES := {"noon": 0.05, "golden": 0.22, "sunset": 0.245, "dusk": 0.27, "night": 0.45}
const SHOTS := ["hero", "wide", "medium", "close"]
## Frames after a camera or phase change before capturing: shadows, sky radiance
## and temporal effects need to converge.
const SETTLE_FRAMES := 8
const MASK_SETTLE_FRAMES := 2

var out_dir := ""
var warmup_s := 20.0
var clip_s := 0.0
var perf_frames := 12

var _main: Node
var _follow_id := -1
var _timings := {}

func _ready() -> void:
	out_dir = OS.get_environment("EVOL_CAPTURE_DIR")
	if out_dir.is_empty():
		push_error("EVOL_CAPTURE_DIR is required")
		get_tree().quit(2)
		return
	DirAccess.make_dir_recursive_absolute(out_dir)
	warmup_s = _env_float("EVOL_CAPTURE_WARMUP", warmup_s)
	clip_s = _env_float("EVOL_CAPTURE_CLIP", clip_s)
	perf_frames = int(_env_float("EVOL_CAPTURE_PERF", perf_frames))
	_main = MainScene.instantiate()
	add_child(_main)
	_hide_hud.call_deferred()
	RenderingServer.viewport_set_measure_render_time(get_viewport().get_viewport_rid(), true)
	_run.call_deferred()

func _run() -> void:
	var phases := _env_list("EVOL_CAPTURE_PHASES", [])
	var shots := _env_list("EVOL_CAPTURE_SHOTS", SHOTS)
	var mask := _env_float("EVOL_CAPTURE_MASK", 1.0 if not phases.is_empty() else 0.0) > 0.5
	await _frames(2)
	while _sim_time() < warmup_s:
		if _main.get("sim_controller") == null:
			push_error("[CAPTURE] Main failed to initialise")
			get_tree().quit(3)
			return
		await get_tree().process_frame
	# Freeze the world: every phase and framing shows the same simulation state.
	_main.get("sim_controller").set("paused", true)
	await _frames(3)
	_follow_id = _pick_subject()
	var look: Node = _main.get("look")
	if phases.is_empty():
		phases = ["live"]
	for phase in phases:
		if PHASES.has(phase):
			look.set("lookdev_solar_override_phase", PHASES[phase])
		var prefix: String = "" if phase == "live" else phase + "/"
		for shot in shots:
			_frame(shot)
			await _frames(SETTLE_FRAMES)
			_timings["%s%s" % [prefix, shot]] = await _measure()
			_capture(prefix + shot)
			if mask:
				look.call("set_mask_pass", true)
				await _frames(MASK_SETTLE_FRAMES)
				_capture(prefix + "mask/" + shot)
				look.call("set_mask_pass", false)
	_write_timings()
	if clip_s > 0.0:
		_main.get("sim_controller").set("paused", false)
		for i in int(clip_s * CLIP_FPS):
			_frame("close")
			await get_tree().process_frame
			_capture("clip/%04d" % i)
	print("[CAPTURE] done dir=%s sim_time=%.1fs subject=%d" % [out_dir, _sim_time(), _follow_id])
	get_tree().quit()

## Review captures show the world only; the HUD is judged separately.
func _hide_hud() -> void:
	for child in _main.get_children():
		if child is CanvasLayer:
			child.visible = false

func _frames(count: int) -> void:
	for i in count:
		await get_tree().process_frame

## GPU and CPU render time of the main viewport over perf_frames frames (ms).
func _measure() -> Dictionary:
	var rid := get_viewport().get_viewport_rid()
	var gpu: Array[float] = []
	var cpu: Array[float] = []
	for i in perf_frames:
		await get_tree().process_frame
		gpu.append(RenderingServer.viewport_get_measured_render_time_gpu(rid))
		cpu.append(RenderingServer.viewport_get_measured_render_time_cpu(rid))
	gpu.sort()
	cpu.sort()
	if gpu.is_empty():
		return {}
	return {"gpu_p50": gpu[gpu.size() / 2], "gpu_max": gpu[-1], "cpu_p50": cpu[cpu.size() / 2]}

func _write_timings() -> void:
	var file := FileAccess.open(out_dir.path_join("timings.json"), FileAccess.WRITE)
	if file != null:
		file.store_string(JSON.stringify({"renderer": RenderingServer.get_current_rendering_method(),
			"adapter": RenderingServer.get_video_adapter_name(),
			"size": get_viewport().get_visible_rect().size, "shots": _timings}, "  "))

func _camera() -> Camera3D:
	return _main.get("camera")

func _creatures() -> Node:
	return _main.get("world_renderer").get("creature_renderer")

func _sim_time() -> float:
	var controller: Node = _main.get("sim_controller")
	return float(controller.call("get_sim_time")) if controller != null else 0.0

func _world_center() -> Vector3:
	var tracks: Dictionary = _creatures().get("tracks")
	if tracks.is_empty():
		return Vector3(32.0, 0.0, 32.0)
	var sum := Vector3.ZERO
	for id in tracks:
		sum += tracks[id].pos
	return sum / float(tracks.size())

func _island() -> Dictionary:
	var terrain: Dictionary = _main.get("sim_controller").call("get_static_terrain")
	var span := float(terrain.get("width", 64)) * float(terrain.get("cell_size", 1.0))
	return {"span": span, "center": Vector3(span * 0.5, 0.0, span * 0.5)}

func _frame(shot: String) -> void:
	match shot:
		"hero":
			# Whole island from outside and slightly above: cliff, keel and sky.
			var isle := _island()
			var span: float = isle.span
			var c: Vector3 = isle.center
			_place(c + Vector3(-span * 0.55, span * 0.42, span * 0.95), c + Vector3(0.0, -span * 0.08, 0.0))
		"wide":
			var c := _world_center()
			_place(c + Vector3(0.0, 38.0, 46.0), c)
		"medium":
			var c := _world_center()
			_place(c + Vector3(-9.0, 9.0, 14.0), c)
		"close":
			_frame_close()

## Picks the dry-land creature nearest the population centre that stands clear of
## tall plants, so the close-up shows a body rather than a camera inside a reed bed.
func _pick_subject() -> int:
	var c := _world_center()
	var water: Dictionary = _main.get("sim_controller").call("get_static_water")
	var water_level: float = float(water.get("water_level", -INF))
	var tall := _tall_plant_points()
	var best := -1
	var best_score := INF
	var tracks: Dictionary = _creatures().get("tracks")
	for id in tracks:
		var p: Vector3 = tracks[id].pos
		if p.y < water_level:
			continue
		var clutter := 0
		for q in tall:
			if Vector2(p.x - q.x, p.z - q.y).length() < 2.5:
				clutter += 1
		var score: float = p.distance_to(c) + 6.0 * clutter
		if score < best_score:
			best_score = score
			best = id
	return best

## Plant root positions (x, z) of plants taller than 0.6 m, from the live instance buffers.
func _tall_plant_points() -> PackedVector2Array:
	var points := PackedVector2Array()
	for batch in _main.get("world_renderer").get("plant_renderer").get("batches"):
		for i in batch.count:
			var b: int = i * 16
			if Vector3(batch.buffer[b + 1], batch.buffer[b + 5], batch.buffer[b + 9]).length() > 0.6:
				points.append(Vector2(batch.buffer[b + 3], batch.buffer[b + 11]))
	return points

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

func _env_list(name: String, fallback: Array) -> Array:
	var text := OS.get_environment(name).strip_edges()
	if text.is_empty():
		return fallback.duplicate()
	var out := []
	for item in text.split(",", false):
		out.append(item.strip_edges())
	return out
