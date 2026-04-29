extends Node3D

const DEFAULT_PERF_LOG_INTERVAL := 1.0
const MAX_VISIBLE_PLANTS := 30000
const MAX_VISIBLE_CREATURES := 12000
const WorldRendererScript := preload("res://scripts/WorldRenderer.gd")

@onready var sim_controller: Node = $SimController
@onready var world_root: Node3D = $World
@onready var _camera: Camera3D = $Camera3D

var _perf_timer := 0.0
var _perf_elapsed := 0.0
var _perf_frames := 0
var _perf_frame_ms_sum := 0.0
var _perf_frame_ms_max := 0.0
var _perf_log_interval := DEFAULT_PERF_LOG_INTERVAL
var _perf_duration := 0.0

var _consume_samples: Array[float] = []
var _consume_ms_sum := 0.0
var _consume_ms_max := 0.0

var _world_renderer: Node3D
var _hud_label: Label

func _ready() -> void:
	_configure_perf_probe()
	_world_renderer = WorldRendererScript.new()
	_world_renderer.name = "WorldRenderer"
	world_root.add_child(_world_renderer)
	_world_renderer.setup()
	_create_hud()
	sim_controller.call("reset_product_sim")
	_build_static_world_once()

func _process(delta: float) -> void:
	_record_frame_time(delta)
	sim_controller.call("update_product_runtime")
	_consume_latest_snapshot()

func _build_static_world_once() -> void:
	var terrain: Dictionary = sim_controller.call("get_static_terrain")
	var water: Dictionary = sim_controller.call("get_static_water")
	_world_renderer.apply_static_maps(terrain, water, _camera)

func _consume_latest_snapshot() -> void:
	var t0 := Time.get_ticks_usec()
	if not bool(sim_controller.call("poll_render_snapshot")):
		return

	var plant_buffer: PackedFloat32Array = sim_controller.call(
		"build_plant_multimesh_buffer",
		MAX_VISIBLE_PLANTS
	)
	var creature_buffer: PackedFloat32Array = sim_controller.call(
		"build_creature_multimesh_buffer",
		MAX_VISIBLE_CREATURES
	)
	var snapshot_diff: Dictionary = sim_controller.call("get_current_snapshot_diff")
	_world_renderer.apply_dynamic_buffers(plant_buffer, creature_buffer, snapshot_diff)
	_update_hud(sim_controller.call("get_current_render_hud"))

	var elapsed_ms := float(Time.get_ticks_usec() - t0) / 1000.0
	_consume_ms_sum += elapsed_ms
	_consume_ms_max = maxf(_consume_ms_max, elapsed_ms)
	_consume_samples.push_back(elapsed_ms)
	if _consume_samples.size() > 240:
		_consume_ms_sum -= _consume_samples.pop_front()

func _create_hud() -> void:
	var layer := CanvasLayer.new()
	layer.name = "HudLayer"
	add_child(layer)

	var panel := PanelContainer.new()
	panel.name = "WorldStatsPanel"
	panel.position = Vector2(16.0, 16.0)
	panel.custom_minimum_size = Vector2(300.0, 128.0)
	layer.add_child(panel)

	_hud_label = Label.new()
	_hud_label.name = "WorldStats"
	_hud_label.add_theme_font_size_override("font_size", 15)
	_hud_label.text = "Starting simulation..."
	panel.add_child(_hud_label)

func _update_hud(hud: Dictionary) -> void:
	_hud_label.text = "WORLD STATS\nTick        %d\nSim Time    %.1fs\nPlants      %d\nCreatures   %d\nPlant Energy %.0f\nCreature Energy %.0f\nSim Tick    %.2f ms" % [
		int(hud.get("tick_count", 0)),
		float(hud.get("sim_time", 0.0)),
		int(hud.get("plant_count", 0)),
		int(hud.get("creature_count", 0)),
		float(hud.get("total_plant_energy", 0.0)),
		float(hud.get("total_creature_energy", 0.0)),
		float(hud.get("latest_frame_ms", 0.0))
	]

func _configure_perf_probe() -> void:
	var interval_text := OS.get_environment("EVOL_VIEWER_PERF_LOG_INTERVAL")
	if interval_text.length() > 0 and interval_text.is_valid_float():
		_perf_log_interval = maxf(0.1, interval_text.to_float())
	var duration_text := OS.get_environment("EVOL_VIEWER_PERF_SECONDS")
	if duration_text.length() > 0 and duration_text.is_valid_float():
		_perf_duration = maxf(0.0, duration_text.to_float())

func _record_frame_time(delta: float) -> void:
	var frame_ms := delta * 1000.0
	_perf_elapsed += delta
	_perf_timer += delta
	_perf_frames += 1
	_perf_frame_ms_sum += frame_ms
	_perf_frame_ms_max = maxf(_perf_frame_ms_max, frame_ms)

	if _perf_timer >= _perf_log_interval:
		var avg_ms := _perf_frame_ms_sum / maxf(1.0, float(_perf_frames))
		var fps := 1000.0 / maxf(0.001, avg_ms)
		var consume_avg := _consume_ms_sum / maxf(1.0, float(_consume_samples.size()))
		var consume_p95 := _p95(_consume_samples)
		print("[VIEWER_PERF] elapsed=%.2fs fps_avg=%.1f frame_ms_avg=%.2f frame_ms_max=%.2f snapshot_consume_ms_avg=%.3f snapshot_consume_ms_p95=%.3f snapshot_consume_ms_max=%.3f engine_fps=%d" % [
			_perf_elapsed,
			fps,
			avg_ms,
			_perf_frame_ms_max,
			consume_avg,
			consume_p95,
			_consume_ms_max,
			Engine.get_frames_per_second()
		])
		_perf_timer = 0.0
		_perf_frames = 0
		_perf_frame_ms_sum = 0.0
		_perf_frame_ms_max = 0.0
		_consume_ms_sum = 0.0
		_consume_ms_max = 0.0
		_consume_samples.clear()

	if _perf_duration > 0.0 and _perf_elapsed >= _perf_duration:
		get_tree().quit()

func _p95(values: Array[float]) -> float:
	if values.is_empty():
		return 0.0
	var sorted := values.duplicate()
	sorted.sort()
	var index := clampi(int(floor(float(sorted.size() - 1) * 0.95)), 0, sorted.size() - 1)
	return float(sorted[index])
