shader_type spatial;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
render_mode cull_disabled, depth_draw_opaque;
#else
render_mode cull_disabled, depth_draw_opaque, alpha_to_coverage;
#endif
#include "res://assets/shaders/look_wind.gdshaderinc"
#include "res://assets/shaders/diorama_flora.gdshaderinc"
#include "res://assets/shaders/canopy_gi.gdshaderinc"
// Diorama leaf cards (kit surface 1): broadleaf sprays, conifer boughs, fern fronds, grass and
// reed blades from the painted atlas. Leaf area decides cards: a stratum shows the cards whose
// rank is below committed area / the kit's full area at this plant's scale, so opaque area
// equals the row's leaf area until the kit is full. Low ranks survive longest and the lowest
// cards rank last, so leaf loss thins a crown from below. Cards under the browse floor (capped
// at the crown middle) are stripped: a flat browse line. Schema 2 strips the high stratum only
// (its floor is the browse clearance); schema 3's floor is the lowest occupied leaf band, so
// every card under it goes. Schema 3 band areas reach the two strata by band height.
// Colour: painted atlas x the row's earthy-calibrated leaf reflectance relative to the sim
// default. Backlight: the row's leaf transmittance, warmed for golden backlit crowns.

uniform sampler2D foliage_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D foliage_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_disable;
uniform float translucency = 0.85;
uniform vec3 backlight_warmth = vec3(1.15, 1.0, 0.7);
uniform float leaf_roughness = 0.72;
// Herbs root in turf: the lowest part of a card is shaded like the ground it grows from.
uniform float base_occlusion = 0.5;
uniform float flutter = 0.02;
// Groundcover blade roots take the meadow turf colour (diorama_terrain meadow, linear) over
// their lowest turf_height of kit height, so a sward knits into the ground instead of standing
// on it as separate tufts. AMBIENT: a viewer finish, not a plant trait.
uniform vec3 turf_color : source_color = vec3(0.3, 0.42, 0.16);
uniform float turf_blend = 0.7;
uniform float turf_height = 0.35;
// Same lean toward the sun as diorama_terrain's turf, applied to groundcover roots.
uniform float turf_sun_lean = 0.3;
global uniform vec3 sun_direction;

varying flat vec3 leaf_tint;
varying flat vec3 leaf_back;
varying flat vec2 dither_range;
varying flat float coverage;
varying float occlusion;
varying float turf;
varying vec3 gi_world_pos;
varying vec3 gi_world_nrm;
varying float gi_height;

