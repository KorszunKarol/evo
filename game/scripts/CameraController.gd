extends Camera3D

@export var move_speed: float = 18.0
@export var look_speed: float = 0.004

var _yaw: float = 0.0
var _pitch: float = -0.45

func _unhandled_input(event: InputEvent) -> void:
    if event is InputEventMouseMotion and Input.is_mouse_button_pressed(MOUSE_BUTTON_RIGHT):
        _yaw -= event.relative.x * look_speed
        _pitch = clamp(_pitch - event.relative.y * look_speed, -1.3, 0.2)
        rotation = Vector3(_pitch, _yaw, 0.0)

func _process(delta: float) -> void:
    var input := Vector3.ZERO
    input.x = Input.get_action_strength("ui_right") - Input.get_action_strength("ui_left")
    input.z = Input.get_action_strength("ui_down") - Input.get_action_strength("ui_up")
    if Input.is_key_pressed(KEY_E):
        input.y += 1.0
    if Input.is_key_pressed(KEY_Q):
        input.y -= 1.0
    if input.length_squared() > 0.0:
        global_position += global_transform.basis * input.normalized() * move_speed * delta
