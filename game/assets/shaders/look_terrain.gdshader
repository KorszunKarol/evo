shader_type spatial;
#include "res://assets/shaders/look_light.gdshaderinc"
// Island ground, Painted World style: a splat of painted ground layers
// (tools/look/texture_kit.py builds the Texture2DArray; layer order below).
// The cut faces and keel are IslandSection's (look_section / look_rock).
//
// TRUTH: vertex COLOR = sim biome weights (R forest, G wetland, B alpine, plains
// the remainder); terrain geometry (slope -> rock, height above water -> lush
// lowland vs dry crest); water_level (sand / wet mud / lakebed bands).
// TRUTH (EVOL_FLORA_V2, landscape_active): the flora cell fields. Trail compaction bares the
// soil to its humus-darkened linear reflectance and its gradient (runoff shed by the sealed
// core) grows lush verges; humus darkens litter with the sim's soil_color weight; topsoil
// moisture darkens and smooths porous ground (Lagarde wet-surface model); canopy shade dims
// the ground by the canopy's absorbed fraction, since V2 foliage casts no shadow.
// AMBIENT: texture content and the macro/brush noise that breaks up tiling.
// No TIME, no runtime hash noise. No painted paths: worn ground will come only
// from real creature trails.

uniform sampler2DArray kit_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2DArray kit_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D macro_noise : filter_linear_mipmap, repeat_enable;
uniform sampler2D brush : filter_linear_mipmap, repeat_enable;
// Close-range painted detail (tools/look/ground_detail.py): 2x2 atlas of neutral
// modulation maps, sand | soil / litter | mud, multiplied in near the camera.
uniform sampler2D ground_detail : filter_linear_mipmap_anisotropic, repeat_enable;
uniform float detail_metres = 1.6;
uniform float detail_fade = 16.0;
uniform float water_level = 0.0;
// GrassField bakes the ground colour once (top-down, unlit) so blade roots match it.
uniform bool albedo_bake = false;
/// Metres covered by one texture tile.
uniform float tile_metres = 5.0;
// Scent overlay (ScentOverlay.gd): receptor response in [0, 1], plant odour R, meat odour G.
uniform sampler2D scent_trail : filter_linear, repeat_disable;
uniform sampler2D scent_air : filter_linear, repeat_disable;
uniform vec2 scent_trail_size = vec2(1.0);
uniform vec2 scent_air_size = vec2(1.0);
uniform float scent_overlay = 0.0;
// WorldRenderer.apply_landscape: one texel per flora cell, world origin at (0, 0).
uniform bool landscape_active = false;
uniform vec2 landscape_size = vec2(1.0);
uniform sampler2D landscape_humus : filter_linear, repeat_disable;
uniform sampler2D landscape_soil_moisture : filter_linear, repeat_disable;
uniform sampler2D landscape_compaction_trail : filter_linear, repeat_disable;
uniform sampler2D landscape_canopy_shade : filter_linear, repeat_disable;
uniform sampler2D landscape_soil_linear_rgb : filter_linear, repeat_disable;
// Porosity scales Lagarde's wet darkening and smoothing of soil.
const float SOIL_POROSITY = 0.6;

global uniform vec3 look_rim_color;

const int MEADOW = 0;
const int MEADOW_DRY = 1;
const int MEADOW_LUSH = 2;
const int FOREST_LEAF = 3;
const int FOREST_MOSS = 4;
const int WETLAND = 5;
const int ALPINE = 6;
const int ROCK = 7;
const int SAND = 8;
const int MUD = 9;
const int LAKEBED = 10;
const int LAYERS = 11;

varying vec3 world_point;
varying vec3 world_normal;

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	world_normal = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}

// Two decorrelated taps (offset + rotated, different scale) mixed by macro noise:
// kills visible tiling at island scale for the price of one extra fetch.
vec4 layer(int i, vec2 uv, vec2 uv2, float mixer) {
	vec3 a = texture(kit_albedo, vec3(uv, float(i))).rgb;
	vec3 b = texture(kit_albedo, vec3(uv2, float(i))).rgb;
	vec3 c = mix(a, b, mixer);
	// Alpha = painted "height" (value) for height-aware transitions.
	return vec4(c, dot(c, vec3(0.3, 0.6, 0.1)));
}

