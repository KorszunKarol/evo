shader_type spatial;
render_mode depth_draw_opaque;
#include "res://assets/shaders/look_wind.gdshaderinc"
#include "res://assets/shaders/diorama_flora.gdshaderinc"
#include "res://assets/shaders/canopy_gi.gdshaderinc"
// Diorama wood and fruit (kit surface 0). Wood rings are re-thickened to the row's stem
// radius; fruit spheres to its fruit radius. Thorny stems darken toward red-brown.
// Schema 2: one fruit cluster per fruit lot up to the kit's slots, in the kit's own place and
// the form's fruit_color; moss climbs girthier (older) stems from the root.
// Schema 3: girth from base_radius tapering to tip_radius; bark tinted by bark_rgb; moss cover
// is the row's moss_fraction in moss_rgb; fruit clusters are drawn only while the committed
// row has ripe_count > 0 (one cluster per ripe fruit), centred on fruit_height, in fruit_rgb.

uniform sampler2D bark_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D bark_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D bark_roughness : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D bark_height : filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool use_pbr_bark = false;
uniform vec3 moss_color : source_color = vec3(0.30, 0.36, 0.15);
uniform vec3 fruit_color : source_color = vec3(0.17, 0.06, 0.09);
uniform float fruit_roughness = 0.5;
// Fruit drawn when the row holds more than this many fruit lots (schema 2).
uniform float fruit_threshold = 0.5;
uniform float kit_fruit_slots = 1.0;
// Median fruit-cluster height of the unit kit (kits.json fruit_mid).
uniform float kit_fruit_mid = 0.5;
// Schema 3 fruit reflectance is earthy-calibrated and dimmed by this: berries stay subtle.
uniform float fruit_value = 0.6;
// moss_fraction of the PlantMorphologyV3 projection tops out at 0.30 (morphology.hpp).
const float MOSS_FRACTION_MAX = 0.3;
// Display stem radius limits as fractions of height (a 1 mm stem on a 10 m tree is unreadable).
uniform vec2 girth_limits = vec2(0.006, 0.07);

varying flat float part;
varying flat vec2 dither_range;
varying flat float moss_amount;
varying flat vec3 moss_tone;
varying flat vec3 bark_tint;
varying flat vec3 fruit_tone;
varying flat float thorn_tint;
varying float along;
varying vec2 bark_uv;
varying vec3 local_normal;
varying vec3 gi_world_pos;
varying vec3 gi_world_nrm;
varying float gi_height;

