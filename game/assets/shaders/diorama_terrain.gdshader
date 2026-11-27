shader_type spatial;
render_mode depth_draw_opaque;
#include "res://assets/shaders/canopy_gi.gdshaderinc"
#include "res://assets/shaders/diorama_clouds.gdshaderinc"
// The landscape fields carry the simulation's moisture, shade and trail history.
uniform sampler2D ground_detail : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D macro_noise : filter_linear_mipmap, repeat_enable;
uniform float detail_metres = 2.2;
uniform float water_level = -1000.0;
uniform bool landscape_active = false;
uniform vec2 landscape_size = vec2(1.0);
uniform sampler2D landscape_humus : filter_linear, repeat_disable;
uniform sampler2D landscape_soil_moisture : filter_linear, repeat_disable;
uniform sampler2D landscape_compaction_trail : filter_linear, repeat_disable;
uniform sampler2D landscape_canopy_shade : filter_linear, repeat_disable;
uniform sampler2D landscape_soil_linear_rgb : filter_linear, repeat_disable;
uniform bool albedo_bake = false;
uniform sampler2D scent_trail : filter_linear, repeat_disable;
uniform sampler2D scent_air : filter_linear, repeat_disable;
uniform vec2 scent_trail_size = vec2(1.0);
uniform vec2 scent_air_size = vec2(1.0);
uniform float scent_overlay = 0.0;

uniform bool pbr_active = false;
uniform sampler2D meadow_diffuse : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D meadow_nor_gl : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D meadow_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D humus_diffuse : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D humus_nor_gl : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D humus_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D mud_diffuse : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D mud_nor_gl : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D mud_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D shore_diffuse : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D shore_nor_gl : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D shore_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D cliff_diffuse : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D cliff_nor_gl : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D cliff_rough : filter_linear_mipmap_anisotropic, repeat_enable;

// Linear palette (documentary: olive meadow, moss, straw, rich damp brown soil).
// The meadow mean matches diorama_foliage turf_color, so grass roots dissolve into the ground.
uniform vec3 meadow_color = vec3(0.075, 0.15, 0.026);
uniform vec3 meadow_sun_color = vec3(0.14, 0.23, 0.035);
uniform vec3 moss_color = vec3(0.035, 0.085, 0.018);
uniform vec3 straw_color = vec3(0.24, 0.2, 0.08);
uniform vec3 dirt_color = vec3(0.105, 0.062, 0.034);
uniform vec3 litter_color = vec3(0.14, 0.075, 0.03);
uniform vec3 pebble_color = vec3(0.2, 0.18, 0.15);
const float DIRT_FLOOR = 0.018;
// Turf is a canopy of upright blades, not a flat sheet: under a low sun it catches light like
// the blades standing in it. The meadow's shading normal leans this far toward the sun
// (diorama_foliage leans groundcover roots the same way), so the sward and its blades share
// one lit tone. AMBIENT shading only; bare soil keeps its true normal.
uniform float turf_sun_lean = 0.3;

varying vec3 world_point;
varying vec3 world_normal;
varying float cloud_vis;

const mat2 TILE_ROTATION = mat2(vec2(0.7071, 0.7071), vec2(-0.7071, 0.7071));
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

vec2 broad_uv(vec2 uv) {
	return TILE_ROTATION * (uv * 0.41) + vec2(0.37, 0.11);
}

vec3 dual_sample(sampler2D map, vec2 uv, float blend) {
	return mix(texture(map, uv).rgb, texture(map, broad_uv(uv)).rgb, blend);
}

vec2 dual_normal(sampler2D map, vec2 uv, float blend) {
	vec2 fine = texture(map, uv).rg * 2.0 - 1.0;
	vec2 broad = texture(map, broad_uv(uv)).rg * 2.0 - 1.0;
	return mix(fine, transpose(TILE_ROTATION) * broad, blend);
}

vec3 cliff_sample(sampler2D map, vec3 p, vec3 weights, float blend) {
	return dual_sample(map, p.zy, blend) * weights.x +
		dual_sample(map, p.xz, blend) * weights.y +
		dual_sample(map, p.xy, blend) * weights.z;
}

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	world_normal = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	cloud_vis = mix(0.72, 1.0, cloud_shadow(world_point));
}

