shader_type spatial;
render_mode cull_disabled, depth_draw_opaque, specular_schlick_ggx;
// Pond surface. COLOR.a = water depth / 3 m from the sim water map.
// Animation runs on the global world_time (interpolated sim time), so pausing the
// simulation freezes the water with everything else. No TIME, no hash noise.

uniform sampler2D water_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D macro_noise : filter_linear_mipmap, repeat_enable;

global uniform float world_time;
global uniform vec3 sun_direction;
global uniform vec3 look_sky_horizon;
global uniform vec3 look_sky_zenith;

varying vec3 world_point;

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	float depth = clamp(COLOR.a, 0.0, 1.0);
	vec2 p = world_point.xz;
	float t = world_time;
	vec3 na = texture(water_normal, p * 0.11 + vec2(t * 0.011, t * 0.006)).rgb;
	vec3 nb = texture(water_normal, p * 0.27 - vec2(t * 0.008, -t * 0.013)).rgb;
	vec3 nc = texture(water_normal, p * 0.6 + vec2(-t * 0.02, t * 0.015)).rgb;
	vec3 n = normalize((na + nb + nc * 0.6) - vec3(1.3, 1.3, 0.0));
	NORMAL_MAP = n * 0.5 + 0.5;
	NORMAL_MAP_DEPTH = 0.55;

	vec3 shallow = vec3(0.07, 0.17, 0.13);
	vec3 deep = vec3(0.006, 0.03, 0.045);
	vec3 body = mix(shallow, deep, smoothstep(0.0, 0.7, depth));

	// Sky reflection approximated from the live colour script.
	float fres = 0.02 + 0.98 * pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 5.0);
	vec3 sky = mix(look_sky_horizon, look_sky_zenith, 0.35);

	// Shoreline foam band breaking up along the macro field.
	float breakup = texture(macro_noise, p * 0.06 + vec2(t * 0.002, 0.0)).b;
	float foam = (1.0 - smoothstep(0.0, 0.012 + breakup * 0.018, depth)) * smoothstep(0.45, 0.75, breakup + 0.1) * 0.55;

	ALBEDO = mix(body, vec3(0.62, 0.64, 0.58), foam);
	EMISSION = sky * fres * 0.32 * (1.0 - foam);
	ROUGHNESS = mix(0.06, 0.7, foam);
	SPECULAR = 0.6;
	METALLIC = 0.0;
	ALPHA = clamp(mix(0.55, 0.96, smoothstep(0.0, 0.5, depth)) + foam * 0.3 + fres * 0.2, 0.0, 1.0);
}
