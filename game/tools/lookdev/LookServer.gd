extends "res://tools/lookdev/CaptureTools.gd"

const Playback := preload("res://tools/lookdev/WorldPlayback.gd")
var _queue := ""
var _worker := Thread.new()
var _mutex := Mutex.new()
var _stopping := false
var _busy := false
var _writes: Array[int] = []
var _save_errors: Array[String] = []
var _raw_frames := false
var _readback_usec := 0
var _encode_usec := 0
var _started := Time.get_ticks_msec()

func _ready() -> void:
	_queue = OS.get_environment("EVOL_LOOK_SERVER_DIR")
	DirAccess.make_dir_recursive_absolute(_queue.path_join("requests"))
	print("[LOOK_SERVER] loading frozen world")
	_main = Playback.instantiate_main(OS.get_environment("EVOL_LOOK_WORLD"), _queue.path_join("playback.tscn"))
	if _main == null:
		push_error("Cannot load frozen world")
		get_tree().quit(2)
		return
	print("[LOOK_SERVER] scene instantiated ms=", Time.get_ticks_msec() - _started)
	add_child(_main)
	print("[LOOK_SERVER] world built ms=", Time.get_ticks_msec() - _started)
	RenderingServer.viewport_set_measure_render_time(get_viewport().get_viewport_rid(), true)
	_boot.call_deferred()

func _boot() -> void:
	await _frames(3)
	_main.get("sim_controller").restore_pose(_main)
	# Same importance sampling as incremental mode, completed in one draw.
	# A frozen capture must not inherit unfinished radiance from the prior phase.
	_main.get("look").sky.process_mode = Sky.PROCESS_MODE_QUALITY
	_hide_hud()
	_follow_id = _pick_subject()
	_frame("hero")
	await _frames(SETTLE_FRAMES)
	await RenderingServer.frame_post_draw
	_json(_queue.path_join("ready.json"), {"pid": OS.get_process_id(), "startup_ms": Time.get_ticks_msec() - _started,
		"world_time": _sim_time(), "renderer": RenderingServer.get_current_rendering_method(),
		"adapter": RenderingServer.get_video_adapter_name(),
		"missing_methods": _main.get("sim_controller").world.get("missing_methods", [])})
	RenderingServer.set_render_loop_enabled(false)
	Engine.max_fps = 30
	_worker.start(_poll)

func _frames(count: int) -> void:
	# Process iterations can outpace actual draws when the render thread is busy.
	for i in count:
		await RenderingServer.frame_post_draw

func _poll() -> void:
	while true:
		_mutex.lock()
		var stopping := _stopping
		var busy := _busy
		_mutex.unlock()
		if stopping:
			return
		if not busy:
			var files := DirAccess.get_files_at(_queue.path_join("requests"))
			files.sort()
			for filename in files:
				if not filename.ends_with(".json"):
					continue
				var path := _queue.path_join("requests").path_join(filename)
				var request = JSON.parse_string(FileAccess.get_file_as_string(path))
				DirAccess.remove_absolute(path)
				if not request is Dictionary:
					push_error("Invalid look request: " + filename)
					continue
				_mutex.lock()
				_busy = true
				_mutex.unlock()
				request["picked_usec"] = Time.get_ticks_usec()
				_handle_request.call_deferred(request)
				break
		OS.delay_msec(20)

