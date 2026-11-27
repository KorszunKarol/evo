shader_type spatial;
render_mode cull_disabled;
#include "res://assets/shaders/diorama_clouds.gdshaderinc"
#include "res://assets/shaders/canopy_gi.gdshaderinc"

global uniform float world_time;
global uniform vec4 look_wind;
global uniform float look_mask_pass;

uniform sampler2D height_map : filter_nearest, repeat_disable;
uniform vec2 grid_size;
uniform float cell_size;
uniform float water_level;
uniform vec2 landscape_size = vec2(0.0);
uniform sampler2D soil_moisture : filter_linear, repeat_disable;
uniform sampler2D compaction_trail : filter_linear, repeat_disable;
uniform sampler2D canopy_shade : filter_linear, repeat_disable;
uniform sampler2D humus : filter_linear, repeat_disable;
uniform bool herb_cover_active = false;
uniform vec2 herb_cover_size = vec2(0.0);
uniform sampler2D herb_cover : filter_linear, repeat_disable;
uniform sampler2D ground_albedo : source_color, filter_linear, repeat_disable;
uniform vec4 ground_rect = vec4(0.0, 0.0, 1.0, 0.0);

varying float blade_t;
varying flat float seed;
varying flat float moisture;
varying flat float shade;
varying flat vec3 ground_tint;
varying flat float sunlight;
varying vec3 blade_normal;
varying vec3 gi_world_pos;
varying float gi_height;

float ribbon_coverage(float r2, float ecology, float rank) {
	float p = 1.0;
	p -= 0.55 * smoothstep(144.0, 576.0, r2);
	p -= 0.32 * smoothstep(576.0, 1600.0, r2);
	p -= 0.13 * smoothstep(1600.0, 3136.0, r2);
	return clamp(64.0 * ecology * max(p, 0.0) - rank, 0.0, 1.0);
}

float triangle_height(vec2 f, vec4 h) {
	if (f.x + f.y <= 1.0) {
		return h.x + f.x * (h.y - h.x) + f.y * (h.z - h.x);
	}
	return h.w + (1.0 - f.x) * (h.z - h.w) + (1.0 - f.y) * (h.y - h.w);
}

uint hash_root(uint bits) {
	bits = (bits ^ (bits >> 16u)) * 0x7feb352du;
	bits = (bits ^ (bits >> 15u)) * 0x846ca68bu;
	return bits ^ (bits >> 16u);
}