void vertex() {
	DioramaPlant f = diorama_plant(INSTANCE_CUSTOM);
	vec2 s = diorama_scale(f);
	vec2 lod = diorama_lod(MODEL_MATRIX, MAIN_CAM_INV_VIEW_MATRIX[3].xyz);
	part = UV2.x;
	along = UV2.y;
	dither_range = diorama_fade_range(INSTANCE_CUSTOM.zw, lod.y);
	float radius = CUSTOM0.z;
	float stem = clamp(f.stem_radius, girth_limits.x * f.height, girth_limits.y * f.height);
	// The kit trunk already tapers about 0.25 tip/base; the row's own taper rescales along it.
	float taper = mix(1.0, clamp(f.tip_radius / max(f.stem_radius, 1e-5) / 0.3, 0.5, 2.0), along);
	float girth = stem / kit_trunk_radius * taper;
	vec3 p;
	vec3 n = diorama_normal(NORMAL, s);
	if (part > 1.5) {
		// Fruit: centre = (axis x, pivot y, axis z); keep the baked shape, set its radius.
		vec3 centre = vec3(VERTEX.x - NORMAL.x * radius, CUSTOM0.w, VERTEX.z - NORMAL.z * radius);
		bool shown = f.fruit_count > fruit_threshold && CUSTOM0.x * kit_fruit_slots < f.fruit_count && f.fruit_radius > 0.0;
		vec3 at = diorama_point(centre, s);
		if (f.v3) {
			// Clusters keep their spread but centre on the row's fruit-bearing height.
			at.y = clamp(at.y + f.fruit_height - kit_fruit_mid * s.y, f.fruit_radius, f.height);
		}
		p = at + (VERTEX - centre) * (f.fruit_radius / max(radius, 1e-5));
		n = NORMAL;
		if (!shown) {
			p = vec3(0.0);
		}
	} else if (f.v3 && f.stem_count < 0.5) {
		// Zero stems: no wood is drawn at all.
		p = vec3(0.0);
	} else {
		vec3 axis = VERTEX - NORMAL * radius;
		p = diorama_point(axis, s) + n * radius * girth;
	}
	if (lod.y <= 0.0) {
		p = vec3(0.0);
	}
	VERTEX = diorama_bend(p, f, MODEL_MATRIX, fract(dot(MODEL_MATRIX[3].xz, vec2(0.71, 0.47))));
	NORMAL = n;
	local_normal = n;
	gi_world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	gi_world_nrm = normalize(MODEL_NORMAL_MATRIX * n);
	gi_height = max(VERTEX.y, 0.0);
	// Square bark texels: v in circumferences of the base trunk, two repeats around.
	bark_uv = vec2(UV.x * 2.0, UV.y * 0.25 * f.height / (PI * stem));
	if (f.v3) {
		moss_amount = clamp(f.moss_fraction / MOSS_FRACTION_MAX, 0.0, 1.0);
		moss_tone = f.moss_rgb;
		bark_tint = clamp(f.bark_rgb / DIORAMA_DEFAULT_BARK, vec3(0.4), vec3(2.0));
		fruit_tone = diorama_earthy(f.fruit_rgb) * fruit_value;
	} else {
		moss_amount = smoothstep(0.01, 0.2, f.stem_radius);
		moss_tone = moss_color;
		bark_tint = vec3(1.0);
		fruit_tone = fruit_color;
	}
	thorn_tint = clamp(f.thorns, 0.0, 1.0);
}

void fragment() {
	if (diorama_dither_out(FRAGCOORD.xy, dither_range) || diorama_near_out(FRAGCOORD.xy, -VERTEX.z)) {
		discard;
	}
	if (part > 1.5) {
		ALBEDO = fruit_tone * (0.85 + 0.3 * UV.y);
		ROUGHNESS = fruit_roughness;
		SPECULAR = 0.35;
	} else {
		vec4 bark = texture(bark_albedo, bark_uv);
		float bark_mask = use_pbr_bark ? (1.0 - texture(bark_height, bark_uv).r) : bark.a;
		float bark_rgh = use_pbr_bark ? clamp(texture(bark_roughness, bark_uv).r, 0.55, 0.98) : 0.88;
		vec3 colour = bark.rgb * bark_tint * mix(vec3(1.0), vec3(0.78, 0.6, 0.55), thorn_tint * 0.6);
		// Moss: a band from the root that widens on old stems, favouring up-facing bark and real fissures.
		float reach = moss_amount * (1.0 - smoothstep(0.0, 0.18 + 0.3 * moss_amount, along)) + 0.25 * moss_amount * max(local_normal.y, 0.0);
		float moss = smoothstep(1.0 - reach - 0.08, 1.0 - reach + 0.08, bark_mask);
		ALBEDO = mix(colour, moss_tone * (0.7 + 0.6 * bark_mask), moss);
		NORMAL_MAP = texture(bark_normal, bark_uv).rgb;
		NORMAL_MAP_DEPTH = mix(use_pbr_bark ? 1.45 : 1.2, 0.45, moss);
		ROUGHNESS = mix(bark_rgh, 0.97, moss);
		SPECULAR = 0.3;
		// Root and crotch occlusion: bark darkens into the ground and inside deep bark crevices.
		float crevice_ao = use_pbr_bark ? mix(0.68, 1.0, texture(bark_height, bark_uv).r) : 1.0;
		AO = mix(0.55, 1.0, smoothstep(0.0, 0.08, along)) * crevice_ao;
		AO_LIGHT_AFFECT = 0.45;
	}
	CanopyGiSample gi = sample_canopy_gi(gi_world_pos.xz, normalize(gi_world_nrm), gi_height);
	AO *= mix(0.84, 1.0, gi.sky_vis);
	EMISSION = gi.bounce * max(ALBEDO, vec3(0.06));
}