func _handle_request(request: Dictionary) -> void:
	var begin := Time.get_ticks_usec()
	RenderingServer.set_render_loop_enabled(true)
	Engine.max_fps = 0
	var log_path := _queue.path_join("engine.log")
	var log := FileAccess.open(log_path, FileAccess.READ)
	var offset := log.get_length() if log != null else 0
	log = null
	var id := String(request.get("id", ""))
	if id.is_empty() or id != id.validate_filename() or id == "." or id == "..":
		push_error("Invalid look request id")
		_release()
		return
	out_dir = _queue.path_join("out").path_join(id)
	DirAccess.make_dir_recursive_absolute(out_dir)
	var errors: Array[String] = []
	var reload_ms := 0.0
	var settle_usec := 0
	var measure_usec := 0
	var save_wait_usec := 0
	_raw_frames = request.get("encoding", "png") == "raw"
	_readback_usec = 0
	_encode_usec = 0
	var phases: Array = request.get("phases", PHASES.keys())
	var shots: Array = request.get("shots", SHOTS)
	for phase in phases:
		if not PHASES.has(phase):
			errors.append("Unknown phase: " + str(phase))
	for shot in shots:
		if not SHOTS.has(shot):
			errors.append("Unknown shot: " + str(shot))
	var quality := String(request.get("quality", "high"))
	if quality not in ["low", "high", "ultra"]:
		errors.append("Unknown quality: " + quality)
	var previous_env := {}
	for key in request.get("env", {}):
		previous_env[key] = OS.get_environment(key) if OS.has_environment(key) else null
		OS.set_environment(key, str(request.env[key]))
	if errors.is_empty():
		var reload_begin := Time.get_ticks_usec()
		_reload(request, errors)
		reload_ms = (Time.get_ticks_usec() - reload_begin) / 1000.0
		var look: Node = _main.get("look")
		look.reapply(null, load("res://assets/look/quality_%s.tres" % quality))
		var size: Array = request.get("resolution", [1280, 720])
		get_window().size = Vector2i(clampi(int(size[0]), 64, 3840), clampi(int(size[1]), 64, 2160))
		_timings.clear()
		_writes.clear()
		_save_errors.clear()
		perf_frames = clampi(int(request.get("perf_frames", 1)), 1, 3600)
		var settle := clampi(int(request.get("settle_frames", SETTLE_FRAMES)), 1, 120)
		for phase in phases:
			look.set("lookdev_solar_override_phase", PHASES[phase])
			look.update(1.0)
			for shot in shots:
				_frame(shot)
				var settle_begin := Time.get_ticks_usec()
				await _frames(settle)
				settle_usec += Time.get_ticks_usec() - settle_begin
				var name := "%s/%s" % [phase, shot]
				if request.get("type", "render") == "perf":
					_timings[name] = await _orbit_measure(perf_frames)
				else:
					var measure_begin := Time.get_ticks_usec()
					_timings[name] = await _measure()
					measure_usec += Time.get_ticks_usec() - measure_begin
					await RenderingServer.frame_post_draw
					_save_frame(name)
					if request.get("mask", true):
						look.set_mask_pass(true)
						await _frames(MASK_SETTLE_FRAMES)
						await RenderingServer.frame_post_draw
						_save_frame("%s/mask/%s" % [phase, shot])
						look.set_mask_pass(false)
		var save_begin := Time.get_ticks_usec()
		for task in _writes:
			while not WorkerThreadPool.is_task_completed(task):
				await get_tree().process_frame
			WorkerThreadPool.wait_for_task_completion(task)
		save_wait_usec = Time.get_ticks_usec() - save_begin
		errors.append_array(_save_errors)
		_write_timings()
	for key in previous_env:
		if previous_env[key] == null:
			OS.unset_environment(key)
		else:
			OS.set_environment(key, previous_env[key])
	# Engine flushes its log on error; include complete diagnostics, not just the
	# first "SHADER ERROR" line, so the source location survives to the CLI.
	log = FileAccess.open(log_path, FileAccess.READ)
	var engine_errors := ""
	if log != null:
		log.seek(offset)
		var tail := log.get_buffer(log.get_length() - offset).get_string_from_utf8()
		if "ERROR" in tail or "Error" in tail:
			engine_errors = tail
	if not engine_errors.is_empty():
		errors.append(engine_errors)
	_json(out_dir.path_join("done.json"), {"id": id, "encoding": "raw" if _raw_frames else "png", "status": "ok" if errors.is_empty() else "error",
		"errors": errors, "engine_errors": engine_errors,
		"profile_ms": {"reload": reload_ms, "settle": settle_usec / 1000.0, "measure": measure_usec / 1000.0,
			"readback": _readback_usec / 1000.0, "frame_write_workers_sum": _encode_usec / 1000.0, "save_wait": save_wait_usec / 1000.0}, "render_ms": (Time.get_ticks_usec() - begin) / 1000.0,
		"dispatch_ms": float(begin - int(request.get("picked_usec", begin))) / 1000.0})
	_release()

func _release() -> void:
	RenderingServer.set_render_loop_enabled(false)
	Engine.max_fps = 30
	_mutex.lock()
	_busy = false
	_mutex.unlock()

