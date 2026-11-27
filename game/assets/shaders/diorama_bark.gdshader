shader_type spatial;
render_mode depth_draw_opaque;
#include "res://assets/shaders/look_wind.gdshaderinc"
#include "res://assets/shaders/diorama_flora.gdshaderinc"
// Diorama wood and fruit (kit surface 0). Wood rings are re-thickened to the row's stem
// radius; fruit spheres to its fruit radius, one per fruit lot up to the kit's slots.
// Moss climbs girthier (older) stems from the root; thorny stems darken toward red-brown.

uniform sampler2D bark_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D bark_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 moss_color : source_color = vec3(0.30, 0.36, 0.15);
uniform vec3 fruit_color : source_color = vec3(0.17, 0.06, 0.09);
uniform float fruit_roughness = 0.5;
// Fruit drawn when the row holds more than this many fruit lots.
uniform float fruit_threshold = 0.5;
uniform float kit_fruit_slots = 1.0;
// Display stem radius limits as fractions of height (a 1 mm stem on a 10 m tree is unreadable).
uniform vec2 girth_limits = vec2(0.006, 0.07);

varying flat float part;
varying flat vec2 dither_range;
varying flat float moss_amount;
varying flat float thorn_tint;
varying float along;
varying vec2 bark_uv;
varying vec3 local_normal;

void vertex() {
	DioramaPlant f = diorama_plant(INSTANCE_CUSTOM);
	vec2 s = diorama_scale(f);
	part = UV2.x;
	along = UV2.y;
	dither_range = INSTANCE_CUSTOM.zw;
	float radius = CUSTOM0.z;
	float stem = clamp(f.stem_radius, girth_limits.x * f.height, girth_limits.y * f.height);
	float girth = stem / kit_trunk_radius;
	vec3 p;
	vec3 n = diorama_normal(NORMAL, s);
	if (part > 1.5) {
		// Fruit: centre = (axis x, pivot y, axis z); keep the baked shape, set its radius.
		vec3 centre = vec3(VERTEX.x - NORMAL.x * radius, CUSTOM0.w, VERTEX.z - NORMAL.z * radius);
		bool shown = f.fruit_count > fruit_threshold && CUSTOM0.x * kit_fruit_slots < f.fruit_count && f.fruit_radius > 0.0;
		p = diorama_point(centre, s) + (VERTEX - centre) * (f.fruit_radius / max(radius, 1e-5));
		n = NORMAL;
		if (!shown) {
			p = vec3(0.0);
		}
	} else {
		vec3 axis = VERTEX - NORMAL * radius;
		p = diorama_point(axis, s) + n * radius * girth;
	}
	VERTEX = diorama_bend(p, f, MODEL_MATRIX, fract(dot(MODEL_MATRIX[3].xz, vec2(0.71, 0.47))));
	NORMAL = n;
	local_normal = n;
	// Square bark texels: v in circumferences of the base trunk, two repeats around.
	bark_uv = vec2(UV.x * 2.0, UV.y * 0.25 * f.height / (PI * stem));
	moss_amount = smoothstep(0.01, 0.2, f.stem_radius);
	thorn_tint = clamp(f.thorns, 0.0, 1.0);
}

void fragment() {
	if (diorama_dither_out(FRAGCOORD.xy, dither_range)) {
		discard;
	}
	if (part > 1.5) {
		ALBEDO = fruit_color * (0.85 + 0.3 * UV.y);
		ROUGHNESS = fruit_roughness;
		SPECULAR = 0.35;
	} else {
		vec4 bark = texture(bark_albedo, bark_uv);
		vec3 colour = bark.rgb * mix(vec3(1.0), vec3(0.78, 0.6, 0.55), thorn_tint * 0.6);
		// Moss: a band from the root that widens on old stems, favouring up-facing bark.
		float reach = moss_amount * (1.0 - smoothstep(0.0, 0.18 + 0.3 * moss_amount, along)) + 0.25 * moss_amount * max(local_normal.y, 0.0);
		float moss = smoothstep(1.0 - reach - 0.08, 1.0 - reach + 0.08, bark.a);
		ALBEDO = mix(colour, moss_color * (0.7 + 0.6 * bark.a), moss);
		NORMAL_MAP = texture(bark_normal, bark_uv).rgb;
		NORMAL_MAP_DEPTH = mix(1.2, 0.4, moss);
		ROUGHNESS = mix(0.88, 0.97, moss);
		SPECULAR = 0.3;
		// Root and crotch occlusion: bark darkens into the ground.
		AO = mix(0.55, 1.0, smoothstep(0.0, 0.08, along));
		AO_LIGHT_AFFECT = 0.4;
	}
}
