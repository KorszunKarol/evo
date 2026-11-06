extends "res://tools/lookdev/CaptureTools.gd"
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
var warmup_s := 20.0
var clip_s := 0.0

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
