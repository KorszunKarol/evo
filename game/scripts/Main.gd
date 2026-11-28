extends Node3D

const DEFAULT_PERF_LOG_INTERVAL := 1.0
const MAX_VISIBLE_CREATURES := 12000
## EVOL_VIEWER_SCREENSHOT is captured after this many seconds (EVOL_VIEWER_SCREENSHOT_DELAY).
var screenshot_delay := 3.0
const WorldRendererScript := preload("res://scripts/WorldRenderer.gd")
const LookDirectorScript := preload("res://scripts/look/LookDirector.gd")
const LivingMeadowClipmapScript := preload("res://scripts/look/LivingMeadowClipmap.gd")
const HorizonSkirtScript := preload("res://scripts/look/HorizonSkirt.gd")
const CanopyGiDirectorScript := preload("res://scripts/look/CanopyGiDirector.gd")
const BrainInspectorPanelScript := preload("res://scripts/BrainInspectorPanel.gd")
const SimControllerScript := preload("res://scripts/SimController.gd")
const Morphology := preload("res://scripts/CreatureMorphology.gd")
## Creature motion row fields (EvolutionSimNode::pack_creatures).
const ROW_SPECIES := 10
const ROW_DIET := 11
const ROW_GENOME_RGB := 16
const ROW_SEGMENT_COUNT := 33
const ROW_LEG_PAIRS := 34
const ROW_SEGMENTS := 40
const SEGMENT_FIELDS := 5
const PLAN_ROW_STRIDE := 80
## The ecology summary is recounted from the latest creature rows at this wall-clock cadence.
const ECOLOGY_INTERVAL := 0.5
const ECOLOGY_TOP_SPECIES := 4
const ECOLOGY_ROWS_PER_FRAME := 768
const DIET_NAMES: Array[String] = ["HERBIVORE", "CARNIVORE"]
const DIET_COLORS: Array[Color] = [Color(0.56, 0.82, 0.48), Color(0.93, 0.47, 0.38)]
const ACCENT := Color(0.91, 0.75, 0.40, 1.0)
## Live inspection cadence; the sim thread answers a new selection within a tick.
const INSPECT_INTERVAL := 1.0 / 6.0
const INSPECT_RETRY := 0.05
## FloraV3 commits every 30 ticks; polling every 10 snapshot ticks catches each commit
## without copying every trait row and landscape field on every frame.
const FLORA_REFRESH_TICKS := 10
## Upper bound on FloraV3 rows drawn per commit.
const MAX_FLORA_ROWS := 1 << 17

@onready var sim_controller: Node = $SimController
@onready var world_root: Node3D = $World
@onready var camera: Camera3D = $Camera3D

var perf_timer := 0.0
var perf_elapsed := 0.0
var perf_frames := 0
var perf_frame_ms_sum := 0.0
var perf_frame_ms_max := 0.0
var perf_log_interval := DEFAULT_PERF_LOG_INTERVAL
var perf_duration := 0.0
var consume_samples: Array[float] = []
var consume_ms_sum := 0.0
var consume_ms_max := 0.0
var static_ready := false
var screenshot_path := ""
var screenshot_armed := false
var screenshot_captured := false
var developer_overlay := false
var selected_id: int = 0
var inspect_timer := 0.0
var flora_tick := -FLORA_REFRESH_TICKS

var world_renderer: WorldRenderer
var meadow: LivingMeadowClipmapScript
var horizon_skirt: HorizonSkirtScript
var canopy_gi: CanopyGiDirectorScript
var look: LookDirector
var stats_label: Label
var status_label: Label
var developer_label: Label
var selection_label: Label
var pause_button: Button
var step_button: Button
var camera_mode_label: Label
var brain_panel: BrainInspectorPanelScript
var hud_layer: CanvasLayer
var speed_buttons: Array[Button] = []
var selection_details: VBoxContainer
var selection_diet_label: Label
var selection_detail_label: Label
var energy_bar: ProgressBar
var health_bar: ProgressBar
var follow_button: Button
var ecology_label: Label
var ecology_details: VBoxContainer
var ecology_rows: Array[Label] = []
var ecology_swatches: Array[ColorRect] = []
var ecology_timer := 0.0
var ecology_scan: EcologyScan = null
var latest_creature_state: Dictionary = {}

func _ready() -> void:
	_configure_perf_probe()
	world_renderer = WorldRendererScript.new()
	world_renderer.name = "WorldRenderer"
	world_root.add_child(world_renderer)
	world_renderer.setup()
	world_renderer.plant_renderer.flora.tile_packer = sim_controller
	canopy_gi = CanopyGiDirectorScript.new()
	world_renderer.creature_renderer.canopy_gi = canopy_gi
	canopy_gi.register_materials(world_renderer.collect_gi_materials())
	look = LookDirectorScript.new()
	add_child(look)
	look.setup()
	_create_hud()
	sim_controller.call("reset_product_sim")
	_build_static_world_once()
	# LOOK-DEV TOOL ONLY: tools/look/live_capture.py drives the real viewer.
	var capture_plan := OS.get_environment("EVOL_VIEWER_CAPTURE")
	if not capture_plan.is_empty():
		var capture: Node = load("res://tools/lookdev/LiveCapture.gd").new()
		capture.name = "LiveCapture"
		add_child(capture)
		capture.call_deferred("run", self, capture_plan)

