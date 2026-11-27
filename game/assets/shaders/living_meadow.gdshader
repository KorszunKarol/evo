shader_type spatial;
render_mode cull_disabled;
#include "res://assets/shaders/diorama_clouds.gdshaderinc"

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
uniform sampler2D ground_albedo : source_color, filter_linear, repeat_disable;
uniform vec4 ground_rect = vec4(0.0, 0.0, 1.0, 0.0);

varying float blade_t;
varying flat float seed;
varying flat float moisture;
varying flat float shade;
varying flat vec3 ground_tint;
varying flat float sunlight;
varying vec3 blade_normal;

float ribbon_coverage(float r2, float ecology, float rank) {
	float p = 1.0;
	p -= 0.55 * smoothstep(144.0, 576.0, r2);
	p -= 0.32 * smoothstep(576.0, 1600.0, r2);
	p -= 0.13 * smoothstep(1600.0, 3136.0, r2);
	return clamp(80.0 * ecology * max(p, 0.0) - rank, 0.0, 1.0);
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
	vec2 root_xz = tile.xz + (vec2(float(site % 7), float(site / 7)) + jitter) * (8.0 / 7.0);
	vec2 offset = root_xz - CAMERA_POSITION_WORLD.xz;
	float r2 = dot(offset, offset);
	vec2 grid = root_xz / cell_size;
	VERTEX = vec3(0.0);
	NORMAL = vec3(0.0, 1.0, 0.0);
	if (ribbon_coverage(r2, 1.0, rank) > 0.0 && all(lessThan(grid, grid_size - 1.0))) {
		ivec2 cell = ivec2(floor(grid));
		vec2 f = fract(grid);
		vec4 h = vec4(texelFetch(height_map, cell, 0).r,
			texelFetch(height_map, cell + ivec2(1, 0), 0).r,
			texelFetch(height_map, cell + ivec2(0, 1), 0).r,
			texelFetch(height_map, cell + ivec2(1, 1), 0).r);
		float height = triangle_height(f, h);
		if (height > water_level + 0.15) {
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
			vec2 slope = vec2(mix(h.y - h.x, h.w - h.z, f.y),
				mix(h.z - h.x, h.w - h.y, f.x)) / cell_size;
			float upland = smoothstep(0.15, 0.68, height - water_level);
			float cover = upland * (1.0 - smoothstep(0.08, 0.65, trail))
				* mix(1.0, 0.05, smoothstep(0.22, 0.78, shade))
				* (1.0 - 0.38 * smoothstep(0.85, 1.7, length(slope)))
				* mix(0.76, 1.0, smoothstep(0.10, 0.52, moisture))
				* mix(1.0, 0.65, litter * shade);
			float coverage = ribbon_coverage(r2, cover, rank);
			if (coverage > 0.0) {
				blade_t = UV.y;
				seed = float(hash >> 20u) / 4096.0;
				float t = blade_t;
				vec3 ground_normal = normalize(vec3(-slope.x, 1.0, -slope.y));
				vec3 up = normalize(mix(vec3(0.0, 1.0, 0.0), ground_normal, 0.26));
				float azimuth = TAU * jitter.y;
				vec2 facing = vec2(cos(azimuth), sin(azimuth));
				float gust = sin(dot(root_xz, vec2(0.18, 0.11)) - world_time * look_wind.w);
				gust += 0.36 * sin(dot(root_xz, vec2(-0.69, 0.52)) - world_time * (1.8 + seed));
				vec2 lean = facing * (0.45 + seed * 0.37) + look_wind.xy * look_wind.z * (0.75 + 0.46 * gust);
				vec3 bend = vec3(lean.x, 0.0, lean.y);
				bend -= up * dot(up, bend);
				float angle = max(0.025, length(bend) + 1.1 * trail);
				bend = normalize(bend + vec3(0.00001, 0.0, 0.0));
				vec3 across = normalize(cross(up, bend));
				float length_m = mix(0.19, 0.55, seed) * mix(0.77, 1.14, moisture)
					* mix(1.0, 0.38, trail) * mix(1.0, 0.69, shade);
				vec3 root = vec3(root_xz.x, height - 0.012, root_xz.y);
				float a = angle * t;
				vec3 centre = root + (length_m / angle) * (up * sin(a) + bend * (1.0 - cos(a)));
				float tuft = step(0.982, seed) * smoothstep(0.33, 0.66, t);
				float taper = mix(1.0 - 0.84 * t, 0.31 + 2.1 * tuft, step(0.96, seed));
				float width = mix(0.017, 0.033, jitter.x) * (1.0 + 0.55 * smoothstep(144.0, 1200.0, r2));
				VERTEX = centre + across * (UV.x * width * taper * coverage) - tile;
				vec3 face = normalize(cross(across, up * cos(a) + bend * sin(a)));
				blade_normal = normalize(ground_normal + face * (0.43 + t * 0.39));
				ground_tint = vec3(0.075, 0.082, 0.029);
				if (ground_rect.w > 0.0) {
					ground_tint = textureLod(ground_albedo, (root_xz - ground_rect.xy) / ground_rect.z, 0.0).rgb;
				}
				sunlight = mix(0.43, 1.0, cloud_shadow(root));
			}
		}
	}
}

void fragment() {
	NORMAL = normalize(mat3(VIEW_MATRIX) * blade_normal);
	vec3 green = mix(vec3(0.115, 0.18, 0.031), vec3(0.071, 0.139, 0.037), moisture);
	vec3 tip = mix(vec3(0.46, 0.36, 0.092), vec3(0.29, 0.36, 0.074), moisture);
	vec3 blade = mix(green, tip, blade_t * blade_t * mix(0.4, 1.0, seed));
	blade = mix(blade, vec3(0.62, 0.49, 0.18), step(0.96, seed) * smoothstep(0.58, 0.91, blade_t));
	blade = mix(blade, vec3(0.66, 0.60, 0.37), step(0.994, seed) * smoothstep(0.61, 0.9, blade_t));
	ALBEDO = mix(ground_tint, blade * mix(1.0, 0.69, shade), smoothstep(0.0, 0.55, blade_t));
	ROUGHNESS = 0.89;
	SPECULAR = 0.15;
	if (look_mask_pass > 0.5) {
		ALBEDO = vec3(0.0);
	}
}

void light() {
	float diffuse = clamp((dot(NORMAL, LIGHT) + 0.27) / 1.27, 0.0, 1.0);
	float transmission = pow(clamp(dot(-LIGHT, VIEW), 0.0, 1.0), 3.0) * (0.18 + 0.28 * blade_t);
	float visibility = LIGHT_IS_DIRECTIONAL ? sunlight : 1.0;
	DIFFUSE_LIGHT += (diffuse + transmission) * LIGHT_COLOR * (ATTENUATION * visibility / PI);
}
