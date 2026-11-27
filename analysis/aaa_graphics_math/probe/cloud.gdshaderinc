// Units are world metres. Receiver and sky must bind the same uniforms.
uniform sampler2D weather : filter_linear, repeat_enable;
uniform vec2 advection_m = vec2(0.0);
uniform vec3 to_sun = vec3(0.6, 0.8, 0.0);
const float BASE = 900.0;
const float THICK = 240.0;
const float EXT = 2.4;
vec2 cloud_map(vec2 p) {
	return textureLod(weather, (p - advection_m) / 8192.0, 0.0).rg;
}
float column_density(vec2 p, float u) {
	vec2 m = cloud_map(p);
	return 6.0 * u * (1.0-u) * mix(m.x, m.y, u);
}
// Three-point Gauss-Legendre on the remaining intersected slab.
float cloud_shadow(vec3 p) {
	float mu = to_sun.y;
	if (mu <= 0.0 || p.y >= BASE + THICK) { return 1.0; }
	float lo = clamp((p.y - BASE) / THICK, 0.0, 1.0);
	float span = 1.0 - lo;
	float tau = 0.0;
	for (int i=0; i<3; i++) {
		float u = lo + span * (0.5 + float(i-1)*0.38729833462);
		vec2 q = p.xz + (BASE + THICK*u - p.y) * to_sun.xz / mu;
		tau += (i==1 ? 4.0/9.0 : 5.0/18.0) * column_density(q, u);
	}
	return exp(-EXT * span * tau / mu);
}
float phase_hg(float c, float g) {
	float q = 1.0 + g*g - 2.0*g*c;
	return (1.0-g*g) / (12.56637061*q*sqrt(q));
}