func _process(delta: float) -> void:
	_record_frame_time(delta)
	sim_controller.call("update_product_runtime")
	_consume_latest_snapshot()
	_tick_inspection(delta)
	world_renderer.creature_renderer.advance(delta, bool(sim_controller.get("paused")))
	if selected_id > 0 and camera.call("is_following"):
		var track: Variant = world_renderer.creature_renderer.tracks.get(selected_id)
		if track != null:
			camera.call("set_follow_position", track.pos + Vector3(0.0, maxf(0.22, track.dims.y * 0.55), 0.0))
		else:
			camera.call("set_follow_active", false)
			camera_mode_label.text = "ORBIT"
	elif camera_mode_label.text.begins_with("FOLLOW"):
		camera_mode_label.text = "ORBIT"
	follow_button.set_pressed_no_signal(selected_id > 0 and bool(camera.call("is_following")))
	_tick_ecology(delta)
	if look.preset.dof_near_gap > 0.0 or look.preset.dof_far_gap > 0.0:
		look.set_focus_distance(float(camera.get("distance")))
	look.update(world_renderer.creature_renderer.get("_interpolation"))
	if canopy_gi != null:
		var sun_y := look.sun_direction(look.solar_phase).y
		if canopy_gi.update_from_sim(sim_controller, sun_y):
			_sync_canopy_gi_targets()
	if meadow != null and meadow.visible:
		meadow.follow(camera.global_position)
	_update_runtime_controls()
	_maybe_schedule_screenshot()

func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventKey and event.pressed and not event.echo:
		match event.keycode:
			KEY_SPACE:
				sim_controller.set("paused", not bool(sim_controller.get("paused")))
				_update_runtime_controls()
			KEY_PERIOD:
				sim_controller.set("paused", true)
				sim_controller.call("step_once")
				_update_runtime_controls()
			KEY_F3:
				developer_overlay = not developer_overlay
				var panel: Control = developer_label.get_meta("panel")
				panel.visible = developer_overlay
			KEY_R:
				camera.call("set_orbit_mode")
				camera_mode_label.text = "ORBIT"
			KEY_T:
				camera.call("set_topographic_mode")
				camera_mode_label.text = "TOPOGRAPHIC"
			KEY_HOME:
				camera.call("reset_frame")
				camera_mode_label.text = "ORBIT"
			KEY_F:
				_toggle_follow()
			KEY_O:
				world_renderer.scent_overlay.toggle()
			KEY_H:
				hud_layer.visible = not hud_layer.visible
			KEY_TAB:
				ecology_details.visible = not ecology_details.visible
				ecology_timer = 0.0
			KEY_BRACKETLEFT:
				_set_speed_index(int(sim_controller.get("speed_index")) - 1)
			KEY_BRACKETRIGHT:
				_set_speed_index(int(sim_controller.get("speed_index")) + 1)
			KEY_1, KEY_2, KEY_3, KEY_4, KEY_5:
				_set_speed_index(int(event.keycode - KEY_1))
	elif event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
		_pick_entity(event.position)

func _build_static_world_once() -> void:
	world_renderer.call("set_biomes", sim_controller.call("get_static_biomes"))
	var terrain: Dictionary = sim_controller.call("get_static_terrain")
	var water: Dictionary = sim_controller.call("get_static_water")
	camera.call("set_water_level", float(water.get("water_level", -1000.0)))
	_apply_static_world(terrain, water)
	var mapWidth: float = float(terrain.get("width", 96)) * float(terrain.get("cell_size", 1.25))
	var mapHeight: float = float(terrain.get("height", 96)) * float(terrain.get("cell_size", 1.25))
	var mapCenter := Vector3(mapWidth * 0.5, 0.0, mapHeight * 0.5)
	camera.global_position = mapCenter + Vector3(0.0, 34.0, 42.0)
	camera.look_at(mapCenter, Vector3.UP)

