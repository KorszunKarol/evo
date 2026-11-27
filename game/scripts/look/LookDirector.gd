class_name LookDirector
extends Node3D
## Single owner of all lighting state: sun and moon lights, WorldEnvironment, sky
## material and the global look uniforms. Nothing else touches them.
##
## Inputs are the snapshot's solar_phase / daylight and the interpolated
## presentation sim time; there is no wall-clock dependence, so pausing the
## simulation freezes light, clouds, water and sway together.

const SKY_SHADER := preload("res://assets/shaders/look_sky.gdshader")
const DIORAMA_ISLAND := preload("res://assets/look/diorama_island.tres")
const DIORAMA_GLADE := preload("res://assets/look/diorama_glade.tres")
const DEFAULT_PRESET := preload("res://assets/look/specimen_isle.tres")
const CLOUD_TEXTURE := preload("res://assets/look/clouds.png")
const STAR_TEXTURE := preload("res://assets/look/stars.png")
const CLOUD_SEA_SHADER := preload("res://assets/shaders/look_cloud_sea.gdshader")
const CUMULUS_TEXTURE := preload("res://assets/look/cumulus.png")
## Cloud sea lid size (m): far beyond the fade distance so its edge is never seen.
const CLOUD_SEA_SIZE := 4000.0
## Sky uniforms re-bake radiance when they change; push them at most this often (sim s).
const SKY_PUSH_INTERVAL := 0.1

var preset: LookPreset
var quality: LookQuality
## LOOK-DEV TOOL ONLY: when >= 0 replaces the snapshot's solar phase so LookBench can
## render a fixed time of day. Product code never sets this.
var lookdev_solar_override_phase := -1.0

var sun := DirectionalLight3D.new()
var moon := DirectionalLight3D.new()
var environment := Environment.new()
var world_environment := WorldEnvironment.new()
## Depth of field only (exposure stays the Environment's); assigned when the preset asks for it.
var camera_attributes := CameraAttributesPractical.new()
var sky := Sky.new()
var sky_material := ShaderMaterial.new()
var _diorama_sky := ShaderMaterial.new()
var _volumetric_clouds := false
static var _cloud_globals_registered := false
var cloud_sea := MeshInstance3D.new()
var cloud_sea_material := ShaderMaterial.new()
var cumulus := CumulusField.new()
## LOOK-DEV TOOL ONLY: unlit black world with creatures in flat white, for the
## readability metric. Built once; swapped in by set_mask_pass().
var _mask_environment := Environment.new()
var mask_pass := false

var solar_phase := 0.0
var daylight := 1.0
var presentation_time := 0.0

var _time_from := 0.0
var _time_to := 0.0
var _phase_from := 0.0
var _phase_to := 0.0
var _day_from := 1.0
var _day_to := 1.0
var _alpha := 1.0
var _has_snapshot := false
var _sky_pushed_time := -INF
var _sky_pushed_phase := -1.0

func setup(look: LookPreset = null, tier: LookQuality = null) -> void:
	preset = look if look != null else DEFAULT_PRESET
	quality = tier if tier != null else LookQuality.from_environment()
	name = "LookDirector"
	sky_material.shader = SKY_SHADER
	sky_material.set_shader_parameter("cloud_tex", CLOUD_TEXTURE)
	sky_material.set_shader_parameter("star_tex", STAR_TEXTURE)
	sky_material.set_shader_parameter("cumulus_tex", CUMULUS_TEXTURE)
	sky.sky_material = sky_material
	sky.radiance_size = Sky.RADIANCE_SIZE_64
	environment.background_mode = Environment.BG_SKY
	environment.sky = sky
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.reflected_light_source = Environment.REFLECTION_SOURCE_SKY
	_apply_preset()
	_apply_quality()
	world_environment.environment = environment
	add_child(world_environment)
	for light in [sun, moon]:
		light.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_4_SPLITS
		light.directional_shadow_blend_splits = true
		# Cascades weighted toward the orbit distance (fractions of max distance).
		light.directional_shadow_split_1 = 0.08
		light.directional_shadow_split_2 = 0.22
		light.directional_shadow_split_3 = 0.5
		light.directional_shadow_max_distance = quality.shadow_max_distance
		light.shadow_normal_bias = preset.shadow_normal_bias
		light.shadow_bias = preset.shadow_bias
		light.light_angular_distance = preset.sun_angular_size_deg
		add_child(light)
	_build_cloud_sea()
	sun.name = "Sun"
	moon.name = "Moon"
	moon.light_color = preset.moon_color
	_mask_environment.background_mode = Environment.BG_COLOR
	_mask_environment.background_color = Color.BLACK
	_mask_environment.ambient_light_source = Environment.AMBIENT_SOURCE_DISABLED
	_mask_environment.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	_mask_environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	_evaluate()

