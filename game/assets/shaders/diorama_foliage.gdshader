shader_type spatial;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
render_mode cull_disabled, depth_draw_opaque;
#else
render_mode cull_disabled, depth_draw_opaque, alpha_to_coverage;
#endif
#include "res://assets/shaders/look_wind.gdshaderinc"
#include "res://assets/shaders/diorama_flora.gdshaderinc"
// Diorama leaf cards (kit surface 1): broadleaf sprays, conifer boughs, fern fronds, grass and
// reed blades from the painted atlas. Leaf area decides cards: a stratum shows the cards whose
// rank is below committed area / the kit's full area at this plant's scale, so opaque area
// equals the row's leaf area until the kit is full. Low ranks survive longest and the lowest
// cards rank last, so leaf loss thins a crown from below. High cards under the browse floor
// (capped at the crown middle) are stripped: a flat browse line.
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

varying flat vec3 leaf_tint;
varying flat vec3 leaf_back;
varying flat vec2 dither_range;
varying float occlusion;

void vertex() {
	DioramaPlant f = diorama_plant(INSTANCE_CUSTOM);
	vec2 s = diorama_scale(f);
	float rank = CUSTOM0.x;
	bool high = CUSTOM0.y > 0.5;
	float pivot = CUSTOM0.w * s.y;
	float committed = high ? f.committed_leaf.y : f.committed_leaf.x;
	float full = (high ? kit_leaf_area.y : kit_leaf_area.x) * s.x * s.y;
	bool shown = rank < committed / max(full, 1e-6);
	if (high && pivot < min(f.browse_floor, kit_crown_mid * s.y) - 0.02) {
		shown = false;
	}
	// Crown interior and herb bases sit in their own shade (unit kit space).
	float radial = length(VERTEX.xz) / max(kit_crown_radius, 1e-3);
	occlusion = mix(0.55, 1.0, smoothstep(0.15, 0.85, radial)) * mix(base_occlusion, 1.0, smoothstep(0.0, 0.35, VERTEX.y));
	vec3 p = diorama_point(VERTEX, s);
	float phase = fract(dot(MODEL_MATRIX[3].xz, vec2(0.71, 0.47)));
	p.xz += sin(world_time * (3.1 + 2.0 * phase) + pivot * 7.0 + rank * 23.0) * flutter * s.y * UV2.y * vec2(0.7, 0.5) * look_wind.z;
	VERTEX = shown ? diorama_bend(p, f, MODEL_MATRIX, phase) : vec3(0.0);
	NORMAL = diorama_normal(NORMAL, s);
	TANGENT = normalize(diorama_point(TANGENT, s));
	BINORMAL = normalize(diorama_point(BINORMAL, s));
	leaf_tint = diorama_leaf_tint(f.leaf_rgb) * (0.94 + 0.12 * phase);
	leaf_back = diorama_earthy(f.leaf_trans) * backlight_warmth * translucency;
	dither_range = INSTANCE_CUSTOM.zw;
}

void fragment() {
	if (diorama_dither_out(FRAGCOORD.xy, dither_range)) {
		discard;
	}
	vec4 leaf = texture(foliage_albedo, UV);
	ALBEDO = leaf.rgb * leaf_tint;
	// Alpha-tested mips erode thin needles and blades to nothing at distance; restore the
	// coverage the mip chain averaged away.
	vec2 texels = UV * vec2(textureSize(foliage_albedo, 0));
	float mip = max(0.0, 0.5 * log2(max(dot(dFdx(texels), dFdx(texels)), dot(dFdy(texels), dFdy(texels)))));
	ALPHA = clamp(leaf.a * (1.0 + 0.3 * mip), 0.0, 1.0);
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
	ROUGHNESS = leaf_roughness;
	SPECULAR = 0.25;
	BACKLIGHT = leaf_back;
	AO = occlusion;
	AO_LIGHT_AFFECT = 0.35;
}