func _consume_latest_snapshot() -> void:
	var start_usec := Time.get_ticks_usec()
	if not bool(sim_controller.call("poll_render_snapshot")):
		return
	if not static_ready:
		_apply_static_world(sim_controller.call("get_static_terrain"), sim_controller.call("get_static_water"))
	var creature_state: Dictionary = sim_controller.call(
		"get_creature_motion_state",
		MAX_VISIBLE_CREATURES
	)
	var tick := int(creature_state.get("tick_count", 0))
	if tick < flora_tick or tick - flora_tick >= FLORA_REFRESH_TICKS:
		flora_tick = tick
		world_renderer.apply_flora_state(_flora_state())
		if meadow != null and meadow.visible:
			meadow.apply_landscape(world_renderer)
	world_renderer.call("apply_dynamic_buffers", creature_state)
	latest_creature_state = creature_state
	if world_renderer.island_section != null:
		var soil: Dictionary = sim_controller.call("get_soil_section")
		world_renderer.island_section.apply_soil(soil)
	world_renderer.scent_overlay.apply(sim_controller.call("get_scent_overlay"))
	if sim_controller.has_method("get_carcass_state"):
		world_renderer.apply_carcass_state(sim_controller.call("get_carcass_state"))
	var hud: Dictionary = sim_controller.call("get_current_render_hud")
	look.apply_hud(hud)
	look.set_world_floor(float(world_renderer.get("skirtTop")))
	_update_hud(hud)
	var elapsed_ms := float(Time.get_ticks_usec() - start_usec) / 1000.0
	consume_ms_sum += elapsed_ms
	consume_ms_max = maxf(consume_ms_max, elapsed_ms)
	consume_samples.push_back(elapsed_ms)
	if consume_samples.size() > 240:
		consume_ms_sum -= consume_samples.pop_front()

