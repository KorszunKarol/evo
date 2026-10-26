extends SceneTree

## Export immutable simulation maps for a repeatable environment art review.
## The study consumes these maps; ecological state remains in EvolutionSimNode.
func _initialize() -> void:
	call_deferred("_export_snapshot")

func _export_snapshot() -> void:
	var sim: Node = ClassDB.instantiate("EvolutionSimNode")
	if sim == null:
		push_error("The simulation extension is required to export the shoreline snapshot")
		quit(1)
		return
	root.add_child(sim)
	sim.set_scenario_name("product_viewer")
	sim.set_telemetry_profile("off")
	sim.set_paused(true)
	sim.start_product_runtime()
	var terrain: Dictionary = sim.get_static_terrain()
	var water: Dictionary = sim.get_static_water()
	if terrain.get("heights", PackedFloat32Array()).is_empty():
		push_error("Simulation terrain is unavailable")
		sim.free()
		quit(1)
		return
	var path := "res://assets/shoreline/terrain_snapshot.json"
	DirAccess.make_dir_recursive_absolute("res://assets/shoreline")
	var output := FileAccess.open(path, FileAccess.WRITE)
	if output == null:
		push_error("Cannot write shoreline snapshot: %s" % FileAccess.get_open_error())
		sim.free()
		quit(1)
		return
	output.store_string(JSON.stringify({
		"scenario": "product_viewer",
		"terrain": terrain,
		"water": water,
		"biomes": sim.get_static_biomes(),
	}))
	output.close()
	print("[SHORELINE_SNAPSHOT] ", ProjectSettings.globalize_path(path), " water_level=", water.get("water_level"))
	sim.free()
	quit()
