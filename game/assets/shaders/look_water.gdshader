shader_type spatial;
render_mode cull_disabled, depth_draw_opaque, specular_schlick_ggx;
// Pond surface, Painted Specimen style: jewel-clear teal that deepens with real
// depth. COLOR.a = water depth / 3 m from the sim water map (TRUTH: coverage,
// level, depth). Ripples, glints and foam are AMBIENT and run on world_time
// (interpolated sim time), so pausing the simulation freezes the water.

uniform sampler2D water_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D macro_noise : filter_linear_mipmap, repeat_enable;

global uniform float world_time;
global uniform vec3 sun_direction;
global uniform vec3 look_sky_horizon;
global uniform vec3 look_sky_zenith;
global uniform float daylight;

varying vec3 world_point;

// Linear palette: turquoise over pale sand, teal-blue in the deeps.
const vec3 SHALLOW = vec3(0.05, 0.25, 0.22);
const vec3 MID = vec3(0.02, 0.15, 0.16);
const vec3 DEEP = vec3(0.004, 0.05, 0.09);

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	float depth = clamp(COLOR.a, 0.0, 1.0);
	vec2 p = world_point.xz;
	float t = world_time;
	vec3 na = texture(water_normal, p * 0.09 + vec2(t * 0.011, t * 0.006)).rgb;
	vec3 nb = texture(water_normal, p * 0.23 - vec2(t * 0.008, -t * 0.013)).rgb;
	vec3 nc = texture(water_normal, p * 0.55 + vec2(-t * 0.02, t * 0.015)).rgb;
	vec3 n = normalize((na + nb + nc * 0.6) - vec3(1.3, 1.3, 0.0));
	NORMAL_MAP = n * 0.5 + 0.5;
	NORMAL_MAP_DEPTH = 0.35;

	// Body colour: three-stop absorption ramp over the real depth.
	vec3 body = mix(SHALLOW, MID, smoothstep(0.0, 0.35, depth));
	body = mix(body, DEEP, smoothstep(0.35, 0.9, depth));
	// Slow painted variation in the shallows (sunlit sand patches below).
	float patch = texture(macro_noise, p * 0.05).g;
	body *= mix(0.85, 1.2, patch * (1.0 - smoothstep(0.1, 0.5, depth)));

	float fres = 0.02 + 0.98 * pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 5.0);
	vec3 sky = mix(look_sky_horizon, look_sky_zenith, 0.4);
	// Jewel teal, not pool cyan: the sky only tints the surface at grazing angles.

	// Shoreline: a thin bright lip breaking up along the macro field.
	float breakup = texture(macro_noise, p * 0.06 + vec2(t * 0.002, 0.0)).b;
	float foam = (1.0 - smoothstep(0.0, 0.015 + breakup * 0.02, depth)) * smoothstep(0.4, 0.7, breakup + 0.1) * 0.7;

	ALBEDO = mix(body, vec3(0.75, 0.80, 0.74), foam);
	// The water reads as lit from within: a little of its own body colour emits so
	// it stays jewel-like in shade, scaled by daylight so night stays dark.
	EMISSION = sky * fres * 0.28 * (1.0 - foam) + body * 0.18 * daylight * (1.0 - foam);
	// Broad soft glints instead of pixel sparkle (which also aliased in motion).
	ROUGHNESS = mix(0.14, 0.7, foam);
	SPECULAR = 0.4;
	METALLIC = 0.0;
	ALPHA = clamp(mix(0.8, 0.97, smoothstep(0.0, 0.4, depth)) + foam * 0.3 + fres * 0.2, 0.0, 1.0);
}
