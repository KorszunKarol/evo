shader_type spatial;
render_mode cull_back;
// Fallen bodies (CarcassRenderer). Standard dielectric diffuse/GGX BRDF: no custom light(),
// rim, fill or glow. Hide dries with age, feeding opens it to flesh and then to bone.
#include "res://assets/shaders/canopy_gi.gdshaderinc"

// VERTEX  = rest body in sphere-equivalent radius units (+X head end, belly near Y = 0, Z lateral);
//           the instance basis scales it by radius_m.
// UV.x    = rear (0) to head (1) along the body.
// INSTANCE_CUSTOM = (freshness 0..1, remaining mass fraction 0..1, pattern seed 0..1, radius_m)

global uniform float look_mask_pass;

varying vec3 rest_point;
varying vec3 rest_normal;
varying float body_t;
varying flat vec4 carcass;
varying vec3 gi_world_pos;
varying vec3 gi_world_nrm;
varying float gi_height;

void vertex() {
	rest_point = VERTEX;
	rest_normal = NORMAL;
	body_t = UV.x;
	carcass = INSTANCE_CUSTOM;
	// The emptied body settles: up to 28% lower once nothing is left inside.
	float squash = mix(0.72, 1.0, clamp(carcass.y, 0.0, 1.0));
	VERTEX.y *= squash;
	NORMAL = normalize(vec3(NORMAL.x, NORMAL.y / squash, NORMAL.z));
	gi_world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	gi_world_nrm = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	gi_height = max(VERTEX.y, 0.0) * max(carcass.w, 0.0);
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

float triplanar_noise(vec3 p, vec3 weights) {
	return dot(weights, vec3(value_noise(p.yz), value_noise(p.xz), value_noise(p.xy)));
}

void fragment() {
	float fresh = clamp(carcass.x, 0.0, 1.0);
	float eaten = 1.0 - clamp(carcass.y, 0.0, 1.0);
	float radius_m = max(carcass.w, 1e-3);
	vec3 n_rest = normalize(rest_normal);
	vec3 weights = pow(abs(n_rest), vec3(4.0));
	weights /= max(dot(weights, vec3(1.0)), 1e-4);
	vec3 q = rest_point + vec3(carcass.z * 17.0, 0.0, carcass.z * 29.0);
	float mottle = triplanar_noise(q * 3.0, weights);
	float fine = triplanar_noise(q * 14.0, weights);

	// Hide: tawny when fresh, dark and dull as it dries.
	vec3 hide = mix(vec3(0.12, 0.095, 0.075), vec3(0.28, 0.19, 0.12), fresh) * mix(0.80, 1.10, mottle);
	// Opened flesh: wet crimson when fresh, dried liver-brown later.
	vec3 flesh = mix(vec3(0.11, 0.04, 0.03), vec3(0.34, 0.035, 0.04), fresh) * mix(0.85, 1.08, fine);
	vec3 bone = vec3(0.60, 0.55, 0.45) * mix(0.88, 1.04, fine);

	// Mouths open the back and flanks first; the opening spreads with the eaten fraction.
	float upper = smoothstep(-0.2, 0.6, n_rest.y);
	float field = (0.6 * value_noise(q.xz * 2.3) + 0.4 * mottle) * mix(0.62, 1.0, upper);
	float threshold = 1.05 - 1.15 * eaten;
	float wound = smoothstep(threshold - 0.05, threshold + 0.05, field);
	// Ribs across the mid-body show through the opening once a third of the mass is gone.
	float rib_zone = smoothstep(0.28, 0.36, body_t) * (1.0 - smoothstep(0.62, 0.70, body_t));
	float rib = smoothstep(0.55, 0.9, abs(sin(body_t * PI * 18.0)));
	float bone_mask = wound * (rib_zone * rib * smoothstep(0.30, 0.65, eaten) + 0.7 * smoothstep(0.75, 1.0, eaten));
	bone_mask = clamp(bone_mask, 0.0, 1.0);

	vec3 albedo = mix(hide, flesh, wound);
	albedo = mix(albedo, bone, bone_mask);

	// Metric band-limited relief: fine hide grain and rib bars, faded out below pixel size.
	vec3 metric = rest_point * radius_m;
	float footprint = max(length(dFdx(metric)), length(dFdy(metric)));
	float grain_fade = 1.0 - smoothstep(0.0015, 0.004, footprint);
	float rib_period = 0.19 * radius_m;
	float rib_fade = 1.0 - smoothstep(rib_period * 0.3, rib_period * 0.7, footprint);
	float h = (fine - 0.5) * 0.0008 * grain_fade + rib * bone_mask * 0.05 * rib_period * rib_fade;
	vec3 dpdx = dFdx(VERTEX);
	vec3 dpdy = dFdy(VERTEX);
	vec3 r1 = cross(dpdy, NORMAL);
	vec3 r2 = cross(NORMAL, dpdx);
	float det = dot(dpdx, r1);
	if (abs(det) > 1e-10) {
		vec3 surf_grad = sign(det) * (dFdx(h) * r1 + dFdy(h) * r2) / max(abs(det), 1e-6);
		NORMAL = normalize(NORMAL - surf_grad);
	}

	METALLIC = 0.0;
	ALBEDO = albedo;
	float flesh_rough = mix(0.78, 0.42, fresh);
	ROUGHNESS = mix(mix(0.88, flesh_rough, wound), 0.68, bone_mask);
	SPECULAR = mix(mix(0.24, 0.40, wound * fresh), 0.32, bone_mask);

	CanopyGiSample gi = sample_canopy_gi(gi_world_pos.xz, normalize(gi_world_nrm), gi_height);
	float contact = mix(0.62, 1.0, smoothstep(0.0, 0.30, rest_point.y));
	AO = mix(0.86, 1.0, gi.sky_vis) * contact;
	AO_LIGHT_AFFECT = 0.22;
	EMISSION = gi.bounce * ALBEDO * 0.45;

	if (look_mask_pass > 0.5) {
		ALBEDO = vec3(0.0);
		SPECULAR = 0.0;
		ROUGHNESS = 1.0;
		EMISSION = vec3(0.0);
	}
}
