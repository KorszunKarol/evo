class_name CreatureBodyMesh
extends RefCounted

const CACHE_VERSION := 10
const RESOLUTIONS := [32,30,40,38,32,32]
const REACH := [0.30,0.30,0.55,0.40,0.40,0.40]

func build(archetype: int) -> ArrayMesh:
	var path := "user://creature_sdf_v%d_%d.res" % [CACHE_VERSION, archetype]
	var start := Time.get_ticks_usec()
	if ResourceLoader.exists(path):
		var cached := load(path) as ArrayMesh
		print("[CREATURE_BAKE] archetype=%d cache=hit load_ms=%.3f triangles=%d" % [archetype, (Time.get_ticks_usec()-start)/1000.0, cached.surface_get_array_index_len(0)/3])
		return cached
	var result: Dictionary = CreatureSdfBaker.new().bake(archetype, RESOLUTIONS[archetype])
	var mesh: ArrayMesh = result.mesh
	var error := ResourceSaver.save(mesh, path)
	if error != OK:
		push_error("Creature mesh cache save failed: %s (%d)" % [path,error])
	print("[CREATURE_BAKE] archetype=%d cache=miss bake_ms=%.3f triangles=%d vertices=%d" % [archetype, result.bake_ms,result.triangles,result.vertices])
	return mesh