## LOOK-DEV TOOL ONLY. Lights off, black sky and globals, creatures emit white;
## depth still resolves, so occluded creatures stay hidden as in the beauty pass.
func set_mask_pass(on: bool) -> void:
	mask_pass = on
	world_environment.environment = _mask_environment if on else environment
	RenderingServer.global_shader_parameter_set(&"look_mask_pass", 1.0 if on else 0.0)
	if on:
		sun.visible = false
		moon.visible = false
		for global_name in [&"look_rim_color", &"look_sky_horizon", &"look_sky_zenith", &"look_shadow_tint", &"look_cloud_lit", &"look_cloud_shade", &"look_sun_color"]:
			RenderingServer.global_shader_parameter_set(global_name, Vector3.ZERO)
	else:
		_sky_pushed_phase = -1.0
		_evaluate()

static func ensure_cloud_globals() -> void:
	if _cloud_globals_registered or DisplayServer.get_name() == "headless":
		return
	var weather := FastNoiseLite.new()
	weather.seed = 4481
	weather.fractal_type = FastNoiseLite.FRACTAL_NONE
	var layers: Array[PackedByteArray] = []
	for frequency in [8.0, 16.0]:
		weather.frequency = frequency / 256.0
		weather.noise_type = FastNoiseLite.TYPE_PERLIN
		var gradients := weather.get_seamless_image(256, 256, false, false, 0.2).get_data()
		weather.noise_type = FastNoiseLite.TYPE_CELLULAR
		weather.cellular_return_type = FastNoiseLite.RETURN_DISTANCE
		var cells := weather.get_seamless_image(256, 256, true, false, 0.2).get_data()
		var mixed := PackedByteArray()
		mixed.resize(256 * 256)
		for i in mixed.size():
			mixed[i] = roundi(0.55 * gradients[i] + 0.45 * cells[i])
		layers.append(mixed)

	var atlas := PackedByteArray()
	atlas.resize(256 * 256 * 2)
	for i in 256 * 256:
		var broad := float(layers[0][i]) / 255.0
		var detail := float(layers[1][i]) / 255.0
		atlas[2 * i] = roundi(255.0 * smoothstep(0.34, 0.72, lerpf(broad, detail, 0.22)))
		atlas[2 * i + 1] = roundi(255.0 * smoothstep(0.44, 0.80, lerpf(broad, detail, 0.39)))
	var texture := ImageTexture.create_from_image(Image.create_from_data(256, 256, false, Image.FORMAT_RG8, atlas))
	RenderingServer.global_shader_parameter_add(&"cloud_weather_tex", RenderingServer.GLOBAL_VAR_TYPE_SAMPLER2D, texture)
	RenderingServer.global_shader_parameter_add(&"cloud_advection", RenderingServer.GLOBAL_VAR_TYPE_VEC2, Vector2.ZERO)
	RenderingServer.global_shader_parameter_add(&"diorama_clouds_enabled", RenderingServer.GLOBAL_VAR_TYPE_BOOL, false)
	_cloud_globals_registered = true

func _register_cloud_globals() -> void:
	ensure_cloud_globals()

