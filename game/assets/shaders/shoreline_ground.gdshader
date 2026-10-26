shader_type spatial;
uniform sampler2D litter_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D litter_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D moss_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D patch_noise : filter_linear_mipmap, repeat_enable;
uniform float water_level;
varying vec3 world_position;
void vertex() { world_position = (MODEL_MATRIX * vec4(VERTEX,1.0)).xyz; }
void fragment() {
 float patches = texture(patch_noise,world_position.xz*0.035).r;
 float above_water = world_position.y-water_level;
 float moss = smoothstep(0.25,0.68,patches) * smoothstep(0.02,0.5,above_water) * 0.85;
 vec3 litter = texture(litter_albedo,UV).rgb;
 vec3 green = texture(moss_albedo,UV*1.4).rgb;
 float wet = 1.0-smoothstep(0.03,0.65,above_water);
 ALBEDO = mix(litter,green,moss) * mix(1.0,0.48,wet);
 NORMAL_MAP = texture(litter_normal,UV).rgb;
 NORMAL_MAP_DEPTH = 0.6;
 ROUGHNESS = mix(0.95,0.64,wet);
}