void vertex() {
	vec3 tile = MODEL_MATRIX[3].xyz;
	int site = INSTANCE_ID % 49;
	float rank = float(INSTANCE_ID / 49);
	uint hash = hash_root(uint(tile.x) * 73856093u ^ uint(tile.z) * 19349663u ^ uint(INSTANCE_ID));
	vec2 jitter = vec2(float(hash & 1023u), float((hash >> 10u) & 1023u)) / 1024.0;
	vec2 tuft_xz = tile.xz + (vec2(float(site % 7), float(site / 7)) + jitter) * (8.0 / 7.0);
	int sub_blade = int(UV2.x + 0.5);
	uint bhash = hash_root(hash ^ (uint(sub_blade + 1) * 2654435761u));
	vec2 bjit = vec2(float(bhash & 1023u), float((bhash >> 10u) & 1023u)) / 1024.0;
	float fan_ang = float(sub_blade) * 2.0943951 + jitter.x * TAU;
	vec2 root_xz = tuft_xz + vec2(cos(fan_ang), sin(fan_ang)) * mix(0.015, 0.078, bjit.x);
	vec2 offset = tuft_xz - CAMERA_POSITION_WORLD.xz;
	float r2 = dot(offset, offset);
	vec2 grid = root_xz / cell_size;
	VERTEX = vec3(0.0);
	NORMAL = vec3(0.0, 1.0, 0.0);
	gi_world_pos = vec3(root_xz.x, water_level, root_xz.y);
	gi_height = 0.0;
	if (ribbon_coverage(r2, 1.0, rank) > 0.0 && all(greaterThanEqual(grid, vec2(0.0))) && all(lessThan(grid, grid_size - 1.0))) {
		ivec2 cell = ivec2(floor(grid));
		vec2 f = fract(grid);
		vec4 h = vec4(texelFetch(height_map, cell, 0).r,
			texelFetch(height_map, cell + ivec2(1, 0), 0).r,
			texelFetch(height_map, cell + ivec2(0, 1), 0).r,
			texelFetch(height_map, cell + ivec2(1, 1), 0).r);
		float height = triangle_height(f, h);
		if (height > water_level + 0.14) {
			moisture = 0.55;
			shade = 0.0;
			float trail = 0.0;
			float litter = 0.0;
			if (landscape_size.x > 0.0) {
				vec2 uv = root_xz / landscape_size;
				moisture = clamp(textureLod(soil_moisture, uv, 0.0).r, 0.0, 1.0);
				trail = clamp(textureLod(compaction_trail, uv, 0.0).r, 0.0, 1.0);
				shade = clamp(textureLod(canopy_shade, uv, 0.0).r, 0.0, 1.0);
				float stock = max(0.0, textureLod(humus, uv, 0.0).r);
				litter = stock / (stock + 0.4);
			}
			float herb_factor = 1.0;
			if (herb_cover_active && herb_cover_size.x > 0.0) {
				float herb_lai = max(0.0, textureLod(herb_cover, root_xz / herb_cover_size, 0.0).r);
				herb_factor = mix(0.28, 1.0, smoothstep(0.02, 0.42, herb_lai));
			}
			vec2 slope = vec2(mix(h.y - h.x, h.w - h.z, f.y),
				mix(h.z - h.x, h.w - h.y, f.x)) / cell_size;
			float upland = smoothstep(0.14, 0.62, height - water_level);
			float cover = upland * herb_factor * (1.0 - smoothstep(0.08, 0.62, trail))
				* mix(1.0, 0.08, smoothstep(0.22, 0.78, shade))
				* (1.0 - 0.42 * smoothstep(0.80, 1.65, length(slope)))
				* mix(0.76, 1.0, smoothstep(0.10, 0.52, moisture))
				* mix(1.0, 0.65, litter * shade);
			float coverage = ribbon_coverage(r2, cover, rank);
			if (coverage > 0.0) {
				blade_t = UV.y;
				seed = float(bhash >> 20u) / 4096.0;
				float t = blade_t;
				vec3 ground_normal = normalize(vec3(-slope.x, 1.0, -slope.y));
				vec3 up = normalize(mix(vec3(0.0, 1.0, 0.0), ground_normal, 0.28));
				float azimuth = TAU * jitter.y + float(sub_blade) * 2.0943951 + (bjit.y - 0.5) * 0.95;
				vec2 facing = vec2(cos(azimuth), sin(azimuth));
				float gust = sin(dot(root_xz, vec2(0.18, 0.11)) - world_time * look_wind.w);
				gust += 0.36 * sin(dot(root_xz, vec2(-0.69, 0.52)) - world_time * (1.8 + seed));
				vec2 lean = facing * (0.48 + seed * 0.42) + look_wind.xy * look_wind.z * (0.78 + 0.48 * gust);
				vec3 bend = vec3(lean.x, 0.0, lean.y);
				bend -= up * dot(up, bend);
				float angle = max(0.03, length(bend) + 1.1 * trail);
				bend = normalize(bend + vec3(0.00001, 0.0, 0.0));
				vec3 across = normalize(cross(up, bend));
				float blade_scale = sub_blade == 0 ? 1.0 : (sub_blade == 1 ? 0.80 : 0.64);
				float length_m = mix(0.17, 0.48, seed) * blade_scale * mix(0.78, 1.16, moisture)
					* mix(1.0, 0.38, trail) * mix(1.0, 0.70, shade);
				vec3 root = vec3(root_xz.x, height - 0.015, root_xz.y);
				float a = angle * t;
				vec3 centre = root + (length_m / angle) * (up * sin(a) + bend * (1.0 - cos(a)));
				// Slender curved grass blades with delicate narrow seed plumes on ~2.5% of tall blades.
				float plume = step(0.975, seed) * smoothstep(0.62, 0.85, t) * (1.0 - smoothstep(0.88, 1.0, t));
				float taper = (1.0 - 0.88 * t * t) + 0.32 * plume;
				float width = mix(0.0085, 0.016, bjit.x) * (1.0 + 0.85 * smoothstep(100.0, 1000.0, r2));
				VERTEX = centre + across * (UV.x * width * taper * coverage) - tile;
				vec3 face = normalize(cross(across, up * cos(a) + bend * sin(a)));
				blade_normal = normalize(ground_normal + face * (0.40 + t * 0.38));
				gi_world_pos = centre;
				gi_height = max(centre.y - height, 0.0);
				ground_tint = vec3(0.075, 0.115, 0.026);
				if (ground_rect.w > 0.0) {
					ground_tint = textureLod(ground_albedo, (root_xz - ground_rect.xy) / ground_rect.z, 0.0).rgb;
				}
				sunlight = mix(0.45, 1.0, cloud_shadow(root));
			}
		}
	}
}

void fragment() {
	vec3 world_nrm = normalize(blade_normal);
	NORMAL = normalize(mat3(VIEW_MATRIX) * world_nrm);
	vec3 green = mix(vec3(0.105, 0.175, 0.029), vec3(0.065, 0.135, 0.032), moisture);
	vec3 tip = mix(vec3(0.38, 0.34, 0.075), vec3(0.24, 0.33, 0.062), moisture);
	vec3 blade = mix(green, tip, blade_t * blade_t * mix(0.35, 0.92, seed));
	blade = mix(blade, vec3(0.48, 0.41, 0.16), step(0.975, seed) * smoothstep(0.62, 0.92, blade_t));
	ALBEDO = mix(ground_tint, blade * mix(1.0, 0.72, shade), smoothstep(0.0, 0.48, blade_t));
	ROUGHNESS = 0.88;
	SPECULAR = 0.14;
	CanopyGiSample gi = sample_canopy_gi(gi_world_pos.xz, world_nrm, gi_height);
	AO = mix(0.68, 1.0, smoothstep(0.0, 0.45, blade_t)) * mix(0.84, 1.0, gi.sky_vis);
	AO_LIGHT_AFFECT = 0.25;
	EMISSION = gi.bounce * max(ALBEDO, vec3(0.06));
	if (look_mask_pass > 0.5) {
		ALBEDO = vec3(0.0);
		EMISSION = vec3(0.0);
	}
}

void light() {
	float diffuse = clamp((dot(NORMAL, LIGHT) + 0.28) / 1.28, 0.0, 1.0);
	float transmission = pow(clamp(dot(-LIGHT, VIEW), 0.0, 1.0), 3.0) * (0.20 + 0.32 * blade_t);
	float visibility = LIGHT_IS_DIRECTIONAL ? sunlight : 1.0;
	DIFFUSE_LIGHT += (diffuse + transmission) * LIGHT_COLOR * (ATTENUATION * visibility / PI);
}
