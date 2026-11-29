shader_type spatial;
// Standard dielectric diffuse/GGX BRDF for expressed PlanGenes creature meshes.
// No custom painted light() override, no HSV remap, no additive rim/fill.
#include "res://assets/shaders/canopy_gi.gdshaderinc"

// 48-byte semantic vertex layout from CreaturePlanMeshBaker:
//   VERTEX   = rest position in developed metres (+X forward, +Y up, Z lateral, feet at Y=0)
//   NORMAL   = smooth outward normal
//   COLOR    = inherited pigment (sRGB display colour from CPU, energy-dulled); ARRAY_COLOR is white
//   CUSTOM0  = anchor xyz (metres: bone centerline, eye centre, jaw hinge, or for a scute vertex the
//              trunk skin point radially beneath it)
//   CUSTOM1  = RGBA8 UNORM -> bone0, bone1, upper_weight, region_id (0=trunk,1=neck,2=tail,3=head,4=jaw,5=eye,6=plate,7=leg)
//   CUSTOM2  = RG float -> ref_len (metres), cavity_vis (0..1 anatomical recess occlusion)
// INSTANCE_CUSTOM = (phase_rad, stride_amount 0..1, density_D, brain_B*0.999 + 2*diet)
// instance_traits (RGBA32F, 4 texels per INSTANCE_ID):
//   texel 0 = BiomechanicsV2 metres (shell_thickness_m, limb_radius_m, mouth_diameter_m, eye_diameter_m)
//   texel 1 = RawOpticsV1 decoded genes (p, g, a, active_flag)
//   texel 2 = expressed plan (w = 2): soma_scale, brood_wide, shell_sleeve; the mesh is the unit-soma
//             developed body (1 kg, no brood) and the live body is it scaled isotropically by
//             soma_scale, with trunk and scutes dilated radially by brood_wide about the trunk axis
//             (feet stay on Y = 0, so the axis and everything above it rise by the extra radius)
//             and scutes shell_sleeve of the dilated trunk radius deep.
//             Otherwise envelope scale xyz (current_dims / developed_dims for V2, uniform growth
//             for non-V2), v2_flag
//   texel 3 = observed behaviour (bite 0..1, attack 0..1, courtship 0..1, yaw rate rad/s;
//             positive yaw turns +X toward +Z)

uniform int leg_count = 0;
uniform int leg_pairs = 0;
uniform vec3 bone_pivots[35];
uniform vec3 feet[16];
uniform vec3 neck_root = vec3(0.3, 0.4, 0.0);
uniform vec3 developed_dims = vec3(0.6, 0.5, 0.25);
uniform vec2 rest_x_bounds = vec2(-0.3, 0.3);
uniform float armour_gene = 0.0;
uniform int trait_row_instances = 16;
uniform sampler2D instance_traits : filter_nearest, repeat_disable, hint_default_black;

global uniform float look_mask_pass;

varying vec3 rest_point;
varying vec3 rest_normal;
varying flat int region_id;
varying float cavity_vis;
varying flat vec4 raw_optics;
varying flat float has_shell;
varying vec3 gi_world_pos;
varying vec3 gi_world_nrm;
varying float gi_height;

vec3 rotate_z(vec3 p, float angle) {
	float c = cos(angle);
	float s = sin(angle);
	return vec3(c * p.x - s * p.y, s * p.x + c * p.y, p.z);
}

// Positive angle turns +X toward +Z (the sim's yaw convention).
vec3 rotate_y(vec3 p, float angle) {
	float c = cos(angle);
	float s = sin(angle);
	return vec3(c * p.x - s * p.z, p.y, s * p.x + c * p.z);
}

