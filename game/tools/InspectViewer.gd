extends SceneTree

func _initialize() -> void:
	call_deferred("inspect")

func inspect() -> void:
	var sim: Node = ClassDB.instantiate("EvolutionSimNode")
	root.add_child(sim)
	sim.set_scenario_name("product_viewer")
	sim.set_telemetry_profile("off")
	sim.set_paused(true)
	sim.start_product_runtime()
	var terrain: Dictionary = sim.get_static_terrain()
	var water: Dictionary = sim.get_static_water()
	print("TERRAIN_KEYS ", terrain.keys(), " WATER ", water.keys())
	print("WATER_LEVEL ", water.get("water_level"), " MAP ", terrain.get("width"))
	var heights: PackedFloat32Array = terrain.get("heights")
	var ordered := Array(heights)
	ordered.sort()
	print("HEIGHT_RANGE ", ordered.front(), "..", ordered.back())
	var output := FileAccess.open("/tmp/evolution-terrain.json", FileAccess.WRITE)
	output.store_string(JSON.stringify(terrain))
	sim.free()
	quit()
