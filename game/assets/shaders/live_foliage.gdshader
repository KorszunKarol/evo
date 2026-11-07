shader_type spatial;
#include "res://assets/shaders/ambient_foliage.gdshaderinc"
// Simulated plants. INSTANCE_CUSTOM: R foliage_fraction -> leaf coverage, G stress -> dry tint.
// Compatibility has no alpha-to-coverage: there the soft edge pass falls back to
// blending and the leaves read as pale speckle, so it gets a plain scissor cut.
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
render_mode cull_disabled;
#else
render_mode cull_disabled, alpha_to_coverage;
#endif
#define LOOK_FOLIAGE
#include "res://assets/shaders/look_light.gdshaderinc"
uniform sampler2D albedo_texture : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
// Colour with transparent texels pre-filled (PlantRenderer.bled_texture); coverage
// comes from the untouched source alpha.
uniform sampler2D alpha_texture : hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D normal_texture : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec4 base_color : source_color = vec4(1.0);
uniform float wind_strength = 0.04;
// Island footprint (min x, min z, max x, max z): leaves never hang past the cut faces.
global uniform vec4 look_world_bounds;
varying vec3 condition;
varying vec3 world_point;
void vertex() {
    condition = INSTANCE_CUSTOM.xyz;
    VERTEX += ambient_foliage_offset(VERTEX, MODEL_MATRIX[3].xyz, wind_strength);
    world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}
void fragment() {
    if (any(lessThan(world_point.xz, look_world_bounds.xy)) || any(greaterThan(world_point.xz, look_world_bounds.zw))) {
        discard;
    }
    vec4 color = vec4(texture(albedo_texture, UV).rgb, texture(alpha_texture, UV).a) * base_color;
    vec3 dry_tint = vec3(0.80, 0.69, 0.40);
    ALBEDO = mix(color.rgb, color.rgb * dry_tint, condition.y * 0.65);
    ALPHA = color.a * mix(0.48, 1.0, sqrt(clamp(condition.x, 0.0, 1.0)));
    ALPHA_SCISSOR_THRESHOLD = 0.3;
#if CURRENT_RENDERER != RENDERER_COMPATIBILITY
    ALPHA_ANTIALIASING_EDGE = 0.4;
    ALPHA_TEXTURE_COORDINATE = UV * vec2(textureSize(alpha_texture, 0));
#endif
    NORMAL_MAP = texture(normal_texture, UV).rgb;
    ROUGHNESS = 0.85;
    SPECULAR = 0.25;
    // Thin leaves transmit: a low sun behind the plant lights it from inside.
    BACKLIGHT = ALBEDO * 0.45;
}