void pose_bone(int bone, vec3 point, vec3 normal, vec3 env_scale, float phase, float amount,
               out vec3 posed, out vec3 posed_normal) {
	posed = point;
	posed_normal = normal;
	if (bone < 3 || leg_count <= 0) {
		return;
	}
	int leg = (bone - 3) / 2;
	if (leg < 0 || leg >= leg_count || leg >= 16) {
		return;
	}
	bool lower = ((bone - 3) % 2) == 1;
	float pair = floor(float(leg) * 0.5);
	float side = mod(float(leg), 2.0);
	float duty = leg_pairs <= 1 ? 0.55 : (leg_pairs == 2 ? 0.62 : 0.68);
	float offset = side * 0.5;
	if (leg_pairs == 2) {
		offset = mod(pair + side, 2.0) * 0.5;
	} else if (leg_pairs >= 3) {
		offset = fract(pair / float(leg_pairs) + side * 0.5);
	}
	float cycle = fract(phase / TAU + offset);
	float swing = clamp((cycle - duty) / max(1.0 - duty, 0.05), 0.0, 1.0);
	float travel = cycle < duty ? mix(1.0, -1.0, cycle / max(duty, 0.05)) : mix(-1.0, 1.0, swing);

	vec3 root = bone_pivots[3 + leg * 2] * env_scale;
	vec3 knee = bone_pivots[4 + leg * 2] * env_scale;
	vec3 foot = feet[leg] * env_scale;
	vec2 upper = knee.xy - root.xy;
	vec2 shin = foot.xy - knee.xy;
	float l1 = length(upper);
	float l2 = length(shin);
	if (l1 < 1e-5 || l2 < 1e-5) {
		return;
	}
	float reach = l1 + l2;
	float stride_x = min(0.20 * developed_dims.x * env_scale.x, 0.42 * reach);
	float lift_y = min(0.14 * developed_dims.y * env_scale.y, 0.28 * reach);
	vec2 goal = (foot.xy - root.xy) + vec2(travel * stride_x, sin(swing * PI) * lift_y) * amount;
	float radius = clamp(length(goal), abs(l1 - l2) + 1e-5, l1 + l2 - 1e-5);
	float bend = acos(clamp((radius * radius - l1 * l1 - l2 * l2) / (2.0 * l1 * l2), -1.0, 1.0));
	float direction = (upper.x * shin.y - upper.y * shin.x) < 0.0 ? -1.0 : 1.0;
	float desired = atan(goal.y, goal.x) - atan(direction * l2 * sin(bend), l1 + l2 * cos(bend));
	float rest_upper = atan(upper.y, upper.x);
	float rest_lower = atan(shin.y, shin.x);
	float hip_angle = desired - rest_upper;
	float knee_angle = direction * bend - (rest_lower - rest_upper);

	vec3 p = point;
	vec3 n = normal;
	if (lower) {
		p = knee + rotate_z(p - knee, knee_angle);
		n = rotate_z(n, knee_angle);
	}
	posed = root + rotate_z(p - root, hip_angle);
	posed_normal = normalize(rotate_z(n, hip_angle));
}

