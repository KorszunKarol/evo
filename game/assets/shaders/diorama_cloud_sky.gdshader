shader_type sky;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
render_mode use_quarter_res_pass, use_debanding, disable_fog;
#else
render_mode use_debanding, disable_fog;
#endif
#include "res://assets/shaders/diorama_clouds.gdshaderinc"

uniform vec3 horizon_color : source_color;
uniform vec3 zenith_color : source_color;
uniform vec3 cloud_shade_color : source_color;
uniform vec3 sun_color : source_color;
uniform vec3 moon_color : source_color;
uniform vec3 moon_dir;
uniform sampler2D star_tex : filter_linear_mipmap;
uniform float night;
uniform float star_intensity;
uniform float sun_disc_cos;
uniform float sun_glow;

float phase_hg(float c, float g) {
	float q = 1.0 + g * g - 2.0 * g * c;
	return (1.0 - g * g) / (4.0 * PI * q * sqrt(q));
}

vec4 march_clouds(vec3 eye, vec3 ray) {
	if (abs(ray.y) < 0.0001) { return vec4(0.0); }
	float t0 = (CLOUD_BASE - eye.y) / ray.y;
	float t1 = (CLOUD_BASE + CLOUD_THICKNESS - eye.y) / ray.y;
	float start = max(0.0, min(t0, t1));
	float end = min(24000.0, max(t0, t1));
	if (end <= start) { return vec4(0.0); }
	float ds = (end - start) / 12.0;
	float transmission = 1.0;
	vec3 radiance = vec3(0.0);
	float cosine = dot(ray, sun_direction);
	float phase = mix(phase_hg(cosine, -0.24), phase_hg(cosine, 0.66), 0.84);
	vec3 solar = 6.0 * sun_color * smoothstep(0.0, 0.12, sun_direction.y);
	for (int i = 0; i < 12; i++) {
		vec3 p = eye + ray * (start + (float(i) + 0.5) * ds);
		float u = clamp((p.y - CLOUD_BASE) / CLOUD_THICKNESS, 0.0, 1.0);
		vec2 weather = cloud_map(p.xz);
		float opacity = 1.0 - exp(-CLOUD_EXTINCTION * cloud_density(weather, u) * ds / CLOUD_THICKNESS);
		// Vertical residual of the two weather moments at this sample.
		float f1 = u * u * u * (2.0 - 1.5 * u);
		float f0 = u * u * (3.0 - 2.0 * u) - f1;
		float sun_tau = CLOUD_EXTINCTION * dot(weather, vec2(0.5 - f0, 0.5 - f1)) / max(sun_direction.y, 0.08);
		float powder = (1.0 - exp(-2.0 * sun_tau)) * exp(-0.35 * sun_tau);
		vec3 source = cloud_shade_color + solar * (phase * exp(-sun_tau) + 0.06 * powder);
		radiance += transmission * opacity * source;
		transmission *= 1.0 - opacity;
	}
	float alpha = 1.0 - transmission;
	float air = exp(-0.000045 * start);
	return vec4(mix(alpha * horizon_color, radiance, air), alpha);
}

void sky() {
	vec3 ray = EYEDIR;
	float sun_cos = max(dot(ray, sun_direction), 0.0);
	float sun_up = smoothstep(-0.12, 0.05, sun_direction.y);
	vec3 clear = mix(horizon_color, zenith_color, sqrt(max(ray.y, 0.0)));
	float halo = pow(sun_cos, 12.0) * 0.35 + pow(sun_cos, 220.0) * 1.2;
	clear += sun_color * halo * sun_glow * sun_up * smoothstep(-0.10, 0.02, ray.y);
	if (AT_CUBEMAP_PASS) {
		COLOR = clear;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
	} else if (AT_QUARTER_RES_PASS) {
		vec4 clouds = march_clouds(POSITION, ray);
		COLOR = clouds.rgb;
		ALPHA = clouds.a;
#endif
	} else {
		if (ray.y >= 0.0) {
			vec2 star_uv = vec2(atan(ray.x, ray.z) / TAU + 0.5, acos(clamp(ray.y, -1.0, 1.0)) / PI);
			clear += vec3(0.85, 0.9, 1.0) * texture(star_tex, star_uv).r * star_intensity * night
				* smoothstep(0.0, 0.25, ray.y);
			float moon_cos = dot(ray, moon_dir);
			clear += moon_color * night * (2.2 * smoothstep(0.99925, 0.99945, moon_cos)
				+ 0.12 * pow(max(moon_cos, 0.0), 60.0));
			clear += sun_color * smoothstep(sun_disc_cos, sun_disc_cos + 0.00012, sun_cos) * 22.0 * sun_up;
		}
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
		COLOR = QUARTER_RES_COLOR.rgb + (1.0 - QUARTER_RES_COLOR.a) * clear;
#else
		COLOR = clear;
#endif
	}
}
