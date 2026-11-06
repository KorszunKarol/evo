shader_type spatial;
render_mode cull_disabled, depth_prepass_alpha, depth_draw_always, diffuse_lambert_wrap;

// Compatibility has no alpha-to-coverage. Blend only a narrow, derivative-sized
// cutout edge; write depth so overlapping leaves remain properly occluded.
uniform sampler2D leaf_albedo : source_color, filter_linear_mipmap_anisotropic;
uniform sampler2D leaf_alpha : hint_default_white, filter_linear_mipmap_anisotropic;
uniform vec4 leaf_tint : source_color = vec4(1.0);
uniform float alpha_cutoff = 0.18;
// Island footprint (min x, min z, max x, max z): scenery never hangs past the cut faces.
global uniform vec4 look_world_bounds;
varying vec3 world_point;

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	if (any(lessThan(world_point.xz, look_world_bounds.xy)) || any(greaterThan(world_point.xz, look_world_bounds.zw))) {
		discard;
	}
	// Colour is pre-filled under transparent texels (PlantRenderer.bled_texture).
	vec4 leaf = vec4(texture(leaf_albedo, UV).rgb, texture(leaf_alpha, UV).a) * leaf_tint;
	float edge_width = max(fwidth(leaf.a) * 0.75, 0.015);
	float coverage = smoothstep(alpha_cutoff - edge_width, alpha_cutoff + edge_width, leaf.a);
	if (coverage < 0.03) {
		discard;
	}
	ALBEDO = leaf.rgb;
	ALPHA = coverage;
	ROUGHNESS = 0.92;
	SPECULAR = 0.1;
	BACKLIGHT = ALBEDO * 0.45;
}
