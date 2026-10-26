shader_type spatial;
render_mode cull_disabled, depth_prepass_alpha, depth_draw_always, diffuse_lambert_wrap;

// Compatibility has no alpha-to-coverage. Blend only a narrow, derivative-sized
// cutout edge; write depth so overlapping leaves remain properly occluded.
uniform sampler2D leaf_albedo : source_color, filter_linear_mipmap_anisotropic;
uniform vec4 leaf_tint : source_color = vec4(1.0);
uniform float alpha_cutoff = 0.18;

void fragment() {
	vec4 leaf = texture(leaf_albedo, UV) * leaf_tint;
	float edge_width = max(fwidth(leaf.a) * 0.75, 0.015);
	float coverage = smoothstep(alpha_cutoff - edge_width, alpha_cutoff + edge_width, leaf.a);
	if (coverage < 0.03) {
		discard;
	}
	ALBEDO = leaf.rgb;
	ALPHA = coverage;
	ROUGHNESS = 0.92;
	SPECULAR = 0.1;
}
