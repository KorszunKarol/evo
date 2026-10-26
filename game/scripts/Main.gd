extends Node3D

const DEFAULT_PERF_LOG_INTERVAL := 1.0
const MAX_VISIBLE_PLANTS := 30000
const MAX_VISIBLE_CREATURES := 12000
const SCREENSHOT_DELAY := 3.0
const WorldRendererScript := preload("res://scripts/WorldRenderer.gd")
const MinimapScript := preload("res://scripts/Minimap.gd")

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
var screenshot_schedule: Array[float] = []
var screenshot_index := 0
var screenshot_armed := false
var developer_overlay := false
var selected_id: int = 0

var world_renderer: Node3D
var stats_label: Label
var status_label: Label
var developer_label: Label
var selection_label: Label
var pause_button: Button
var step_button: Button
var camera_mode_label: Label
var event_label: Label
var minimap: Control

func _ready() -> void:
	_configure_perf_probe()
	_setup_showcase_lighting()
	world_renderer = WorldRendererScript.new()
	world_renderer.name = "WorldRenderer"
	world_root.add_child(world_renderer)
	world_renderer.setup()
	_create_hud()
	sim_controller.call("reset_product_sim")
	_build_static_world_once()

func _setup_showcase_lighting() -> void:
	var sun := DirectionalLight3D.new()
	sun.name = "ShowcaseSun"
	sun.rotation_degrees = Vector3(-48.0, -28.0, 0.0)
	sun.light_color = Color(1.0, 0.86, 0.68)
	sun.light_energy = 1.25
	sun.shadow_enabled = true
	add_child(sun)
	var environment := WorldEnvironment.new()
	environment.name = "ShowcaseAtmosphere"
	var resource := Environment.new()
	resource.background_mode = Environment.BG_COLOR
	resource.background_color = Color(0.34, 0.48, 0.53)
	resource.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	resource.ambient_light_color = Color(0.48, 0.62, 0.68)
	resource.ambient_light_energy = 0.55
	resource.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	resource.glow_enabled = false
	resource.fog_enabled = true
	resource.fog_light_color = Color(0.52, 0.64, 0.66)
	resource.fog_light_energy = 0.35
	resource.fog_density = 0.006
	resource.fog_height = 7.0
	resource.fog_height_density = 0.018
	environment.environment = resource
	add_child(environment)

func _process(delta: float) -> void:
	_record_frame_time(delta)
	sim_controller.call("update_product_runtime")
	_consume_latest_snapshot()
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
	elif event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
			_pick_entity(event.position)

func _build_static_world_once() -> void:
	var biomes: Dictionary = sim_controller.call("get_static_biomes")
	world_renderer.call("set_biomes", biomes)
	var terrain: Dictionary = sim_controller.call("get_static_terrain")
	static_ready = bool(world_renderer.call(
		"apply_static_maps",
		terrain,
		sim_controller.call("get_static_water"),
		camera
	))
	var mapWidth: float = float(terrain.get("width", 96)) * float(terrain.get("cell_size", 1.25))
	var mapHeight: float = float(terrain.get("height", 96)) * float(terrain.get("cell_size", 1.25))
	var mapCenter := Vector3(mapWidth * 0.5, 0.0, mapHeight * 0.5)
	camera.global_position = mapCenter + Vector3(0.0, 34.0, 42.0)
	camera.look_at(mapCenter, Vector3.UP)
	if is_instance_valid(minimap):
		minimap.call("set_map_data", terrain, biomes)

