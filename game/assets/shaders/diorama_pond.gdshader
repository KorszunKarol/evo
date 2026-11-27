shader_type spatial;
render_mode cull_back, depth_draw_opaque, ambient_light_disabled;

uniform sampler2D water_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 deep_color = vec3(0.022, 0.088, 0.108);
global uniform float world_time;
global uniform float daylight;
global uniform vec4 look_wind;
global uniform vec3 sun_direction;
global uniform vec3 look_sky_horizon;
global uniform vec3 look_sky_zenith;
global uniform vec3 look_sun_color;

vec3 linear_sky(vec3 c) {
	return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform sampler2D scene_color : hint_screen_texture, repeat_disable, filter_linear;

// Godot 4.4 Forward+ uses reversed-Z with NDC depth in [0, 1].
vec3 view_position(vec2 uv, float depth, mat4 inverse_projection) {
	vec4 point = inverse_projection * vec4(uv * 2.0 - 1.0, depth, 1.0);
	return point.xyz / point.w;
}

vec2 project_uv(vec3 point, mat4 projection) {
	vec4 clip = projection * vec4(point, 1.0);
	return clip.xy / clip.w * 0.5 + 0.5;
}

bool on_screen(vec2 uv) {
	return all(greaterThan(uv, vec2(0.002))) && all(lessThan(uv, vec2(0.998)));
}

vec3 reflection_color(vec3 surface, vec3 ray, vec3 sky, mat4 projection,
		mat4 inverse_projection, mat4 inverse_view, float water_y) {
	float distance_m = 0.18;
	float previous_gap = 0.0;
	for (int i = 0; i < 28; i++) {
		vec3 point = surface + ray * distance_m;
		if (point.z > -0.05) {
			break;
		}
		vec2 uv = project_uv(point, projection);
		if (!on_screen(uv)) {
			break;
		}
		float depth = textureLod(scene_depth, uv, 0.0).r;
		vec3 hit = view_position(uv, depth, inverse_projection);
		float gap = hit.z - point.z;
		if (previous_gap <= 0.0 && gap > 0.0 && gap < 0.35 + distance_m * 0.12 &&
				depth > 0.0 && (inverse_view * vec4(hit, 1.0)).y > water_y + 0.025) {
			vec2 edge = min(uv, 1.0 - uv);
			float mask = smoothstep(0.002, 0.075, min(edge.x, edge.y));
			return mix(sky, textureLod(scene_color, uv, 0.0).rgb, mask);
		}
		previous_gap = gap;
		distance_m = distance_m * 1.19 + 0.075;
	}
	return sky;
}

vec2 hash22(vec2 p) {
	p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
	return fract(sin(p) * 43758.5453);
}

// Organic cellular Voronoi caustic network (non-periodic, zero parallel stripes).
float voronoi_caustic(vec2 x, float t) {
	vec2 n = floor(x);
	vec2 f = fract(x);
	float md1 = 8.0;
	float md2 = 8.0;
	for (int j = -1; j <= 1; j++) {
		for (int i = -1; i <= 1; i++) {
			vec2 g = vec2(float(i), float(j));
			vec2 o = hash22(n + g);
			o = 0.5 + 0.42 * sin(t + TAU * o);
			vec2 r = g + o - f;
			float d = dot(r, r);
			if (d < md1) {
				md2 = md1;
				md1 = d;
			} else if (d < md2) {
				md2 = d;
			}
		}
	}
	float edge = sqrt(md2) - sqrt(md1);
	return 1.0 - smoothstep(0.02, 0.24, edge);
}

float caustic_light(vec3 bed, float depth, float cam_dist, vec3 toward_sun, float time) {
	float dist_fade = 1.0 - smoothstep(8.0, 24.0, cam_dist);
	if (dist_fade <= 0.001 || depth > 1.8 || toward_sun.y <= 0.02) {
		return 0.0;
	}
	vec3 entering = refract(-toward_sun, vec3(0.0, 1.0, 0.0), 1.0 / 1.333);
	vec2 p = bed.xz + depth * entering.xz / min(entering.y, -0.15);
	mat2 rot = mat2(vec2(0.8, 0.6), vec2(-0.6, 0.8));
	float c1 = voronoi_caustic(p * 1.45 + vec2(time * 0.14, -time * 0.11), time * 1.15);
	float c2 = voronoi_caustic((rot * p) * 2.35 - vec2(time * 0.18, time * 0.13), time * 1.45);
	float net = clamp(c1 * 0.65 + c2 * 0.55, 0.0, 1.0);
	float shallow = smoothstep(0.02, 0.18, depth) * exp(-depth * 2.1);
	return net * net * shallow * dist_fade * smoothstep(0.03, 0.35, toward_sun.y);
}
#endif

varying vec3 world_point;
varying float map_depth;

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	map_depth = COLOR.a * 3.0;
}

