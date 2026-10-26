shader_type spatial;
// Procedural gait and coat for CreatureRenderer's animated mesh.
// INSTANCE_CUSTOM: x gait phase (rad), y gait amount, z energy fraction,
// w = coat * 3 + pattern family (integer part) + individual seed (fraction).
// UV2.x part id (0 torso, 1 head, 2 tail, 4 eyes, 10-13 legs FL/FR/BL/BR),
// UV2.y = 1 below the knee.

const float HIP_Y = 0.56;
const float KNEE_Y = 0.28;
const float FRONT_HIP_X = 0.30;
const float NECK_BASE_X = 0.40;

const vec3 COATS[8] = vec3[](
	vec3(0.44, 0.31, 0.19), // fawn
	vec3(0.33, 0.19, 0.11), // chestnut
	vec3(0.30, 0.28, 0.25), // slate brown
	vec3(0.52, 0.42, 0.29), // sand
	vec3(0.20, 0.15, 0.11), // umber
	vec3(0.46, 0.24, 0.13), // russet
	vec3(0.50, 0.47, 0.41), // ash cream
	vec3(0.32, 0.29, 0.18)  // olive brown
);

varying vec3 rest_point;
varying vec3 coat_base;
varying float part_id;
varying float pattern_family;
varying float individual;
varying float energy;

vec3 rotate_z(vec3 p, vec3 pivot, float angle) {
	vec3 d = p - pivot;
	float c = cos(angle);
	float s = sin(angle);
	return pivot + vec3(d.x * c - d.y * s, d.x * s + d.y * c, d.z);
}

vec3 rotate_y(vec3 p, vec3 pivot, float angle) {
	vec3 d = p - pivot;
	float c = cos(angle);
	float s = sin(angle);
	return pivot + vec3(d.x * c + d.z * s, d.y, -d.x * s + d.z * c);
}

void vertex() {
	rest_point = VERTEX;
	part_id = UV2.x;
	float phase = INSTANCE_CUSTOM.x;
	float gait = INSTANCE_CUSTOM.y;
	energy = INSTANCE_CUSTOM.z;
	float code = floor(INSTANCE_CUSTOM.w);
	pattern_family = mod(code, 3.0);
	coat_base = COATS[clamp(int(code / 3.0), 0, 7)];
	individual = fract(INSTANCE_CUSTOM.w);
	float idle = 1.0 - gait;
	vec3 v = VERTEX;
	vec3 n = NORMAL;

	if (part_id < 0.5) {
		// Starving bodies narrow; well-fed bodies fill out the flank.
		float fullness = mix(0.78, 1.06, energy);
		v.z *= fullness;
		n.z /= fullness;
		v.y += sin(TIME * 1.6 + individual * 40.0) * 0.012 * idle * smoothstep(0.45, 0.8, v.y);
	} else if (part_id > 9.5) {
		float leg = part_id - 10.0;
		bool front = leg < 1.5;
		bool left = mod(leg, 2.0) < 0.5;
		// Trot: diagonal pairs (FL+BR, FR+BL) move together.
		float p = phase + ((front == left) ? 0.0 : PI);
		float hip_x = front ? FRONT_HIP_X : -FRONT_HIP_X;
		if (UV2.y > 0.5) {
			float lift = max(0.0, cos(p)) * 0.75 * gait;
			vec3 knee = vec3(hip_x + (front ? 0.04 : -0.06), KNEE_Y, v.z);
			float bend = front ? -lift : lift * 0.7;
			v = rotate_z(v, knee, bend);
			n = rotate_z(n, vec3(0.0), bend);
		}
		float swing = sin(p) * 0.42 * gait;
		v = rotate_z(v, vec3(hip_x, HIP_Y, v.z), swing);
		n = rotate_z(n, vec3(0.0), swing);
	} else if (part_id < 1.5 || (part_id > 3.5 && part_id < 4.5)) {
		// Head nods with the stride and looks around while standing.
		float weight = smoothstep(NECK_BASE_X, 0.62, v.x);
		vec3 neck = vec3(NECK_BASE_X, 0.66, 0.0);
		float nod = (sin(phase * 2.0) * 0.06 * gait + sin(TIME * 0.9 + individual * 17.0) * 0.05 * idle) * weight;
		float look = sin(TIME * 0.35 + individual * 29.0) * 0.35 * idle * weight;
		v = rotate_z(v, neck, nod);
		n = rotate_z(n, vec3(0.0), nod);
		v = rotate_y(v, neck, look);
		n = rotate_y(n, vec3(0.0), look);
	} else if (part_id < 2.5) {
		float reach = clamp((-0.52 - v.x) / 0.2, 0.0, 1.0);
		v.z += sin(TIME * (2.2 + gait * 3.0) + individual * 11.0) * 0.07 * reach;
	}

	// Two footfalls per trot cycle lift the body; the feet stay planted.
	v.y += cos(phase * 2.0) * 0.022 * gait * smoothstep(0.1, 0.5, v.y);
	VERTEX = v;
	NORMAL = normalize(n);
}

