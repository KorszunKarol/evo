// Earthy Naturalist Diorama flora (FloraDioramaRenderer.gd). An instance is one plant row drawn
// with one botanical kit baked by tools/look/blender/diorama_flora_kit.py. The kit is a
// unit-tall *form*; every size, count and colour on screen comes from the row. Two schemas
// (flora_texels, FloraTraitPages.gd):
//
// 6 texels, schema 2 (locked FloraV2 PlantMorphology, 24 floats):
//   t0 height, crown_radius, browse_floor, leaf_low_m2    t1 leaf_high_m2, lean_x, lean_z, junction_height
//   t2 stem_radius, stem_spacing, clearance, tip_span     t3 fruit_radius, fruit_height, thorn_density, toxin_n
//   t4 leaf_r, leaf_g, leaf_b, leaf_trans_r               t5 leaf_trans_g, leaf_trans_b, root_depth, fruit_count
// 11 texels, schema 3 (PlantMorphologyV3, 44 floats, analysis/flora_v3_architecture/flora_v3.hpp):
//   t0 height, crown_radius, browse_floor, leaf_area      t1 stem_count, base_radius, tip_radius, stem_spread
//   t2 lma, dissection, blade_aspect, basal_fraction      t3 shade_disk_cells, meristem_height, thorn_density, ripe_count
//   t4 fruit_radius, fruit_height, fruit_r, fruit_g       t5 leaf_r, leaf_g, leaf_b, fruit_b
//   t6 bark_r, bark_g, bark_b, moss_fraction              t7 moss_r, moss_g, moss_b, trans_r
//   t8 trans_g, trans_b, root_depth, leaf@0.05 m          t9 leaf@0.20, 0.55, 1.20, 2.70 m
//   t10 leaf@5.00, 8.00 m, anchor_dx, anchor_dz
// Continuous fields blend between the previous and current commit (flora_blend); counts and
// gates (fruit count, ripe_count, stem_count) switch on the committed row only.
// INSTANCE_CUSTOM = (row % 256, row / 256, dither range lo, hi).
//
// Kit vertex contract: UV2 = (part 0 wood / 1 leaf / 2 fruit, along 0..1);
// CUSTOM0 = (rank, stratum, baked radius, pivot_y). Wood and fruit rings recover their axis as
// VERTEX - NORMAL * radius and are re-thickened in metres. Fruit rank is per cluster.

uniform sampler2D flora_prev : filter_nearest, repeat_disable;
uniform sampler2D flora_curr : filter_nearest, repeat_disable;
uniform float flora_blend = 1.0;
uniform int flora_texels = 6;
// Kit unit metrics (kits.json): crown radius and trunk radius of the unit-tall kit, the
// opaque leaf area of each stratum, and the median high-card height.
uniform float kit_crown_radius = 0.33;
uniform float kit_trunk_radius = 0.025;
uniform vec2 kit_leaf_area = vec2(0.5, 0.5);
uniform float kit_crown_mid = 0.6;
// Viewer wind response (AMBIENT): stiffness of the form and sway as a fraction of height.
uniform float kit_stiffness = 3.0;
uniform float kit_sway = 0.05;
// Widest crown / height (kit units) the form may be stretched to before it stops reading as
// itself: a grass sward may spread far wider than tall, a tree may not.
uniform float kit_max_spread = 1.8;
// Distance LOD (viewer-only). Groundcover and shrubs drop their highest-ranked cards from
// lod_thin.x of the far distance, down to (1 - lod_thin.z) of them by lod_thin.y; the alpha
// footprint of the survivors widens by the same factor so projected leaf area is kept. Past
// the far distance a plant collapses to a point (no rasterisation), dithering out over the
// last lod_fade of it. kit_far_fade 0 (trees) never thins or collapses.
uniform bool kit_groundcover = false;
uniform float kit_far_fade = 0.0;
uniform vec3 lod_thin = vec3(0.3, 0.85, 0.6);
uniform float lod_fade = 0.12;
// Near-camera fade (viewer-only): woody forms dither out between x and y metres from the camera
// so an eye-level camera inside a shrub or beside a trunk is not walled off by it. 0 disables.
uniform vec2 kit_near_fade = vec2(0.0);

const int DIORAMA_ROW_SLOTS = 256;
// Sim default leaf reflectance (flora_v2.cpp express()); the painted atlas is this plant's look.
const vec3 DIORAMA_DEFAULT_LEAF = vec3(0.08, 0.18, 0.06);
// PlantMorphologyV3 leaf at x = (lma - 40) / 200 = 0.25 (morphology.hpp), the V3 reference.
const vec3 DIORAMA_DEFAULT_LEAF_V3 = vec3(0.086, 0.205, 0.06);
// PlantMorphologyV3 bark at half wetness: the painted bark texture's own colour.
const vec3 DIORAMA_DEFAULT_BARK = vec3(0.135, 0.09, 0.056);
// PlantMorphologyV3 leaf band heights (metres), texels 8.w .. 10.y.
const float DIORAMA_BANDS[7] = float[7](0.05, 0.2, 0.55, 1.2, 2.7, 5.0, 8.0);
// Kit strata split: cards below this height fraction are the low stratum.
const float DIORAMA_STRATUM_SPLIT = 0.45;
// Display clamps: a kit stretched past these proportions stops reading as its form.
const float DIORAMA_MIN_SPREAD = 0.45;
const float DIORAMA_MAX_LEAN = 0.6;

