shader_type spatial;
render_mode depth_draw_opaque;
// Earthy Naturalist Diorama ground: mossy meadow, damp brown game trails and shore mud.
// TRUTH (landscape_active): the flora cell fields of WorldRenderer.apply_landscape, the same
// contract as look_terrain. Trail compaction bares soil, the soil's own linear colour tints
// the dirt, moisture and humus darken it (never below DIRT_FLOOR), canopy shade turns
// meadow into moss and litter. AMBIENT: detail texture, macro variation and the shore band.

uniform sampler2D ground_detail : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D macro_noise : filter_linear_mipmap, repeat_enable;
uniform float detail_metres = 2.2;
uniform float water_level = -1000.0;
uniform bool landscape_active = false;
uniform vec2 landscape_size = vec2(1.0);
uniform sampler2D landscape_humus : filter_linear, repeat_disable;
uniform sampler2D landscape_soil_moisture : filter_linear, repeat_disable;
uniform sampler2D landscape_compaction_trail : filter_linear, repeat_disable;
uniform sampler2D landscape_canopy_shade : filter_linear, repeat_disable;
uniform sampler2D landscape_soil_linear_rgb : filter_linear, repeat_disable;
// Linear palette (documentary: olive meadow, moss, straw, rich damp brown soil).
// The meadow mean matches diorama_foliage turf_color, so grass roots dissolve into the ground.
uniform vec3 meadow_color = vec3(0.075, 0.15, 0.026);
uniform vec3 meadow_sun_color = vec3(0.14, 0.23, 0.035);
uniform vec3 moss_color = vec3(0.035, 0.085, 0.018);
uniform vec3 straw_color = vec3(0.24, 0.2, 0.08);
uniform vec3 dirt_color = vec3(0.105, 0.062, 0.034);
uniform vec3 litter_color = vec3(0.14, 0.075, 0.03);
uniform vec3 pebble_color = vec3(0.2, 0.18, 0.15);
const float DIRT_FLOOR = 0.018;
// Turf is a canopy of upright blades, not a flat sheet: under a low sun it catches light like
// the blades standing in it. The meadow's shading normal leans this far toward the sun
// (diorama_foliage leans groundcover roots the same way), so the sward and its blades share
// one lit tone. AMBIENT shading only; bare soil keeps its true normal.
uniform float turf_sun_lean = 0.3;
global uniform vec3 sun_direction;

varying vec3 world_point;

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	vec2 p = world_point.xz;
	vec4 detail = texture(ground_detail, p / detail_metres);
	vec4 broad = texture(ground_detail, p / (detail_metres * 5.3) + vec2(0.37, 0.11));
	float macro = texture(macro_noise, p / 45.0).r;
	float trail = 0.0;
	float humus = 0.25;
	float wet = 0.2;
	float shade = 0.0;
	vec3 soil = dirt_color;
	if (landscape_active) {
		vec2 uv = p / landscape_size;
		trail = clamp(texture(landscape_compaction_trail, uv).r, 0.0, 1.0);
		humus = clamp(texture(landscape_humus, uv).r, 0.0, 1.0);
		wet = clamp(texture(landscape_soil_moisture, uv).r, 0.0, 1.0);
		shade = clamp(texture(landscape_canopy_shade, uv).r, 0.0, 1.0);
		// Earthy calibration of the soil's own colour: keep its hue, settle its value.
		vec3 raw = max(texture(landscape_soil_linear_rgb, uv).rgb, vec3(0.0));
		soil = mix(dirt_color, raw * (dot(dirt_color, vec3(0.333)) / max(dot(raw, vec3(0.333)), 1e-3)), 0.6);
	}
	float above = world_point.y - water_level;
	float shore = 1.0 - smoothstep(0.02, 0.16 + 0.12 * broad.r, above);
	wet = max(wet, shore);
	// Trails cut a crisp bare edge through the turf, broken only finely by the detail height.
	float bare = smoothstep(0.3, 0.42, trail + (detail.a - 0.5) * 0.18 + (broad.r - 0.5) * 0.08);
	bare = max(bare, shore * smoothstep(0.3, 0.6, broad.a + 0.3));
	float dry = smoothstep(0.5, 0.85, macro + 0.25 * broad.r) * (1.0 - shade) * (1.0 - wet);
	// Two detail scales so the turf tone never shows the 2.2 m tile.
	float turf = mix(detail.r, broad.r, 0.45);
	vec3 meadow = mix(meadow_color, meadow_sun_color, turf * (1.0 - 0.6 * shade));
	meadow = mix(meadow, moss_color * (0.8 + 0.4 * detail.r), clamp(shade * 0.85 + humus * 0.25, 0.0, 1.0));
	meadow = mix(meadow, straw_color * (0.75 + 0.5 * detail.r), dry * 0.3);
	meadow = mix(meadow, litter_color * (0.7 + 0.6 * detail.r), detail.b * shade * 0.8);
	vec3 dirt = soil * (0.75 + 0.5 * detail.a);
	dirt = mix(dirt, pebble_color * (0.8 + 0.4 * detail.a), detail.g * (1.0 - shore) * 0.7);
	vec3 albedo = mix(meadow, dirt, bare);
	// Damp humus darkens, but stays a readable brown.
	albedo *= mix(1.0, 0.6, clamp(wet * 0.75 + humus * 0.25, 0.0, 1.0) * mix(0.55, 1.0, bare));
	ALBEDO = max(albedo, vec3(DIRT_FLOOR, DIRT_FLOOR * 0.7, DIRT_FLOOR * 0.45));
	ROUGHNESS = mix(0.95, mix(0.9, 0.42, wet), bare);
	SPECULAR = mix(0.25, 0.45, wet * bare);
	// Detail relief: tufts in the meadow, pebbles and ruts on the trail.
	vec2 texel = vec2(1.0 / 512.0);
	float hx = texture(ground_detail, p / detail_metres + vec2(texel.x, 0.0)).a - texture(ground_detail, p / detail_metres - vec2(texel.x, 0.0)).a;
	float hz = texture(ground_detail, p / detail_metres + vec2(0.0, texel.y)).a - texture(ground_detail, p / detail_metres - vec2(0.0, texel.y)).a;
	NORMAL_MAP = normalize(vec3(-hx * 6.0, hz * 6.0, 1.0)) * 0.5 + 0.5;
	// Soft turf (blades carry the meadow's relief); full relief on bare ground.
	NORMAL_MAP_DEPTH = mix(0.25, 1.0, bare);
	if (sun_direction.y > 0.0) {
		vec3 sun_view = normalize((VIEW_MATRIX * vec4(sun_direction, 0.0)).xyz);
		NORMAL = normalize(mix(NORMAL, sun_view, turf_sun_lean * (1.0 - bare)));
	}
	AO = mix(0.75, 1.0, detail.a);
	AO_LIGHT_AFFECT = 0.25;
}
