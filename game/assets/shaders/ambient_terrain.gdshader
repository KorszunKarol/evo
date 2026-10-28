shader_type spatial;
varying vec3 worldPoint;
uniform sampler2D grass_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D dirt_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D sand_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D grass_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D dirt_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D grass_roughness : filter_linear_mipmap, repeat_enable;
uniform sampler2D dirt_roughness : filter_linear_mipmap, repeat_enable;
uniform float water_level;
void vertex() {
 worldPoint = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}
float noise(vec2 p) {
 vec2 i = floor(p); vec2 f = fract(p); f = f*f*(3.0-2.0*f);
 vec2 k = vec2(127.1,311.7);
 return mix(mix(fract(sin(dot(i,k))*43758.5453),fract(sin(dot(i+vec2(1,0),k))*43758.5453),f.x),mix(fract(sin(dot(i+vec2(0,1),k))*43758.5453),fract(sin(dot(i+vec2(1,1),k))*43758.5453),f.x),f.y);
}
void fragment() {
 float patch = noise(worldPoint.xz * 0.13);
 float small_patch = noise(worldPoint.xz * 0.47);
 vec2 uv = worldPoint.xz * 0.38;
 // Automatic derivatives select distance-appropriate mips; the extra bias
 // suppresses scanned leaf noise without erasing close ground detail.
 vec3 grass_scan = texture(grass_albedo, uv, 1.2).rgb;
 vec3 grass = mix(vec3(0.10, 0.145, 0.047), grass_scan * vec3(0.72, 0.92, 0.52), 0.55);
 grass *= mix(vec3(0.78, 0.84, 0.72), vec3(1.17, 1.10, 0.90), patch);
 vec3 dirt = texture(dirt_albedo, uv * 0.77, 1.2).rgb * vec3(0.83, 0.88, 0.78);
 vec3 sand = texture(sand_albedo, uv * 0.62, 1.2).rgb;
 vec3 rock = texture(rock_albedo, uv * 0.55, 1.5).rgb;
 float shore = 1.0 - smoothstep(water_level + 0.12, water_level + 1.25, worldPoint.y + (patch - 0.5) * 0.65);
 float bare_patch = smoothstep(0.64, 0.86, small_patch) * 0.28;
 float highland = smoothstep(water_level + 5.0, water_level + 10.0, worldPoint.y);
 vec3 bank = mix(dirt, sand * vec3(0.54, 0.56, 0.43), smoothstep(0.58, 0.85, patch) * 0.36);
 ALBEDO = mix(mix(grass, dirt, bare_patch), bank, shore);
 ALBEDO = mix(ALBEDO, rock, highland * 0.22);
 vec3 ground_normal = mix(texture(grass_normal, uv, 1.7).rgb, texture(dirt_normal, uv * 0.77, 1.7).rgb, shore);
 NORMAL_MAP = mix(vec3(0.5, 0.5, 1.0), ground_normal, 0.32);
 ROUGHNESS = mix(0.96, 0.79, shore);
 SPECULAR = 0.16;
}
