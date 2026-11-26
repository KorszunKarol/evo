// FloraBiomesV2 trait pages (FloraV2Renderer.gd). Each plant row is the locked 24-float
// PlantMorphology POD as six RGBA32F texels, 256 rows per texture line:
//   t0 height, crown_radius, browse_floor, leaf_low_m2    t1 leaf_high_m2, lean_x, lean_z, junction_height
//   t2 stem_radius, stem_spacing, clearance, tip_span     t3 fruit_radius, fruit_height, thorn_density, toxin_n
//   t4 leaf_r, leaf_g, leaf_b, leaf_trans_r               t5 leaf_trans_g, leaf_trans_b, root_depth, fruit_count
// Two pages: the previous and current committed snapshot. Continuous geometry blends by
// snapshot time (flora_blend); counts and topology switch on the committed (current) row.
// Instances are identity: row = INSTANCE_ID + row_offset (the band's first row), and the seat
// page holds the row's world position. Vertex outputs are world space.
//
// Geometry follows the sim's express(): tips at (lean_x, height, lean_z) +/- tip_span/2 on
// the twin axis. A shared trunk (junction_height > 0) rises to junction_height/height of the
// stem vector, then two Murray twigs (radius 2^(-1/3)) reach the tips; otherwise two stems
// stem_spacing apart rise beneath them. Low leaves sit at 0.22 height, high leaves at tips.

uniform sampler2D flora_prev : filter_nearest, repeat_disable;
uniform sampler2D flora_curr : filter_nearest, repeat_disable;
uniform float flora_blend = 1.0;
uniform sampler2D flora_seats : filter_nearest, repeat_disable;
instance uniform int row_offset = 0;

const int FLORA_ROW_SLOTS = 256;
const float FLORA_LOW_BUD = 0.22;
const float FLORA_MURRAY_TWIG = 0.7937;

struct FloraPlant {
	float height;
	float browse_floor;
	float leaf_low;
	float leaf_high;
	float committed_leaf_low;
	float committed_leaf_high;
	vec3 apex;
	vec3 split;
	bool shared_trunk;
	float junction;
	float stem_radius;
	float spacing;
	float tip_span;
	float fruit_radius;
	float fruit_height;
	float fruit_count;
	float thorns;
	vec3 leaf_rgb;
	vec3 leaf_trans;
};

vec3 flora_seat(int row) {
	return texelFetch(flora_seats, ivec2(row % FLORA_ROW_SLOTS, row / FLORA_ROW_SLOTS), 0).xyz;
}

// AMBIENT: the sim's two tips have no world bearing; the twin axis is a fixed function of the
// seat position (an R2 low-discrepancy sequence), never of identity or state.
float flora_twin_yaw(vec3 seat) {
	return fract(seat.x * 0.7548777 + seat.z * 0.5698403) * TAU;
}

vec4 flora_texel(sampler2D page, int row, int k) {
	return texelFetch(page, ivec2((row % FLORA_ROW_SLOTS) * 6 + k, row / FLORA_ROW_SLOTS), 0);
}

FloraPlant flora_plant(int row, float yaw) {
	vec4 c0 = flora_texel(flora_curr, row, 0), c1 = flora_texel(flora_curr, row, 1);
	vec4 c2 = flora_texel(flora_curr, row, 2), c3 = flora_texel(flora_curr, row, 3);
	vec4 c4 = flora_texel(flora_curr, row, 4), c5 = flora_texel(flora_curr, row, 5);
	vec4 t0 = mix(flora_texel(flora_prev, row, 0), c0, flora_blend);
	vec4 t1 = mix(flora_texel(flora_prev, row, 1), c1, flora_blend);
	vec4 t2 = mix(flora_texel(flora_prev, row, 2), c2, flora_blend);
	vec4 t3 = mix(flora_texel(flora_prev, row, 3), c3, flora_blend);
	vec4 t4 = mix(flora_texel(flora_prev, row, 4), c4, flora_blend);
	vec4 t5 = mix(flora_texel(flora_prev, row, 5), c5, flora_blend);
	FloraPlant f;
	f.height = t0.x;
	f.browse_floor = t0.z;
	f.leaf_low = t0.w;
	f.leaf_high = t1.x;
	f.committed_leaf_low = c0.w;
	f.committed_leaf_high = c1.x;
	f.apex = vec3(t1.y, t0.x, t1.z);
	f.split = vec3(cos(yaw), 0.0, sin(yaw));
	f.shared_trunk = c1.w > 0.0;
	f.junction = t1.w;
	f.stem_radius = c2.x > 0.0 ? t2.x : 0.0;
	f.spacing = t2.y;
	f.tip_span = t2.w;
	f.fruit_radius = c3.x > 0.0 ? t3.x : 0.0;
	f.fruit_height = t3.y;
	f.thorns = c3.z;
	f.fruit_count = c5.w;
	f.leaf_rgb = t4.rgb;
	f.leaf_trans = vec3(t4.w, t5.x, t5.y);
	return f;
}

// side -1 / +1 picks the tip.
vec3 flora_tip(FloraPlant f, float side) {
	return f.apex + side * f.split * 0.5 * f.tip_span;
}

// tube 0: shared trunk; 1, 2: the twigs (shared) or stems (twin) to the -/+ tips.
void flora_tube(FloraPlant f, int tube, out vec3 a, out vec3 b, out float ra, out float rb) {
	// Bases sink below the instance origin so slopes never show a floating foot.
	float sink = max(0.03, 2.0 * f.stem_radius);
	vec3 junction_point = f.apex * (f.junction / max(f.height, 1e-5));
	if (tube == 0) {
		a = vec3(0.0, -sink, 0.0);
		b = f.shared_trunk ? junction_point : a;
		ra = f.shared_trunk ? f.stem_radius : 0.0;
		rb = ra * 0.85;
		return;
	}
	float side = tube == 1 ? -1.0 : 1.0;
	b = flora_tip(f, side);
	if (f.shared_trunk) {
		a = junction_point;
		ra = f.stem_radius * FLORA_MURRAY_TWIG;
	} else {
		a = side * f.split * 0.5 * f.spacing - vec3(0.0, sink, 0.0);
		ra = f.stem_radius;
	}
	rb = ra * 0.6;
}

// Leaf area on a sphere shell (both card faces): r = sqrt(A / 2 pi), the sim's crown term.
float flora_cluster_radius(float area) {
	return sqrt(max(area, 0.0) / (2.0 * PI));
}

// stratum 0: low leaves at 0.22 of the stem; 1, 2: the -/+ tip crowns.
vec3 flora_cluster_centre(FloraPlant f, int stratum, float radius) {
	vec3 centre = stratum == 0 ? f.apex * FLORA_LOW_BUD : flora_tip(f, stratum == 1 ? -1.0 : 1.0);
	centre.y = max(centre.y, 0.6 * radius);
	return centre;
}
