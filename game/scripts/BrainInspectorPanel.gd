extends PanelContainer
## Live view of the selected creature's AffinityBrain: drives, channel gains, motor outputs and
## the strongest links. Fed by EvolutionSimNode.inspect_brain(); hidden for anything without one.

const TEXT_COLOR := Color(0.86, 0.91, 0.90, 1.0)
const DIM_COLOR := Color(0.58, 0.68, 0.68, 1.0)
const TRACK_COLOR := Color(0.10, 0.17, 0.19, 1.0)
const AXIS_COLOR := Color(0.40, 0.62, 0.60, 0.55)
const POSITIVE_COLOR := Color(0.47, 0.78, 0.66, 1.0)
const NEGATIVE_COLOR := Color(0.86, 0.52, 0.36, 1.0)
const DRIVE_LABELS := ["HUNGER", "THIRST", "VALENCE", "PAIN"]
const MOTOR_PORTS := ["thrust", "turn", "brake", "eat", "attack", "courtship"]
const MOTOR_LABELS := ["THRUST", "TURN", "BRAKE", "EAT", "ATTACK", "COURT"]
const LINK_COUNT := 6
const FONT_SIZE := 10
const ROW := 14.0
const LABEL_WIDTH := 62.0
const GAIN_CELL_HEIGHT := 24.0

var _sim: Node
var _summary: Label
var _bars: Control
var _links: Label
var _drives := PackedFloat32Array()
var _gains := PackedFloat32Array()
var _motors := PackedFloat32Array()

func setup(sim_controller: Node, title: Label) -> void:
	_sim = sim_controller
	visible = false
	var box := VBoxContainer.new()
	box.add_theme_constant_override("separation", 4)
	add_child(box)
	box.add_child(title)
	_summary = _make_label(12, TEXT_COLOR)
	box.add_child(_summary)
	_bars = Control.new()
	_bars.custom_minimum_size = Vector2(0.0, _bars_height())
	_bars.draw.connect(_draw_bars)
	box.add_child(_bars)
	_links = _make_label(11, DIM_COLOR)
	box.add_child(_links)

## Returns false while the sim thread has not answered for this entity yet.
func refresh(entity_id: int) -> bool:
	if entity_id <= 0:
		visible = false
		return true
	var brain: Dictionary = _sim.call("inspect_brain", entity_id)
	if bool(brain.get("pending", false)):
		return false
	if not bool(brain.get("found", false)):
		visible = false
		return true
	_apply(brain)
	visible = true
	return true

func _apply(brain: Dictionary) -> void:
	var ports: Array = brain.get("ports", [])
	var nodes: Array = brain.get("nodes", [])
	var edges: Array = brain.get("edges", [])
	var hidden := 0
	var motor_by_name := {}
	for node: Dictionary in nodes:
		if node.get("role") == "hidden":
			hidden += 1
		else:
			motor_by_name[node.get("name")] = float(node.get("activation", 0.0))
	_summary.text = "AFFINITY   HIDDEN %d   EDGES %d\nSYNAPSES %d   COST %.4f" % [
		hidden, edges.size(), int(brain.get("synapse_count", 0)), float(brain.get("metabolic_cost", 0.0))
	]
	_drives = brain.get("drives", PackedFloat32Array())
	_gains = PackedFloat32Array()
	for channel: Dictionary in brain.get("channels", []):
		_gains.push_back(float(channel.get("gain", 0.0)))
	_motors = PackedFloat32Array()
	for port: String in MOTOR_PORTS:
		_motors.push_back(float(motor_by_name.get(port, 0.0)))
	_links.text = _strongest_links(edges, ports, nodes)
	_bars.queue_redraw()

func _strongest_links(edges: Array, ports: Array, nodes: Array) -> String:
	var live := edges.filter(func(edge: Dictionary) -> bool: return _strength(edge) > 1e-4)
	live.sort_custom(func(a: Dictionary, b: Dictionary) -> bool: return _strength(a) > _strength(b))
	var lines := PackedStringArray(["STRONGEST LINKS"])
	for edge: Dictionary in live.slice(0, LINK_COUNT):
		lines.append("%s  >  %s   %+.2f" % [
			_node_name(int(edge.get("source", 0)), ports, nodes),
			_node_name(int(edge.get("target", 0)), ports, nodes),
			float(edge.get("effective_weight", 0.0))
		])
	if live.is_empty():
		lines.append("none active")
	return "\n".join(lines)

