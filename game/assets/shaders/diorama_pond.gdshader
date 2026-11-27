shader_type spatial;
render_mode depth_draw_opaque, cull_back;
// Earthy Naturalist Diorama pond: an opaque mirror so Forward+ screen-space reflections carry
// the trees and sky (Compatibility falls back to the sky radiance). Body colour runs from a
// muddy olive margin to misty slate-teal deeps by real depth: COLOR.a = water depth / 3 m from
// the sim water map (TRUTH, as look_water). Ripples are AMBIENT on world_time (sim time), so
// pausing freezes them.

uniform sampler2D water_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 margin_color : source_color = vec3(0.2, 0.19, 0.12);
uniform vec3 shallow_color : source_color = vec3(0.1, 0.15, 0.13);
uniform vec3 deep_color : source_color = vec3(0.035, 0.075, 0.085);
uniform float ripple_strength = 0.3;
global uniform float world_time;
global uniform vec4 look_wind;

varying vec3 world_point;
varying float depth;

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	depth = COLOR.a;
}

void fragment() {
	vec2 p = world_point.xz;
	vec2 drift = look_wind.xy * world_time;
	vec3 a = texture(water_normal, p / 6.5 + drift * 0.012).rgb;
	vec3 b = texture(water_normal, p / 2.3 - drift.yx * 0.02 + vec2(0.31, 0.57)).rgb;
	NORMAL_MAP = normalize(a + b - 1.0) * 0.5 + 0.5;
	float d = clamp(depth, 0.0, 1.0);
	NORMAL_MAP_DEPTH = ripple_strength * (0.4 + 0.6 * look_wind.z) * smoothstep(0.0, 0.1, d);
	vec3 body = mix(shallow_color, deep_color, smoothstep(0.05, 0.6, d));
	ALBEDO = mix(margin_color, body, smoothstep(0.0, 0.06, d));
	// A still, clean surface reflects crisply; the silty margin goes matte into the mud.
	ROUGHNESS = mix(0.45, 0.04, smoothstep(0.0, 0.08, d));
	SPECULAR = 0.5;
	METALLIC = 0.0;
}
