extends "res://tools/lookdev/CaptureTools.gd"

func _ready() -> void:
	_main = load("res://scenes/Main.tscn").instantiate()
	add_child(_main)
	_record.call_deferred()

func _record() -> void:
	var warmup := _env_float("EVOL_CAPTURE_WARMUP", 12.0)
	var deadline := Time.get_ticks_msec() + 180000
	while _sim_time() < warmup:
		if Time.get_ticks_msec() > deadline:
			push_error("World warmup timed out")
			get_tree().quit(2)
			return
		await get_tree().process_frame
	var sim: Node = _main.get("sim_controller")
	sim.set("paused", true)
	sim.call("set_paused", true)
	await _frames(3)
	# Use the last consumed snapshot; polling again could detach HUD/buffers from
	# the currently displayed pose at the asynchronous simulation boundary.
	var renderer := _creatures()
	var pose := {"interpolation": renderer.get("_interpolation"), "tracks": {}, "buffers": []}
	for id in renderer.get("tracks"):
		var track: RefCounted = renderer.get("tracks")[id]
		var values := {}
		for property in track.get_property_list():
			if property.usage & PROPERTY_USAGE_SCRIPT_VARIABLE:
				values[property.name] = track.get(property.name)
		pose.tracks[id] = values
	for bucket in renderer.get("buckets"):
		pose.buffers.append(bucket.buffer)
	var soil := {}
	var missing: Array[String] = []
	if sim.has_method("get_soil_section"):
		soil = sim.call("get_soil_section")
	else:
		missing.append("get_soil_section")
		push_warning("Native extension has no get_soil_section; recording marks soil unavailable")
	var world := {"missing_methods": missing, "version": 1, "sim_time": _sim_time(),
		"terrain": sim.call("get_static_terrain"), "water": sim.call("get_static_water"),
		"biomes": sim.call("get_static_biomes"),
		"creatures": sim.call("get_creature_motion_state", 12000), "flora": _main.call("_flora_state"),
		"scent": sim.call("get_scent_overlay"),
		"carcasses": sim.call("get_carcass_state") if sim.has_method("get_carcass_state") else {},
		"hud": sim.call("get_current_render_hud"), "soil": soil, "pose": pose}
	var path := OS.get_environment("EVOL_LOOK_RECORD")
	DirAccess.make_dir_recursive_absolute(path.get_base_dir())
	var file := FileAccess.open(path + ".tmp", FileAccess.WRITE)
	if file == null:
		push_error("Cannot write world: " + path)
		get_tree().quit(2)
		return
	file.store_var(world, false)
	file.close()
	var result := DirAccess.rename_absolute(path + ".tmp", path)
	print("[LOOK_WORLD] path=%s time=%s tracks=%d" % [path, world.sim_time, pose.tracks.size()])
	get_tree().quit(0 if result == OK else 2)
