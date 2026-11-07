shader_type sky;
render_mode use_debanding;

// Analytic sky driven by LookDirector's colour script. Above the horizon: gradient,
// sun disc and glow, thin high cloud, stars and moon at night. Below: plain air;
// the cloud sea is a raymarched mesh (look_cloud_sea). The horizon band is exactly the fog colour, so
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
uniform float world_time = 0.0;
uniform sampler2D cloud_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D star_tex : filter_linear_mipmap;
// Distant cumulus skyline (AMBIENT): towers standing on the cloud sea at the horizon.
uniform sampler2D cumulus_tex : filter_linear_mipmap, repeat_enable;
uniform float skyline_height = 0.17;   // tallest tower top, as sin(elevation)

float cloud_density(vec2 p) {
	float a = texture(cloud_tex, p).r;
	float b = texture(cloud_tex, p * 2.7 + vec2(0.37, 0.61)).r;
	return clamp(a * 0.72 + b * 0.38 - 0.08, 0.0, 1.0);
}

// Skyline profile around the horizon: a few massive towers carrying billow heads.
// Integer azimuth frequencies keep it seamless around the full circle.
float skyline_top(float az, float scale, float seed) {
	float mass = texture(cumulus_tex, vec2(az * max(1.0, round(3.0 * scale)), seed)).r;
	float heads = texture(cumulus_tex, vec2(az * round(11.0 * scale), seed + 0.31)).r;
	float tufts = texture(cumulus_tex, vec2(az * round(29.0 * scale), seed + 0.57)).r;
	float t = pow(mass, 1.7) * 0.75 + heads * 0.2 + tufts * 0.05;
	return skyline_height * t - 0.01;
}

// Cumulus wall seen edge-on: lit heads, cool shadowed bases, haze toward the horizon.
vec4 skyline(vec3 d, float az, float toward_sun, float sun_up, vec3 band, float scale, float seed, float haze) {
	float h = d.y;
	float top = skyline_top(az, scale, seed);
	float edge = 0.0025 + 0.004 * haze;
	float a = 1.0 - smoothstep(top - edge, top + edge, h);
	if (a <= 0.0) {
		return vec4(0.0);
	}
	// Depth into the tower from its top, and billow lumps inside it.
	float into = clamp((top - h) / max(top + 0.02, 0.02), 0.0, 1.0);
	float lump = texture(cumulus_tex, vec2(az * round(41.0 * scale), h * 9.0 + seed)).r;
	// Sun side: the slope of the skyline tells which flank faces the sun azimuth.
	float e = 0.002;
	float slope = (skyline_top(az + e, scale, seed) - skyline_top(az - e, scale, seed)) / (2.0 * e);
	vec2 sun_flat = normalize(vec2(sun_dir.x, sun_dir.z) + vec2(1e-4));
	vec2 right = vec2(cos(az * TAU), -sin(az * TAU));
	float facing = clamp(-slope * 0.02 * dot(right, sun_flat), -1.0, 1.0);
	float lit = clamp(0.92 - into * 1.1 + facing * 0.35 + (lump - 0.5) * 0.5, 0.0, 1.0);
	lit = smoothstep(0.1, 0.9, lit);
	vec3 col = mix(cloud_shade_color, cloud_lit_color, lit);
	// Silver lining on heads toward the sun.
	col += sun_color * pow(toward_sun, 5.0) * (1.0 - into) * 0.5 * sun_up;
	// Distance haze and the base dissolving into the horizon band.
	col = mix(col, band, clamp(haze + smoothstep(0.02, -0.03, h) * 0.6, 0.0, 1.0));
	return vec4(col, a);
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
		// Below the horizon the cloud sea mesh covers the view; past its fade
		// distance the air is exactly the horizon colour, deepening only slightly.
		col = mix(band, band * 0.82, smoothstep(0.0, 0.6, -h));
	}
	// Two skyline ranks: a far hazy one and a nearer, taller, crisper one.
	float az = atan(d.x, d.z) / TAU;
	vec4 far_rank = skyline(d, az, toward_sun, sun_up, band, 1.0, 0.13, 0.45);
	col = mix(col, far_rank.rgb, far_rank.a);
	vec4 near_rank = skyline(d, az + 0.37, toward_sun, sun_up, band, 0.6, 0.71, 0.18);
	col = mix(col, near_rank.rgb, near_rank.a);
	COLOR = col;
}
