shader_type spatial;
render_mode cull_disabled;
#define LOOK_FOLIAGE
#include "res://assets/shaders/look_light.gdshaderinc"
// Simulated water lilies. Same truth channels as live_foliage: INSTANCE_CUSTOM.R
// foliage_fraction erodes the pad from its rim, .G stress applies the shared dry tint.
// Everything else is surface response: a waxy, slightly domed leaf with radial
// veins and a darker rim, varied per pad from the baked macro field at its root.

uniform sampler2D albedo_texture : source_color, hint_default_white, filter_linear_mipmap_anisotropic;
uniform sampler2D macro_noise : filter_linear_mipmap, repeat_enable;
global uniform vec4 look_world_bounds;

varying vec3 condition;
varying vec3 root;

void vertex() {
	condition = INSTANCE_CUSTOM.xyz;
	root = MODEL_MATRIX[3].xyz;
	// The source asset ships with downward normals; lit as authored the pads
	// receive only ambient and read as flat stickers.
	NORMAL = -NORMAL;
	TANGENT = -TANGENT;
}

void fragment() {
	vec3 world_point = (INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).xyz;
	if (any(lessThan(world_point.xz, look_world_bounds.xy)) || any(greaterThan(world_point.xz, look_world_bounds.zw))) {
		discard;
	}
	// Each pad maps the texture with its centre at UV 0.5; the rim sits near r 0.85.
	vec2 pad_uv = (UV - 0.5) * 2.0;
	float r = length(pad_uv) / 0.85;
	// Foliage loss eats the pad from the rim inward (same sqrt response as leaf alpha).
	float extent = mix(0.45, 1.05, sqrt(clamp(condition.x, 0.0, 1.0)));
	if (r > extent) {
		discard;
	}
	vec4 m = texture(macro_noise, root.xz * 0.043);
	vec3 scan = texture(albedo_texture, UV).rgb;
	// Pads age from bright lime to an olive, bronzed green; picked per pad, not per pixel.
	vec3 young = vec3(0.16, 0.30, 0.055);
	vec3 old = vec3(0.17, 0.19, 0.06);
	vec3 pad = mix(young, old, smoothstep(0.3, 0.75, m.r));
	pad *= mix(0.85, 1.12, m.b);
	pad = mix(pad, pad * scan * 5.0, 0.35);
	float angle = atan(pad_uv.y, pad_uv.x);
	float vein = smoothstep(0.82, 1.0, abs(sin(angle * 11.0 + m.g * 3.0))) * smoothstep(0.08, 0.3, r) * (1.0 - smoothstep(0.7, 0.95, r));
	pad = mix(pad, pad * 1.45 + vec3(0.02, 0.03, 0.0), vein * 0.5);
	// Rim: the leaf edge curls and shows its wine-red underside.
	float rim = smoothstep(extent - 0.16, extent - 0.02, r);
	pad = mix(pad, vec3(0.20, 0.07, 0.05), rim * 0.65);
	vec3 dry_tint = vec3(0.80, 0.69, 0.40);
	ALBEDO = mix(pad, pad * dry_tint, condition.y * 0.65);
	ROUGHNESS = mix(0.42, 0.6, rim);
	SPECULAR = 0.35;
	BACKLIGHT = ALBEDO * 0.25;
}
