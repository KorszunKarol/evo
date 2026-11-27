global uniform sampler2D cloud_weather_tex : filter_linear, repeat_enable;
global uniform vec2 cloud_advection;
global uniform bool diorama_clouds_enabled;
global uniform vec3 sun_direction;

const float CLOUD_BASE = 900.0;
const float CLOUD_THICKNESS = 240.0;
const float CLOUD_EXTINCTION = 2.4;
const float CLOUD_PERIOD = 8192.0;

vec2 cloud_map(vec2 world_xz) {
	return textureLod(cloud_weather_tex, (world_xz - cloud_advection) / CLOUD_PERIOD, 0.0).rg;
}

float cloud_density(vec2 weather, float height_fraction) {
	return 6.0 * height_fraction * (1.0 - height_fraction) * mix(weather.x, weather.y, height_fraction);
}

// Gauss–Legendre integration over the portion of the slab above the receiver.
float cloud_shadow(vec3 world_pos) {
	float mu = sun_direction.y;
	if (!diorama_clouds_enabled || mu <= 0.0 || world_pos.y >= CLOUD_BASE + CLOUD_THICKNESS) {
		return 1.0;
	}
	float bottom = clamp((world_pos.y - CLOUD_BASE) / CLOUD_THICKNESS, 0.0, 1.0);
	float span = 1.0 - bottom;
	vec2 slope = sun_direction.xz / max(mu, 0.01);
	float tau = 0.0;
	for (int i = 0; i < 3; i++) {
		float u = bottom + span * (0.5 + float(i - 1) * 0.38729833462);
		vec2 sample_pos = world_pos.xz + (CLOUD_BASE + CLOUD_THICKNESS * u - world_pos.y) * slope;
		tau += (i == 1 ? 4.0 / 9.0 : 5.0 / 18.0) * cloud_density(cloud_map(sample_pos), u);
	}
	return mix(1.0, exp(-CLOUD_EXTINCTION * span * tau / max(mu, 0.01)), smoothstep(0.0, 0.08, mu));
}
