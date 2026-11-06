shader_type spatial;
// Island terrain: meadow top, wet shore, slope rock, and a strata cliff skirt
// (UV2.x = 1 on the skirt). All variation comes from the offline macro
// texture; there is no runtime hash noise and no TIME.
// Vertex COLOR carries the biome tint WorldRenderer computes from sim biomes.

uniform sampler2D grass_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D dirt_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D grass_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D dirt_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D macro_noise : filter_linear_mipmap, repeat_enable;
uniform float water_level = 0.0;
uniform float top_rim = 0.0;

global uniform vec3 look_rim_color;

varying vec3 world_point;
varying vec3 world_normal;
varying float skirt;

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	world_normal = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
	skirt = UV2.x;
}

vec4 macro(vec2 p) {
	return texture(macro_noise, p);
}

void fragment() {
	vec2 uv = world_point.xz * 0.36;
	vec4 m = macro(world_point.xz * 0.011);
	vec4 m2 = macro(world_point.xz * 0.047 + vec2(0.31, 0.77));
	float slope = 1.0 - clamp(world_normal.y, 0.0, 1.0);

	// Meadow: scanned grass pulled toward a saturated, warm-to-cool palette with
	// large patches so the wide shot reads as a landscape, not a lawn.
	vec3 scan = texture(grass_albedo, uv, 0.8).rgb;
	vec3 lush = vec3(0.105, 0.20, 0.045);
	vec3 dry = vec3(0.30, 0.27, 0.10);
	vec3 cool = vec3(0.07, 0.17, 0.09);
	vec3 meadow = mix(lush, dry, smoothstep(0.42, 0.85, m.r) * 0.75);
	meadow = mix(meadow, cool, smoothstep(0.55, 0.95, m2.g) * 0.45);
	meadow *= mix(0.78, 1.18, m2.b);
	meadow = mix(meadow, meadow * COLOR.rgb * 2.6, 0.35);
	vec3 grass = mix(meadow, scan * meadow * 3.2, 0.42);

	vec3 dirt = texture(dirt_albedo, uv * 0.8, 0.8).rgb * vec3(0.78, 0.70, 0.58);
	vec3 rock = texture(rock_albedo, uv * 0.45, 1.0).rgb * vec3(0.74, 0.71, 0.66);

	// Worn dry tracks follow ridged veins of the macro field.
	float track = smoothstep(0.6, 0.85, m2.r) * smoothstep(0.5, 0.8, m.g) * 0.4;
	vec3 albedo = mix(grass, dirt, track);
	float rocky = smoothstep(0.32, 0.55, slope + (m2.b - 0.5) * 0.18);
	albedo = mix(albedo, rock, rocky);

	// Shore: dark wet mud right at the waterline, a pale dry bank above it.
	float above = world_point.y - water_level;
	float wet = 1.0 - smoothstep(0.0, 0.35 + m2.g * 0.25, above);
	float bank = (1.0 - smoothstep(0.25, 1.1 + m.g * 0.6, above)) * (1.0 - wet);
	vec3 bank_col = mix(dirt, vec3(0.42, 0.38, 0.28), 0.45);
	albedo = mix(albedo, bank_col, bank * 0.8);
	albedo = mix(albedo, dirt * 0.42, wet);
	float under = 1.0 - smoothstep(-0.6, 0.0, above);
	albedo = mix(albedo, vec3(0.08, 0.10, 0.07), under * 0.6);

	// Cliff skirt: banded sediment strata under a dark topsoil lip.
	float depth_below = top_rim - world_point.y;
	vec2 wall_uv = vec2(world_point.x + world_point.z, world_point.y) * 0.25;
	float wobble = macro(wall_uv * 0.08).a * 1.6;
	float strata = macro(vec2(0.13, (world_point.y + wobble) * 0.035)).g;
	vec3 sediment = mix(vec3(0.16, 0.11, 0.075), vec3(0.36, 0.28, 0.19), strata);
	sediment = mix(sediment, texture(rock_albedo, wall_uv, 1.0).rgb * 0.5, 0.3);
	vec3 topsoil = vec3(0.10, 0.07, 0.045);
	vec3 cliff = mix(topsoil, sediment, smoothstep(0.4, 1.6, depth_below));
	float keel = smoothstep(6.0, 40.0, depth_below);
	cliff *= mix(1.0, 0.35, keel);
	albedo = mix(albedo, cliff, skirt);

	ALBEDO = albedo;
	vec3 n_tex = mix(texture(grass_normal, uv, 1.2).rgb, texture(dirt_normal, uv * 0.8, 1.2).rgb, max(max(track, wet), rocky));
	NORMAL_MAP = mix(vec3(0.5, 0.5, 1.0), n_tex, 0.45 * (1.0 - skirt));
	// The skirt sits below the waterline, so the shore wet mask must not reach it
	// (a glossy cliff mirrors the pale sky and reads as a grey slab).
	float wet_top = wet * (1.0 - skirt);
	ROUGHNESS = mix(mix(mix(0.93, 0.86, rocky), 0.42, wet_top), 0.96, skirt);
	SPECULAR = mix(mix(0.2, 0.5, wet_top), 0.12 * (1.0 - keel), skirt);
	// The keel faces down into the bright sky dome; occlude its ambient so the
	// underside reads as a shadowed rock mass rather than a pale sky mirror.
	AO = mix(1.0, mix(0.85, 0.25, keel), skirt);
	AO_LIGHT_AFFECT = 0.0;
	// Faint sky rim on silhouettes keeps distant ridges off the fog.
	float fres = pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 4.0);
	EMISSION = look_rim_color * fres * 0.25 * (1.0 - skirt);
}