struct DioramaPlant {
	bool v3;
	float height;
	float crown_radius;
	float browse_floor;
	vec2 leaf;
	vec2 committed_leaf;
	vec2 lean;
	float stem_radius;
	// Schema 3 only (schema 2: count 1, tip = 0.3 base, no moss / bark colour from the row).
	float stem_count;
	float tip_radius;
	float fruit_radius;
	float fruit_height;
	// Committed fruit lots (schema 2) or ripe fruits (schema 3).
	float fruit_count;
	vec3 fruit_rgb;
	float thorns;
	vec3 leaf_rgb;
	vec3 leaf_trans;
	vec3 bark_rgb;
	float moss_fraction;
	vec3 moss_rgb;
};

vec4 diorama_texel(sampler2D page, int row, int k) {
	return texelFetch(page, ivec2((row % DIORAMA_ROW_SLOTS) * flora_texels + k, row / DIORAMA_ROW_SLOTS), 0);
}

vec4 diorama_blend(int row, int k) {
	return mix(diorama_texel(flora_prev, row, k), diorama_texel(flora_curr, row, k), flora_blend);
}

// V3 leaf bands to the kit's two strata at this height: low = bands under the split.
vec2 diorama_strata(vec4 t8, vec4 t9, vec4 t10, float height) {
	float bands[7] = float[7](t8.w, t9.x, t9.y, t9.z, t9.w, t10.x, t10.y);
	vec2 s = vec2(0.0);
	for (int b = 0; b < 7; b++) {
		if (DIORAMA_BANDS[b] < DIORAMA_STRATUM_SPLIT * height) {
			s.x += bands[b];
		} else {
			s.y += bands[b];
		}
	}
	return s;
}

DioramaPlant diorama_plant(vec4 custom) {
	int row = int(custom.x + 0.5) + DIORAMA_ROW_SLOTS * int(custom.y + 0.5);
	DioramaPlant f;
	vec4 t0 = diorama_blend(row, 0);
	f.height = max(t0.x, 0.05);
	f.crown_radius = t0.y;
	f.browse_floor = t0.z;
	f.v3 = flora_texels == 11;
	if (f.v3) {
		vec4 c0 = diorama_texel(flora_curr, row, 0), c3 = diorama_texel(flora_curr, row, 3);
		vec4 c4 = diorama_texel(flora_curr, row, 4), c5 = diorama_texel(flora_curr, row, 5);
		vec4 c1 = diorama_texel(flora_curr, row, 1);
		vec4 t1 = diorama_blend(row, 1), t4 = diorama_blend(row, 4), t5 = diorama_blend(row, 5);
		vec4 t6 = diorama_blend(row, 6), t7 = diorama_blend(row, 7), t8 = diorama_blend(row, 8);
		vec4 t9 = diorama_blend(row, 9), t10 = diorama_blend(row, 10);
		f.leaf = diorama_strata(t8, t9, t10, f.height);
		f.committed_leaf = diorama_strata(diorama_texel(flora_curr, row, 8), diorama_texel(flora_curr, row, 9),
				diorama_texel(flora_curr, row, 10), max(c0.x, 0.05));
		f.lean = vec2(0.0);
		f.stem_count = c1.x;
		f.stem_radius = c1.x > 0.5 ? t1.y : 0.0;
		f.tip_radius = t1.z;
		f.thorns = diorama_blend(row, 3).z;
		// Fruit exists only while the committed row holds a ripe fruit (ripe_count > 0).
		f.fruit_count = c3.w;
		f.fruit_radius = c3.w > 0.0 ? t4.x : 0.0;
		f.fruit_height = c4.y;
		f.fruit_rgb = vec3(c4.z, c4.w, c5.w);
		f.leaf_rgb = t5.rgb;
		f.leaf_trans = vec3(t7.w, t8.x, t8.y);
		f.bark_rgb = t6.rgb;
		f.moss_fraction = t6.w;
		f.moss_rgb = t7.rgb;
	} else {
		vec4 c0 = diorama_texel(flora_curr, row, 0), c1 = diorama_texel(flora_curr, row, 1);
		vec4 c3 = diorama_texel(flora_curr, row, 3), c5 = diorama_texel(flora_curr, row, 5);
		vec4 t1 = diorama_blend(row, 1), t2 = diorama_blend(row, 2), t3 = diorama_blend(row, 3);
		vec4 t4 = diorama_blend(row, 4), t5 = diorama_blend(row, 5);
		f.leaf = vec2(t0.w, t1.x);
		f.committed_leaf = vec2(c0.w, c1.x);
		f.lean = vec2(t1.y, t1.z);
		f.stem_count = 1.0;
		f.stem_radius = t2.x;
		f.tip_radius = 0.3 * t2.x;
		f.fruit_radius = c3.x > 0.0 ? t3.x : 0.0;
		f.fruit_height = 0.0;
		f.fruit_count = c5.w;
		f.fruit_rgb = vec3(-1.0);
		f.thorns = t3.z;
		f.leaf_rgb = t4.rgb;
		f.leaf_trans = vec3(t4.w, t5.x, t5.y);
		f.bark_rgb = DIORAMA_DEFAULT_BARK;
		f.moss_fraction = -1.0;
		f.moss_rgb = vec3(-1.0);
	}
	return f;
}

