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
@export var msaa_3d := Viewport.MSAA_2X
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
## Hard cap on instanced ground-cover blades (feature: grass that reacts).
@export var grass_budget := 60000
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
