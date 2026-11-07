class_name LookQuality
extends Resource
## Render-cost tier. Viewer-only: nothing here may change simulation results.
## Selected by EVOL_VIEWER_QUALITY (low | high | ultra); LookDirector applies it.
## Compatibility ignores the Forward+-only switches and keeps the identity
## (palette, sky, cross-section, trails, readability).

@export var tier_name := "high"

@export_group("Shadows")
## Only the dominant key (sun or moon) casts shadows; the other is unshadowed.
@export var shadow_atlas_size := 4096
## RenderingServer.ShadowQuality: 0 hard .. 5 ultra. Soft PCSS cost scales fast.
@export var soft_shadow_quality := 2
## Short on purpose: the default orbit sees ground at 20-30 m, which an 80 m
## range put in the third cascade (~2 cm texels, visibly stair-stepped).
@export var shadow_max_distance := 50.0

@export_group("Antialiasing")
## 3D resolution relative to the window, upscaled by scaling_3d_mode. Native by
## default: Godot 4.4 FSR 2 at 0.75 saved only 25% GPU and made 13-17% of pixels
## flicker on a still frame (tools/look/live_capture.py, run fsr075).
@export var scaling_3d_mode := Viewport.SCALING_3D_MODE_BILINEAR
@export var scaling_3d_scale := 1.0
## Off by default: Godot 4.4 Forward+ MSAA resolves sub-pixel grass blades to
## black pixels (verified with look_grass; 705 specks per frame with 2x, 0 without).
@export var msaa_3d := Viewport.MSAA_DISABLED
@export var screen_space_aa := Viewport.SCREEN_SPACE_AA_FXAA
## TAA resolves sub-pixel grass and foliage that FXAA cannot (MSAA is off, see above).
@export var use_taa := true

@export_group("Forward+ lighting")
@export var ssao := true
@export var ssil := false
@export var sdfgi := false
@export var volumetric_fog := false
@export var contact_shadows := true

@export_group("Post")
@export var glow := true
@export var depth_of_field := true

@export_group("Features")
## Cloud sea heightfield raymarch steps.
@export var cloud_steps := 40
## Ground-cover blades per 4 m tile at full detail (0 disables the carpet).
## Cost scales with this times the tiles inside grass_distance * 0.45.
@export var grass_tile_blades := 2400
## Blades thin out with distance and vanish here (m); terrain carries the far field.
@export var grass_distance := 38.0
## Interactive ripple heightfield resolution (0 disables).
@export var ripple_resolution := 256
@export var water_refraction := true
## Creature trail accumulation map resolution.
@export var trail_resolution := 512

static func from_environment() -> LookQuality:
	var name := OS.get_environment("EVOL_VIEWER_QUALITY").strip_edges().to_lower()
	if name.is_empty():
		name = "high"
	var path := "res://assets/look/quality_%s.tres" % name
	if not ResourceLoader.exists(path):
		push_warning("Unknown EVOL_VIEWER_QUALITY '%s'; using high" % name)
		path = "res://assets/look/quality_high.tres"
	var tier: LookQuality = load(path)
	# Perf sweeps (tools/look/live_capture.py --set): "ssao=false;grass_tile_blades=0".
	var overrides := OS.get_environment("EVOL_VIEWER_QUALITY_SET")
	if not overrides.is_empty():
		tier = tier.duplicate()
		for pair in overrides.split(";", false):
			var kv := pair.split("=", false, 1)
			if kv.size() == 2 and kv[0].strip_edges() in tier:
				tier.set(kv[0].strip_edges(), str_to_var(kv[1].strip_edges()))
	return tier