## Preset-driven environment state that is not re-evaluated per frame.
func _apply_preset() -> void:
	var diorama := preset == DIORAMA_ISLAND or preset == DIORAMA_GLADE
	if diorama and DisplayServer.get_name() != "headless":
		_register_cloud_globals()
	_volumetric_clouds = diorama and DisplayServer.get_name() != "headless" \
		and RenderingServer.get_current_rendering_method() == "forward_plus"
	if _volumetric_clouds and _diorama_sky.shader == null:
		_diorama_sky.shader = load("res://assets/shaders/diorama_cloud_sky.gdshader")
		_diorama_sky.set_shader_parameter("star_tex", STAR_TEXTURE)
	sky.sky_material = _diorama_sky if _volumetric_clouds else sky_material
	if _cloud_globals_registered:
		RenderingServer.global_shader_parameter_set(&"diorama_clouds_enabled", _volumetric_clouds)
	environment.tonemap_mode = preset.tonemapper
	environment.tonemap_exposure = preset.exposure
	environment.tonemap_white = preset.tonemap_white
	environment.adjustment_enabled = true
	environment.adjustment_saturation = preset.saturation
	environment.adjustment_contrast = preset.contrast
	environment.glow_intensity = preset.glow_intensity
	environment.glow_bloom = preset.glow_bloom
	environment.glow_hdr_threshold = preset.glow_hdr_threshold
	environment.glow_blend_mode = Environment.GLOW_BLEND_MODE_SOFTLIGHT
	environment.fog_enabled = true
	environment.fog_density = preset.fog_density
	environment.fog_sky_affect = preset.fog_sky_affect
	environment.fog_aerial_perspective = preset.fog_aerial_perspective
	environment.fog_sun_scatter = preset.fog_sun_scatter
	environment.fog_height_density = preset.fog_height_density
	environment.fog_light_energy = 1.0
	environment.volumetric_fog_density = preset.volumetric_fog_density
	environment.volumetric_fog_albedo = preset.volumetric_fog_albedo
	environment.volumetric_fog_anisotropy = preset.volumetric_fog_anisotropy
	environment.volumetric_fog_length = preset.volumetric_fog_length
	environment.volumetric_fog_ambient_inject = preset.volumetric_fog_ambient_inject
	environment.volumetric_fog_sky_affect = 0.0
	sun.light_volumetric_fog_energy = preset.sun_fog_energy
	moon.light_volumetric_fog_energy = preset.sun_fog_energy * 0.5
	cloud_sea.visible = preset.island_sky
	cumulus.visible = preset.island_sky

## LOOK-DEV / tooling seam: re-apply a (possibly reloaded) preset and quality tier
## in place without rebuilding nodes. Used by the look-dev server after hot reloads.
func reapply(look: LookPreset = null, tier: LookQuality = null) -> void:
	if look != null:
		preset = look
	if tier != null:
		quality = tier
	_apply_preset()
	_apply_quality()
	for light in [sun, moon]:
		light.directional_shadow_max_distance = quality.shadow_max_distance
		light.shadow_normal_bias = preset.shadow_normal_bias
		light.shadow_bias = preset.shadow_bias
		light.light_angular_distance = preset.sun_angular_size_deg
	moon.light_color = preset.moon_color
	_sky_pushed_phase = -1.0
	_evaluate()

## Viewer-only render cost switches. Forward+-only effects stay off under Compatibility (it
## would only log that it cannot draw them).
func _apply_quality() -> void:
	var forward_plus := RenderingServer.get_current_rendering_method() == "forward_plus"
	RenderingServer.directional_shadow_atlas_set_size(quality.shadow_atlas_size, true)
	RenderingServer.directional_soft_shadow_filter_set_quality(quality.soft_shadow_quality)
	var viewport := get_viewport()
	if viewport != null:
		viewport.msaa_3d = quality.msaa_3d
		viewport.screen_space_aa = quality.screen_space_aa
		# FSR 2 is Forward+ only and does its own temporal AA; Compatibility keeps
		# native resolution with the plain AA settings.
		var fsr := quality.scaling_3d_mode == Viewport.SCALING_3D_MODE_FSR2
		if fsr and not forward_plus:
			viewport.scaling_3d_mode = Viewport.SCALING_3D_MODE_BILINEAR
			viewport.scaling_3d_scale = 1.0
		else:
			viewport.scaling_3d_mode = quality.scaling_3d_mode
			viewport.scaling_3d_scale = quality.scaling_3d_scale
		viewport.use_taa = quality.use_taa and not fsr and forward_plus
		if fsr:
			viewport.screen_space_aa = Viewport.SCREEN_SPACE_AA_DISABLED
	environment.ssao_enabled = quality.ssao and forward_plus
	environment.ssao_intensity = preset.ssao_intensity
	environment.ssao_radius = preset.ssao_radius
	environment.ssao_power = preset.ssao_power
	environment.ssr_enabled = preset.ssr and forward_plus
	environment.ssr_max_steps = preset.ssr_max_steps
	environment.ssr_depth_tolerance = preset.ssr_depth_tolerance
	environment.ssr_fade_out = 1.2
	environment.volumetric_fog_enabled = quality.volumetric_fog and preset.volumetric_fog_density > 0.0 and forward_plus
	var dof := quality.depth_of_field and (preset.dof_near_gap > 0.0 or preset.dof_far_gap > 0.0) and RenderingServer.get_current_rendering_method() != "gl_compatibility"
	world_environment.camera_attributes = camera_attributes if dof else null
	camera_attributes.dof_blur_near_enabled = dof and preset.dof_near_gap > 0.0
	camera_attributes.dof_blur_far_enabled = dof and preset.dof_far_gap > 0.0
	camera_attributes.dof_blur_amount = preset.dof_amount
	environment.ssil_enabled = quality.ssil and forward_plus
	environment.ssil_radius = preset.ssil_radius
	environment.ssil_intensity = preset.ssil_intensity
	environment.ssil_sharpness = preset.ssil_sharpness
	environment.ssil_normal_rejection = preset.ssil_normal_rejection
	environment.volumetric_fog_detail_spread = preset.volumetric_fog_detail_spread
	environment.volumetric_fog_temporal_reprojection_enabled = quality.volumetric_fog_temporal > 0.0
	environment.volumetric_fog_temporal_reprojection_amount = clampf(quality.volumetric_fog_temporal, 0.5, 0.99)
	environment.sdfgi_enabled = quality.sdfgi and forward_plus
	environment.glow_enabled = quality.glow
	if forward_plus:
		_apply_forward_plus_quality()

