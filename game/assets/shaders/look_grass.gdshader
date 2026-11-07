shader_type spatial;
render_mode cull_disabled;
#define LOOK_FOLIAGE
#include "res://assets/shaders/look_light.gdshaderinc"
#include "res://assets/shaders/look_wind.gdshaderinc"
// Ground-cover carpet: procedural blades instanced per 4 m tile (GrassField.gd).
//
// TRUTH (per terrain cell, from the snapshot, via GrassField's maps):
//   turf.r  cover density: biome base x soil fertility, zero under water / on rock
//   turf.g  vigour (blade height) from soil nitrogen and water
//   turf.b  drought (soil water deficit) -> straw tips
//   biome.rgb  forest / wetland / alpine weights (plains the remainder) -> which
//              plant communities make up the carpet
// AMBIENT: blade shapes, clumping (baked Voronoi), flower colours, wind.
// No runtime hash noise: every per-blade random value is baked into the mesh.
//
// Mesh layout per blade vertex: VERTEX.xz root in tile space, VERTEX.y = t (0 root..1 tip);
// UV.x = side (-1, 1, 0 at tip); COLOR = (keep, lod, size, kind / 4); UV2 = (hue, facing).

uniform sampler2D turf : filter_linear, repeat_disable;
uniform sampler2D biome : filter_linear, repeat_disable;
uniform sampler2D height_map : filter_linear, repeat_disable;
uniform sampler2D clumps : filter_linear, repeat_enable;
uniform vec2 grid_size = vec2(64.0);     // terrain cells
uniform float cell_size = 1.0;
uniform float clump_metres = 16.0;
uniform float fade_distance = 38.0;
uniform float water_level = -1e6;   // static pond level (m), as look_terrain
// Painted blade shading (gen_textures.blade_texture): R form, G veins, B mottling.
uniform sampler2D blade_tex : filter_linear_mipmap, repeat_disable;
// Unlit ground colour baked from look_terrain (GrassField._bake_ground); roots take it
// so the carpet grows out of the painted ground instead of sitting on it.
uniform sampler2D ground_albedo : source_color, filter_linear, repeat_disable;
uniform vec4 ground_rect = vec4(0.0, 0.0, 64.0, 0.0);  // x0, z0, size, baked (0/1)

global uniform vec4 look_world_bounds;
global uniform float look_mask_pass;
global uniform vec3 look_shadow_tint;
global uniform float daylight;

const int FINE = 0;
const int TUSSOCK = 1;
const int FORB = 2;
const int FLOWER = 3;
const int SEDGE = 4;

varying float v_t;
varying float v_side;
varying flat int v_kind;
varying vec3 v_tint;      // x hue jitter, y drought, z clump value
varying vec4 v_community; // plains, forest, wetland, alpine
varying vec3 v_light_n;   // world-space shading normal, shared by both blade faces
varying vec3 v_ground;    // baked ground colour under the root

// Share of each kind that survives, per community, relative to its share of the
// mesh (fine .50, tussock .14, forb .14, flower .08, sedge .14).
float kind_keep(int kind, vec4 c, float fertility) {
	vec4 p;
	if (kind == FINE) { p = vec4(1.0, 0.75, 0.35, 0.85); }
	else if (kind == TUSSOCK) { p = vec4(0.75, 0.55, 0.80, 0.25); }
	else if (kind == FORB) { p = vec4(0.60, 1.00, 0.30, 0.70); }
	else if (kind == FLOWER) { p = vec4(0.85, 0.20, 0.35, 0.75) * smoothstep(0.2, 0.7, fertility); }
	else { p = vec4(0.0, 0.0, 1.0, 0.0); }
	return dot(p, c);
}

// Blade half-width along t, by kind (metres, before LOD widening).
float blade_width(int kind, float t) {
	if (kind == FORB) { return 0.035 * pow(sin(3.14159 * clamp(t * 0.92 + 0.04, 0.0, 1.0)), 0.7); }
	if (kind == FLOWER) { return t > 0.9 ? 0.022 : 0.004; }
	if (kind == TUSSOCK) { return 0.026 * (1.0 - t * 0.9); }
	if (kind == SEDGE) { return 0.014 * (1.0 - t * 0.85); }
	return 0.019 * (1.0 - t * 0.92);
}