func _consume_latest_snapshot() -> void:
	var start_usec := Time.get_ticks_usec()
	if not bool(sim_controller.call("poll_render_snapshot")):
		return
	if not static_ready:
		static_ready = bool(world_renderer.call(
			"apply_static_maps",
			sim_controller.call("get_static_terrain"),
			sim_controller.call("get_static_water"),
			camera
		))
	var plant_buffer: PackedFloat32Array = sim_controller.call(
		"build_plant_multimesh_buffer",
		MAX_VISIBLE_PLANTS
	)
	var creature_buffer: PackedFloat32Array = sim_controller.call(
		"build_creature_multimesh_buffer",
		MAX_VISIBLE_CREATURES
	)
	var snapshot_diff: Dictionary = sim_controller.call("get_current_snapshot_diff")
	world_renderer.call("apply_dynamic_buffers", plant_buffer, creature_buffer, snapshot_diff)
	if is_instance_valid(minimap):
		minimap.call("set_entity_buffers", plant_buffer, creature_buffer)
	_update_event_feed(snapshot_diff)
	_update_hud(sim_controller.call("get_current_render_hud"))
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

	var selection_panel := PanelContainer.new()
	selection_panel.name = "SelectionPanel"
	selection_panel.set_anchors_preset(Control.PRESET_BOTTOM_RIGHT)
	selection_panel.offset_left = -292.0
	selection_panel.offset_top = -176.0
	selection_panel.offset_right = -16.0
	selection_panel.offset_bottom = -82.0
	selection_panel.add_theme_stylebox_override("panel", _panel_style(Color(0.035, 0.075, 0.09, 0.92), Color(0.73, 0.57, 0.30, 0.65)))
	layer.add_child(selection_panel)
	var event_panel := _make_panel("EventFeed", Vector2(16.0, 148.0), Vector2(306.0, 0.0))
	layer.add_child(event_panel)
	var event_box := VBoxContainer.new()
	event_box.add_theme_constant_override("separation", 3)
	event_panel.add_child(event_box)
	event_box.add_child(_make_title("RECENT FIELD EVENTS"))
	event_label = Label.new()
	event_label.add_theme_font_size_override("font_size", 11)
	event_label.text = "No recent events"
	event_box.add_child(event_label)
	minimap = MinimapScript.new()
	minimap.name = "Minimap"
	minimap.set_anchors_preset(Control.PRESET_TOP_RIGHT)
	minimap.position = Vector2(-208.0, 120.0)
	layer.add_child(minimap)
	minimap.setup(120.0, 120.0, camera)
	var selection_box := VBoxContainer.new()
	selection_box.add_theme_constant_override("separation", 3)
	selection_panel.add_child(selection_box)
	selection_box.add_child(_make_title("ORGANISM INSPECTION"))
	selection_label = Label.new()
	selection_label.add_theme_font_size_override("font_size", 12)
	selection_label.text = "Click a creature to inspect its stable identity"
	selection_box.add_child(selection_label)

	var bottom_panel := PanelContainer.new()
	bottom_panel.name = "ControlBar"
	bottom_panel.set_anchors_preset(Control.PRESET_CENTER_BOTTOM)
	bottom_panel.offset_left = -224.0
	bottom_panel.offset_top = -70.0
	bottom_panel.offset_right = 224.0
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
	pause_button.pressed.connect(_on_pause_pressed)
	controls.add_child(pause_button)
	step_button = Button.new()
	step_button.text = "STEP  ·"
	step_button.custom_minimum_size = Vector2(92.0, 34.0)
	step_button.pressed.connect(_on_step_pressed)
	controls.add_child(step_button)
	var hint := Label.new()
	hint.text = "R orbit   T topographic   Home reset"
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
	status_label.text = "WORLD  ·  %s   SNAPSHOT  #%d" % ["READY" if static_ready else "LOADING", sequence]

func _update_event_feed(diff: Dictionary) -> void:
	if event_label == null:
		return
	var births := int(diff.get("spawned_creatures", PackedInt64Array()).size())
	var deaths := int(diff.get("removed_creatures", PackedInt64Array()).size())
	var plant_births := int(diff.get("spawned_plants", PackedInt64Array()).size())
	if births == 0 and deaths == 0 and plant_births == 0:
		return
	event_label.text = "CREATURES  +%d / -%d\nPLANTS     +%d" % [births, deaths, plant_births]

func _update_runtime_controls() -> void:
	if pause_button == null:
		return
	var paused: bool = sim_controller.get("paused") == true
	pause_button.button_pressed = paused
	pause_button.text = "PLAY  >" if paused else "PAUSE  ||"

func _on_pause_pressed() -> void:
	sim_controller.set("paused", not bool(sim_controller.get("paused")))
	_update_runtime_controls()

