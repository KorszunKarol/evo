shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, fog_disabled;
// The cloud sea the island floats over. AMBIENT: the simulation has no clouds,
// so this layer sits wholly below the island and never shades the terrain.
//
// The mesh is a flat lid at the top of the cloud layer. Each pixel raymarches a
// baked cumulus heightfield (tools/look/gen_textures.py: billow caps stacked into
// cauliflower heads) to find the cloud surface, then lights it with the colour
// script: lit tops, cool shaded flanks, a silver lining toward the sun, and air
// perspective that reaches exactly the sky's horizon colour in the distance.
// Runs identically in Compatibility (plain fragment loop, no compute).

uniform sampler2D cumulus : filter_linear_mipmap, repeat_enable;
uniform float layer_base = -60.0;     // world y of the cloud floor
uniform float layer_height = 24.0;    // tallest heads rise this far above the floor
uniform float tile_metres = 640.0;
uniform float fade_distance = 900.0;  // air reaches the horizon colour by here
uniform int march_steps = 40;
// Heightfield values below this are open air: gaps through which the deep void shows.
uniform float coverage_cut = 0.46;

global uniform float world_time;
global uniform vec3 sun_direction;
global uniform vec3 look_sky_horizon;
global uniform vec3 look_sky_zenith;
global uniform vec3 look_cloud_lit;
global uniform vec3 look_cloud_shade;
global uniform vec3 look_sun_color;
global uniform float look_mask_pass;

varying vec3 world_point;

float height_at(vec2 xz) {
	vec2 uv = xz / tile_metres + vec2(world_time * 0.0004, world_time * 0.00017);
	float c = texture(cumulus, uv).r;
	// Below the cut the floor drops away, so gaps read as holes, not low cloud.
	return layer_base + layer_height * (c - coverage_cut) / (1.0 - coverage_cut);
}

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	vec3 cam = (INV_VIEW_MATRIX * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
	vec3 dir = normalize(world_point - cam);
	vec3 pos = world_point;
	if (dir.y > -0.002) {
		discard;
	}
	// March down through the layer; step length shrinks as the ray steepens.
	float span = layer_height / max(-dir.y, 0.04);
	float dt = span / float(march_steps);
	float t0 = 0.0;
	float t1 = span;
	bool hit = false;
	for (int i = 1; i <= march_steps; i++) {
		float t = dt * float(i);
		vec3 q = pos + dir * t;
		if (q.y <= height_at(q.xz)) {
			t0 = t - dt;
			t1 = t;
			hit = true;
			break;
		}
	}
	// Refine the crossing so billow edges stay crisp.
	for (int i = 0; i < 5; i++) {
		float tm = 0.5 * (t0 + t1);
		vec3 q = pos + dir * tm;
		if (q.y <= height_at(q.xz)) { t1 = tm; } else { t0 = tm; }
	}
	vec3 h = pos + dir * t1;
	vec3 sun = normalize(sun_direction);
	float dist = length(h - cam);
	float air = clamp(1.0 - exp(-dist / fade_distance * 2.2), 0.0, 1.0);
	vec3 col;
	if (!hit) {
		// Open gap: deep sky below the island, bluest straight down, hazing toward
		// the horizon colour with distance like everything else.
		float down = clamp(-dir.y, 0.0, 1.0);
		col = mix(look_sky_horizon, look_sky_zenith, 0.75 + 0.25 * down) * 0.55;
		col = mix(col, look_sky_horizon, air * air);
	} else {
		float e = 2.5;
		float hx = height_at(h.xz + vec2(e, 0.0)) - height_at(h.xz - vec2(e, 0.0));
		float hz = height_at(h.xz + vec2(0.0, e)) - height_at(h.xz - vec2(0.0, e));
		vec3 n = normalize(vec3(-hx, 2.0 * e, -hz));
		float rel = (h.y - layer_base) / layer_height;

		float sun_up = smoothstep(-0.12, 0.06, sun.y);
		// Soft self-shadow: a few taps toward the sun across the heightfield.
		float shade = 0.0;
		vec3 to_sun = normalize(vec3(sun.x, max(sun.y, 0.08), sun.z));
		for (int i = 1; i <= 4; i++) {
			vec3 s = h + to_sun * (6.0 * float(i));
			shade = max(shade, clamp((height_at(s.xz) - s.y) / 6.0, 0.0, 1.0));
		}
		float wrap = smoothstep(0.35, 0.95, dot(n, to_sun) * 0.5 + 0.5) * (1.0 - shade * 0.85);
		// Painted form: heads lit, flanks and valleys fall into the cool shade colour.
		float form = wrap * smoothstep(0.15, 0.75, rel) * mix(0.55, 1.0, n.y);
		col = mix(look_cloud_shade, look_cloud_lit, smoothstep(0.12, 0.8, form));
		col *= mix(0.78, 1.0, smoothstep(0.0, 0.4, rel));
		// Silver lining: billow rims facing away from us glow toward the sun.
		vec3 v = -dir;
		float rim = pow(1.0 - clamp(dot(n, v), 0.0, 1.0), 3.0);
		float forward = pow(clamp(dot(dir, sun) * 0.5 + 0.5, 0.0, 1.0), 4.0);
		col += look_sun_color * rim * forward * 0.6 * sun_up;
		// The carpet is the under-layer, below the cumulus: keep it a step darker
		// so the heads standing on it carry the value contrast.
		col *= 0.78;
		// Air perspective: dissolve into exactly the sky horizon colour.
		col = mix(col, look_sky_horizon, air);
	}
	ALBEDO = col;
	if (look_mask_pass > 0.5) {
		ALBEDO = vec3(0.0);
	}
}
