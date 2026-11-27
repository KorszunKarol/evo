shader_type spatial;
render_mode unshaded;
#include "cloud.gdshaderinc"
uniform bool use_shadow = true;
varying vec3 world_p;
void vertex() {
	world_p=(MODEL_MATRIX*vec4(VERTEX,1.0)).xyz;
}
void fragment() {
	float vis=use_shadow ? cloud_shadow(world_p) : 1.0;
	ALBEDO=vec3(0.12,0.2,0.055)*(0.22+0.78*vis);
}
