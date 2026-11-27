extends Camera3D

@export var move_speed: float = 22.0
@export var rotate_speed: float = 1.65
@export var look_speed: float = 0.0045
@export var pan_drag_speed: float = 0.0016
@export var zoom_factor: float = 0.13
@export var min_distance: float = 0.65
@export var max_distance: float = 180.0
@export var damping: float = 14.0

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
var water_level := -1000.0

var _goal_target := Vector3.ZERO
var _goal_distance := 32.0
var _goal_yaw := 0.0
var _goal_pitch := -0.45
var _manual_height_offset := 0.0
var _follow_active := false

func set_terrain(heights: PackedFloat32Array, width: int, height: int, cell_size: float) -> void:
	terrain_heights = heights
	terrain_width = width
	terrain_height = height
	terrain_cell = maxf(cell_size, 0.001)
	_apply_camera()

func set_water_level(level: float) -> void:
	water_level = level

func _ready() -> void:
	yaw = rotation.y
	pitch = clampf(rotation.x, -1.48, 0.18)
	var forward := -global_transform.basis.z
	orbit_target = global_position + forward * distance
	saved_target = orbit_target
	saved_yaw = yaw
	saved_pitch = pitch
	_sync_goals()
	_apply_camera()

func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventMouseMotion:
		var rmb := Input.is_mouse_button_pressed(MOUSE_BUTTON_RIGHT)
		var mmb := Input.is_mouse_button_pressed(MOUSE_BUTTON_MIDDLE)
		var shift := Input.is_key_pressed(KEY_SHIFT)
		if mmb or (rmb and shift):
			# Grab-and-pan along the horizontal plane scaled by zoom distance.
			_follow_active = false
			var scale := _goal_distance * pan_drag_speed
			var right := Vector3(cos(_goal_yaw), 0.0, -sin(_goal_yaw))
			var forward := Vector3(sin(_goal_yaw), 0.0, cos(_goal_yaw))
			_goal_target += (-right * event.relative.x - forward * event.relative.y) * scale
			_snap_goal_height()
		elif rmb:
			topographic = false
			_goal_yaw -= event.relative.x * look_speed
			_goal_pitch = clampf(_goal_pitch - event.relative.y * look_speed, -1.48, 0.18)
	elif event is InputEventMouseButton and event.pressed:
		if event.button_index == MOUSE_BUTTON_WHEEL_UP:
			_goal_distance = clampf(_goal_distance * (1.0 - zoom_factor), min_distance, max_distance)
		elif event.button_index == MOUSE_BUTTON_WHEEL_DOWN:
			_goal_distance = clampf(_goal_distance * (1.0 + zoom_factor), min_distance, max_distance)

func _process(delta: float) -> void:
	var move_x := 0.0
	var move_z := 0.0
	if Input.is_key_pressed(KEY_D) or Input.is_key_pressed(KEY_RIGHT):
		move_x += 1.0
	if Input.is_key_pressed(KEY_A) or Input.is_key_pressed(KEY_LEFT):
		move_x -= 1.0
	if Input.is_key_pressed(KEY_S) or Input.is_key_pressed(KEY_DOWN):
		move_z += 1.0
	if Input.is_key_pressed(KEY_W) or Input.is_key_pressed(KEY_UP):
		move_z -= 1.0

	var yaw_input := 0.0
	if Input.is_key_pressed(KEY_Q):
		yaw_input += 1.0
	if Input.is_key_pressed(KEY_E):
		yaw_input -= 1.0

	var height_input := 0.0
	if Input.is_key_pressed(KEY_PAGEUP):
		height_input += 1.0
	if Input.is_key_pressed(KEY_PAGEDOWN):
		height_input -= 1.0

	var speed_mult := 1.0
	if Input.is_key_pressed(KEY_SHIFT):
		speed_mult = 2.6
	elif Input.is_key_pressed(KEY_ALT):
		speed_mult = 0.35

	if yaw_input != 0.0:
		topographic = false
		_goal_yaw += yaw_input * rotate_speed * delta

	var planar := Vector2(move_x, move_z)
	if planar.length_squared() > 0.0:
		_follow_active = false
		if planar.length_squared() > 1.0:
			planar = planar.normalized()
		# Speed scales naturally with zoom distance so close inspection and island-wide travel both feel right.
		var speed := clampf(distance * 0.9, 4.5, 95.0) * speed_mult
		var right := Vector3(cos(_goal_yaw), 0.0, -sin(_goal_yaw))
		var forward := Vector3(sin(_goal_yaw), 0.0, cos(_goal_yaw))
		_goal_target += (right * planar.x + forward * planar.y) * speed * delta
		_clamp_target_to_world()
		_snap_goal_height()

	if height_input != 0.0:
		var v_speed := clampf(distance * 0.5, 3.0, 40.0) * speed_mult
		_manual_height_offset = clampf(_manual_height_offset + height_input * v_speed * delta, -4.0, 60.0)
		_snap_goal_height()

	var blend := 1.0 - exp(-damping * clampf(delta, 0.0, 0.1))
	orbit_target = orbit_target.lerp(_goal_target, blend)
	distance = lerpf(distance, _goal_distance, blend)
	yaw = lerpf(yaw, _goal_yaw, blend)
	pitch = lerpf(pitch, _goal_pitch, blend)
	_apply_camera()

