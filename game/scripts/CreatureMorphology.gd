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
	# Godot Color supplies RGB/HSV conversion; pigment_for owns the continuous mapping.
	var rgb := Color(clampf(row[offset + 16], 0.0, 1.0), clampf(row[offset + 17], 0.0, 1.0), clampf(row[offset + 18], 0.0, 1.0))
	var coat := pigment_for(rgb)
	return {"archetype": archetype, "leg_count": LEGS[archetype], "gait": GAITS[archetype], "coat": coat,
		"density_D": clampf(row[offset + 19], 0.0, 1.0), "brain_B": clampf((row[offset + 20] - 0.992) / 0.0065, 0.0, 1.0), "diet": int(row[offset + 11])}

## BiomechanicsV2 geometry in metres: shell thickness, limb radius, mouth diameter, eye
## diameter (motion row 23..26). Zero when the row predates it or BiomechanicsV2 is off.
static func body_v2_for(row: PackedFloat32Array, offset: int, stride: int) -> Vector4:
	if stride < 27:
		return Vector4.ZERO
	return Vector4(row[offset + 23], row[offset + 24], row[offset + 25], row[offset + 26])

## RawOpticsV1 decoded coat genes (p red pigment, g middle albedo, a stripe contrast, 1).
## The row carries the stripe-mean linear coat (0.12 + 0.64p, 0.10 + 0.68g, 0.12 + 0.64(1 - p)),
## which inverts exactly; w = 0 when optics are off (all-zero coat) or the row predates it.
static func optics_for(row: PackedFloat32Array, offset: int, stride: int) -> Vector4:
	if stride < 33:
		return Vector4.ZERO
	var red := row[offset + 29]
	var middle := row[offset + 30]
	if red + middle + row[offset + 31] <= 0.0:
		return Vector4.ZERO
	return Vector4((red - 0.12) / 0.64, (middle - 0.10) / 0.68, row[offset + 32], 1.0)

# Energy is transient state, applied only after the heritable colour mapping.
static func energy_coat(coat: Color, energy: float) -> Color:
	var dull := 1.0 - smoothstep(0.1, 0.5, energy)
	return Color.from_hsv(coat.h, coat.s * (1.0 - 0.6 * dull), coat.v * (1.0 - 0.25 * dull))

static func pigment_for(rgb: Color) -> Color:
	var hue := rgb.h * 360.0
	if hue < 30.0:
		hue += 360.0
	var a := 30.0 if hue < 100.0 else (100.0 if hue < 210.0 else 210.0)
	var b := 100.0 if hue < 100.0 else (210.0 if hue < 210.0 else 390.0)
	var t := (hue - a) / (b - a)
	var earth := lerpf(a, b, smoothstep(0.35, 0.65, t))
	var mapped_hue := fposmod(lerpf(hue, earth, 0.55), 360.0) / 360.0
	var chroma := smoothstep(0.0, 0.08, rgb.s) * smoothstep(0.0, 0.08, rgb.v)
	return Color.from_hsv(mapped_hue, chroma * (0.12 + 0.33 * rgb.s), 0.18 + 0.42 * rgb.v)
