class_name ScentOverlay
extends Node3D
## Scent overlay (key O): ground trails and airborne odour tint the terrain, a compass shows the
## regional wind relative to the camera. Values arrive as receptor responses in [0, 1]
## (sim_snapshot.h ScentSnapshot), so untinted ground is ground a creature cannot smell.
## Carcasses are drawn by CarcassRenderer.

var terrain_material: ShaderMaterial
var shown := false

var _trail_image: Image
var _air_image: Image
var _trail_texture: ImageTexture
var _air_texture: ImageTexture
var _hud: Control
var _wind := Vector2.ZERO
var _has_scent := false

func setup(material: ShaderMaterial) -> void:
	terrain_material = material
	var layer := CanvasLayer.new()
	add_child(layer)
	_hud = WindCompass.new()
	_hud.overlay = self
	_hud.visible = false
	layer.add_child(_hud)

func toggle() -> void:
	shown = not shown
	terrain_material.set_shader_parameter("scent_overlay", 1.0 if shown and _has_scent else 0.0)
	_hud.visible = shown and _has_scent

func apply(scent: Dictionary) -> void:
	if scent.is_empty():
		return
	_wind = scent.get("wind", Vector2.ZERO)
	var width := int(scent.get("width", 0))
	var depth := int(scent.get("depth", 0))
	if width <= 0 or depth <= 0:
		return
	_has_scent = true
	_trail_image = _pack(_trail_image, width, depth, scent["trail_rg8"])
	_trail_texture = _upload(_trail_texture, _trail_image)
	terrain_material.set_shader_parameter("scent_trail", _trail_texture)
	terrain_material.set_shader_parameter("scent_trail_size", Vector2(width, depth) * float(scent["cell_size"]))
	var air_width := int(scent.get("air_width", 0))
	var air_depth := int(scent.get("air_depth", 0))
	if air_width > 0 and air_depth > 0:
		_air_image = _pack(_air_image, air_width, air_depth, scent["air_rg8"])
		_air_texture = _upload(_air_texture, _air_image)
		terrain_material.set_shader_parameter("scent_air", _air_texture)
		terrain_material.set_shader_parameter("scent_air_size", Vector2(air_width, air_depth) * float(scent["air_cell_size"]))
	terrain_material.set_shader_parameter("scent_overlay", 1.0 if shown else 0.0)
	_hud.visible = shown
	_hud.queue_redraw()

func wind() -> Vector2:
	return _wind

## Plant odour in R, meat odour in G, one byte each (packed by the extension).
func _pack(image: Image, width: int, depth: int, bytes: PackedByteArray) -> Image:
	if image == null or image.get_width() != width or image.get_height() != depth:
		return Image.create_from_data(width, depth, false, Image.FORMAT_RG8, bytes)
	image.set_data(width, depth, false, Image.FORMAT_RG8, bytes)
	return image

func _upload(texture: ImageTexture, image: Image) -> ImageTexture:
	if texture == null or texture.get_size() != Vector2(image.get_size()):
		return ImageTexture.create_from_image(image)
	texture.update(image)
	return texture

class WindCompass:
	extends Control
	var overlay: ScentOverlay

	func _ready() -> void:
		position = Vector2(24, 96)
		size = Vector2(190, 76)

	func _draw() -> void:
		draw_rect(Rect2(Vector2.ZERO, size), Color(0, 0, 0, 0.45))
		var w := overlay.wind()
		var speed := w.length()
		var centre := Vector2(38, 38)
		draw_arc(centre, 26.0, 0.0, TAU, 32, Color(1, 1, 1, 0.35), 1.5)
		var camera := get_viewport().get_camera_3d()
		if speed > 0.01 and camera != null:
			# World wind (x, z) in the camera's ground frame: screen up is camera forward.
			var forward := -camera.global_transform.basis.z
			var right := camera.global_transform.basis.x
			var f := Vector2(forward.x, forward.z).normalized()
			var r := Vector2(right.x, right.z).normalized()
			var dir := Vector2(w.dot(r), -w.dot(f)).normalized()
			var tip := centre + dir * 24.0
			draw_line(centre - dir * 18.0, tip, Color(0.85, 0.95, 1.0), 3.0)
			draw_line(tip, tip - dir.rotated(0.5) * 9.0, Color(0.85, 0.95, 1.0), 3.0)
			draw_line(tip, tip - dir.rotated(-0.5) * 9.0, Color(0.85, 0.95, 1.0), 3.0)
		draw_string(ThemeDB.fallback_font, Vector2(76, 30), "WIND %.1f m/s" % speed, HORIZONTAL_ALIGNMENT_LEFT, -1, 14)
		draw_string(ThemeDB.fallback_font, Vector2(76, 50), "trail: plant / meat", HORIZONTAL_ALIGNMENT_LEFT, -1, 11, Color(0.8, 1.0, 0.6))
		draw_string(ThemeDB.fallback_font, Vector2(76, 66), "air: teal / violet", HORIZONTAL_ALIGNMENT_LEFT, -1, 11, Color(0.8, 0.7, 1.0))

	func _process(_delta: float) -> void:
		if visible:
			queue_redraw()
