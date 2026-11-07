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
@export var shadow_max_distance := 80.0

@export_group("Antialiasing")
## Off by default: Godot 4.4 Forward+ MSAA resolves sub-pixel grass blades to
## black pixels (verified with look_grass; 705 specks per frame with 2x, 0 without).
@export var msaa_3d := Viewport.MSAA_DISABLED
@export var screen_space_aa := Viewport.SCREEN_SPACE_AA_FXAA
@export var use_taa := false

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
	return load(path)