void fragment() {
	vec2 p = world_point.xz;
	vec4 detail = texture(ground_detail, p / detail_metres);
	vec4 broad = texture(ground_detail, p / (detail_metres * 5.3) + vec2(0.37, 0.11));
	float macro = texture(macro_noise, p / 45.0).r;
	float trail = 0.0;
	float humus = 0.25;
	float wet = 0.2;
	float shade = 0.0;
	vec3 soil = dirt_color;
	if (landscape_active) {
		vec2 uv = p / landscape_size;
		trail = clamp(texture(landscape_compaction_trail, uv).r, 0.0, 1.0);
		humus = clamp(texture(landscape_humus, uv).r, 0.0, 1.0);
		wet = clamp(texture(landscape_soil_moisture, uv).r, 0.0, 1.0);
		shade = clamp(texture(landscape_canopy_shade, uv).r, 0.0, 1.0);
		// Earthy calibration of the soil's own colour: keep its hue, settle its value.
		vec3 raw = max(texture(landscape_soil_linear_rgb, uv).rgb, vec3(0.0));
		soil = mix(dirt_color, raw * (dot(dirt_color, vec3(0.333)) / max(dot(raw, vec3(0.333)), 1e-3)), 0.6);
	}
	float above = world_point.y - water_level;
	float shore = 1.0 - smoothstep(0.05, 0.4, above);
	wet = max(wet, shore);
	// Trails cut a crisp bare edge through the turf, broken only finely by the detail height.
	float bare = smoothstep(0.3, 0.42, trail + (detail.a - 0.5) * 0.18 + (broad.r - 0.5) * 0.08);
	bare = max(bare, shore * smoothstep(0.3, 0.6, broad.a + 0.3));
	float dry = smoothstep(0.5, 0.85, macro + 0.25 * broad.r) * (1.0 - shade) * (1.0 - wet);
	// Two detail scales so the turf tone never shows the 2.2 m tile.
	float turf = mix(detail.r, broad.r, 0.45);
	vec3 meadow = mix(meadow_color, meadow_sun_color, turf * (1.0 - 0.6 * shade));
	meadow = mix(meadow, moss_color * (0.8 + 0.4 * detail.r), clamp(shade * 0.85 + humus * 0.25, 0.0, 1.0));
	meadow = mix(meadow, straw_color * (0.75 + 0.5 * detail.r), dry * 0.3);
	meadow = mix(meadow, litter_color * (0.7 + 0.6 * detail.r), detail.b * shade * 0.8);
	vec3 dirt = soil * (0.75 + 0.5 * detail.a);
	dirt = mix(dirt, pebble_color * (0.8 + 0.4 * detail.a), detail.g * (1.0 - shore) * 0.7);
	vec3 albedo = mix(meadow, dirt, bare);
	// Damp humus darkens, but stays a readable brown.
	albedo *= mix(1.0, 0.6, clamp(wet * 0.75 + humus * 0.25, 0.0, 1.0) * mix(0.55, 1.0, bare));
	float roughness = mix(0.95, mix(0.9, 0.42, wet), bare);
	SPECULAR = mix(0.25, 0.45, wet * bare);
	vec3 up = normalize(world_normal);
	vec3 relief = vec3(0.0);
	float lean = 1.0 - bare;
	if (pbr_active) {
		vec2 uv = p / detail_metres;
		float blend = mix(0.2, 0.55, macro);
		float path = smoothstep(0.35, 0.55, trail);
		float litter = smoothstep(0.23, 0.68, shade) * mix(0.48, 0.85, humus);
		float bank = 1.0 - smoothstep(0.10, mix(0.32, 0.45, broad.r), above);
		float cliff = 1.0 - smoothstep(0.57, 0.80, up.y);

		// Preserve fine contrast from dry straw without inheriting its brown colour.
		float straw = dot(dual_sample(meadow_diffuse, uv, blend), LUMA);
		float straw_mean = dot(mix(texture(meadow_diffuse, uv, 4.0).rgb,
			texture(meadow_diffuse, broad_uv(uv), 4.0).rgb, blend), LUMA);
		vec3 grass = mix(meadow_color, meadow_sun_color, (0.45 + macro * 0.35) * (1.0 - shade));
		grass = mix(grass, moss_color, clamp(shade * 0.66 + humus * 0.23 + wet * 0.18, 0.0, 1.0));
		float straw_detail = (straw - straw_mean) * 0.8 + (straw - 0.129) * 0.42;
		albedo = grass * clamp(1.0 + straw_detail / 0.129, 0.58, 1.54);
		vec2 normal_xy = dual_normal(meadow_nor_gl, uv, blend);
		roughness = dual_sample(meadow_rough, uv, blend).r;
		if (litter > 0.0) {
			albedo = mix(albedo, dual_sample(humus_diffuse, uv, blend) * vec3(0.78, 0.70, 0.60), litter);
			normal_xy = mix(normal_xy, dual_normal(humus_nor_gl, uv, blend), litter);
			roughness = mix(roughness, dual_sample(humus_rough, uv, blend).r, litter);
		}
		if (path > 0.0) {
			vec3 mud = dual_sample(mud_diffuse, uv, blend);
			albedo = mix(albedo, mix(mud * 0.8, soil * (0.6 + 3.0 * dot(mud, LUMA)), 0.35), path);
			normal_xy = mix(normal_xy, dual_normal(mud_nor_gl, uv, blend), path);
			roughness = mix(roughness, dual_sample(mud_rough, uv, blend).r, path);
		}
		relief = vec3(normal_xy.x, 0.0, normal_xy.y);
		if (cliff > 0.0) {
			vec3 weights = pow(abs(up), vec3(4.0));
			weights /= dot(weights, vec3(1.0));
			vec3 cliff_uv = world_point / 3.2;
			albedo = mix(albedo, cliff_sample(cliff_diffuse, cliff_uv, weights, blend), cliff);
			roughness = mix(roughness, cliff_sample(cliff_rough, cliff_uv, weights, blend).r, cliff);
			vec2 nx = dual_normal(cliff_nor_gl, cliff_uv.zy, blend);
			vec2 ny = dual_normal(cliff_nor_gl, cliff_uv.xz, blend);
			vec2 nz = dual_normal(cliff_nor_gl, cliff_uv.xy, blend);
			vec3 rock_relief = vec3(0.0, nx.y, nx.x) * weights.x +
				vec3(ny.x, 0.0, ny.y) * weights.y + vec3(nz.x, nz.y, 0.0) * weights.z;
			relief = mix(relief, rock_relief, cliff);
		}
		if (bank > 0.0) {
			vec2 pebble_uv = p / 1.35;
			albedo = mix(albedo, dual_sample(shore_diffuse, pebble_uv, blend), bank);
			roughness = mix(roughness, dual_sample(shore_rough, pebble_uv, blend).r, bank);
			vec2 pebble_normal = dual_normal(shore_nor_gl, pebble_uv, blend);
			relief = mix(relief, vec3(pebble_normal.x, 0.0, pebble_normal.y), bank);
		}
		albedo *= mix(1.0, 0.64, max(shore, wet * 0.4));
		roughness = mix(roughness, 0.32, shore * smoothstep(-0.10, 0.02, above));
		SPECULAR = mix(0.3, 0.48, shore);
		lean = (1.0 - path) * (1.0 - litter) * (1.0 - cliff) * (1.0 - bank);
	} else {
		vec2 uv = p / detail_metres;
		const float TEXEL = 1.0 / 512.0;
		float hx = texture(ground_detail, uv + vec2(TEXEL, 0.0)).a - texture(ground_detail, uv - vec2(TEXEL, 0.0)).a;
		float hz = texture(ground_detail, uv + vec2(0.0, TEXEL)).a - texture(ground_detail, uv - vec2(0.0, TEXEL)).a;
		relief = vec3(-hx, 0.0, hz) * mix(1.5, 6.0, bare);
	}
	if (scent_overlay > 0.0) {
		vec2 trail_scent = texture(scent_trail, p / scent_trail_size).rg;
		vec2 air = texture(scent_air, p / scent_air_size).rg;
		vec3 tint = albedo * 0.55;
		tint = mix(tint, vec3(0.1, 0.75, 0.7), air.x * 0.5);
		tint = mix(tint, vec3(0.7, 0.25, 0.9), air.y * 0.6);
		tint = mix(tint, vec3(0.6, 1.0, 0.2), trail_scent.x * 0.9);
		tint = mix(tint, vec3(1.0, 0.12, 0.08), trail_scent.y * 0.95);
		albedo = mix(albedo, tint, scent_overlay);
	}
	albedo = max(albedo, vec3(DIRT_FLOOR, DIRT_FLOOR * 0.7, DIRT_FLOOR * 0.45));
	vec3 lit_normal = normalize(up + relief - up * dot(up, relief));
	if (sun_direction.y > 0.0) {
		lit_normal = normalize(mix(lit_normal, sun_direction, turf_sun_lean * lean));
	}
	NORMAL = normalize(mat3(VIEW_MATRIX) * lit_normal);
	ALBEDO = albedo_bake ? albedo : (albedo * cloud_vis);
	ROUGHNESS = roughness;
	AO = mix(0.83, 1.0, detail.a);
	AO_LIGHT_AFFECT = 0.25;
	CanopyGiSample gi = sample_canopy_gi(world_point.xz, lit_normal, 0.0);
	AO *= mix(0.84, 1.0, gi.sky_vis);
	EMISSION = gi.bounce * max(albedo, vec3(0.06));
	if (albedo_bake) {
		EMISSION = albedo;
		ALBEDO = vec3(0.0);
		SPECULAR = 0.0;
	}
}