float hash2(vec2 p) {
	return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

float value_noise(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	vec2 u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash2(i), hash2(i + vec2(1.0, 0.0)), u.x),
		mix(hash2(i + vec2(0.0, 1.0)), hash2(i + vec2(1.0, 1.0)), u.x), u.y);
}

void fragment() {
	// Individuals vary in tone and warmth so one founder species is not a clone herd.
	vec3 base = coat_base * mix(0.78, 1.18, individual) * mix(vec3(1.06, 1.0, 0.92), vec3(0.94, 1.0, 1.08), fract(individual * 7.13));
	vec3 p = rest_point;
	bool eye = part_id > 3.5 && part_id < 4.5;
	float back = smoothstep(0.66, 0.84, p.y) * (1.0 - smoothstep(0.08, 0.2, abs(p.z)));
	float belly = smoothstep(0.62, 0.46, p.y) * step(part_id, 0.5);
	vec3 coat = mix(base, base * 0.62, back * 0.7);
	coat = mix(coat, mix(base, vec3(0.66, 0.60, 0.50), 0.5), belly);

	if (pattern_family > 1.5) {
		float dapple = smoothstep(0.62, 0.72, value_noise(p.xz * 14.0 + p.y * 6.0 + individual * 9.0));
		coat = mix(coat, vec3(0.88, 0.84, 0.76), dapple * 0.55 * step(part_id, 0.5) * (1.0 - belly));
	} else if (pattern_family > 0.5) {
		float stripe = smoothstep(0.55, 0.75, sin(p.x * 26.0 + value_noise(p.xy * 5.0) * 3.0) * 0.5 + 0.5);
		coat = mix(coat, base * 0.45, stripe * 0.5 * step(0.55, p.y) * step(part_id, 0.5));
	}

	if (part_id > 9.5) {
		float sock = smoothstep(0.32, 0.12, p.y);
		coat = mix(coat, base * 0.42, sock * 0.75);
		coat = mix(coat, vec3(0.09, 0.07, 0.05), smoothstep(0.075, 0.05, p.y));
	}
	if (part_id > 0.5 && part_id < 1.5) {
		coat = mix(coat, base * 0.5, smoothstep(0.8, 0.9, p.x) * 0.8);
	}
	// Low energy reads as a dull, greyed coat.
	float dull = 1.0 - smoothstep(0.1, 0.5, energy);
	coat = mix(coat, vec3(dot(coat, vec3(0.3, 0.55, 0.15))) * 0.85, dull * 0.6);
	if (eye) {
		coat = vec3(0.025, 0.02, 0.018);
	}

	ALBEDO = coat;
	ROUGHNESS = eye ? 0.15 : 0.82;
	SPECULAR = eye ? 0.6 : 0.18;
	RIM = eye ? 0.0 : 0.2;
	RIM_TINT = 0.6;
	BACKLIGHT = vec3(0.06, 0.045, 0.03);
}