void vertex() {
	vec3 anchor = CUSTOM0.xyz;
	int bone0 = int(round(CUSTOM1.x * 255.0));
	int bone1 = int(round(CUSTOM1.y * 255.0));
	float upper_w = CUSTOM1.z;
	region_id = int(round(CUSTOM1.w * 255.0));
	float ref_len = max(CUSTOM2.x, 1e-4);
	cavity_vis = clamp(CUSTOM2.y, 0.0, 1.0);

	int row_w = max(trait_row_instances, 1);
	ivec2 tex_base = ivec2((INSTANCE_ID % row_w) * 4, INSTANCE_ID / row_w);
	vec4 body_v2 = texelFetch(instance_traits, tex_base, 0);
	raw_optics = texelFetch(instance_traits, tex_base + ivec2(1, 0), 0);
	vec4 env_packed = texelFetch(instance_traits, tex_base + ivec2(2, 0), 0);
	vec4 behaviour = texelFetch(instance_traits, tex_base + ivec2(3, 0), 0);
	float bite = clamp(behaviour.x, 0.0, 1.0);
	float strike = clamp(behaviour.y, 0.0, 1.0);
	float courtship = clamp(behaviour.z, 0.0, 1.0);
	float turn_rate = clamp(behaviour.w, -3.5, 3.5);
	// Stable per-creature offset from heritable traits, so slot reordering never jumps the phase.
	float idle_phase = TAU * fract(INSTANCE_CUSTOM.z * 13.73 + INSTANCE_CUSTOM.w * 5.31);

	bool expressed = env_packed.w > 1.5;
	bool v2 = expressed || (body_v2.y > 0.0 && env_packed.w > 0.5);
	vec3 env_scale = expressed ? vec3(max(env_packed.x, 1e-3)) : max(env_packed.xyz, vec3(0.05));
	has_shell = v2 ? smoothstep(0.0, 0.0015, body_v2.x) : smoothstep(0.0, 0.05, armour_gene);

	rest_point = VERTEX;
	rest_normal = normalize(NORMAL);

	// Live brood in rest (unit-soma) metres: the trunk dilates about its axis while the hip stays put.
	vec3 rest_v = VERTEX;
	vec3 rest_anchor = anchor;
	vec3 rest_n = rest_normal;
	vec3 lift = vec3(0.0);
	if (expressed) {
		float wide = max(env_packed.y, 1.0);
		float sleeve = max(env_packed.z, 0.0);
		float axis_y = bone_pivots[0].y;
		lift.y = (wide - 1.0) * 0.5 * developed_dims.z;
		if (region_id == 0 || region_id == 6) {
			rest_anchor = vec3(anchor.x, axis_y + lift.y + (anchor.y - axis_y) * wide, anchor.z * wide);
		}
		if (region_id == 0) {
			rest_v = vec3(VERTEX.x, axis_y + lift.y + (VERTEX.y - axis_y) * wide, VERTEX.z * wide);
			rest_n = normalize(vec3(rest_normal.x, rest_normal.y / wide, rest_normal.z / wide));
		} else if (region_id == 6) {
			// Scute vertex ref_len-normalised offset radially off the trunk skin point under it: it
			// rides the dilated skin and stands sleeve x dilated local radius proud at ref_len (the
			// crest, exact over the segment midline). No sleeve folds the shell onto the trunk axis.
			if (sleeve <= 1e-5) {
				rest_v = vec3(anchor.x, axis_y + lift.y, 0.0);
			} else {
				vec3 radial = vec3(0.0, anchor.y - axis_y, anchor.z);
				float skin_r = max(length(radial), 1e-6);
				vec3 er = radial / skin_r;
				vec3 ec = vec3(0.0, -er.z, er.y);
				float k = skin_r * wide * sleeve / ref_len;
				rest_v = rest_anchor + er * (dot(VERTEX - anchor, er) * k);
				// Inverse-transpose of the local (axial 1, circumferential wide, radial k) stretch.
				rest_n = normalize(vec3(rest_normal.x * k, 0.0, 0.0) + ec * (dot(rest_normal, ec) * k / wide)
						+ er * dot(rest_normal, er));
			}
		} else if (region_id != 7) {
			rest_v += lift;
			rest_anchor += lift;
		}
	}

	// Fit torso/attachment centres to the live envelope, then apply world-metre V2 organ offsets
	// once without double-scaling by envelope.
	vec3 anchor_fit = rest_anchor * env_scale;
	vec3 v = rest_v * env_scale;
	vec3 n = expressed ? rest_n : normalize(NORMAL / env_scale);

	if (v2) {
		if (region_id == 5) {
			// Eye: radius = 0.5 * eye_diameter_m around fitted eye centre; collapse if zero.
			float eye_r = max(0.0, 0.5 * body_v2.w);
			float s = eye_r > 1e-5 ? clamp(eye_r / ref_len, 0.20, 4.0) : 0.0;
			v = anchor_fit + (VERTEX - anchor) * s;
			n = rest_normal;
		} else if (region_id == 4) {
			// Jaw: width and aperture driven by world-metre mouth_diameter_m; collapse if zero.
			float mouth_d = max(0.0, body_v2.z);
			if (mouth_d <= 1e-5) {
				v = anchor_fit;
			} else {
				vec3 rel = VERTEX - anchor;
				float z_scale = clamp((0.5 * mouth_d) / ref_len, 0.25, 3.0);
				// Small mouth-opening pitch so cleft stays legible even for tight gapes.
				float gape_rad = clamp(mouth_d / max(developed_dims.x * 2.5, 0.15), 0.02, 0.22);
				vec3 opened = rotate_z(vec3(rel.x * env_scale.x, rel.y * env_scale.y, rel.z * z_scale), -gape_rad);
				v = anchor_fit + opened;
				n = normalize(rotate_z(vec3(rest_normal.x / env_scale.x, rest_normal.y / env_scale.y, rest_normal.z / z_scale), -gape_rad));
			}
		} else if (region_id == 6 && !expressed) {
			// Armour scute: zero shell folds onto the trunk axis; positive shell places the crest
			// body_v2.x metres proud, radially off the fitted skin point under each vertex.
			vec3 radial = vec3(0.0, anchor.y - bone_pivots[0].y, anchor.z);
			vec3 er = radial / max(length(radial), 1e-6);
			if (body_v2.x <= 1e-5) {
				v = vec3(anchor.x, bone_pivots[0].y, 0.0) * env_scale;
			} else {
				float h_scale = clamp(body_v2.x / ref_len, 0.15, 4.0);
				v = anchor_fit + er * (dot(VERTEX - anchor, er) * h_scale);
				vec3 ec = vec3(0.0, -er.z, er.y);
				n = normalize(vec3(rest_normal.x * h_scale, 0.0, 0.0) + ec * (dot(rest_normal, ec) * h_scale)
						+ er * dot(rest_normal, er));
			}
		} else if (region_id == 7 && !expressed) {
			// Leg: drive radial thickness from world-metre limb_radius_m, preserving segment taper.
			// An expressed mesh already carries each segment's developed leg diameter.
			vec3 rel = VERTEX - anchor;
			float r_scale = clamp(body_v2.y / ref_len, 0.35, 3.0);
			v = anchor_fit + vec3(rel.x * r_scale, rel.y * env_scale.y, rel.z * r_scale);
			n = normalize(vec3(rest_normal.x / r_scale, rest_normal.y / env_scale.y, rest_normal.z / r_scale));
		}
	}

	// Behaviour poses in posed metres; positions and normals rotate together.
	if (region_id == 0 || region_id == 6) {
		// Breathing: ~0.6 Hz, 1.5% radial swell about the trunk axis, strongest over the chest.
		float u = clamp((rest_point.x - rest_x_bounds.x) / max(rest_x_bounds.y - rest_x_bounds.x, 1e-4), 0.0, 1.0);
		float chest = smoothstep(0.15, 0.55, u) * (1.0 - smoothstep(0.85, 1.0, u));
		float swell = 0.015 * chest * (0.5 + 0.5 * sin(TIME * TAU * 0.6 + idle_phase));
		vec3 axis = vec3(anchor_fit.x, (bone_pivots[0].y + lift.y) * env_scale.y, 0.0);
		if (region_id == 0) {
			v = anchor_fit + (v - anchor_fit) * (1.0 + swell);
		} else {
			v += (anchor_fit - axis) * swell;
		}
	}
	if (region_id == 4) {
		// Jaw: a steady chew while biting; a strike holds a wide gape that snaps shut.
		float chew = max(0.5 + 0.5 * sin(TIME * 14.0 + INSTANCE_CUSTOM.x), 0.0);
		float gape = max(bite * 0.16 * chew, strike * 0.46 * pow(chew, 0.3));
		v = anchor_fit + rotate_z(v - anchor_fit, -gape);
		n = rotate_z(n, -gape);
	}
	if (bone0 == 1) {
		// Neck, head, jaw and eyes turn about the neck base: the neck bends progressively along its
		// rings and the head follows its tip. The head leads turns, dips while grazing and lifts
		// while presenting to a mate.
		vec3 root = (neck_root + lift) * env_scale;
		float face_x = max(bone_pivots[1].x * env_scale.x, root.x + 1e-4);
		float w = region_id == 1 ? smoothstep(root.x, face_x, anchor_fit.x) : 1.0;
		float nod = smoothstep(0.1, 0.4, bite) * 0.14 * (0.5 + 0.5 * sin(TIME * 5.0 + idle_phase));
		float tilt = smoothstep(0.1, 0.4, courtship) * 0.22;
		float pitch = (tilt - nod) * w;
		float yaw = clamp(0.12 * turn_rate, -0.42, 0.42) * w;
		v = root + rotate_y(rotate_z(v - root, pitch), yaw);
		n = rotate_y(rotate_z(n, pitch), yaw);
	} else if (bone0 == 2) {
		// Tail: counter-swings the gait and trails the arc of a turn; the tip moves most.
		vec3 base = (bone_pivots[2] + lift) * env_scale;
		float reach = max(base.x - rest_x_bounds.x * env_scale.x, 1e-4);
		float w = clamp((base.x - anchor_fit.x) / reach, 0.0, 1.0);
		float swing = -sin(INSTANCE_CUSTOM.x) * INSTANCE_CUSTOM.y * 0.20;
		float trail = clamp(-0.10 * turn_rate, -0.35, 0.35);
		float idle = 0.04 * sin(TIME * 1.3 + idle_phase);
		float yaw = (swing + trail + idle) * w;
		v = base + rotate_y(v - base, yaw);
		n = rotate_y(n, yaw);
	}

	// Procedural gait IK in posed world metres (feet remain on Y >= 0).
	vec3 p0, n0, p1, n1;
	pose_bone(bone0, v, n, env_scale, INSTANCE_CUSTOM.x, INSTANCE_CUSTOM.y, p0, n0);
	pose_bone(bone1, v, n, env_scale, INSTANCE_CUSTOM.x, INSTANCE_CUSTOM.y, p1, n1);
	VERTEX = mix(p1, p0, upper_w);
	NORMAL = normalize(mix(n1, n0, upper_w));

	// Slight gentle spine sway during locomotion for living silhouette readability.
	if (bone0 <= 2) {
		float sway = sin(INSTANCE_CUSTOM.x) * INSTANCE_CUSTOM.y * 0.018 * developed_dims.z * env_scale.z;
		float axial_u = (rest_point.x - rest_x_bounds.x) / max(rest_x_bounds.y - rest_x_bounds.x, 1e-4);
		VERTEX.z += sway * (axial_u - 0.5) * 2.0;
	}

	gi_world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	gi_world_nrm = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	gi_height = max(VERTEX.y, 0.0);
}

