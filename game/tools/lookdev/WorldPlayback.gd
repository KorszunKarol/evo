extends Node
## Renderer dictionaries retain their packed array types across platforms.
var world: Dictionary = {}
var paused: bool:
	get:
		return true
	set(_value):
		pass
var _pending := true

static func instantiate_main(world_path: String, scene_path: String) -> Node:
	# Rewrite the scene before instantiation: even constructing the native child
	# would load a simulation dependency into this otherwise snapshot-only lane.
	var source := FileAccess.get_file_as_string("res://scenes/Main.tscn")
	var uid := RegEx.new()
	uid.compile(' uid="[^"]*"')
	source = uid.sub(source, "", true)
	source = source.replace("res://scripts/SimController.gd", "res://tools/lookdev/WorldPlayback.gd")
	source = source.replace('type="EvolutionSimNode"', 'type="Node"')
	var file := FileAccess.open(scene_path, FileAccess.WRITE)
	if file == null:
		return null
	file.store_string(source)
	file.close()
	var packed: PackedScene = ResourceLoader.load(scene_path, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE)
	if packed == null:
		return null
	var main := packed.instantiate()
	var recording := FileAccess.open(world_path, FileAccess.READ)
	if recording == null:
		main.free()
		return null
	var data = recording.get_var(false)
	if not data is Dictionary or data.get("version") != 1:
		main.free()
		return null
	main.get_node("SimController").world = data
	return main

func reset_product_sim() -> void:
	_pending = true

func update_product_runtime() -> void:
	pass

func set_paused(_value: bool) -> void:
	pass

func poll_render_snapshot() -> bool:
	var result := _pending
	_pending = false
	return result

func get_sim_time() -> float:
	return world["sim_time"]

func get_static_terrain() -> Dictionary:
	return world["terrain"]

func get_static_water() -> Dictionary:
	return world["water"]

func get_static_biomes() -> Dictionary:
	return world["biomes"]

func get_flora_v3_trait_state(_max: int) -> Dictionary:
	return world.get("flora", {})

func get_scent_overlay() -> Dictionary:
	return world.get("scent", {})

func get_carcass_state(_max: int = 4096) -> Dictionary:
	return world.get("carcasses", {})

func get_creature_motion_state(_max: int) -> Dictionary:
	return world["creatures"]

func get_current_render_hud() -> Dictionary:
	return world["hud"]

func get_soil_section() -> Dictionary:
	return world["soil"]

func step_once() -> void:
	pass

func pick_nearest(_origin: Vector3, _direction: Vector3, _distance: float) -> int:
	return 0

func inspect_entity(_id: int) -> Dictionary:
	return {}

func restore_pose(main: Node) -> void:
	var renderer: Node = main.get("world_renderer").get("creature_renderer")
	var tracks: Dictionary = renderer.get("tracks")
	for id in world["pose"]["tracks"]:
		if not tracks.has(id):
			continue
		for key in world["pose"]["tracks"][id]:
			tracks[id].set(key, world["pose"]["tracks"][id][key])
	renderer.set("_interpolation", world["pose"]["interpolation"])
	var buckets: Array = renderer.get("buckets")
	var stride: int = renderer.get_script().get_script_constant_map()["BUFFER_STRIDE"]
	for i in buckets.size():
		buckets[i].buffer = world["pose"]["buffers"][i]
		# A population may have shrunk since these buffers grew during recording.
		buckets[i].capacity = buckets[i].buffer.size() / stride
		buckets[i].instance.multimesh.instance_count = buckets[i].capacity
		buckets[i].instance.multimesh.buffer = buckets[i].buffer
		buckets[i].instance.multimesh.visible_instance_count = buckets[i].count
	main.set_process(false)
	main.set_process_unhandled_input(false)
	main.get("look").update(world["pose"]["interpolation"])
