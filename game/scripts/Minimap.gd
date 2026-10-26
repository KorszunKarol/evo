class_name EvolutionMinimap
extends Control

var world_size := Vector2(1.0, 1.0)
var camera: Camera3D
var biome_ids := PackedInt32Array()
var biome_width := 0
var biome_height := 0
var terrain_heights := PackedFloat32Array()
var terrain_width := 0
var terrain_height := 0
var plant_positions := PackedFloat32Array()
var creature_positions := PackedFloat32Array()
const BIOME_COLORS := [Color(0.22, 0.31, 0.16), Color(0.17, 0.27, 0.20), Color(0.28, 0.36, 0.23), Color(0.40, 0.37, 0.27)]

func setup(world_width: float, world_height: float, tracked_camera: Camera3D) -> void:
	world_size = Vector2(maxf(world_width, 1.0), maxf(world_height, 1.0))
	camera = tracked_camera
	custom_minimum_size = Vector2(180.0, 130.0)
	queue_redraw()

func set_map_data(terrain: Dictionary, biomes: Dictionary) -> void:
	terrain_width = int(terrain.get("width", 0))
	terrain_height = int(terrain.get("height", 0))
	terrain_heights = terrain.get("heights", PackedFloat32Array())
	biome_width = int(biomes.get("width", 0))
	biome_height = int(biomes.get("height", 0))
	biome_ids = biomes.get("ids", PackedInt32Array())
	queue_redraw()

func set_entity_buffers(plants: PackedFloat32Array, creatures: PackedFloat32Array) -> void:
	plant_positions = plants
	creature_positions = creatures
	queue_redraw()

func _process(_delta: float) -> void:
	queue_redraw()

func _draw() -> void:
	var rect := Rect2(Vector2(0, 0), size)
	draw_style_box(_style(Color(0.025, 0.07, 0.08, 0.88), Color(0.40, 0.62, 0.60, 0.65)), rect)
	var inset := rect.grow(-10.0)
	draw_rect(inset, Color(0.12, 0.25, 0.22, 0.85), true)
	_draw_world(inset)
	_draw_entities(inset)
	if is_instance_valid(camera):
		var p := Vector2(camera.global_position.x / world_size.x, camera.global_position.z / world_size.y)
		p = inset.position + Vector2(clampf(p.x, 0.0, 1.0) * inset.size.x, clampf(p.y, 0.0, 1.0) * inset.size.y)
		draw_circle(p, 4.0, Color(0.95, 0.72, 0.32, 1.0))

func _draw_world(inset: Rect2) -> void:
	if biome_width <= 0 or biome_height <= 0 or biome_ids.size() != biome_width * biome_height:
		return
	var cell := Vector2(inset.size.x / float(biome_width), inset.size.y / float(biome_height))
	for z in range(biome_height):
		for x in range(biome_width):
			var index := z * biome_width + x
			var color: Color = BIOME_COLORS[clampi(biome_ids[index], 0, BIOME_COLORS.size() - 1)]
			if terrain_width > 0 and terrain_height > 0 and terrain_heights.size() == terrain_width * terrain_height:
				var tx := clampi(int(float(x) / biome_width * terrain_width), 0, terrain_width - 1)
				var tz := clampi(int(float(z) / biome_height * terrain_height), 0, terrain_height - 1)
				var height := terrain_heights[tz * terrain_width + tx]
				color = color.lightened(clampf(height * 0.025, -0.08, 0.12))
			draw_rect(Rect2(inset.position + Vector2(x, z) * cell, cell + Vector2(0.5, 0.5)), color, true)

func _draw_entities(inset: Rect2) -> void:
	for offset in range(0, plant_positions.size(), 12):
		if offset + 11 >= plant_positions.size():
			break
		_draw_marker(inset, Vector2(plant_positions[offset + 3], plant_positions[offset + 11]), Color(0.68, 0.82, 0.36, 0.55), 1.0)
	for offset in range(0, creature_positions.size(), 16):
		if offset + 11 >= creature_positions.size():
			break
		_draw_marker(inset, Vector2(creature_positions[offset + 3], creature_positions[offset + 11]), Color(0.92, 0.72, 0.35, 0.9), 1.8)

func _draw_marker(inset: Rect2, world_position: Vector2, color: Color, radius: float) -> void:
	var normalized := Vector2(world_position.x / world_size.x, world_position.y / world_size.y)
	var point := inset.position + Vector2(clampf(normalized.x, 0.0, 1.0), clampf(normalized.y, 0.0, 1.0)) * inset.size
	draw_circle(point, radius, color)

func _style(fill: Color, border: Color) -> StyleBoxFlat:
	var box := StyleBoxFlat.new()
	box.bg_color = fill
	box.border_color = border
	box.set_border_width_all(1)
	box.set_corner_radius_all(7)
	return box
