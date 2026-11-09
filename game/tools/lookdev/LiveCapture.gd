extends "res://tools/lookdev/CaptureTools.gd"
## LOOK-DEV TOOL ONLY (EVOL_VIEWER_CAPTURE=plan.json): records the real viewer the
## way a player sees it, for tools/look/live_capture.py. Product code never adds it.
##
## Unlike LookBench (frozen early worlds, fixed shots), this runs the live sim to
## the requested ticks and frames the player's own orbit camera at several
## distances. Plan keys:
##   out            directory for frames and manifest.json
##   ticks          sim ticks to reach before each capture round (sim runs freely)
##   phases         CaptureTools.PHASES names
##   views          [{name, distance, pitch, yaw_offset, target_offset: [x, z]}];
##                  pitch null keeps the default orbit pitch
##   burst          frames saved per view with nothing moving (sim paused, still
##                  camera): any frame-to-frame change is renderer flicker
##   settle_frames  frames after a camera or phase change before capturing
##   perf_seconds   frame-time recording at the default view, sim running, at the end

var _plan := {}
var _manifest := {"captures": [], "perf": {}}

func run(main_node: Node, plan_path: String) -> void:
	_main = main_node
	var text := FileAccess.get_file_as_string(plan_path)
	var parsed: Variant = JSON.parse_string(text)
	if typeof(parsed) != TYPE_DICTIONARY:
		push_error("LiveCapture: cannot read plan %s" % plan_path)
		get_tree().quit(2)
		return
	_plan = parsed
	out_dir = String(_plan.get("out", "user://live_capture"))
	DirAccess.make_dir_recursive_absolute(out_dir)
	_hide_hud()
	var controller: Node = _main.get("sim_controller")
	var look: Node = _main.get("look")
	var camera := _camera()
	# The window sits on the owner's desktop: a stray scroll, drag or key moved the
	# camera mid-burst and read as 82 % flicker. Captures ignore player input.
	camera.set_process(false)
	camera.set_process_unhandled_input(false)
	_main.set_process_unhandled_input(false)
	await _frames(10)
	# The viewer frames its first shot once creatures exist (WorldRenderer.focused);
	# capturing before that moved the camera mid-burst and read as 98 % flicker.
	var waited := 0.0
	while not bool(_main.get("world_renderer").get("focused")) and waited < 60.0:
		await get_tree().process_frame
		waited += get_process_delta_time()
	for tick in _plan.get("ticks", [600]):
		controller.set("paused", false)
		await _until_tick(int(tick))
		controller.set("paused", true)
		var reached := _tick()
		for phase in _plan.get("phases", ["noon"]):
			look.set("lookdev_solar_override_phase", PHASES[phase])
			for view in _plan.get("views", []):
				_aim(camera, view)
				await _frames(int(_plan.get("settle_frames", 45)))
				var stem := "t%d_%s_%s" % [int(tick), phase, view.get("name", "view")]
				var frames: Array[String] = []
				for i in int(_plan.get("burst", 4)):
					await RenderingServer.frame_post_draw
					var path := out_dir.path_join("%s_%02d.png" % [stem, i])
					get_viewport().get_texture().get_image().save_png(path)
					frames.append(path)
				_manifest["captures"].append({"tick": int(tick), "reached_tick": reached, "phase": phase,
					"view": view.get("name", "view"), "frames": frames})
	look.set("lookdev_solar_override_phase", -1.0)
	camera.call("reset_frame")
	controller.set("paused", false)
	_manifest["perf"] = await _record_perf(float(_plan.get("perf_seconds", 20.0)))
	var toggles: Array = _plan.get("perf_toggles", [])
	if not toggles.is_empty():
		_manifest["toggles"] = await _measure_toggles(toggles)
	_manifest["renderer"] = RenderingServer.get_current_rendering_method()
	_manifest["adapter"] = RenderingServer.get_video_adapter_name()
	_manifest["size"] = [get_viewport().get_visible_rect().size.x, get_viewport().get_visible_rect().size.y]
	var file := FileAccess.open(out_dir.path_join("manifest.json"), FileAccess.WRITE)
	file.store_string(JSON.stringify(_manifest, "  "))
	file.close()
	print("[LIVE_CAPTURE] done %s" % out_dir)
	get_tree().quit()

func _tick() -> int:
	var hud: Dictionary = _main.get("sim_controller").call("get_current_render_hud")
	return int(hud.get("tick_count", 0))

func _until_tick(target: int) -> void:
	var waited := 0.0
	while _tick() < target and waited < 600.0:
		await get_tree().process_frame
		waited += get_process_delta_time()