func set_follow_position(world_pos: Vector3) -> void:
	if not _follow_active:
		return
	_goal_target = world_pos
	_manual_height_offset = 0.0

func set_follow_active(enabled: bool) -> void:
	_follow_active = enabled
	if enabled:
		_manual_height_offset = 0.0

func is_following() -> bool:
	return _follow_active

func frame_world(center: Vector3, span: float) -> void:
	orbit_target = center
	distance = clampf(minf(maxf(span * 0.3, 8.0), 45.0), min_distance, max_distance)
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
	_follow_active = false
	_manual_height_offset = 0.0
	_sync_goals()
	_apply_camera()

## Place the orbit directly and immediately (LiveCapture, camera bookmarks).
func set_orbit(target: Vector3, orbit_distance: float, orbit_yaw: float, orbit_pitch: float) -> void:
	orbit_target = target
	distance = clampf(orbit_distance, min_distance, max_distance)
	yaw = orbit_yaw
	pitch = clampf(orbit_pitch, -1.48, 0.2)
	topographic = false
	_follow_active = false
	_manual_height_offset = 0.0
	_sync_goals()
	_apply_camera()

func set_orbit_mode() -> void:
	topographic = false
	_apply_camera()

func set_topographic_mode() -> void:
	topographic = true
	_apply_camera()

func reset_frame() -> void:
	if frame_saved:
		orbit_target = saved_target
		distance = saved_distance
		yaw = saved_yaw
		pitch = saved_pitch
	topographic = false
	_follow_active = false
	_manual_height_offset = 0.0
	_sync_goals()
	_apply_camera()

func _sync_goals() -> void:
	_goal_target = orbit_target
	_goal_distance = distance
	_goal_yaw = yaw
	_goal_pitch = pitch

func _clamp_target_to_world() -> void:
	if terrain_width <= 1 or terrain_height <= 1:
		return
	var max_x := float(terrain_width - 1) * terrain_cell
	var max_z := float(terrain_height - 1) * terrain_cell
	var pad := 40.0
	_goal_target.x = clampf(_goal_target.x, -pad, max_x + pad)
	_goal_target.z = clampf(_goal_target.z, -pad, max_z + pad)

func _sample_ground(x: float, z: float) -> float:
	if terrain_heights.is_empty() or terrain_width <= 1 or terrain_height <= 1:
		return orbit_target.y
	var gx := clampf(x / terrain_cell, 0.0, float(terrain_width - 1))
	var gz := clampf(z / terrain_cell, 0.0, float(terrain_height - 1))
	var ix := mini(int(gx), terrain_width - 2)
	var iz := mini(int(gz), terrain_height - 2)
	var h00 := terrain_heights[iz * terrain_width + ix]
	var h10 := terrain_heights[iz * terrain_width + ix + 1]
	var h01 := terrain_heights[(iz + 1) * terrain_width + ix]
	var h11 := terrain_heights[(iz + 1) * terrain_width + ix + 1]
	return lerpf(lerpf(h00, h10, gx - ix), lerpf(h01, h11, gx - ix), gz - iz)

func _snap_goal_height() -> void:
	if terrain_heights.is_empty():
		return
	var base_y := maxf(_sample_ground(_goal_target.x, _goal_target.z), water_level)
	_goal_target.y = base_y + _manual_height_offset

func _apply_camera() -> void:
	if topographic:
		global_position = orbit_target + Vector3(0.0, maxf(distance, 6.0), 0.001)
		look_at(orbit_target, Vector3.FORWARD)
		return
	var horizontal := cos(pitch) * distance
	var offset := Vector3(sin(yaw) * horizontal, -sin(pitch) * distance, cos(yaw) * horizontal)
	global_position = orbit_target + offset
	if not terrain_heights.is_empty() and terrain_width > 1 and terrain_height > 1:
		var ground := maxf(_sample_ground(global_position.x, global_position.z), water_level)
		var clearance := clampf(distance * 0.14, 0.45, 2.2)
		global_position.y = maxf(global_position.y, ground + clearance)
	look_at(orbit_target, Vector3.UP)
