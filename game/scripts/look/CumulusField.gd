class_name CumulusField
extends Node3D
## Cumulus heads around and below the island (AMBIENT scenery, viewer-only).
##
## Deterministic layout from a fixed seed: clouds get bigger and sparser with
## distance, overlapping footprints are rejected, and nothing is placed directly
## under the island so the void beneath it stays open. This node's origin is the
## top of the cloud sea; LookDirector moves it when the island floor is known.
## One MeshInstance3D per cloud so each gets its own frustum culling and mesh LOD.

const KIT := preload("res://assets/look/geo/cumulus_kit.glb")
const SHADER := preload("res://assets/shaders/look_cumulus.gdshader")
const SEED := 20261107
## Candidate draws per placed cloud before the layout gives up on a slot.
const ATTEMPTS := 8

var material := ShaderMaterial.new()

## inner_radius: clear ring around the island centre (m); <= 0 uses the preset.
func build(preset: LookPreset, centre: Vector2, inner_radius := -1.0) -> void:
	name = "CumulusField"
	material.shader = SHADER
	material.set_shader_parameter("fade_distance", preset.cloud_sea_fade)
	var meshes: Array[Mesh] = []
	var kit := KIT.instantiate()
	for node in kit.find_children("*", "MeshInstance3D", true, false):
		meshes.append((node as MeshInstance3D).mesh)
	kit.free()
	if meshes.is_empty():
		push_error("CumulusField: cumulus_kit.glb has no meshes")
		return
	var rng := RandomNumberGenerator.new()
	rng.seed = SEED
	var placed: Array[Vector3] = []  # x, z, footprint radius
	var inner := inner_radius if inner_radius > 0.0 else preset.cumulus_inner_radius
	var outer := preset.cumulus_outer_radius
	for _cloud in preset.cumulus_count:
		for _attempt in ATTEMPTS:
			var reach := pow(rng.randf(), 1.6)
			var r := lerpf(inner, outer, reach)
			var angle := rng.randf() * TAU
			var width := lerpf(preset.cumulus_width.x, preset.cumulus_width.y, sqrt(reach)) * rng.randf_range(0.75, 1.25)
			var p := centre + Vector2(cos(angle), sin(angle)) * r
			var radius := width * 0.42
			var open := true
			for q in placed:
				if Vector2(q.x, q.y).distance_to(p) < (radius + q.z) * 0.7:
					open = false
					break
			if not open:
				continue
			placed.append(Vector3(p.x, p.y, radius))
			var cloud := MeshInstance3D.new()
			cloud.mesh = meshes[rng.randi() % meshes.size()]
			cloud.material_override = material
			cloud.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			var stretch := rng.randf_range(0.8, 1.25)
			var form := Basis(Vector3.UP, rng.randf() * TAU) * Basis.from_scale(Vector3(width, width * stretch, width * rng.randf_range(0.8, 1.2)))
			# Sunk into the sea so bases are hidden and heads rise out of it.
			cloud.transform = Transform3D(form, Vector3(p.x, -width * rng.randf_range(0.3, 0.5), p.y))
			cloud.set_instance_shader_parameter(&"tone", rng.randf())
			add_child(cloud)
			break
