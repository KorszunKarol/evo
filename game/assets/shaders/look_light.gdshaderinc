// The one light model for every lit Painted World material (documentation/graphics/art_bible.md).
// Include after render_mode; it defines light(). For thin leaves and blades,
// #define LOOK_FOLIAGE before including; for fur and hide, #define LOOK_FUR.
//
// Painted value structure: a form turns from light to shade across a short
// terminator band, then the lit side flattens into one big light value, the way a
// painter simplifies (instead of Lambert's long gradient). Shade is never black:
// ambient (cool sky, set by LookDirector) fills it, and cast shadows use the same
// ramp so they read as soft-edged painted shapes.
//
// One model, tuned once: a lighting change can no longer break one material and
// not another (black grass back faces came from per-material diffuse modes).

float look_ramp(float x, float lo, float hi) {
	return smoothstep(lo, hi, x);
}

void light() {
	vec3 lit = LIGHT_COLOR / PI;
	float ndl = dot(NORMAL, LIGHT);
	float shadow = ATTENUATION;
#ifdef LOOK_FOLIAGE
	// Leaves are thin: light from either side reaches them, and light shining
	// through glows warm toward the viewer.
	float ramp = look_ramp(ndl * 0.5 + 0.5, 0.3, 0.8);
	float through = pow(clamp(dot(-VIEW, LIGHT) * 0.5 + 0.5, 0.0, 1.0), 4.0);
	DIFFUSE_LIGHT += lit * shadow * (ramp + through * 0.45);
#else
	float ramp = look_ramp(ndl, -0.05, 0.42);
	DIFFUSE_LIGHT += lit * shadow * ramp;
#endif
#ifdef LOOK_FUR
	// Fur and hide: a soft velvet sheen where the coat turns away from the viewer, in the coat's
	// own colour (DIFFUSE_LIGHT is multiplied by albedo). Matte surfaces only, so shells and
	// eyes keep their highlight; it reads as sculpted fur, not plastic.
	float fur = smoothstep(0.7, 0.9, ROUGHNESS);
	float grazing = pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 3.0);
	DIFFUSE_LIGHT += lit * shadow * fur * grazing * clamp(ndl * 0.6 + 0.4, 0.0, 1.0) * 0.4;
#endif
	// Soft painted highlight; only wet or waxy surfaces (low roughness) show it.
	vec3 h = normalize(VIEW + LIGHT);
	float gloss = 1.0 - ROUGHNESS;
	float spec = pow(clamp(dot(NORMAL, h), 0.0, 1.0), mix(6.0, 96.0, gloss)) * gloss * gloss;
	SPECULAR_LIGHT += lit * shadow * spec * SPECULAR_AMOUNT * step(0.0, ndl);
}