void vertex() {
	vec3 root = (MODEL_MATRIX * vec4(VERTEX.x, 0.0, VERTEX.z, 1.0)).xyz;
	float t = VERTEX.y;
	float keep_rand = COLOR.r;
	float lod_rand = COLOR.g;
	float size_rand = COLOR.b;
	int kind = int(round(COLOR.a * 4.0));
	float hue = UV2.x;
	float facing = UV2.y * 6.28318;

	vec2 cell_uv = (root.xz / cell_size + 0.5) / grid_size;
	vec4 tf = texture(turf, cell_uv);
	vec3 bw = texture(biome, cell_uv).rgb;
	float plains = max(0.0, 1.0 - bw.r - bw.g - bw.b);
	vec4 community = vec4(plains, bw);
	vec4 clump = texture(clumps, root.xz / clump_metres);

	// Distance thinning. LOD1 tiles hold exactly the blades with lod_rand < 0.25,
	// and the keep fraction is 0.25 where LOD0 hands over, so nothing pops.
	vec3 cam = (INV_VIEW_MATRIX * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
	float dist = length(root - cam);
	float lod_keep = mix(1.0, 0.25, smoothstep(0.1, 0.45, dist / fade_distance))
		* (1.0 - smoothstep(0.75, 1.0, dist / fade_distance));
	// Clumps share density: dense tussocks with thinner gaps between them.
	float density = tf.r * mix(0.7, 1.3, clump.r);
	bool inside = all(greaterThan(root.xz, look_world_bounds.xy)) && all(lessThan(root.xz, look_world_bounds.zw));
	// A meadow stays closed until the soil is genuinely poor: cover saturates early,
	// so sim density reads as lush vs thin rather than as uniform sparseness.
	// Per blade, the terrain's own sand test (look_terrain shore bands), so no blade
	// stands on painted sand; wetland sedge still reaches the waterline.
	float above = texture(height_map, cell_uv).r - water_level;
	float dry_land = mix(smoothstep(0.55, 1.1, above), smoothstep(0.02, 0.3, above), community.z);
	density *= dry_land;
	float cover = smoothstep(0.0, 0.55, density);
	bool keep = inside && keep_rand < kind_keep(kind, community, tf.g) * cover && lod_rand < lod_keep;

	v_light_n = vec3(0.0, 1.0, 0.0);
	if (!keep) {
		// Culled: collapse to a point at the root (zero area, never rasterised).
		VERTEX = vec3(VERTEX.x, 0.0, VERTEX.z);
	} else {
		// Height: kind range x vigour x clump x community stature.
		// Ankle-to-shin height at creature scale (bodies are ~0.5-1 m).
		vec2 range = kind == TUSSOCK ? vec2(0.26, 0.48) : kind == FORB ? vec2(0.08, 0.15)
			: kind == FLOWER ? vec2(0.20, 0.38) : kind == SEDGE ? vec2(0.32, 0.58) : vec2(0.14, 0.30);
		float stature = dot(community, vec4(1.0, 0.8, 1.0, 0.5));
		float h = mix(range.x, range.y, size_rand) * mix(0.55, 1.15, tf.g) * mix(0.7, 1.3, clump.r) * stature;
		// Thin fringes are stubble, not lone full-height blades.
		h *= mix(0.35, 1.0, smoothstep(0.0, 0.6, density));
		// Arch: blades curl along their facing; tussocks arch hard, sedge stays upright.
		float arch = kind == TUSSOCK ? 0.55 : kind == FORB ? 0.9 : kind == SEDGE ? 0.12 : kind == FLOWER ? 0.1 : 0.3;
		vec2 face = vec2(cos(facing), sin(facing));
		// Lean away from the clump centre (stored as texel -> centre vector).
		vec2 away = (clump.gb - 0.5) * 2.0;
		vec2 lean = face * arch + away * 0.35;
		float stiffness = kind == SEDGE ? 1.8 : kind == FLOWER ? 1.4 : kind == FORB ? 3.0 : 1.0;
		vec2 bend = lean * t * t * h + wind_bend(root.xz, t, stiffness, hue) * h;
		// Keep blade length roughly constant as it bends.
		float y = h * t * (1.0 - 0.35 * min(dot(bend, bend) / (h * h + 1e-4), 1.0));
		float ground = texture(height_map, cell_uv).r;
		vec2 across = vec2(-face.y, face.x);
		// Thinned blades widen so distant coverage holds.
		float w = blade_width(kind, t) * mix(0.8, 1.2, size_rand) / sqrt(max(lod_keep, 0.25));
		// Never thinner than ~0.7 px: sub-pixel blades alias into dark crawling lines.
		float pixel = dist * 2.0 / (PROJECTION_MATRIX[1][1] * VIEWPORT_SIZE.y);
		w = max(w, pixel * 0.7 * (1.0 - t * 0.6));
		vec3 p = vec3(root.x + bend.x + across.x * w * UV.x, ground + y, root.z + bend.y + across.y * w * UV.x);
		// Tiles are translation-only (GrassField), so world -> local is a subtraction.
		VERTEX = p - MODEL_MATRIX[3].xyz;
		// Rounded normals bent around the ground's: the carpet shades with the hill
		// it covers, so slopes turn from light into shadow instead of reading flat.
		vec2 texel = 1.0 / grid_size;
		float hx = texture(height_map, cell_uv + vec2(texel.x, 0.0)).r - texture(height_map, cell_uv - vec2(texel.x, 0.0)).r;
		float hz = texture(height_map, cell_uv + vec2(0.0, texel.y)).r - texture(height_map, cell_uv - vec2(0.0, texel.y)).r;
		vec3 ground_n = normalize(vec3(-hx, 2.0 * cell_size, -hz));
		vec3 blade_n = normalize(vec3(face.x, 0.0, face.y) + vec3(across.x, 0.0, across.y) * UV.x * 0.6);
		NORMAL = normalize(mix(ground_n, blade_n, 0.3));
		v_light_n = normalize(mix(ground_n, blade_n, 0.15));
	}
	v_t = t;
	v_side = UV.x;
	v_kind = kind;
	v_tint = vec3(hue, tf.b, clump.r);
	v_community = community;
	v_ground = texture(ground_albedo, (root.xz - ground_rect.xy) / ground_rect.z).rgb;
}

vec3 flower_color(float r, vec4 c) {
	// Painted palette; wetland leans white/pink, alpine blue/white, meadow yellow/violet.
	vec3 yellow = vec3(0.85, 0.58, 0.04);
	vec3 white = vec3(0.86, 0.84, 0.76);
	vec3 violet = vec3(0.34, 0.16, 0.62);
	vec3 pink = vec3(0.82, 0.28, 0.42);
	vec3 blue = vec3(0.18, 0.34, 0.88);
	vec3 meadow = r < 0.45 ? yellow : r < 0.75 ? white : violet;
	vec3 wet = r < 0.55 ? white : pink;
	vec3 alp = r < 0.5 ? blue : r < 0.8 ? white : yellow;
	return meadow * (c.x + c.y) + wet * c.z + alp * c.w;
}

void fragment() {
	vec4 c = v_community;
	// Community greens (linear): meadow yellow-green, shaded forest, blue-green sedge, short alpine.
	vec3 base = vec3(0.09, 0.24, 0.03) * c.x + vec3(0.06, 0.17, 0.035) * c.y
		+ vec3(0.07, 0.19, 0.07) * c.z + vec3(0.12, 0.19, 0.06) * c.w;
	vec3 tip = vec3(0.30, 0.42, 0.06) * c.x + vec3(0.14, 0.28, 0.06) * c.y
		+ vec3(0.22, 0.32, 0.12) * c.z + vec3(0.30, 0.33, 0.12) * c.w;
	// Clump hue: warm and cool families, plus a per-blade jitter.
	vec3 warm = vec3(1.12, 1.05, 0.80);
	vec3 cool = vec3(0.85, 0.98, 1.08);
	vec3 tint = mix(cool, warm, v_tint.z) * (0.9 + 0.2 * v_tint.x);
	vec3 col = mix(base, tip, smoothstep(0.0, 1.0, v_t)) * tint;
	if (v_kind == FORB) {
		col = mix(vec3(0.08, 0.22, 0.04), vec3(0.16, 0.34, 0.06), v_t) * tint;
	} else if (v_kind == SEDGE) {
		col = mix(vec3(0.06, 0.15, 0.07), vec3(0.20, 0.30, 0.13), v_t);
	}
	// Drought browns the tips first.
	vec3 straw = vec3(0.46, 0.37, 0.13);
	col = mix(col, straw * (0.7 + 0.3 * v_t), v_tint.y * smoothstep(0.2, 1.0, v_t) * 0.85);
	if (v_kind == FLOWER && v_t > 0.88) {
		col = flower_color(v_tint.x, c);
	}
	// Root occlusion inside the carpet; flat forb leaves sit in the light.
	// Seen from above the lower blade dominates, so keep it lit, not near-black.
	col *= v_kind == FORB ? 0.9 : mix(0.7, 1.0, pow(v_t, 0.6));
	vec3 stroke = texture(blade_tex, vec2(v_side * 0.5 + 0.5, v_t)).rgb;
	if (!(v_kind == FLOWER && v_t > 0.88)) {
		col *= mix(0.72, 1.12, stroke.r) * mix(0.9, 1.1, stroke.g) * mix(0.92, 1.06, stroke.b);
	}
	if (ground_rect.w > 0.5) {
		// Roots are the ground's own colour, greening up the blade.
		col = mix(v_ground * 0.85, col, smoothstep(0.0, 0.45, v_t));
	}
	// Painted-meadow shading: every blade lights like the ground it grows from,
	// whichever way it faces. Per-face normals turned back faces near-black
	// under plain Lambert (half the carpet read as dark quills in the live view).
	NORMAL = normalize((VIEW_MATRIX * vec4(v_light_n, 0.0)).xyz);
	ALBEDO = col;
	// Sky fill inside the carpet: light scattered through the blades keeps shaded
	// grass dark green rather than black (ambient alone is too weak on thin leaves).
	EMISSION = col * look_shadow_tint * 0.35 * daylight;
	ROUGHNESS = 0.85;
	// Low: with the ground normal, a strong sheen greys every blade toward the sky.
	SPECULAR = 0.08;
	if (look_mask_pass > 0.5) {
		ALBEDO = vec3(0.0);
		EMISSION = vec3(0.0);
		SPECULAR = 0.0;
	}
}
