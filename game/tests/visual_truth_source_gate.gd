extends SceneTree

const SOURCE_ROOTS: Array[String] = ["res://scripts", "res://assets/shaders"]
const BRIDGE := "res://native/evolution_sim/src/evolution_sim_node.cpp"
const MATRIX := "res://../documentation/graphics/visual_truth_matrix.md"
const REPORT := "res://../output/visual_truth/source_gate.json"
const FORBIDDEN_PATTERN := "\\bTIME\\b|\\b(?:RandomNumberGenerator|FastNoiseLite|NoiseTexture2D)\\b|\\b(?:randf|randi|randf_range|randi_range|randfn|randomize|seed)\\b|\\b(?:value_noise|lattice)\\s*\\(|\\bfract\\s*\\(\\s*sin\\s*\\(|2654435761"

var _forbidden := RegEx.new()
var _quoted_strings := RegEx.new()
var _findings: Array[Dictionary] = []
var _scanned_files: int = 0

func _initialize() -> void:
	if _forbidden.compile(FORBIDDEN_PATTERN) != OK:
		quit(2)
		return
	if _quoted_strings.compile("\"(?:\\\\.|[^\"\\\\])*\"|'(?:\\\\.|[^'\\\\])*'") != OK:
		quit(2)
		return
	if "--self-test" in OS.get_cmdline_user_args():
		quit(_self_test())
		return
	if not FileAccess.file_exists(MATRIX) or not FileAccess.file_exists(BRIDGE):
		push_error("Missing visual truth matrix or native bridge source")
		quit(2)
		return
	for source_root in SOURCE_ROOTS:
		_scan_tree(source_root)
	_scan_source(BRIDGE, FileAccess.get_file_as_string(BRIDGE))
	var invented: Array[String] = []
	for line in FileAccess.get_file_as_string(MATRIX).split("\n"):
		if line.contains("| INVENTED |"):
			invented.append(line.get_slice("|", 1).strip_edges())
	var failed := not _findings.is_empty() or not invented.is_empty()
	var report := {
		"gate": "phase1_source_truth", "status": "FAIL" if failed else "PASS",
		"scanned_files": _scanned_files, "forbidden_source_lines": _findings.size(),
		"invented_channel_groups": invented.size(), "invented": invented,
		"findings": _findings,
		"scope": "Presentation scripts, external/embedded shaders, native identity hash, reviewed channel inventory. Not semantic proof.",
		"golden_tick_readback": "NOT RUN: stop at failed source gate",
		"perturbation_tests": "NOT RUN: stop at failed source gate"
	}
	var report_path := ProjectSettings.globalize_path(REPORT)
	DirAccess.make_dir_recursive_absolute(report_path.get_base_dir())
	var file := FileAccess.open(report_path, FileAccess.WRITE)
	if file == null:
		push_error("Cannot write truth gate evidence: " + report_path)
		quit(2)
		return
	file.store_string(JSON.stringify(report, "\t") + "\n")
	print("[VISUAL_TRUTH_SOURCE] ", JSON.stringify(report))
	quit(1 if failed else 0)

func _scan_tree(path: String) -> void:
	var directory := DirAccess.open(path)
	if directory == null:
		_findings.append({"path": path, "line": 0, "source": "Missing source directory"})
		return
	for filename in directory.get_files():
		if filename.ends_with(".gd") or filename.ends_with(".gdshader"):
			var source_path := path.path_join(filename)
			_scan_source(source_path, FileAccess.get_file_as_string(source_path))
	for subdirectory in directory.get_directories():
		_scan_tree(path.path_join(subdirectory))

func _scan_source(path: String, source: String) -> void:
	_scanned_files += 1
	var lines := source.split("\n")
	for index in lines.size():
		var code := lines[index].replace('"""', "").replace("'''", "")
		code = _quoted_strings.sub(code, "", true).get_slice("//", 0).get_slice("#", 0)
		if _forbidden.search(code) != null:
			_findings.append({"path": path, "line": index + 1, "source": lines[index].strip_edges()})

func _self_test() -> int:
	var positive: Array[String] = [
		"VERTEX.x += sin(TIME);", "var rng := RandomNumberGenerator.new()",
		"rng.seed = 42", "var n := FastNoiseLite.new()", "rng.randf_range(-PI, PI)",
		"return fract(sin(dot(p, k))*43758.5453);", "float lattice(vec2 p) {",
		"const auto pattern = (plant.id * 2654435761ULL);"
	]
	for source in positive:
		if _forbidden.search(source) == null:
			push_error("Missed forbidden source fixture: " + source)
			return 1
	var negative: Array[String] = [
		"var start := Time.get_ticks_usec()", "var sim_time := state.sim_time",
		"track.phase += distance / stride", "var heading := atan2(z, x)"
	]
	for source in negative:
		if _forbidden.search(source) != null:
			push_error("False positive source fixture: " + source)
			return 1
	_scan_source("fixture", "# TIME randf()\n// rng.seed = 42\nvar start := Time.get_ticks_usec()\nlabel.text = \"SIM TIME\"\nvar shader := \"\"\"\nfloat wave = sin(TIME);\n\"\"\"")
	if _findings.size() != 1 or _findings[0].line != 6:
		push_error("Comment/string/embedded shader fixture failed")
		return 1
	print("[VISUAL_TRUTH_SOURCE_SELF_TEST] positive=8 negative=4 comments=2 string=1 embedded_shader=1 PASS")
	return 0
