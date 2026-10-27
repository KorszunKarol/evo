class_name CreatureMorphology
extends RefCounted

const NAMES := ["compact_crawler", "broad_crawler", "stilt_wader", "upright_stalker", "upright_grazer", "low_hexapod_grazer"]
const LEGS := [6, 8, 2, 2, 4, 6]
const GAITS := [2, 3, 0, 0, 1, 2] # alternating, trot, tripod, wave

# Packed motion-row offsets are append-only; identity/species are deliberately unread.
static func visual_for(row: PackedFloat32Array, offset: int = 0) -> Dictionary:
	var family := int(row[offset + 15])
	var length := float(row[offset + 12])
	var aspect := float(row[offset + 13]) / length
	var archetype: int
	match family:
		0: archetype = 0 if length < 0.70 else 1
		1: archetype = 2 if aspect >= 4.00 else 3
		_: archetype = 4 if aspect >= 1.00 else 5
	# Godot Color's RGB -> HSV getters and from_hsv preserve achromatic input.
	var rgb := Color(clampf(row[offset + 16], 0.0, 1.0), clampf(row[offset + 17], 0.0, 1.0), clampf(row[offset + 18], 0.0, 1.0))
	var coat := Color.from_hsv(rgb.h, minf(rgb.s, 0.65), clampf(rgb.v, 0.25, 0.80))
	return {"archetype": archetype, "leg_count": LEGS[archetype], "gait": GAITS[archetype], "coat": coat,
		"density_D": clampf(row[offset + 19], 0.0, 1.0), "brain_B": clampf((row[offset + 20] - 0.992) / 0.0065, 0.0, 1.0), "diet": int(row[offset + 11])}

# Energy is transient state, applied only after the heritable colour mapping.
static func energy_coat(coat: Color, energy: float) -> Color:
	var dull := 1.0 - smoothstep(0.1, 0.5, energy)
	return Color.from_hsv(coat.h, coat.s * (1.0 - 0.6 * dull), coat.v * (1.0 - 0.25 * dull))