void fragment() {
	vec2 p = world_point.xz;
	vec2 drift = (vec2(0.55, 0.35) + look_wind.xy * 0.35) * world_time;
	float cam_dist = distance(CAMERA_POSITION_WORLD, world_point);
	float detail_fade = 1.0 - smoothstep(25.0, 140.0, cam_dist);
	vec2 capillary = texture(water_normal, p / 2.4 + drift * 0.05).rg * 2.0 - 1.0;
	vec2 swell_uv = mat2(vec2(0.8, 0.6), vec2(-0.6, 0.8)) * p;
	vec2 swell = texture(water_normal, swell_uv / 7.5 - drift.yx * 0.020).rg * 2.0 - 1.0;
	vec2 wave = (0.011 * capillary * detail_fade + 0.036 * swell) * (1.0 - 0.55 * smoothstep(80.0, 320.0, cam_dist));
	vec3 world_n = normalize(vec3(wave.x, 1.0, wave.y));
	NORMAL = mat3(VIEW_MATRIX) * world_n;
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;

#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
	vec3 surface = view_position(SCREEN_UV, FRAGCOORD.z, INV_PROJECTION_MATRIX);
	float raw_depth = textureLod(scene_depth, SCREEN_UV, 0.0).r;
	vec3 bed_view = view_position(SCREEN_UV, raw_depth, INV_PROJECTION_MATRIX);
	vec3 bed = (INV_VIEW_MATRIX * vec4(bed_view, 1.0)).xyz;
	float depth = raw_depth > 0.0 ? max(world_point.y - bed.y, 0.0) : 6.0;
	float path = raw_depth > 0.0 ? length(bed_view - surface) : 18.0;
	vec2 transmit_uv = SCREEN_UV;
	if (raw_depth > 0.0 && depth > 0.005) {
		vec3 flat_n = mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0);
		vec3 refraction = refract(-VIEW, NORMAL, 1.0 / 1.333) - refract(-VIEW, flat_n, 1.0 / 1.333);
		vec2 uv = project_uv(bed_view + refraction * min(path, 1.8), PROJECTION_MATRIX);
		if (on_screen(uv)) {
			float candidate_depth = textureLod(scene_depth, uv, 0.0).r;
			vec3 candidate_view = view_position(uv, candidate_depth, INV_PROJECTION_MATRIX);
			vec3 candidate = (INV_VIEW_MATRIX * vec4(candidate_view, 1.0)).xyz;
			if (candidate_depth > 0.0 && candidate.y < world_point.y - 0.008) {
				bed = candidate;
				path = length(candidate_view - surface);
				transmit_uv = uv;
			}
		}
	}
	vec3 transmission = exp(-vec3(0.95, 0.34, 0.44) * path);
	vec3 bed_color = textureLod(scene_color, transmit_uv, 0.0).rgb;
	float caustic = caustic_light(bed, depth, cam_dist, sun_direction, world_time);
	vec3 deep_lit = deep_color * mix(0.28, 0.92, daylight);
	// Caustics only boost the actual lit bed reflectance (never bright white lines over dark shadows).
	vec3 bed_caustic = bed_color * (1.0 + caustic * 1.45);
	vec3 body = mix(deep_lit, bed_caustic, transmission);
	vec3 ray = reflect(-VIEW, NORMAL);
	vec3 world_ray = normalize(mat3(INV_VIEW_MATRIX) * ray);
	vec3 horizon_lin = linear_sky(look_sky_horizon);
	vec3 zenith_lin = linear_sky(look_sky_zenith);
	vec3 sky = mix(horizon_lin, zenith_lin, sqrt(max(world_ray.y, 0.0)));
	float fresnel = 0.022 + 0.978 * pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 5.0);
	vec3 reflection = sky;
	if (fresnel > 0.028) {
		reflection = reflection_color(surface, ray, sky, PROJECTION_MATRIX,
			INV_PROJECTION_MATRIX, INV_VIEW_MATRIX, world_point.y);
	}
	float glint = pow(max(dot(world_ray, sun_direction), 0.0), 110.0) * smoothstep(0.0, 0.14, sun_direction.y);
	float foam = (1.0 - smoothstep(0.01, 0.06, depth)) *
		smoothstep(0.32, 0.62, capillary.x + 0.32 * swell.y) * 0.14 * detail_fade;
	vec3 water = mix(body, reflection, fresnel) + look_sun_color * glint * 0.42;
	ALBEDO = vec3(0.0);
	ALPHA = 1.0;
	EMISSION = mix(water, horizon_lin * 0.72 + vec3(0.18), foam);
	FOG = vec4(0.0);
#else
	ALBEDO = mix(deep_color, vec3(0.10, 0.15, 0.14), exp(-2.0 * map_depth));
#endif
}