float lattice(vec2 p) {
	return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

float value_noise(vec2 p) {
	vec2 cell = floor(p);
	vec2 t = fract(p);
	t = t * t * (3.0 - 2.0 * t);
	return mix(
		mix(lattice(cell), lattice(cell + vec2(1.0, 0.0)), t.x),
		mix(lattice(cell + vec2(0.0, 1.0)), lattice(cell + vec2(1.0, 1.0)), t.x),
		t.y);
}

vec3 rgb_to_hsv(vec3 c) {
	vec4 k = vec4(0.0, -1.0 / 3.0, 2.0 / 3.0, -1.0);
	vec4 p = mix(vec4(c.bg, k.wz), vec4(c.gb, k.xy), step(c.b, c.g));
	vec4 q = mix(vec4(p.xyw, c.r), vec4(c.r, p.yzx), step(p.x, c.r));
	float d = q.x - min(q.w, q.y);
	return vec3(abs(q.z + (q.w - q.y) / (6.0 * d + 1e-10)), d / (q.x + 1e-10), q.x);
}

float coat_marks(vec3 hsv, vec3 q, vec3 n) {
	float family = fract(hsv.x * 3.0 + 0.02) * 3.0;
	float scale = mix(5.0, 13.0, hsv.y);
	float wobble = value_noise(q.yz * 3.0 + q.x) - 0.5;
	if (family < 1.0) {
		float band = sin(q.x * scale * 2.2 + wobble * 3.5);
		return smoothstep(0.5, 0.78, band) * smoothstep(-0.4, 0.3, n.y);
	} else if (family < 2.0) {
		float spot = value_noise(q.xz * scale + q.y * 2.0) * 0.6 + value_noise(q.xy * scale * 1.7) * 0.4;
		return smoothstep(0.62, 0.7, spot) * smoothstep(-0.4, 0.3, n.y);
	}
	return smoothstep(0.15, 0.4, n.y + wobble * 0.5) * smoothstep(-0.35, 0.05, q.x + wobble * 0.3);
}

// RawOpticsV1 longitudinal square-wave coat integrated over the pixel footprint.
// Preserves R + B = 0.88 and both stripe endpoints to machine precision.
vec3 raw_optics_coat(vec4 genes, float u) {
	float p = genes.x;
	float g = genes.y;
	float a = genes.z;
	float phase = 6.0 * u;
	float delta = a * min(p, 1.0 - p);
	float halfwidth = max(0.00001, 0.5 * fwidth(phase));
	float lo = fract(phase - halfwidth);
	float hi = fract(phase + halfwidth);
	float stripe = (min(hi, 1.0 - hi) - min(lo, 1.0 - lo)) / (2.0 * halfwidth);
	float q = p + delta * stripe;
	return vec3(0.12 + 0.64 * q, 0.10 + 0.68 * g, 0.12 + 0.64 * (1.0 - q));
}

void fragment() {
	bool is_eye = (region_id == 5);
	bool is_plate = (region_id == 6);
	bool is_raw_optics = (raw_optics.w > 0.5);

	METALLIC = 0.0;
	EMISSION = vec3(0.0);

	if (is_eye) {
		ALBEDO = vec3(0.014, 0.017, 0.015);
		ROUGHNESS = 0.19;
		SPECULAR = 0.5;
		AO = 1.0;
	} else if (is_raw_optics) {
		// Faithful RawOpticsV1 reflectance over the normalized rest-body envelope.
		// Bypasses artistic pigment remaps, countershading, micro-normals, specular, cavity darkening and shell tint.
		float u = clamp((rest_point.x - rest_x_bounds.x) / max(rest_x_bounds.y - rest_x_bounds.x, 1e-4), 0.0, 1.0);
		ALBEDO = raw_optics_coat(raw_optics, u);
		ROUGHNESS = 1.0;
		SPECULAR = 0.0;
		CanopyGiSample gi = sample_canopy_gi(gi_world_pos.xz, normalize(gi_world_nrm), gi_height);
		AO = mix(0.86, 1.0, gi.sky_vis);
		AO_LIGHT_AFFECT = 0.22;
		EMISSION = gi.bounce * ALBEDO * 0.45;
	} else {
		// Standard dielectric hide & keratin scutes from inherited linear pigment (converted once).
		vec3 srgb = clamp(COLOR.rgb, vec3(0.0), vec3(1.0));
		vec3 linear_coat = mix(srgb / 12.92, pow((srgb + vec3(0.055)) / 1.055, vec3(2.4)), step(vec3(0.04045), srgb));

		vec3 n_rest = normalize(rest_normal);
		vec3 weights = pow(abs(n_rest), vec3(4.0));
		weights /= max(dot(weights, vec3(1.0)), 1e-4);
		vec3 norm_q = rest_point / max(developed_dims, vec3(0.08));
		vec3 mp = norm_q * 7.0;
		float mottle = dot(weights, vec3(value_noise(mp.yz), value_noise(mp.xz), value_noise(mp.xy)));

		// Ventral/dorsal countershading (1.08 belly -> 0.82 back).
		float countershade = mix(1.08, 0.82, smoothstep(-0.6, 0.6, n_rest.y));
		vec3 pigment = linear_coat * countershade * mix(0.90, 1.06, mottle);

		if (!is_plate) {
			vec3 hsv = rgb_to_hsv(srgb);
			float marks = coat_marks(hsv, norm_q * 6.0, n_rest);
			vec3 mark_colour = linear_coat * vec3(0.32, 0.28, 0.25);
			pigment = mix(pigment, mark_colour * countershade, marks * mix(0.50, 0.78, hsv.y));
		} else {
			// Keratin armour scutes read darker and harder beside matte bare legs/hide.
			pigment *= 0.74;
		}

		// Metric band-limited dermal pores (2.5 mm on hide) and keratin ridges (5 mm on plates).
		// Fade smoothly when pixel footprint exceeds half the feature period to eliminate shimmer.
		float footprint = max(length(dFdx(rest_point)), length(dFdy(rest_point)));
		float period = is_plate ? 0.005 : 0.0025;
		float detail_fade = 1.0 - smoothstep(period * 0.4, period * 0.85, footprint);
		if (detail_fade > 0.005) {
			float h;
			if (is_plate) {
				// Aligned longitudinal keratin growth ridges across scutes.
				float ridge = sin(rest_point.x * (TAU / period) + value_noise(rest_point.xz * 80.0) * 1.4);
				h = ridge * 0.00012;
			} else {
				// Shallow isotropic dermal pores.
				vec3 dp = rest_point / period;
				float pore = dot(weights, vec3(value_noise(dp.yz), value_noise(dp.xz), value_noise(dp.xy)));
				h = (pore - 0.5) * 0.00010;
			}
			// Screen-space view normal perturbation from metric height derivatives.
			vec3 dpdx = dFdx(VERTEX);
			vec3 dpdy = dFdy(VERTEX);
			float dhdx = dFdx(h);
			float dhdy = dFdy(h);
			vec3 r1 = cross(dpdy, NORMAL);
			vec3 r2 = cross(NORMAL, dpdx);
			float det = dot(dpdx, r1);
			if (abs(det) > 1e-10) {
				vec3 surf_grad = sign(det) * (dhdx * r1 + dhdy * r2) / max(abs(det), 1e-6);
				NORMAL = normalize(NORMAL - surf_grad * detail_fade);
			}
		}

		ALBEDO = pigment;
		float rough_var = mix(0.0, (mottle - 0.5) * 0.12, detail_fade);
		ROUGHNESS = is_plate ? clamp(0.60 + rough_var, 0.52, 0.68) : clamp(0.85 + rough_var, 0.78, 0.92);
		SPECULAR = is_plate ? 0.36 : 0.24;

		CanopyGiSample gi = sample_canopy_gi(gi_world_pos.xz, normalize(gi_world_nrm), gi_height);
		AO = mix(0.86, 1.0, gi.sky_vis) * mix(0.76, 1.0, cavity_vis);
		AO_LIGHT_AFFECT = 0.22;
		EMISSION = gi.bounce * ALBEDO * 0.45;
	}

	if (look_mask_pass > 0.5) {
		ALBEDO = vec3(0.0);
		SPECULAR = 0.0;
		ROUGHNESS = 1.0;
		EMISSION = vec3(1.0);
	}
}
