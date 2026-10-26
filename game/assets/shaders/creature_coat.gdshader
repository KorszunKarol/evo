shader_type spatial;
// Instance COLOR carries the snapshot species palette scaled by vitality.
varying vec3 bodyPoint;
varying float creatureVariation;
void vertex() {
	bodyPoint = VERTEX;
	creatureVariation = fract(sin(float(INSTANCE_ID) * 91.73) * 43758.5453);
}
void fragment() {
	float stripe = smoothstep(0.38, 0.72, sin(bodyPoint.x * 8.0 + bodyPoint.z * 3.0) * 0.5 + 0.5);
	float underside = smoothstep(0.18, -0.48, bodyPoint.y);
	float eye = step(0.82, bodyPoint.x) * step(0.60, bodyPoint.y) * step(0.14, abs(bodyPoint.z));
	float hoof = step(-1.42, bodyPoint.y) * step(bodyPoint.y, -1.08);
	vec3 warm = mix(vec3(0.18, 0.11, 0.07), vec3(0.42, 0.27, 0.14), creatureVariation);
	vec3 coat = mix(COLOR.rgb * 0.66, COLOR.rgb * 0.82, stripe);
	coat = mix(coat, warm, 0.24);
	coat = mix(coat, warm, underside * 0.48);
	coat = mix(coat, vec3(0.035, 0.025, 0.018), eye);
	coat = mix(coat, vec3(0.12, 0.075, 0.035), hoof);
	ALBEDO = coat;
	ROUGHNESS = mix(0.90, 0.96, underside);
	SPECULAR = 0.10;
}