func _on_step_pressed() -> void:
	sim_controller.set("paused", true)
	sim_controller.call("step_once")
	_update_runtime_controls()

func _pick_entity(screen_position: Vector2) -> void:
	var origin := camera.project_ray_origin(screen_position)
	var direction := camera.project_ray_normal(screen_position)
	var picked_id := int(sim_controller.call("pick_nearest", origin, direction, 1000.0))
	if picked_id <= 0:
		return
	selected_id = picked_id
	var inspection: Dictionary = sim_controller.call("inspect_entity", selected_id)
	if inspection.is_empty() or inspection.has("message"):
		selection_label.text = "STABLE ID  %d\nInspection pending" % selected_id
		return
	selection_label.text = "STABLE ID  %d   SPECIES %d\nENERGY   %.0f / %.0f   AGE %.1fs\nHEALTH   %.0f / %.0f" % [
		selected_id,
		int(inspection.get("species_id", 0)),
		float(inspection.get("energy", 0.0)),
		float(inspection.get("max_energy", 0.0)),
		float(inspection.get("age", 0.0)),
		float(inspection.get("health", 0.0)),
		float(inspection.get("max_health", 0.0))
	]

func _configure_perf_probe() -> void:
	var interval_text := OS.get_environment("EVOL_VIEWER_PERF_LOG_INTERVAL")
	if interval_text.length() > 0 and interval_text.is_valid_float():
		perf_log_interval = maxf(0.1, interval_text.to_float())
	var duration_text := OS.get_environment("EVOL_VIEWER_PERF_SECONDS")
	if duration_text.length() > 0 and duration_text.is_valid_float():
		perf_duration = maxf(0.0, duration_text.to_float())
	screenshot_path = OS.get_environment("EVOL_VIEWER_SCREENSHOT")
	if screenshot_path.begins_with("res://"):
		screenshot_path = ProjectSettings.globalize_path(screenshot_path)
	var schedule_text := OS.get_environment("EVOL_VIEWER_SCREENSHOTS")
	if schedule_text.is_empty() and not screenshot_path.is_empty():
		schedule_text = "3"
	for token in schedule_text.split(","):
		if token.strip_edges().is_valid_float():
			screenshot_schedule.append(maxf(0.1, token.strip_edges().to_float()))
	screenshot_schedule.sort()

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
			developer_label.text = "F3 PERFORMANCE\nFPS     %6.1f\nFRAME   %6.2f ms\nSNAPSHOT %6.3f ms p95\nRENDER  GPU" % [fps, average_ms, _p95(consume_samples)]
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
	if screenshot_path.is_empty() or screenshot_armed or screenshot_index >= screenshot_schedule.size() or perf_elapsed < screenshot_schedule[screenshot_index]:
		return
	screenshot_armed = true
	RenderingServer.frame_post_draw.connect(_capture_screenshot, CONNECT_ONE_SHOT)

func _capture_screenshot() -> void:
	screenshot_index += 1
	screenshot_armed = false
	var image := get_viewport().get_texture().get_image()
	if image == null:
		push_error("EVOL_VIEWER_SCREENSHOT could not read the viewport")
		return
	var parent_dir := screenshot_path.get_base_dir()
	if not parent_dir.is_empty():
		DirAccess.make_dir_recursive_absolute(parent_dir)
	var output_path := screenshot_path
	if screenshot_schedule.size() > 1:
		output_path = "%s.%02d.png" % [screenshot_path.trim_suffix(".png"), screenshot_index]
	var error := image.save_png(output_path)
	if error == OK:
		print("[VIEWER_SCREENSHOT] path=%s elapsed=%.2f size=%dx%d" % [output_path, perf_elapsed, image.get_width(), image.get_height()])
	else:
		push_error("EVOL_VIEWER_SCREENSHOT failed with error %d" % error)

func _p95(values: Array[float]) -> float:
	if values.is_empty():
		return 0.0
	var sorted := values.duplicate()
	sorted.sort()
	var index := clampi(int(floor(float(sorted.size() - 1) * 0.95)), 0, sorted.size() - 1)
	return float(sorted[index])
