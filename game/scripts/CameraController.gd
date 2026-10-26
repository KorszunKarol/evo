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
	elif event is InputEventMouseMotion and Input.is_mouse_button_pressed(MOUSE_BUTTON_MIDDLE):
		topographic = false
		var pan_scale := maxf(distance * 0.0025, 0.015)
		var planar_right := Vector3(cos(yaw), 0.0, -sin(yaw))
		var planar_forward := Vector3(sin(yaw), 0.0, cos(yaw))
		orbit_target -= planar_right * event.relative.x * pan_scale
		orbit_target += planar_forward * event.relative.y * pan_scale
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
	if Input.is_key_pressed(KEY_D):
		input.x += 1.0
	if Input.is_key_pressed(KEY_A):
		input.x -= 1.0
	if Input.is_key_pressed(KEY_S):
		input.z += 1.0
	if Input.is_key_pressed(KEY_W):
		input.z -= 1.0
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
	yaw = 0.0
	pitch = -atan2(0.55, 0.83)
	saved_target = orbit_target
	saved_distance = distance
	saved_yaw = yaw
	saved_pitch = pitch
	frame_saved = true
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
	look_at(orbit_target, Vector3.UP)
