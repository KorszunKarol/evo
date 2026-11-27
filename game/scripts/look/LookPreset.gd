class_name LookPreset
extends Resource
## Art-directed look data. One resource per art direction; LookDirector evaluates it.
##
## Colour-script keys are indexed by sun height (sine of the sun's elevation), so
## every curve below is a function of the simulation's solar phase only.
## Key-light energy is indexed by simulation daylight and must stay monotonic in it.

@export var display_name := "Specimen Isle"

@export_group("Solar arc")
## Tilt of the sun's daily circle; noon elevation is 90° minus this.
@export var arc_latitude_deg := 42.0
## Yaw of the arc so the setting sun sits behind the default wide framing.
@export var arc_azimuth_deg := 15.0
## Moon direction = -sun + this offset; keeps night shadows off the vertical.
@export var moon_offset := Vector3(0.45, 0.0, 0.3)

@export_group("Colour script")
## Sun heights (sin elevation): night, dusk, horizon, golden, day, noon.
@export var key_heights := PackedFloat32Array([-0.6, -0.12, 0.0, 0.14, 0.38, 0.9])
@export var sun_colors := PackedColorArray([
	Color(1.00, 0.45, 0.28), Color(1.00, 0.42, 0.24), Color(1.00, 0.52, 0.30),
	Color(1.00, 0.84, 0.60), Color(1.00, 0.92, 0.76), Color(1.00, 0.95, 0.84)])
@export var zenith_colors := PackedColorArray([
	Color(0.025, 0.05, 0.13), Color(0.07, 0.08, 0.20), Color(0.14, 0.24, 0.40),
	Color(0.16, 0.36, 0.54), Color(0.13, 0.40, 0.54), Color(0.12, 0.40, 0.53)])
## Also the fog colour: the world dissolves into exactly this air.
@export var horizon_colors := PackedColorArray([
	Color(0.07, 0.11, 0.21), Color(0.55, 0.40, 0.36), Color(0.90, 0.76, 0.60),
	Color(0.82, 0.83, 0.74), Color(0.68, 0.81, 0.80), Color(0.66, 0.80, 0.80)])
@export var ambient_colors := PackedColorArray([
	Color(0.24, 0.33, 0.62), Color(0.36, 0.30, 0.48), Color(0.46, 0.40, 0.54),
	Color(0.50, 0.54, 0.64), Color(0.54, 0.62, 0.74), Color(0.55, 0.64, 0.77)])
@export var cloud_lit_colors := PackedColorArray([
	Color(0.17, 0.23, 0.36), Color(0.75, 0.53, 0.42), Color(1.00, 0.80, 0.56),
	Color(1.00, 0.92, 0.70), Color(0.96, 0.94, 0.78), Color(0.94, 0.93, 0.79)])
@export var cloud_shade_colors := PackedColorArray([
	Color(0.03, 0.04, 0.08), Color(0.10, 0.10, 0.16), Color(0.14, 0.18, 0.24),
	Color(0.14, 0.22, 0.28), Color(0.12, 0.23, 0.29), Color(0.12, 0.23, 0.29)])

@export_group("Energy (monotonic in simulation daylight)")
## Simulation daylight that maps to the darkest look; product_viewer's minimum.
@export var daylight_floor := 0.15
@export var key_energy_night := 1.15
@export var key_energy_noon := 1.9
@export var key_energy_gamma := 0.6
@export var ambient_energy_night := 1.1
@export var ambient_energy_noon := 0.38
@export var moon_color := Color(0.62, 0.72, 1.0)
## The sun hands the key over to the moon across this sun-height window.
@export var sun_handover := Vector2(-0.08, 0.06)

@export_group("Atmosphere")
@export var fog_density := 0.0007
## Height fog starts this far below the island's underside rim and pools beneath it.
## Off by default: in Compatibility it lights the keel tip as a bright fan.
@export var fog_height_offset := -34.0
@export var fog_height_density := 0.0
@export var fog_sky_affect := 0.0
@export var fog_aerial_perspective := 0.4
## Distance-haze colour per key height. Empty: the haze is the horizon colour. Set it to keep
## distant ridges in cool air while the sun stays warm (the sun's own colour comes back through
## fog_sun_scatter and the volumetric shafts).
@export var haze_colors := PackedColorArray()
## Forward scattering of sunlight in the distance fog (Environment.fog_sun_scatter): a warm
## glow only toward the sun.
@export var fog_sun_scatter := 0.0

