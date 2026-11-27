vec4 march(vec3 p, vec3 v, float jitter, out float mean_depth) {
	mean_depth=0.0;
	float vy = v.y;
	if (abs(vy)<0.0001) { return vec4(0.0); }
	float t0=(BASE-p.y)/vy, t1=(BASE+THICK-p.y)/vy;
	float a=max(0.0,min(t0,t1)), b=min(24000.0,max(t0,t1));
	if (b<=a) { return vec4(0.0); }
	float ds=(b-a)/12.0, tr=1.0;
	vec3 light=vec3(0.0);
	float phase=mix(phase_hg(dot(v,to_sun),-0.24),phase_hg(dot(v,to_sun),0.66),0.84);
	for (int i=0; i<12; i++) {
		vec3 q=p+v*(a+(float(i)+jitter)*ds);
		float u=clamp((q.y-BASE)/THICK,0.0,1.0);
		vec2 m=cloud_map(q.xz);
		float dens=6.0*u*(1.0-u)*mix(m.x,m.y,u);
		float opacity=1.0-exp(-EXT*dens*ds/THICK);
		// Exact vertical residual column for frozen local weather coefficients.
		float f1=2.0*u*u*u-1.5*u*u*u*u;
		float f0=3.0*u*u-2.0*u*u*u-f1;
		float sun_tau=EXT*dot(m,vec2(0.5-f0,0.5-f1))/max(to_sun.y,0.08);
		float powder=(1.0-exp(-2.0*sun_tau))*exp(-0.35*sun_tau);
		vec3 source=vec3(0.28,0.34,0.41)+solar_rgb*(phase*exp(-sun_tau)+0.06*powder)*smoothstep(0.0,0.12,to_sun.y);
		mean_depth+=tr*opacity*(a+(float(i)+jitter)*ds);
		light+=tr*opacity*source;
		tr*=1.0-opacity;
	}
	mean_depth/=max(1.0-tr,0.00001);
	float air=exp(-0.000045*a);
	return vec4(light*air+(1.0-tr)*(1.0-air)*sky_horizon,1.0-tr);
}
