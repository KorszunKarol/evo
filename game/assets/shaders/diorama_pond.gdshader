shader_type spatial;
render_mode cull_back, depth_draw_always, ambient_light_disabled;

uniform sampler2D water_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 deep_color = vec3(0.013, 0.073, 0.077);
global uniform float world_time;
global uniform vec4 look_wind;
global uniform vec3 sun_direction;
global uniform vec3 look_sky_horizon;
global uniform vec3 look_sky_zenith;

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

float caustic_light(vec3 bed, float depth, vec3 toward_sun, float time) {
	vec3 entering = refract(-toward_sun, vec3(0.0, 1.0, 0.0), 1.0 / 1.333);
	vec2 p = bed.xz + depth * entering.xz / min(entering.y, -0.1);
	// Two travelling wave families focus light where neighbouring rays meet.
	vec2 q = p * 9.5;
	float a = sin(q.x + 0.83 * q.y + time * 1.5 + 0.85 * sin(q.y * 0.81 - time));
	float b = sin(0.69 * q.x - q.y - time * 1.23 + 0.9 * sin(q.x * 0.63 + time));
	float phase = a + b * 0.68;
	float ridge = 1.0 - smoothstep(0.025, 0.19 + min(fwidth(phase), 0.12), abs(phase));
	float footprint = max(length(dFdx(q)), length(dFdy(q)));
	float resolved = 1.0 - smoothstep(0.5, 1.55, footprint);
	return ridge * resolved * exp(-depth * 1.55) * smoothstep(0.02, 0.38, toward_sun.y);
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
	vec2 drift = (vec2(0.65, 0.4) + look_wind.xy * 0.4) * world_time;
	vec2 capillary = texture(water_normal, p / 0.75 + drift * 0.08).rg * 2.0 - 1.0;
	vec2 swell = texture(water_normal, p / 5.2 - drift.yx * 0.026).rg * 2.0 - 1.0;
	vec2 wave = 0.024 * capillary + 0.055 * swell;
	vec3 world_n = normalize(vec3(wave.x, 1.0, wave.y));
	NORMAL = mat3(VIEW_MATRIX) * world_n;
	ROUGHNESS = mix(0.032, 0.066, clamp(look_wind.z, 0.0, 1.0));
	SPECULAR = 0.3;

#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
	vec3 surface = view_position(SCREEN_UV, FRAGCOORD.z, INV_PROJECTION_MATRIX);
	float raw_depth = textureLod(scene_depth, SCREEN_UV, 0.0).r;
	vec3 bed_view = view_position(SCREEN_UV, raw_depth, INV_PROJECTION_MATRIX);
	vec3 bed = (INV_VIEW_MATRIX * vec4(bed_view, 1.0)).xyz;
	float depth = raw_depth > 0.0 ? max(world_point.y - bed.y, 0.0) : 6.0;
	float path = raw_depth > 0.0 ? length(bed_view - surface) : 18.0;
	vec2 transmit_uv = SCREEN_UV;
	if (raw_depth > 0.0 && depth > 0.005) {
		// Shift the bed by the difference between the perturbed and flat refraction rays.
		vec3 flat_n = mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0);
		vec3 refraction = refract(-VIEW, NORMAL, 1.0 / 1.333) - refract(-VIEW, flat_n, 1.0 / 1.333);
		vec2 uv = project_uv(bed_view + refraction * min(path, 2.0), PROJECTION_MATRIX);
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
	vec3 transmission = exp(-vec3(0.89, 0.28, 0.43) * path);
	vec3 bed_color = textureLod(scene_color, transmit_uv, 0.0).rgb;
	float caustic = caustic_light(bed, depth, sun_direction, world_time);
	vec3 body = mix(deep_color, bed_color * (1.0 + caustic * 2.9) + vec3(0.15, 0.19, 0.11) * caustic, transmission);
	vec3 ray = reflect(-VIEW, NORMAL);
	vec3 sky = mix(look_sky_horizon, look_sky_zenith,
		smoothstep(0.0, 0.8, (mat3(INV_VIEW_MATRIX) * ray).y));
	float fresnel = 0.0204 + 0.9796 * pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 5.0);
	vec3 reflection = sky;
	if (fresnel > 0.027) {
		reflection = reflection_color(surface, ray, sky, PROJECTION_MATRIX,
			INV_PROJECTION_MATRIX, INV_VIEW_MATRIX, world_point.y);
	}
	float foam = (1.0 - smoothstep(0.02, 0.14, depth)) *
		smoothstep(0.17, 0.52, capillary.x + 0.35 * swell.y) * 0.44;
	ALBEDO = vec3(0.0);
	EMISSION = mix(mix(body, reflection, fresnel), vec3(0.61, 0.69, 0.62), foam);
	FOG = vec4(0.0);
#else
	ALBEDO = mix(deep_color, vec3(0.12, 0.17, 0.14), exp(-2.0 * map_depth));
#endif
}