func _create_hud() -> void:
	var layer := CanvasLayer.new()
	layer.name = "HudLayer"
	add_child(layer)
	hud_layer = layer

	var stats_panel := _make_panel("WorldStatsPanel", Vector2(16.0, 16.0), Vector2(306.0, 0.0))
	layer.add_child(stats_panel)
	var stats_box := VBoxContainer.new()
	stats_box.add_theme_constant_override("separation", 4)
	stats_panel.add_child(stats_box)
	stats_box.add_child(_make_title("FIELD REGISTER"))
	stats_label = Label.new()
	stats_label.add_theme_font_size_override("font_size", 14)
	stats_label.add_theme_color_override("font_color", Color(0.86, 0.91, 0.90, 1.0))
	stats_label.text = "Awaiting first world snapshot"
	stats_box.add_child(stats_label)
	stats_box.add_child(HSeparator.new())
	stats_box.add_child(_make_title("ECOLOGY  ·  TAB"))
	ecology_label = Label.new()
	ecology_label.add_theme_font_size_override("font_size", 12)
	ecology_label.text = "Counting creatures"
	stats_box.add_child(ecology_label)
	ecology_details = VBoxContainer.new()
	ecology_details.add_theme_constant_override("separation", 2)
	ecology_details.visible = false
	stats_box.add_child(ecology_details)
	for i in ECOLOGY_TOP_SPECIES:
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 8)
		var swatch := ColorRect.new()
		swatch.custom_minimum_size = Vector2(12.0, 12.0)
		swatch.size_flags_vertical = Control.SIZE_SHRINK_CENTER
		row.add_child(swatch)
		var label := Label.new()
		label.add_theme_font_size_override("font_size", 12)
		row.add_child(label)
		ecology_details.add_child(row)
		ecology_swatches.append(swatch)
		ecology_rows.append(label)

	var status_panel := PanelContainer.new()
	status_panel.name = "StatusPanel"
	status_panel.set_anchors_preset(Control.PRESET_TOP_RIGHT)
	status_panel.offset_left = -264.0
	status_panel.offset_top = 16.0
	status_panel.offset_right = -16.0
	status_panel.offset_bottom = 104.0
	status_panel.add_theme_stylebox_override("panel", _panel_style(Color(0.035, 0.075, 0.09, 0.90), Color(0.40, 0.62, 0.60, 0.40)))
	layer.add_child(status_panel)
	var status_box := VBoxContainer.new()
	status_box.add_theme_constant_override("separation", 4)
	status_panel.add_child(status_box)
	status_box.add_child(_make_title("CAMERA / SESSION"))
	camera_mode_label = Label.new()
	camera_mode_label.add_theme_font_size_override("font_size", 13)
	camera_mode_label.text = "ORBIT"
	status_box.add_child(camera_mode_label)
	status_label = Label.new()
	status_label.add_theme_font_size_override("font_size", 12)
	status_label.text = "WORLD  ·  STARTING"
	status_box.add_child(status_label)

	# Bottom-right column: the brain panel stacks above the organism card as either grows.
	var inspector_column := VBoxContainer.new()
	inspector_column.name = "InspectorColumn"
	inspector_column.set_anchors_preset(Control.PRESET_BOTTOM_RIGHT)
	inspector_column.grow_horizontal = Control.GROW_DIRECTION_BEGIN
	inspector_column.grow_vertical = Control.GROW_DIRECTION_BEGIN
	inspector_column.offset_left = -292.0
	inspector_column.offset_top = -92.0
	inspector_column.offset_right = -16.0
	inspector_column.offset_bottom = -92.0
	inspector_column.add_theme_constant_override("separation", 12)
	inspector_column.mouse_filter = Control.MOUSE_FILTER_IGNORE
	layer.add_child(inspector_column)

	brain_panel = BrainInspectorPanelScript.new()
	brain_panel.name = "BrainInspectorPanel"
	brain_panel.add_theme_stylebox_override("panel", _panel_style(Color(0.035, 0.075, 0.09, 0.92), Color(0.40, 0.62, 0.60, 0.48)))
	inspector_column.add_child(brain_panel)
	brain_panel.setup(sim_controller, _make_title("NEURAL ACTIVITY"))

	var selection_panel := PanelContainer.new()
	selection_panel.name = "SelectionPanel"
	selection_panel.add_theme_stylebox_override("panel", _panel_style(Color(0.035, 0.075, 0.09, 0.92), Color(0.73, 0.57, 0.30, 0.65)))
	inspector_column.add_child(selection_panel)
	var selection_box := VBoxContainer.new()
	selection_box.add_theme_constant_override("separation", 3)
	selection_panel.add_child(selection_box)
	selection_box.add_child(_make_title("ORGANISM INSPECTION"))
	selection_label = Label.new()
	selection_label.add_theme_font_size_override("font_size", 12)
	selection_label.text = "Click a creature to inspect it"
	selection_box.add_child(selection_label)
	selection_details = VBoxContainer.new()
	selection_details.add_theme_constant_override("separation", 3)
	selection_details.visible = false
	selection_box.add_child(selection_details)
	selection_diet_label = Label.new()
	selection_diet_label.add_theme_font_size_override("font_size", 12)
	selection_details.add_child(selection_diet_label)
	energy_bar = _make_meter(selection_details, Color(0.93, 0.76, 0.36))
	health_bar = _make_meter(selection_details, Color(0.50, 0.80, 0.62))
	selection_detail_label = Label.new()
	selection_detail_label.add_theme_font_size_override("font_size", 12)
	selection_details.add_child(selection_detail_label)
	follow_button = Button.new()
	follow_button.text = "FOLLOW  (F)"
	follow_button.toggle_mode = true
	follow_button.focus_mode = Control.FOCUS_NONE
	follow_button.custom_minimum_size = Vector2(0.0, 28.0)
	follow_button.add_theme_font_size_override("font_size", 12)
	_style_toggle(follow_button)
	follow_button.pressed.connect(_toggle_follow)
	selection_details.add_child(follow_button)

	var bottom_panel := PanelContainer.new()
	bottom_panel.name = "ControlBar"
	bottom_panel.set_anchors_preset(Control.PRESET_CENTER_BOTTOM)
	bottom_panel.grow_horizontal = Control.GROW_DIRECTION_BOTH
	bottom_panel.offset_left = -470.0
	bottom_panel.offset_top = -78.0
	bottom_panel.offset_right = 470.0
	bottom_panel.offset_bottom = -18.0
	bottom_panel.add_theme_stylebox_override("panel", _panel_style(Color(0.035, 0.075, 0.09, 0.94), Color(0.40, 0.62, 0.60, 0.48)))
	layer.add_child(bottom_panel)
	var controls := HBoxContainer.new()
	controls.alignment = BoxContainer.ALIGNMENT_CENTER
	controls.add_theme_constant_override("separation", 8)
	bottom_panel.add_child(controls)
	pause_button = Button.new()
	pause_button.custom_minimum_size = Vector2(104.0, 34.0)
	pause_button.toggle_mode = true
	pause_button.focus_mode = Control.FOCUS_NONE
	pause_button.pressed.connect(_on_pause_pressed)
	controls.add_child(pause_button)
	step_button = Button.new()
	step_button.text = "STEP  ·"
	step_button.custom_minimum_size = Vector2(92.0, 34.0)
	step_button.focus_mode = Control.FOCUS_NONE
	step_button.pressed.connect(_on_step_pressed)
	controls.add_child(step_button)
	controls.add_child(VSeparator.new())
	var speeds := HBoxContainer.new()
	speeds.add_theme_constant_override("separation", 3)
	controls.add_child(speeds)
	for i in SimControllerScript.SPEED_PRESETS.size():
		var speed_button := Button.new()
		speed_button.text = "%s×" % String.num(SimControllerScript.SPEED_PRESETS[i])
		speed_button.tooltip_text = "Simulation speed (%d, [ slower, ] faster)" % (i + 1)
		speed_button.toggle_mode = true
		speed_button.focus_mode = Control.FOCUS_NONE
		speed_button.custom_minimum_size = Vector2(44.0, 34.0)
		speed_button.add_theme_font_size_override("font_size", 12)
		_style_toggle(speed_button)
		speed_button.pressed.connect(_set_speed_index.bind(i))
		speeds.add_child(speed_button)
		speed_buttons.append(speed_button)
	controls.add_child(VSeparator.new())
	var hint := Label.new()
	hint.text = "WASD move · Q/E turn · RMB orbit · MMB pan · Scroll zoom · Shift fast\nF follow · [ ] or 1-5 speed · Tab ecology · H hide HUD"
	hint.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	hint.add_theme_font_size_override("font_size", 11)
	controls.add_child(hint)

	var developer_panel := PanelContainer.new()
	developer_panel.name = "DeveloperPanel"
	developer_panel.set_anchors_preset(Control.PRESET_BOTTOM_LEFT)
	developer_panel.offset_left = 16.0
	developer_panel.offset_top = -116.0
	developer_panel.offset_right = 326.0
	developer_panel.offset_bottom = -18.0
	developer_panel.visible = false
	developer_panel.add_theme_stylebox_override("panel", _panel_style(Color(0.03, 0.04, 0.05, 0.92), Color(0.8, 0.5, 0.25, 0.65)))
	layer.add_child(developer_panel)
	developer_label = Label.new()
	developer_label.add_theme_font_size_override("font_size", 12)
	developer_label.text = "F3 PERFORMANCE"
	developer_panel.add_child(developer_label)
	developer_label.set_meta("panel", developer_panel)
	_update_runtime_controls()

