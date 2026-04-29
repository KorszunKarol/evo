extends EvolutionSimNode

var paused: bool = false
var _applied_paused: bool = false

func reset_product_sim() -> void:
	var telemetry_profile := OS.get_environment("EVOL_VIEWER_TELEMETRY_PROFILE")
	if telemetry_profile.is_empty():
		telemetry_profile = "off"
	super.set_telemetry_profile(telemetry_profile)
	var scenario_name := OS.get_environment("EVOL_VIEWER_SCENARIO")
	if scenario_name.is_empty():
		scenario_name = "product_viewer"
	super.set_scenario_name(scenario_name)
	_apply_runtime_controls(true)
	var result: Dictionary = super.start_product_runtime()
	if not bool(result.get("ok", false)):
		push_error("Failed to start product runtime: %s" % String(result.get("message", "")))

func update_product_runtime() -> void:
	_apply_runtime_controls(false)

func step_once() -> void:
	super.tick_once()

func _apply_runtime_controls(force: bool) -> void:
	if force or paused != _applied_paused:
		set_paused(paused)
		_applied_paused = paused

func _exit_tree() -> void:
	super.stop_product_runtime()
