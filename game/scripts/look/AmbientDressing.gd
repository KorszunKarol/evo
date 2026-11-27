extends Node3D
## Scanned props are presentation only. Positions sample the rendered ground.

const PROP_ROOT := "res://assets/vendor/pbr/props/"
const MOSS_ROCKS := "rock_moss_set_01"
const BOULDER := "boulder_01"
const LOG := "dead_tree_trunk"

func build(bounds: Rect2, water_level: float, height_at: Callable, shade_at: Callable,
		fallen_logs: Array[Vector2]) -> void:
	if get_child_count() > 0 or not DirAccess.dir_exists_absolute(PROP_ROOT):
		return
	var rng := RandomNumberGenerator.new()
	rng.seed = 20261127
	var shoreline: Array[Vector2] = []
	var outcrops: Array[Vector2] = []
	for i in 5000:
		var point := bounds.position + bounds.size * Vector2(rng.randf(), rng.randf())
		var height: float = height_at.call(point.x, point.y)
		if height < water_level - 0.28:
			continue
		if height < water_level + 0.26:
			if shoreline.size() < 40:
				shoreline.append(point)
			continue
		var grade := Vector2(
			float(height_at.call(point.x + 0.5, point.y)) - float(height_at.call(point.x - 0.5, point.y)),
			float(height_at.call(point.x, point.y + 0.5)) - float(height_at.call(point.x, point.y - 0.5))
		).length()
		var shade: float = shade_at.call(point.x, point.y)
		if (grade > 0.37 or shade > 0.25) and outcrops.size() < 36:
			outcrops.append(point)
		if shoreline.size() == 40 and outcrops.size() == 36:
			break
	_batch(BOULDER, outcrops.slice(0, outcrops.size() / 3), Vector2(0.8, 1.55), height_at, rng)
	_batch(MOSS_ROCKS, outcrops.slice(outcrops.size() / 3), Vector2(0.55, 0.93), height_at, rng)
	_batch(MOSS_ROCKS, shoreline, Vector2(0.13, 0.46), height_at, rng)
	_batch(LOG, fallen_logs, Vector2(1.45, 1.8), height_at, rng)

func _batch(asset: String, points: Array[Vector2], scale_range: Vector2, height_at: Callable, rng: RandomNumberGenerator) -> void:
	var path := PROP_ROOT.path_join(asset).path_join(asset + ".gltf")
	if points.is_empty() or not ResourceLoader.exists(path, "PackedScene"):
		return
	var scene := load(path) as PackedScene
	var model := scene.instantiate()
	var meshes := model.find_children("*", "MeshInstance3D", true, false)
	if model is MeshInstance3D:
		meshes.push_front(model)
	for variant in meshes.size():
		var source := meshes[variant] as MeshInstance3D
		var mesh := source.mesh as ArrayMesh
		if mesh == null or variant >= points.size():
			continue
		var bounds := mesh.get_aabb()
		var transforms: Array[Transform3D] = []
		for i in range(variant, points.size(), meshes.size()):
			var point := points[i]
			var size := rng.randf_range(scale_range.x, scale_range.y)
			var yaw := rng.randf_range(-PI, PI)
			var dx := float(height_at.call(point.x + 0.4, point.y)) - float(height_at.call(point.x - 0.4, point.y))
			var dz := float(height_at.call(point.x, point.y + 0.4)) - float(height_at.call(point.x, point.y - 0.4))
			var normal := Vector3(-dx, 0.8, -dz).normalized()
			var tilt := Basis(Quaternion(Vector3.UP, normal))
			var basis := (tilt * Basis(Vector3.UP, yaw)).scaled(Vector3.ONE * size)
			var ground := Vector3(point.x, height_at.call(point.x, point.y), point.y)
			var seat := Vector3(bounds.get_center().x, bounds.position.y + bounds.size.y * 0.25, bounds.get_center().z)
			transforms.append(Transform3D(basis, ground - basis * seat))
		var batch := MultiMesh.new()
		batch.transform_format = MultiMesh.TRANSFORM_3D
		batch.mesh = mesh
		batch.instance_count = transforms.size()
		for i in transforms.size():
			batch.set_instance_transform(i, transforms[i])
		var instance := MultiMeshInstance3D.new()
		instance.name = "%s_%d" % [asset, variant]
		instance.multimesh = batch
		add_child(instance, true)
	model.free()