void vertex() {
	DioramaPlant f = diorama_plant(INSTANCE_CUSTOM);
	vec2 s = diorama_scale(f);
	vec2 lod = diorama_lod(MODEL_MATRIX, MAIN_CAM_INV_VIEW_MATRIX[3].xyz);
	float rank = CUSTOM0.x;
	bool high = CUSTOM0.y > 0.5;
	float pivot = CUSTOM0.w * s.y;
	float committed = high ? f.committed_leaf.y : f.committed_leaf.x;
	float full = (high ? kit_leaf_area.y : kit_leaf_area.x) * s.x * s.y;
	// Distance LOD keeps the lowest-ranked share of the shown cards and widens their alpha.
	bool shown = rank < min(committed / max(full, 1e-6), 1.0) * lod.x && lod.y > 0.0;
	if ((high || f.v3) && pivot < min(f.browse_floor, kit_crown_mid * s.y) - 0.02) {
		shown = false;
	}
	coverage = 1.0 / lod.x;
	// Crown interior and herb bases sit in their own shade (unit kit space); groundcover roots
	// take the turf colour instead of darkening into separate dots.
	float radial = length(VERTEX.xz) / max(kit_crown_radius, 1e-3);
	float base = kit_groundcover ? mix(base_occlusion, 1.0, 0.6) : base_occlusion;
	occlusion = mix(0.55, 1.0, smoothstep(0.15, 0.85, radial)) * mix(base, 1.0, smoothstep(0.0, 0.35, VERTEX.y));
	turf = kit_groundcover ? turf_blend * (1.0 - smoothstep(0.0, turf_height, VERTEX.y)) : 0.0;
	vec3 p = diorama_point(VERTEX, s);
	float phase = fract(dot(MODEL_MATRIX[3].xz, vec2(0.71, 0.47)));
	p.xz += sin(world_time * (3.1 + 2.0 * phase) + pivot * 7.0 + rank * 23.0) * flutter * s.y * UV2.y * vec2(0.7, 0.5) * look_wind.z;
	VERTEX = shown ? diorama_bend(p, f, MODEL_MATRIX, phase) : vec3(0.0);
	NORMAL = diorama_normal(NORMAL, s);
	if (turf > 0.0) {
		vec3 up = sun_direction.y > 0.0 ? normalize(mix(vec3(0.0, 1.0, 0.0), sun_direction, turf_sun_lean)) : vec3(0.0, 1.0, 0.0);
		mat3 to_local = transpose(mat3(normalize(MODEL_MATRIX[0].xyz), normalize(MODEL_MATRIX[1].xyz), normalize(MODEL_MATRIX[2].xyz)));
		NORMAL = normalize(mix(NORMAL, to_local * up, turf / max(turf_blend, 1e-3)));
	}
	TANGENT = normalize(diorama_point(TANGENT, s));
	BINORMAL = normalize(diorama_point(BINORMAL, s));
	leaf_tint = diorama_leaf_tint(f.leaf_rgb, f.v3) * (0.94 + 0.12 * phase);
	leaf_back = diorama_earthy(f.leaf_trans) * backlight_warmth * translucency;
	dither_range = diorama_fade_range(INSTANCE_CUSTOM.zw, lod.y);
	gi_world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	gi_world_nrm = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	gi_height = max(VERTEX.y, 0.0);
}

void fragment() {
	if (diorama_dither_out(FRAGCOORD.xy, dither_range) || diorama_near_out(FRAGCOORD.xy, -VERTEX.z)) {
		discard;
	}
	vec4 leaf = texture(foliage_albedo, UV);
	ALBEDO = mix(leaf.rgb * leaf_tint, turf_color, turf);
	// Alpha-tested mips erode thin needles and blades to nothing at distance; restore the
	// coverage the mip chain averaged away.
	vec2 texels = UV * vec2(textureSize(foliage_albedo, 0));
	float mip = max(0.0, 0.5 * log2(max(dot(dFdx(texels), dFdx(texels)), dot(dFdy(texels), dFdy(texels)))));
	ALPHA = clamp(leaf.a * (1.0 + 0.3 * mip) * coverage, 0.0, 1.0);
	ALPHA_SCISSOR_THRESHOLD = 0.5;
#if CURRENT_RENDERER != RENDERER_COMPATIBILITY
	ALPHA_ANTIALIASING_EDGE = 0.3;
	ALPHA_TEXTURE_COORDINATE = UV * vec2(textureSize(foliage_albedo, 0));
#endif
	// Spherized crown normals face outward on both card sides; undo the back-face flip.
	if (!FRONT_FACING) {
		NORMAL = -NORMAL;
	}
	NORMAL_MAP = texture(foliage_normal, UV).rgb;
	NORMAL_MAP_DEPTH = 0.6;
	// Roots in the turf scatter like the turf: matte, no transmitted glow.
	ROUGHNESS = mix(leaf_roughness, 1.0, turf);
	SPECULAR = mix(0.25, 0.05, turf);
	BACKLIGHT = leaf_back * (1.0 - turf);
	AO = occlusion;
	AO_LIGHT_AFFECT = 0.35;
	CanopyGiSample gi = sample_canopy_gi(gi_world_pos.xz, normalize(gi_world_nrm), gi_height);
	AO *= mix(0.84, 1.0, gi.sky_vis);
	EMISSION = gi.bounce * max(ALBEDO, vec3(0.055));
}