## Views orbit the player's default target (CameraController.frame_world).
func _aim(camera: Camera3D, view: Dictionary) -> void:
	var offset: Array = view.get("target_offset", [0.0, 0.0])
	var target: Vector3 = camera.get("saved_target") + Vector3(float(offset[0]), 0.0, float(offset[1]))
	var pitch: Variant = view.get("pitch")
	camera.call("set_orbit", target, float(view.get("distance", camera.get("saved_distance"))),
		float(camera.get("saved_yaw")) + float(view.get("yaw_offset", 0.0)),
		float(camera.get("saved_pitch")) if pitch == null else float(pitch))

## Whole-frame time with the sim running (what the player feels), plus the main
## viewport's GPU render time.
func _record_perf(seconds: float) -> Dictionary:
	var rid := get_viewport().get_viewport_rid()
	RenderingServer.viewport_set_measure_render_time(rid, true)
	await _frames(30)
	var frame_ms: Array[float] = []
	var gpu_ms: Array[float] = []
	var elapsed := 0.0
	while elapsed < seconds:
		await get_tree().process_frame
		var delta := get_process_delta_time()
		elapsed += delta
		frame_ms.append(delta * 1000.0)
		gpu_ms.append(RenderingServer.viewport_get_measured_render_time_gpu(rid))
	return {"frames": frame_ms.size(), "frame_ms": _percentiles(frame_ms), "gpu_ms": _percentiles(gpu_ms)}

func _percentiles(values: Array[float]) -> Dictionary:
	if values.is_empty():
		return {}
	values.sort()
	var at := func(q: float) -> float: return values[mini(int(q * values.size()), values.size() - 1)]
	return {"p50": at.call(0.5), "p95": at.call(0.95), "p99": at.call(0.99), "max": values[-1]}

## Feature cost by interleaved A/B: blocks with the feature on and off alternate
## inside one run, so laptop GPU thermals hit both sides equally (separate runs
## drifted 26 -> 34 ms regardless of the feature).
func _measure_toggles(names: Array) -> Dictionary:
	var rid := get_viewport().get_viewport_rid()
	var result := {}
	for feature in names:
		var on_ms: Array[float] = []
		var off_ms: Array[float] = []
		for cycle in 4:
			for enabled in [true, false]:
				_toggle(String(feature), enabled)
				await _frames(20)
				for i in 45:
					await get_tree().process_frame
					(on_ms if enabled else off_ms).append(RenderingServer.viewport_get_measured_render_time_gpu(rid))
		_toggle(String(feature), true)
		var on_p := _percentiles(on_ms)
		var off_p := _percentiles(off_ms)
		result[feature] = {"gpu_on_p50": on_p.get("p50", 0.0), "gpu_off_p50": off_p.get("p50", 0.0),
			"cost_ms": float(on_p.get("p50", 0.0)) - float(off_p.get("p50", 0.0))}
		print("[LIVE_CAPTURE] toggle %s on %.2f off %.2f" % [feature, on_p.get("p50", 0.0), off_p.get("p50", 0.0)])
	return result

func _toggle(feature: String, enabled: bool) -> void:
	var world: Node = _main.get("world_renderer")
	var look: Node = _main.get("look")
	var env: Environment = look.get("environment")
	match feature:
		"ssao": env.ssao_enabled = enabled
		"glow": env.glow_enabled = enabled
		"fog": env.fog_enabled = enabled
		"softshadow": RenderingServer.directional_soft_shadow_filter_set_quality(
			look.get("quality").soft_shadow_quality if enabled else RenderingServer.SHADOW_QUALITY_HARD)
		"taa": get_viewport().use_taa = enabled
		"grass": world.get("grass").visible = enabled
		"plants": world.get("plant_renderer").visible = enabled
		"plant_shadows":
			for node in world.get("plant_renderer").find_children("*", "GeometryInstance3D", true, false):
				node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_ON if enabled else GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		"creatures": world.get("creature_renderer").visible = enabled
		"water": world.get("water_instance").visible = enabled
		"section": world.get("island_section").visible = enabled
		"cloud_sea": look.get("cloud_sea").visible = enabled
		"cumulus": look.get("cumulus").visible = enabled
		_:
			if feature.begins_with("shadow_species_"):
				var prefix := "Species%s_" % feature.trim_prefix("shadow_species_")
				for node in world.get("plant_renderer").get_children():
					if node is GeometryInstance3D and String(node.name).begins_with(prefix):
						node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_ON if enabled else GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			elif feature.begins_with("species_"):
				var prefix := "Species%s_" % feature.trim_prefix("species_")
				for node in world.get("plant_renderer").get_children():
					if node is Node3D and String(node.name).begins_with(prefix):
						node.visible = enabled
			else:
				push_warning("LiveCapture: unknown toggle %s" % feature)