void fragment() {
	vec2 p = world_point.xz;
	vec4 m = texture(macro_noise, p * 0.011);
	vec4 m2 = texture(macro_noise, p * 0.047 + vec2(0.31, 0.77));
	vec3 strokes_far = texture(brush, p / 23.0 + vec2(0.4, 0.1)).rgb;
	float slope = 1.0 - clamp(world_normal.y, 0.0, 1.0);
	float dist = length(VERTEX);
	float above = world_point.y - water_level;

	vec2 uv = p / tile_metres;
	mat2 rot = mat2(vec2(0.8, 0.6), vec2(-0.6, 0.8));
	vec2 uv2 = rot * uv * 0.71 + vec2(0.37, 0.19);
	float mixer = smoothstep(0.3, 0.7, m2.b);

	// ---- Layer weights ------------------------------------------------------
	float w[LAYERS];
	for (int i = 0; i < LAYERS; i++) { w[i] = 0.0; }
	// Biome borders wander with the macro noise instead of following the sim grid.
	// Pure 0/1 interiors stay put; only interpolated border vertices move.
	vec3 biome = smoothstep(vec3(0.15), vec3(0.85), COLOR.rgb + (m2.g - 0.5) * 0.5);
	float forest = biome.r;
	float wetland = biome.g * (1.0 - forest);
	float alpine = biome.b * (1.0 - forest) * (1.0 - wetland);
	float plains = max(0.0, 1.0 - forest - wetland - alpine);

	// Plains: lush in the moist lowland near water, dry on exposed crests,
	// broad painted fields of each in between.
	float lowland = 1.0 - smoothstep(0.6, 3.5, above + (m.r - 0.5) * 2.0);
	float crest = smoothstep(4.0, 9.0, above + (m.g - 0.5) * 5.0);
	float dry = clamp(crest * 0.8 + smoothstep(0.7, 0.9, m.r * 0.7 + strokes_far.b * 0.4) * 0.8, 0.0, 1.0) * (1.0 - lowland);
	float lush = clamp(lowland + smoothstep(0.6, 0.85, m2.g) * 0.6, 0.0, 1.0) * (1.0 - dry);
	w[MEADOW_DRY] = plains * dry;
	w[MEADOW_LUSH] = plains * lush;
	w[MEADOW] = plains * (1.0 - dry) * (1.0 - lush);
	// Forest floor: leaf litter with moss in the damp patches.
	float moss = smoothstep(0.25, 0.55, m2.r * 0.8 + lowland * 0.4 + (1.0 - m.g) * 0.2);
	w[FOREST_LEAF] = forest * (1.0 - moss);
	w[FOREST_MOSS] = forest * moss;
	// Wetland: dark marsh mud broken by lush grass tussocks.
	float tussock = smoothstep(0.5, 0.7, m2.b);
	w[WETLAND] = wetland * (1.0 - tussock * 0.6);
	w[MEADOW_LUSH] += wetland * tussock * 0.6;
	w[ALPINE] = alpine;

	// Steep ground is bare rock whatever the biome.
	float rocky = smoothstep(0.34, 0.56, slope + (m2.b - 0.5) * 0.18);
	for (int i = 0; i < LAYERS; i++) { w[i] *= 1.0 - rocky; }
	w[ROCK] += rocky;

	// Shore bands from the static water level: sand, wet mud, lakebed.
	float edge = (m2.g - 0.5) * 0.25 + (strokes_far.r - 0.5) * 0.2;
	float sand = 1.0 - smoothstep(0.35, 1.0, above + edge);
	float wet = 1.0 - smoothstep(0.0, 0.22, above + edge * 0.5);
	float under = 1.0 - smoothstep(-0.25, 0.0, above);
	float shore = max(sand, max(wet, under));
	for (int i = 0; i < LAYERS; i++) { w[i] *= 1.0 - shore; }
	w[SAND] += shore * (1.0 - max(wet, under));
	w[MUD] += shore * wet * (1.0 - under);
	w[LAKEBED] += shore * under;

	float trail = 0.0;
	float humus_weight = 0.0;
	float soil_wet = 0.0;
	float shade = 0.0;
	vec3 soil = vec3(0.0);
	if (landscape_active) {
		vec2 luv = p / landscape_size;
		vec2 step_uv = 1.0 / vec2(textureSize(landscape_compaction_trail, 0));
		trail = texture(landscape_compaction_trail, luv).r;
		float dx = texture(landscape_compaction_trail, luv + vec2(step_uv.x, 0.0)).r - texture(landscape_compaction_trail, luv - vec2(step_uv.x, 0.0)).r;
		float dz = texture(landscape_compaction_trail, luv + vec2(0.0, step_uv.y)).r - texture(landscape_compaction_trail, luv - vec2(0.0, step_uv.y)).r;
		float verge = clamp(length(vec2(dx, dz)) * 1.5, 0.0, 1.0) * (1.0 - smoothstep(0.15, 0.5, trail)) * (1.0 - shore);
		for (int i = 0; i < LAYERS; i++) { w[i] *= 1.0 - verge; }
		w[MEADOW_LUSH] += verge;
		float humus = max(texture(landscape_humus, luv).r, 0.0);
		humus_weight = humus / (20.0 + humus);
		soil_wet = clamp(texture(landscape_soil_moisture, luv).r, 0.0, 1.0) * (1.0 - under);
		shade = clamp(texture(landscape_canopy_shade, luv).r, 0.0, 1.0) * (1.0 - under);
		soil = texture(landscape_soil_linear_rgb, luv).rgb;
	}

	// ---- Height-aware blend --------------------------------------------------
	// Only layers that contribute are fetched; within a transition, the brighter
	// (raised) strokes of one layer push through the other, like overlapping paint.
	vec3 albedo = vec3(0.0);
	vec3 nrm = vec3(0.0);
	float total = 0.0;
	float near = 1.0 - smoothstep(8.0, 40.0, dist);
	for (int i = 0; i < LAYERS; i++) {
		if (w[i] > 0.004) {
			vec4 s = layer(i, uv, uv2, mixer);
			float k = pow(w[i], 1.6) * (0.35 + s.a * 2.5);
			albedo += s.rgb * k;
			if (near > 0.0) {
				nrm += texture(kit_normal, vec3(uv, float(i))).rgb * k;
			}
			total += k;
		}
	}
	albedo /= max(total, 1e-4);
	nrm = total > 0.0 ? nrm / total : vec3(0.5, 0.5, 1.0);

	// Painted light over the textures: warm and cool fields and a soft dab
	// breakup, so the ground reads in big value shapes from the hero camera.
	float warm = smoothstep(0.4, 0.8, m.r * 0.7 + strokes_far.b * 0.5);
	float cool = smoothstep(0.55, 0.9, m2.g * 0.6 + (1.0 - strokes_far.b) * 0.5);
	albedo *= mix(vec3(1.0), vec3(1.12, 1.06, 0.88), warm * 0.5 * (1.0 - shore));
	albedo *= mix(vec3(1.0), vec3(0.86, 0.96, 1.04), cool * 0.4);
	albedo *= 1.0 + (strokes_far.g - 0.5) * 0.25;
	// Foreground detail: ripples and pebbles, clods and stubble, leaf litter, wet
	// mud. Explicit gradients from the unwrapped coordinate keep atlas mips seamless.
	float near_detail = 1.0 - smoothstep(detail_fade * 0.4, detail_fade, dist);
	if (near_detail > 0.0) {
		vec2 duv = p / detail_metres;
		vec2 dx = dFdx(duv) * 0.5;
		vec2 dy = dFdy(duv) * 0.5;
		vec2 cell = fract(duv) * 0.5;
		vec4 cls = vec4(w[SAND],
			w[MEADOW] + w[MEADOW_DRY] + w[MEADOW_LUSH] + w[ALPINE] + w[WETLAND] * 0.5,
			w[FOREST_LEAF] + w[FOREST_MOSS],
			w[MUD] + w[LAKEBED] + w[WETLAND] * 0.5);
		vec3 detail = vec3(0.0);
		detail += cls.x * textureGrad(ground_detail, cell, dx, dy).rgb;
		detail += cls.y * textureGrad(ground_detail, cell + vec2(0.5, 0.0), dx, dy).rgb;
		detail += cls.z * textureGrad(ground_detail, cell + vec2(0.0, 0.5), dx, dy).rgb;
		detail += cls.w * textureGrad(ground_detail, cell + vec2(0.5, 0.5), dx, dy).rgb;
		float total = dot(cls, vec4(1.0));
		// Contrast 1.5x around neutral so pebbles and ripples read over the kit's own blotches.
		vec3 modulate = total > 0.001 ? 1.0 + (detail / total * 2.0 - 1.0) * 1.5 : vec3(1.0);
		albedo *= mix(vec3(1.0), max(modulate, vec3(0.2)), near_detail * clamp(total, 0.0, 1.0));
	}
	// Deep lakebed darkens toward the pond centre.
	albedo *= mix(1.0, 0.55, smoothstep(-0.2, -2.5, above));
	if (landscape_active) {
		float bare = smoothstep(0.2, 0.7, trail) * (1.0 - under);
		albedo = mix(albedo, soil * mix(0.85, 1.15, m.b), bare);
		albedo *= mix(1.0, 0.75, humus_weight * (1.0 - bare) * (1.0 - under));
		albedo *= mix(1.0, 0.3, soil_wet * SOIL_POROSITY);
		albedo *= 1.0 - 0.6 * shade;
	}

	if (scent_overlay > 0.0) {
		vec2 trail = texture(scent_trail, world_point.xz / scent_trail_size).rg;
		vec2 air = texture(scent_air, world_point.xz / scent_air_size).rg;
		vec3 tint = albedo * 0.55;
		tint = mix(tint, vec3(0.1, 0.75, 0.7), air.x * 0.5);
		tint = mix(tint, vec3(0.7, 0.25, 0.9), air.y * 0.6);
		tint = mix(tint, vec3(0.6, 1.0, 0.2), trail.x * 0.9);
		tint = mix(tint, vec3(1.0, 0.12, 0.08), trail.y * 0.95);
		albedo = mix(albedo, tint, scent_overlay);
	}
	ALBEDO = albedo;
	NORMAL_MAP = mix(vec3(0.5, 0.5, 1.0), nrm, 0.6 * near);
	float wet_surface = wet * (1.0 - under);
	float soil_gloss = soil_wet * soil_wet * SOIL_POROSITY;
	ROUGHNESS = mix(mix(mix(0.95, 0.85, rocky), 0.45, soil_gloss), 0.35, wet_surface);
	SPECULAR = mix(mix(0.15, 0.3, soil_gloss), 0.5, wet_surface);
	// Faint sky rim on silhouettes keeps distant ridges off the air.
	float fres = pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 4.0);
	EMISSION = look_rim_color * fres * 0.25;
	if (albedo_bake) {
		EMISSION = albedo;
		ALBEDO = vec3(0.0);
		SPECULAR = 0.0;
	}
}