## Renderer-global Forward+ quality knobs (Compatibility has none of these effects).
func _apply_forward_plus_quality() -> void:
	RenderingServer.environment_set_ssao_quality(quality.ssao_quality, quality.ssao_half_size, 0.5, 2, 50.0, 300.0)
	RenderingServer.environment_set_ssil_quality(quality.ssil_quality, quality.ssil_half_size, 0.5, 4, 50.0, 300.0)
	RenderingServer.environment_set_ssr_roughness_quality(quality.ssr_roughness_quality)
	RenderingServer.environment_set_volumetric_fog_volume_size(quality.volumetric_fog_size, quality.volumetric_fog_depth)
	RenderingServer.environment_set_volumetric_fog_filter_active(quality.volumetric_fog_filter)
	RenderingServer.sub_surface_scattering_set_quality(quality.sss_quality)
	RenderingServer.camera_attributes_set_dof_blur_quality(quality.dof_quality, quality.dof_jitter)
	RenderingServer.camera_attributes_set_dof_blur_bokeh_shape(quality.dof_bokeh)

## Miniature depth of field: keep `distance` (camera to subject, m) sharp and let the
## foreground and background soften by the preset's gaps.
func set_focus_distance(distance: float) -> void:
	camera_attributes.dof_blur_near_distance = maxf(0.1, distance - preset.dof_near_gap)
	camera_attributes.dof_blur_near_transition = maxf(0.1, 0.5 * preset.dof_near_gap)
	camera_attributes.dof_blur_far_distance = distance + preset.dof_far_gap
	camera_attributes.dof_blur_far_transition = maxf(1.0, preset.dof_far_gap)

## The island's lowest point; the cloud sea and height fog sit below it.
func set_world_floor(y: float) -> void:
	environment.fog_height = y + preset.fog_height_offset
	var top := y - preset.cloud_sea_gap
	cloud_sea.position.y = top - preset.cloud_floor_drop
	cumulus.position.y = top
	cloud_sea_material.set_shader_parameter("layer_base", top - preset.cloud_floor_drop - preset.cloud_sea_thickness)
	cloud_sea_material.set_shader_parameter("layer_height", preset.cloud_sea_thickness)

func _build_cloud_sea() -> void:
	var plane := PlaneMesh.new()
	plane.size = Vector2(CLOUD_SEA_SIZE, CLOUD_SEA_SIZE)
	cloud_sea.mesh = plane
	cloud_sea.name = "CloudSea"
	cloud_sea.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	cloud_sea_material.shader = CLOUD_SEA_SHADER
	cloud_sea_material.set_shader_parameter("cumulus", CUMULUS_TEXTURE)
	cloud_sea_material.set_shader_parameter("tile_metres", preset.cloud_sea_tile)
	# The carpet is the far under-layer: it hazes out faster than the cumulus.
	cloud_sea_material.set_shader_parameter("fade_distance", preset.cloud_sea_fade * 0.7)
	cloud_sea_material.set_shader_parameter("march_steps", quality.cloud_steps)
	cloud_sea.material_override = cloud_sea_material
	# Placed under the island by set_island() once the static world is known.
	cloud_sea.position = Vector3(0.0, -60.0, 0.0)
	add_child(cloud_sea)
	cumulus.position.y = -60.0
	add_child(cumulus)

