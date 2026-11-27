extends EvolutionSimNode

var paused: bool = false
var _applied_paused: bool = false

func reset_product_sim() -> void:
	_validate_extension_package()
	var telemetry_profile := OS.get_environment("EVOL_VIEWER_TELEMETRY_PROFILE")
	if telemetry_profile.is_empty():
		telemetry_profile = "off"
	super.set_telemetry_profile(telemetry_profile)
	var scenario_name := OS.get_environment("EVOL_VIEWER_SCENARIO")
	if scenario_name.is_empty():
		scenario_name = "product_viewer"
	super.set_scenario_overrides(_scenario_overrides(scenario_name))
	super.set_scenario_name(scenario_name)
	_apply_runtime_controls(true)
	var result: Dictionary = super.start_product_runtime()
	if not bool(result.get("ok", false)):
		push_error("Failed to start product runtime: %s" % String(result.get("message", "")))

## NAME=VALUE switches from EVOL_VIEWER_OVERRIDES (space separated) and user args after `--`,
## e.g. `-- EVOL_SCENT=1 EVOL_CARCASSES=1`.
func _scenario_overrides(scenario_name: String) -> PackedStringArray:
	var out := PackedStringArray()
	for item in OS.get_environment("EVOL_VIEWER_OVERRIDES").split(" ", false):
		out.append(item)
	for item in OS.get_cmdline_user_args():
		if item.contains("="):
			out.append(item)
	# Diorama renders morphology rows. Honor explicit flora choices when running probes.
	if scenario_name == "product_viewer" and not Array(out).any(func(item: String) -> bool:
		return item.begins_with("EVOL_FLORA_V3=") or item.begins_with("EVOL_FLORA_V2=")
	) and not OS.has_environment("EVOL_FLORA_V3") and not OS.has_environment("EVOL_FLORA_V2"):
		out.append("EVOL_FLORA_V3=1")
	return out

func _validate_extension_package() -> void:
	var candidates := [
		"res://addons/evolution_sim/libevolution_sim.linux.template_release.x86_64.so",
		"res://addons/evolution_sim/libevolution_sim.linux.template_debug.x86_64.so",
		"res://addons/evolution_sim/evolution_sim.windows.template_release.x86_64.dll",
		"res://addons/evolution_sim/evolution_sim.windows.template_debug.x86_64.dll"
	]
	var present := false
	for path in candidates:
		if FileAccess.file_exists(path):
			present = true
			break
	if not present:
		push_error("EvolutionSim native extension package is incomplete; no debug/release library was found.")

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