func _reload(request: Dictionary, errors: Array[String]) -> void:
	var paths: Array = request.get("reload", []).duplicate()
	var includes := {}
	for path in paths:
		if str(path).ends_with(".gdshaderinc"):
			includes[path] = true
	if not includes.is_empty():
		var shaders := _shader_sources("res://assets/shaders")
		var changed := true
		while changed:
			changed = false
			for shader in shaders:
				if includes.has(shader):
					continue
				var source := FileAccess.get_file_as_string(shader)
				for include in includes.keys():
					if source.contains(include) or source.contains('"' + str(include).get_file() + '"'):
						includes[shader] = true
						changed = true
		for shader in includes:
			if not paths.has(shader):
				paths.append(shader)
	for path in paths:
		if not str(path).begins_with("res://") or not str(path).get_extension() in ["gdshader", "gdshaderinc", "tres"]:
			errors.append("Unsupported reload: " + str(path))
			continue
		var resource := ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_REPLACE)
		if resource == null:
			errors.append("Reload failed: " + str(path))
		elif resource is Shader:
			resource.get_shader_uniform_list()
		elif resource is LookPreset:
			_main.get("look").reapply(resource)
	for path in request.get("reimport", []):
		var image := Image.load_from_file(path)
		var texture := ResourceLoader.load(path)
		if image == null or texture == null or not texture is CompressedTexture2D:
			errors.append("Texture reload failed: " + str(path))
			continue
		# Replace GPU storage on the existing texture RID. Every material that
		# references this imported texture immediately sees the regenerated PNG.
		if not image.has_mipmaps():
			image.generate_mipmaps()
		var replacement := RenderingServer.texture_2d_create(image)
		RenderingServer.texture_replace(texture.get_rid(), replacement)

func _shader_sources(directory: String) -> Array[String]:
	var paths: Array[String] = []
	for file in DirAccess.get_files_at(directory):
		if file.get_extension() in ["gdshader", "gdshaderinc"]:
			paths.append(directory.path_join(file))
	for child in DirAccess.get_directories_at(directory):
		paths.append_array(_shader_sources(directory.path_join(child)))
	return paths

func _save_frame(name: String) -> void:
	var read_begin := Time.get_ticks_usec()
	var image := get_viewport().get_texture().get_image()
	_readback_usec += Time.get_ticks_usec() - read_begin
	var raw := _raw_frames
	if raw:
		image.convert(Image.FORMAT_RGB8)
	var path := out_dir.path_join(name + (".rgb" if raw else ".png"))
	_writes.append(WorkerThreadPool.add_task(func():
		var encode_begin := Time.get_ticks_usec()
		DirAccess.make_dir_recursive_absolute(path.get_base_dir())
		var result := OK
		if raw:
			var file := FileAccess.open(path, FileAccess.WRITE)
			if file == null:
				result = ERR_CANT_CREATE
			else:
				file.store_32(image.get_width())
				file.store_32(image.get_height())
				file.store_buffer(image.get_data())
				result = file.get_error()
				file.close()
		else:
			result = image.save_png(path) if image != null else ERR_CANT_CREATE
		if result != OK:
			_mutex.lock()
			_save_errors.append("Failed to save " + path)
			_mutex.unlock()
		_mutex.lock()
		_encode_usec += Time.get_ticks_usec() - encode_begin
		_mutex.unlock()))

func _orbit_measure(count: int) -> Dictionary:
	var cam := _camera()
	var origin := cam.global_transform
	var center := _world_center()
	var gpu: Array[float] = []
	var cpu: Array[float] = []
	var rid := get_viewport().get_viewport_rid()
	for i in count:
		cam.global_position = center + (origin.origin - center).rotated(Vector3.UP, float(i) * 0.001)
		cam.look_at(center, Vector3.UP)
		await RenderingServer.frame_post_draw
		gpu.append(RenderingServer.viewport_get_measured_render_time_gpu(rid))
		cpu.append(RenderingServer.viewport_get_measured_render_time_cpu(rid))
	cam.global_transform = origin
	gpu.sort()
	cpu.sort()
	return {"gpu_p50": gpu[count / 2], "gpu_p95": gpu[mini(count - 1, int(count * 0.95))],
		"gpu_p99": gpu[mini(count - 1, int(count * 0.99))], "gpu_max": gpu[-1], "cpu_p50": cpu[count / 2]}

func _json(path: String, data: Dictionary) -> void:
	var file := FileAccess.open(path + ".tmp", FileAccess.WRITE)
	file.store_string(JSON.stringify(data, "  "))
	file.close()
	DirAccess.rename_absolute(path + ".tmp", path)

func _exit_tree() -> void:
	_mutex.lock()
	_stopping = true
	_mutex.unlock()
	if _worker.is_started():
		_worker.wait_to_finish()
