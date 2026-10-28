shader_type spatial;
	render_mode cull_disabled;
varying vec3 worldPoint;
uniform sampler2D water_normal;
uniform sampler2D water_caustics;
void vertex() { worldPoint = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz; }
void fragment() {
 float depth = COLOR.a;
 vec2 uv = worldPoint.xz * 0.035;
 vec3 normal_a = texture(water_normal, uv + vec2(TIME * 0.008, TIME * 0.004)).rgb;
 vec3 normal_b = texture(water_normal, uv * 1.7 - vec2(TIME * 0.005, TIME * 0.009)).rgb;
 NORMAL_MAP = mix(normal_a, normal_b, 0.5);
 float caustic = texture(water_caustics, uv * 1.8 + vec2(TIME * 0.01, -TIME * 0.006)).r;
 vec3 shallow = vec3(0.08, 0.30, 0.28);
 vec3 deep = vec3(0.015, 0.075, 0.11);
	 ALBEDO = mix(shallow, deep, smoothstep(0.02, 0.9, depth)) + vec3(caustic * 0.02);
	 ALPHA = 0.58 + depth * 0.18;
	 ROUGHNESS = 0.62; METALLIC = 0.0; SPECULAR = 0.12;
}
