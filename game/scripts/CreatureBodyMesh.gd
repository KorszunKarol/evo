class_name CreatureBodyMesh
extends RefCounted

const CACHE_VERSION := 11
const RESOLUTIONS := [32,30,40,38,32,32]
const REACH := [0.30,0.30,0.55,0.40,0.40,0.40]
## The native baker ships with the evolution_sim GDExtension. It is looked up by name so this
## script still compiles where the extension is not built (a Windows viewer before its .dll):
## the cached bake is loaded, or a placeholder body is drawn.
const BAKER_CLASS := &"CreatureSdfBaker"

func build(archetype: int) -> ArrayMesh:
	var path := "user://creature_sdf_v%d_%d.res" % [CACHE_VERSION, archetype]
	var start := Time.get_ticks_usec()
	if ResourceLoader.exists(path):
		var cached := load(path) as ArrayMesh
		print("[CREATURE_BAKE] archetype=%d cache=hit load_ms=%.3f triangles=%d" % [archetype, (Time.get_ticks_usec()-start)/1000.0, cached.surface_get_array_index_len(0)/3])
		return cached
	if not ClassDB.class_exists(BAKER_CLASS):
		push_warning("CreatureBodyMesh: %s is unavailable and %s is not cached; drawing a placeholder body" % [BAKER_CLASS, path])
		return placeholder()
	var result: Dictionary = ClassDB.instantiate(BAKER_CLASS).bake(archetype, RESOLUTIONS[archetype])
	var mesh: ArrayMesh = result.mesh
	var error := ResourceSaver.save(mesh, path)
	if error != OK:
		push_error("Creature mesh cache save failed: %s (%d)" % [path,error])
	print("[CREATURE_BAKE] archetype=%d cache=miss bake_ms=%.3f triangles=%d vertices=%d" % [archetype, result.bake_ms,result.triangles,result.vertices])
	return mesh

## Unposed ellipsoid body with the rig metadata CreatureRenderer reads (all pivots at the
## origin), so the coat shader runs unchanged and nothing animates.
static func placeholder() -> ArrayMesh:
	var sphere := SphereMesh.new()
	sphere.radius = 0.5
	sphere.height = 0.6
	sphere.radial_segments = 16
	sphere.rings = 8
	var arrays := sphere.get_mesh_arrays()
	var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	for i in vertices.size():
		vertices[i].y += 0.5
	arrays[Mesh.ARRAY_VERTEX] = vertices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var bones := PackedVector3Array()
	bones.resize(19)
	var feet := PackedVector3Array()
	feet.resize(8)
	mesh.set_meta("head_pivot", Vector3(0.4, 0.6, 0.0))
	mesh.set_meta("bone_pivots", bones)
	mesh.set_meta("feet", feet)
	return mesh
