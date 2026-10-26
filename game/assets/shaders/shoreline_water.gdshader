shader_type spatial;
render_mode blend_mix, depth_draw_opaque, cull_disabled;
uniform sampler2D depth_texture : hint_depth_texture, repeat_disable, filter_nearest;
varying vec3 world_position;
void vertex() {
 world_position = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}
void fragment() {
 float waves = sin(world_position.x * 9.0 + TIME * 0.7) * cos(world_position.z * 7.0 - TIME * 0.5);
 vec2 ripple = vec2(cos(world_position.x*9.0+TIME*0.7),sin(world_position.z*7.0-TIME*0.5))*0.035;
 NORMAL = normalize(mat3(VIEW_MATRIX) * vec3(ripple.x * 0.35, 1.0, ripple.y * 0.35));
 float depth = textureLod(depth_texture, SCREEN_UV, 0.0).r;
 vec4 view_pos = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
 float thickness = max(0.0, -view_pos.z / view_pos.w + VERTEX.z);
 ALBEDO = mix(vec3(0.12,0.18,0.12),vec3(0.025,0.075,0.062),clamp(thickness*0.7,0.0,1.0));
 METALLIC = 0.0;
 ROUGHNESS = 0.13 + waves * 0.018;
 SPECULAR = 0.7;
 ALPHA = mix(0.18,0.91,1.0-exp(-thickness*1.8));
}
