shader_type spatial;
render_mode cull_disabled, alpha_to_coverage;
uniform sampler2D albedo_texture : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D normal_texture : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec4 base_color : source_color = vec4(1.0);
uniform float wind_strength = 0.04;
varying vec3 condition;
void vertex() {
    condition = INSTANCE_CUSTOM.xyz;
    vec3 root = MODEL_MATRIX[3].xyz;
    float phase = dot(root.xz, vec2(0.71, 0.47));
    float gust = sin(TIME * 1.1 + phase) + sin(TIME * 1.73 + phase * 1.8) * 0.3;
    float bend = clamp(VERTEX.y * 2.5, 0.0, 1.0);
    VERTEX.x += gust * wind_strength * bend;
    VERTEX.z += sin(TIME * 0.9 + phase) * wind_strength * bend * 0.45;
}
void fragment() {
    vec4 color = texture(albedo_texture, UV) * base_color;
    vec3 dry_tint = vec3(0.80, 0.69, 0.40);
    ALBEDO = mix(color.rgb, color.rgb * dry_tint, condition.y * 0.65);
    ALBEDO *= 0.92 + condition.z * 0.16;
    ALPHA = color.a * mix(0.48, 1.0, sqrt(clamp(condition.x, 0.0, 1.0)));
    ALPHA_SCISSOR_THRESHOLD = 0.3;
    ALPHA_ANTIALIASING_EDGE = 0.4;
    ALPHA_TEXTURE_COORDINATE = UV * vec2(textureSize(albedo_texture, 0));
    NORMAL_MAP = texture(normal_texture, UV).rgb;
    ROUGHNESS = 0.85;
    BACKLIGHT = color.rgb * 0.12;
}
