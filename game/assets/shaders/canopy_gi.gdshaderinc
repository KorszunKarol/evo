// Live 7-band FloraV3 two-stream canopy green bounce-light GI & sky visibility.
// Populated by CanopyGiDirector.gd from EvolutionSimNode.get_canopy_gi_state().
// Inert when canopy_gi_active is false so probes and non-V3 modes stay unchanged.

global uniform float daylight;
uniform bool canopy_gi_active = false;
uniform vec2 canopy_gi_size = vec2(160.0);
uniform float canopy_gi_mid_height = 1.95;
uniform float canopy_gi_strength = 6.2;
uniform sampler2D canopy_gi_ground_down : filter_linear, repeat_disable;
uniform sampler2D canopy_gi_ground_up : filter_linear, repeat_disable;
uniform sampler2D canopy_gi_mid_down : filter_linear, repeat_disable;

struct CanopyGiSample {
	vec3 bounce;      // Linear diffuse bounce irradiance (green-tinted under foliage)
	float sky_vis;    // Hemisphere sky visibility [0, 1]
	float sun_trans;  // Mean canopy direct transmission [0, 1]
};

CanopyGiSample sample_canopy_gi(vec2 world_xz, vec3 world_normal, float height_above_ground) {
	CanopyGiSample out_gi;
	out_gi.bounce = vec3(0.0);
	out_gi.sky_vis = 1.0;
	out_gi.sun_trans = 1.0;
	if (!canopy_gi_active) {
		return out_gi;
	}
	vec2 uv = clamp(world_xz / max(canopy_gi_size, vec2(1.0)), vec2(0.0), vec2(1.0));
	vec4 gd = texture(canopy_gi_ground_down, uv);
	vec4 gu = texture(canopy_gi_ground_up, uv);
	vec4 md = texture(canopy_gi_mid_down, uv);
	float h = max(height_above_ground, 0.0);
	float mid_t = smoothstep(0.0, max(canopy_gi_mid_height, 0.25), h);
	float top_fade = 1.0 - smoothstep(canopy_gi_mid_height, 8.5, h);
	vec3 down_irrad = mix(gd.rgb, md.rgb, mid_t) * top_fade;
	vec3 up_irrad = gu.rgb * (1.0 - smoothstep(0.0, 6.0, h));
	float sky_vis = mix(mix(gd.a, md.a, mid_t), 1.0, 1.0 - top_fade);
	float up_factor = clamp(0.5 + 0.5 * world_normal.y, 0.0, 1.0);
	// Two-stream scattered chlorophyll bounce + soft forest sky-fill lift under deep shade.
	float under_canopy = 1.0 - clamp(sky_vis, 0.0, 1.0);
	vec3 scattered = mix(up_irrad, down_irrad, up_factor) * (canopy_gi_strength / PI);
	vec3 forest_fill = vec3(0.042, 0.072, 0.036) * under_canopy * mix(0.25, 1.0, clamp(daylight, 0.0, 1.0));
	out_gi.bounce = min(scattered + forest_fill, vec3(0.55));
	out_gi.sky_vis = clamp(sky_vis, 0.0, 1.0);
	out_gi.sun_trans = clamp(gu.a, 0.0, 1.0);
	return out_gi;
}
