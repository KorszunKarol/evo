extends Node3D

const DEFAULT_PERF_LOG_INTERVAL := 1.0
const MAX_VISIBLE_PLANTS := 30000
const MAX_VISIBLE_CREATURES := 12000
## EVOL_VIEWER_SCREENSHOT is captured after this many seconds (EVOL_VIEWER_SCREENSHOT_DELAY).
var screenshot_delay := 3.0
const WorldRendererScript := preload("res://scripts/WorldRenderer.gd")
const LookDirectorScript := preload("res://scripts/look/LookDirector.gd")
const DIORAMA_PRESET := LookDirectorScript.DIORAMA_ISLAND
const LivingMeadowClipmapScript := preload("res://scripts/look/LivingMeadowClipmap.gd")
const HorizonSkirtScript := preload("res://scripts/look/HorizonSkirt.gd")
const CanopyGiDirectorScript := preload("res://scripts/look/CanopyGiDirector.gd")
const BrainInspectorPanelScript := preload("res://scripts/BrainInspectorPanel.gd")
## Live inspection cadence; the sim thread answers a new selection within a tick.
const INSPECT_INTERVAL := 1.0 / 6.0
const INSPECT_RETRY := 0.05
## Flora V2 commits every 30 ticks; polling every 10 snapshot ticks catches each commit
## without copying every trait row and landscape field on every frame.
const FLORA_REFRESH_TICKS := 10
## Flora V2 has two seats per cell and draws every live seat (160 x 160 cells = 51 200 rows).
const MAX_FLORA_V2_ROWS := 1 << 17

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

func _ready() -> void:
	_configure_perf_probe()
	LookDirectorScript.ensure_cloud_globals()
	world_renderer = WorldRendererScript.new()
	world_renderer.name = "WorldRenderer"
	world_root.add_child(world_renderer)
	world_renderer.setup()
	world_renderer.plant_renderer.flora_tile_packer = sim_controller
	canopy_gi = CanopyGiDirectorScript.new()
	canopy_gi.register_materials(world_renderer.collect_gi_materials())
	look = LookDirectorScript.new()
	add_child(look)
	look.setup(DIORAMA_PRESET if OS.get_environment("EVOL_FLORA_LOOK") == "diorama" else null)
	_create_hud()
	sim_controller.call("reset_product_sim")
	_build_static_world_once()
	_match_flora_look()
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
			camera.call("set_follow_position", track.pos + Vector3(0.0, 0.4, 0.0))
		else:
			camera.call("set_follow_active", false)
			camera_mode_label.text = "ORBIT"
	elif camera_mode_label.text.begins_with("FOLLOW"):
		camera_mode_label.text = "ORBIT"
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
				if selected_id > 0 and world_renderer.creature_renderer.tracks.has(selected_id):
					var next_follow := not bool(camera.call("is_following"))
					camera.call("set_follow_active", next_follow)
					camera_mode_label.text = "FOLLOW #%d" % selected_id if next_follow else "ORBIT"
			KEY_O:
				world_renderer.scent_overlay.toggle()
	elif event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
		_pick_entity(event.position)

func _build_static_world_once() -> void:
	world_renderer.call("set_biomes", sim_controller.call("get_static_biomes"))
	var terrain: Dictionary = sim_controller.call("get_static_terrain")
	var water: Dictionary = sim_controller.call("get_static_water")
	camera.call("set_water_level", float(water.get("water_level", -1000.0)))
	static_ready = bool(world_renderer.call(
		"apply_static_maps",
		terrain,
		water,
		camera
	))
	var mapWidth: float = float(terrain.get("width", 96)) * float(terrain.get("cell_size", 1.25))
	var mapHeight: float = float(terrain.get("height", 96)) * float(terrain.get("cell_size", 1.25))
	var mapCenter := Vector3(mapWidth * 0.5, 0.0, mapHeight * 0.5)
	look.set_island(Vector2(mapCenter.x, mapCenter.z), maxf(mapWidth, mapHeight))
	camera.global_position = mapCenter + Vector3(0.0, 34.0, 42.0)
	camera.look_at(mapCenter, Vector3.UP)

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
	var plant_state: Dictionary = sim_controller.call(
		"get_plant_render_state",
		MAX_VISIBLE_PLANTS
	)
	var creature_state: Dictionary = sim_controller.call(
		"get_creature_motion_state",
		MAX_VISIBLE_CREATURES
	)
	var tick := int(plant_state.get("tick_count", 0))
	if tick < flora_tick or tick - flora_tick >= FLORA_REFRESH_TICKS:
		flora_tick = tick
		var flora := _flora_state()
		world_renderer.apply_flora_state(flora)
		_match_flora_look(int(flora.get("schema_version", 0)) == 3)
		if meadow != null and meadow.visible:
			meadow.apply_landscape(world_renderer)
	world_renderer.call("apply_dynamic_buffers", plant_state, creature_state)
	if world_renderer.island_section != null:
		var soil: Dictionary = sim_controller.call("get_soil_section")
		world_renderer.island_section.apply_soil(soil)
		world_renderer.grass.apply_soil(soil)
	world_renderer.scent_overlay.apply(sim_controller.call("get_scent_overlay"))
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
	var selection_box := VBoxContainer.new()
	selection_box.add_theme_constant_override("separation", 3)
	selection_panel.add_child(selection_box)
	selection_box.add_child(_make_title("ORGANISM INSPECTION"))
	selection_label = Label.new()
	selection_label.add_theme_font_size_override("font_size", 12)
	selection_label.text = "Click a creature to inspect its stable identity"
	selection_box.add_child(selection_label)

	brain_panel = BrainInspectorPanelScript.new()
	brain_panel.name = "BrainInspectorPanel"
	brain_panel.set_anchors_preset(Control.PRESET_BOTTOM_RIGHT)
	brain_panel.grow_vertical = Control.GROW_DIRECTION_BEGIN
	brain_panel.offset_left = -292.0
	brain_panel.offset_top = -188.0
	brain_panel.offset_right = -16.0
	brain_panel.offset_bottom = -188.0
	brain_panel.add_theme_stylebox_override("panel", _panel_style(Color(0.035, 0.075, 0.09, 0.92), Color(0.40, 0.62, 0.60, 0.48)))
	layer.add_child(brain_panel)
	brain_panel.setup(sim_controller, _make_title("NEURAL ACTIVITY"))

	var bottom_panel := PanelContainer.new()
	bottom_panel.name = "ControlBar"
	bottom_panel.set_anchors_preset(Control.PRESET_CENTER_BOTTOM)
	bottom_panel.offset_left = -360.0
	bottom_panel.offset_top = -70.0
	bottom_panel.offset_right = 360.0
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
	hint.text = "WASD move · Q/E turn · RMB orbit · MMB pan · Scroll zoom · F follow · Shift fast"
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

