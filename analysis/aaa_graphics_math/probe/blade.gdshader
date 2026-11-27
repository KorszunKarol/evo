shader_type spatial;
render_mode cull_disabled, unshaded;
uniform float time_s;
varying float along;
void vertex() {
	vec3 root = MODEL_MATRIX[3].xyz;
	float angle = 0.48 + 0.30*sin(dot(root.xz,vec2(0.08,0.03))-time_s);
	float t = UV.y;
	float len = VERTEX.y;
	VERTEX.x += len*(1.0-cos(angle*t))/max(angle*t,0.0001);
	VERTEX.y = len*sin(angle*t)/max(angle*t,0.0001);
	along=t;
}
void fragment() {
	ALBEDO=mix(vec3(0.045,0.084,0.027),vec3(0.22,0.34,0.082),along);
}