## A labelled 0..1 meter row; the caption Label is kept as the bar's "label" meta.
func _make_meter(parent: Container, fill: Color) -> ProgressBar:
	var row := HBoxContainer.new()
	row.add_theme_constant_override("separation", 8)
	parent.add_child(row)
	var caption := Label.new()
	caption.add_theme_font_size_override("font_size", 12)
	caption.custom_minimum_size = Vector2(112.0, 0.0)
	row.add_child(caption)
	var bar := ProgressBar.new()
	bar.min_value = 0.0
	bar.max_value = 1.0
	bar.step = 0.001
	bar.show_percentage = false
	bar.custom_minimum_size = Vector2(0.0, 7.0)
	bar.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	bar.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	var background := StyleBoxFlat.new()
	background.bg_color = Color(1.0, 1.0, 1.0, 0.10)
	background.set_corner_radius_all(3)
	var fill_style := StyleBoxFlat.new()
	fill_style.bg_color = fill
	fill_style.set_corner_radius_all(3)
	bar.add_theme_stylebox_override("background", background)
	bar.add_theme_stylebox_override("fill", fill_style)
	row.add_child(bar)
	bar.set_meta("label", caption)
	return bar

func _set_meter(bar: ProgressBar, caption: String, value: float, maximum: float) -> void:
	var fraction := clampf(value / maxf(maximum, 1e-6), 0.0, 1.0)
	bar.value = fraction
	var label: Label = bar.get_meta("label")
	label.text = "%s  %3d%%" % [caption, roundi(fraction * 100.0)]

## Pressed toggles read as the active choice: an amber fill instead of the theme's dark press.
func _style_toggle(button: Button) -> void:
	var active := _panel_style(Color(0.91, 0.75, 0.40, 0.88), ACCENT)
	active.content_margin_top = 4.0
	active.content_margin_bottom = 4.0
	active.content_margin_left = 6.0
	active.content_margin_right = 6.0
	active.set_corner_radius_all(5)
	button.add_theme_stylebox_override("pressed", active)
	button.add_theme_stylebox_override("hover_pressed", active)
	button.add_theme_color_override("font_pressed_color", Color(0.06, 0.08, 0.09, 1.0))
	button.add_theme_color_override("font_hover_pressed_color", Color(0.06, 0.08, 0.09, 1.0))

func _make_panel(panel_name: String, position: Vector2, minimum: Vector2) -> PanelContainer:
	var panel := PanelContainer.new()
	panel.name = panel_name
	panel.position = position
	panel.custom_minimum_size = minimum
	panel.add_theme_stylebox_override("panel", _panel_style(Color(0.035, 0.075, 0.09, 0.93), Color(0.40, 0.62, 0.60, 0.48)))
	return panel

func _make_title(text: String) -> Label:
	var label := Label.new()
	label.text = text
	label.add_theme_font_size_override("font_size", 12)
	label.add_theme_color_override("font_color", Color(0.91, 0.75, 0.40, 1.0))
	return label

func _panel_style(fill: Color, border: Color) -> StyleBoxFlat:
	var style := StyleBoxFlat.new()
	style.bg_color = fill
	style.border_color = border
	style.set_border_width_all(1)
	style.set_corner_radius_all(7)
	style.content_margin_left = 12.0
	style.content_margin_right = 12.0
	style.content_margin_top = 10.0
	style.content_margin_bottom = 10.0
	return style

func _apply_static_world(terrain: Dictionary, water: Dictionary) -> void:
	static_ready = world_renderer.apply_static_maps(terrain, water, camera)
	if not static_ready or DisplayServer.get_name() == "headless":
		return
	horizon_skirt = HorizonSkirtScript.new()
	world_renderer.add_child(horizon_skirt)
	horizon_skirt.build(world_renderer)
	if look.quality.living_meadow:
		meadow = LivingMeadowClipmapScript.new()
		world_renderer.add_child(meadow)
		meadow.build(world_renderer)
	_sync_canopy_gi_targets()

func _sync_canopy_gi_targets() -> void:
	if canopy_gi == null or world_renderer == null:
		return
	canopy_gi.register_materials(world_renderer.collect_gi_materials())
	if meadow != null:
		canopy_gi.register_material(meadow.get_material())
		meadow.set_herb_cover(canopy_gi.herb_cover_tex, canopy_gi.world_size)

