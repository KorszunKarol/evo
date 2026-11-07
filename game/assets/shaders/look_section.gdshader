shader_type spatial;
render_mode cull_back;
#include "res://assets/shaders/look_light.gdshaderinc"
// The island's cut faces: a cross-section through the living soil.
//
// TRUTH channels (from the snapshot, via IslandSection's perimeter texture):
//   section_data.r  soil nitrogen / max    -> topsoil richness: deep warm humus when
//                                              rich, thin pale grey-brown when depleted
//   section_data.g  soil water / max       -> water-table height: the saturated band
//                                              rises toward the surface as soil water grows
//   section_data.b  root envelope / max    -> roots reach down under real plants only
//   world y above the terrain surface but below water_level -> the pond's water column
// AMBIENT: strata banding, pebbles and rock, all from baked textures.
// No TIME, no runtime hash noise.

uniform sampler2D section_data : filter_linear, repeat_enable;
uniform sampler2D root_texture : filter_linear_mipmap, repeat_enable;
uniform sampler2D macro_noise : filter_linear_mipmap, repeat_enable;
uniform float water_level = 0.0;
uniform float cut_bottom = -10.0;
uniform float root_depth_max = 5.5;
uniform float perimeter_cells = 252.0;

global uniform float world_time;
global uniform vec3 look_sky_horizon;
global uniform float look_mask_pass;

// Root texture tile: 4 m along the face, 2 m of depth.
const vec2 ROOT_TILE = vec2(4.0, 2.0);

varying vec3 world_point;
varying float perimeter;
varying float surface;

void vertex() {
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	perimeter = UV.x;
	surface = UV.y;
}

vec3 strata(float y, float along) {
	// Absolute-height bands so layers run continuously around the island,
	// wobbling slowly along the face like real sediment.
	float wobble = (texture(macro_noise, vec2(along * 0.013, 0.37)).r - 0.5) * 1.8;
	float b = texture(macro_noise, vec2(0.11, (y + wobble) * 0.045)).g;
	// Linear palette: warm painted earth, like the target cross-sections.
	vec3 umber = vec3(0.12, 0.065, 0.035);
	vec3 ochre = vec3(0.30, 0.17, 0.08);
	vec3 sienna = vec3(0.22, 0.10, 0.045);
	vec3 clay = vec3(0.30, 0.22, 0.14);
	vec3 col = mix(umber, ochre, smoothstep(0.25, 0.55, b));
	col = mix(col, sienna, smoothstep(0.55, 0.7, b) * (1.0 - smoothstep(0.7, 0.85, b)));
	col = mix(col, clay, smoothstep(0.82, 0.95, b));
	// Fine bedding lines inside each band.
	float line = texture(macro_noise, vec2(along * 0.05, (y + wobble) * 0.6)).b;
	col *= mix(0.86, 1.08, line);
	return col;
}

void fragment() {
	vec4 data = texture(section_data, vec2(perimeter, 0.5));
	float along = perimeter * perimeter_cells;     // metres around the island (cell = 1 m)
	float y = world_point.y;
	vec3 albedo;
	float roughness = 0.95;
	float specular = 0.25;

	if (y > surface) {
		// Pond water column seen through the cut, like an aquarium wall.
		float below = water_level - y;
		vec3 shallow = vec3(0.10, 0.42, 0.38);
		vec3 deep = vec3(0.01, 0.10, 0.13);
		albedo = mix(shallow, deep, smoothstep(0.0, 2.5, below));
		// Light bands drifting down from the surface (ambient, sim-time driven).
		float rays = texture(macro_noise, vec2(along * 0.07 + below * 0.05, world_time * 0.01)).b;
		albedo += vec3(0.06, 0.12, 0.10) * smoothstep(0.6, 0.9, rays) * (1.0 - smoothstep(0.0, 2.0, below));
		roughness = 0.15;
		specular = 0.6;
	} else {
		float depth = surface - y;
		float nitrogen = data.r;
		float water = data.g;
		float root_reach = data.b * root_depth_max;

		// Topsoil horizon: thicker and darker where nitrogen is rich.
		float wob = (texture(macro_noise, vec2(along * 0.09, 0.71)).g - 0.5) * 0.18;
		float topsoil_depth = mix(0.18, 0.75, nitrogen) + wob;
		vec3 humus_rich = vec3(0.028, 0.016, 0.01);
		vec3 humus_poor = vec3(0.22, 0.17, 0.12);
		vec3 humus = mix(humus_poor, humus_rich, smoothstep(0.15, 0.85, nitrogen));
		vec3 sub = strata(y, along);
		albedo = mix(humus, sub, smoothstep(topsoil_depth - 0.12, topsoil_depth + 0.12, depth));

		// Turf mat: fibrous roots of the ground cover in the top few centimetres.
		vec3 roots_tex = texture(root_texture, vec2(along / ROOT_TILE.x, depth / ROOT_TILE.y)).rgb;
		float turf = roots_tex.b * (1.0 - smoothstep(0.08, 0.3, depth));
		albedo = mix(albedo, vec3(0.30, 0.27, 0.13), turf * 0.6);

		// Water table: saturated soil below it is darker, cooler and faintly glossy.
		float table = mix(4.8, 0.35, water) + wob * 2.0;
		float wet = smoothstep(table - 0.35, table + 0.25, depth);
		float fringe = smoothstep(table - 0.9, table - 0.1, depth) * (1.0 - wet);
		// Saturated soil: darker, slightly cooler earth (painted, not aquarium teal).
		albedo = mix(albedo, albedo * vec3(0.52, 0.56, 0.62), wet);
		albedo *= 1.0 - fringe * 0.2;
		roughness = mix(roughness, 0.45, wet);
		specular = mix(specular, 0.45, wet);
		// A thin seep line glints at the table.
		float seep = (1.0 - smoothstep(0.0, 0.07, abs(depth - table))) * 0.35;
		albedo += vec3(0.08, 0.10, 0.11) * seep;

		// Roots under real plants: pale strands, thinning out toward their reach.
		float reach = smoothstep(root_reach, root_reach - 0.6, depth) * step(0.05, root_reach);
		float strand = smoothstep(0.35, 0.8, roots_tex.r) * reach;
		vec3 root_col = mix(vec3(0.78, 0.68, 0.50), vec3(0.62, 0.48, 0.32), roots_tex.g);
		albedo = mix(albedo, root_col * (wet > 0.5 ? 0.8 : 1.0), strand);

		// Pebbles in the subsoil.
		float pebble = smoothstep(0.78, 0.84, texture(macro_noise, vec2(along * 0.19, y * 0.19)).b) * smoothstep(0.6, 1.2, depth);
		albedo = mix(albedo, vec3(0.50, 0.47, 0.42), pebble * 0.7);

		// Last metre blends into the keel rock.
		float to_rock = smoothstep(cut_bottom + 1.4, cut_bottom, y);
		albedo = mix(albedo, vec3(0.20, 0.15, 0.11), to_rock);
		// Painted value gradient: the face falls into shadow away from the turf lip,
		// so the cut recedes under the island instead of competing with the land.
		albedo *= mix(1.0, 0.45, smoothstep(0.6, 7.0, depth));
	}
	ALBEDO = albedo;
	ROUGHNESS = roughness;
	SPECULAR = specular;
	// The cut faces outward into open sky: a faint sky bounce keeps them from going flat.
	EMISSION = albedo * look_sky_horizon * 0.12;
	if (look_mask_pass > 0.5) {
		ALBEDO = vec3(0.0);
		EMISSION = vec3(0.0);
		SPECULAR = 0.0;
	}
}