func _strength(edge: Dictionary) -> float:
	return absf(float(edge.get("effective_weight", 0.0)))

func _node_name(id: int, ports: Array, nodes: Array) -> String:
	if id < ports.size():
		return String(ports[id].get("name", "in%d" % id))
	var index := id - ports.size()
	return String(nodes[index].get("name", "n%d" % index)) if index < nodes.size() else "n%d" % index

func _bars_height() -> float:
	return ROW * (3 + DRIVE_LABELS.size() + MOTOR_LABELS.size()) + GAIN_CELL_HEIGHT + 8.0

func _draw_bars() -> void:
	var font := _bars.get_theme_default_font()
	var width := _bars.size.x
	var y := 0.0
	y = _draw_header(font, y, "DRIVES")
	for i in DRIVE_LABELS.size():
		y = _draw_bipolar_row(font, y, width, DRIVE_LABELS[i], _value(_drives, i), 1.0)
	y = _draw_header(font, y, "CHANNEL GAINS   S0-3  A4-7")
	y = _draw_gain_cells(font, y, width)
	y = _draw_header(font, y + 4.0, "MOTOR OUTPUT")
	for i in MOTOR_LABELS.size():
		y = _draw_bipolar_row(font, y, width, MOTOR_LABELS[i], _value(_motors, i), 1.0)

func _draw_header(font: Font, y: float, text: String) -> float:
	_bars.draw_string(font, Vector2(0.0, y + ROW - 3.0), text, HORIZONTAL_ALIGNMENT_LEFT, -1, FONT_SIZE, DIM_COLOR)
	return y + ROW

func _draw_bipolar_row(font: Font, y: float, width: float, label: String, value: float, span: float) -> float:
	_bars.draw_string(font, Vector2(0.0, y + ROW - 3.0), label, HORIZONTAL_ALIGNMENT_LEFT, LABEL_WIDTH, FONT_SIZE, TEXT_COLOR)
	var track := Rect2(LABEL_WIDTH, y + 3.0, maxf(0.0, width - LABEL_WIDTH - 40.0), ROW - 6.0)
	_bars.draw_rect(track, TRACK_COLOR)
	var mid := track.position.x + track.size.x * 0.5
	var extent := clampf(value / span, -1.0, 1.0) * track.size.x * 0.5
	var fill := Rect2(minf(mid, mid + extent), track.position.y, absf(extent), track.size.y)
	_bars.draw_rect(fill, POSITIVE_COLOR if value >= 0.0 else NEGATIVE_COLOR)
	_bars.draw_line(Vector2(mid, track.position.y - 1.0), Vector2(mid, track.end.y + 1.0), AXIS_COLOR)
	_bars.draw_string(font, Vector2(track.end.x + 4.0, y + ROW - 3.0), "%+.2f" % value, HORIZONTAL_ALIGNMENT_LEFT, -1, FONT_SIZE, DIM_COLOR)
	return y + ROW

func _draw_gain_cells(font: Font, y: float, width: float) -> float:
	var count := maxi(1, _gains.size())
	var cell := width / float(count)
	for c in _gains.size():
		var x := cell * c
		var track := Rect2(x + 3.0, y + 1.0, cell - 6.0, GAIN_CELL_HEIGHT - 12.0)
		_bars.draw_rect(track, TRACK_COLOR)
		var mid := track.position.y + track.size.y * 0.5
		var gain := _gains[c]
		var extent := clampf(gain / 2.0, -1.0, 1.0) * track.size.y * 0.5
		_bars.draw_rect(Rect2(track.position.x, minf(mid, mid - extent), track.size.x, absf(extent)),
			POSITIVE_COLOR if gain >= 0.0 else NEGATIVE_COLOR)
		_bars.draw_line(Vector2(track.position.x, mid), Vector2(track.end.x, mid), AXIS_COLOR)
		_bars.draw_string(font, Vector2(x, y + GAIN_CELL_HEIGHT), "%.1f" % gain, HORIZONTAL_ALIGNMENT_CENTER, cell, FONT_SIZE - 1, DIM_COLOR)
	return y + GAIN_CELL_HEIGHT

func _value(values: PackedFloat32Array, index: int) -> float:
	return values[index] if index < values.size() else 0.0

func _make_label(font_size: int, color: Color) -> Label:
	var label := Label.new()
	label.add_theme_font_size_override("font_size", font_size)
	label.add_theme_color_override("font_color", color)
	return label