## PlantMorphologyV3 rows (11 texels) and the landscape fields.
func _flora_state() -> Dictionary:
	return sim_controller.call("get_flora_v3_trait_state", MAX_FLORA_ROWS)

func _update_hud(hud: Dictionary) -> void:
	var sequence := int(hud.get("snapshot_seq", 0))
	stats_label.text = "TICK       %07d\nSIM TIME   %6.1fs\nPLANTS     %7d\nCREATURES  %7d\nENERGY     %7.0f / %7.0f\nSIM STEP   %6.2f ms" % [
		int(hud.get("tick_count", 0)),
		float(hud.get("sim_time", 0.0)),
		int(hud.get("plant_count", 0)),
		int(hud.get("creature_count", 0)),
		float(hud.get("total_plant_energy", 0.0)),
		float(hud.get("total_creature_energy", 0.0)),
		float(hud.get("latest_frame_ms", 0.0))
	]
	status_label.text = "WORLD  ·  %s   SNAPSHOT  #%d   ·   %s×" % ["READY" if static_ready else "LOADING", sequence, String.num(float(sim_controller.call("speed_multiplier")))]

func _update_runtime_controls() -> void:
	if pause_button == null:
		return
	var paused := bool(sim_controller.get("paused"))
	pause_button.button_pressed = paused
	pause_button.text = "PLAY  >" if paused else "PAUSE  ||"
	var speed_index := int(sim_controller.get("speed_index"))
	for i in speed_buttons.size():
		speed_buttons[i].set_pressed_no_signal(i == speed_index)

func _set_speed_index(index: int) -> void:
	sim_controller.call("set_speed_index", index)
	_update_runtime_controls()

func _toggle_follow() -> void:
	if selected_id <= 0 or not world_renderer.creature_renderer.tracks.has(selected_id):
		follow_button.set_pressed_no_signal(false)
		return
	var next_follow := not bool(camera.call("is_following"))
	camera.call("set_follow_active", next_follow)
	camera_mode_label.text = "FOLLOW #%d" % selected_id if next_follow else "ORBIT"
	follow_button.set_pressed_no_signal(next_follow)

func _on_pause_pressed() -> void:
	sim_controller.set("paused", not bool(sim_controller.get("paused")))
	_update_runtime_controls()

func _on_step_pressed() -> void:
	sim_controller.set("paused", true)
	sim_controller.call("step_once")
	_update_runtime_controls()

func _pick_entity(screen_position: Vector2) -> void:
	var origin := camera.project_ray_origin(screen_position)
	var direction := camera.project_ray_normal(screen_position).normalized()
	var picked_id := int(sim_controller.call("pick_nearest", origin, direction, 1000.0))
	if picked_id <= 0:
		# ProductRuntime disables synchronous pick_nearest; pick directly against interpolated tracks.
		var best_t := 1000.0
		for id: int in world_renderer.creature_renderer.tracks:
			var track: Variant = world_renderer.creature_renderer.tracks[id]
			var center: Vector3 = track.pos + Vector3(0.0, maxf(0.18, track.dims.y * 0.5), 0.0)
			var radius: float = maxf(0.32, maxf(track.dims.x, track.dims.y) * 0.72)
			var oc: Vector3 = center - origin
			var proj: float = oc.dot(direction)
			if proj <= 0.0 or proj >= best_t:
				continue
			var dist_sq: float = oc.length_squared() - proj * proj
			if dist_sq <= radius * radius:
				best_t = proj
				picked_id = id
	if picked_id <= 0:
		return
	selected_id = picked_id
	selection_label.text = "STABLE ID  %d\nInspection pending" % selected_id
	selection_details.visible = false
	_refresh_inspection()

func _tick_inspection(delta: float) -> void:
	if selected_id <= 0:
		return
	inspect_timer -= delta
	if inspect_timer <= 0.0:
		_refresh_inspection()

## Inspection is asynchronous in the product runtime: a pending answer is retried shortly.
func _refresh_inspection() -> void:
	inspect_timer = INSPECT_INTERVAL
	var inspection: Dictionary = sim_controller.call("inspect_entity", selected_id)
	if bool(inspection.get("pending", false)):
		inspect_timer = INSPECT_RETRY
		return
	if not bool(inspection.get("found", false)):
		selection_label.text = "STABLE ID  %d\nNo longer alive" % selected_id
		selected_id = 0
		selection_details.visible = false
		if bool(camera.call("is_following")):
			camera.call("set_follow_active", false)
			camera_mode_label.text = "ORBIT"
		brain_panel.refresh(0)
		return
	_show_creature_card(inspection)
	if not brain_panel.refresh(selected_id):
		inspect_timer = INSPECT_RETRY

