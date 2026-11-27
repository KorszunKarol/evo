// Earthy Naturalist Diorama flora (FloraDioramaRenderer.gd). An instance is one plant row of
// the locked 24-float PlantMorphology POD drawn with one botanical kit baked by
// tools/look/blender/diorama_flora_kit.py. The kit is a unit-tall *form*; every size, count
// and colour on screen comes from the row:
//   t0 height, crown_radius, browse_floor, leaf_low_m2    t1 leaf_high_m2, lean_x, lean_z, junction_height
//   t2 stem_radius, stem_spacing, clearance, tip_span     t3 fruit_radius, fruit_height, thorn_density, toxin_n
//   t4 leaf_r, leaf_g, leaf_b, leaf_trans_r               t5 leaf_trans_g, leaf_trans_b, root_depth, fruit_count
// Continuous fields blend between the previous and current commit (flora_blend); counts switch
// on the committed row. INSTANCE_CUSTOM = (row % 256, row / 256, dither range lo, hi).
//
// Kit vertex contract: UV2 = (part 0 wood / 1 leaf / 2 fruit, along 0..1);
// CUSTOM0 = (rank, stratum, baked radius, pivot_y). Wood and fruit rings recover their axis as
// VERTEX - NORMAL * radius and are re-thickened in metres.

uniform sampler2D flora_prev : filter_nearest, repeat_disable;
uniform sampler2D flora_curr : filter_nearest, repeat_disable;
uniform float flora_blend = 1.0;
// Kit unit metrics (kits.json): crown radius and trunk radius of the unit-tall kit, the
// opaque leaf area of each stratum, and the median high-card height.
uniform float kit_crown_radius = 0.33;
uniform float kit_trunk_radius = 0.025;
uniform vec2 kit_leaf_area = vec2(0.5, 0.5);
uniform float kit_crown_mid = 0.6;
// Viewer wind response (AMBIENT): stiffness of the form and sway as a fraction of height.
uniform float kit_stiffness = 3.0;
uniform float kit_sway = 0.05;

const int DIORAMA_ROW_SLOTS = 256;
// Sim default leaf reflectance (flora_v2.cpp express()); the painted atlas is this plant's look.
const vec3 DIORAMA_DEFAULT_LEAF = vec3(0.08, 0.18, 0.06);
// Display clamps: a kit stretched past these proportions stops reading as its form.
const float DIORAMA_MIN_SPREAD = 0.45;
const float DIORAMA_MAX_SPREAD = 1.8;
const float DIORAMA_MAX_LEAN = 0.6;

struct DioramaPlant {
	float height;
	float crown_radius;
	float browse_floor;
	vec2 leaf;
	vec2 committed_leaf;
	vec2 lean;
	float stem_radius;
	float fruit_radius;
	float fruit_count;
	float thorns;
	vec3 leaf_rgb;
	vec3 leaf_trans;
};

vec4 diorama_texel(sampler2D page, int row, int k) {
	return texelFetch(page, ivec2((row % DIORAMA_ROW_SLOTS) * 6 + k, row / DIORAMA_ROW_SLOTS), 0);
}

DioramaPlant diorama_plant(vec4 custom) {
	int row = int(custom.x + 0.5) + DIORAMA_ROW_SLOTS * int(custom.y + 0.5);
	vec4 c0 = diorama_texel(flora_curr, row, 0), c1 = diorama_texel(flora_curr, row, 1);
	vec4 c3 = diorama_texel(flora_curr, row, 3), c5 = diorama_texel(flora_curr, row, 5);
	vec4 t0 = mix(diorama_texel(flora_prev, row, 0), c0, flora_blend);
	vec4 t1 = mix(diorama_texel(flora_prev, row, 1), c1, flora_blend);
	vec4 t2 = mix(diorama_texel(flora_prev, row, 2), diorama_texel(flora_curr, row, 2), flora_blend);
	vec4 t3 = mix(diorama_texel(flora_prev, row, 3), c3, flora_blend);
	vec4 t4 = mix(diorama_texel(flora_prev, row, 4), diorama_texel(flora_curr, row, 4), flora_blend);
	vec4 t5 = mix(diorama_texel(flora_prev, row, 5), c5, flora_blend);
	DioramaPlant f;
	f.height = max(t0.x, 0.05);
	f.crown_radius = t0.y;
	f.browse_floor = t0.z;
	f.leaf = vec2(t0.w, t1.x);
	f.committed_leaf = vec2(c0.w, c1.x);
	f.lean = vec2(t1.y, t1.z);
	f.stem_radius = t2.x;
	f.fruit_radius = c3.x > 0.0 ? t3.x : 0.0;
	f.thorns = t3.z;
	f.fruit_count = c5.w;
	f.leaf_rgb = t4.rgb;
	f.leaf_trans = vec3(t4.w, t5.x, t5.y);
	return f;
}

// Metres per kit unit: x horizontal (crown radius), y vertical (height).
vec2 diorama_scale(DioramaPlant f) {
	float spread = clamp(f.crown_radius / kit_crown_radius, DIORAMA_MIN_SPREAD * f.height, DIORAMA_MAX_SPREAD * f.height);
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

// Earthy calibration of linear leaf reflectance: desaturate toward luminance and pull the
// hue to olive. Monotonic per channel, so lineages keep their colour order.
vec3 diorama_earthy(vec3 c) {
	float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
	return mix(vec3(luma), c, 0.62) * vec3(1.12, 1.0, 0.78);
}

// Multiplier on the painted atlas: 1 for the sim's default leaf.
vec3 diorama_leaf_tint(vec3 leaf_rgb) {
	return clamp(diorama_earthy(max(leaf_rgb, vec3(0.002))) / diorama_earthy(DIORAMA_DEFAULT_LEAF), vec3(0.2), vec3(3.0));
}

// 4x4 ordered dither: a plant inside a growth-form transition draws in two kits with adjacent
// threshold ranges [0, w) and [w, 1), so the pair covers each pixel exactly once.
bool diorama_dither_out(vec2 frag, vec2 range) {
	if (range.x <= 0.0 && range.y >= 1.0) {
		return false;
	}
	ivec2 p = ivec2(frag) % 4;
	const float bayer[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
	float threshold = (bayer[p.x + 4 * p.y] + 0.5) / 16.0;
	return threshold < range.x || threshold >= range.y;
}
