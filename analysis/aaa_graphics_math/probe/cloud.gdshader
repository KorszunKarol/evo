shader_type sky;
render_mode use_quarter_res_pass, disable_fog;
#include "cloud.gdshaderinc"

uniform vec3 sky_horizon = vec3(0.52,0.67,0.82);
uniform vec3 sky_zenith = vec3(0.13,0.31,0.58);
uniform vec3 solar_rgb = vec3(6.0,5.8,5.3);

#include "march.gdshaderinc"

void sky() {
	vec3 clear_sky=mix(sky_horizon,sky_zenith,sqrt(max(EYEDIR.y,0.0)));
	if (AT_CUBEMAP_PASS) {
		COLOR=clear_sky;
	} else if (AT_QUARTER_RES_PASS) {
		float mean_depth;
		vec4 c=march(POSITION,EYEDIR,0.5,mean_depth);
		COLOR=c.rgb;
		ALPHA=c.a;
	} else {
		COLOR=QUARTER_RES_COLOR.rgb+(1.0-QUARTER_RES_COLOR.a)*clear_sky;
	}
}