@export_group("Sky")
@export var sun_disc_cos := 0.99955
@export var sun_glow := 0.55
@export var high_cloud_opacity := 0.38
@export var star_intensity := 1.6

@export_group("Wind (viewer-only; the sim has no wind yet)")
## Direction the wind blows toward, as a compass yaw in degrees (0 = +x).
@export var wind_yaw_deg := 35.0
## 0 calm .. 1 strong breeze.
@export var wind_strength := 0.45
## Gust fronts travel this fast across the island (m/s).
@export var wind_gust_speed := 4.5

@export_group("Cloud sea")
## Gap between the keel tip and the cloud tops (m).
@export var cloud_sea_gap := 26.0
## The raymarched carpet sits this far below the cumulus tops: a hazy under-layer.
@export var cloud_floor_drop := 110.0
@export var cloud_sea_thickness := 110.0
@export var cloud_sea_tile := 800.0
@export var cloud_sea_fade := 5200.0
## Cumulus heads standing on the sea (CumulusField): count, the ring they fill
## around the island centre (m), and cloud width near .. far (m).
@export var cumulus_count := 55
@export var cumulus_inner_radius := 80.0
@export var cumulus_outer_radius := 1600.0
@export var cumulus_width := Vector2(60.0, 340.0)

@export_group("Post")
@export var tonemapper: Environment.ToneMapper = Environment.TONE_MAPPER_FILMIC
## Linear value that maps to display white (Filmic/Reinhard/ACES). Headroom keeps
## the unshaded sky and cloud sea from clipping while the land stays saturated.
@export var tonemap_white := 3.0
@export var exposure := 1.25
@export var saturation := 1.2
@export var contrast := 1.12
@export var glow_intensity := 0.32
@export var glow_bloom := 0.03
@export var glow_hdr_threshold := 1.15
@export var ssao_intensity := 1.4

@export_group("Creature readability")
@export var rim_strength_day := 0.5
@export var rim_strength_night := 0.8

@export_group("Shadows")
@export var shadow_normal_bias := 1.4
@export var shadow_bias := 0.035
@export var sun_angular_size_deg := 0.7

@export_group("Diorama")
## Island framing: the cloud sea and cumulus ring under the island. Off for a grounded
## woodland that ends in hills and haze.
@export var island_sky := true
## Forward+ volumetric fog: sunbeams through canopy gaps (LookQuality.volumetric_fog gates it).
## Density 0 keeps it off.
@export var volumetric_fog_density := 0.0
@export var volumetric_fog_albedo := Color(1.0, 1.0, 1.0)
## Forward scattering: > 0 brightens shafts looking toward the sun.
@export var volumetric_fog_anisotropy := 0.6
@export var volumetric_fog_length := 80.0
@export var volumetric_fog_ambient_inject := 0.0
## Sun contribution to volumetric fog (DirectionalLight3D.light_volumetric_fog_energy).
@export var sun_fog_energy := 1.0
## Forward+ screen-space reflections: still ponds mirror the trees.
@export var ssr := false
@export var ssr_max_steps := 48
@export var ssr_depth_tolerance := 0.2
@export var ssao_radius := 1.2
@export var ssao_power := 1.5
## Forward+ screen-space indirect light (LookQuality.ssil gates it): canopy and sunlit ground
## bounce colour into shade, trails and creature bellies.
@export var ssil_radius := 5.0
@export var ssil_intensity := 1.0
@export var ssil_sharpness := 0.98
@export var ssil_normal_rejection := 1.0
## Volumetric fog detail: > 1 puts more depth slices near the camera.
@export var volumetric_fog_detail_spread := 2.0
## Miniature (tilt-shift) depth of field around the focus distance set by set_focus_distance():
## blur begins this many metres in front of / behind it. 0 disables that side
## (LookQuality.depth_of_field gates both).
@export var dof_near_gap := 0.0
@export var dof_far_gap := 0.0
@export var dof_amount := 0.08