## Centre the cloud sea on the island and ring the cumulus heads around it at a
## radius that scales with the island, so any world size floats in open air.
func set_island(center: Vector2, span: float) -> void:
	cloud_sea.position.x = center.x
	cloud_sea.position.z = center.y
	for child in cumulus.get_children():
		child.free()
	cumulus.build(preset, center, maxf(preset.cumulus_inner_radius, span * 0.62 + 40.0))

## Called once per consumed snapshot with the HUD dictionary.
func apply_hud(hud: Dictionary) -> void:
	if not hud.has("solar_phase"):
		return
	var sim_time := float(hud.get("sim_time", 0.0))
	if _has_snapshot and sim_time >= _time_to:
		_time_from = lerpf(_time_from, _time_to, _alpha)
		_phase_from = _lerp_phase(_phase_from, _phase_to, _alpha)
		_day_from = lerpf(_day_from, _day_to, _alpha)
	else:
		_time_from = sim_time
		_phase_from = float(hud["solar_phase"])
		_day_from = float(hud["daylight"])
	_time_to = sim_time
	_phase_to = float(hud["solar_phase"])
	_day_to = float(hud["daylight"])
	_has_snapshot = true

## alpha is the creature renderer's snapshot interpolation, so light moves with bodies.
func update(alpha: float) -> void:
	if mask_pass:
		return
	_alpha = clampf(alpha, 0.0, 1.0)
	presentation_time = lerpf(_time_from, _time_to, _alpha)
	solar_phase = _lerp_phase(_phase_from, _phase_to, _alpha)
	daylight = lerpf(_day_from, _day_to, _alpha)
	if lookdev_solar_override_phase >= 0.0:
		solar_phase = lookdev_solar_override_phase
		var floor_light := preset.daylight_floor
		daylight = floor_light + (1.0 - floor_light) * 0.5 * (1.0 + cos(TAU * solar_phase))
	_evaluate()

func sun_direction(phase: float) -> Vector3:
	var lat := deg_to_rad(preset.arc_latitude_deg)
	var angle := TAU * phase
	var on_arc := Vector3(sin(angle), cos(angle) * cos(lat), cos(angle) * sin(lat))
	return on_arc.rotated(Vector3.UP, deg_to_rad(preset.arc_azimuth_deg)).normalized()