## The Diorama preset while Diorama kits draw the plants; the default preset otherwise, unless
## EVOL_FLORA_LOOK=diorama asked for the Diorama look from the start.
func _match_flora_look(v3_rows := false) -> void:
	var diorama: bool = v3_rows or world_renderer.plant_renderer.uses_diorama() or OS.get_environment("EVOL_FLORA_LOOK") == "diorama"
	var wanted: LookPreset = DIORAMA_PRESET if diorama else LookDirectorScript.DEFAULT_PRESET
	if look.preset != wanted:
		print("[LOOK] preset=%s (diorama flora %s)" % [wanted.display_name, diorama])
		look.reapply(wanted)
		look.set_world_floor(float(world_renderer.get("skirtTop")))

	if not static_ready or DisplayServer.get_name() == "headless":
		return
	if diorama and horizon_skirt == null:
		horizon_skirt = HorizonSkirtScript.new()
		world_renderer.add_child(horizon_skirt)
		horizon_skirt.build(world_renderer)
	if horizon_skirt != null and horizon_skirt.visible != diorama:
		horizon_skirt.visible = diorama
	if diorama and meadow == null and look.quality.grass_tile_blades > 0:
		meadow = LivingMeadowClipmapScript.new()
		world_renderer.add_child(meadow)
		meadow.build(world_renderer)
		_set_legacy_grass_visible(false)
	if meadow != null and meadow.visible != diorama:
		meadow.visible = diorama
		_set_legacy_grass_visible(not diorama)
	_sync_canopy_gi_targets()

func _sync_canopy_gi_targets() -> void:
	if canopy_gi == null or world_renderer == null:
		return
	canopy_gi.register_materials(world_renderer.collect_gi_materials())
	if meadow != null:
		canopy_gi.register_material(meadow.get_material())
		meadow.set_herb_cover(canopy_gi.herb_cover_tex, canopy_gi.world_size)

func _set_legacy_grass_visible(enabled: bool) -> void:
	# The offscreen ground bake shares GrassField's tree and must remain visible.
	for child in world_renderer.grass.get_children():
		if child is MeshInstance3D and child.layers == 1:
			child.visible = enabled

## PlantMorphologyV3 rows (schema 3, 11 texels) when the extension publishes them, otherwise
## the FloraV2 rows (schema 2, 6 texels).
func _flora_state() -> Dictionary:
	if sim_controller.has_method("get_flora_v3_trait_state"):
		var v3: Dictionary = sim_controller.call("get_flora_v3_trait_state", MAX_FLORA_V2_ROWS)
		var ids: PackedInt64Array = v3.get("ids", PackedInt64Array())
		if not ids.is_empty():
			return v3
	return sim_controller.call("get_flora_trait_state", MAX_FLORA_V2_ROWS)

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

func _update_runtime_controls() -> void:
	if pause_button == null:
		return
	var paused := bool(sim_controller.get("paused"))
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
	selection_label.text = "STABLE ID  %d\nInspection pending" % selected_id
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
		brain_panel.refresh(0)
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
	if not brain_panel.refresh(selected_id):
		inspect_timer = INSPECT_RETRY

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