// Metres per kit unit: x horizontal (crown radius), y vertical (height).
vec2 diorama_scale(DioramaPlant f) {
	float spread = clamp(f.crown_radius / kit_crown_radius, DIORAMA_MIN_SPREAD * f.height, kit_max_spread * f.height);
	return vec2(spread, f.height);
}

vec3 diorama_point(vec3 p, vec2 s) {
	return vec3(p.x * s.x, p.y * s.y, p.z * s.x);
}

// Inverse-transpose of the scale: rings stay perpendicular to their scaled axis.
vec3 diorama_normal(vec3 n, vec2 s) {
	return normalize(vec3(n.x / s.x, n.y / s.y, n.z / s.x));
}

// Stem lean (the sim's stem vector) plus the shared wind field, both world-space shears
// rotated into the instance frame. Root stays put; tips move most.
vec3 diorama_bend(vec3 p, DioramaPlant f, mat4 model, float phase) {
	mat3 to_local = transpose(mat3(normalize(model[0].xyz), normalize(model[1].xyz), normalize(model[2].xyz)));
	float t = clamp(p.y / f.height, 0.0, 1.2);
	vec2 lean = f.lean;
	float reach = length(lean);
	if (reach > DIORAMA_MAX_LEAN * f.height) {
		lean *= DIORAMA_MAX_LEAN * f.height / reach;
	}
	vec3 world_root = model[3].xyz;
	vec2 wind = wind_bend(world_root.xz, t, kit_stiffness, phase) * f.height * kit_sway;
	vec3 shear = vec3(lean.x * pow(t, 1.5) + wind.x, 0.0, lean.y * pow(t, 1.5) + wind.y);
	return p + to_local * shear;
}

// Distance LOD of this instance: x = fraction of cards kept (1 near), y = visible share of the
// dither range (1 near, 0 collapsed).
vec2 diorama_lod(mat4 model, vec3 camera) {
	if (kit_far_fade <= 0.0) {
		return vec2(1.0);
	}
	float d = distance(model[3].xyz, camera);
	float keep = 1.0 - lod_thin.z * smoothstep(lod_thin.x * kit_far_fade, lod_thin.y * kit_far_fade, d);
	float fade = 1.0 - smoothstep((1.0 - lod_fade) * kit_far_fade, kit_far_fade, d);
	return vec2(keep, fade);
}

// Dither range shrunk by the LOD fade: the instance's share of pixels goes to zero at the far end.
vec2 diorama_fade_range(vec2 range, float fade) {
	return vec2(range.x, range.x + (range.y - range.x) * fade);
}

// Earthy calibration of linear leaf reflectance: desaturate toward luminance and pull the
// hue to olive. Monotonic per channel, so lineages keep their colour order.
vec3 diorama_earthy(vec3 c) {
	float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
	return mix(vec3(luma), c, 0.62) * vec3(1.12, 1.0, 0.78);
}

// Multiplier on the painted atlas: 1 for the schema's reference leaf.
vec3 diorama_leaf_tint(vec3 leaf_rgb, bool v3) {
	vec3 reference = v3 ? DIORAMA_DEFAULT_LEAF_V3 : DIORAMA_DEFAULT_LEAF;
	return clamp(diorama_earthy(max(leaf_rgb, vec3(0.002))) / diorama_earthy(reference), vec3(0.2), vec3(3.0));
}

float diorama_bayer(vec2 frag) {
	ivec2 p = ivec2(frag) % 4;
	const float bayer[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
	return (bayer[p.x + 4 * p.y] + 0.5) / 16.0;
}

// True where a fragment `depth` metres in front of the camera is inside the near fade.
bool diorama_near_out(vec2 frag, float depth) {
	if (kit_near_fade.y <= 0.0) {
		return false;
	}
	return diorama_bayer(frag) >= smoothstep(kit_near_fade.x, kit_near_fade.y, depth);
}

// 4x4 ordered dither: a plant inside a growth-form transition draws in two kits with adjacent
// threshold ranges [0, w) and [w, 1), so the pair covers each pixel exactly once.
bool diorama_dither_out(vec2 frag, vec2 range) {
	if (range.x <= 0.0 && range.y >= 1.0) {
		return false;
	}
	float threshold = diorama_bayer(frag);
	return threshold < range.x || threshold >= range.y;
}
