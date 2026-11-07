shader_type spatial;
render_mode unshaded, cull_back, fog_disabled;
// Cumulus heads standing on the cloud sea (CumulusField, tools/look/blender/cumulus_kit.py).
// AMBIENT: the simulation has no clouds; they sit wholly below and beside the
// island and never shade it. Unshaded and lit by the colour script directly, the
// same way the raymarched sea is, so both layers always agree on colour.
//
// Mesh data: NORMAL is a soft proxy normal (whole heads shade as one form),
// COLOR.r ambient occlusion, COLOR.g height in the cloud (0 base .. 1 top),
// COLOR.b per-billow tone.

instance uniform float tone = 0.5;    // per-cloud brightness jitter
uniform float fade_distance = 5200.0; // air reaches the horizon colour by here

global uniform vec3 sun_direction;
global uniform vec3 look_sky_horizon;
global uniform vec3 look_sky_zenith;
global uniform vec3 look_cloud_lit;
global uniform vec3 look_cloud_shade;
global uniform vec3 look_sun_color;
global uniform float look_mask_pass;

varying vec3 world_point;
varying vec3 world_normal;

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	world_normal = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}

void fragment() {
	vec3 n = normalize(world_normal);
	vec3 cam = (INV_VIEW_MATRIX * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
	vec3 to_cam = normalize(cam - world_point);
	vec3 sun = normalize(sun_direction);
	float sun_up = smoothstep(-0.12, 0.06, sun.y);
	vec3 to_sun = normalize(vec3(sun.x, max(sun.y, 0.06), sun.z));
	float ao = COLOR.r;
	float height = COLOR.g;
	float billow = COLOR.b;

	// Painted two-value form: a soft terminator, billows nudging it a little so
	// the lit side breaks into heads instead of one smooth gradient.
	float ndl = dot(n, to_sun) * 0.5 + 0.5 + (billow - 0.5) * 0.12;
	float lit = smoothstep(0.55, 0.78, ndl) * mix(0.3, 1.0, smoothstep(0.4, 0.9, ao));
	vec3 col = mix(look_cloud_shade, look_cloud_lit, lit);
	// Shade facing the open sky picks up its blue; bases sink into cooler grey.
	col += look_sky_zenith * 0.22 * max(n.y, 0.0) * (1.0 - lit);
	col *= mix(0.8, 1.0, smoothstep(0.0, 0.35, height));
	col *= mix(0.94, 1.06, tone);
	// Silver lining: thin rims glow when the cloud is between us and the sun.
	float rim = pow(1.0 - clamp(dot(n, to_cam), 0.0, 1.0), 3.0);
	float behind = pow(clamp(dot(-to_cam, sun) * 0.5 + 0.5, 0.0, 1.0), 3.0);
	col += look_sun_color * rim * (0.12 + 0.55 * behind) * sun_up;
	// Air perspective: identical to the raymarched sea so the layers merge.
	float dist = length(world_point - cam);
	float air = clamp(1.0 - exp(-dist / fade_distance * 2.2), 0.0, 1.0);
	col = mix(col, look_sky_horizon, air);
	ALBEDO = col;
	if (look_mask_pass > 0.5) {
		ALBEDO = vec3(0.0);
	}
}
