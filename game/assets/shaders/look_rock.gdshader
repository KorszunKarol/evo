shader_type spatial;
#include "res://assets/shaders/look_light.gdshaderinc"
// The island keel: AMBIENT geology sculpted offline in Blender
// (tools/look/blender/island_keel.py). Vertex COLOR carries the bake:
//   R ambient occlusion, G convexity (0.5 flat, >0.5 ridge, <0.5 crevice), B up-facing ledge.
// Painted-rock treatment: warm lit ridges, cool deep crevices, moss on ledges,
// and the mass cools and darkens as it hangs lower into the cloud sea.

uniform sampler2D macro_noise : filter_linear_mipmap, repeat_enable;
uniform float rim_y = 0.0;

global uniform vec3 look_sky_horizon;
global uniform float look_mask_pass;

varying vec3 world_point;
varying vec3 world_normal;

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	world_normal = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}

void fragment() {
	float ao = COLOR.r;
	float convex = COLOR.g;
	float ledge = COLOR.b;
	float below = rim_y - world_point.y;
	// Triplanar macro variation: no UVs on the sculpt.
	vec3 w = pow(abs(world_normal), vec3(3.0));
	w /= dot(w, vec3(1.0));
	vec4 m = texture(macro_noise, world_point.yz * 0.03) * w.x
		+ texture(macro_noise, world_point.xz * 0.03) * w.y
		+ texture(macro_noise, world_point.xy * 0.03) * w.z;
	vec3 warm = vec3(0.42, 0.31, 0.21);
	vec3 cool = vec3(0.17, 0.15, 0.16);
	vec3 rock = mix(cool, warm, smoothstep(0.35, 0.75, m.r * 0.6 + convex * 0.6));
	// Iron-stained streaks running down the faces.
	rock = mix(rock, vec3(0.42, 0.24, 0.14), smoothstep(0.6, 0.85, m.a) * 0.45);
	// Ridges catch light, crevices fall into a cool shadow tone.
	rock *= mix(0.55, 1.18, smoothstep(0.3, 0.75, convex));
	// Moss and fern on the up-facing ledges, only in the upper keel.
	float moss = smoothstep(0.6, 0.95, ledge) * smoothstep(0.55, 0.75, m.g) * (1.0 - smoothstep(3.0, 12.0, below));
	rock = mix(rock, vec3(0.16, 0.24, 0.07), moss * 0.7);
	// Hanging lower: cooler, darker, absorbed into the air under the island.
	float hang = smoothstep(4.0, 26.0, below);
	rock = mix(rock, rock * vec3(0.62, 0.68, 0.82), hang);
	ALBEDO = rock;
	AO = mix(1.0, ao, 0.85);
	AO_LIGHT_AFFECT = 0.35;
	ROUGHNESS = 0.93;
	SPECULAR = 0.2;
	// Sky bounce from the cloud sea below lifts the underside (no radiance probe sees it).
	float down = clamp(-world_normal.y, 0.0, 1.0);
	EMISSION = rock * look_sky_horizon * (0.05 + 0.12 * down) * ao;
	if (look_mask_pass > 0.5) {
		ALBEDO = vec3(0.0);
		EMISSION = vec3(0.0);
		SPECULAR = 0.0;
	}
}
