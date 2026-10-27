shader_type spatial;
// INSTANCE_CUSTOM: x accumulated distance gait phase (radians), y stride 0..1,
// z density D, w brain_B * 0.999 + 2.0 * diet. COLOR is the CPU-mapped coat.
// UV2.x: 0 torso, 1 head, 2 tail, 3 plates, 4 spines, 5 muzzle, 6 jaws,
// 7/8/9 eye pairs, 10+ legs (front to rear, left then right).
// Legs: UV.x = rest centreline X, UV2.y = below-knee flag. Other parts: UV.xy + UV2.y = growth pivot xyz.
// Head and attachments are built at 0.20 envelope size, scaled about head_pivot.

uniform int gait_type = 0; // alternating, trot, tripod, wave
uniform float leg_reach = 0.55;
uniform float upright_lean = 0.0;
uniform float duty_factor = 0.60;
uniform vec3 head_pivot = vec3(0.12, 0.89, 0.0);
varying float part_id;
varying float density;
varying vec3 rest_point;

void vertex() {
	part_id = UV2.x;
	density = INSTANCE_CUSTOM.z;
	rest_point = VERTEX;
	float diet = floor(INSTANCE_CUSTOM.w / 2.0);
	float brain = (INSTANCE_CUSTOM.w - 2.0 * diet) / 0.999;
	float complexity = 0.992 + brain * 0.0065;
	vec3 pivot = vec3(UV, UV2.y);
	vec3 v = VERTEX;
	if (part_id > 9.5) {
		float length_x = length(MODEL_MATRIX[0].xyz);
		float width_z = length(MODEL_MATRIX[2].xyz);
		v.x = UV.x + (v.x - UV.x) * width_z / length_x;
		NORMAL.x *= length_x / width_z;
		float leg = part_id - 10.0;
		float pair = floor(leg / 2.0);
		float side = mod(leg, 2.0);
		float offset = side * 0.5;
		if (gait_type == 1 || gait_type == 2) {
			offset = mod(pair + side, 2.0) * 0.5;
		} else if (gait_type == 3) {
			offset = mod(pair / 4.0 + side * 0.5, 1.0);
		}
		float cycle = fract(INSTANCE_CUSTOM.x / TAU + offset);
		float swing = clamp((cycle - duty_factor) / (1.0 - duty_factor), 0.0, 1.0);
		float travel = cycle < duty_factor ? mix(1.0, -1.0, cycle / duty_factor) : mix(-1.0, 1.0, swing);
		float weight = clamp((leg_reach - v.y) / max(leg_reach - 0.025, 0.001), 0.0, 1.0);
		if (UV2.y > 0.5 && weight > 0.5) {
			weight = 0.5 + 0.5 * smoothstep(0.0, 1.0, (weight - 0.5) * 2.0);
		}
		v.x += travel * 0.18 * INSTANCE_CUSTOM.y * weight;
		v.y += sin(swing * PI) * 0.12 * INSTANCE_CUSTOM.y * weight;
	} else if (part_id > 2.5 && part_id < 4.5) {
		float grow = part_id < 3.5 ? smoothstep(0.22, 0.28, density) : smoothstep(0.39, 0.45, density);
		float height = length(MODEL_MATRIX[1].xyz);
		float minimum = min(height, min(length(MODEL_MATRIX[0].xyz), length(MODEL_MATRIX[2].xyz)));
		vec3 relative = v - pivot;
		if (part_id < 3.5) {
			relative.y *= minimum / height; // Plate thickness <= .04*min(L,H,W).
			NORMAL.y *= height / minimum;
		} else {
			pivot.y += 0.04 * minimum / height - 0.035;
		}
		v = pivot + relative * grow;
	} else if (part_id > 0.5 && part_id < 1.5 || part_id > 4.5 && part_id < 9.5) {
		float grow = 1.0;
		if (part_id > 4.5 && part_id < 5.5) { grow = 1.0 - diet; }
		if (part_id > 5.5 && part_id < 6.5) { grow = diet; }
		if (part_id > 7.5 && part_id < 8.5) { grow = smoothstep(0.9953, 0.9957, complexity); }
		if (part_id > 8.5) { grow = smoothstep(0.9973, 0.9977, complexity); }
		if (part_id > 6.5) {
			// Eye radius is .08 of head width in world space, including tall capsules.
			float width_z = length(MODEL_MATRIX[2].xyz);
			vec2 axes = vec2(length(MODEL_MATRIX[0].xyz), length(MODEL_MATRIX[1].xyz));
			v.xy = pivot.xy + (v.xy - pivot.xy) * width_z / axes;
			NORMAL.xy *= axes / width_z;
		}
		if (part_id > 4.5) { v = pivot + (v - pivot) * grow; }
		v = head_pivot + (v - head_pivot) * mix(0.6, 1.0, brain);
	}
	if (upright_lean > 0.0) {
		float shear = upright_lean * length(MODEL_MATRIX[1].xyz) / length(MODEL_MATRIX[0].xyz);
		if (part_id < 0.5) {
			v.x += shear * (v.y - 0.46);
			NORMAL = normalize(vec3(NORMAL.x, NORMAL.y - shear * NORMAL.x, NORMAL.z));
		} else if (part_id > 2.5 && part_id < 4.5) {
			v.x += shear * (UV.y - (part_id > 3.5 ? 0.035 : 0.0) - 0.46);
		} else if (part_id < 1.5 || part_id > 4.5 && part_id < 9.5) {
			v.x += shear * (head_pivot.y - 0.46);
		}
	}
	VERTEX = v;
	NORMAL = normalize(NORMAL);
}

void fragment() {
	bool eye = part_id > 6.5 && part_id < 9.5;
	float relief = part_id > 2.5 && part_id < 4.5 ? 1.0 - 0.12 * density : 1.0;
	float shade = mix(1.04, 0.88, smoothstep(0.35, 0.82, rest_point.y));
	ALBEDO = eye ? vec3(0.018) : COLOR.rgb * relief * shade;
	ROUGHNESS = eye ? 0.20 : 0.82;
	SPECULAR = eye ? 0.55 : 0.18;
}
