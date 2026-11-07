extends Camera3D

@export var move_speed: float = 18.0
@export var look_speed: float = 0.004
@export var zoom_speed: float = 3.0

var yaw: float = 0.0
var pitch: float = -0.45
var distance: float = 32.0
var orbit_target := Vector3.ZERO
var saved_target := Vector3.ZERO
var saved_distance := 32.0
var saved_yaw := 0.0
var saved_pitch := -0.45
var frame_saved := false
var topographic := false
var terrain_heights := PackedFloat32Array()
var terrain_width := 0
var terrain_height := 0
var terrain_cell := 1.0

func set_terrain(heights: PackedFloat32Array, width: int, height: int, cell_size: float) -> void:
	terrain_heights = heights
	terrain_width = width
	terrain_height = height
	terrain_cell = maxf(cell_size, 0.001)
	_apply_orbit()

func _ready() -> void:
	yaw = rotation.y
	pitch = clampf(rotation.x, -1.3, 0.2)
	var forward := -global_transform.basis.z
	orbit_target = global_position + forward * distance
	saved_target = orbit_target
	saved_yaw = yaw
	saved_pitch = pitch
	_apply_orbit()

func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventMouseMotion and Input.is_mouse_button_pressed(MOUSE_BUTTON_RIGHT):
		topographic = false
		yaw -= event.relative.x * look_speed
		pitch = clampf(pitch - event.relative.y * look_speed, -1.3, 0.2)
		_apply_orbit()
	elif event is InputEventMouseButton and event.pressed:
		if event.button_index == MOUSE_BUTTON_WHEEL_UP:
			distance = clampf(distance - zoom_speed, 4.0, 120.0)
			topographic = false
			_apply_orbit()
		elif event.button_index == MOUSE_BUTTON_WHEEL_DOWN:
			distance = clampf(distance + zoom_speed, 4.0, 120.0)
			topographic = false
			_apply_orbit()

func _process(delta: float) -> void:
	var input := Vector3.ZERO
	input.x = Input.get_action_strength("ui_right") - Input.get_action_strength("ui_left")
	input.z = Input.get_action_strength("ui_down") - Input.get_action_strength("ui_up")
	if Input.is_key_pressed(KEY_E):
		input.y += 1.0
	if Input.is_key_pressed(KEY_Q):
		input.y -= 1.0
	if input.length_squared() > 0.0:
		var planar_right := Vector3(cos(yaw), 0.0, -sin(yaw))
		var planar_forward := Vector3(sin(yaw), 0.0, cos(yaw))
		orbit_target += (planar_right * input.x + planar_forward * input.z) * move_speed * delta
		orbit_target.y += input.y * move_speed * delta
		_apply_orbit()

func frame_world(center: Vector3, span: float) -> void:
	orbit_target = center
	distance = clampf(minf(maxf(span * 0.3, 8.0), 45.0), 4.0, 120.0)
	# Approach the shoreline from the opposite bank so the first composition
	# keeps the water and dressed vegetation visible instead of filling the
	# foreground with the nearest terrain slope.
	yaw = PI
	pitch = -atan2(0.55, 0.83)
	saved_target = orbit_target
	saved_distance = distance
	saved_yaw = yaw
	saved_pitch = pitch
	frame_saved = true
	topographic = false
	_apply_orbit()

## Place the orbit directly (LiveCapture, future camera bookmarks).
func set_orbit(target: Vector3, orbit_distance: float, orbit_yaw: float, orbit_pitch: float) -> void:
	orbit_target = target
	distance = clampf(orbit_distance, 2.0, 160.0)
	yaw = orbit_yaw
	pitch = clampf(orbit_pitch, -1.45, 0.2)
	topographic = false
	_apply_orbit()

func set_orbit_mode() -> void:
	topographic = false
	_apply_orbit()

func set_topographic_mode() -> void:
	topographic = true
	global_position = orbit_target + Vector3(0.0, distance, 0.001)
	look_at(orbit_target, Vector3.FORWARD)

func reset_frame() -> void:
	if frame_saved:
		orbit_target = saved_target
		distance = saved_distance
		yaw = saved_yaw
		pitch = saved_pitch
	topographic = false
	_apply_orbit()

func _apply_orbit() -> void:
	if topographic:
		return
	var horizontal := cos(pitch) * distance
	var offset := Vector3(sin(yaw) * horizontal, -sin(pitch) * distance, cos(yaw) * horizontal)
	global_position = orbit_target + offset
	if not terrain_heights.is_empty() and terrain_width > 1 and terrain_height > 1:
		var gx := clampf(global_position.x / terrain_cell, 0.0, float(terrain_width - 1))
		var gz := clampf(global_position.z / terrain_cell, 0.0, float(terrain_height - 1))
		var ix := mini(int(gx), terrain_width - 2)
		var iz := mini(int(gz), terrain_height - 2)
		var h00 := terrain_heights[iz * terrain_width + ix]
		var h10 := terrain_heights[iz * terrain_width + ix + 1]
		var h01 := terrain_heights[(iz + 1) * terrain_width + ix]
		var h11 := terrain_heights[(iz + 1) * terrain_width + ix + 1]
		var ground := lerpf(lerpf(h00, h10, gx - ix), lerpf(h01, h11, gx - ix), gz - iz)
		global_position.y = maxf(global_position.y, ground + 2.2)
	look_at(orbit_target, Vector3.UP)
