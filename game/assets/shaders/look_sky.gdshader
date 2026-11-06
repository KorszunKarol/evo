shader_type sky;
render_mode use_debanding;

// Analytic sky driven by LookDirector's colour script. Above the horizon: gradient,
// sun disc and glow, thin high cloud, stars and moon at night. Below: a sea of
// cloud the island floats over. The horizon band is exactly the fog colour, so
// the world dissolves into air instead of ending at a seam. Clouds never shade
// the terrain: the simulation has no cloud cover.

uniform vec3 zenith_color : source_color;
uniform vec3 horizon_color : source_color;
uniform vec3 cloud_lit_color : source_color;
uniform vec3 cloud_shade_color : source_color;
uniform vec3 sun_color : source_color;
uniform vec3 moon_color : source_color;
uniform vec3 sun_dir = vec3(0.0, 1.0, 0.0);
uniform vec3 moon_dir = vec3(0.0, 1.0, 0.0);
uniform float night = 0.0;
uniform float sun_disc_cos = 0.99955;
uniform float sun_glow = 0.55;
uniform float high_cloud_opacity = 0.38;
uniform float star_intensity = 1.6;
uniform float cloud_sea_scale = 0.055;
uniform float world_time = 0.0;
uniform sampler2D cloud_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D star_tex : filter_linear_mipmap;

float cloud_density(vec2 p) {
	float a = texture(cloud_tex, p).r;
	float b = texture(cloud_tex, p * 2.7 + vec2(0.37, 0.61)).r;
	return clamp(a * 0.72 + b * 0.38 - 0.08, 0.0, 1.0);
}

void sky() {
	vec3 d = normalize(EYEDIR);
	float h = d.y;
	float toward_sun = max(dot(d, sun_dir), 0.0);
	float sun_up = smoothstep(-0.12, 0.05, sun_dir.y);
	// Forward scattering brightens the horizon band toward the sun.
	float halo = pow(toward_sun, 6.0) * (1.0 - smoothstep(0.0, 0.5, abs(h)));
	vec3 band = horizon_color * (1.0 + halo * 0.9 * sun_up);

	vec3 col;
	if (h >= 0.0) {
		col = mix(band, zenith_color, pow(clamp(h, 0.0, 1.0), 0.5));
		col += sun_color * (pow(toward_sun, 12.0) * 0.35 + pow(toward_sun, 220.0) * 1.2) * sun_glow * sun_up;
		vec2 star_uv = vec2(atan(d.x, d.z) / TAU + 0.5, acos(clamp(h, -1.0, 1.0)) / PI);
		col += vec3(0.85, 0.9, 1.0) * texture(star_tex, star_uv).r * star_intensity * night * smoothstep(0.0, 0.25, h);
		float moon_disc = smoothstep(0.99925, 0.99945, dot(d, moon_dir));
		float moon_halo = pow(max(dot(d, moon_dir), 0.0), 60.0) * 0.12;
		col += moon_color * (moon_disc * 2.2 + moon_halo) * night;
		col += sun_color * smoothstep(sun_disc_cos, sun_disc_cos + 0.00012, toward_sun) * 22.0 * sun_up;
		// Thin high cloud, projected onto a dome and drifting with simulation time.
		vec2 p = d.xz / (h + 0.12) * 0.16 + vec2(world_time * 0.0009, world_time * 0.0004);
		float c = cloud_density(p) * smoothstep(0.03, 0.3, h) * high_cloud_opacity;
		vec3 cloud = mix(cloud_shade_color, cloud_lit_color, 0.55 + 0.45 * pow(toward_sun, 3.0));
		col = mix(col, cloud, c);
	} else {
		// Cloud sea below the island: a plane far underneath, lit from above.
		vec2 p = d.xz / max(-h, 0.025) * cloud_sea_scale + vec2(world_time * 0.0006, -world_time * 0.0003);
		float dens = cloud_density(p);
		float tops = smoothstep(0.25, 0.85, dens);
		vec3 sea = mix(cloud_shade_color, cloud_lit_color, tops * (0.7 + 0.3 * pow(toward_sun, 2.0)));
		sea += sun_color * pow(toward_sun, 24.0) * tops * 0.4 * sun_up;
		col = mix(band, sea, smoothstep(0.0, 0.32, -h));
	}
	COLOR = col;
}
