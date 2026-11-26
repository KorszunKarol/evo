shader_type spatial;
#include "res://assets/shaders/look_light.gdshaderinc"
#include "res://assets/shaders/flora_v2_traits.gdshaderinc"
// FloraBiomesV2 stems: one shared tube kit (FloraV2Renderer.stem_kit). UV2.x = tube
// (0 trunk, 1/2 twigs or twin stems), UV.y = position along the tube, UV.x = ring angle / TAU.
// Bark is the sim's kBark linear reflectance (flora_v2.h), the albedo its optics use.
// Beyond STEM_RANGE a 5 cm stem is under a pixel at 1440p and the kit collapses.

const vec3 BARK = vec3(0.12, 0.085, 0.045);
const float STEM_RANGE = 90.0;

void vertex() {
	int row = INSTANCE_ID + row_offset;
	vec3 seat = flora_seat(row);
	bool near = distance((MODEL_MATRIX * vec4(seat, 1.0)).xyz, CAMERA_POSITION_WORLD) <= STEM_RANGE;
	FloraPlant f = flora_plant(row, flora_twin_yaw(seat));
	vec3 a, b;
	float ra, rb;
	flora_tube(f, int(UV2.x + 0.5), a, b, ra, rb);
	vec3 axis = b - a;
	float len = length(axis);
	vec3 dir = len > 1e-5 ? axis / len : vec3(0.0, 1.0, 0.0);
	vec3 u = normalize(cross(dir, abs(dir.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
	vec3 w = cross(dir, u);
	float angle = UV.x * TAU;
	vec3 radial = cos(angle) * u + sin(angle) * w;
	VERTEX = near ? seat + mix(a, b, UV.y) + radial * mix(ra, rb, UV.y) : vec3(0.0);
	NORMAL = radial;
}

void fragment() {
	ALBEDO = BARK;
	ROUGHNESS = 0.92;
	SPECULAR = 0.15;
}
