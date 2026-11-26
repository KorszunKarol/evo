shader_type spatial;
#include "res://assets/shaders/look_light.gdshaderinc"
#include "res://assets/shaders/flora_v2_traits.gdshaderinc"
// FloraBiomesV2 fruit and thorns: one kit (FloraV2Renderer.organ_kit). UV2 = (kind, index):
// kind 0 fruit, VERTEX/NORMAL = unit sphere; kind 1 thorn, VERTEX = cone (y along the spike).
// Fruit: the first fruit_count of FRUIT_CARDS berries of fruit_radius hang at fruit_height
// around both tips. Thorns: a thorn_density fraction of THORNS spikes along the stems.
// Albedo is the sim's kBerry / kBark linear reflectance (flora_v2.h). Beyond ORGAN_RANGE a
// 2.5 cm berry is about a pixel at 1440p and the kit collapses.

const vec3 BERRY = vec3(0.73, 0.12, 0.035);
const vec3 BERRY_TRANSMIT = vec3(0.012);
const vec3 BARK = vec3(0.12, 0.085, 0.045);
const float FRUITS = 12.0;
const float THORNS = 18.0;
const float GOLDEN_ANGLE = 2.39996323;
const float ORGAN_RANGE = 40.0;
varying flat float kind;

void vertex() {
	kind = UV2.x;
	int row = INSTANCE_ID + row_offset;
	vec3 seat = flora_seat(row);
	bool near = distance((MODEL_MATRIX * vec4(seat, 1.0)).xyz, CAMERA_POSITION_WORLD) <= ORGAN_RANGE;
	FloraPlant f = flora_plant(row, flora_twin_yaw(seat));
	float index = UV2.y;
	bool shown;
	vec3 point;
	if (kind < 0.5) {
		float side = mod(index, 2.0) < 0.5 ? -1.0 : 1.0;
		vec3 tip = flora_tip(f, side);
		float crown = flora_cluster_radius(0.5 * f.leaf_high);
		float azimuth = index * GOLDEN_ANGLE;
		float reach = 0.5 * crown + f.fruit_radius;
		vec3 centre = vec3(tip.x + cos(azimuth) * reach, max(f.fruit_height, f.fruit_radius), tip.z + sin(azimuth) * reach);
		shown = index < f.fruit_count && f.fruit_radius > 0.0;
		point = centre + VERTEX * f.fruit_radius;
		NORMAL = VERTEX;
	} else {
		int tube = int(mod(index, 3.0));
		float along = 0.15 + 0.8 * fract(index * 0.618034);
		float angle = index * GOLDEN_ANGLE;
		vec3 a, b;
		float ra, rb;
		flora_tube(f, tube, a, b, ra, rb);
		vec3 axis = b - a;
		float len = length(axis);
		vec3 dir = len > 1e-5 ? axis / len : vec3(0.0, 1.0, 0.0);
		vec3 u = normalize(cross(dir, abs(dir.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
		vec3 w = cross(dir, u);
		vec3 radial = cos(angle) * u + sin(angle) * w;
		float stem = mix(ra, rb, along);
		float spike = 2.5 * stem + 0.008;
		vec3 spike_axis = normalize(radial + 0.5 * dir);
		vec3 spike_u = normalize(cross(spike_axis, dir));
		vec3 spike_w = cross(spike_u, spike_axis);
		vec3 base = mix(a, b, along) + radial * stem * 0.8;
		shown = (index + 0.5) / THORNS < clamp(f.thorns, 0.0, 1.0) && stem > 0.0;
		point = base + spike_axis * VERTEX.y * spike + (spike_u * VERTEX.x + spike_w * VERTEX.z) * 0.25 * spike;
		NORMAL = normalize(spike_u * VERTEX.x + spike_w * VERTEX.z + spike_axis * 0.25);
	}
	VERTEX = shown && near ? seat + point : vec3(0.0);
}

void fragment() {
	bool fruit = kind < 0.5;
	ALBEDO = fruit ? BERRY : BARK;
	ROUGHNESS = fruit ? 0.45 : 0.9;
	SPECULAR = fruit ? 0.4 : 0.15;
	BACKLIGHT = fruit ? BERRY_TRANSMIT : vec3(0.0);
}