func _show_creature_card(inspection: Dictionary) -> void:
	var name_text := String(inspection.get("name", ""))
	selection_label.text = "#%d%s   ·   SPECIES %d" % [
		selected_id,
		"  %s" % name_text if not name_text.is_empty() else "",
		int(inspection.get("species_id", 0))
	]
	var diet := int(inspection.get("diet", 0))
	var lineage: Array[String] = [DIET_NAMES[diet] if diet >= 0 and diet < DIET_NAMES.size() else "DIET %d" % diet]
	if inspection.has("generation"):
		lineage.append("GEN %d" % int(inspection["generation"]))
	if inspection.has("offspring_count"):
		lineage.append("%d OFFSPRING" % int(inspection["offspring_count"]))
	selection_diet_label.text = "   ·   ".join(lineage)
	selection_diet_label.add_theme_color_override("font_color", DIET_COLORS[diet] if diet >= 0 and diet < DIET_COLORS.size() else ACCENT)
	_set_meter(energy_bar, "ENERGY", float(inspection.get("energy", 0.0)), float(inspection.get("max_energy", 0.0)))
	_set_meter(health_bar, "HEALTH", float(inspection.get("health", 0.0)), float(inspection.get("max_health", 0.0)))
	var age_text := "AGE %.0f s" % float(inspection.get("age", 0.0))
	if float(inspection.get("max_age", 0.0)) > 0.0:
		age_text += " / %.0f s" % float(inspection["max_age"])
	var track: Variant = world_renderer.creature_renderer.tracks.get(selected_id)
	if track != null:
		age_text += "   ·   BODY %.2f × %.2f m" % [track.dims.x, track.dims.y]
	selection_detail_label.text = age_text
	selection_details.visible = true

## Live counts from the creature rows already received for rendering (no extra snapshot
## traffic): diet split, species, distinct body architectures (segment count, leg pairs and
## which segments carry legs) and the most populous species with the coat their mean genome
## colour maps to. Rows are scanned ECOLOGY_ROWS_PER_FRAME at a time so large populations
## never cost a frame hitch.
class EcologyScan:
	var rows: PackedFloat32Array
	var stride := 0
	var count := 0
	var next := 0
	var carnivores := 0
	var members: Dictionary[int, int] = {}
	var carnivore_members: Dictionary[int, int] = {}
	var rgb_sum: Dictionary[int, Vector3] = {}
	var plans: Dictionary[int, bool] = {}

func _tick_ecology(delta: float) -> void:
	if not hud_layer.visible:
		return
	if ecology_scan == null:
		ecology_timer -= delta
		if ecology_timer > 0.0 or latest_creature_state.is_empty():
			return
		ecology_timer = ECOLOGY_INTERVAL
		ecology_scan = EcologyScan.new()
		ecology_scan.rows = latest_creature_state["state"]
		ecology_scan.stride = int(latest_creature_state["stride"])
		ecology_scan.count = PackedInt64Array(latest_creature_state["ids"]).size()
		if ecology_scan.stride <= ROW_GENOME_RGB + 2 or ecology_scan.rows.size() < ecology_scan.count * ecology_scan.stride:
			ecology_scan = null
			return
	var scan := ecology_scan
	var has_plans := scan.stride >= PLAN_ROW_STRIDE
	var rows := scan.rows
	var end := mini(scan.count, scan.next + ECOLOGY_ROWS_PER_FRAME)
	for i in range(scan.next, end):
		var base := i * scan.stride
		var species := int(rows[base + ROW_SPECIES])
		if int(rows[base + ROW_DIET]) == 1:
			scan.carnivores += 1
			scan.carnivore_members[species] = int(scan.carnivore_members.get(species, 0)) + 1
		scan.members[species] = int(scan.members.get(species, 0)) + 1
		var rgb: Vector3 = scan.rgb_sum.get(species, Vector3.ZERO)
		scan.rgb_sum[species] = rgb + Vector3(rows[base + ROW_GENOME_RGB], rows[base + ROW_GENOME_RGB + 1], rows[base + ROW_GENOME_RGB + 2])
		if has_plans:
			var key := int(rows[base + ROW_SEGMENT_COUNT]) | (int(rows[base + ROW_LEG_PAIRS]) << 4)
			for segment in 8:
				if rows[base + ROW_SEGMENTS + SEGMENT_FIELDS * segment + 4] > 0.5:
					key |= 1 << (8 + segment)
			scan.plans[key] = true
	scan.next = end
	if scan.next >= scan.count:
		_show_ecology(scan, has_plans)
		ecology_scan = null

