// Shared viewer wind (AMBIENT: the simulation has no wind yet). Every swaying thing
// samples this one field so gust fronts visibly roll across grass, plants and trees
// together. Driven by world_time (interpolated sim time): pausing freezes it,
// and the same sim time always gives the same pose.
//   look_wind.xy  unit direction the wind blows toward (world xz)
//   look_wind.z   strength 0..1 (calm .. strong breeze)
//   look_wind.w   gust front speed (m/s)
//   look_gust     tileable gust field: R broad fronts, G fine turbulence
global uniform float world_time;
global uniform vec4 look_wind;
global uniform sampler2D look_gust : filter_linear_mipmap, repeat_enable;

// Gust fronts are ~60 m across, stretched across the wind so they read as bands.
const float WIND_GUST_SCALE = 60.0;

// x: broad gust 0..1 at this ground point, y: fine turbulence -0.5..0.5.
vec2 wind_sample(vec2 xz) {
	vec2 d = look_wind.xy;
	vec2 across = vec2(-d.y, d.x);
	vec2 q = vec2(dot(xz, d) - world_time * look_wind.w, dot(xz, across) * 0.45);
	vec4 g = texture(look_gust, q / WIND_GUST_SCALE);
	vec4 f = texture(look_gust, q / 9.0 + vec2(0.37, 0.11) - vec2(world_time * 0.21, 0.0));
	return vec2(g.r, f.g - 0.5);
}

// Horizontal bend (world xz) of a point at height fraction t (0 root .. 1 tip)
// on a stem rooted at root_xz. stiffness ~1 for grass, higher for woody plants.
// Quadratic in t so stems curve instead of shearing. phase decorrelates neighbours.
vec2 wind_bend(vec2 root_xz, float t, float stiffness, float phase) {
	vec2 w = wind_sample(root_xz);
	float gust = smoothstep(0.25, 0.9, w.x);
	float push = look_wind.z * (0.25 + 1.3 * gust) / stiffness;
	// Flutter: fast, small, stronger inside a gust.
	float flutter = sin(world_time * (5.3 + phase * 2.0) + phase * 6.283) * (0.08 + 0.18 * gust) + w.y * 0.5;
	vec2 dir = look_wind.xy;
	vec2 side = vec2(-dir.y, dir.x);
	return (dir * (push + flutter * look_wind.z) + side * flutter * 0.35 * look_wind.z / stiffness) * t * t;
}