func _evaluate() -> void:
	var sun_dir := sun_direction(solar_phase)
	var moon_dir := (-sun_dir + preset.moon_offset).normalized()
	if moon_dir.y < 0.25:
		moon_dir = Vector3(moon_dir.x, 0.25, moon_dir.z).normalized()
	var height := sun_dir.y
	var light_level := clampf((daylight - preset.daylight_floor) / (1.0 - preset.daylight_floor), 0.0, 1.0)
	# Total key energy is a monotonic function of simulation daylight; the sun/moon
	# split only decides where that light comes from.
	var key := lerpf(preset.key_energy_night, preset.key_energy_noon, pow(light_level, preset.key_energy_gamma))
	var sun_share := smoothstep(preset.sun_handover.x, preset.sun_handover.y, height)
	sun.light_energy = key * sun_share
	moon.light_energy = key * (1.0 - sun_share)
	sun.visible = sun_share > 0.002
	moon.visible = sun_share < 0.998
	# One shadow map at a time: the dominant key casts, the other only fills.
	sun.shadow_enabled = sun_share >= 0.5
	moon.shadow_enabled = sun_share < 0.5
	sun.light_color = _script(preset.sun_colors, height)
	_aim(sun, sun_dir)
	_aim(moon, moon_dir)
	var night := 1.0 - smoothstep(-0.16, 0.04, height)
	var horizon := _script(preset.horizon_colors, height)
	var zenith := _script(preset.zenith_colors, height)
	var ambient := _script(preset.ambient_colors, height)
	environment.ambient_light_color = ambient
	environment.ambient_light_energy = lerpf(preset.ambient_energy_night, preset.ambient_energy_noon, light_level)
	var cool_haze := preset.haze_colors.size() == preset.key_heights.size()
	environment.fog_light_color = _script(preset.haze_colors, height) if cool_haze else horizon
	var rim_strength := lerpf(preset.rim_strength_day, preset.rim_strength_night, night)
	var rim_color := horizon.lerp(preset.moon_color, night * 0.6) * rim_strength
	RenderingServer.global_shader_parameter_set(&"world_time", presentation_time)
	var yaw := deg_to_rad(preset.wind_yaw_deg)
	RenderingServer.global_shader_parameter_set(&"look_wind", Vector4(cos(yaw), sin(yaw), preset.wind_strength, preset.wind_gust_speed))
	RenderingServer.global_shader_parameter_set(&"solar_phase", solar_phase)
	RenderingServer.global_shader_parameter_set(&"daylight", daylight)
	RenderingServer.global_shader_parameter_set(&"sun_direction", sun_dir)
	RenderingServer.global_shader_parameter_set(&"look_sky_horizon", Vector3(horizon.r, horizon.g, horizon.b))
	RenderingServer.global_shader_parameter_set(&"look_sky_zenith", Vector3(zenith.r, zenith.g, zenith.b))
	RenderingServer.global_shader_parameter_set(&"look_rim_color", Vector3(rim_color.r, rim_color.g, rim_color.b))
	RenderingServer.global_shader_parameter_set(&"look_shadow_tint", Vector3(ambient.r, ambient.g, ambient.b))
	var cloud_lit := _script(preset.cloud_lit_colors, height)
	var cloud_shade := _script(preset.cloud_shade_colors, height)
	RenderingServer.global_shader_parameter_set(&"look_cloud_lit", Vector3(cloud_lit.r, cloud_lit.g, cloud_lit.b))
	RenderingServer.global_shader_parameter_set(&"look_cloud_shade", Vector3(cloud_shade.r, cloud_shade.g, cloud_shade.b))
	RenderingServer.global_shader_parameter_set(&"look_sun_color", Vector3(sun.light_color.r, sun.light_color.g, sun.light_color.b) * sun_share)
	if _volumetric_clouds:
		# Constant velocity in world metres per simulation second. Modulo matches atlas repeat.
		var drift := presentation_time * Vector2(9.0, 4.0)
		RenderingServer.global_shader_parameter_set(&"cloud_advection", drift.posmod(8192.0))
	if absf(presentation_time - _sky_pushed_time) < SKY_PUSH_INTERVAL and solar_phase == _sky_pushed_phase:
		return
	_sky_pushed_time = presentation_time
	_sky_pushed_phase = solar_phase
	var active_sky := _diorama_sky if _volumetric_clouds else sky_material
	active_sky.set_shader_parameter("zenith_color", zenith)
	active_sky.set_shader_parameter("horizon_color", horizon)
	active_sky.set_shader_parameter("cloud_shade_color", cloud_shade)
	active_sky.set_shader_parameter("sun_color", sun.light_color)
	active_sky.set_shader_parameter("moon_color", preset.moon_color)
	active_sky.set_shader_parameter("moon_dir", moon_dir)
	active_sky.set_shader_parameter("night", night)
	active_sky.set_shader_parameter("sun_disc_cos", preset.sun_disc_cos)
	active_sky.set_shader_parameter("sun_glow", preset.sun_glow)
	active_sky.set_shader_parameter("star_intensity", preset.star_intensity)
	if not _volumetric_clouds:
		sky_material.set_shader_parameter("cloud_lit_color", cloud_lit)
		sky_material.set_shader_parameter("sun_dir", sun_dir)
		sky_material.set_shader_parameter("high_cloud_opacity", preset.high_cloud_opacity)
		sky_material.set_shader_parameter("world_time", presentation_time)

func _aim(light: DirectionalLight3D, toward_light: Vector3) -> void:
	var up := Vector3.UP if absf(toward_light.y) < 0.98 else Vector3.FORWARD
	light.basis = Basis.looking_at(-toward_light, up)

## Piecewise-linear colour script over preset.key_heights.
func _script(colors: PackedColorArray, height: float) -> Color:
	var keys := preset.key_heights
	if height <= keys[0]:
		return colors[0]
	for i in range(1, keys.size()):
		if height <= keys[i]:
			return colors[i - 1].lerp(colors[i], (height - keys[i - 1]) / (keys[i] - keys[i - 1]))
	return colors[colors.size() - 1]

func _lerp_phase(a: float, b: float, t: float) -> float:
	var delta := fposmod(b - a + 0.5, 1.0) - 0.5
	return fposmod(a + delta * t, 1.0)