func _show_ecology(scan: EcologyScan, has_plans: bool) -> void:
	ecology_label.text = "CREATURES %d   HERB %d   CARN %d\nSPECIES %d   BODY PLANS %s" % [
		scan.count, scan.count - scan.carnivores, scan.carnivores, scan.members.size(),
		str(scan.plans.size()) if has_plans else "—"
	]
	var members := scan.members
	var ranked: Array[int] = []
	ranked.assign(members.keys())
	ranked.sort_custom(func(a: int, b: int) -> bool:
		return members[a] > members[b] or (members[a] == members[b] and a < b))
	for i in ecology_rows.size():
		var shown := i < ranked.size()
		(ecology_rows[i].get_parent() as Control).visible = shown
		if not shown:
			continue
		var species: int = ranked[i]
		var population: int = members[species]
		var mean: Vector3 = scan.rgb_sum[species] / float(population)
		ecology_swatches[i].color = Morphology.pigment_for(Color(clampf(mean.x, 0.0, 1.0), clampf(mean.y, 0.0, 1.0), clampf(mean.z, 0.0, 1.0)))
		var carnivore_share := float(int(scan.carnivore_members.get(species, 0))) / float(population)
		ecology_rows[i].text = "SP %-5d %5d   %3d%%   %s" % [
			species, population, roundi(100.0 * float(population) / maxf(1.0, float(scan.count))),
			"CARN" if carnivore_share >= 0.5 else "HERB"
		]

func _configure_perf_probe() -> void:
	var interval_text := OS.get_environment("EVOL_VIEWER_PERF_LOG_INTERVAL")
	if interval_text.length() > 0 and interval_text.is_valid_float():
		perf_log_interval = maxf(0.1, interval_text.to_float())
	var duration_text := OS.get_environment("EVOL_VIEWER_PERF_SECONDS")
	if duration_text.length() > 0 and duration_text.is_valid_float():
		perf_duration = maxf(0.0, duration_text.to_float())
	screenshot_path = OS.get_environment("EVOL_VIEWER_SCREENSHOT")
	var delay_text := OS.get_environment("EVOL_VIEWER_SCREENSHOT_DELAY")
	if delay_text.is_valid_float():
		screenshot_delay = maxf(0.0, delay_text.to_float())
	if screenshot_path.begins_with("res://"):
		screenshot_path = ProjectSettings.globalize_path(screenshot_path)

func _record_frame_time(delta: float) -> void:
	var frame_ms := delta * 1000.0
	perf_elapsed += delta
	perf_timer += delta
	perf_frames += 1
	perf_frame_ms_sum += frame_ms
	perf_frame_ms_max = maxf(perf_frame_ms_max, frame_ms)
	if perf_timer >= perf_log_interval:
		var average_ms := perf_frame_ms_sum / maxf(1.0, float(perf_frames))
		var fps := 1000.0 / maxf(0.001, average_ms)
		var consume_average := consume_ms_sum / maxf(1.0, float(consume_samples.size()))
		print("[VIEWER_PERF] elapsed=%.2fs fps_avg=%.1f frame_ms_avg=%.2f frame_ms_max=%.2f snapshot_consume_ms_avg=%.3f snapshot_consume_ms_p95=%.3f snapshot_consume_ms_max=%.3f engine_fps=%d" % [
			perf_elapsed,
			fps,
			average_ms,
			perf_frame_ms_max,
			consume_average,
			_p95(consume_samples),
			consume_ms_max,
			Engine.get_frames_per_second()
		])
		if developer_overlay:
			var plan_count: int = world_renderer.creature_renderer._plan_buckets.size()
			var plan_kb: float = float(world_renderer.creature_renderer._resident_plan_bytes) / 1024.0
			developer_label.text = "F3 PERFORMANCE\nFPS     %6.1f\nFRAME   %6.2f ms\nSNAPSHOT %6.3f ms p95\nPLANS   %d (%.0f KB)" % [fps, average_ms, _p95(consume_samples), plan_count, plan_kb]
		perf_timer = 0.0
		perf_frames = 0
		perf_frame_ms_sum = 0.0
		perf_frame_ms_max = 0.0
		consume_ms_sum = 0.0
		consume_ms_max = 0.0
		consume_samples.clear()
	if perf_duration > 0.0 and perf_elapsed >= perf_duration:
		get_tree().quit()

func _maybe_schedule_screenshot() -> void:
	if screenshot_path.is_empty() or screenshot_armed or screenshot_captured or perf_elapsed < screenshot_delay:
		return
	screenshot_armed = true
	RenderingServer.frame_post_draw.connect(_capture_screenshot, CONNECT_ONE_SHOT)

func _capture_screenshot() -> void:
	screenshot_captured = true
	var image := get_viewport().get_texture().get_image()
	if image == null:
		push_error("EVOL_VIEWER_SCREENSHOT could not read the viewport")
		return
	var parent_dir := screenshot_path.get_base_dir()
	if not parent_dir.is_empty():
		DirAccess.make_dir_recursive_absolute(parent_dir)
	var error := image.save_png(screenshot_path)
	if error == OK:
		print("[VIEWER_SCREENSHOT] path=%s size=%dx%d" % [screenshot_path, image.get_width(), image.get_height()])
	else:
		push_error("EVOL_VIEWER_SCREENSHOT failed with error %d" % error)

func _p95(values: Array[float]) -> float:
	if values.is_empty():
		return 0.0
	var sorted := values.duplicate()
	sorted.sort()
	var index := clampi(int(floor(float(sorted.size() - 1) * 0.95)), 0, sorted.size() - 1)
	return float(sorted[index])
