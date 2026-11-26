shader_type spatial;
#include "res://assets/shaders/ambient_foliage.gdshaderinc"
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
render_mode cull_disabled;
#else
render_mode cull_disabled, alpha_to_coverage;
#endif
#define LOOK_FOLIAGE
#include "res://assets/shaders/look_light.gdshaderinc"
#include "res://assets/shaders/flora_v2_traits.gdshaderinc"
// FloraBiomesV2 leaves: one card kit (FloraV2Renderer.foliage_kit). UV2 = (stratum, card
// index within it): stratum 0 low leaves, 1/2 the tip crowns. VERTEX = card centre inside the
// unit ball, NORMAL = outward card normal, CUSTOM0.xyz = card tangent, UV = card corner.
//
// Leaf area decides cards: a stratum shows ceil(A / MIN_CARD_M2) cards (at most its kit
// count), ranked, so browsing thins a crown card by card; their opaque area equals A.
// High cards whose centre drops below browse_floor are stripped: once the low leaves are
// gone the floor rises to the tips and the crown keeps a flat browse line.
// Albedo and BACKLIGHT are the row's linear leaf reflectance and transmittance.

uniform float wind_strength = 0.03;
const float LOW_CARDS = 16.0;
const float TIP_CARDS = 12.0;
const float MIN_CARD_M2 = 0.004;
// Opaque fraction of the leaf-spray silhouette in fragment().
const float SPRAY_COVER = 0.55;
global uniform vec4 look_world_bounds;
varying flat vec3 leaf_rgb;
varying flat vec3 leaf_trans;
varying vec3 world_point;

void vertex() {
	int row = INSTANCE_ID + row_offset;
	vec3 seat = flora_seat(row);
	FloraPlant f = flora_plant(row, flora_twin_yaw(seat));
	int stratum = int(UV2.x + 0.5);
	float kit_cards = stratum == 0 ? LOW_CARDS : TIP_CARDS;
	float area = stratum == 0 ? f.leaf_low : 0.5 * f.leaf_high;
	float committed = stratum == 0 ? f.committed_leaf_low : 0.5 * f.committed_leaf_high;
	float cards = min(kit_cards, ceil(max(committed, 0.0) / MIN_CARD_M2));
	float radius = flora_cluster_radius(area);
	float side = sqrt(max(area, 0.0) / max(cards, 1.0) / SPRAY_COVER);
	vec3 centre = flora_cluster_centre(f, stratum, radius);
	vec3 card = centre + VERTEX * radius;
	bool shown = UV2.y < cards && side > 0.0;
	if (stratum > 0 && card.y < f.browse_floor - 0.15 * radius) {
		shown = false;
	}
	card.y = max(card.y, 0.4 * side);
	vec3 tangent = CUSTOM0.xyz;
	vec3 bitangent = cross(NORMAL, tangent);
	vec2 corner = UV - vec2(0.5);
	vec3 point = card + (tangent * corner.x + bitangent * corner.y) * side;
	// Spherical normals: the crown shades as one mass rather than as scattered cards.
	vec3 outward = point - centre;
	NORMAL = normalize(mix(NORMAL, length(outward) > 1e-5 ? normalize(outward) : NORMAL, 0.75));
	point += ambient_foliage_offset(vec3(0.0, point.y / max(f.height, 0.25), 0.0), seat, wind_strength);
	VERTEX = shown ? seat + point : vec3(0.0);
	leaf_rgb = f.leaf_rgb;
	leaf_trans = f.leaf_trans;
	world_point = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

// Three overlapping lanceolate leaflets on the card.
float leaf_spray(vec2 uv) {
	vec2 p = uv * 2.0 - 1.0;
	float cover = 0.0;
	for (int i = 0; i < 3; i++) {
		float angle = float(i - 1) * 0.75;
		vec2 q = mat2(vec2(cos(angle), sin(angle)), vec2(-sin(angle), cos(angle))) * (p - vec2(0.0, -0.85));
		q.y -= 0.95;
		float d = length(vec2(q.x * 3.2 / max(1.0 - abs(q.y) * 0.35, 0.2), q.y * 1.05));
		cover = max(cover, 1.0 - smoothstep(0.82, 1.0, d));
	}
	return cover;
}

void fragment() {
	if (any(lessThan(world_point.xz, look_world_bounds.xy)) || any(greaterThan(world_point.xz, look_world_bounds.zw))) {
		discard;
	}
	ALBEDO = leaf_rgb;
	ALPHA = leaf_spray(UV);
	ALPHA_SCISSOR_THRESHOLD = 0.5;
#if CURRENT_RENDERER != RENDERER_COMPATIBILITY
	ALPHA_ANTIALIASING_EDGE = 0.3;
	ALPHA_TEXTURE_COORDINATE = UV * vec2(64.0);
#endif
	ROUGHNESS = 0.85;
	SPECULAR = 0.25;
	BACKLIGHT = leaf_trans;
}
